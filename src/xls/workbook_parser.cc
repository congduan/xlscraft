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
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/binary.h"
#include "base/charset.h"
#include "xls/record_codes.h"
#include "xls/sheet_parser.h"
#include "xls/sst.h"
#include "xls/unicode.h"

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

// grbit ([MS-XLS] §2.5.14): low two bits hsState (visibility), high byte dt
// (substream type); reserved bits in between are ignored.
constexpr uint16_t kHsStateMask = 0x0003;
constexpr uint8_t kHighByteFlag = 0x01;
constexpr uint16_t kSheetTypeShift = 8;

// BOF ([MS-XLS] §2.4.21): field layout and the constants required of a
// workbook globals substream.
constexpr size_t kBofFieldSize = 4;  // vers (2) + dt (2)
constexpr uint16_t kBofVersBiff8 = 0x0600;
constexpr uint16_t kBofDtGlobals = 0x0005;

std::expected<model::SheetEntry, Error> ParseBoundSheet(const Record& rec) {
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
  const uint16_t grbit = base::U16(data, kBoundSheetGrbitOffset);
  switch (grbit & kHsStateMask) {
    case 0:
      entry.visibility = model::SheetVisibility::kVisible;
      break;
    case 1:
      entry.visibility = model::SheetVisibility::kHidden;
      break;
    case 2:
      entry.visibility = model::SheetVisibility::kVeryHidden;
      break;
    default:
      return std::unexpected(Error{"BOUNDSHEET hsState 3 is reserved"});
  }
  switch (grbit >> kSheetTypeShift) {
    case 0x0000:
      entry.type = model::SheetType::kWorksheet;
      break;
    case 0x0001:
      entry.type = model::SheetType::kMacroSheet;
      break;
    case 0x0002:
      entry.type = model::SheetType::kChart;
      break;
    case 0x0006:
      entry.type = model::SheetType::kVbaModule;
      break;
    default:
      return std::unexpected(Error{"BOUNDSHEET dt is not a known sheet type"});
  }
  entry.name =
      high_byte ? detail::Utf16BytesToUtf8(chars) : detail::Latin1ToUtf8(chars);
  return entry;
}

// Consumes the SST and the Continue records that follow it. The SST payload is
// the first segment; each record after it extends the table. Any other record
// ends the chain and is returned through `pending` for the caller to handle.
std::expected<void, Error> ReadSstChain(RecordStream& records, Record first,
                                        std::optional<Record>& pending,
                                        model::Workbook& workbook) {
  std::vector<Bytes> segments{first.data};
  for (;;) {
    auto next = records.Next();
    if (!next) {
      return std::unexpected(std::move(next.error()));
    }
    if (!next->has_value()) {
      // End of stream while the chain was open: let the globals loop report
      // the missing EOF, which names the real problem.
      return {};
    }
    if ((*next)->id != kRecContinue) {
      pending = **next;
      break;
    }
    segments.push_back((*next)->data);
  }
  auto strings = ParseSst(segments);
  if (!strings) {
    return std::unexpected(std::move(strings.error()));
  }
  workbook.sst_total = strings->total;
  workbook.sst = std::move(strings->strings);
  return {};
}

}  // namespace

std::expected<model::Workbook, Error> ParseGlobals(Bytes stream) {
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
  if (const Bytes bof = (*first)->data; bof.size() < kBofFieldSize) {
    return std::unexpected(Error{"BOF record too short"});
  } else {
    // [MS-XLS] §2.4.21: the globals substream BOF has vers = 0x0600 (BIFF8)
    // and dt = 0x0005 (workbook globals).
    const uint16_t vers = base::U16(bof, 0);
    const uint16_t dt = base::U16(bof, 2);
    if (vers != kBofVersBiff8) {
      return std::unexpected(Error{"BOF vers is not BIFF8 (0x0600)"});
    }
    if (dt != kBofDtGlobals) {
      return std::unexpected(Error{"BOF dt is not workbook globals (0x0005)"});
    }
  }

  model::Workbook workbook;
  bool has_sst = false;
  std::optional<Record> pending;
  for (;;) {
    if (!pending.has_value()) {
      auto next = records.Next();
      if (!next) {
        return std::unexpected(std::move(next.error()));
      }
      if (!next->has_value()) {
        return std::unexpected(Error{"workbook globals have no EOF"});
      }
      pending = **next;
    }
    const Record rec = *pending;
    pending.reset();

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
        auto sheet = ParseBoundSheet(rec);
        if (!sheet) {
          return std::unexpected(std::move(sheet.error()));
        }
        workbook.sheets.push_back(std::move(*sheet));
        break;
      }
      case kRecSst: {
        if (has_sst) {
          return std::unexpected(Error{"duplicate SST record"});
        }
        has_sst = true;
        auto read = ReadSstChain(records, rec, pending, workbook);
        if (!read) {
          return std::unexpected(std::move(read.error()));
        }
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

std::expected<model::Workbook, Error> ParseWorkbook(Bytes stream) {
  auto workbook = ParseGlobals(stream);
  if (!workbook) {
    return workbook;
  }
  for (auto& sheet : workbook->sheets) {
    if (!model::IsWritable(sheet.type)) {
      continue;
    }
    auto cells = ParseSheet(stream, sheet.boundsheet_pos);
    if (!cells) {
      return std::unexpected(std::move(cells.error()));
    }
    for (const model::Cell& cell : *cells) {
      const auto* text = std::get_if<model::Text>(&cell.value);
      if (text != nullptr && text->sst_index >= workbook->sst.size()) {
        return std::unexpected(
            Error{"LABELSST shared-string index is out of range"});
      }
    }
    sheet.cells = std::move(*cells);
  }
  return workbook;
}

}  // namespace xlscraft::xls
