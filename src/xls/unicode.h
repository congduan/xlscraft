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

#ifndef SRC_XLS_UNICODE_H_
#define SRC_XLS_UNICODE_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "base/binary.h"
#include "base/utf8.h"

namespace xlscraft::xls::detail {

// U+FFFD, emitted for unpaired surrogates and other undecodable input.
inline constexpr uint32_t kReplacementCharacter = 0xFFFD;

// Encodes UTF-16 code units as UTF-8. Surrogate pairs are joined; lone
// surrogates become U+FFFD. Taking code units rather than bytes lets callers
// concatenate a string that Continue records split anywhere, including
// between the halves of a surrogate pair.
inline std::string Utf16ToUtf8(std::u16string_view units) {
  std::string out;
  out.reserve(units.size());
  for (size_t i = 0; i < units.size(); ++i) {
    uint32_t cp = units[i];
    if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < units.size()) {
      const uint32_t low = units[i + 1];
      if (low >= 0xDC00 && low <= 0xDFFF) {
        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
        ++i;
      }
    }
    if (cp >= 0xD800 && cp <= 0xDFFF) {
      cp = kReplacementCharacter;
    }
    base::AppendUtf8(out, cp);
  }
  return out;
}

// Decodes UTF-16LE bytes. A trailing odd byte is ignored.
inline std::string Utf16BytesToUtf8(base::Bytes in) {
  std::u16string units;
  units.reserve(in.size() / 2);
  for (size_t i = 0; i + 1 < in.size(); i += 2) {
    units.push_back(static_cast<char16_t>(base::U16(in, i)));
  }
  return Utf16ToUtf8(units);
}

// Decodes one byte per character, each byte directly representing
// U+0000..U+00FF ([MS-XLS] §2.5.240). This is NOT the workbook's ANSI code
// page: compressed strings are Latin-1 regardless of the CodePage record.
inline std::string Latin1ToUtf8(base::Bytes in) {
  std::string out;
  out.reserve(in.size());
  for (const uint8_t c : in) {
    base::AppendUtf8(out, c);
  }
  return out;
}

}  // namespace xlscraft::xls::detail

#endif  // SRC_XLS_UNICODE_H_
