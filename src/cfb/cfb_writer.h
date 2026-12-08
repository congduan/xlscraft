// Copyright 2026 The xlscraft Authors. All Rights Reserved.
//
// SPDX-License-Identifier: MIT
//
// Full license text: see the LICENSE file in the repository root.

#ifndef SRC_CFB_CFB_WRITER_H_
#define SRC_CFB_CFB_WRITER_H_

#include <cstdint>
#include <expected>
#include <string_view>
#include <vector>

#include "cfb/cfb_reader.h"

namespace xlscraft::cfb {
// Repackage one ObjectPool child storage as an independent CFB file.
std::expected<std::vector<uint8_t>, Error> RepackageStorage(
    const CfbReader& reader, std::string_view storage_path);
}  // namespace xlscraft::cfb

#endif  // SRC_CFB_CFB_WRITER_H_
