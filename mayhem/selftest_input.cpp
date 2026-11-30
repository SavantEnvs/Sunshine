/**
 * @file mayhem/selftest_input.cpp
 * @brief Known-answer checks on src/input.cpp (validation, queueing, batching, keyboard dispatch),
 *        built with normal flags against the dummy platform backend (input_fuzz_platform.cpp).
 *        Prints PASS/FAIL lines like mayhem/selftest.cpp; mayhem/test.sh counts them.
 */
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

#include <boost/log/core.hpp>
#include <moonlight-common-c/src/Input.h>

#include "src/globals.h"
#include "src/input.h"
#include "src/utility.h"

static int failures = 0;

static void check(const char *name, bool ok) {
  std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
  if (!ok) {
    ++failures;
  }
}

template<class T>
static std::vector<std::uint8_t> bytes_of(const T &packet) {
  const auto *p = reinterpret_cast<const std::uint8_t *>(&packet);
  return {p, p + sizeof(packet)};
}

static NV_KEYBOARD_PACKET key_packet(std::uint16_t vk, bool release) {
  NV_KEYBOARD_PACKET packet {};
  packet.header.size = util::endian::big<std::uint32_t>(sizeof(packet) - sizeof(packet.header.size));
  packet.header.magic = util::endian::little<std::uint32_t>(release ? KEY_UP_EVENT_MAGIC : KEY_DOWN_EVENT_MAGIC);
  packet.keyCode = static_cast<short>(vk);
  return packet;
}

static NV_REL_MOUSE_MOVE_PACKET rel_packet(std::int16_t dx, std::int16_t dy) {
  NV_REL_MOUSE_MOVE_PACKET packet {};
  packet.header.size = util::endian::big<std::uint32_t>(sizeof(packet) - sizeof(packet.header.size));
  packet.header.magic = util::endian::little<std::uint32_t>(MOUSE_MOVE_REL_MAGIC_GEN5);
  packet.deltaX = util::endian::big(dx);
  packet.deltaY = util::endian::big(dy);
  return packet;
}

int main() {
  boost::log::core::get()->set_logging_enabled(false);
  input::testing::set_platform_input(platf::input());
  input::testing::set_input_task_sink([](std::shared_ptr<input::input_t>) {});

  std::vector<input::testing::keyboard_event_t> keys;
  input::testing::set_keyboard_sink([&](const input::testing::keyboard_event_t &e) {
    keys.push_back(e);
  });
  std::vector<std::uint32_t> dispatched;
  input::testing::set_input_packet_hook([&](std::uint32_t magic) {
    dispatched.push_back(magic);
  });

  auto in = input::alloc(std::make_shared<safe::mail_raw_t>(), "selftest");

  auto down = bytes_of(key_packet(0x41, false));
  check("input_valid_keyboard", input::testing::is_valid_input_packet(down));
  std::vector<std::uint8_t> truncated(down.begin(), down.end() - 1);
  check("input_reject_truncated", !input::testing::is_valid_input_packet(truncated));
  std::vector<std::uint8_t> runt(down.begin(), down.begin() + 3);
  check("input_reject_runt", !input::testing::is_valid_input_packet(runt));

  input::passthrough(in, std::move(truncated));
  check("input_malformed_not_queued", input::testing::queued_input_packet_count(in) == 0);

  input::passthrough(in, std::vector<std::uint8_t>(down));
  check("input_valid_queued", input::testing::queued_input_packet_count(in) == 1);
  input::testing::process_queued_messages(in);
  check("input_key_down_dispatched", keys.size() == 1 && keys[0].key_code == 0x41 && !keys[0].release);

  // config::input keybindings default: VK_SHIFT (0x10) -> VK_LSHIFT (0xA0)
  input::passthrough(in, bytes_of(key_packet(0x41, true)));
  input::passthrough(in, bytes_of(key_packet(0x10, false)));
  input::testing::process_queued_messages(in);
  check("input_key_up_dispatched", keys.size() >= 2 && keys[1].key_code == 0x41 && keys[1].release);
  check("input_keybinding_remap", keys.size() == 3 && keys[2].key_code == 0xA0 && !keys[2].release);

  // Relative mouse moves are dispatched as MOUSE_MOVE_REL (batching coalesces some of them).
  dispatched.clear();
  input::passthrough(in, bytes_of(rel_packet(3, 4)));
  input::passthrough(in, bytes_of(rel_packet(5, 6)));
  input::testing::process_queued_messages(in);
  bool all_rel = !dispatched.empty() && dispatched.size() <= 2;
  for (auto magic : dispatched) {
    all_rel = all_rel && magic == MOUSE_MOVE_REL_MAGIC_GEN5;
  }
  check("input_rel_mouse_dispatched", all_rel);

  input::testing::set_keyboard_sink({});
  input::testing::set_input_packet_hook({});
  input::testing::reset_keyboard_state();
  input::terminate_gamepads();

  std::printf("SELFTEST_INPUT failures=%d\n", failures);
  return failures == 0 ? 0 : 1;
}
