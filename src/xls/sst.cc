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

#include "xls/sst.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "base/binary.h"
#include "xls/unicode.h"

namespace xlscraft::xls {
namespace {

// SST ([MS-XLS] §2.4.265): cstTotal (4) + cstUnique (4) precede the strings.
constexpr size_t kSstHeaderSize = 8;

// XLUnicodeRichExtendedString ([MS-XLS] §2.5.293): cch (2) + flags (1).
constexpr size_t kStringHeaderSize = 3;
constexpr uint8_t kFlagHighByte = 0x01;  // A: characters are UTF-16LE
constexpr uint8_t kFlagExtSt = 0x04;     // C: phonetic ExtRst follows
constexpr uint8_t kFlagRichSt = 0x08;    // D: rich-text runs follow
constexpr size_t kRunSize = 4;           // FormatRun: ich (2) + ifnt (2)

// Reads a sequence of record payloads as one byte stream. Non-variable string
// fields must stay inside a single record ([MS-XLS] §2.5.293), so the cursor
// only crosses a record boundary where the format allows it.
class Cursor {
 public:
  explicit Cursor(std::span<const base::Bytes> segments)
      : segments_(segments) {}

  bool AtEnd() const {
    return seg_ == segments_.size();
  }

  size_t Remaining() const {
    return AtEnd() ? 0 : segments_[seg_].size() - off_;
  }

  // Advances to the next record payload; false when the chain is exhausted.
  bool NextSegment() {
    if (seg_ < segments_.size()) {
      ++seg_;
    }
    off_ = 0;
    return !AtEnd();
  }

  uint8_t U8() {
    return segments_[seg_][off_++];
  }

  uint16_t U16() {
    const uint16_t value = base::U16(segments_[seg_], off_);
    off_ += 2;
    return value;
  }

  uint32_t U32() {
    const uint32_t value = base::U32(segments_[seg_], off_);
    off_ += 4;
    return value;
  }

  // Skips `count` raw bytes, crossing record boundaries without consuming a
  // new fHighByte byte. Used for rgRun and ExtRst, whose bytes are not
  // character data.
  std::expected<void, Error> Skip(size_t count) {
    while (count > 0) {
      if (Remaining() == 0) {
        if (!NextSegment()) {
          return std::unexpected(Error{"SST string data truncated"});
        }
        continue;
      }
      const size_t take = std::min(count, Remaining());
      off_ += take;
      count -= take;
    }
    return {};
  }

 private:
  std::span<const base::Bytes> segments_;
  size_t seg_ = 0;
  size_t off_ = 0;
};

std::expected<std::string, Error> ReadString(Cursor& cursor) {
  // A previous string may have ended exactly at a record boundary, in which
  // case this string's header starts the next Continue payload. There is no
  // fHighByte byte here: that byte only prefixes resumed character data.
  while (cursor.Remaining() == 0) {
    if (!cursor.NextSegment()) {
      return std::unexpected(Error{"SST string table truncated"});
    }
  }
  if (cursor.Remaining() < kStringHeaderSize) {
    return std::unexpected(
        Error{"SST string header split across Continue records"});
  }
  const uint16_t cch = cursor.U16();
  const uint8_t flags = cursor.U8();
  bool high_byte = (flags & kFlagHighByte) != 0;
  const bool rich = (flags & kFlagRichSt) != 0;
  const bool ext = (flags & kFlagExtSt) != 0;

  const size_t extra_size = (rich ? 2 : 0) + (ext ? 4 : 0);
  if (cursor.Remaining() < extra_size) {
    return std::unexpected(
        Error{"SST string header split across Continue records"});
  }
  uint16_t runs = 0;
  uint32_t ext_size = 0;
  if (rich) {
    runs = cursor.U16();
  }
  if (ext) {
    const int32_t declared = static_cast<int32_t>(cursor.U32());
    if (declared < 0) {
      return std::unexpected(Error{"SST cbExtRst is negative"});
    }
    ext_size = static_cast<uint32_t>(declared);
  }

  // Collect code units rather than decoding per record: a surrogate pair may
  // straddle a Continue boundary, since the break is only required to fall on
  // a double-byte boundary ([MS-XLS] §2.5.293).
  std::u16string units;
  units.reserve(cch);
  uint32_t remaining = cch;
  while (remaining > 0) {
    if (cursor.Remaining() == 0) {
      if (!cursor.NextSegment()) {
        return std::unexpected(Error{"SST string truncated"});
      }
      if (cursor.Remaining() == 0) {
        return std::unexpected(Error{"SST Continue record is empty"});
      }
      // The first byte of a Continue that resumes character data re-declares
      // fHighByte for the rest of this string.
      high_byte = (cursor.U8() & kFlagHighByte) != 0;
      continue;
    }
    const size_t width = high_byte ? 2 : 1;
    const size_t available = cursor.Remaining() / width;
    if (available == 0) {
      return std::unexpected(Error{"SST Continue splits a UTF-16 character"});
    }
    const size_t take = std::min<size_t>(remaining, available);
    for (size_t i = 0; i < take; ++i) {
      units.push_back(
          static_cast<char16_t>(high_byte ? cursor.U16() : cursor.U8()));
    }
    remaining -= static_cast<uint32_t>(take);
  }

  // rgRun and ExtRst are skipped, not interpreted. They are variable fields
  // and may continue across records without a new fHighByte byte.
  if (rich) {
    auto skipped = cursor.Skip(static_cast<size_t>(runs) * kRunSize);
    if (!skipped) {
      return std::unexpected(std::move(skipped.error()));
    }
  }
  if (ext) {
    auto skipped = cursor.Skip(ext_size);
    if (!skipped) {
      return std::unexpected(std::move(skipped.error()));
    }
  }
  return detail::Utf16ToUtf8(units);
}

}  // namespace

std::expected<SharedStrings, Error> ParseSst(
    std::span<const base::Bytes> segments) {
  if (segments.empty() || segments[0].size() < kSstHeaderSize) {
    return std::unexpected(Error{"SST record too short"});
  }
  SharedStrings out;
  out.total = base::U32(segments[0], 0);
  const uint32_t unique = base::U32(segments[0], 4);

  Cursor cursor(segments);
  auto header = cursor.Skip(kSstHeaderSize);
  if (!header) {
    return std::unexpected(std::move(header.error()));
  }
  for (uint32_t i = 0; i < unique; ++i) {
    auto string = ReadString(cursor);
    if (!string) {
      return std::unexpected(std::move(string.error()));
    }
    out.strings.push_back(std::move(*string));
  }
  return out;
}

}  // namespace xlscraft::xls
