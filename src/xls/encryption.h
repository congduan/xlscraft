// Copyright 2026 The xlscraft Authors. All Rights Reserved.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//      http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#ifndef SRC_XLS_ENCRYPTION_H_
#define SRC_XLS_ENCRYPTION_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string_view>
#include <vector>

#include "base/binary.h"
#include "xls/record.h"

namespace xlscraft::xls {

// Encryption family selected by FILEPASS ([MS-XLS] §2.4.117).
enum class EncryptionFamily {
  kXor,
  kRc4Basic,
  kRc4CryptoApi,
};

// RC4 CryptoAPI parameters from EncryptionHeader/EncryptionVerifier
// ([MS-OFFCRYPTO] §2.3.5.1). Only the fields decryption needs are kept; the
// CSP name and provider type do not affect the algorithm.
struct Rc4CryptoApiInfo {
  uint32_t key_bits = 0;
  std::array<uint8_t, 16> salt{};
  std::array<uint8_t, 16> encrypted_verifier{};
  std::array<uint8_t, 20> encrypted_verifier_hash{};
};

struct FilePassInfo {
  EncryptionFamily family = EncryptionFamily::kXor;
  uint16_t version_major = 0;
  uint16_t version_minor = 0;
  Rc4CryptoApiInfo crypto_api;  // Meaningful for kRc4CryptoApi only.
};

// One RC4 CryptoAPI key derivation result ([MS-OFFCRYPTO] §2.3.5.2).
// Exposing H0/Hfinal keeps the derivation testable against published vectors.
struct Rc4CryptoApiKey {
  std::array<uint8_t, 20> password_hash{};  // H0 = SHA1(salt + password)
  std::array<uint8_t, 20> block_hash{};     // Hfinal = SHA1(H0 + block)
  std::array<uint8_t, 16> key{};            // RC4 key (40-bit pads to 16)
  size_t key_size = 0;
};

// Scans the globals substream up to its EOF for FILEPASS. nullopt means the
// workbook is not encrypted. A present record is classified and, for RC4
// CryptoAPI, its header and verifier are validated.
std::expected<std::optional<FilePassInfo>, Error> ScanFilePass(
    base::Bytes stream);

// Derives the RC4 key for `block` ([MS-OFFCRYPTO] §2.3.5.2). The password is
// UTF-8 at the API boundary and is encoded as UTF-16LE before hashing.
Rc4CryptoApiKey DeriveRc4CryptoApiKey(const Rc4CryptoApiInfo& info,
                                      std::string_view password,
                                      uint32_t block);

// Verifies the password by decrypting EncryptionVerifier with the block-0 key
// and comparing SHA1(verifier) with the decrypted verifier hash.
bool VerifyRc4CryptoApiPassword(const Rc4CryptoApiInfo& info,
                                std::string_view password);

// Returns a decrypted copy of the Workbook stream. The 1024-byte key blocks
// run over the whole stream from offset zero; record headers and unencrypted
// records consume keystream but keep their plaintext bytes ([MS-XLS] §2.2.10).
std::expected<std::vector<uint8_t>, Error> DecryptRc4CryptoApi(
    base::Bytes stream, const Rc4CryptoApiInfo& info,
    std::string_view password);

}  // namespace xlscraft::xls

#endif  // SRC_XLS_ENCRYPTION_H_
