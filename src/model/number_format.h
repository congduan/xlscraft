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

#ifndef SRC_MODEL_NUMBER_FORMAT_H_
#define SRC_MODEL_NUMBER_FORMAT_H_

#include <cstdint>
#include <string_view>

namespace xlscraft::model {

// ECMA-376 Part 1 §18.8.30: the built-in number formats. SpreadsheetML
// consumers already know these identifiers, so the writer never emits a
// <numFmt> element for an identifier with a non-empty code here — the
// identifier alone is enough.
//
// The table is exactly the list §18.8.30 defines. Identifiers 5-8 and 41-44
// are deliberately absent: the spec leaves them locale-dependent, and
// Microsoft's companion documentation says their formatCode attribute governs
// the rendering. A FORMAT record that defines one is therefore written as a
// custom <numFmt>. Ids 23-36 and everything above 49 are reserved or custom.
inline std::string_view BuiltinNumberFormatCode(uint16_t id) {
  switch (id) {
    case 0:
      return "General";
    case 1:
      return "0";
    case 2:
      return "0.00";
    case 3:
      return "#,##0";
    case 4:
      return "#,##0.00";
    case 9:
      return "0%";
    case 10:
      return "0.00%";
    case 11:
      return "0.00E+00";
    case 12:
      return "# ?/?";
    case 13:
      return "# ?\?/??";  // \? keeps the trigraph out of the source
    case 14:
      return "mm-dd-yy";
    case 15:
      return "d-mmm-yy";
    case 16:
      return "d-mmm";
    case 17:
      return "mmm-yy";
    case 18:
      return "h:mm AM/PM";
    case 19:
      return "h:mm:ss AM/PM";
    case 20:
      return "h:mm";
    case 21:
      return "h:mm:ss";
    case 22:
      return "m/d/yy h:mm";
    case 37:
      return "#,##0 ;(#,##0)";
    case 38:
      return "#,##0 ;[Red](#,##0)";
    case 39:
      return "#,##0.00;(#,##0.00)";
    case 40:
      return "#,##0.00;[Red](#,##0.00)";
    case 45:
      return "mm:ss";
    case 46:
      return "[h]:mm:ss";
    case 47:
      return "mmss.0";
    case 48:
      return "##0.0E+0";
    case 49:
      return "@";
    default:
      return {};
  }
}

// First identifier reserved for custom formats ([MS-XLS] §2.5.165: custom
// identifiers are 0x00A4..0x0188). Identifiers below this value that are not
// in the built-in table (5-8, 23-36, 41-44) still need their FORMAT record.
inline constexpr uint16_t kFirstCustomNumberFormatId = 164;

}  // namespace xlscraft::model

#endif  // SRC_MODEL_NUMBER_FORMAT_H_
