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
#include <expected>
#include <utility>
#include <vector>

#include "base/binary.h"
#include "xls/record_codes.h"

namespace xlscraft::xls {
namespace {

using base::Bytes;

// BOF ([MS-XLS] §2.4.21): a worksheet substream declares BIFF8 vers = 0x0600
// and dt = 0x0010.
constexpr size_t kBofFieldSize = 4;
constexpr uint16_t kBofVersBiff8 = 0x0600;
constexpr uint16_t kBofDtWorksheet = 0x0010;

// LabelSst ([MS-XLS] §2.4.149): rw (2) + col (2) + ixfe (2) + isst (4).
constexpr size_t kLabelSstSize = 10;
constexpr size_t kLabelSstRowOffset = 0;
constexpr size_t kLabelSstColOffset = 2;
constexpr size_t kLabelSstXfOffset = 4;
constexpr size_t kLabelSstIndexOffset = 6;

// BIFF8 grid limit: columns A..IV (256 columns). Rows fit the u16 field.
constexpr uint16_t kMaxCol = 255;

std::expected<model::Cell, Error> ParseLabelSst(const Record& rec) {
  if (rec.data.size() < kLabelSstSize) {
    return std::unexpected(Error{"LABELSST record too short"});
  }
  model::Cell cell;
  cell.row = base::U16(rec.data, kLabelSstRowOffset);
  cell.col = base::U16(rec.data, kLabelSstColOffset);
  cell.xf_index = base::U16(rec.data, kLabelSstXfOffset);
  cell.sst_index = base::U32(rec.data, kLabelSstIndexOffset);
  if (cell.col > kMaxCol) {
    return std::unexpected(Error{"LABELSST column is outside the BIFF8 grid"});
  }
  return cell;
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
    if (nested > 0 || rec.id != kRecLabelSst) {
      continue;
    }
    auto cell = ParseLabelSst(rec);
    if (!cell) {
      return std::unexpected(std::move(cell.error()));
    }
    cells.push_back(std::move(*cell));
  }
  return cells;
}

}  // namespace xlscraft::xls
