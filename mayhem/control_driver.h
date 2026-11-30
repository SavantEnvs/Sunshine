/**
 * @file mayhem/control_driver.h
 * @brief Drives Sunshine's control-stream packet handlers (src/stream.cpp).
 *
 * Shared by mayhem/fuzz_control_packet.cpp and mayhem/selftest_control.cpp. src/stream.cpp is
 * compiled unmodified into this TU: control_server_t, parse_control_packet() and the handler
 * lambdas registered by stream::controlBroadcastThread() have no header.
 *
 * - init(): binds the real control_server_t on a loopback ENet host (port 0) and runs the real
 *   stream::controlBroadcastThread() once with the broadcast-shutdown event already raised, so it
 *   registers every handler (server->map(...)) exactly as at stream start, skips its service loop
 *   and returns. The handlers stay in server._map_type_cb.
 * - run(): per input, a fresh session from the real stream::session::alloc() (what
 *   rtsp_stream's ANNOUNCE allocates), marked RUNNING as session::start() would, with a fresh
 *   input context (input::alloc, as session::start()). Each packet is wrapped in an ENetPacket and
 *   goes through what control_server_t::iterate() does on ENET_EVENT_TYPE_RECEIVE:
 *   parse_control_packet() -> control_server_t::call(type, session, payload, false).
 *   Queued input packets (IDX_INPUT_DATA) are then processed synchronously and the input context
 *   is reset, so no state crosses inputs.
 *
 * Input: byte 0 selects the control protocol the client negotiated:
 *   mode 0 - plaintext control stream (controlProtocolType 0): every packet is sent as is;
 *   mode 1 - encrypted control stream, SS_ENC_CONTROL_V2 (controlProtocolType 13, 12-byte IV);
 *   mode 2 - encrypted control stream, legacy 16-byte IV (controlProtocolType 13).
 * The rest is up to 32 packets, each `u16 little-endian length` + bytes. In modes 1 and 2 each
 * packet is the PLAINTEXT a Moonlight client encrypts (u16 type, u16 length, payload): the driver
 * seals it with the session's AES-GCM key into an IDX_ENCRYPTED envelope exactly as a client does
 * (the server-side mirror is encode_control()), so the IDX_ENCRYPTED handler authenticates it and
 * dispatches the inner message. Mode 0 also reaches IDX_ENCRYPTED and IDX_INPUT_DATA with
 * client-chosen lengths and tags.
 */
#pragma once

#include "src/stream.cpp"

#include <boost/log/core.hpp>

#include <cstring>
#include <vector>

namespace control_driver {
  inline stream::control_server_t &server() {
    static stream::control_server_t s;
    return s;
  }

  inline void drain_tasks() {
    while (auto task = task_pool.pop()) {
      (*task)->run();
    }
  }

  inline void init() {
    boost::log::core::get()->set_logging_enabled(false);
    input::testing::set_platform_input(platf::input());
    input::testing::set_input_task_sink([](std::shared_ptr<input::input_t>) {});
    mail::man = std::make_shared<safe::mail_raw_t>();
    if (server().bind(net::af_e::IPV4, 0)) {
      std::abort();
    }
    // Registers the handlers; the raised event makes it skip its service loop and return.
    mail::man->event<bool>(mail::broadcast_shutdown)->raise(true);
    stream::controlBroadcastThread(&server());
    mail::man = std::make_shared<safe::mail_raw_t>();
  }

  inline crypto::aes_t key() {
    return crypto::aes_t {0x10, 0x21, 0x32, 0x43, 0x54, 0x65, 0x76, 0x87, 0x98, 0xa9, 0xba, 0xcb, 0xdc, 0xed, 0xfe, 0x0f};
  }

  inline std::shared_ptr<stream::session_t> make_session(int mode) {
    rtsp_stream::launch_session_t ls {};
    ls.id = 1;
    ls.gcm_key = key();
    ls.iv = crypto::aes_t(16, 0);
    ls.av_ping_payload = "0123456789ABCDEF";
    ls.control_connect_data = 0x12345678;
    ls.unique_id = "0123456789ABCDEF";

    stream::config_t config {};
    config.mlFeatureFlags = ML_FF_SESSION_ID_V1;
    config.controlProtocolType = mode == 0 ? 0 : 13;
    config.encryptionFlagsEnabled = mode == 1 ? SS_ENC_CONTROL_V2 : 0;

    auto session = stream::session::alloc(config, ls);
    session->input = input::alloc(session->mail, session->input_session_id);
    session->state.store(stream::session::state_e::RUNNING, std::memory_order_relaxed);
    return session;
  }

  /** What a Moonlight client sends for one control message (Limelight ControlStream.c). */
  inline std::vector<uint8_t> seal(stream::session_t &session, int mode, uint32_t seq, const uint8_t *plain, size_t len) {
    crypto::aes_t iv;
    if (mode == 1) {
      iv.assign(12, 0);
      std::memcpy(iv.data(), &seq, sizeof(seq));
      iv[10] = 'C';
      iv[11] = 'C';
    } else {
      iv.assign(16, 0);
      iv[0] = (uint8_t) seq;
    }
    crypto::cipher::gcm_t cipher {key(), false};
    std::vector<uint8_t> out(sizeof(stream::control_encrypted_t) + crypto::cipher::tag_size + len);
    auto header = (stream::control_encrypted_t *) out.data();
    header->encryptedHeaderType = util::endian::little<uint16_t>(packetTypes[IDX_ENCRYPTED]);
    header->length = util::endian::little<uint16_t>((uint16_t) (sizeof(seq) + crypto::cipher::tag_size + len));
    header->seq = util::endian::little(seq);
    if (cipher.encrypt(std::string_view {(const char *) plain, len}, header->payload(), &iv) <= 0) {
      out.clear();
    }
    (void) session;
    return out;
  }

  /** One packet off the wire, as control_server_t::iterate() handles ENET_EVENT_TYPE_RECEIVE. */
  inline void deliver(stream::session_t &session, const std::vector<uint8_t> &bytes) {
    net::packet_t packet {enet_packet_create(bytes.data(), bytes.size(), ENET_PACKET_FLAG_RELIABLE)};
    auto message = stream::parse_control_packet(*packet);
    if (message) {
      server().call(message->first, &session, message->second, false);
    }
  }

  inline void finish(stream::session_t &session) {
    while (input::testing::queued_input_packet_count(session.input) > 0) {
      input::testing::process_queued_messages(session.input);
    }
    input::reset(session.input);
    drain_tasks();
  }

  inline void run(const uint8_t *data, size_t size) {
    if (size < 1) {
      return;
    }
    const int mode = data[0] % 3;
    auto session = make_session(mode);

    size_t pos = 1;
    for (uint32_t n = 0; n < 32 && pos + 2 <= size; ++n) {
      uint16_t declared;
      std::memcpy(&declared, data + pos, 2);
      pos += 2;
      size_t len = size - pos;
      if (declared < len) {
        len = declared;
      }
      const uint8_t *chunk = data + pos;
      pos += len;
      if (mode == 0) {
        deliver(*session, std::vector<uint8_t>(chunk, chunk + len));
      } else {
        auto sealed = seal(*session, mode, n, chunk, len);
        if (!sealed.empty()) {
          deliver(*session, sealed);
        }
      }
    }
    finish(*session);
  }
}  // namespace control_driver
