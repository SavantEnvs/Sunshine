// Fuzz the RTSP message parser Sunshine runs on every message a client sends to its RTSP
// server (src/rtsp.cpp: parseRtspMessage on the decrypted plaintext or on the socket's
// msg_buf), then do what rtsp.cpp does with a parsed message: look up options
// (getOptionContent for CSeq/Session/Transport...), walk the option list (print_msg),
// serialize it (serializeRtspMessage, used for responses) and free it (freeMessage).
// The parser is moonlight-common-c's RtspParser.c, which Sunshine compiles into itself.
// As at rtsp.cpp:258, the buffer is an exact-size heap copy (no added NUL terminator).
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "Rtsp.h"
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size > 0x7fffffff) {
    return -1;  // parseRtspMessage takes an int length (rtsp.cpp casts the size to int)
  }
  char *buf = static_cast<char *>(std::malloc(size ? size : 1));
  if (size) {
    std::memcpy(buf, data, size);
  }

  RTSP_MESSAGE msg {};
  if (parseRtspMessage(&msg, buf, static_cast<int>(size)) == RTSP_ERROR_SUCCESS) {
    static char keys[][32] = {"CSeq", "Session", "Transport", "Content-type", "X-GS-ClientVersion", "Host"};
    volatile size_t sink = 0;
    for (auto &k : keys) {
      if (char *v = getOptionContent(msg.options, k)) {
        sink = sink + std::strlen(v);
      }
    }
    for (POPTION_ITEM opt = msg.options; opt; opt = opt->next) {
      sink = sink + std::strlen(opt->option) + std::strlen(opt->content);
    }
    if (msg.payload) {
      sink = sink + static_cast<size_t>(msg.payloadLength);
    }
    int len = 0;
    if (char *out = serializeRtspMessage(&msg, &len)) {
      sink = sink + static_cast<size_t>(len);
      std::free(out);
    }
    (void) sink;
    freeMessage(&msg);
  }
  std::free(buf);
  return 0;
}
