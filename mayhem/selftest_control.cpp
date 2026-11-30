/**
 * @file mayhem/selftest_control.cpp
 * @brief Known-answer checks for src/stream.cpp's control-stream handlers (mayhem/test.sh).
 *
 * Built with the project's normal flags. Drives the same entry points as fuzz_control_packet
 * (control_driver.h) and asserts what each handler does to the session: the events it raises,
 * the values it decodes, the input packets it queues, and when it drops a message or stops the
 * session.
 */
#include "control_driver.h"

#include <moonlight-common-c/src/Input.h>

#include <cstdio>
#include <vector>

namespace {
  int failures = 0;

  void check(bool ok, const char *name) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) {
      ++failures;
    }
  }

  std::vector<uint8_t> msg(int idx, const std::vector<uint8_t> &payload) {
    std::vector<uint8_t> out(2);
    uint16_t type = packetTypes[idx];
    std::memcpy(out.data(), &type, 2);
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
  }

  // Inner plaintext of an encrypted message: u16 type, u16 payload length, payload.
  std::vector<uint8_t> inner(int idx, const std::vector<uint8_t> &payload) {
    auto out = msg(idx, {});
    out.push_back(payload.size() & 0xff);
    out.push_back(payload.size() >> 8);
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
  }

  std::vector<uint8_t> i64s(int64_t a, int64_t b) {
    std::vector<uint8_t> out(16);
    std::memcpy(out.data(), &a, 8);
    std::memcpy(out.data() + 8, &b, 8);
    return out;
  }

  // A key-down input packet (moonlight-common-c Input.h), as mayhem/selftest_input.cpp builds it.
  std::vector<uint8_t> key_down(std::uint16_t vk) {
    NV_KEYBOARD_PACKET packet {};
    packet.header.size = util::endian::big<std::uint32_t>(sizeof(packet) - sizeof(packet.header.size));
    packet.header.magic = util::endian::little<std::uint32_t>(KEY_DOWN_EVENT_MAGIC);
    packet.keyCode = static_cast<short>(vk);
    const auto *p = reinterpret_cast<const std::uint8_t *>(&packet);
    return {p, p + sizeof(packet)};
  }

  bool stopping(stream::session_t &s) {
    return s.state.load() == stream::session::state_e::STOPPING;
  }
}  // namespace

int main() {
  control_driver::init();
  std::vector<input::testing::keyboard_event_t> keys;
  input::testing::set_keyboard_sink([&](const input::testing::keyboard_event_t &e) {
    keys.push_back(e);
  });

  // Plaintext control stream (mode 0).
  {
    auto s = control_driver::make_session(0);
    check(!s->video.idr_events->peek(), "plain_no_idr_initially");
    control_driver::deliver(*s, msg(IDX_REQUEST_IDR_FRAME, {}));
    check(s->video.idr_events->peek(), "plain_idr_request_raises_idr");
    s->video.idr_events->pop();
    control_driver::deliver(*s, msg(IDX_INVALIDATE_REF_FRAMES, i64s(5, 9)));
    auto ev = s->video.invalidate_ref_frames_events->pop(std::chrono::milliseconds {0});
    check(ev && ev->first == 5 && ev->second == 9, "plain_invalidate_ref_frames_5_9");
    control_driver::deliver(*s, msg(IDX_PERIODIC_PING, {1, 2, 3, 4}));
    check(!s->video.idr_events->peek() && !stopping(*s), "plain_ping_no_side_effect");
    control_driver::deliver(*s, {0x34});
    check(!stopping(*s), "plain_runt_ignored");
    control_driver::finish(*s);
  }

  // Encrypted control stream, SS_ENC_CONTROL_V2 (mode 1).
  {
    auto s = control_driver::make_session(1);
    control_driver::deliver(*s, msg(IDX_REQUEST_IDR_FRAME, {}));
    check(!s->video.idr_events->peek() && !stopping(*s), "enc_plaintext_message_dropped");
    auto p = inner(IDX_REQUEST_IDR_FRAME, {});
    control_driver::deliver(*s, control_driver::seal(*s, 1, 7, p.data(), p.size()));
    check(s->video.idr_events->peek() && !stopping(*s), "enc_sealed_idr_request_raises_idr");
    auto q = inner(IDX_INVALIDATE_REF_FRAMES, i64s(-3, 40));
    control_driver::deliver(*s, control_driver::seal(*s, 1, 8, q.data(), q.size()));
    auto ev = s->video.invalidate_ref_frames_events->pop(std::chrono::milliseconds {0});
    check(ev && ev->first == -3 && ev->second == 40, "enc_sealed_invalidate_ref_frames");
    auto m = inner(IDX_INPUT_DATA, key_down(0x41));
    control_driver::deliver(*s, control_driver::seal(*s, 1, 9, m.data(), m.size()));
    check(input::testing::queued_input_packet_count(s->input) == 1, "enc_sealed_input_queued");
    control_driver::finish(*s);
    check(!keys.empty() && keys[0].key_code == 0x41 && !keys[0].release, "enc_input_key_down_dispatched");
    // Wrong sequence number in the header: the IV no longer matches, the tag fails, the session stops.
    auto bad = control_driver::seal(*s, 1, 10, p.data(), p.size());
    bad[4] ^= 1;
    control_driver::deliver(*s, bad);
    check(stopping(*s) && s->shutdown_event->peek(), "enc_bad_tag_stops_session");
  }

  // Encrypted control stream, legacy 16-byte IV (mode 2).
  {
    auto s = control_driver::make_session(2);
    auto p = inner(IDX_REQUEST_IDR_FRAME, {});
    control_driver::deliver(*s, control_driver::seal(*s, 2, 3, p.data(), p.size()));
    check(s->video.idr_events->peek() && !stopping(*s), "legacy_sealed_idr_request_raises_idr");
    auto v2 = control_driver::seal(*s, 1, 3, p.data(), p.size());
    control_driver::deliver(*s, v2);
    check(stopping(*s), "legacy_rejects_v2_iv");
    control_driver::finish(*s);
  }

  std::printf("SELFTEST_CONTROL failures=%d\n", failures);
  return failures == 0 ? 0 : 1;
}
