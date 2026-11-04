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

#include "cfb/cfb_reader.h"
#include "model/workbook.h"
#include "tests/cfb_test_util.h"
#include "tests/xls_test_util.h"
#include "tests/xlsx_test_util.h"
#include "xls/record_codes.h"
#include "xls/workbook_parser.h"
#include "xlsx/writer.h"

namespace xlscraft::xls {
namespace {

using test::BuildWorkbook;
using test::Bytes;
using test::ColInfoPayload;
using test::FontPayload;
using test::NumberCell;
using test::Put16;
using test::Put32;
using test::Rec;
using test::SheetWithRecords;
using test::XfPayload;
using xlsx::test::Part;

// FONT record byte offsets for bFamily/bCharSet ([MS-XLS] §2.4.146): dyHeight,
// grbit, icv, bls, sss, uls, then the two bytes under test.
inline constexpr size_t kFontFamilyOffset = 11;
inline constexpr size_t kFontCharsetOffset = 12;

// STYLE ([MS-XLS] §2.4.269) with a user-defined name: ixfe field word, then
// the compressed (fHighByte = 0) name string.
Bytes StyleUserPayload(std::string_view name, uint16_t xf_index) {
  Bytes payload;
  Put16(payload, xf_index);
  Put16(payload, static_cast<uint16_t>(name.size()));
  payload.push_back(0x00);  // fHighByte = 0
  payload.insert(payload.end(), name.begin(), name.end());
  return payload;
}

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
                        "rgb=\"FFFFFF00\"/><bgColor indexed=\"65\"/>"),
            std::string::npos)
      << styles;
}

TEST(M4StylesTest, ReservedFillPatternIsDroppedAndCounted) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial"));
  // fls = 19 is reserved.
  Rec(globals, kRecXf, XfBody(0, 0, 0x0001, 0, 0, 0, 0, 19u << 26, 13));

  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->styles.xfs.size(), 1u);
  EXPECT_EQ(workbook->styles.xfs[0].fill.pattern, 0);
  EXPECT_FALSE(workbook->styles.xfs[0].fill.applied);
  EXPECT_EQ(workbook->diagnostics.unmapped_xf_values, 1u);
}

TEST(M4StylesTest, UnknownFillPatternFallsBackToNone) {
  // Direct IR may carry a pattern the parser would have dropped.
  model::Xf xf;
  xf.fill = model::XfFill{19, 13, 0, true};
  const std::string styles = StylesXmlOf(WorkbookWithXf(xf));

  EXPECT_NE(styles.find("<fills count=\"2\"><fill><patternFill "
                        "patternType=\"none\"/></fill><fill><patternFill "
                        "patternType=\"none\"/></fill></fills>"),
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

TEST(M4StylesTest, ParsesXfBorder) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial"));
  // left thin, right medium, top thick, bottom double; left black, right
  // white; top red, bottom green.
  const uint32_t border_word =
      1 | (2u << 4) | (5u << 8) | (6u << 12) | (8u << 16) | (9u << 23);
  const uint32_t fill_word = 10 | (11u << 7);
  Rec(globals, kRecXf,
      XfBody(0, 0, 0x0001, 0, 0, 0, border_word, fill_word, 0));

  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->styles.xfs.size(), 1u);
  const model::XfBorder& border = workbook->styles.xfs[0].border;
  EXPECT_TRUE(border.applied);
  EXPECT_EQ(border.left_style, 1);
  EXPECT_EQ(border.right_style, 2);
  EXPECT_EQ(border.top_style, 5);
  EXPECT_EQ(border.bottom_style, 6);
  EXPECT_EQ(border.left_color, 8);
  EXPECT_EQ(border.right_color, 9);
  EXPECT_EQ(border.top_color, 10);
  EXPECT_EQ(border.bottom_color, 11);
}

TEST(M4StylesTest, UnknownBorderStyleIsDroppedAndCounted) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial"));
  // dgLeft = 15 is reserved; the other edges stay empty.
  Rec(globals, kRecXf, XfBody(0, 0, 0x0001, 0, 0, 0, 15, 0, 0));

  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->styles.xfs.size(), 1u);
  EXPECT_EQ(workbook->styles.xfs[0].border.left_style, 0);
  EXPECT_FALSE(workbook->styles.xfs[0].border.applied);
  EXPECT_EQ(workbook->diagnostics.unmapped_xf_values, 1u);
}

TEST(M4StylesTest, WritesBorderEdges) {
  model::Xf xf;
  xf.border =
      model::XfBorder{1, 2, 5, 6, 8, 9, 10, 11, 0, 0, false, false, true};
  const std::string styles = StylesXmlOf(WorkbookWithXf(xf));

  EXPECT_NE(
      styles.find("<borders count=\"2\"><border><left/><right/><top/><bottom/>"
                  "<diagonal/></border><border><left style=\"thin\"><color "
                  "rgb=\"FF000000\"/></left><right style=\"medium\"><color "
                  "rgb=\"FFFFFFFF\"/></right><top style=\"thick\"><color "
                  "rgb=\"FFFF0000\"/></top><bottom style=\"double\"><color "
                  "rgb=\"FF00FF00\"/></bottom><diagonal/></border></borders>"),
      std::string::npos)
      << styles;
  EXPECT_NE(styles.find("<xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" "
                        "borderId=\"1\" xfId=\"0\" applyBorder=\"1\"/>"),
            std::string::npos)
      << styles;
}

TEST(M4StylesTest, DeduplicatesIdenticalBorders) {
  model::Workbook workbook = WorkbookWithXf(model::Xf{});
  model::Xf edged;
  edged.border =
      model::XfBorder{1, 0, 0, 0, 8, 0, 0, 0, 0, 0, false, false, true};
  workbook.styles.xfs.push_back(edged);
  workbook.styles.xfs.push_back(edged);

  const std::string styles = StylesXmlOf(workbook);
  EXPECT_NE(styles.find("<borders count=\"2\">"), std::string::npos) << styles;
  const size_t first = styles.find("borderId=\"1\"");
  ASSERT_NE(first, std::string::npos) << styles;
  EXPECT_NE(styles.find("borderId=\"1\"", first + 1), std::string::npos)
      << styles;
}

TEST(M4StylesTest, BorderRoundTripsThroughParserAndWriter) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial"));
  const uint32_t border_word = 1 | (8u << 16);
  Rec(globals, kRecXf, XfBody(0, 0, 0x0001, 0, 0, 0, border_word, 0, 0));

  auto workbook = ParseWorkbook(BuildWorkbook(
      {{"S", 0x0000,
        SheetWithRecords({{kRecNumber, NumberCell(0, 0, 0, 1.0)}})}},
      Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;

  const std::string styles = StylesXmlOf(*workbook);
  EXPECT_NE(styles.find("<left style=\"thin\"><color rgb=\"FF000000\"/>"
                        "</left>"),
            std::string::npos)
      << styles;
  EXPECT_NE(styles.find("borderId=\"1\""), std::string::npos) << styles;
}

TEST(M4StylesTest, ParsesXfAlignment) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial"));
  // alc = 2 (center), fWrap = 1, alcV = 1 (center), trot = 45,
  // cIndent = 3, fShrinkToFit = 1.
  const uint8_t align = 2 | 0x08 | (1 << 4);
  const uint8_t indent = 3 | 0x10;
  Rec(globals, kRecXf, XfBody(0, 0, 0x0001, align, 45, indent, 0, 0, 0));

  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->styles.xfs.size(), 1u);
  const model::XfAlignment& alignment = workbook->styles.xfs[0].alignment;
  EXPECT_TRUE(alignment.applied);
  EXPECT_EQ(alignment.horizontal, 2);
  EXPECT_EQ(alignment.vertical, 1);
  EXPECT_EQ(alignment.rotation, 45);
  EXPECT_EQ(alignment.indent, 3);
  EXPECT_TRUE(alignment.wrap);
  EXPECT_TRUE(alignment.shrink_to_fit);
}

TEST(M4StylesTest, ReservedAlignmentValuesAreDropped) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial"));
  // alcV = 5 is reserved; trot = 200 is reserved.
  const uint8_t align = static_cast<uint8_t>(5 << 4);
  Rec(globals, kRecXf, XfBody(0, 0, 0x0001, align, 200, 0, 0, 0, 0));

  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->styles.xfs.size(), 1u);
  const model::XfAlignment& alignment = workbook->styles.xfs[0].alignment;
  EXPECT_EQ(alignment.vertical, 2);
  EXPECT_EQ(alignment.rotation, 0);
  EXPECT_FALSE(alignment.applied);
  EXPECT_EQ(workbook->diagnostics.unmapped_xf_values, 2u);
}

TEST(M4StylesTest, ParsesJustLastAndReadingOrder) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial"));
  // fJustLast = 1 (high bit of the alc byte) with alc = 7 (justify, required
  // when fJustLast is set), iReadOrder = 2 (RTL).
  Rec(globals, kRecXf, XfBody(0, 0, 0x0001, 0x80 | 7, 0, 2 << 6, 0, 0, 0));

  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->styles.xfs.size(), 1u);
  const model::XfAlignment& alignment = workbook->styles.xfs[0].alignment;
  EXPECT_TRUE(alignment.justify_last);
  EXPECT_EQ(alignment.horizontal, 7);
  EXPECT_EQ(alignment.reading_order, 2);
  EXPECT_TRUE(alignment.applied);
}

TEST(M4StylesTest, ReservedReadingOrderIsDroppedAndCounted) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial"));
  // alcV = 2 (bottom, the default) so only iReadOrder = 3 (reserved) is set.
  const uint8_t indent = 3 << 6;
  Rec(globals, kRecXf, XfBody(0, 0, 0x0001, 2 << 4, 0, indent, 0, 0, 0));

  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const model::XfAlignment& alignment = workbook->styles.xfs[0].alignment;
  EXPECT_EQ(alignment.reading_order, 0);
  EXPECT_FALSE(alignment.applied);
  EXPECT_EQ(workbook->diagnostics.unmapped_xf_values, 1u);
}

TEST(M4StylesTest, WritesJustLastLineAndReadingOrder) {
  model::Xf xf;
  xf.alignment = model::XfAlignment{0, 2, 0, 0, 2, false, false, true, true};
  const std::string styles = StylesXmlOf(WorkbookWithXf(xf));
  EXPECT_NE(
      styles.find("<alignment justifyLastLine=\"1\" readingOrder=\"2\"/>"),
      std::string::npos)
      << styles;
}

TEST(M4StylesTest, IcvAutoAliasFoldsToSystemForeground) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial"));
  // icvFore = 0x48 (IcvXF automatic alias) via the 7-bit field; the parser
  // folds it to 0x40 = 64 before the writer sees it.
  const uint16_t fill_colors = 0x48;
  Rec(globals, kRecXf,
      XfBody(0, 0, 0x0001, 0, 0, 0, 0, 0x01000000, fill_colors));

  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  EXPECT_EQ(workbook->styles.xfs[0].fill.fore_color, 64);
}

TEST(M4StylesTest, WritesCellAlignment) {
  model::Xf xf;
  xf.alignment = model::XfAlignment{2, 1, 45, 3, 0, true, true, false, true};
  const std::string styles = StylesXmlOf(WorkbookWithXf(xf));

  EXPECT_NE(styles.find("<xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" "
                        "borderId=\"0\" xfId=\"0\" applyAlignment=\"1\">"
                        "<alignment horizontal=\"center\" "
                        "vertical=\"center\" textRotation=\"45\" "
                        "wrapText=\"1\" indent=\"3\" shrinkToFit=\"1\"/>"
                        "</xf>"),
            std::string::npos)
      << styles;
}

TEST(M4StylesTest, WritesVerticalTextRotation) {
  model::Xf xf;
  xf.alignment = model::XfAlignment{0, 2, 255, 0, 0, false, false, false, true};
  const std::string styles = StylesXmlOf(WorkbookWithXf(xf));

  EXPECT_NE(styles.find("<alignment textRotation=\"255\"/>"), std::string::npos)
      << styles;
}

TEST(M4StylesTest, AlignmentRoundTripsThroughParserAndWriter) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial"));
  const uint8_t align = 3 | 0x08 | (2 << 4);  // right, wrap, bottom
  Rec(globals, kRecXf, XfBody(0, 0, 0x0001, align, 0, 0, 0, 0, 0));

  auto workbook = ParseWorkbook(BuildWorkbook(
      {{"S", 0x0000,
        SheetWithRecords({{kRecNumber, NumberCell(0, 0, 0, 1.0)}})}},
      Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;

  const std::string styles = StylesXmlOf(*workbook);
  EXPECT_NE(styles.find("<alignment horizontal=\"right\" wrapText=\"1\"/>"),
            std::string::npos)
      << styles;
}

TEST(M4StylesTest, ParsesXfProtection) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial"));
  // fLocked = 0, fHidden = 1.
  Rec(globals, kRecXf, XfBody(0, 0, 0x0002, 0, 0, 0, 0, 0, 0));

  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->styles.xfs.size(), 1u);
  EXPECT_FALSE(workbook->styles.xfs[0].locked);
  EXPECT_TRUE(workbook->styles.xfs[0].hidden);
}

TEST(M4StylesTest, DefaultProtectionIsNotEmitted) {
  const std::string styles = StylesXmlOf(WorkbookWithXf(model::Xf{}));
  EXPECT_EQ(styles.find("<protection"), std::string::npos) << styles;
  EXPECT_EQ(styles.find("applyProtection"), std::string::npos) << styles;
}

TEST(M4StylesTest, WritesUnlockedHiddenProtection) {
  model::Xf xf;
  xf.locked = false;
  xf.hidden = true;
  const std::string styles = StylesXmlOf(WorkbookWithXf(xf));

  EXPECT_NE(styles.find("<xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" "
                        "borderId=\"0\" xfId=\"0\" applyProtection=\"1\">"
                        "<protection locked=\"0\" hidden=\"1\"/></xf>"),
            std::string::npos)
      << styles;
}

TEST(M4StylesTest, ProtectionRoundTripsThroughParserAndWriter) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial"));
  Rec(globals, kRecXf, XfBody(0, 0, 0x0002, 0, 0, 0, 0, 0, 0));

  auto workbook = ParseWorkbook(BuildWorkbook(
      {{"S", 0x0000,
        SheetWithRecords({{kRecNumber, NumberCell(0, 0, 0, 1.0)}})}},
      Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;

  const std::string styles = StylesXmlOf(*workbook);
  EXPECT_NE(styles.find("<protection locked=\"0\" hidden=\"1\"/>"),
            std::string::npos)
      << styles;
}

model::Workbook WorkbookWithFont(const model::Font& font) {
  model::Workbook workbook = WorkbookWithXf(model::Xf{});
  workbook.styles.fonts.push_back(font);
  return workbook;
}

TEST(M4StylesTest, WritesFontColor) {
  model::Font font;
  font.height_twips = 200;
  font.name = "Arial";
  font.color_index = 13;  // palette index 13 resolves to yellow
  const std::string styles = StylesXmlOf(WorkbookWithFont(font));

  EXPECT_NE(styles.find("<font><color rgb=\"FFFFFF00\"/><sz val=\"10\"/>"
                        "<name val=\"Arial\"/></font>"),
            std::string::npos)
      << styles;
}

TEST(M4StylesTest, WritesSystemFontColorAsIndexed) {
  model::Font font;
  font.name = "Arial";
  font.color_index = 64;  // Icv: system foreground
  const std::string styles = StylesXmlOf(WorkbookWithFont(font));

  EXPECT_NE(styles.find("<color indexed=\"64\"/>"), std::string::npos)
      << styles;
}

TEST(M4StylesTest, AutomaticFontColorIsNotWritten) {
  model::Font font;
  font.name = "Arial";
  font.color_index = 0x7FFF;  // Icv: automatic (window text)
  const std::string styles = StylesXmlOf(WorkbookWithFont(font));

  EXPECT_EQ(styles.find("<color"), std::string::npos) << styles;
}

TEST(M4StylesTest, DecodedBlackFontColorIsWritten) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial", 200, false, false, 0));

  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->styles.fonts.size(), 1u);
  EXPECT_TRUE(workbook->styles.fonts[0].color_set);

  const std::string styles = StylesXmlOf(*workbook);
  EXPECT_NE(styles.find("<font><color rgb=\"FF000000\"/><sz val=\"10\"/>"
                        "<name val=\"Arial\"/></font>"),
            std::string::npos)
      << styles;
}

TEST(M4StylesTest, ConstructedFontWithoutColourOmitsColorElement) {
  model::Font font;  // color_set defaults to false
  font.name = "Arial";
  const std::string styles = StylesXmlOf(WorkbookWithFont(font));

  EXPECT_EQ(styles.find("<color"), std::string::npos) << styles;
}

TEST(M4StylesTest, FontColorRoundTripsThroughParserAndWriter) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial", 200, false, false, 13));

  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;

  ASSERT_EQ(workbook->styles.fonts.size(), 1u);
  EXPECT_EQ(workbook->styles.fonts[0].color_index, 13);
  const std::string styles = StylesXmlOf(*workbook);
  EXPECT_NE(styles.find("<color rgb=\"FFFFFF00\"/>"), std::string::npos)
      << styles;
}

TEST(M4StylesTest, ParsesXfDiagonalBorder) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial"));
  // border_word: dgLeft=1, icvLeft=8, fdiagDown|fdiagUp (grbitDiag =
  // 0xC0000000). fill_word: icvDiag=13, dgDiag=6.
  const uint32_t border_word = 1 | (8u << 16) | 0xC0000000u;
  const uint32_t fill_word = (13u << 14) | (6u << 21);
  Rec(globals, kRecXf,
      XfBody(0, 0, 0x0001, 0, 0, 0, border_word, fill_word, 0));

  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->styles.xfs.size(), 1u);
  const model::XfBorder& border = workbook->styles.xfs[0].border;
  EXPECT_EQ(border.diag_style, 6);
  EXPECT_EQ(border.diag_color, 13);
  EXPECT_TRUE(border.diag_down);
  EXPECT_TRUE(border.diag_up);
  EXPECT_TRUE(border.applied);
}

TEST(M4StylesTest, UnknownDiagonalStyleIsDroppedAndCounted) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial"));
  // dgDiag = 14 is past BorderStyle 13; the style drops to 0 and nothing
  // renders, but the unmapped value is still counted.
  const uint32_t border_word = 0xC0000000u;
  const uint32_t fill_word = (14u << 21);
  Rec(globals, kRecXf,
      XfBody(0, 0, 0x0001, 0, 0, 0, border_word, fill_word, 0));

  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const model::XfBorder& border = workbook->styles.xfs[0].border;
  EXPECT_EQ(border.diag_style, 0);
  EXPECT_TRUE(border.diag_down);
  EXPECT_TRUE(border.diag_up);
  EXPECT_FALSE(border.applied);
  EXPECT_EQ(workbook->diagnostics.unmapped_xf_values, 1u);
}

TEST(M4StylesTest, DiagonalWithoutStyleIsNotApplied) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial"));
  // grbitDiag set but dgDiag = 0: nothing renders, so applied stays false.
  Rec(globals, kRecXf, XfBody(0, 0, 0x0001, 0, 0, 0, 0x80000000u, 0, 0));

  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  EXPECT_FALSE(workbook->styles.xfs[0].border.applied);
}

TEST(M4StylesTest, DiagonalWithoutDirectionIsNotApplied) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial"));
  // dgDiag = 1 with grbitDiag = 0: [MS-XLS] defines grbitDiag 0 as no
  // diagonal border, so nothing renders despite the style surviving.
  const uint32_t fill_word = (13u << 14) | (1u << 21);
  Rec(globals, kRecXf, XfBody(0, 0, 0x0001, 0, 0, 0, 0, fill_word, 0));

  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const model::XfBorder& border = workbook->styles.xfs[0].border;
  EXPECT_EQ(border.diag_style, 1);
  EXPECT_FALSE(border.diag_up);
  EXPECT_FALSE(border.diag_down);
  EXPECT_FALSE(border.applied);
}

TEST(M4StylesTest, WritesDiagonalBorder) {
  const std::string down = StylesXmlOf(WorkbookWithXf([] {
    model::Xf xf;
    xf.border =
        model::XfBorder{0, 0, 0, 0, 0, 0, 0, 0, 1, 8, false, true, true};
    return xf;
  }()));
  EXPECT_NE(down.find("<border diagonalDown=\"1\"><left/><right/><top/>"
                      "<bottom/><diagonal style=\"thin\"><color "
                      "rgb=\"FF000000\"/></diagonal></border>"),
            std::string::npos)
      << down;

  model::Xf up;
  up.border = model::XfBorder{0, 0, 0, 0, 0, 0, 0, 0, 6, 13, true, false, true};
  const std::string up_xml = StylesXmlOf(WorkbookWithXf(up));
  EXPECT_NE(up_xml.find("<border diagonalUp=\"1\"><left/><right/><top/>"
                        "<bottom/><diagonal style=\"double\"><color "
                        "rgb=\"FFFFFF00\"/></diagonal></border>"),
            std::string::npos)
      << up_xml;
  model::Xf both;
  both.border = model::XfBorder{0, 0, 0, 0, 0, 0, 0, 0, 1, 8, true, true, true};
  const std::string both_xml = StylesXmlOf(WorkbookWithXf(both));
  EXPECT_NE(both_xml.find("<border diagonalUp=\"1\" diagonalDown=\"1\">"),
            std::string::npos)
      << both_xml;
}

TEST(M4StylesTest, DeduplicatesBordersOnlyAcrossAllDiagonalFields) {
  model::Workbook workbook = WorkbookWithXf(model::Xf{});
  model::Xf with_diag;
  with_diag.border =
      model::XfBorder{0, 0, 0, 0, 0, 0, 0, 0, 1, 8, false, true, true};
  workbook.styles.xfs.push_back(with_diag);
  // Same diagonal everywhere: dedup to one extra border.
  workbook.styles.xfs.push_back(with_diag);
  // Different direction: a distinct border entry.
  model::Xf flipped = with_diag;
  flipped.border =
      model::XfBorder{0, 0, 0, 0, 0, 0, 0, 0, 1, 8, true, false, true};
  workbook.styles.xfs.push_back(flipped);
  // Different diag colour: a distinct border entry.
  model::Xf recolored = with_diag;
  recolored.border =
      model::XfBorder{0, 0, 0, 0, 0, 0, 0, 0, 1, 13, false, true, true};
  workbook.styles.xfs.push_back(recolored);
  // Different diag style (same direction and colour): a distinct entry.
  model::Xf restyled = with_diag;
  restyled.border =
      model::XfBorder{0, 0, 0, 0, 0, 0, 0, 0, 5, 8, false, true, true};
  workbook.styles.xfs.push_back(restyled);

  const std::string styles = StylesXmlOf(workbook);
  EXPECT_NE(styles.find("<borders count=\"5\">"), std::string::npos) << styles;
  const size_t first = styles.find("borderId=\"1\"");
  ASSERT_NE(first, std::string::npos) << styles;
  EXPECT_NE(styles.find("borderId=\"1\"", first + 1), std::string::npos)
      << styles;
  EXPECT_NE(styles.find("borderId=\"2\""), std::string::npos) << styles;
  EXPECT_NE(styles.find("borderId=\"3\""), std::string::npos) << styles;
  EXPECT_NE(styles.find("borderId=\"4\""), std::string::npos) << styles;
}

TEST(M4StylesTest, DiagonalBorderRoundTripsThroughParserAndWriter) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial"));
  const uint32_t border_word = 0x40000000;  // fdiagDown only.
  const uint32_t fill_word = (13u << 14) | (1u << 21);
  Rec(globals, kRecXf,
      XfBody(0, 0, 0x0001, 0, 0, 0, border_word, fill_word, 0));

  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const model::XfBorder& border = workbook->styles.xfs[0].border;
  EXPECT_EQ(border.diag_style, 1);
  EXPECT_EQ(border.diag_color, 13);
  EXPECT_TRUE(border.diag_down);
  EXPECT_FALSE(border.diag_up);

  const std::string styles = StylesXmlOf(*workbook);
  EXPECT_NE(styles.find("<border diagonalDown=\"1\"><left/><right/><top/>"
                        "<bottom/><diagonal style=\"thin\"><color "
                        "rgb=\"FFFFFF00\"/></diagonal></border>"),
            std::string::npos)
      << styles;
}

// SplitsStyleAndCellXfs: a globals stream with one fStyle=1 XF (the implicit
// Normal), two cell XFs and two STYLE records pointing at style XF indexes.
// The writer must emit <cellStyleXfs> from the style XFs and <cellXfs> from
// the cell XFs, and <cellStyle xfId> must use the real style-XF index.
TEST(M4StylesTest, SplitsStyleAndCellXfs) {
  Bytes globals;
  Rec(globals, kRecXf, XfPayload(0, 0, true, 0x0FFF));    // style XF, index 0
  Rec(globals, kRecXf, XfPayload(0, 164, true, 0x0FFF));  // style XF, index 1
  Rec(globals, kRecXf, XfPayload(0, 0));                  // cell XF, index 2
  Rec(globals, kRecXf, XfPayload(0, 164));                // cell XF, index 3
  Rec(globals, kRecStyle, StyleUserPayload("Fancy", 0));
  // A STYLE ixfe indexes the style-XF table ([MS-XLS] §2.5.163 grbit), so
  // "Comma" points at the second style XF.
  Rec(globals, kRecStyle, StyleUserPayload("Comma", 1));

  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const std::string styles = StylesXmlOf(*workbook);

  // cellStyleXfs holds exactly the style XFs (2 entries), written with the
  // XF attribute set but no xfId — ECMA-376 §18.8.15 reserves that
  // attribute for cellXfs entries.
  EXPECT_NE(styles.find("<cellStyleXfs count=\"2\"><xf numFmtId=\"0\" "
                        "fontId=\"0\" fillId=\"0\" borderId=\"0\" "
                        "applyAlignment=\"1\"><alignment vertical=\"top\"/>"
                        "</xf><xf numFmtId=\"164\" fontId=\"0\" fillId=\"0\" "
                        "borderId=\"0\" applyNumberFormat=\"1\" "
                        "applyAlignment=\"1\"><alignment vertical=\"top\"/>"
                        "</xf></cellStyleXfs>"),
            std::string::npos)
      << styles;
  // cellXfs holds exactly the cell XFs (2 entries), skipping the style XFs.
  EXPECT_NE(
      styles.find("<cellXfs count=\"2\"><xf numFmtId=\"0\" fontId=\"0\" "
                  "fillId=\"0\" borderId=\"0\" xfId=\"0\" "
                  "applyAlignment=\"1\"><alignment vertical=\"top\"/></xf>"
                  "<xf numFmtId=\"164\" fontId=\"0\" fillId=\"0\" "
                  "borderId=\"0\" xfId=\"0\" applyNumberFormat=\"1\" "
                  "applyAlignment=\"1\"><alignment vertical=\"top\"/>"
                  "</xf></cellXfs>"),
      std::string::npos)
      << styles;
  // The named style carries its real style-XF index, not a collapsed 0.
  EXPECT_NE(styles.find("<cellStyle name=\"Fancy\" xfId=\"0\"/>"),
            std::string::npos)
      << styles;
  EXPECT_NE(styles.find("<cellStyle name=\"Comma\" xfId=\"1\"/>"),
            std::string::npos)
      << styles;
}

// CellXfParentRemapsToStyleXf: a cell XF's ixfParent names a style XF in the
// combined table; the cellXfs entry's xfId must land on that style XF's
// cellStyleXfs-relative index, including a nonzero parent with interleaved
// records.
TEST(M4StylesTest, CellXfParentRemapsToStyleXf) {
  Bytes globals;
  Rec(globals, kRecXf, XfPayload(0, 0, true, 0x0FFF));  // style XF, index 0
  Rec(globals, kRecXf, XfPayload(0, 0));                // cell XF, parent 0
  Rec(globals, kRecXf, XfPayload(0, 164, true, 0));     // style XF, index 2
  Rec(globals, kRecXf, XfPayload(0, 14, false, 2));     // cell XF, parent 2

  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const std::string styles = StylesXmlOf(*workbook);

  // cellStyleXfs order follows the combined table: index 0 first, index 2
  // second. The second cellXf references style XF index 2 via xfId="1".
  EXPECT_NE(styles.find("<cellXfs count=\"2\"><xf numFmtId=\"0\" fontId=\"0\" "
                        "fillId=\"0\" borderId=\"0\" xfId=\"0\" "
                        "applyAlignment=\"1\"><alignment vertical=\"top\"/>"
                        "</xf>"),
            std::string::npos)
      << styles;
  EXPECT_NE(styles.find("<xf numFmtId=\"14\" fontId=\"0\" fillId=\"0\" "
                        "borderId=\"0\" xfId=\"1\" applyNumberFormat=\"1\" "
                        "applyAlignment=\"1\"><alignment vertical=\"top\"/>"
                        "</xf></cellXfs>"),
            std::string::npos)
      << styles;
}

// StyleXfIndexSurvives: a cell's ixfe indexes the combined XF collection, but
// the SpreadsheetML `s` attribute must land on the cell_xfs-relative index of
// the same XF.
TEST(M4StylesTest, StyleXfIndexSurvives) {
  Bytes globals;
  Rec(globals, kRecXf, XfPayload(0, 0, true, 0x0FFF));  // style XF, index 0
  Rec(globals, kRecXf, XfPayload(0, 0));                // cell XF, index 1
  Rec(globals, kRecXf, XfPayload(0, 164));              // cell XF, index 2

  const Bytes workbook_stream = BuildWorkbook(
      {{"S", 0x0000,
        SheetWithRecords({{kRecNumber, NumberCell(0, 0, 2, 3.5)}})}},
      Bytes{}, globals);
  cfb::test::CfbBuilder builder;
  builder.AddStream("Workbook", workbook_stream);
  const Bytes container = builder.Build();
  auto reader = cfb::CfbReader::Open(container);
  ASSERT_TRUE(reader.has_value()) << reader.error().message;
  auto stream = reader->ReadStream("Workbook");
  ASSERT_TRUE(stream.has_value()) << stream.error().message;
  auto workbook = ParseWorkbook(*stream);
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;

  // The parser keeps the combined-table ixfe verbatim.
  ASSERT_EQ(workbook->sheets[0].cells[0].xf_index, 2);
  // The writer remaps: the style XF before it leaves cellXfs, so the combined
  // index 2 becomes cellXfs index 1.
  auto package = xlsx::Write(*workbook);
  ASSERT_TRUE(package.has_value()) << package.error().message;
  const std::string sheet = Part(*package, "xl/worksheets/sheet1.xml");
  EXPECT_NE(sheet.find("<c r=\"A1\" s=\"1\"><v>3.5</v></c>"), std::string::npos)
      << sheet;
}

// WritesFontCharsetAndFamily: FONT carries bFamily and bCharSet; the writer
// emits <family> and <charset> only when they are non-zero.
TEST(M4StylesTest, WritesFontCharsetAndFamily) {
  model::Workbook workbook;
  model::SheetEntry sheet;
  sheet.name = "S";
  model::Cell cell;
  cell.value = model::Number{1.0};
  cell.xf_index = 1;
  sheet.cells.push_back(cell);
  workbook.sheets.push_back(std::move(sheet));

  model::Font plain;
  plain.height_twips = 200;
  plain.name = "Arial";
  workbook.styles.fonts.push_back(plain);

  model::Font cjk;
  cjk.height_twips = 240;
  cjk.name = "SimSun";
  cjk.family = 2;     // ST_FontFamily roman
  cjk.charset = 134;  // GB2312
  workbook.styles.fonts.push_back(cjk);

  workbook.styles.xfs.push_back(model::Xf{});
  model::Xf xf;
  xf.font_index = 1;
  workbook.styles.xfs.push_back(xf);

  const std::string styles = StylesXmlOf(workbook);
  EXPECT_NE(styles.find("<charset val=\"134\"/>"), std::string::npos) << styles;
  EXPECT_NE(styles.find("<family val=\"2\"/>"), std::string::npos) << styles;
  // Fonts without family/charset must not carry the elements.
  EXPECT_EQ(styles.find("<family val=\"0\"/>"), std::string::npos) << styles;
  EXPECT_EQ(styles.find("<charset val=\"0\"/>"), std::string::npos) << styles;
}

// FontCharsetFamilyRoundTripsThroughParserAndWriter: FONT record bytes reach
// <family> and <charset> through the parser.
TEST(M4StylesTest, FontCharsetFamilyRoundTripsThroughParserAndWriter) {
  Bytes globals;
  Bytes font = FontPayload("SimSun");
  font[kFontFamilyOffset] = 2;     // bFamily
  font[kFontCharsetOffset] = 134;  // bCharSet (GB2312)
  Rec(globals, kRecFont, font);
  Rec(globals, kRecXf, XfBody(0, 0, 0x0001, 0, 0, 0, 0, 0, 0));

  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->styles.fonts.size(), 1u);
  EXPECT_EQ(workbook->styles.fonts[0].charset, 134);
  EXPECT_EQ(workbook->styles.fonts[0].family, 2);

  const std::string styles = StylesXmlOf(*workbook);
  EXPECT_NE(styles.find("<charset val=\"134\"/>"), std::string::npos) << styles;
  EXPECT_NE(styles.find("<family val=\"2\"/>"), std::string::npos) << styles;
}

// ColInfoXfMustPointAtCellXf: regression guard that the writer-side split does
// not relax the parser's rule that a non-zero ColInfo.ixfe references a cell
// XF (fStyle = 0), never a style XF.
TEST(M4StylesTest, ColInfoXfMustPointAtCellXf) {
  Bytes globals;
  Rec(globals, kRecXf, XfPayload(0, 0));        // cell XF, index 0
  Rec(globals, kRecXf, XfPayload(0, 0, true));  // style XF, index 1
  const Bytes workbook_stream = BuildWorkbook(
      {{"S", 0x0000,
        SheetWithRecords({{kRecColInfo, ColInfoPayload(0, 0, 2560, 1)}})}},
      Bytes{}, globals);
  cfb::test::CfbBuilder builder;
  builder.AddStream("Workbook", workbook_stream);
  const Bytes container = builder.Build();
  auto reader = cfb::CfbReader::Open(container);
  ASSERT_TRUE(reader.has_value()) << reader.error().message;
  auto stream = reader->ReadStream("Workbook");
  ASSERT_TRUE(stream.has_value()) << stream.error().message;
  auto workbook = ParseWorkbook(*stream);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("COLINFO ixfe references a style XF"),
            std::string::npos)
      << workbook.error().message;
}

}  // namespace
}  // namespace xlscraft::xls
