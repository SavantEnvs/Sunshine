/**
 * @file mayhem/rtsp_fuzz_env.cpp
 * @brief The host environment src/rtsp.cpp runs in, for fuzz_rtsp_cmd and its self-test.
 *
 * src/rtsp.cpp (compiled as-is, see fuzz_rtsp_cmd.cpp) reads a few values that the rest of the
 * Sunshine program owns: the config (src/config.cpp, which pulls nvhttp/process/video), the
 * encoder-probe results (src/video.cpp, FFmpeg + GPU probing), the Opus layout table
 * (src/audio.cpp, Opus + capture backends) and the stream session (src/stream.cpp, which pulls
 * libdisplaydevice and the A/V broadcast threads). This file supplies them:
 *
 * - config::stream / config::sunshine / config::video::max_stream_*: src/config.cpp's defaults.
 * - audio::stream_configs: src/audio.cpp's table, verbatim.
 * - video:: probe results: a host whose probe found H.264 and HEVC Main (active_hevc_mode 2)
 *   and no AV1 / MPEG-2 / H.263+ (mode 1 / 0), so ANNOUNCE's codec checks take both branches.
 * - nvhttp::get_codec_mode_flags(): src/nvhttp.cpp's mapping, for that probe.
 * - stream::session: a session that records the stream::config_t cmd_announce negotiated (what
 *   stream::session::alloc receives) and "starts" without opening sockets or threads. The harness
 *   stops and drops every session after each input (rtsp_stream::terminate_sessions()).
 */
#include <array>
#include <memory>
#include <string>

#include "src/audio.h"
#include "src/config.h"
#include "src/nvhttp.h"
#include "src/platform/common.h"
#include "src/rtsp.h"
#include "src/stream.h"
#include "src/video.h"

#include <moonlight-common-c/src/Limelight.h>

using namespace std::literals;

namespace config {
  // src/config.cpp defaults.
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
    {},  // Bind address
    "sunshine.log",  // log file
    false,  // notify_pre_releases
    true,  // system_tray
    {},  // prep commands
    {},  // csrf_allowed_origins
  };

  // src/config.cpp: max_stream_width/height default to 0 (no cap), so this returns false.
  bool cap_stream_resolution(int &width, int &height) {
    (void) width;
    (void) height;
    return false;
  }
}  // namespace config

namespace audio {
  constexpr auto SAMPLE_RATE = 48000;
  // src/audio.cpp, verbatim.
  const std::array<opus_stream_config_t, MAX_STREAM_CONFIG> stream_configs {{
    {SAMPLE_RATE, 2, 1, 1, platf::speaker::map_stereo.data(), 96000},
    {SAMPLE_RATE, 2, 1, 1, platf::speaker::map_stereo.data(), 512000},
    {SAMPLE_RATE, 6, 4, 2, platf::speaker::map_surround51.data(), 256000},
    {SAMPLE_RATE, 6, 6, 0, platf::speaker::map_surround51.data(), 1536000},
    {SAMPLE_RATE, 8, 5, 3, platf::speaker::map_surround71.data(), 450000},
    {SAMPLE_RATE, 8, 8, 0, platf::speaker::map_surround71.data(), 2048000},
  }};
}  // namespace audio

namespace video {
  int active_hevc_mode = 2;
  int active_av1_mode = 1;
  bool last_encoder_probe_supported_ref_frames_invalidation = true;

  probed_codec_modes_t &probed_codec_modes() {
    static probed_codec_modes_t modes {true, 0, 0};
    return modes;
  }
}  // namespace video

namespace nvhttp {
  uint32_t get_codec_mode_flags() {
    // src/nvhttp.cpp for the probe above: H.264, HEVC Main (active_hevc_mode 2), no AV1.
    uint32_t flags = video::probed_codec_modes().h264 ? SCM_H264 : 0;
    if (video::active_hevc_mode >= 2) {
      flags |= SCM_HEVC;
    }
    if (video::active_av1_mode >= 2) {
      flags |= SCM_AV1_MAIN8;
    }
    return flags;
  }
}  // namespace nvhttp

namespace platf {
  // src/platform/linux/misc.cpp: no pen/touch or controller-touch passthrough on this host.
  platform_caps::caps_t get_capabilities() {
    return 0;
  }

  // Only rtsp_stream::start() (the server loop the harness does not run) names its thread.
  void set_thread_name(std::string_view) {
  }
}  // namespace platf

namespace stream {
  // The config of the most recent session cmd_announce allocated (mayhem/selftest_rtsp.cpp).
  config_t fuzz_last_config {};

  struct session_t {
    config_t config;
    std::string client_cert;
    session::state_e state = session::state_e::STOPPED;
  };

  namespace session {
    std::shared_ptr<session_t> alloc(config_t &config, rtsp_stream::launch_session_t &launch_session) {
      auto s = std::make_shared<session_t>();
      s->config = config;
      fuzz_last_config = config;  // write-only for the harness; read by the self-test
      s->client_cert = launch_session.client_cert;
      return s;
    }

    int start(session_t &session, const std::string &) {
      session.state = state_e::RUNNING;
      return 0;
    }

    void stop(session_t &session) {
      session.state = state_e::STOPPING;
    }

    void join(session_t &session) {
      session.state = state_e::STOPPED;
    }

    state_e state(session_t &session) {
      return session.state;
    }

    const std::string &client_cert(session_t &session) {
      return session.client_cert;
    }
  }  // namespace session

}  // namespace stream
