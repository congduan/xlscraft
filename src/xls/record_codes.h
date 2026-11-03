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

#ifndef SRC_XLS_RECORD_CODES_H_
#define SRC_XLS_RECORD_CODES_H_

#include <cstdint>

namespace xlscraft::xls {

// BIFF8 record identifiers ([MS-XLS] §2.3 Record Enumeration). One constant
// per record so dispatch never carries a bare number; each line names the
// section that defines the record and mirrors docs/RECORD-COVERAGE.md.

inline constexpr uint16_t kRecBof = 0x0809;          // §2.4.21 BOF
inline constexpr uint16_t kRecEof = 0x000A;          // §2.4.103 EOF
inline constexpr uint16_t kRecBoundSheet = 0x0085;   // §2.4.28 BoundSheet8
inline constexpr uint16_t kRecSst = 0x00FC;          // §2.4.265 SST
inline constexpr uint16_t kRecContinue = 0x003C;     // §2.4.58 Continue
inline constexpr uint16_t kRecCodepage = 0x0042;     // §2.4.52 CodePage
inline constexpr uint16_t kRecLabelSst = 0x00FD;     // §2.4.149 LabelSst
inline constexpr uint16_t kRecLabel = 0x0204;        // §2.4.148 Label
inline constexpr uint16_t kRecBlank = 0x0201;        // §2.4.20 Blank
inline constexpr uint16_t kRecNumber = 0x0203;       // §2.4.180 Number
inline constexpr uint16_t kRecRk = 0x027E;           // §2.4.220 RK
inline constexpr uint16_t kRecMulRk = 0x00BD;        // §2.4.175 MulRk
inline constexpr uint16_t kRecMulBlank = 0x00BE;     // §2.4.174 MulBlank
inline constexpr uint16_t kRecBoolErr = 0x0205;      // §2.4.24 BoolErr
inline constexpr uint16_t kRecFont = 0x0031;         // §2.4.146 Font
inline constexpr uint16_t kRecFormat = 0x041E;       // §2.4.166 Format
inline constexpr uint16_t kRecXf = 0x00E0;           // §2.4.173 XF
inline constexpr uint16_t kRecDefColWidth = 0x0055;  // §2.4.89 DefColWidth
inline constexpr uint16_t kRecColInfo = 0x007D;      // §2.4.53 ColInfo
inline constexpr uint16_t kRecRow = 0x0208;          // §2.4.221 Row
inline constexpr uint16_t kRecDefaultRowHeight = 0x0225;  // §2.4.87
inline constexpr uint16_t kRecMergeCells = 0x00E5;  // §2.4.168 MergeCells
inline constexpr uint16_t kRecFormula = 0x0006;     // §2.4.127 Formula
inline constexpr uint16_t kRecString = 0x0207;      // §2.4.207 String
inline constexpr uint16_t kRecArray = 0x0221;       // §2.4.19 Array
inline constexpr uint16_t kRecSharedFmla = 0x04BC;  // §2.4.232 SharedFmla

}  // namespace xlscraft::xls

#endif  // SRC_XLS_RECORD_CODES_H_
