/**
 * @file mayhem/fuzz_input_packet.cpp
 * @brief libFuzzer target: Sunshine's ENet input-packet path (src/input.cpp).
 *
 * A Moonlight client sends input (keyboard, mouse, scroll, unicode text, controller arrival /
 * state / touch / motion / battery, touch, pen, haptics) as NV_INPUT_HEADER-framed messages on the
 * ENet control stream. stream.cpp decrypts IDX_INPUT_DATA / IDX_ENCRYPTED and hands each plaintext
 * to input::passthrough(input, std::vector<uint8_t>&&), which runs validate_input_packet() and
 * queues it; the input task then batches queued packets (batch()) and dispatches each one by magic
 * to the per-type passthrough() handlers. This harness drives exactly that public entry point and
 * then the queue worker, on the real src/input.cpp, with the dummy platform backend in
 * input_fuzz_platform.cpp.
 *
 * Input format: a sequence of up to 32 packets, each `u16 little-endian length` + that many bytes
 * (a short final chunk is taken as-is). Several packets per input let the batching code
 * (mouse-move / scroll / controller-state coalescing) run. Each packet is an exact-size heap
 * vector, as stream.cpp produces, so ASan catches any read past what the client sent.
 *
 * Per-input state: a fresh stream input context per input; afterwards input::reset() releases held
 * keys/buttons, key-repeat timers are cancelled, ready tasks are drained and the retained gamepad
 * sessions are destroyed, so nothing an input sets carries into the next one. Logging is disabled
 * once (read-only after init).
 *
 * Process globals main() sets up: main.cpp creates `mail::man = std::make_shared<safe::mail_raw_t>()`
 * at startup, before any stream exists; apply_shortcut() (Ctrl+Alt+Shift+F1..F13) raises
 * mail::switch_display on it. The harness creates a fresh one per input, so a raised event does not
 * carry into the next input, and restores `display_cursor` (Ctrl+Alt+Shift+N toggles it) to its
 * globals.cpp default.
 */
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

#include <boost/log/core.hpp>

#include "src/globals.h"
#include "src/input.h"
#include "src/thread_safe.h"

namespace {
  void drain_tasks() {
    while (auto task = task_pool.pop()) {
      (*task)->run();
    }
  }
}  // namespace

extern "C" int LLVMFuzzerInitialize(int *, char ***) {
  boost::log::core::get()->set_logging_enabled(false);
  input::testing::set_platform_input(platf::input());
  // Run the queue worker synchronously from this thread instead of on task_pool's threads.
  input::testing::set_input_task_sink([](std::shared_ptr<input::input_t>) {});
  return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  // As main.cpp:247 does at startup (fresh per input: no event state crosses inputs).
  mail::man = std::make_shared<safe::mail_raw_t>();
  display_cursor = true;
  auto stream_input = input::alloc(std::make_shared<safe::mail_raw_t>(), "fuzz-client");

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
      pos = size;
      break;
    }
    std::vector<uint8_t> packet(data + pos, data + pos + len);
    pos += len;
    input::passthrough(stream_input, std::move(packet));
  }

  while (input::testing::queued_input_packet_count(stream_input) > 0) {
    input::testing::process_queued_messages(stream_input);
  }

  input::reset(stream_input);
  drain_tasks();
  input::testing::reset_keyboard_state();
  input::terminate_gamepads();
  drain_tasks();
  return 0;
}
