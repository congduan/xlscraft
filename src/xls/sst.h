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

#ifndef SRC_XLS_SST_H_
#define SRC_XLS_SST_H_

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

#include "base/binary.h"
#include "xls/record.h"

namespace xlscraft::xls {

// Decoded SST ([MS-XLS] §2.4.265): the unique strings in table order and the
// declared total reference count (cstTotal).
struct SharedStrings {
  uint32_t total = 0;
  std::vector<std::string> strings;  // UTF-8
};

// Decodes an SST record and the Continue records that directly follow it.
// `segments[0]` is the SST payload; the remaining entries are the payloads of
// the Continue records in stream order.
//
// The chain is passed as segments instead of a copy because a string may split
// across records, and every continuation of its character data starts with a
// fresh fHighByte byte ([MS-XLS] §2.5.293). Rich-text runs (fRichSt) and the
// phonetic ExtRst (fExtSt) are skipped; only the text is retained.
std::expected<SharedStrings, Error> ParseSst(
    std::span<const base::Bytes> segments);

}  // namespace xlscraft::xls

#endif  // SRC_XLS_SST_H_
