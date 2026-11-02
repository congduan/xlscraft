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

#ifndef SRC_XLSX_WRITER_H_
#define SRC_XLSX_WRITER_H_

#include <cstdint>
#include <expected>
#include <string>
#include <vector>

#include "model/workbook.h"

namespace xlscraft::xlsx {

// Failure of the SpreadsheetML layer.
struct Error {
  std::string message;
};

// Serializes `workbook` as an ECMA-376 SpreadsheetML package (zip bytes).
// Worksheet sheets are written as sheetN.xml in sheet-table order; cells
// reference Workbook::sst through xl/sharedStrings.xml. Macro, chart and VBA
// sheets are skipped, matching model::IsWritable.
std::expected<std::vector<uint8_t>, Error> Write(
    const model::Workbook& workbook);

}  // namespace xlscraft::xlsx

#endif  // SRC_XLSX_WRITER_H_
