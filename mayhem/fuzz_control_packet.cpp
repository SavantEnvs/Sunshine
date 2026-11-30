/**
 * @file mayhem/fuzz_control_packet.cpp
 * @brief libFuzzer target: Sunshine's control-stream packet handlers (src/stream.cpp).
 *
 * A connected Moonlight client sends ENet control packets (ping, loss stats, IDR request,
 * reference-frame invalidation, legacy encrypted input, and the IDX_ENCRYPTED envelope of the
 * encrypted control protocol) that stream::controlBroadcastThread's handlers parse. See
 * control_driver.h for how the input reaches them and for the per-input reset.
 */
#include "control_driver.h"

extern "C" int LLVMFuzzerInitialize(int *, char ***) {
  control_driver::init();
  return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  control_driver::run(data, size);
  return 0;
}
