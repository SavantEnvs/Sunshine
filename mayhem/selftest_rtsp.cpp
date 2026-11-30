/**
 * @file mayhem/selftest_rtsp.cpp
 * @brief Known-answer test of Sunshine's RTSP server (src/rtsp.cpp), run by mayhem/test.sh.
 *
 * Same driver as fuzz_rtsp_cmd (rtsp_cmd_driver.h), built with normal flags: sends real
 * Moonlight-style requests over the loopback socket and asserts the responses (status line,
 * CSeq, SETUP ports and connect data, DESCRIBE's advertised features) and the stream
 * configuration cmd_announce negotiated from an SDP body.
 */
#include "rtsp_cmd_driver.h"

#include <cstdio>
#include <string>
#include <vector>

namespace stream {
  extern config_t fuzz_last_config;
}

namespace {
  int failures = 0;

  void check(bool ok, const char *name) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) {
      ++failures;
    }
  }

  std::vector<uint8_t> frame(const std::vector<std::string> &chunks) {
    std::vector<uint8_t> out;
    for (auto &c : chunks) {
      out.push_back(c.size() & 0xff);
      out.push_back(c.size() >> 8);
      out.insert(out.end(), c.begin(), c.end());
    }
    return out;
  }

  std::string send(const std::vector<std::string> &chunks) {
    auto in = frame(chunks);
    return rtsp_cmd_driver::run(in.data(), in.size());
  }

  bool has(const std::string &hay, const char *needle) {
    return hay.find(needle) != std::string::npos;
  }

  std::string announce_body(const char *video_format, const char *width) {
    std::string b;
    b += "v=0\r\no=android 0 14 IN IPv4 0.0.0.0\r\ns=rtsp://10.0.0.1:48010\r\n";
    b += "a=x-nv-video[0].clientViewportWd:"; b += width; b += " \r\n";
    b += "a=x-nv-video[0].clientViewportHt:720 \r\n";
    b += "a=x-nv-video[0].maxFPS:60 \r\n";
    b += "a=x-nv-video[0].packetSize:1392 \r\n";
    b += "a=x-nv-video[0].rateControlMode:4 \r\n";
    b += "a=x-nv-video[0].timeoutLengthMs:7000 \r\n";
    b += "a=x-nv-video[0].framesWithInvalidRefThreshold:0 \r\n";
    b += "a=x-nv-video[0].videoEncoderSlicesPerFrame:1 \r\n";
    b += "a=x-nv-video[0].maxNumReferenceFrames:1 \r\n";
    b += "a=x-nv-vqos[0].bw.maximumBitrateKbps:10000 \r\n";
    b += "a=x-nv-vqos[0].bitStreamFormat:"; b += video_format; b += " \r\n";
    b += "a=x-nv-audio.surround.numChannels:2 \r\n";
    b += "a=x-nv-audio.surround.channelMask:3 \r\n";
    b += "a=x-nv-audio.surround.enable:0 \r\n";
    b += "a=x-nv-audio.surround.AudioQuality:0 \r\n";
    b += "a=x-nv-aqos.packetDuration:10 \r\n";
    b += "a=x-ml-video.configuredBitrateKbps:0 \r\n";
    return b;
  }

  std::string announce(const std::string &body) {
    return "ANNOUNCE streamid=control/13/0 RTSP/1.0\r\nCSeq: 6\r\nX-GS-ClientVersion: 14\r\nHost: 10.0.0.1\r\n"
           "Content-type: application/sdp\r\nContent-length: " +
           std::to_string(body.size()) + "\r\n\r\n" + body;
  }
}  // namespace

int main() {
  rtsp_cmd_driver::init();

  auto r = send({"OPTIONS rtsp://10.0.0.1:48010 RTSP/1.0\r\nCSeq: 1\r\nX-GS-ClientVersion: 14\r\n\r\n"});
  check(r.starts_with("RTSP/1.0 200 OK\r\n"), "options_status");
  check(has(r, "CSeq: 1\r\n"), "options_cseq");

  r = send({"DESCRIBE rtsp://10.0.0.1:48010 RTSP/1.0\r\nCSeq: 2\r\nX-GS-ClientVersion: 14\r\n\r\n"});
  check(r.starts_with("RTSP/1.0 200 OK\r\n") && has(r, "CSeq: 2\r\n"), "describe_status");
  check(has(r, "sprop-parameter-sets=AAAAAU"), "describe_hevc_advertised");
  check(!has(r, "AV1/90000"), "describe_av1_not_advertised");
  check(has(r, "a=x-nv-video[0].refPicInvalidation:1"), "describe_ref_invalidation");
  check(has(r, "a=fmtp:97 surround-params=642012345"), "describe_session_surround");
  check(has(r, "a=fmtp:97 surround-params=21101"), "describe_stereo_layout");
  check(has(r, "a=x-ss-general.encryptionRequested:1"), "describe_encryption_requested");

  r = send({"SETUP streamid=video/0/0 RTSP/1.0\r\nCSeq: 3\r\n\r\n"});
  check(has(r, "Transport: server_port=47998\r\n") && has(r, "X-SS-Ping-Payload: 0123456789ABCDEF\r\n"), "setup_video");
  r = send({"SETUP streamid=control/13/0 RTSP/1.0\r\nCSeq: 4\r\n\r\n"});
  check(has(r, "Transport: server_port=47999\r\n") && has(r, "X-SS-Connect-Data: 305419896\r\n"), "setup_control");
  r = send({"SETUP streamid=bogus/0/0 RTSP/1.0\r\nCSeq: 5\r\n\r\n"});
  check(r.starts_with("RTSP/1.0 404 NOT FOUND\r\n"), "setup_unknown_stream_404");

  stream::fuzz_last_config = {};
  r = send({announce(announce_body("1", "1280"))});
  check(r.starts_with("RTSP/1.0 200 OK\r\n") && has(r, "CSeq: 6\r\n"), "announce_ok");
  check(stream::fuzz_last_config.monitor.width == 1280 && stream::fuzz_last_config.monitor.height == 720 &&
          stream::fuzz_last_config.monitor.framerate == 60 && stream::fuzz_last_config.monitor.videoFormat == 1,
        "announce_monitor_config");
  check(stream::fuzz_last_config.packetsize == 1392 && stream::fuzz_last_config.audio.channels == 2 &&
          stream::fuzz_last_config.audio.packetDuration == 10 && stream::fuzz_last_config.monitor.bitrate == 10000,
        "announce_stream_config");

  // Header in one read, SDP body in the next: Content-length makes the server wait for it.
  auto full = announce(announce_body("0", "1920"));
  auto split = full.find("\r\n\r\n") + 4;
  stream::fuzz_last_config = {};
  r = send({full.substr(0, split), full.substr(split)});
  check(r.starts_with("RTSP/1.0 200 OK\r\n") && stream::fuzz_last_config.monitor.width == 1920, "announce_split_reads");

  r = send({announce(announce_body("2", "1280"))});
  check(r.starts_with("RTSP/1.0 400 BAD REQUEST\r\n"), "announce_av1_disabled_400");
  r = send({announce("v=0\r\na=x-nv-video[0].maxFPS:60 \r\n")});
  check(r.starts_with("RTSP/1.0 400 BAD REQUEST\r\n"), "announce_missing_fields_400");

  r = send({"PLAY / RTSP/1.0\r\nCSeq: 7\r\n\r\n"});
  check(r.starts_with("RTSP/1.0 200 OK\r\n") && has(r, "CSeq: 7\r\n"), "play_ok");
  r = send({"TEARDOWN / RTSP/1.0\r\nCSeq: 8\r\n\r\n"});
  check(r.starts_with("RTSP/1.0 404 NOT FOUND\r\n"), "unknown_command_404");
  r = send({"\x01\x02garbage\r\n\r\n"});
  check(r.starts_with("RTSP/1.0 400 BAD REQUEST\r\n"), "malformed_400");
  check(rtsp_stream::session_count() == 0, "no_sessions_left");

  std::printf("SELFTEST_RTSP failures=%d\n", failures);
  return failures ? 1 : 0;
}
