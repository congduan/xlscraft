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

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "tests/xls_test_util.h"
#include "xls/record_codes.h"
#include "xls/sheet_parser.h"
#include "xls/workbook_parser.h"

namespace xlscraft::xls {
namespace {

using test::Bytes;

// Records the worksheet dispatcher decodes. Every one of them rejects an
// empty payload, which is what makes the probe's expectation unambiguous:
// only unknown ids (and the EOF that closes the substream) may succeed.
bool IsDecodedSheetRecord(uint16_t id) {
  switch (id) {
    case kRecLabelSst:
    case kRecLabel:
    case kRecBlank:
    case kRecNumber:
    case kRecRk:
    case kRecMulRk:
    case kRecMulBlank:
    case kRecBoolErr:
    case kRecColInfo:
    case kRecRow:
    case kRecDefColWidth:
    case kRecDefaultRowHeight:
    case kRecMergeCells:
    case kRecFormula:
    case kRecArray:
    case kRecSharedFmla:
    case kRecIndex:
    case kRecWindow2:
    case kRecPane:
    case kRecScl:
    case kRecSetup:
    case kRecLeftMargin:
    case kRecRightMargin:
    case kRecTopMargin:
    case kRecBottomMargin:
    case kRecVerticalPageBreaks:
    case kRecHorizontalPageBreaks:
      return true;
    default:
      return false;
  }
}

// Records the globals dispatcher decodes; every one rejects an empty payload.
bool IsGlobalsRecord(uint16_t id) {
  switch (id) {
    case kRecCodepage:
    case kRecFilePass:
    case kRecBoundSheet:
    case kRecSst:
    case kRecFont:
    case kRecFormat:
    case kRecXf:
    case kRecWindow1:
    case kRecDate1904:
    case kRecLbl:
    case kRecStyle:
    case kRecPalette:
    case kRecFnGroupCount:
      return true;
    default:
      return false;
  }
}

// Every 16-bit record id is fed through the worksheet dispatcher once. An
// unknown id must be skipped cleanly, never crash and never produce a cell;
// a known id must fail through std::expected rather than abort. BOF is
// special: an empty nested BOF consumes the trailing EOF, so the substream
// completes without one and ParseSheet reports that error.
TEST(M2RobustnessTest, EveryRecordIdIsDispatchedInASheet) {
  for (uint32_t value = 0; value <= 0xFFFF; ++value) {
    const auto id = static_cast<uint16_t>(value);
    Bytes substream;
    test::Rec(substream, kRecBof, test::SheetBof());
    test::Rec(substream, id, Bytes{});
    test::Rec(substream, kRecEof, Bytes{});

    auto sheet = ParseSheet(substream, 0);
    if (id == kRecBof) {
      ASSERT_FALSE(sheet.has_value()) << "record id " << id;
      continue;
    }
    if (id == kRecEof) {
      ASSERT_TRUE(sheet.has_value()) << "record id " << id;
      EXPECT_TRUE(sheet->cells.empty()) << "record id " << id;
      continue;
    }
    if (IsDecodedSheetRecord(id)) {
      EXPECT_FALSE(sheet.has_value()) << "record id " << id;
      continue;
    }
    ASSERT_TRUE(sheet.has_value())
        << "record id " << id << ": " << sheet.error().message;
    EXPECT_TRUE(sheet->cells.empty()) << "record id " << id;
  }
}

// The same sweep over the workbook-globals dispatcher. The globals substream
// keeps its own switch, so coverage of one does not imply the other.
TEST(M2RobustnessTest, EveryRecordIdIsDispatchedInTheGlobals) {
  for (uint32_t value = 0; value <= 0xFFFF; ++value) {
    const auto id = static_cast<uint16_t>(value);
    Bytes stream;
    test::Rec(stream, kRecBof, test::Bof());
    test::Rec(stream, id, Bytes{});
    test::Rec(stream, kRecEof, Bytes{});

    auto workbook = ParseGlobals(stream);
    if (id == kRecEof) {
      // This record closes the globals substream before the trailing EOF.
      ASSERT_TRUE(workbook.has_value()) << "record id " << id;
      EXPECT_TRUE(workbook->sheets.empty()) << "record id " << id;
      continue;
    }
    if (IsGlobalsRecord(id)) {
      EXPECT_FALSE(workbook.has_value()) << "record id " << id;
      continue;
    }
    ASSERT_TRUE(workbook.has_value())
        << "record id " << id << ": " << workbook.error().message;
    EXPECT_TRUE(workbook->sheets.empty()) << "record id " << id;
    EXPECT_TRUE(workbook->styles.fonts.empty()) << "record id " << id;
    EXPECT_TRUE(workbook->styles.xfs.empty()) << "record id " << id;
  }
}

}  // namespace
}  // namespace xlscraft::xls
