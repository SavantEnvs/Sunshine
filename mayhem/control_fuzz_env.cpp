/**
 * @file mayhem/control_fuzz_env.cpp
 * @brief The host environment src/stream.cpp runs in, for fuzz_control_packet and its self-test.
 *
 * src/stream.cpp (compiled as-is, see control_driver.h) links against TUs outside the control
 * path: the config (src/config.cpp, which pulls nvhttp/process/video), the A/V capture and send
 * paths (src/video.cpp, src/audio.cpp, src/platform/linux/), the app launcher (src/process.cpp),
 * libdisplaydevice's revert, the RTSP launch-session table (src/rtsp.cpp) and the logger flush.
 * None of these run for a control packet: the driver never starts the A/V threads. This file
 * supplies them as inert definitions, plus src/config.cpp's defaults for the config the control
 * path reads (config::stream.ping_timeout). The ENet host binds to 127.0.0.1.
 */
#include <arpa/inet.h>
#include <netinet/in.h>

#include <memory>
#include <string>

#include "src/audio.h"
#include "src/config.h"
#include "src/display_device.h"
#include "src/logging.h"
#include "src/platform/common.h"
#include "src/process.h"
#include "src/rtsp.h"
#include "src/stream.h"
#include "src/video.h"

using namespace std::literals;

namespace config {
  // src/config.cpp defaults.
  video_t video {};

  stream_t stream {
    10s,  // ping_timeout
    "apps.json",
    20,  // fecPercentage
    ENCRYPTION_MODE_NEVER,  // lan_encryption_mode
    ENCRYPTION_MODE_OPPORTUNISTIC,  // wan_encryption_mode
    0,  // packetsize
    true,  // dscp_tagging
  };

  sunshine_t sunshine {
    "en",  // locale
    2,  // min_log_level
    0,  // flags
    {},  // User file
    {},  // Username
    {},  // Password
    {},  // Password Salt
    "sunshine.conf",  // config file
    {},  // cmd args
    47989,  // Base port number
    "ipv4",  // Address family
    "127.0.0.1",  // Bind address: loopback only
    "sunshine.log",  // log file
    false,  // notify_pre_releases
    true,  // system_tray
    {},  // prep commands
    {},  // csrf_allowed_origins
  };
}  // namespace config

namespace proc {
  // No application is launched; process.cpp's destructor would terminate it.
  proc_t proc;

  proc_t::~proc_t() {
  }

  int proc_t::running() {
    return 0;
  }
}  // namespace proc

namespace rtsp_stream {
  void launch_session_clear(uint32_t) {
  }
}  // namespace rtsp_stream

namespace display_device {
  void revert_configuration() {
  }
}  // namespace display_device

namespace logging {
  void log_flush() {
  }
}  // namespace logging

namespace video {
  void capture(safe::mail_t, config_t, stream::session_t *) {
  }
}  // namespace video

namespace audio {
  void capture(safe::mail_t, config_t, stream::session_t *) {
  }
}  // namespace audio

namespace lifetime {
  void debug_trap();  // src/entry_handler.h

  void debug_trap() {
  }
}  // namespace lifetime

namespace platf {
  // src/platform/linux/misc.cpp: nothing is sent on the A/V sockets (the driver starts no A/V threads).
  bool send_batch(const batched_send_info_t &) {
    return false;
  }

  bool send(send_info_t &) {
    return false;
  }

  void streaming_will_start() {
  }

  void streaming_will_stop() {
  }

  void adjust_thread_priority(thread_priority_e) {
  }

  void set_thread_name(std::string_view) {
  }

  std::unique_ptr<high_precision_timer> create_high_precision_timer() {
    return nullptr;
  }

  std::unique_ptr<deinit_t> enable_socket_qos(uintptr_t, boost::asio::ip::address &, uint16_t, qos_data_type_e, bool) {
    return nullptr;
  }

  // src/platform/linux/misc.cpp (verbatim behaviour).
  std::string from_sockaddr(const sockaddr *const ip_addr) {
    char data[INET6_ADDRSTRLEN] = {};
    auto family = ip_addr->sa_family;
    if (family == AF_INET6) {
      inet_ntop(AF_INET6, &((sockaddr_in6 *) ip_addr)->sin6_addr, data, INET6_ADDRSTRLEN);
    } else if (family == AF_INET) {
      inet_ntop(AF_INET, &((sockaddr_in *) ip_addr)->sin_addr, data, INET_ADDRSTRLEN);
    }
    return std::string {data};
  }

  std::pair<std::uint16_t, std::string> from_sockaddr_ex(const sockaddr *const ip_addr) {
    std::uint16_t port = 0;
    if (ip_addr->sa_family == AF_INET6) {
      port = ((sockaddr_in6 *) ip_addr)->sin6_port;
    } else if (ip_addr->sa_family == AF_INET) {
      port = ((sockaddr_in *) ip_addr)->sin_port;
    }
    return {port, from_sockaddr(ip_addr)};
  }
}  // namespace platf
