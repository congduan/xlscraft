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
