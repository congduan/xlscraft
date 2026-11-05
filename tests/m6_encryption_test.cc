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

// M6: FILEPASS ([MS-XLS] §2.4.117) classification and RC4 CryptoAPI
// decryption ([MS-OFFCRYPTO] §2.3.5). The encrypted golden stream below is
// synthetic: its records were assembled by the tests and encrypted with an
// independent Python implementation, so no Excel-generated asset is checked
// in. The password, salt and verifier values come from a public
// msoffcrypto-tool fixture and carry no document content.

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/crypto.h"
#include "model/workbook.h"
#include "tests/xls_test_util.h"
#include "xls/encryption.h"
#include "xls/record_codes.h"
#include "xls/workbook_parser.h"

namespace xlscraft::xls {
namespace {

using test::Bof;
using test::BoundSheetCompressed;
using test::Bytes;
using test::NumberCell;
using test::Put16;
using test::Put32;
using test::Rec;
using test::SheetBof;

// FILEPASS wEncryptionType ([MS-XLS] §2.4.117).
constexpr uint16_t kFilePassXor = 0x0000;
constexpr uint16_t kFilePassRc4 = 0x0001;

// First two bytes of an RC4 encryptionInfo (EncryptionVersionInfo.vMajor):
// 0x0001 is the basic RC4 header ([MS-OFFCRYPTO] §2.3.6.1); 0x0002..0x0004
// are the RC4 CryptoAPI header ([MS-OFFCRYPTO] §2.3.5.1).
constexpr uint16_t kRc4BasicMajor = 0x0001;
constexpr uint16_t kRc4CryptoApiMajor = 0x0002;
constexpr uint16_t kRc4Minor = 0x0002;

// Password and encryption parameters of the public msoffcrypto-tool fixture.
constexpr char kPassword[] = "Password1234_";

// 200-byte FILEPASS payload of that fixture: wEncryptionType 0x0001,
// version 4.2, RC4/128-bit, 16-byte salt and the SHA-1 verifier.
constexpr std::string_view kGoldenFilePassHex =
    "0100040002000c0000007e0000000c0000000000000001680000048000008000000001"
    "00000000000000000000004d006900630072006f0073006f0066007400200045006e00"
    "680061006e006300650064002000430072007900700074006f00670072006100700068"
    "00690063002000500072006f00760069006400650072002000760031002e0030000000"
    "10000000ff6b27f7b025eb08a8aca2c4477cc064b948eea818830e56ce56a60c822e7c"
    "b31400000055bb40447d2bae6b938d9ff54366053628abc435";

// Synthetic encrypted Workbook stream: globals BOF, the golden FILEPASS,
// BoundSheet "S", a filler record, EOF, then a worksheet with NUMBER A1 = 42.
// The sheet offset is part of the plaintext BoundSheet record.
constexpr std::string_view kGoldenEncryptedHex =
    "0908100000060500bb0dcd0700000000000000002f00c8000100040002000c0000007e00"
    "00000c000000000000000168000004800000800000000100000000000000000000004d00"
    "6900630072006f0073006f0066007400200045006e00680061006e006300650064002000"
    "430072007900700074006f0067007200610070006800690063002000500072006f007600"
    "69006400650072002000760031002e003000000010000000ff6b27f7b025eb08a8aca2c4"
    "477cc064b948eea818830e56ce56a60c822e7cb31400000055bb40447d2bae6b938d9ff5"
    "4366053628abc43585000900090100003c7a63868feb0014004e62738cc209ec87352467"
    "6806b648ef854df86d0a0000000908100000061000bb0dcd07000000000000000003020e"
    "00dc6c53118e9059530b99145d92d80a000000";

Bytes FromHex(std::string_view hex) {
  Bytes out;
  out.reserve(hex.size() / 2);
  for (size_t i = 0; i + 1 < hex.size(); i += 2) {
    out.push_back(static_cast<uint8_t>(
        std::stoul(std::string(hex.substr(i, 2)), nullptr, 16)));
  }
  return out;
}

Bytes XorFilePass() {
  Bytes payload;
  Put16(payload, kFilePassXor);
  Put16(payload, 0x1234);  // key
  Put16(payload, 0x5678);  // verificationBytes
  return payload;
}

Bytes Put32ToBytes(uint32_t value) {
  Bytes out;
  Put32(out, value);
  return out;
}

Bytes BasicRc4FilePass() {
  Bytes payload;
  Put16(payload, kFilePassRc4);
  Put16(payload, kRc4BasicMajor);
  Put16(payload, 1);
  payload.resize(payload.size() + 48);  // salt + verifier + hash
  return payload;
}

// A minimal, structurally valid RC4 CryptoAPI header. Its salt and verifier
// are zero, so it is used only where the password is not checked.
Bytes CryptoApiFilePass(uint16_t major = kRc4CryptoApiMajor,
                        uint16_t minor = kRc4Minor) {
  Bytes payload;
  Put16(payload, kFilePassRc4);
  Put16(payload, major);
  Put16(payload, minor);
  Put32(payload, 0x00000004);  // flags dword after EncryptionVersionInfo
  Put32(payload, 32);          // EncryptionHeader size
  Put32(payload, 0x00000004);  // EncryptionHeader.Flags (fCryptoAPI)
  Put32(payload, 0);           // SizeExtra
  Put32(payload, 0x00006801);  // AlgID: RC4
  Put32(payload, 0x00008004);  // AlgIDHash: SHA-1
  Put32(payload, 128);         // KeySize
  Put32(payload, 1);           // ProviderType
  Put32(payload, 0);           // Reserved1
  Put32(payload, 0);           // Reserved2
  Put32(payload, 16);          // SaltSize
  payload.resize(payload.size() + 16);  // Salt
  payload.resize(payload.size() + 16);  // EncryptedVerifier
  Put32(payload, 20);                   // VerifierHashSize
  payload.resize(payload.size() + 20);  // EncryptedVerifierHash
  return payload;
}

Rc4CryptoApiInfo GoldenInfo() {
  Rc4CryptoApiInfo info;
  info.key_bits = 128;
  const Bytes payload = FromHex(kGoldenFilePassHex);
  // EncryptionHeader starts at 14 and is 126 bytes; EncryptionVerifier
  // follows: SaltSize (4), Salt (16), EncryptedVerifier (16),
  // VerifierHashSize (4), EncryptedVerifierHash (20).
  constexpr size_t kVerifierOffset = 14 + 126;
  for (size_t i = 0; i < info.salt.size(); ++i) {
    info.salt[i] = payload[kVerifierOffset + 4 + i];
    info.encrypted_verifier[i] = payload[kVerifierOffset + 20 + i];
    info.encrypted_verifier_hash[i] = payload[kVerifierOffset + 40 + i];
  }
  return info;
}

Bytes GlobalsWith(const Bytes& file_pass) {
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  Rec(stream, kRecFilePass, file_pass);
  Rec(stream, kRecEof, Bytes{});
  return stream;
}

ParseOptions WithPassword(std::string password) {
  ParseOptions options;
  options.password = std::move(password);
  return options;
}

// A plaintext workbook with a filler large enough to cross the 1024-byte key
// block boundary. BoundSheet8 points at the worksheet substream.
Bytes PlainWorkbookWithFiller(size_t filler_size) {
  const auto build_globals = [filler_size](uint32_t sheet_pos) {
    Bytes stream;
    Rec(stream, kRecBof, Bof());
    Rec(stream, kRecFilePass, FromHex(kGoldenFilePassHex));
    Rec(stream, kRecBoundSheet, BoundSheetCompressed(sheet_pos, 0, "S"));
    Rec(stream, kRecMsoDrawingGroup, Bytes(filler_size, 0x5A));
    Rec(stream, kRecEof, Bytes{});
    return stream;
  };
  const auto sheet_pos = static_cast<uint32_t>(build_globals(0).size());
  Bytes stream = build_globals(sheet_pos);
  Rec(stream, kRecBof, SheetBof());
  Rec(stream, kRecNumber, NumberCell(0, 0, 0, 42.0));
  Rec(stream, kRecEof, Bytes{});
  return stream;
}

// Test-side encryption, written independently of the production mask walk and
// used only for the >1024-byte boundary case. Record headers and unencrypted
// records keep their bytes but still consume keystream.
Bytes EncryptForTest(const Bytes& plain, const Rc4CryptoApiInfo& info,
                     std::string_view password) {
  std::vector<uint8_t> encrypted(plain.size(), 0);
  const auto is_plain_record = [](uint16_t id) {
    return id == kRecBof || id == kRecFilePass || id == kRecUserExcl ||
           id == kRecFileLock || id == kRecInterfaceHdr || id == kRecRrdInfo ||
           id == kRecRrdHead;
  };
  size_t pos = 0;
  while (pos + 4 <= plain.size()) {
    const uint16_t id = static_cast<uint16_t>(plain[pos] | plain[pos + 1] << 8);
    const size_t size =
        static_cast<size_t>(plain[pos + 2] | plain[pos + 3] << 8);
    size_t start = pos + 4;
    size_t count = size;
    if (is_plain_record(id)) {
      count = 0;
    } else if (id == kRecBoundSheet) {
      start += 4;
      count -= 4;
    }
    for (size_t i = start; i < start + count; ++i) {
      encrypted[i] = 1;
    }
    pos += 4 + size;
  }

  std::vector<uint8_t> keystream(plain.size(), 0);
  for (size_t offset = 0; offset < plain.size(); offset += 1024) {
    const auto block = static_cast<uint32_t>(offset / 1024);
    const Rc4CryptoApiKey derived =
        DeriveRc4CryptoApiKey(info, password, block);
    base::Rc4 rc4(base::Bytes(derived.key.data(), derived.key_size));
    rc4.Crypt(
        std::span<uint8_t>(keystream.data() + offset,
                           std::min<size_t>(1024, plain.size() - offset)));
  }

  Bytes cipher = plain;
  for (size_t i = 0; i < cipher.size(); ++i) {
    if (encrypted[i] != 0) {
      cipher[i] ^= keystream[i];
    }
  }
  return cipher;
}

TEST(M6EncryptionTest, XorFilePassNamesXorObfuscation) {
  auto workbook = ParseGlobals(GlobalsWith(XorFilePass()));
  ASSERT_FALSE(workbook.has_value());
  const std::string& message = workbook.error().message;
  EXPECT_NE(message.find("workbook is encrypted"), std::string::npos)
      << message;
  EXPECT_NE(message.find("FILEPASS"), std::string::npos) << message;
  EXPECT_NE(message.find("XOR obfuscation"), std::string::npos) << message;
  EXPECT_NE(message.find("0x0000"), std::string::npos) << message;
  EXPECT_EQ(message.find("RC4"), std::string::npos) << message;
}

TEST(M6EncryptionTest, Rc4CryptoApiWithoutPasswordRequiresOne) {
  auto workbook = ParseGlobals(GlobalsWith(CryptoApiFilePass()));
  ASSERT_FALSE(workbook.has_value());
  const std::string& message = workbook.error().message;
  EXPECT_NE(message.find("workbook is encrypted"), std::string::npos)
      << message;
  EXPECT_NE(message.find("wEncryptionType 0x0001"), std::string::npos)
      << message;
  EXPECT_NE(message.find("RC4 CryptoAPI"), std::string::npos) << message;
  EXPECT_NE(message.find("0x0002.0x0002"), std::string::npos) << message;
  EXPECT_NE(message.find("a password is required"), std::string::npos)
      << message;
  EXPECT_EQ(message.find("XOR"), std::string::npos) << message;
}

TEST(M6EncryptionTest, Rc4BasicFilePassNamesTheScheme) {
  auto workbook = ParseGlobals(GlobalsWith(BasicRc4FilePass()));
  ASSERT_FALSE(workbook.has_value());
  const std::string& message = workbook.error().message;
  EXPECT_NE(message.find("RC4 version 0x0001.0x0001"), std::string::npos)
      << message;
  EXPECT_EQ(message.find("CryptoAPI"), std::string::npos) << message;
}

TEST(M6EncryptionTest, XorWithPasswordReportsUnsupportedObfuscation) {
  auto workbook =
      ParseGlobals(GlobalsWith(XorFilePass()), WithPassword("secret"));
  ASSERT_FALSE(workbook.has_value());
  const std::string& message = workbook.error().message;
  EXPECT_NE(message.find("XOR obfuscation"), std::string::npos) << message;
  EXPECT_NE(message.find("password supplied but XOR"), std::string::npos)
      << message;
}

TEST(M6EncryptionTest, BasicRc4WithPasswordIsStillUnsupported) {
  auto workbook =
      ParseGlobals(GlobalsWith(BasicRc4FilePass()), WithPassword("secret"));
  ASSERT_FALSE(workbook.has_value());
  const std::string& message = workbook.error().message;
  EXPECT_NE(message.find("basic RC4 decryption is not supported"),
            std::string::npos)
      << message;
}

TEST(M6EncryptionTest, TruncatedFilePassIsCorruption) {
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  Rec(stream, kRecFilePass, Bytes{kFilePassRc4 & 0xFF, kFilePassRc4 >> 8});
  Rec(stream, kRecEof, Bytes{});

  auto workbook = ParseGlobals(stream);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("FILEPASS"), std::string::npos)
      << workbook.error().message;
  EXPECT_NE(workbook.error().message.find("too short"), std::string::npos)
      << workbook.error().message;
}

TEST(M6EncryptionTest, UnknownEncryptionTypeIsReported) {
  Bytes payload;
  Put16(payload, 0x0002);
  Put16(payload, 0x0000);
  auto workbook = ParseGlobals(GlobalsWith(payload));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("unknown FILEPASS wEncryptionType"),
            std::string::npos)
      << workbook.error().message;
  EXPECT_NE(workbook.error().message.find("0x0002"), std::string::npos)
      << workbook.error().message;
}

TEST(M6EncryptionTest, PasswordOnPlainWorkbookIsIgnored) {
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  Rec(stream, kRecEof, Bytes{});

  auto workbook = ParseGlobals(stream, WithPassword("secret"));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
}

TEST(M6EncryptionTest, TruncatedXorFilePassIsCorruption) {
  // [MS-XLS] §2.4.117 + §2.5.114: XOR needs wEncryptionType plus the full
  // 4-byte XORObfuscation (key + verification bytes); 4 or 5 payload bytes
  // cannot hold both.
  for (size_t size : {size_t{4}, size_t{5}}) {
    Bytes payload;
    Put16(payload, kFilePassXor);
    payload.resize(size);
    auto workbook = ParseGlobals(GlobalsWith(payload));
    ASSERT_FALSE(workbook.has_value());
    EXPECT_NE(workbook.error().message.find("FILEPASS"), std::string::npos)
        << workbook.error().message;
    EXPECT_NE(workbook.error().message.find("too short"), std::string::npos)
        << workbook.error().message;
  }
}

TEST(M6EncryptionTest, InvalidRc4MinorVersionIsReported) {
  // [MS-OFFCRYPTO] §2.3.6.1 pins basic RC4 at 1.1 and §2.3.5.1 pins RC4
  // CryptoAPI at minor 2; mismatched minor versions must not be labelled as
  // either family.
  for (auto [major, minor] :
       {std::pair<uint16_t, uint16_t>{1, 2}, {2, 1}, {4, 3}}) {
    auto workbook = ParseGlobals(GlobalsWith(CryptoApiFilePass(major, minor)));
    ASSERT_FALSE(workbook.has_value());
    EXPECT_NE(workbook.error().message.find("unknown FILEPASS RC4 version"),
              std::string::npos)
        << workbook.error().message;
  }
  // Supported boundaries stay accepted.
  auto basic = ParseGlobals(GlobalsWith(BasicRc4FilePass()));
  ASSERT_FALSE(basic.has_value());
  EXPECT_EQ(basic.error().message.find("unknown FILEPASS RC4 version"),
            std::string::npos)
      << basic.error().message;
  auto crypto = ParseGlobals(GlobalsWith(CryptoApiFilePass()));
  ASSERT_FALSE(crypto.has_value());
  EXPECT_EQ(crypto.error().message.find("unknown FILEPASS RC4 version"),
            std::string::npos)
      << crypto.error().message;
}

TEST(M6EncryptionTest, WrongPasswordIsRejected) {
  auto workbook = ParseWorkbook(FromHex(kGoldenEncryptedHex),
                                WithPassword("not-the-password"));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("workbook password is incorrect"),
            std::string::npos)
      << workbook.error().message;
}

TEST(M6EncryptionTest, EmptyPasswordIsRejected) {
  auto workbook = ParseWorkbook(FromHex(kGoldenEncryptedHex), WithPassword(""));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("workbook password is incorrect"),
            std::string::npos)
      << workbook.error().message;
}

TEST(M6EncryptionTest, DecryptsGoldenWorkbookIntoTheIr) {
  auto workbook =
      ParseWorkbook(FromHex(kGoldenEncryptedHex), WithPassword(kPassword));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets.size(), 1u);
  EXPECT_EQ(workbook->sheets[0].name, "S");
  EXPECT_EQ(workbook->sheets[0].boundsheet_pos, 265u);
  ASSERT_EQ(workbook->sheets[0].cells.size(), 1u);
  const model::Cell& cell = workbook->sheets[0].cells[0];
  EXPECT_EQ(cell.row, 0);
  EXPECT_EQ(cell.col, 0);
  ASSERT_TRUE(std::holds_alternative<model::Number>(cell.value));
  EXPECT_DOUBLE_EQ(std::get<model::Number>(cell.value).value, 42.0);
}

TEST(M6EncryptionTest, ParseGlobalsDecryptsTheSheetTable) {
  auto workbook =
      ParseGlobals(FromHex(kGoldenEncryptedHex), WithPassword(kPassword));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets.size(), 1u);
  EXPECT_EQ(workbook->sheets[0].name, "S");
  EXPECT_EQ(workbook->sheets[0].boundsheet_pos, 265u);
}

TEST(M6EncryptionTest, RekeysAtThe1024ByteBoundary) {
  Bytes plain = PlainWorkbookWithFiller(1200);
  ASSERT_GT(plain.size(), 1024u);
  const Bytes cipher = EncryptForTest(plain, GoldenInfo(), kPassword);
  auto workbook = ParseWorkbook(cipher, WithPassword(kPassword));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets.size(), 1u);
  EXPECT_EQ(workbook->sheets[0].name, "S");
  ASSERT_EQ(workbook->sheets[0].cells.size(), 1u);
  ASSERT_TRUE(std::holds_alternative<model::Number>(
      workbook->sheets[0].cells[0].value));
  EXPECT_DOUBLE_EQ(
      std::get<model::Number>(workbook->sheets[0].cells[0].value).value, 42.0);
}

TEST(M6EncryptionTest, MalformedCryptoApiHeaderIsCorruption) {
  Bytes stream = FromHex(kGoldenEncryptedHex);
  // FILEPASS data starts at 24; EncryptionHeader.AlgID is data + 14 + 8.
  constexpr size_t kAlgIdOffset = 24 + 14 + 8;
  stream[kAlgIdOffset] = 0;
  stream[kAlgIdOffset + 1] = 0;
  stream[kAlgIdOffset + 2] = 0;
  stream[kAlgIdOffset + 3] = 0;
  auto workbook = ParseGlobals(stream, WithPassword(kPassword));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("AlgID is not RC4"),
            std::string::npos)
      << workbook.error().message;
}

TEST(M6EncryptionTest, HeaderWithoutCryptoApiFlagIsRejected) {
  // [MS-OFFCRYPTO] §2.3.5.1 requires the fCryptoAPI flag (0x4) in the
  // EncryptionHeader flags dword; a header without it is not a BIFF8
  // RC4 CryptoAPI payload.
  Bytes payload = CryptoApiFilePass();
  // EncryptionHeader starts at payload offset 14: wEncryptionType(2) +
  // EncryptionVersionInfo(4) + outer Flags copy(4) + HeaderSize(4).
  constexpr size_t kFlagsOffset = 14;
  payload[kFlagsOffset] &= ~0x04;  // clear fCryptoAPI, keep other bits
  auto workbook = ParseGlobals(GlobalsWith(payload), WithPassword(kPassword));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("fCryptoAPI"), std::string::npos)
      << workbook.error().message;
}

TEST(M6EncryptionTest, NonSha1AlgIdHashIsRejected) {
  // §2.3.5.1 pins AlgIDHash to 0x00008004 (SHA-1); 0 is not an alias.
  Bytes payload = CryptoApiFilePass();
  constexpr size_t kAlgHashOffset = 14 + 12;
  payload[kAlgHashOffset] = 0;
  payload[kAlgHashOffset + 1] = 0;
  payload[kAlgHashOffset + 2] = 0;
  payload[kAlgHashOffset + 3] = 0;
  auto workbook = ParseGlobals(GlobalsWith(payload), WithPassword(kPassword));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("AlgIDHash is not SHA-1"),
            std::string::npos)
      << workbook.error().message;
}

TEST(M6EncryptionTest, PlaintextRecordsBypassEncryptionButConsumeKeystream) {
  // [MS-XLS] §2.2.10: the seven plaintext records keep their payloads while
  // the keystream still advances. Cover the five records the golden stream
  // does not include; a NUMBER after them proves the stream position carried
  // correctly across their unencrypted payloads.
  const auto build_plain = [](uint32_t sheet_pos) {
    Bytes stream;
    Rec(stream, kRecBof, Bof());
    Rec(stream, kRecFilePass, FromHex(kGoldenFilePassHex));
    Rec(stream, kRecUserExcl, Put32ToBytes(0x00000001));
    Rec(stream, kRecFileLock, Put32ToBytes(0x00000002));
    Rec(stream, kRecInterfaceHdr, Put32ToBytes(0x00000409));
    Rec(stream, kRecRrdInfo, Bytes(8, 0x11));
    Rec(stream, kRecRrdHead, Bytes(8, 0x22));
    Rec(stream, kRecBoundSheet, BoundSheetCompressed(sheet_pos, 0, "S"));
    Rec(stream, kRecEof, Bytes{});
    return stream;
  };
  const auto sheet_pos = static_cast<uint32_t>(build_plain(0).size());
  Bytes stream = build_plain(sheet_pos);
  Rec(stream, kRecBof, SheetBof());
  Rec(stream, kRecNumber, NumberCell(0, 0, 0, 42.0));
  Rec(stream, kRecEof, Bytes{});

  const Bytes cipher = EncryptForTest(stream, GoldenInfo(), kPassword);

  // The five plaintext records must keep their payloads byte-exact while
  // still consuming keystream: decrypting the whole stream with the same
  // parameters and comparing against the plaintext input pins this directly.
  auto decrypted = DecryptRc4CryptoApi(cipher, GoldenInfo(), kPassword);
  ASSERT_TRUE(decrypted.has_value()) << decrypted.error().message;
  constexpr size_t kRecordHeaderSize = 4;  // id:u16 + cb:u16
  const size_t plain_prefix =
      kRecordHeaderSize * 5 + (8 + 8 + 4 + 4 + 2);  // 5 headers + payloads
  ASSERT_EQ(decrypted->size(), stream.size());
  EXPECT_EQ(std::vector<uint8_t>(decrypted->begin(),
                                 decrypted->begin() + plain_prefix),
            std::vector<uint8_t>(stream.begin(), stream.begin() + plain_prefix))
      << "plaintext records must not be XORed with the keystream";

  auto workbook = ParseWorkbook(cipher, WithPassword(kPassword));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets.size(), 1u);
  EXPECT_EQ(workbook->sheets[0].name, "S");
  ASSERT_EQ(workbook->sheets[0].cells.size(), 1u);
  ASSERT_TRUE(std::holds_alternative<model::Number>(
      workbook->sheets[0].cells[0].value));
  EXPECT_DOUBLE_EQ(
      std::get<model::Number>(workbook->sheets[0].cells[0].value).value, 42.0);
}

}  // namespace
}  // namespace xlscraft::xls
