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

#ifndef SRC_XLS_SHEET_PARSER_H_
#define SRC_XLS_SHEET_PARSER_H_

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <vector>

#include "base/binary.h"
#include "model/workbook.h"
#include "xls/record.h"

namespace xlscraft::xls {

// Everything a worksheet substream contributes to the IR: cells plus the
// column/row geometry and merged-cell records. `columns` and `rows` keep
// record order because overlapping ColInfo ranges and repeated Row records
// are resolved by the writer (last record wins), matching Excel.
struct SheetData {
  std::vector<model::Cell> cells;
  std::vector<model::ColumnInfo> columns;
  std::vector<model::RowInfo> rows;
  std::vector<model::MergeRange> merges;
  // Non-fatal decode degradations (for example an unresolved shared-formula
  // member); the conversion still produces a sheet.
  std::vector<std::string> warnings;
  std::optional<uint16_t> default_col_width;
  std::optional<model::DefaultRowHeight> default_row_height;
  model::SheetProps props;
};

// Decodes the worksheet substream starting at `offset`, a BoundSheet8
// lbPlyPos ([MS-XLS] §2.4.28). The substream runs from its BOF to the matching
// EOF; BOF..EOF substreams nested inside it (embedded charts) are skipped.
// Cell records become cells; ColInfo, Row, DefColWidth and DefaultRowHeight
// become geometry; MergeCells ranges accumulate in record order. Records not
// yet mapped are skipped.
std::expected<SheetData, Error> ParseSheet(base::Bytes stream, uint32_t offset);

}  // namespace xlscraft::xls

#endif  // SRC_XLS_SHEET_PARSER_H_
