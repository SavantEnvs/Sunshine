// Known-answer tests for the Sunshine code the fuzz targets cover: the hex/decimal decoders in
// src/utility.h, the RTSP parser/serializer Sunshine compiles from moonlight-common-c, and the
// crypto wrappers in src/crypto.cpp. Built with normal flags by build.sh; run by test.sh.
// Prints one "PASS <name>" / "FAIL <name>" line per check.
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "src/crypto.h"
#include "src/utility.h"

extern "C" {
#include "Rtsp.h"
}

static int failures = 0;

static void check(const char *name, bool ok) {
  std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
  if (!ok) {
    ++failures;
  }
}

int main() {
  using namespace std::literals;

  check("from_hex_u32", util::from_hex<std::uint32_t>("DEADBEEF"sv) == 0xDEADBEEFu);
  check("from_hex_u32_lower_spaced", util::from_hex<std::uint32_t>("de ad be ef"sv) == 0xDEADBEEFu);
  check("from_hex_u32_truncates", util::from_hex<std::uint32_t>("1122334455"sv) == 0x22334455u);
  check("from_hex_u32_odd_digits", util::from_hex<std::uint32_t>("abc"sv) == 0xABCu);
  check("from_hex_empty", util::from_hex<std::uint32_t>(""sv) == 0u);
  {
    auto salt = util::from_hex<std::array<std::uint8_t, 16>>("000102030405060708090a0b0c0d0e0f"sv, true);
    bool ok = true;
    for (int i = 0; i < 16; ++i) {
      ok = ok && salt[i] == i;
    }
    check("from_hex_salt_rev", ok);
  }
  check("from_hex_vec_rev", util::from_hex_vec("414243", true) == "ABC");
  check("from_hex_vec_fwd", util::from_hex_vec("414243", false) == "CBA");
  check("hex_vec_rev", util::hex_vec("ABC"s, true) == "414243");
  check("hex_u32", util::hex(std::uint32_t {0x01020304}).to_string() == "01020304");
  check("from_view_pos", util::from_view("12345"sv) == 12345);
  check("from_view_neg", util::from_view("-42"sv) == -42);
  check("from_view_empty", util::from_view(""sv) == 0);

  {
    char req[] = "OPTIONS rtsp://10.0.0.1:48010 RTSP/1.0\r\nCSeq: 7\r\nX-GS-ClientVersion: 14\r\n\r\n";
    RTSP_MESSAGE m {};
    int rc = parseRtspMessage(&m, req, (int) std::strlen(req));
    check("rtsp_parse_ok", rc == RTSP_ERROR_SUCCESS);
    if (rc == RTSP_ERROR_SUCCESS) {
      check("rtsp_type", m.type == TYPE_REQUEST);
      check("rtsp_command", std::strcmp(m.message.request.command, "OPTIONS") == 0);
      check("rtsp_target", std::strcmp(m.message.request.target, "rtsp://10.0.0.1:48010") == 0);
      check("rtsp_cseq", m.sequenceNumber == 7);
      char key[] = "X-GS-ClientVersion";
      char *v = getOptionContent(m.options, key);
      check("rtsp_option", v && std::strcmp(v, "14") == 0);
      int len = 0;
      char *out = serializeRtspMessage(&m, &len);
      std::string s = out ? std::string(out, len) : std::string();
      check("rtsp_serialize", s.rfind("OPTIONS rtsp://10.0.0.1:48010 RTSP/1.0\r\n", 0) == 0 && s.find("CSeq: 7\r\n") != std::string::npos && s.find("X-GS-ClientVersion: 14\r\n") != std::string::npos);
      std::free(out);
      freeMessage(&m);
    }
    char bad[] = "garbage";
    RTSP_MESSAGE m2 {};
    int rc2 = parseRtspMessage(&m2, bad, (int) std::strlen(bad));
    check("rtsp_reject_garbage", rc2 != RTSP_ERROR_SUCCESS);
    if (rc2 == RTSP_ERROR_SUCCESS) {
      freeMessage(&m2);
    }
  }

  {
    auto h = crypto::hash("abc"sv);
    check("sha256_abc", util::hex_vec(h, true) == "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD");
  }
  {
    std::array<std::uint8_t, 16> salt {};
    auto key = crypto::gen_aes_key(salt, "1234"sv);
    check("aes_key_len", key.size() == 16);
    crypto::cipher::ecb_t ecb(key, false);
    std::vector<std::uint8_t> c, p;
    std::string msg = "0123456789abcdef0123456789abcdef";
    bool ok = ecb.encrypt(msg, c) == 0 && c.size() == 32 && std::string((char *) c.data(), c.size()) != msg;
    ok = ok && ecb.decrypt(std::string_view((char *) c.data(), c.size()), p) == 0 && std::string((char *) p.data(), p.size()) == msg;
    check("aes_ecb_roundtrip", ok);
  }
  {
    auto creds = crypto::gen_creds("selftest"sv, 2048);
    auto x = crypto::x509(creds.x509);
    auto k = crypto::pkey(creds.pkey);
    check("x509_parse", (bool) x && (bool) k);
    if (x && k) {
      check("x509_pem_roundtrip", crypto::pem(x) == creds.x509);
      check("x509_signature", crypto::signature(x).size() == 256);
      auto sig = crypto::sign256(k, "hello"sv);
      std::string_view sv((const char *) sig.data(), sig.size());
      check("verify256_good", crypto::verify256(x, "hello"sv, sv));
      check("verify256_bad", !crypto::verify256(x, "hellp"sv, sv));
      crypto::cert_chain_t chain;
      chain.add(crypto::x509(creds.x509));
      check("cert_chain_self", chain.verify(x.get()) == nullptr);
    }
    check("x509_reject_garbage", !crypto::x509("not a certificate"sv));
  }

  std::printf("SELFTEST failures=%d\n", failures);
  return failures ? 1 : 0;
}
