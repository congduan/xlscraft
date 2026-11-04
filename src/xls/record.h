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

#ifndef SRC_XLS_RECORD_H_
#define SRC_XLS_RECORD_H_

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>

#include "base/binary.h"

namespace xlscraft::xls {

// Failure of the BIFF8 layer. The message is user-facing, so a code enum
// would only add a translation step for no gain at this layer's size.
struct Error {
  std::string message;
};

// Appends the failing record's stream position to a corruption message so a
// hex dump of the input can be aligned with it.
inline Error ErrorAt(std::string message, size_t offset) {
  message += " at offset ";
  message += std::to_string(offset);
  return Error{std::move(message)};
}

// The fixed prefix of every BIFF8 record ([MS-XLS] §2.1.4): type, payload
// size and payload view. `data` aliases the caller's stream buffer.
inline constexpr size_t kRecordHeaderSize = 4;

struct Record {
  uint16_t id;
  uint16_t size;
  // Offset of the record header within the byte range the RecordStream was
  // constructed on. Corruption messages carry it so a hex dump of the input
  // can be aligned with the failing record.
  size_t offset;
  base::Bytes data;
};

// Sequential reader over a BIFF8 record stream. It never copies or reorders:
// a record's payload points into the buffer passed to the constructor, so the
// buffer must outlive the stream.
class RecordStream {
 public:
  // `base` is the stream position of `bytes[0]`; it shifts every offset this
  // class reports. ParseSheet uses it so its errors show positions in the
  // whole Workbook stream, not inside the subspan it hands over.
  explicit RecordStream(base::Bytes bytes, size_t base = 0)
      : bytes_(bytes), base_(base) {}

  // Returns the next record; nullopt at end of stream; an Error (carrying the
  // record's stream offset) when the header is truncated or the declared
  // payload runs past the end.
  std::expected<std::optional<Record>, Error> Next();

 private:
  base::Bytes bytes_;
  size_t base_ = 0;
  size_t pos_ = 0;
};

}  // namespace xlscraft::xls

#endif  // SRC_XLS_RECORD_H_
