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

#include "xls/sheet_parser.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "base/binary.h"
#include "xls/record_codes.h"
#include "xls/unicode.h"

namespace xlscraft::xls {
namespace {

using base::Bytes;

// BOF ([MS-XLS] §2.4.21): a worksheet substream declares BIFF8 vers = 0x0600
// and dt = 0x0010.
constexpr size_t kBofFieldSize = 4;
constexpr uint16_t kBofVersBiff8 = 0x0600;
constexpr uint16_t kBofDtWorksheet = 0x0010;

// Cell records share the Cell structure ([MS-XLS] §2.5.19): rw (2), col (2),
// ixfe (2). The value-specific fields follow at offset 6.
constexpr size_t kCellRowOffset = 0;
constexpr size_t kCellColOffset = 2;
constexpr size_t kCellXfOffset = 4;

// LabelSst (§2.4.149): Cell + isst (4).
constexpr size_t kLabelSstSize = 10;
constexpr size_t kLabelSstIndexOffset = 6;

// Label (§2.4.148): Cell + XLUnicodeString (§2.5.294): cch (2), flags (1),
// then one or two bytes per character.
constexpr size_t kLabelCchOffset = 6;
constexpr size_t kLabelFlagsOffset = 8;
constexpr size_t kLabelCharsOffset = 9;
constexpr size_t kLabelHeaderSize = kLabelCharsOffset;
constexpr uint8_t kLabelHighByteFlag = 0x01;

// Blank (§2.4.20): a bare Cell structure with no value fields.
constexpr size_t kBlankSize = 6;

// MulBlank (§2.4.174): rw (2), colFirst (2), one IXFCell (2) per column,
// colLast (2).
constexpr size_t kMulBlankHeaderSize = 4;
constexpr size_t kMulBlankFooterSize = 2;
constexpr size_t kIxfeSize = 2;

// Number (§2.4.180): Cell + num (8-byte IEEE 754 double).
constexpr size_t kNumberSize = 14;
constexpr size_t kNumberValueOffset = 6;

// RK (§2.4.220): Cell + RkRec (6) = ixfe (2) + RkNumber (4).
constexpr size_t kRkSize = 10;
constexpr size_t kRkValueOffset = 6;

// MulRk (§2.4.175): rw (2), colFirst (2), rgrkrec (6 bytes per RkRec),
// colLast (2).
constexpr size_t kMulRkHeaderSize = 4;
constexpr size_t kMulRkFooterSize = 2;
constexpr size_t kRkRecSize = 6;
constexpr size_t kRkRecXfOffset = 0;
constexpr size_t kRkRecValueOffset = 2;

// BoolErr (§2.4.24): Cell + Bes ([MS-XLS] §2.5.10): bBoolErr (1), fError (1).
constexpr size_t kBoolErrSize = 8;
constexpr size_t kBoolErrValueOffset = 6;
constexpr size_t kBoolErrIsErrorOffset = 7;

// RkNumber ([MS-XLS] §2.5.217) flag bits.
constexpr uint32_t kRkDivideByHundred = 0x1u;
constexpr uint32_t kRkInteger = 0x2u;
constexpr uint32_t kRkValueMask = 0xFFFFFFFCu;
constexpr uint32_t kRkSignBit = 0x80000000u;
constexpr int64_t kTwoTo32 = 0x100000000LL;

// BIFF8 grid limit: columns A..IV (256 columns). Rows fit the u16 field.
constexpr uint16_t kMaxCol = 255;

std::expected<model::Cell, Error> ReadCellHeader(Bytes data, size_t minimum,
                                                 const char* record_name) {
  if (data.size() < minimum) {
    return std::unexpected(
        Error{std::string(record_name) + " record too short"});
  }
  model::Cell cell;
  cell.row = base::U16(data, kCellRowOffset);
  cell.col = base::U16(data, kCellColOffset);
  cell.xf_index = base::U16(data, kCellXfOffset);
  if (cell.col > kMaxCol) {
    return std::unexpected(
        Error{std::string(record_name) + " column is outside the BIFF8 grid"});
  }
  return cell;
}

std::expected<model::Cell, Error> ParseLabelSst(const Record& rec) {
  auto cell = ReadCellHeader(rec.data, kLabelSstSize, "LABELSST");
  if (!cell) {
    return cell;
  }
  cell->value = model::Text{base::U32(rec.data, kLabelSstIndexOffset)};
  return cell;
}

// Label ([MS-XLS] §2.4.148) inlines an XLUnicodeString ([MS-XLS] §2.5.294).
// Unlike an SST string it has no rich/phonetic fields and no Continue chain,
// so the characters must fit inside this record.
std::expected<model::Cell, Error> ParseLabel(const Record& rec) {
  auto cell = ReadCellHeader(rec.data, kLabelHeaderSize, "LABEL");
  if (!cell) {
    return cell;
  }
  const uint16_t cch = base::U16(rec.data, kLabelCchOffset);
  const bool high_byte =
      (rec.data[kLabelFlagsOffset] & kLabelHighByteFlag) != 0;
  const size_t char_bytes =
      high_byte ? static_cast<size_t>(cch) * 2 : static_cast<size_t>(cch);
  if (rec.data.size() - kLabelCharsOffset < char_bytes) {
    return std::unexpected(Error{"LABEL string out of bounds"});
  }
  const Bytes chars = rec.data.subspan(kLabelCharsOffset, char_bytes);
  cell->value = model::InlineText{high_byte ? detail::Utf16BytesToUtf8(chars)
                                            : detail::Latin1ToUtf8(chars)};
  return cell;
}

// Blank ([MS-XLS] §2.4.20) is a formatting placeholder: it carries only the
// Cell structure, so the decoded cell keeps its ixfe and a Blank value.
std::expected<model::Cell, Error> ParseBlank(const Record& rec) {
  return ReadCellHeader(rec.data, kBlankSize, "BLANK");
}

// MulBlank ([MS-XLS] §2.4.174): a row slice of styled blanks. Every entry is
// an IXFCell ([MS-XLS] §2.5.168), so the payload between colFirst and colLast
// must hold exactly one u16 per column.
std::expected<std::vector<model::Cell>, Error> ParseMulBlank(
    const Record& rec) {
  if (rec.data.size() < kMulBlankHeaderSize + kMulBlankFooterSize) {
    return std::unexpected(Error{"MULBLANK record too short"});
  }
  const size_t entries_size =
      rec.data.size() - kMulBlankHeaderSize - kMulBlankFooterSize;
  if (entries_size % kIxfeSize != 0) {
    return std::unexpected(
        Error{"MULBLANK record has a truncated IXFCell array"});
  }
  const uint16_t row = base::U16(rec.data, kCellRowOffset);
  const uint32_t col_first = base::U16(rec.data, kCellColOffset);
  const uint32_t col_last =
      base::U16(rec.data, rec.data.size() - kMulBlankFooterSize);
  const size_t count = entries_size / kIxfeSize;
  if (count == 0 || col_last < col_first || col_last - col_first != count - 1) {
    return std::unexpected(
        Error{"MULBLANK colLast does not match the IXFCell array"});
  }
  std::vector<model::Cell> cells;
  cells.reserve(count);
  for (size_t i = 0; i < count; ++i) {
    const uint32_t col = col_first + i;
    if (col > kMaxCol) {
      return std::unexpected(
          Error{"MULBLANK column is outside the BIFF8 grid"});
    }
    model::Cell cell;
    cell.row = row;
    cell.col = static_cast<uint16_t>(col);
    cell.xf_index = base::U16(rec.data, kMulBlankHeaderSize + i * kIxfeSize);
    cells.push_back(std::move(cell));
  }
  return cells;
}

std::expected<model::Cell, Error> ParseNumber(const Record& rec) {
  auto cell = ReadCellHeader(rec.data, kNumberSize, "NUMBER");
  if (!cell) {
    return cell;
  }
  const uint64_t bits = base::U64(rec.data, kNumberValueOffset);
  double value = 0.0;
  std::memcpy(&value, &bits, sizeof(value));
  cell->value = model::Number{value};
  return cell;
}

// RkNumber ([MS-XLS] §2.5.217): bit 0 divides the decoded value by 100;
// bit 1 selects a signed 30-bit integer, otherwise the 30 bits are the most
// significant half of an IEEE 754 double whose low 34 bits are zero.
double DecodeRk(uint32_t rk) {
  const uint32_t raw = rk & kRkValueMask;
  double value = 0.0;
  if ((rk & kRkInteger) != 0) {
    // Sign-extend the 30-bit value without relying on implementation-defined
    // arithmetic right shift. `raw` is a multiple of four, so the division is
    // exact and yields the integer the spec describes.
    const int64_t signed_raw = (raw & kRkSignBit) != 0
                                   ? static_cast<int64_t>(raw) - kTwoTo32
                                   : static_cast<int64_t>(raw);
    value = static_cast<double>(signed_raw / 4);
  } else {
    const uint64_t bits = static_cast<uint64_t>(raw) << 32;
    std::memcpy(&value, &bits, sizeof(value));
  }
  if ((rk & kRkDivideByHundred) != 0) {
    value /= 100.0;
  }
  return value;
}

std::expected<model::Cell, Error> ParseRk(const Record& rec) {
  auto cell = ReadCellHeader(rec.data, kRkSize, "RK");
  if (!cell) {
    return cell;
  }
  cell->value = model::Number{DecodeRk(base::U32(rec.data, kRkValueOffset))};
  return cell;
}

std::expected<std::vector<model::Cell>, Error> ParseMulRk(const Record& rec) {
  if (rec.data.size() < kMulRkHeaderSize + kMulRkFooterSize) {
    return std::unexpected(Error{"MULRK record too short"});
  }
  const size_t entries_size =
      rec.data.size() - kMulRkHeaderSize - kMulRkFooterSize;
  if (entries_size % kRkRecSize != 0) {
    return std::unexpected(Error{"MULRK record has a truncated RkRec array"});
  }
  const uint16_t row = base::U16(rec.data, kCellRowOffset);
  const uint32_t col_first = base::U16(rec.data, kCellColOffset);
  const uint32_t col_last =
      base::U16(rec.data, rec.data.size() - kMulRkFooterSize);
  const size_t count = entries_size / kRkRecSize;
  // MulRk ([MS-XLS] §2.4.175): the RkRec array covers colFirst..colLast, so
  // the entry count is determined by the two column fields and must agree
  // with the payload length. A single entry has colFirst == colLast.
  if (count == 0 || col_last < col_first || col_last - col_first != count - 1) {
    return std::unexpected(
        Error{"MULRK colLast does not match the RkRec array"});
  }
  std::vector<model::Cell> cells;
  cells.reserve(count);
  for (size_t i = 0; i < count; ++i) {
    const size_t entry = kMulRkHeaderSize + i * kRkRecSize;
    const uint32_t col = col_first + i;
    if (col > kMaxCol) {
      return std::unexpected(Error{"MULRK column is outside the BIFF8 grid"});
    }
    model::Cell cell;
    cell.row = row;
    cell.col = static_cast<uint16_t>(col);
    cell.xf_index = base::U16(rec.data, entry + kRkRecXfOffset);
    cell.value =
        model::Number{DecodeRk(base::U32(rec.data, entry + kRkRecValueOffset))};
    cells.push_back(std::move(cell));
  }
  return cells;
}

std::expected<model::Cell, Error> ParseBoolErr(const Record& rec) {
  auto cell = ReadCellHeader(rec.data, kBoolErrSize, "BOOLERR");
  if (!cell) {
    return cell;
  }
  const uint8_t raw = rec.data[kBoolErrValueOffset];
  const uint8_t is_error = rec.data[kBoolErrIsErrorOffset];
  if (is_error == 0) {
    // Bes ([MS-XLS] §2.5.10): the Boolean form admits 0x00 and 0x01, but
    // the product-behavior note records that Excel can save an error code
    // in the value field with fError = 0. Anything above 1 is therefore
    // degraded to an error cell instead of rejecting the workbook.
    cell->value = raw > 1 ? model::CellValue{model::ErrorValue{raw}}
                          : model::CellValue{model::Bool{raw != 0}};
  } else if (is_error == 1) {
    cell->value = model::ErrorValue{raw};
  } else {
    return std::unexpected(Error{"BOOLERR fError is not 0 or 1"});
  }
  return cell;
}

// Appends the cells carried by one record; records this batch does not decode
// contribute nothing.
std::expected<void, Error> AppendCells(const Record& rec,
                                       std::vector<model::Cell>& cells) {
  switch (rec.id) {
    case kRecLabelSst: {
      auto cell = ParseLabelSst(rec);
      if (!cell) {
        return std::unexpected(std::move(cell.error()));
      }
      cells.push_back(std::move(*cell));
      return {};
    }
    case kRecLabel: {
      auto cell = ParseLabel(rec);
      if (!cell) {
        return std::unexpected(std::move(cell.error()));
      }
      cells.push_back(std::move(*cell));
      return {};
    }
    case kRecBlank: {
      auto cell = ParseBlank(rec);
      if (!cell) {
        return std::unexpected(std::move(cell.error()));
      }
      cells.push_back(std::move(*cell));
      return {};
    }
    case kRecNumber: {
      auto cell = ParseNumber(rec);
      if (!cell) {
        return std::unexpected(std::move(cell.error()));
      }
      cells.push_back(std::move(*cell));
      return {};
    }
    case kRecRk: {
      auto cell = ParseRk(rec);
      if (!cell) {
        return std::unexpected(std::move(cell.error()));
      }
      cells.push_back(std::move(*cell));
      return {};
    }
    case kRecMulRk: {
      auto batch = ParseMulRk(rec);
      if (!batch) {
        return std::unexpected(std::move(batch.error()));
      }
      cells.insert(cells.end(), std::make_move_iterator(batch->begin()),
                   std::make_move_iterator(batch->end()));
      return {};
    }
    case kRecMulBlank: {
      auto batch = ParseMulBlank(rec);
      if (!batch) {
        return std::unexpected(std::move(batch.error()));
      }
      cells.insert(cells.end(), std::make_move_iterator(batch->begin()),
                   std::make_move_iterator(batch->end()));
      return {};
    }
    case kRecBoolErr: {
      auto cell = ParseBoolErr(rec);
      if (!cell) {
        return std::unexpected(std::move(cell.error()));
      }
      cells.push_back(std::move(*cell));
      return {};
    }
    default:
      return {};
  }
}

}  // namespace

std::expected<std::vector<model::Cell>, Error> ParseSheet(Bytes stream,
                                                          uint32_t offset) {
  if (offset > stream.size() || stream.size() - offset < kRecordHeaderSize) {
    return std::unexpected(Error{"sheet substream offset is out of bounds"});
  }
  RecordStream records(stream.subspan(offset));
  auto first = records.Next();
  if (!first) {
    return std::unexpected(std::move(first.error()));
  }
  if (!first->has_value()) {
    return std::unexpected(Error{"sheet substream is empty"});
  }
  if ((*first)->id != kRecBof) {
    return std::unexpected(Error{"sheet substream does not start with BOF"});
  }
  const Bytes bof = (*first)->data;
  if (bof.size() < kBofFieldSize) {
    return std::unexpected(Error{"sheet BOF record too short"});
  }
  if (base::U16(bof, 0) != kBofVersBiff8) {
    return std::unexpected(Error{"sheet BOF vers is not BIFF8 (0x0600)"});
  }
  if (base::U16(bof, 2) != kBofDtWorksheet) {
    return std::unexpected(Error{"sheet BOF dt is not a worksheet (0x0010)"});
  }

  std::vector<model::Cell> cells;
  int nested = 0;
  for (;;) {
    auto next = records.Next();
    if (!next) {
      return std::unexpected(std::move(next.error()));
    }
    if (!next->has_value()) {
      return std::unexpected(Error{"sheet substream has no EOF"});
    }
    const Record& rec = **next;
    if (rec.id == kRecBof) {
      ++nested;
      continue;
    }
    if (rec.id == kRecEof) {
      if (nested == 0) {
        break;
      }
      --nested;
      continue;
    }
    if (nested > 0) {
      continue;
    }
    auto appended = AppendCells(rec, cells);
    if (!appended) {
      return std::unexpected(std::move(appended.error()));
    }
  }
  return cells;
}

}  // namespace xlscraft::xls
