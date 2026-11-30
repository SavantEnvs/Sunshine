/**
 * @file mayhem/input_fuzz_platform.cpp
 * @brief Dummy platform input backend for fuzz_input_packet.
 *
 * src/input.cpp (the real ENet input-packet validator, batcher and dispatcher) talks to the OS
 * through the platf:: input API (src/platform/common.h). On Linux that is libvirtualhid/uinput,
 * which needs /dev/uinput and a display. This file is the "dummy input context": every platf::
 * input call is accepted and folded into a counter (so the calls are not optimised away), and
 * nothing touches the OS. It also defines the few globals input.cpp links against that live in
 * Sunshine TUs pulling the whole program (logging.cpp -> libdisplaydevice/FFmpeg, config.cpp ->
 * nvhttp/process/video): the severity loggers (same names, types and levels as src/logging.cpp)
 * and config::input with the defaults of src/config.cpp. src/globals.cpp is compiled as-is.
 */
#include <atomic>
#include <cstdlib>
#include <memory>
#include <vector>

#include <boost/log/common.hpp>
#include <boost/log/sources/severity_logger.hpp>

#include "src/config.h"
#include "src/platform/common.h"
#include "src/platform/virtualhid_input.h"

using namespace std::literals;

// --- src/logging.cpp globals (levels as upstream) -----------------------------------------
boost::log::sources::severity_logger<int> verbose {0};
boost::log::sources::severity_logger<int> debug {1};
boost::log::sources::severity_logger<int> info {2};
boost::log::sources::severity_logger<int> warning {3};
boost::log::sources::severity_logger<int> error {4};
boost::log::sources::severity_logger<int> fatal {5};
boost::log::sources::severity_logger<int> tests {10};

// --- src/config.cpp: config::input, upstream defaults (keyboard/mouse/controller enabled) ---
namespace config {
  input_t input {
    {
      {0x10, 0xA0},
      {0x11, 0xA2},
      {0x12, 0xA4},
    },
    -1ms,  // back_button_timeout
    500ms,  // key_repeat_delay
    std::chrono::duration<double> {1 / 24.9},  // key_repeat_period
    "auto",
    {},
    true,
    true,
    true,
    true,
    true,  // keyboard enabled
    false,  // key_rightalt_to_key_win
    true,  // mouse enabled
    true,  // controller enabled
    true,  // always send scancodes
    true,  // high resolution scrolling
    true,  // native pen/touch support
  };
}  // namespace config

// --- dummy platform input backend --------------------------------------------------------
namespace fuzz_platform {
  std::atomic<unsigned long> calls {0};

  inline void sink(long v) {
    calls.fetch_add(static_cast<unsigned long>(v) | 1, std::memory_order_relaxed);
  }
}  // namespace fuzz_platform

namespace platf {
  struct input_raw_t {
    int gamepads[MAX_GAMEPADS] {};
  };

  void freeInput(input_raw_t *input) {
    delete input;
  }

  input_t input() {
    return input_t {new input_raw_t {}};
  }

  void move_mouse(input_t &, int dx, int dy) {
    fuzz_platform::sink(dx ^ dy);
  }

  void move_mouse(input_t &, const touch_port_t &tp, int dx, int dy) {
    fuzz_platform::sink(tp.width ^ dx ^ dy);
  }

  void abs_mouse(input_t &, const touch_port_t &tp, float x, float y) {
    fuzz_platform::sink(tp.offset_x + static_cast<long>(x) + static_cast<long>(y));
  }

  void button_mouse(input_t &, int button, bool release) {
    fuzz_platform::sink(button + release);
  }

  void scroll(input_t &, int distance) {
    fuzz_platform::sink(distance);
  }

  void hscroll(input_t &, int distance) {
    fuzz_platform::sink(distance);
  }

  void keyboard_update(input_t &, uint16_t modcode, bool release, uint8_t flags, bool extended) {
    fuzz_platform::sink(modcode ^ release ^ flags ^ extended);
  }

  void gamepad_update(input_t &, int nr, const gamepad_state_t &state) {
    fuzz_platform::sink(nr ^ state.buttonFlags ^ state.lsX ^ state.rsY);
  }

  void unicode(input_t &, const char *utf8, int size) {
    long acc = size;
    for (int i = 0; i < size; ++i) {
      acc += static_cast<unsigned char>(utf8[i]);  // reads exactly what input.cpp hands over
    }
    fuzz_platform::sink(acc);
  }

  std::unique_ptr<client_input_t> allocate_client_input_context(input_t &) {
    return std::make_unique<deinit_t>();
  }

  void touch_update(client_input_t *, const touch_port_t &tp, const touch_input_t &touch) {
    fuzz_platform::sink(tp.width + touch.pointerId + touch.eventType);
  }

  void pen_update(client_input_t *, const touch_port_t &tp, const pen_input_t &pen) {
    fuzz_platform::sink(tp.height + pen.eventType + pen.toolType);
  }

  void gamepad_touch(input_t &, const gamepad_touch_t &touch) {
    fuzz_platform::sink(touch.id.globalIndex + touch.pointerId);
  }

  void gamepad_motion(input_t &, const gamepad_motion_t &motion) {
    fuzz_platform::sink(motion.id.globalIndex + motion.motionType);
  }

  void gamepad_battery(input_t &, const gamepad_battery_t &battery) {
    fuzz_platform::sink(battery.id.globalIndex + battery.state);
  }

  int alloc_gamepad(input_t &, const gamepad_id_t &id, const gamepad_arrival_t &arrival, feedback_queue_t) {
    fuzz_platform::sink(id.globalIndex + arrival.type);
    return 0;  // the virtual pad "exists", so the per-gamepad paths run
  }

  int rebind_gamepad(input_t &, const gamepad_id_t &id, feedback_queue_t) {
    fuzz_platform::sink(id.globalIndex);
    return 0;
  }

  void free_gamepad(input_t &, int nr) {
    fuzz_platform::sink(nr);
  }

  std::vector<supported_gamepad_t> &supported_gamepads(input_t *) {
    static std::vector<supported_gamepad_t> gamepads {
      {"auto", true, ""},
      {"x360", true, ""},
      {"ds4", true, ""},
      {"ds5", true, ""},
      {"switch", true, ""},
    };
    return gamepads;
  }

  namespace virtualhid {
    // Only reached from input::refresh_virtual_input() (a license-state change), never from the
    // packet path this harness drives.
    input_context_t &get_input_context(input_t &) {
      std::abort();
    }

    void input_context_t::refresh_keyboard() {
      std::abort();
    }

    void input_context_t::refresh_mouse() {
      std::abort();
    }
  }  // namespace virtualhid
}  // namespace platf
