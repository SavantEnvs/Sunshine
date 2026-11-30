// Fuzz Sunshine's crypto wrappers (src/crypto.cpp) on the attacker-controlled data of the
// GameStream pairing handshake (src/nvhttp.cpp):
//  - the client certificate (`clientcert`, PEM after hex decoding): crypto::x509, crypto::signature,
//    crypto::pem, cert_chain_t::add/verify (as rebuild_client_cert_chain + the HTTPS verify);
//  - the client pairing secret (16-byte secret + RSA signature): crypto::verify256 against that cert
//    (clientpairingsecret);
//  - the AES-ECB `clientchallenge`/`serverchallengeresp` blobs: cipher::ecb_t::decrypt with the
//    PIN-derived key (gen_aes_key);
//  - AES-GCM tagged RTSP/control messages: cipher::gcm_t::decrypt.
// Input layout: <certificate PEM> [ '\0' <pairing secret / cipher bytes> ]. Without a NUL byte
// the whole input is used for every stage.
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "src/crypto.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  std::string_view all(reinterpret_cast<const char *>(data), size);
  auto nul = all.find('\0');
  std::string cert_pem(all.substr(0, nul));
  std::string rest(nul == std::string_view::npos ? all : all.substr(nul + 1));

  volatile size_t sink = 0;

  // clientcert -> x509 -> signature / pem / chain verify / verify256
  if (auto x = crypto::x509(cert_pem)) {
    auto sig = crypto::signature(x);
    sink = sink + sig.size();
    auto pem = crypto::pem(x);
    sink = sink + pem.size();

    crypto::cert_chain_t chain;
    if (auto trusted = crypto::x509(pem)) {
      chain.add(std::move(trusted));
    }
    if (const char *err = chain.verify(x.get())) {
      sink = sink + std::strlen(err);
    }

    if (rest.size() > 16) {
      std::string_view secret {rest.data(), 16};
      std::string_view sign {rest.data() + 16, rest.size() - 16};
      sink = sink + crypto::verify256(x, secret, sign);
    }
  }

  // private key PEM (sunshine's own key file is read the same way)
  if (auto k = crypto::pkey(cert_pem)) {
    sink = sink + crypto::pem(k).size();
  }

  // AES-ECB pairing challenges, key derived from a salt + PIN as in getservercert
  std::array<std::uint8_t, 16> salt {};
  for (size_t i = 0; i < salt.size(); ++i) {
    salt[i] = static_cast<std::uint8_t>(i * 17);
  }
  auto key = crypto::gen_aes_key(salt, "1234");
  {
    crypto::cipher::ecb_t ecb(key, false);
    std::vector<std::uint8_t> plain;
    if (ecb.decrypt(rest, plain) == 0) {
      sink = sink + plain.size();
    }
  }

  // AES-GCM tagged message (tag || ciphertext) as in rtsp.cpp / stream.cpp
  if (rest.size() >= crypto::cipher::tag_size) {
    crypto::cipher::gcm_t gcm(key, false);
    crypto::aes_t iv(12);
    std::vector<std::uint8_t> plain;
    if (gcm.decrypt(rest, plain, &iv) == 0) {
      sink = sink + plain.size();
    }
  }
  (void) sink;
  return 0;
}
