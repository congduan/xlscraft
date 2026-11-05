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

// M6 batch 2: SHA-1 and RC4 primitives plus the RC4 CryptoAPI key derivation
// ([MS-OFFCRYPTO] §2.3.5.2). The expected values were produced independently
// with Python hashlib and a hand-written RC4, not with the code under test.

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "base/crypto.h"
#include "xls/encryption.h"

namespace xlscraft {
namespace {

using Bytes = std::vector<uint8_t>;

std::string Hex(Bytes bytes) {
  static constexpr char kDigits[] = "0123456789abcdef";
  std::string out;
  out.reserve(bytes.size() * 2);
  for (const uint8_t byte : bytes) {
    out.push_back(kDigits[byte >> 4]);
    out.push_back(kDigits[byte & 0x0F]);
  }
  return out;
}

std::string Hex(const base::Sha1Digest& digest) {
  return Hex(Bytes(digest.begin(), digest.end()));
}

Bytes AsBytes(std::string_view text) {
  return Bytes(text.begin(), text.end());
}

Bytes FromHex(std::string_view hex) {
  Bytes out;
  out.reserve(hex.size() / 2);
  for (size_t i = 0; i + 1 < hex.size(); i += 2) {
    out.push_back(static_cast<uint8_t>(
        std::stoul(std::string(hex.substr(i, 2)), nullptr, 16)));
  }
  return out;
}

TEST(M6CryptoSha1Test, MatchesPublishedVectors) {
  struct Vector {
    std::string input;
    std::string digest;
  };
  const std::vector<Vector> vectors = {
      {"", "da39a3ee5e6b4b0d3255bfef95601890afd80709"},
      {"abc", "a9993e364706816aba3e25717850c26c9cd0d89d"},
      {"The quick brown fox jumps over the lazy dog",
       "2fd4e1c67a2d28fced849ee1bb76e7391b93eb12"},
      {std::string(64, 'a'), "0098ba824b5c16427bd7a1122a5a442a25ec644d"},
  };
  for (const Vector& vector : vectors) {
    const Bytes input = AsBytes(vector.input);
    EXPECT_EQ(Hex(base::Sha1(input)), vector.digest) << vector.input;
  }
}

TEST(M6CryptoSha1Test, HashesTwoRangesAsOneMessage) {
  const Bytes whole = AsBytes("saltpassword");
  const Bytes first = AsBytes("salt");
  const Bytes second = AsBytes("password");
  EXPECT_EQ(Hex(base::Sha1(first, second)), Hex(base::Sha1(whole)));
}

TEST(M6CryptoRc4Test, MatchesPublishedVectors) {
  struct Vector {
    std::string key;
    std::string input;
    std::string output;
  };
  const std::vector<Vector> vectors = {
      {"Key", "Plaintext", "bbf316e8d940af0ad3"},
      {"Wiki", "pedia", "1021bf0420"},
      {"Secret", "Attack at dawn", "45a01f645fc35b383552544b9bf5"},
  };
  for (const Vector& vector : vectors) {
    const Bytes key = AsBytes(vector.key);
    Bytes data = AsBytes(vector.input);
    base::Rc4 rc4(key);
    rc4.Crypt(data);
    EXPECT_EQ(Hex(data), vector.output) << vector.key;
  }
}

TEST(M6CryptoRc4Test, SuccessiveCallsContinueTheKeystream) {
  const Bytes key = AsBytes("Key");
  Bytes one_shot = AsBytes("Plaintext");
  base::Rc4 single(key);
  single.Crypt(one_shot);

  base::Rc4 split(key);
  Bytes first = AsBytes("Plain");
  Bytes second = AsBytes("text");
  split.Crypt(first);
  split.Crypt(second);
  first.insert(first.end(), second.begin(), second.end());
  EXPECT_EQ(first, one_shot);
}

// Parameters from a real RC4 CryptoAPI BIFF8 file. The salt and verifier are
// public algorithm inputs, not document content.
constexpr char kSaltHex[] = "ff6b27f7b025eb08a8aca2c4477cc064";
constexpr char kVerifierHex[] = "b948eea818830e56ce56a60c822e7cb3";
constexpr char kVerifierHashHex[] = "55bb40447d2bae6b938d9ff54366053628abc435";

struct CryptoApiFixture {
  xls::Rc4CryptoApiInfo info;

  CryptoApiFixture() {
    info.key_bits = 128;
    const Bytes salt = FromHex(kSaltHex);
    const Bytes verifier = FromHex(kVerifierHex);
    const Bytes hash = FromHex(kVerifierHashHex);
    for (size_t i = 0; i < salt.size(); ++i) {
      info.salt[i] = salt[i];
      info.encrypted_verifier[i] = verifier[i];
    }
    for (size_t i = 0; i < hash.size(); ++i) {
      info.encrypted_verifier_hash[i] = hash[i];
    }
  }
};

TEST(M6CryptoKeyDerivationTest, MatchesIndependentPythonValues) {
  const CryptoApiFixture fixture;
  const xls::Rc4CryptoApiKey block0 =
      xls::DeriveRc4CryptoApiKey(fixture.info, "Password1234_", 0);
  EXPECT_EQ(
      Hex(Bytes(block0.password_hash.begin(), block0.password_hash.end())),
      "ad996d64cd2f9d9327d45e43e7bb04d7d6ef3980");
  EXPECT_EQ(Hex(Bytes(block0.block_hash.begin(), block0.block_hash.end())),
            "ab4badcd39e1cbda31743a76f5eca30e4cdb43ff");
  ASSERT_EQ(block0.key_size, 16u);
  EXPECT_EQ(Hex(Bytes(block0.key.begin(), block0.key.begin() + 16)),
            "ab4badcd39e1cbda31743a76f5eca30e");

  const xls::Rc4CryptoApiKey block1 =
      xls::DeriveRc4CryptoApiKey(fixture.info, "Password1234_", 1);
  EXPECT_EQ(Hex(Bytes(block1.block_hash.begin(), block1.block_hash.end())),
            "6aa09e6785796b5eb4c122dbe6ce77e99e31c0e8");
  EXPECT_EQ(Hex(Bytes(block1.key.begin(), block1.key.begin() + 16)),
            "6aa09e6785796b5eb4c122dbe6ce77e9");
}

TEST(M6CryptoKeyDerivationTest, PadsFortyBitKeysWithZeros) {
  CryptoApiFixture fixture;
  fixture.info.key_bits = 40;
  const xls::Rc4CryptoApiKey derived =
      xls::DeriveRc4CryptoApiKey(fixture.info, "Password1234_", 0);
  ASSERT_EQ(derived.key_size, 16u);
  EXPECT_EQ(Hex(Bytes(derived.key.begin(), derived.key.begin() + 5)),
            "ab4badcd39");
  for (size_t i = 5; i < derived.key.size(); ++i) {
    EXPECT_EQ(derived.key[i], 0);
  }
}

TEST(M6CryptoKeyDerivationTest, VerifiesTheKnownPassword) {
  const CryptoApiFixture fixture;
  EXPECT_TRUE(xls::VerifyRc4CryptoApiPassword(fixture.info, "Password1234_"));
  EXPECT_FALSE(xls::VerifyRc4CryptoApiPassword(fixture.info, "Password1234"));
  EXPECT_FALSE(xls::VerifyRc4CryptoApiPassword(fixture.info, ""));
}

}  // namespace
}  // namespace xlscraft
