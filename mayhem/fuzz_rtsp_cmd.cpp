/**
 * @file mayhem/fuzz_rtsp_cmd.cpp
 * @brief libFuzzer target: Sunshine's RTSP server and its cmd_* handlers (src/rtsp.cpp).
 *
 * A Moonlight client opens the RTSP connection on port 48010 before any stream exists; Sunshine's
 * rtsp_stream::socket_t reads the request, parses it (moonlight-common-c parseRtspMessage),
 * honours Content-length across reads and dispatches it to cmd_option / cmd_describe /
 * cmd_setup / cmd_announce / cmd_play (or the 404 handler). cmd_announce parses the SDP body into
 * the stream configuration. See rtsp_cmd_driver.h for how the input reaches them and for the
 * per-input reset.
 */
#include "rtsp_cmd_driver.h"

extern "C" int LLVMFuzzerInitialize(int *, char ***) {
  rtsp_cmd_driver::init();
  return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  (void) rtsp_cmd_driver::run(data, size);
  return 0;
}
