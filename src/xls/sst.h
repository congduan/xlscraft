// Copyright 2026 The xlscraft Authors. All Rights Reserved.
//
// SPDX-License-Identifier: MIT
//
// Full license text: see the LICENSE file in the repository root.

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
