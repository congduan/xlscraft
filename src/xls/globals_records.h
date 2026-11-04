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

#ifndef SRC_XLS_GLOBALS_RECORDS_H_
#define SRC_XLS_GLOBALS_RECORDS_H_

#include <cstdint>
#include <expected>
#include <optional>
#include <vector>

#include "model/workbook.h"
#include "xls/record.h"

namespace xlscraft::xls::detail {

// Decoders for the M4 batch A globals records. Each takes the record payload
// as it appears in the Workbook stream and returns the IR fragment the
// workbook model keeps. Structural truncation is an Error; conditions this
// batch deliberately does not render (external references, ptgRef3d defined
// names) are reported through the caller's Diagnostics counters instead.

// Window1 ([MS-XLS] §2.4.345): 18 bytes of geometry and view flags.
std::expected<model::WindowGeometry, Error> ParseWindow1(const Record& rec);

// Date1904 ([MS-XLS] §2.4.77): f1904DateSystem as a 16-bit Boolean.
std::expected<bool, Error> ParseDate1904(const Record& rec);

// Lbl ([MS-XLS] §2.4.150): a defined name. Returns nullopt when the name is
// built-in or its parsed formula uses a token the RPN layer cannot render
// yet (notably ptgRef3d/ptgArea3d), so the caller can count the skip.
std::expected<std::optional<model::DefinedName>, Error> ParseLbl(
    const Record& rec);

// Style ([MS-XLS] §2.4.269): named cell style. Built-in styles carry an
// istyBuiltIn/iLevel pair instead of a name string.
std::expected<model::NamedStyle, Error> ParseStyle(const Record& rec);

// Palette ([MS-XLS] §2.4.188): ccv LongRGB entries replacing indexed
// colours 8..63.
std::expected<std::vector<model::RgbColor>, Error> ParsePalette(
    const Record& rec);

// BuiltInFnGroupCount ([MS-XLS] §2.4.30): count of built-in categories.
std::expected<uint16_t, Error> ParseBuiltInFnGroupCount(const Record& rec);

}  // namespace xlscraft::xls::detail

#endif  // SRC_XLS_GLOBALS_RECORDS_H_
