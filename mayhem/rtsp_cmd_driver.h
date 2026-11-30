/**
 * @file mayhem/rtsp_cmd_driver.h
 * @brief Drives Sunshine's RTSP server (src/rtsp.cpp) over a loopback TCP connection.
 *
 * Shared by mayhem/fuzz_rtsp_cmd.cpp and mayhem/selftest_rtsp.cpp. src/rtsp.cpp is compiled
 * unmodified into this TU (its socket_t / rtsp_server_t classes and cmd_* handlers have no
 * header), so the driver can use the real objects:
 *
 * - the handlers are registered on the real `rtsp_stream::server` exactly as rtsp_stream::start()
 *   does (OPTIONS / DESCRIBE / SETUP / ANNOUNCE / PLAY), once;
 * - per input, a real rtsp_stream::socket_t is accepted on a loopback listener, given a launch
 *   session as rtsp_server_t::handle_accept() does, and read() is called; the client end then
 *   writes the input's chunks and the io_context runs the socket's own completion handlers
 *   (handle_read_plaintext -> handle_plaintext_payload -> parseRtspMessage -> Content-length
 *   handling -> rtsp_server_t::handle_msg -> cmd_*), and every response goes back over the socket;
 * - afterwards the client half-closes, the handlers see EOF and close, the io_context is drained
 *   and rtsp_stream::terminate_sessions() drops the sessions ANNOUNCE created, so no state is
 *   carried into the next input.
 *
 * Input: up to 32 chunks, each `u16 little-endian length` + bytes (a short last chunk is taken as
 * is). Each chunk is one client write, which is what one async_read_some of the server sees, so
 * partial reads (header first, payload later) are exercised. Empty chunks are skipped.
 * The plaintext RTSP path is the one fuzzed: an encrypted session (launch_session_t::rtsp_cipher)
 * needs a client-held AES-GCM key and authenticates every message before parsing.
 */
#pragma once

#include "src/rtsp.cpp"

#include <boost/log/core.hpp>

#include <cstring>
#include <string>
#include <vector>

namespace rtsp_cmd_driver {
  using boost::asio::ip::tcp;

  inline boost::asio::io_context &ioc() {
    static boost::asio::io_context ctx;
    return ctx;
  }

  inline tcp::acceptor &listener() {
    static tcp::acceptor acc {ioc(), tcp::endpoint {boost::asio::ip::address_v4::loopback(), 0}};
    return acc;
  }

  inline void init() {
    boost::log::core::get()->set_logging_enabled(false);
    input::testing::set_platform_input(platf::input());
    // As rtsp_stream::start() (src/rtsp.cpp).
    rtsp_stream::server.map("OPTIONS"sv, &rtsp_stream::cmd_option);
    rtsp_stream::server.map("DESCRIBE"sv, &rtsp_stream::cmd_describe);
    rtsp_stream::server.map("SETUP"sv, &rtsp_stream::cmd_setup);
    rtsp_stream::server.map("ANNOUNCE"sv, &rtsp_stream::cmd_announce);
    rtsp_stream::server.map("PLAY"sv, &rtsp_stream::cmd_play);
    (void) listener();
  }

  inline std::shared_ptr<rtsp_stream::launch_session_t> make_launch_session() {
    // What nvhttp's /launch hands the RTSP server for a stereo/5.1 Moonlight client.
    auto ls = std::make_shared<rtsp_stream::launch_session_t>();
    ls->id = 1;
    ls->av_ping_payload = "0123456789ABCDEF";
    ls->control_connect_data = 0x12345678;
    ls->host_audio = false;
    ls->unique_id = "0123456789ABCDEF";
    ls->width = 1920;
    ls->height = 1080;
    ls->fps = 60;
    ls->gcmap = 0;
    ls->appid = 1;
    ls->surround_info = 0x3F0006;
    ls->surround_params = "642012345";
    ls->continuous_audio = false;
    ls->enable_hdr = false;
    ls->enable_sops = false;
    ls->client_name = "fuzz";
    ls->rtsp_url_scheme = "rtsp://";
    ls->rtsp_iv_counter = 0;
    return ls;
  }

  inline void drain(tcp::socket &client, std::string *out) {
    boost::system::error_code ec;
    for (;;) {
      auto n = client.available(ec);
      if (ec || n == 0) {
        return;
      }
      std::vector<char> buf(n);
      n = client.read_some(boost::asio::buffer(buf), ec);
      if (ec) {
        return;
      }
      if (out) {
        out->append(buf.data(), n);
      }
    }
  }

  /** Run one input; returns what the server sent back (the self-test checks it). */
  inline std::string run(const uint8_t *data, size_t size) {
    auto &ctx = ioc();
    std::string responses;

    auto sock = std::make_shared<rtsp_stream::socket_t>(ctx, [](tcp::socket &s, rtsp_stream::launch_session_t &ls, rtsp_stream::msg_t &&msg) {
      rtsp_stream::server.handle_msg(s, ls, std::move(msg));
    });
    sock->session = make_launch_session();

    tcp::socket client {ctx};
    client.connect(listener().local_endpoint());
    listener().accept(sock->sock);
    sock->read();

    size_t pos = 0;
    for (int n = 0; n < 32 && pos < size; ++n) {
      size_t len = size - pos;
      if (len >= 2) {
        uint16_t declared;
        std::memcpy(&declared, data + pos, 2);
        pos += 2;
        len = size - pos;
        if (declared < len) {
          len = declared;
        }
      } else {
        break;
      }
      const uint8_t *chunk = data + pos;
      pos += len;
      if (len == 0 || !sock->sock.is_open()) {
        continue;
      }
      boost::system::error_code ec;
      boost::asio::write(client, boost::asio::buffer(chunk, len), ec);
      if (ec) {
        break;
      }
      // One read completion for this write (none if the socket has no read pending), then any
      // further handlers that are ready.
      ctx.run_one();
      ctx.poll();
      drain(client, &responses);
    }

    boost::system::error_code ec;
    client.shutdown(tcp::socket::shutdown_send, ec);
    ctx.run();
    ctx.restart();
    drain(client, &responses);
    client.close(ec);
    sock.reset();

    rtsp_stream::terminate_sessions();
    return responses;
  }
}  // namespace rtsp_cmd_driver
