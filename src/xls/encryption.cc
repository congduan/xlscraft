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

#include "xls/encryption.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/binary.h"
#include "base/crypto.h"
#include "xls/record_codes.h"

namespace xlscraft::xls {
namespace {

using base::Bytes;

// FILEPASS ([MS-XLS] §2.4.117): wEncryptionType 0x0000 selects XOR
// obfuscation, 0x0001 selects RC4. An RC4 payload starts with
// EncryptionVersionInfo ([MS-OFFCRYPTO] §2.1.4): vMajor 0x0001 selects the
// basic RC4 header (§2.3.6.1); 0x0002..0x0004 select the RC4 CryptoAPI header
// (§2.3.5.1).
constexpr size_t kFilePassTypeOffset = 0;
constexpr size_t kFilePassVersionMajorOffset = 2;
constexpr size_t kFilePassVersionMinorOffset = 4;
constexpr size_t kFilePassXorMinSize =
    6;  // wEncryptionType (2) + XORObfuscation (4)
constexpr size_t kFilePassRc4MinSize = 6;  // version major + minor
constexpr uint16_t kFilePassXor = 0x0000;
constexpr uint16_t kFilePassRc4 = 0x0001;
constexpr uint16_t kRc4BasicMajor = 0x0001;
constexpr uint16_t kRc4BasicMinor = 0x0001;
constexpr uint16_t kRc4CryptoApiMajorMin = 0x0002;
constexpr uint16_t kRc4CryptoApiMajorMax = 0x0004;
constexpr uint16_t kRc4CryptoApiMinor = 0x0002;

// RC4 CryptoAPI header ([MS-OFFCRYPTO] §2.3.5.1): after wEncryptionType and
// EncryptionVersionInfo, a flags dword, a header size, the EncryptionHeader
// and EncryptionVerifier. Offsets match real BIFF8 files, where the header
// size covers the EncryptionHeader body only.
constexpr size_t kFilePassHeaderSizeOffset = 10;
constexpr size_t kFilePassHeaderOffset = 14;
constexpr size_t kEncryptionHeaderMinSize = 32;
constexpr size_t kEncryptionHeaderFlagsOffset = 0;
constexpr size_t kEncryptionHeaderAlgIdOffset = 8;
constexpr size_t kEncryptionHeaderAlgHashOffset = 12;
constexpr size_t kEncryptionHeaderKeySizeOffset = 16;
constexpr uint32_t kAlgIdRc4 = 0x00006801;
constexpr uint32_t kAlgIdHashSha1 = 0x00008004;
// [MS-OFFCRYPTO] §2.3.5.1: fCryptoAPI is the only supported header flavour.
constexpr uint32_t kHeaderFlagCryptoApi = 0x00000004;
constexpr uint32_t kDefaultKeyBits = 40;
constexpr uint32_t kMaxKeyBits = 128;
constexpr uint32_t kKeyBitsMultiple = 8;

// EncryptionVerifier ([MS-OFFCRYPTO] §2.3.4.5).
constexpr size_t kVerifierSaltSizeOffset = 0;
constexpr size_t kVerifierSaltOffset = 4;
constexpr size_t kVerifierValueOffset = 20;
constexpr size_t kVerifierHashSizeOffset = 36;
constexpr size_t kVerifierHashOffset = 40;
constexpr size_t kVerifierMinSize = 60;
constexpr uint32_t kSaltSize = 16;
constexpr uint32_t kSha1Size = 20;

// The key block is re-derived at every 1024-byte boundary of the stream
// ([MS-XLS] §2.2.10), starting at offset zero.
constexpr size_t kKeyBlockSize = 1024;

// Records whose payload stays plaintext although the keystream still
// advances. Record headers are never encrypted; BoundSheet8 additionally
// keeps lbPlyPos ([MS-XLS] §2.2.10).
bool IsPlaintextRecord(uint16_t id) {
  switch (id) {
    case kRecBof:
    case kRecFilePass:
    case kRecUserExcl:
    case kRecFileLock:
    case kRecInterfaceHdr:
    case kRecRrdInfo:
    case kRecRrdHead:
      return true;
    default:
      return false;
  }
}

// Encodes UTF-8 as UTF-16LE for the password hash. Invalid sequences become
// U+FFFD, matching the replacement policy used elsewhere in the parser.
std::vector<uint8_t> Utf16Le(std::string_view text) {
  std::vector<uint8_t> out;
  out.reserve(text.size() * 2);
  size_t i = 0;
  while (i < text.size()) {
    const auto lead = static_cast<uint8_t>(text[i]);
    uint32_t code_point = 0;
    size_t length = 0;
    if (lead < 0x80) {
      code_point = lead;
      length = 1;
    } else if ((lead & 0xE0) == 0xC0) {
      code_point = lead & 0x1F;
      length = 2;
    } else if ((lead & 0xF0) == 0xE0) {
      code_point = lead & 0x0F;
      length = 3;
    } else if ((lead & 0xF8) == 0xF0) {
      code_point = lead & 0x07;
      length = 4;
    } else {
      code_point = 0xFFFD;
      length = 1;
    }
    if (length > 1) {
      bool valid = i + length <= text.size();
      for (size_t k = 1; valid && k < length; ++k) {
        const auto continuation = static_cast<uint8_t>(text[i + k]);
        if ((continuation & 0xC0) != 0x80) {
          valid = false;
          break;
        }
        code_point = (code_point << 6) | (continuation & 0x3F);
      }
      if (!valid || (length == 2 && code_point < 0x80) ||
          (length == 3 && code_point < 0x800) ||
          (length == 4 && code_point < 0x10000) || code_point > 0x10FFFF ||
          (code_point >= 0xD800 && code_point <= 0xDFFF)) {
        code_point = 0xFFFD;
        length = 1;
      }
    }
    if (code_point >= 0x10000) {
      code_point -= 0x10000;
      const uint32_t high = 0xD800 + (code_point >> 10);
      const uint32_t low = 0xDC00 + (code_point & 0x3FF);
      out.push_back(static_cast<uint8_t>(high));
      out.push_back(static_cast<uint8_t>(high >> 8));
      out.push_back(static_cast<uint8_t>(low));
      out.push_back(static_cast<uint8_t>(low >> 8));
    } else {
      out.push_back(static_cast<uint8_t>(code_point));
      out.push_back(static_cast<uint8_t>(code_point >> 8));
    }
    i += length;
  }
  return out;
}

std::expected<Rc4CryptoApiInfo, Error> ParseCryptoApiInfo(Bytes data,
                                                          size_t offset) {
  if (data.size() < kFilePassHeaderOffset) {
    return std::unexpected(
        ErrorAt("FILEPASS RC4 CryptoAPI header is too short", offset));
  }
  const uint32_t header_size = base::U32(data, kFilePassHeaderSizeOffset);
  if (header_size < kEncryptionHeaderMinSize ||
      header_size > data.size() - kFilePassHeaderOffset) {
    return std::unexpected(
        ErrorAt("FILEPASS RC4 CryptoAPI header is out of bounds", offset));
  }
  const Bytes header = data.subspan(kFilePassHeaderOffset, header_size);
  // [MS-OFFCRYPTO] §2.3.5.1: fCryptoAPI must be set; no other header flavour
  // is defined for BIFF8.
  if ((base::U32(header, kEncryptionHeaderFlagsOffset) &
       kHeaderFlagCryptoApi) == 0) {
    return std::unexpected(
        ErrorAt("FILEPASS RC4 CryptoAPI header is not fCryptoAPI", offset));
  }
  if (base::U32(header, kEncryptionHeaderAlgIdOffset) != kAlgIdRc4) {
    return std::unexpected(
        ErrorAt("FILEPASS RC4 CryptoAPI AlgID is not RC4", offset));
  }
  // §2.3.5.1 pins AlgIDHash to SHA-1; §2.3.2's AlgIDHash=0 alias applies
  // only to the generic EncryptionHeader and is overridden here.
  if (base::U32(header, kEncryptionHeaderAlgHashOffset) != kAlgIdHashSha1) {
    return std::unexpected(
        ErrorAt("FILEPASS RC4 CryptoAPI AlgIDHash is not SHA-1", offset));
  }

  Rc4CryptoApiInfo info;
  info.key_bits = base::U32(header, kEncryptionHeaderKeySizeOffset);
  if (info.key_bits == 0) {
    info.key_bits = kDefaultKeyBits;
  }
  if (info.key_bits < kDefaultKeyBits || info.key_bits > kMaxKeyBits ||
      info.key_bits % kKeyBitsMultiple != 0) {
    return std::unexpected(
        ErrorAt("FILEPASS RC4 CryptoAPI key size is invalid", offset));
  }

  const Bytes verifier = data.subspan(kFilePassHeaderOffset + header_size);
  if (verifier.size() < kVerifierMinSize) {
    return std::unexpected(
        ErrorAt("FILEPASS RC4 CryptoAPI verifier is too short", offset));
  }
  if (base::U32(verifier, kVerifierSaltSizeOffset) != kSaltSize) {
    return std::unexpected(
        ErrorAt("FILEPASS RC4 CryptoAPI salt is not 16 bytes", offset));
  }
  for (size_t i = 0; i < info.salt.size(); ++i) {
    info.salt[i] = verifier[kVerifierSaltOffset + i];
    info.encrypted_verifier[i] = verifier[kVerifierValueOffset + i];
  }
  if (base::U32(verifier, kVerifierHashSizeOffset) != kSha1Size) {
    return std::unexpected(
        ErrorAt("FILEPASS RC4 CryptoAPI verifier hash is not SHA-1", offset));
  }
  for (size_t i = 0; i < info.encrypted_verifier_hash.size(); ++i) {
    info.encrypted_verifier_hash[i] = verifier[kVerifierHashOffset + i];
  }
  return info;
}

}  // namespace

std::expected<std::optional<FilePassInfo>, Error> ScanFilePass(Bytes stream) {
  RecordStream records(stream);
  for (;;) {
    auto next = records.Next();
    if (!next || !next->has_value()) {
      return std::optional<FilePassInfo>{};  // malformed: main loop reports
    }
    const Record& rec = **next;
    if (rec.id == kRecEof) {
      return std::optional<FilePassInfo>{};
    }
    if (rec.id != kRecFilePass) {
      continue;
    }
    if (rec.data.size() < 2) {
      return std::unexpected(ErrorAt("FILEPASS record too short", rec.offset));
    }
    FilePassInfo info;
    const uint16_t encryption_type = base::U16(rec.data, kFilePassTypeOffset);
    if (encryption_type == kFilePassXor) {
      if (rec.data.size() < kFilePassXorMinSize) {
        return std::unexpected(
            ErrorAt("FILEPASS XORObfuscation is too short", rec.offset));
      }
      info.family = EncryptionFamily::kXor;
      return std::optional<FilePassInfo>{info};
    }
    if (encryption_type != kFilePassRc4) {
      return std::unexpected(
          ErrorAt(std::format("unknown FILEPASS wEncryptionType 0x{:04X}",
                              encryption_type),
                  rec.offset));
    }
    if (rec.data.size() < kFilePassRc4MinSize) {
      return std::unexpected(
          ErrorAt("FILEPASS RC4 header is too short", rec.offset));
    }
    info.version_major = base::U16(rec.data, kFilePassVersionMajorOffset);
    info.version_minor = base::U16(rec.data, kFilePassVersionMinorOffset);
    if (info.version_major != kRc4BasicMajor &&
        (info.version_major < kRc4CryptoApiMajorMin ||
         info.version_major > kRc4CryptoApiMajorMax)) {
      return std::unexpected(
          ErrorAt(std::format("unknown FILEPASS RC4 version 0x{:04X}.0x{:04X}",
                              info.version_major, info.version_minor),
                  rec.offset));
    }
    // [MS-OFFCRYPTO] §2.3.6.1 pins basic RC4 at 1.1 and §2.3.5.1 pins RC4
    // CryptoAPI at major 2..4 with minor 2; reject mismatched minor versions.
    const bool basic = info.version_major == kRc4BasicMajor;
    const bool minor_ok = basic ? info.version_minor == kRc4BasicMinor
                                : info.version_minor == kRc4CryptoApiMinor;
    if (!minor_ok) {
      return std::unexpected(
          ErrorAt(std::format("unknown FILEPASS RC4 version 0x{:04X}.0x{:04X}",
                              info.version_major, info.version_minor),
                  rec.offset));
    }
    if (basic) {
      info.family = EncryptionFamily::kRc4Basic;
      return std::optional<FilePassInfo>{info};
    }
    auto crypto = ParseCryptoApiInfo(rec.data, rec.offset);
    if (!crypto) {
      return std::unexpected(std::move(crypto.error()));
    }
    info.family = EncryptionFamily::kRc4CryptoApi;
    info.crypto_api = *crypto;
    return std::optional<FilePassInfo>{info};
  }
}

Rc4CryptoApiKey DeriveRc4CryptoApiKey(const Rc4CryptoApiInfo& info,
                                      std::string_view password,
                                      uint32_t block) {
  const std::vector<uint8_t> password_bytes = Utf16Le(password);
  Rc4CryptoApiKey result;
  result.password_hash = base::Sha1(
      info.salt, Bytes(password_bytes.data(), password_bytes.size()));

  std::array<uint8_t, 4> block_bytes{
      static_cast<uint8_t>(block), static_cast<uint8_t>(block >> 8),
      static_cast<uint8_t>(block >> 16), static_cast<uint8_t>(block >> 24)};
  result.block_hash = base::Sha1(result.password_hash, block_bytes);

  // [MS-OFFCRYPTO] §2.3.5.2: first keyLength bits of Hfinal, except that a
  // 40-bit key is the first 40 bits followed by 88 zero bits.
  if (info.key_bits == kDefaultKeyBits) {
    result.key_size = result.key.size();
    std::copy_n(result.block_hash.begin(), 5, result.key.begin());
  } else {
    result.key_size = info.key_bits / kKeyBitsMultiple;
    std::copy_n(result.block_hash.begin(), result.key_size, result.key.begin());
  }
  return result;
}

bool VerifyRc4CryptoApiPassword(const Rc4CryptoApiInfo& info,
                                std::string_view password) {
  const Rc4CryptoApiKey derived = DeriveRc4CryptoApiKey(info, password, 0);
  base::Rc4 rc4(Bytes(derived.key.data(), derived.key_size));
  std::array<uint8_t, 16> verifier = info.encrypted_verifier;
  std::array<uint8_t, 20> verifier_hash = info.encrypted_verifier_hash;
  // The same RC4 stream covers both fields ([MS-OFFCRYPTO] §2.3.4.5).
  rc4.Crypt(verifier);
  rc4.Crypt(verifier_hash);
  return base::Sha1(verifier) == verifier_hash;
}

std::expected<std::vector<uint8_t>, Error> DecryptRc4CryptoApi(
    Bytes stream, const Rc4CryptoApiInfo& info, std::string_view password) {
  std::vector<uint8_t> buffer(stream.begin(), stream.end());
  std::vector<uint8_t> encrypted(stream.size(), 0);

  size_t pos = 0;
  while (pos < stream.size()) {
    if (stream.size() - pos < kRecordHeaderSize) {
      break;  // Trailing padding is not part of any record.
    }
    const uint16_t id = base::U16(stream, pos);
    const size_t payload_size = base::U16(stream, pos + 2);
    const size_t payload = pos + kRecordHeaderSize;
    if (payload_size > stream.size() - payload) {
      return std::unexpected(
          ErrorAt("truncated record in encrypted workbook", pos));
    }
    size_t start = payload;
    size_t size = payload_size;
    if (IsPlaintextRecord(id)) {
      size = 0;
    } else if (id == kRecBoundSheet) {
      if (size < 4) {
        return std::unexpected(ErrorAt("BOUNDSHEET record too short", pos));
      }
      start += 4;
      size -= 4;
    }
    for (size_t i = start; i < start + size; ++i) {
      encrypted[i] = 1;
      buffer[i] = stream[i];
    }
    pos = payload + payload_size;
  }

  for (size_t i = 0; i < buffer.size(); ++i) {
    if (encrypted[i] == 0) {
      buffer[i] = 0;
    }
  }
  for (size_t offset = 0; offset < buffer.size(); offset += kKeyBlockSize) {
    const auto block = static_cast<uint32_t>(offset / kKeyBlockSize);
    const Rc4CryptoApiKey derived =
        DeriveRc4CryptoApiKey(info, password, block);
    base::Rc4 rc4(Bytes(derived.key.data(), derived.key_size));
    rc4.Crypt(
        std::span<uint8_t>(buffer.data() + offset,
                           std::min(kKeyBlockSize, buffer.size() - offset)));
  }
  for (size_t i = 0; i < buffer.size(); ++i) {
    if (encrypted[i] == 0) {
      buffer[i] = stream[i];
    }
  }
  return buffer;
}

}  // namespace xlscraft::xls
