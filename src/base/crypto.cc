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

#include "base/crypto.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <span>
#include <utility>

namespace xlscraft::base {
namespace {

constexpr size_t kSha1BlockSize = 64;
constexpr size_t kSha1DigestSize = 20;
constexpr size_t kSha1WordsPerBlock = 16;
constexpr size_t kSha1Rounds = 80;

uint32_t ReadBigEndian32(Bytes bytes, size_t offset) {
  return static_cast<uint32_t>(bytes[offset]) << 24 |
         static_cast<uint32_t>(bytes[offset + 1]) << 16 |
         static_cast<uint32_t>(bytes[offset + 2]) << 8 |
         static_cast<uint32_t>(bytes[offset + 3]);
}

void Sha1Block(std::array<uint32_t, 5>& state, Bytes block) {
  std::array<uint32_t, kSha1Rounds> schedule{};
  for (size_t i = 0; i < kSha1WordsPerBlock; ++i) {
    schedule[i] = ReadBigEndian32(block, i * 4);
  }
  for (size_t i = kSha1WordsPerBlock; i < kSha1Rounds; ++i) {
    schedule[i] = std::rotl(
        schedule[i - 3] ^ schedule[i - 8] ^ schedule[i - 14] ^ schedule[i - 16],
        1);
  }

  uint32_t a = state[0];
  uint32_t b = state[1];
  uint32_t c = state[2];
  uint32_t d = state[3];
  uint32_t e = state[4];
  for (size_t i = 0; i < kSha1Rounds; ++i) {
    uint32_t f = 0;
    uint32_t k = 0;
    if (i < 20) {
      f = (b & c) | (~b & d);
      k = 0x5A827999;
    } else if (i < 40) {
      f = b ^ c ^ d;
      k = 0x6ED9EBA1;
    } else if (i < 60) {
      f = (b & c) | (b & d) | (c & d);
      k = 0x8F1BBCDC;
    } else {
      f = b ^ c ^ d;
      k = 0xCA62C1D6;
    }
    const uint32_t next = std::rotl(a, 5) + f + e + k + schedule[i];
    e = d;
    d = c;
    c = std::rotl(b, 30);
    b = a;
    a = next;
  }
  state[0] += a;
  state[1] += b;
  state[2] += c;
  state[3] += d;
  state[4] += e;
}

// Incremental SHA-1 over two byte ranges. The total input is small (salt plus
// a password, then a 20-byte hash plus a block number), so the padding is
// built in a fixed 128-byte tail instead of a general streaming context.
class Sha1Builder {
 public:
  void Update(Bytes bytes) {
    size_t pos = 0;
    while (pos < bytes.size()) {
      const size_t take =
          std::min(kSha1BlockSize - buffered_, bytes.size() - pos);
      for (size_t i = 0; i < take; ++i) {
        block_[buffered_ + i] = bytes[pos + i];
      }
      buffered_ += take;
      pos += take;
      bit_length_ += static_cast<uint64_t>(take) * 8;
      if (buffered_ == kSha1BlockSize) {
        Sha1Block(state_, Bytes(block_.data(), kSha1BlockSize));
        buffered_ = 0;
      }
    }
  }

  Sha1Digest Finish() {
    block_[buffered_++] = 0x80;
    if (buffered_ > kSha1BlockSize - 8) {
      while (buffered_ < kSha1BlockSize) {
        block_[buffered_++] = 0;
      }
      Sha1Block(state_, Bytes(block_.data(), kSha1BlockSize));
      buffered_ = 0;
    }
    while (buffered_ < kSha1BlockSize - 8) {
      block_[buffered_++] = 0;
    }
    for (size_t i = 0; i < 8; ++i) {
      block_[buffered_++] = static_cast<uint8_t>(bit_length_ >> (56 - 8 * i));
    }
    Sha1Block(state_, Bytes(block_.data(), kSha1BlockSize));

    Sha1Digest digest{};
    for (size_t i = 0; i < state_.size(); ++i) {
      digest[i * 4] = static_cast<uint8_t>(state_[i] >> 24);
      digest[i * 4 + 1] = static_cast<uint8_t>(state_[i] >> 16);
      digest[i * 4 + 2] = static_cast<uint8_t>(state_[i] >> 8);
      digest[i * 4 + 3] = static_cast<uint8_t>(state_[i]);
    }
    return digest;
  }

 private:
  std::array<uint32_t, 5> state_{0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476,
                                 0xC3D2E1F0};
  std::array<uint8_t, kSha1BlockSize> block_{};
  size_t buffered_ = 0;
  uint64_t bit_length_ = 0;
};

}  // namespace

Sha1Digest Sha1(Bytes a, Bytes b) {
  Sha1Builder builder;
  builder.Update(a);
  builder.Update(b);
  return builder.Finish();
}

Rc4::Rc4(Bytes key) {
  // An empty key is not produced by the key derivation and has no defined
  // KSA; leaving the identity permutation produces a deterministic stream
  // rather than dividing by zero.
  std::iota(s_.begin(), s_.end(), uint8_t{0});
  if (key.empty()) {
    return;
  }
  uint8_t j = 0;
  for (size_t i = 0; i < s_.size(); ++i) {
    j = static_cast<uint8_t>(j + s_[i] + key[i % key.size()]);
    std::swap(s_[i], s_[j]);
  }
}

void Rc4::Crypt(std::span<uint8_t> data) {
  for (uint8_t& byte : data) {
    i_ = static_cast<uint8_t>(i_ + 1);
    j_ = static_cast<uint8_t>(j_ + s_[i_]);
    std::swap(s_[i_], s_[j_]);
    byte ^= s_[static_cast<uint8_t>(s_[i_] + s_[j_])];
  }
}

}  // namespace xlscraft::base
