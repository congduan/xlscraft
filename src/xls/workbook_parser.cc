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

#include "xls/workbook_parser.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <utility>

#include "base/binary.h"
#include "base/charset.h"
#include "base/utf8.h"
#include "xls/record_codes.h"

namespace xlscraft::xls {
namespace {

using base::Bytes;

// BoundSheet8 fields preceding stName ([MS-XLS] §2.4.28): lbPlyPos (4 bytes),
// grbit (2 bytes), then ShortXLUnicodeString's cch (1 byte) and fHighByte
// (1 byte).
constexpr size_t kBoundSheetHeaderSize = 8;
constexpr size_t kBoundSheetPosOffset = 0;
constexpr size_t kBoundSheetGrbitOffset = 4;
constexpr size_t kBoundSheetCchOffset = 6;
constexpr size_t kBoundSheetHighByteOffset = 7;

// grbit's low two bits are hsState: 0 visible, 1 hidden, 2 very hidden.
constexpr uint16_t kHsStateMask = 0x0003;
constexpr uint8_t kHighByteFlag = 0x01;

// CODEPAGE cv value meaning "the workbook is Unicode" ([MS-XLS] §2.4.52).
constexpr uint32_t kUnicodeCodepage = 1200;

// U+FFFD, emitted for bytes that no code page can decode.
constexpr uint32_t kReplacementCharacter = 0xFFFD;

std::string DecodeLatin1(Bytes in) {
  std::string out;
  out.reserve(in.size());
  for (const uint8_t c : in) {
    base::AppendUtf8(out, c);
  }
  return out;
}

// Decodes `in` as UTF-16LE code units. Lone surrogates become U+FFFD.
std::string DecodeUtf16(Bytes in) {
  std::string out;
  out.reserve(in.size() / 2);
  for (size_t i = 0; i + 1 < in.size(); i += 2) {
    uint32_t cp = base::U16(in, i);
    if (cp >= 0xD800 && cp <= 0xDBFF && i + 4 <= in.size()) {
      const uint32_t low = base::U16(in, i + 2);
      if (low >= 0xDC00 && low <= 0xDFFF) {
        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
        i += 2;
      }
    }
    if (cp >= 0xD800 && cp <= 0xDFFF) {
      cp = kReplacementCharacter;
    }
    base::AppendUtf8(out, cp);
  }
  return out;
}

// ShortXLUnicodeString with fHighByte == 0 stores one byte per character
// ([MS-XLS] §2.5.296). Sheet names in 8-bit workbooks use the workbook's ANSI
// code page (the CodePage record), so the bytes are decoded through it; a
// Unicode workbook (CODEPAGE 1200) stores U+0000..U+00FF directly.
std::string DecodeShortString(Bytes in, uint32_t codepage) {
  if (codepage == kUnicodeCodepage) {
    return DecodeLatin1(in);
  }
  std::string out;
  size_t pos = 0;
  while (pos < in.size()) {
    const size_t used = base::DecodeAnsiChar(codepage, in.subspan(pos), out);
    if (used == 0) {
      base::AppendUtf8(out, kReplacementCharacter);
      ++pos;
    } else {
      pos += used;
    }
  }
  return out;
}

std::expected<model::SheetEntry, Error> ParseBoundSheet(const Record& rec,
                                                        uint32_t codepage) {
  const Bytes data = rec.data;
  if (data.size() < kBoundSheetHeaderSize) {
    return std::unexpected(Error{"BOUNDSHEET record too short"});
  }
  const uint8_t cch = data[kBoundSheetCchOffset];
  const bool high_byte = (data[kBoundSheetHighByteOffset] & kHighByteFlag) != 0;
  const size_t char_bytes =
      high_byte ? static_cast<size_t>(cch) * 2 : static_cast<size_t>(cch);
  if (data.size() - kBoundSheetHeaderSize < char_bytes) {
    return std::unexpected(Error{"BOUNDSHEET name out of bounds"});
  }
  const Bytes chars = data.subspan(kBoundSheetHeaderSize, char_bytes);

  model::SheetEntry entry;
  entry.boundsheet_pos = base::U32(data, kBoundSheetPosOffset);
  entry.visible = (base::U16(data, kBoundSheetGrbitOffset) & kHsStateMask) == 0;
  entry.name =
      high_byte ? DecodeUtf16(chars) : DecodeShortString(chars, codepage);
  return entry;
}

}  // namespace

std::expected<model::Workbook, Error> ParseWorkbook(Bytes stream) {
  RecordStream records(stream);
  auto first = records.Next();
  if (!first) {
    return std::unexpected(std::move(first.error()));
  }
  if (!first->has_value()) {
    return std::unexpected(Error{"workbook stream is empty"});
  }
  if ((*first)->id != kRecBof) {
    return std::unexpected(Error{"workbook globals do not start with BOF"});
  }
  // BOF.vers and BOF.dt ([MS-XLS] §2.4.21) are deliberately not validated
  // yet; see docs/KNOWN-SIMPLIFICATIONS.md.

  model::Workbook workbook;
  for (;;) {
    auto next = records.Next();
    if (!next) {
      return std::unexpected(std::move(next.error()));
    }
    if (!next->has_value()) {
      return std::unexpected(Error{"workbook globals have no EOF"});
    }
    const Record& rec = **next;
    if (rec.id == kRecEof) {
      break;
    }
    switch (rec.id) {
      case kRecCodepage: {
        if (rec.data.size() < 2) {
          return std::unexpected(Error{"CODEPAGE record too short"});
        }
        workbook.codepage = base::U16(rec.data, 0);
        workbook.codepage_name =
            std::string(base::CodepageName(workbook.codepage));
        break;
      }
      case kRecBoundSheet: {
        auto sheet = ParseBoundSheet(rec, workbook.codepage);
        if (!sheet) {
          return std::unexpected(std::move(sheet.error()));
        }
        workbook.sheets.push_back(std::move(*sheet));
        break;
      }
      default:
        // Unknown records are skipped: RecordStream already consumed exactly
        // `rec.size` payload bytes.
        break;
    }
  }
  return workbook;
}

}  // namespace xlscraft::xls
