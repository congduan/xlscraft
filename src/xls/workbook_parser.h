// Copyright 2026 The xlscraft Authors. All Rights Reserved.
//
// SPDX-License-Identifier: MIT
//
// Full license text: see the LICENSE file in the repository root.

#ifndef SRC_XLS_WORKBOOK_PARSER_H_
#define SRC_XLS_WORKBOOK_PARSER_H_

#include <expected>
#include <optional>
#include <string>

#include "base/binary.h"
#include "model/workbook.h"
#include "xls/record.h"

namespace xlscraft::xls {

// Caller-supplied conversion context. Kept separate from the stream so the
// same parser entry points serve the CLI, the C API and tests.
struct ParseOptions {
  // Workbook password. nullopt means "not supplied"; an empty string is a
  // supplied empty password (Excel treats it as a real password).
  std::optional<std::string> password;
};

// Parses the workbook globals substream ([MS-XLS] §2.1.7.2): the records
// between the first BOF and the matching EOF. Sheet substreams are not read;
// use ParseWorkbook for the whole stream. An encrypted workbook is rejected
// with a message naming the encryption family; `options.password` only
// changes that message until M6 batch 2 implements decryption.
std::expected<model::Workbook, Error> ParseGlobals(
    base::Bytes stream, const ParseOptions& options = {});

// Parses the whole Workbook stream: the globals substream, then every
// worksheet substream located by SheetEntry::boundsheet_pos. Macro, chart and
// VBA substreams are kept in the sheet table but their cells are not read.
std::expected<model::Workbook, Error> ParseWorkbook(
    base::Bytes stream, const ParseOptions& options = {});

}  // namespace xlscraft::xls

#endif  // SRC_XLS_WORKBOOK_PARSER_H_
