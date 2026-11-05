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

inline constexpr uint16_t kRecBof = 0x0809;           // §2.4.21 BOF
inline constexpr uint16_t kRecEof = 0x000A;           // §2.4.103 EOF
inline constexpr uint16_t kRecBoundSheet = 0x0085;    // §2.4.28 BoundSheet8
inline constexpr uint16_t kRecSst = 0x00FC;           // §2.4.265 SST
inline constexpr uint16_t kRecContinue = 0x003C;      // §2.4.58 Continue
inline constexpr uint16_t kRecCodepage = 0x0042;      // §2.4.52 CodePage
inline constexpr uint16_t kRecFilePass = 0x002F;      // §2.4.117 FilePass
inline constexpr uint16_t kRecUserExcl = 0x0194;      // §2.4.339 UsrExcl
inline constexpr uint16_t kRecFileLock = 0x0195;      // §2.4.116 FileLock
inline constexpr uint16_t kRecInterfaceHdr = 0x00E1;  // §2.4.146 InterfaceHdr
inline constexpr uint16_t kRecRrdInfo = 0x0196;       // §2.4.227 RRDInfo
inline constexpr uint16_t kRecRrdHead = 0x0138;       // §2.4.226 RRDHead
inline constexpr uint16_t kRecLabelSst = 0x00FD;      // §2.4.149 LabelSst
inline constexpr uint16_t kRecDimensions = 0x0200;    // §2.4.93 Dimensions
inline constexpr uint16_t kRecLabel = 0x0204;         // §2.4.148 Label
inline constexpr uint16_t kRecBlank = 0x0201;         // §2.4.20 Blank
inline constexpr uint16_t kRecNumber = 0x0203;        // §2.4.180 Number
inline constexpr uint16_t kRecRk = 0x027E;            // §2.4.220 RK
inline constexpr uint16_t kRecMulRk = 0x00BD;         // §2.4.175 MulRk
inline constexpr uint16_t kRecMulBlank = 0x00BE;      // §2.4.174 MulBlank
inline constexpr uint16_t kRecBoolErr = 0x0205;       // §2.4.24 BoolErr
inline constexpr uint16_t kRecFont = 0x0031;          // §2.4.146 Font
inline constexpr uint16_t kRecFormat = 0x041E;        // §2.4.166 Format
inline constexpr uint16_t kRecXf = 0x00E0;            // §2.4.173 XF
inline constexpr uint16_t kRecDefColWidth = 0x0055;   // §2.4.89 DefColWidth
inline constexpr uint16_t kRecColInfo = 0x007D;       // §2.4.53 ColInfo
inline constexpr uint16_t kRecRow = 0x0208;           // §2.4.221 Row
inline constexpr uint16_t kRecDefaultRowHeight = 0x0225;  // §2.4.87
inline constexpr uint16_t kRecMergeCells = 0x00E5;  // §2.4.168 MergeCells
inline constexpr uint16_t kRecFormula = 0x0006;     // §2.4.127 Formula
inline constexpr uint16_t kRecString = 0x0207;      // §2.4.207 String
inline constexpr uint16_t kRecArray = 0x0221;       // §2.4.4 Array
inline constexpr uint16_t kRecSharedFmla = 0x04BC;  // §2.4.260 ShrFmla

// M4 batch A — workbook globals records. Section numbers follow [MS-XLS]
// v7.0 §2.4; docs/RECORD-INDEX.md groups them by domain.
inline constexpr uint16_t kRecWindow1 = 0x003D;       // §2.4.345 Window1
inline constexpr uint16_t kRecDate1904 = 0x0022;      // §2.4.77 Date1904
inline constexpr uint16_t kRecWriteAccess = 0x005C;   // §2.4.349 WriteAccess
inline constexpr uint16_t kRecSupBook = 0x01AE;       // §2.4.271 SupBook
inline constexpr uint16_t kRecExternSheet = 0x0017;   // §2.4.106 ExternSheet
inline constexpr uint16_t kRecExternName = 0x0023;    // §2.4.105 ExternName
inline constexpr uint16_t kRecLbl = 0x0018;           // §2.4.150 Lbl
inline constexpr uint16_t kRecStyle = 0x0293;         // §2.4.269 Style
inline constexpr uint16_t kRecPalette = 0x0092;       // §2.4.188 Palette
inline constexpr uint16_t kRecXct = 0x0059;           // §2.4.352 XCT
inline constexpr uint16_t kRecCrn = 0x005A;           // §2.4.65 CRN
inline constexpr uint16_t kRecFileSharing = 0x005B;   // §2.4.118 FileSharing
inline constexpr uint16_t kRecHLink = 0x01B8;         // §2.4.140 HLink
inline constexpr uint16_t kRecFnGroupCount = 0x009C;  // §2.4.30
inline constexpr uint16_t kRecMsoDrawingGroup = 0x00EB;  // §2.4.171

// Workbook calculation settings, M4 batch B (globals substream).
inline constexpr uint16_t kRecCalcCount = 0x000C;      // §2.4.31 CalcCount
inline constexpr uint16_t kRecCalcMode = 0x000D;       // §2.4.32 CalcMode
inline constexpr uint16_t kRecCalcPrecision = 0x000E;  // §2.4.33 CalcPrecision
inline constexpr uint16_t kRecCalcRefMode = 0x000F;    // §2.4.34 CalcRefMode
inline constexpr uint16_t kRecCalcDelta = 0x0010;      // §2.4.35 CalcDelta
inline constexpr uint16_t kRecCalcIter = 0x0011;       // §2.4.36 CalcIter

// Sheet structure and print/page records, M4 batch B (worksheet substream).
inline constexpr uint16_t kRecHeader = 0x0014;              // §2.4.136 Header
inline constexpr uint16_t kRecFooter = 0x0015;              // §2.4.124 Footer
inline constexpr uint16_t kRecVerticalPageBreaks = 0x0018;  // §2.4.343
inline constexpr uint16_t kRecHorizontalPageBreaks = 0x001B;  // §2.4.142
inline constexpr uint16_t kRecLeftMargin = 0x0026;            // §2.4.165
inline constexpr uint16_t kRecRightMargin = 0x0027;           // §2.4.226
inline constexpr uint16_t kRecTopMargin = 0x0028;             // §2.4.339
inline constexpr uint16_t kRecBottomMargin = 0x0029;          // §2.4.26
inline constexpr uint16_t kRecPane = 0x0041;                  // §2.4.189 Pane
inline constexpr uint16_t kRecGuts = 0x0080;                  // §2.4.135 Guts
inline constexpr uint16_t kRecScl = 0x00A0;                   // §2.4.247 Scl
inline constexpr uint16_t kRecSetup = 0x00A1;                 // §2.4.257 Setup
inline constexpr uint16_t kRecIndex = 0x020B;                 // §2.4.144 Index
inline constexpr uint16_t kRecWindow2 = 0x023E;  // §2.4.346 Window2

}  // namespace xlscraft::xls

#endif  // SRC_XLS_RECORD_CODES_H_
