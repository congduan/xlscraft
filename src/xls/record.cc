// Copyright 2026 The xlscraft Authors. All Rights Reserved.
//
// SPDX-License-Identifier: MIT
//
// Full license text: see the LICENSE file in the repository root.

#include "xls/record.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

#include "base/binary.h"

namespace xlscraft::xls {

std::expected<std::optional<Record>, Error> RecordStream::Next() {
  if (pos_ == bytes_.size()) {
    return std::optional<Record>();
  }
  if (bytes_.size() - pos_ < kRecordHeaderSize) {
    return std::unexpected(ErrorAt("truncated record header", base_ + pos_));
  }
  const uint16_t id = base::U16(bytes_, pos_);
  const uint16_t size = base::U16(bytes_, pos_ + 2);
  const size_t header_pos = pos_;
  const size_t data_pos = pos_ + kRecordHeaderSize;
  if (size > bytes_.size() - data_pos) {
    return std::unexpected(ErrorAt("record data out of bounds", base_ + pos_));
  }
  pos_ = data_pos + size;
  return std::optional<Record>(
      Record{id, size, base_ + header_pos, bytes_.subspan(data_pos, size)});
}

}  // namespace xlscraft::xls
