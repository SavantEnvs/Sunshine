// Fuzz Sunshine's hexadecimal decoders (src/utility.h), which decode attacker-supplied
// GameStream query arguments in nvhttp.cpp: `salt` (from_hex<array<uint8_t,16>>, rev),
// `rikey` (from_hex_vec, rev), `rikeyid`/`appid`-style values, and the pairing
// `clientchallenge`/`serverchallengeresp`/`clientpairingsecret`/`clientcert` hex blobs.
// Each input is copied into an exact-size heap buffer so ASan sees any read before
// data() or past data()+size() (the decoders walk the text backwards).
//
// The same target also covers util::from_view / util::from_chars, the decimal decoder that
// parses attacker-supplied numbers in the RTSP ANNOUNCE SDP attributes (rtsp.cpp:
// x-nv-video[0].*, x-nv-vqos[0].*, x-nv-aqos.* ...). from_view is a ~10-line loop that
// saturates in seconds on its own, so it shares this target: an input that starts with '#'
// sends the rest of the bytes to from_view; every other input goes to the hex decoders whole.
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>

#include "src/utility.h"

static int fuzz_from_view(const uint8_t *data, size_t size) {
  // Exact-size heap copy, like the string_views rtsp.cpp builds over the SDP payload.
  std::unique_ptr<char[]> exact(new char[size ? size : 1]);
  if (size) {
    std::memcpy(exact.get(), data, size);
  }
  volatile std::int64_t v = util::from_view(std::string_view(exact.get(), size));
  (void) v;
  return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size >= 1 && data[0] == '#') {
    return fuzz_from_view(data + 1, size - 1);
  }
  // from_hex_vec takes a std::string; nvhttp passes the query argument as-is.
  std::string s(reinterpret_cast<const char *>(data), size);

  std::unique_ptr<char[]> exact(new char[size ? size : 1]);
  if (size) {
    std::memcpy(exact.get(), data, size);
  }
  std::string_view view(exact.get(), size);

  volatile uint64_t sink = 0;

  auto u32 = util::from_hex<std::uint32_t>(view);
  sink = sink + u32;
  auto u64 = util::from_hex<std::uint64_t>(view, true);
  sink = sink + u64;
  auto salt = util::from_hex<std::array<std::uint8_t, 16>>(view, true);
  sink = sink + salt[0] + salt[15];

  auto bytes = util::from_hex_vec(s, true);
  auto bytes_fwd = util::from_hex_vec(s, false);
  sink = sink + bytes.size() + bytes_fwd.size();

  // Re-encode what was decoded, as nvhttp does for its responses.
  auto encoded = util::hex_vec(bytes, true);
  sink = sink + encoded.size();
  auto h = util::hex(u32);
  sink = sink + h.to_string_view().size();
  (void) sink;
  return 0;
}
