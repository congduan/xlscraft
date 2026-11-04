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
#include <utility>
#include <vector>

#include "model/workbook.h"
#include "tests/xls_test_util.h"
#include "tests/xlsx_test_util.h"
#include "xls/record_codes.h"
#include "xls/workbook_parser.h"
#include "xlsx/writer.h"

namespace xlscraft::xls {
namespace {

using test::BuildWorkbook;
using test::Bytes;
using test::FontPayload;
using test::NumberCell;
using test::Put16;
using test::Put32;
using test::Rec;
using test::SheetWithRecords;
using xlsx::test::Part;

// XF ([MS-XLS] §2.4.173) with the full 14-byte CellXF body ([MS-XLS]
// §2.5.20). `border_word` carries the four 4-bit line styles plus
// icvLeft/icvRight/grbitDiag; `fill_word` carries icvTop/icvBottom/icvDiag/
// dgDiag/fHasXFExt/fls; `fill_colors` carries icvFore/icvBack.
Bytes XfBody(uint16_t font, uint16_t format, uint16_t flags, uint8_t align,
             uint8_t rotation, uint8_t indent, uint32_t border_word,
             uint32_t fill_word, uint16_t fill_colors) {
  Bytes payload;
  Put16(payload, font);
  Put16(payload, format);
  Put16(payload, flags);
  payload.push_back(align);
  payload.push_back(rotation);
  payload.push_back(indent);
  payload.push_back(0x00);  // fAtrNum..fAtrProt
  Put32(payload, border_word);
  Put32(payload, fill_word);
  Put16(payload, fill_colors);
  return payload;
}

model::Workbook WorkbookWithXf(const model::Xf& xf) {
  model::Workbook workbook;
  model::SheetEntry sheet;
  sheet.name = "S";
  model::Cell cell;
  cell.value = model::Number{1.0};
  sheet.cells.push_back(cell);
  workbook.sheets.push_back(std::move(sheet));
  workbook.styles.xfs.push_back(xf);
  return workbook;
}

std::string StylesXmlOf(const model::Workbook& workbook) {
  auto package = xlsx::Write(workbook);
  EXPECT_TRUE(package.has_value()) << package.error().message;
  return package.has_value() ? Part(*package, "xl/styles.xml") : std::string();
}

TEST(M4StylesTest, ParsesXfFill) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial"));
  // fls = 1 (solid), icvFore = 13 (yellow), icvBack = 64 (default).
  Rec(globals, kRecXf,
      XfBody(0, 0, 0x0001, 0, 0, 0, 0, 1u << 26, 13 | (64 << 7)));

  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->styles.xfs.size(), 1u);
  const model::XfFill& fill = workbook->styles.xfs[0].fill;
  EXPECT_TRUE(fill.applied);
  EXPECT_EQ(fill.pattern, 1);
  EXPECT_EQ(fill.fore_color, 13);
  EXPECT_EQ(fill.back_color, 64);
}

TEST(M4StylesTest, XfWithoutFillIsNotApplied) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial"));
  Rec(globals, kRecXf, XfBody(0, 0, 0x0001, 0, 0, 0, 0, 0, 0));

  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->styles.xfs.size(), 1u);
  EXPECT_FALSE(workbook->styles.xfs[0].fill.applied);
}

TEST(M4StylesTest, WritesSolidFill) {
  model::Xf xf;
  xf.fill = model::XfFill{1, 13, 64, true};
  const std::string styles = StylesXmlOf(WorkbookWithXf(xf));

  EXPECT_NE(styles.find("<fills count=\"2\"><fill><patternFill "
                        "patternType=\"none\"/></fill><fill><patternFill "
                        "patternType=\"solid\"><fgColor rgb=\"FFFFFF00\"/>"
                        "<bgColor indexed=\"64\"/></patternFill></fill>"
                        "</fills>"),
            std::string::npos)
      << styles;
  EXPECT_NE(styles.find("<xf numFmtId=\"0\" fontId=\"0\" fillId=\"1\" "
                        "borderId=\"0\" xfId=\"0\" applyFill=\"1\"/>"),
            std::string::npos)
      << styles;
}

TEST(M4StylesTest, DeduplicatesIdenticalFills) {
  model::Workbook workbook = WorkbookWithXf(model::Xf{});
  model::Xf filled;
  filled.fill = model::XfFill{1, 13, 64, true};
  workbook.styles.xfs.push_back(filled);
  workbook.styles.xfs.push_back(filled);

  const std::string styles = StylesXmlOf(workbook);
  EXPECT_NE(styles.find("<fills count=\"2\">"), std::string::npos) << styles;
  EXPECT_NE(styles.find("<xf numFmtId=\"0\" fontId=\"0\" fillId=\"1\" "
                        "borderId=\"0\" xfId=\"0\" applyFill=\"1\"/>"),
            std::string::npos)
      << styles;
  const size_t first = styles.find("fillId=\"1\"");
  ASSERT_NE(first, std::string::npos) << styles;
  EXPECT_NE(styles.find("fillId=\"1\"", first + 1), std::string::npos)
      << styles;
}

TEST(M4StylesTest, SolidFillWithoutBackColorUsesDefaultBackground) {
  model::Xf xf;
  xf.fill = model::XfFill{1, 13, 0, true};
  const std::string styles = StylesXmlOf(WorkbookWithXf(xf));

  EXPECT_NE(styles.find("<patternFill patternType=\"solid\"><fgColor "
                        "rgb=\"FFFFFF00\"/><bgColor indexed=\"64\"/>"),
            std::string::npos)
      << styles;
}

TEST(M4StylesTest, UnknownFillPatternFallsBackToNone) {
  model::Xf xf;
  xf.fill = model::XfFill{19, 13, 0, true};
  const std::string styles = StylesXmlOf(WorkbookWithXf(xf));

  EXPECT_NE(styles.find("<patternFill patternType=\"none\"/>"),
            std::string::npos)
      << styles;
}

TEST(M4StylesTest, FillRoundTripsThroughParserAndWriter) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial"));
  Rec(globals, kRecXf,
      XfBody(0, 0, 0x0001, 0, 0, 0, 0, 1u << 26, 13 | (64 << 7)));

  auto workbook = ParseWorkbook(BuildWorkbook(
      {{"S", 0x0000,
        SheetWithRecords({{kRecNumber, NumberCell(0, 0, 0, 1.0)}})}},
      Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;

  const std::string styles = StylesXmlOf(*workbook);
  EXPECT_NE(styles.find("<fgColor rgb=\"FFFFFF00\"/>"), std::string::npos)
      << styles;
  EXPECT_NE(styles.find("fillId=\"1\" borderId=\"0\""), std::string::npos)
      << styles;
}

}  // namespace
}  // namespace xlscraft::xls
