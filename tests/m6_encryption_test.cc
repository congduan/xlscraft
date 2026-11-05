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

// M6 batch 1: FILEPASS ([MS-XLS] §2.4.117) identifies the encryption family
// before any ciphertext is parsed. These tests pin the user-facing message
// for each family and the password plumbing; decryption itself is batch 2.

#include <gtest/gtest.h>

#include <cstdint>
#include <string>

#include "model/workbook.h"
#include "tests/xls_test_util.h"
#include "xls/record_codes.h"
#include "xls/workbook_parser.h"

namespace xlscraft::xls {
namespace {

using test::Bof;
using test::Bytes;
using test::Put16;
using test::Put32;
using test::Rec;

// FILEPASS wEncryptionType ([MS-XLS] §2.4.117).
constexpr uint16_t kFilePassXor = 0x0000;
constexpr uint16_t kFilePassRc4 = 0x0001;

// First two bytes of an RC4 encryptionInfo (EncryptionVersionInfo.vMajor):
// 0x0001 is the basic RC4 header ([MS-OFFCRYPTO] §2.3.6.1); 0x0002..0x0004
// are the RC4 CryptoAPI header ([MS-OFFCRYPTO] §2.3.5.1).
constexpr uint16_t kRc4BasicMajor = 0x0001;
constexpr uint16_t kRc4CryptoApiMajor = 0x0002;
constexpr uint16_t kRc4Minor = 0x0002;

Bytes XorFilePass() {
  Bytes payload;
  Put16(payload, kFilePassXor);
  Put16(payload, 0x1234);  // key
  Put16(payload, 0x5678);  // verificationBytes
  return payload;
}

// A spec-shaped RC4 header prefix: wEncryptionType, EncryptionVersionInfo,
// then enough bytes to keep the record structurally plausible. Batch 1 only
// reads the version; the header/verifier body is batch 2's concern.
Bytes Rc4FilePass(uint16_t major, uint16_t minor) {
  Bytes payload;
  Put16(payload, kFilePassRc4);
  Put16(payload, major);
  Put16(payload, minor);
  if (major == kRc4BasicMajor) {
    payload.resize(payload.size() + 48);  // salt + verifier + hash
  } else {
    Put32(payload, 0x00000004);  // EncryptionHeader.Flags (fCryptoAPI)
    Put32(payload, 0x00000000);  // EncryptionHeaderSize (body omitted)
    payload.resize(payload.size() + 56);
  }
  return payload;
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

TEST(M6EncryptionTest, Rc4CryptoApiFilePassNamesTheScheme) {
  auto workbook =
      ParseGlobals(GlobalsWith(Rc4FilePass(kRc4CryptoApiMajor, kRc4Minor)));
  ASSERT_FALSE(workbook.has_value());
  const std::string& message = workbook.error().message;
  EXPECT_NE(message.find("workbook is encrypted"), std::string::npos)
      << message;
  EXPECT_NE(message.find("wEncryptionType 0x0001"), std::string::npos)
      << message;
  EXPECT_NE(message.find("RC4 CryptoAPI"), std::string::npos) << message;
  EXPECT_NE(message.find("0x0002.0x0002"), std::string::npos) << message;
  EXPECT_EQ(message.find("XOR"), std::string::npos) << message;
}

TEST(M6EncryptionTest, Rc4BasicFilePassNamesTheScheme) {
  auto workbook = ParseGlobals(GlobalsWith(Rc4FilePass(kRc4BasicMajor, 1)));
  ASSERT_FALSE(workbook.has_value());
  const std::string& message = workbook.error().message;
  EXPECT_NE(message.find("RC4 version 0x0001.0x0001"), std::string::npos)
      << message;
  EXPECT_EQ(message.find("CryptoAPI"), std::string::npos) << message;
}

TEST(M6EncryptionTest, PasswordIsSuppliedButRc4DecryptionIsNotImplemented) {
  auto workbook =
      ParseGlobals(GlobalsWith(Rc4FilePass(kRc4CryptoApiMajor, kRc4Minor)),
                   WithPassword("secret"));
  ASSERT_FALSE(workbook.has_value());
  const std::string& message = workbook.error().message;
  EXPECT_NE(message.find("workbook is encrypted"), std::string::npos)
      << message;
  EXPECT_NE(message.find("password supplied but RC4 decryption is not yet "
                         "implemented"),
            std::string::npos)
      << message;
  EXPECT_EQ(message.find("decryption is not supported"), std::string::npos)
      << message;
}

TEST(M6EncryptionTest, EmptyPasswordCountsAsSupplied) {
  auto workbook =
      ParseGlobals(GlobalsWith(Rc4FilePass(kRc4CryptoApiMajor, kRc4Minor)),
                   WithPassword(""));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("password supplied"),
            std::string::npos)
      << workbook.error().message;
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

TEST(M6EncryptionTest, ParseWorkbookPropagatesPassword) {
  // ParseWorkbook runs the same FILEPASS pre-scan as ParseGlobals, so the
  // password reaches the encryption decision through the whole entry point.
  auto workbook =
      ParseWorkbook(GlobalsWith(Rc4FilePass(kRc4CryptoApiMajor, kRc4Minor)),
                    WithPassword("secret"));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("password supplied"),
            std::string::npos)
      << workbook.error().message;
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
    auto workbook = ParseGlobals(GlobalsWith(Rc4FilePass(major, minor)));
    ASSERT_FALSE(workbook.has_value());
    EXPECT_NE(workbook.error().message.find("unknown FILEPASS RC4 version"),
              std::string::npos)
        << workbook.error().message;
    EXPECT_EQ(workbook.error().message.find("CryptoAPI"), std::string::npos)
        << workbook.error().message;
  }
  // Supported boundaries stay accepted.
  auto basic = ParseGlobals(GlobalsWith(Rc4FilePass(kRc4BasicMajor, 1)));
  ASSERT_FALSE(basic.has_value());
  EXPECT_EQ(basic.error().message.find("unknown FILEPASS RC4 version"),
            std::string::npos)
      << basic.error().message;
  auto crypto =
      ParseGlobals(GlobalsWith(Rc4FilePass(kRc4CryptoApiMajor, kRc4Minor)));
  ASSERT_FALSE(crypto.has_value());
  EXPECT_EQ(crypto.error().message.find("unknown FILEPASS RC4 version"),
            std::string::npos)
      << crypto.error().message;
}

}  // namespace
}  // namespace xlscraft::xls
