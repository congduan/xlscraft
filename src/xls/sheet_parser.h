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
#include <vector>

#include "base/binary.h"
#include "model/workbook.h"
#include "xls/record.h"

namespace xlscraft::xls {

// Decodes the worksheet substream starting at `offset`, a BoundSheet8
// lbPlyPos ([MS-XLS] §2.4.28). The substream runs from its BOF to the matching
// EOF; BOF..EOF substreams nested inside it (embedded charts) are skipped.
// LabelSst, Number, RK, MulRk and BoolErr become cells; other cell records
// (Blank/MulBlank, Label, Formula) are skipped until their batch lands.
std::expected<std::vector<model::Cell>, Error> ParseSheet(base::Bytes stream,
                                                          uint32_t offset);

}  // namespace xlscraft::xls

#endif  // SRC_XLS_SHEET_PARSER_H_
