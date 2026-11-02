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

#ifndef SRC_MODEL_WORKBOOK_H_
#define SRC_MODEL_WORKBOOK_H_

#include <cstdint>
#include <string>
#include <vector>

namespace xlscraft::model {

// BoundSheet8.hsState ([MS-XLS] §2.4.28 / §2.5.14): sheet visibility.
enum class SheetVisibility {
  kVisible,     // hsState 0
  kHidden,      // hsState 1
  kVeryHidden,  // hsState 2
};

// BoundSheet8.dt ([MS-XLS] §2.4.28 / §2.5.15): substream type behind the
// sheet entry.
enum class SheetType {
  kWorksheet,   // dt 0x0000
  kMacroSheet,  // dt 0x0001
  kChart,       // dt 0x0002
  kVbaModule,   // dt 0x0006 (BIFF8)
};

// One entry of the workbook's sheet index, decoded from BoundSheet8
// ([MS-XLS] §2.4.28). Cells and formatting of the sheet itself live in a
// separate substream, located by `boundsheet_pos`.
struct SheetEntry {
  std::string name;         // UTF-8
  uint32_t boundsheet_pos;  // lbPlyPos: stream offset of the sheet's BOF
  SheetVisibility visibility = SheetVisibility::kVisible;
  SheetType type = SheetType::kWorksheet;
};

// True when the sheet substream is a worksheet and should be written to the
// output workbook; macro/chart/VBA substreams are skipped.
inline bool IsWritable(SheetType type) {
  return type == SheetType::kWorksheet;
}

// Format-neutral workbook globals ([MS-XLS] §2.1.7.2). Layers above the
// parser see this type only, never raw BIFF records.
struct Workbook {
  uint16_t codepage = 0;           // CODEPAGE record cv ([MS-XLS] §2.4.52)
  std::string codepage_name;       // canonical name, empty when unknown
  std::vector<SheetEntry> sheets;  // in BoundSheet8 order
  std::vector<std::string> sst;    // populated by the SST batch
};

}  // namespace xlscraft::model

#endif  // SRC_MODEL_WORKBOOK_H_
