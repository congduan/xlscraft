// Copyright 2026 The xlscraft Authors. All Rights Reserved.
//
// SPDX-License-Identifier: MIT
//
// Full license text: see the LICENSE file in the repository root.

#ifndef SRC_BASE_CRYPTO_H_
#define SRC_BASE_CRYPTO_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "base/binary.h"

namespace xlscraft::base {

// SHA-1 ([FIPS 180-4] §6.1). [MS-OFFCRYPTO] §2.3.5.2 uses it to derive the
// RC4 CryptoAPI key from the password and salt; this is the only digest the
// BIFF8 decryption path needs, so no general hash interface is introduced.
using Sha1Digest = std::array<uint8_t, 20>;

// Hashes the concatenation of `a` and `b` without materialising a temporary
// buffer. Key derivation hashes salt + password and then H0 + block.
Sha1Digest Sha1(Bytes a, Bytes b = {});

// Stateful RC4 ([SCHNEIER] §17.1). Crypt is symmetric and advances the
// keystream, so two consecutive calls continue the same stream: password
// verification decrypts the verifier and its hash without re-keying.
class Rc4 {
 public:
  explicit Rc4(Bytes key);

  void Crypt(std::span<uint8_t> data);

 private:
  std::array<uint8_t, 256> s_{};
  uint8_t i_ = 0;
  uint8_t j_ = 0;
};

}  // namespace xlscraft::base

#endif  // SRC_BASE_CRYPTO_H_
