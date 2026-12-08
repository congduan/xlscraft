// Copyright 2026 The xlscraft Authors. All Rights Reserved.
//
// SPDX-License-Identifier: MIT
//
// Full license text: see the LICENSE file in the repository root.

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
