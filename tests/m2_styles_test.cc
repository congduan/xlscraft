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
#include <string_view>
#include <utility>

#include "model/number_format.h"
#include "model/workbook.h"
#include "tests/xls_test_util.h"
#include "xls/record_codes.h"
#include "xls/workbook_parser.h"

namespace xlscraft::xls {
namespace {

using test::BuildWorkbook;
using test::Bytes;
using test::FontPayload;
using test::FormatPayload;
using test::NumberCell;
using test::Put16;
using test::Rec;
using test::SheetWithRecords;
using test::XfPayload;

Bytes StyleGlobals() {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial", 240, true, true, 0x000C));
  Rec(globals, kRecFormat, FormatPayload(164, "0.00"));
  Rec(globals, kRecXf, XfPayload(0, 0, true, 0xFFF));
  Rec(globals, kRecXf, XfPayload(0, 164));
  return globals;
}

TEST(M2StylesTest, ParsesXfFontAndFormat) {
  auto workbook = ParseWorkbook(BuildWorkbook(
      {{"S", 0x0000,
        SheetWithRecords({{kRecNumber, NumberCell(0, 0, 1, 3.5)}})}},
      Bytes{}, StyleGlobals()));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;

  ASSERT_EQ(workbook->styles.fonts.size(), 1u);
  const model::Font& font = workbook->styles.fonts[0];
  EXPECT_EQ(font.name, "Arial");
  EXPECT_EQ(font.height_twips, 240);
  EXPECT_EQ(font.color_index, 0x000C);
  EXPECT_EQ(font.weight, 700);
  EXPECT_TRUE(font.italic);

  ASSERT_EQ(workbook->styles.xfs.size(), 2u);
  EXPECT_TRUE(workbook->styles.xfs[0].is_style);
  EXPECT_EQ(workbook->styles.xfs[0].parent, 0x0FFF);
  EXPECT_TRUE(workbook->styles.xfs[0].locked);
  EXPECT_EQ(workbook->styles.xfs[1].font_index, 0);
  EXPECT_EQ(workbook->styles.xfs[1].format_index, 164);
  EXPECT_FALSE(workbook->styles.xfs[1].is_style);

  ASSERT_EQ(workbook->styles.number_formats.size(), 1u);
  EXPECT_EQ(workbook->styles.number_formats[0].id, 164);
  EXPECT_EQ(workbook->styles.number_formats[0].code, "0.00");

  // ixfe 1 indexes the second XF, which carries the custom format.
  EXPECT_EQ(workbook->sheets[0].cells[0].xf_index, 1);
}

TEST(M2StylesTest, DecodesUtf16FormatString) {
  // A Euro sign exercises the two-byte path: U+20AC is E2 82 AC in UTF-8.
  Bytes globals;
  Rec(globals, kRecFormat, FormatPayload(165, u"0.0\u20AC"));
  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->styles.number_formats.size(), 1u);
  EXPECT_EQ(workbook->styles.number_formats[0].code, "0.0\xE2\x82\xAC");
}

TEST(M2StylesTest, XfTooShortIsError) {
  Bytes globals;
  // Excel pads the XF record to 20 bytes; anything shorter is truncated.
  Rec(globals, kRecXf, Bytes(19, 0x00));
  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("XF"), std::string::npos);
  EXPECT_NE(workbook.error().message.find("too short"), std::string::npos);
}

// FontIndex ([MS-XLS] §2.5.30): identifier 4 does not exist; identifier 5
// references the fifth FONT record. XfPayload passes ifnt through, so these
// cover the parser's normalization into the fonts vector index.
TEST(M2StylesTest, XfFontIndexSkipsIdentifierFour) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("F0"));
  Rec(globals, kRecFont, FontPayload("F1"));
  Rec(globals, kRecFont, FontPayload("F2"));
  Rec(globals, kRecFont, FontPayload("F3"));
  Rec(globals, kRecFont, FontPayload("F4"));
  Rec(globals, kRecXf, XfPayload(5, 0));  // identifier 5 -> fifth record

  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->styles.fonts.size(), 5u);
  EXPECT_EQ(workbook->styles.fonts[4].name, "F4");
  ASSERT_EQ(workbook->styles.xfs.size(), 1u);
  EXPECT_EQ(workbook->styles.xfs[0].font_index, 4);
}

TEST(M2StylesTest, XfFontIndexFourIsError) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial"));
  Rec(globals, kRecXf, XfPayload(4, 0));  // identifier 4 is undefined
  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("font index 4"), std::string::npos);
}

TEST(M2StylesTest, FormatTruncatedStringIsError) {
  Bytes payload;
  Put16(payload, 164);
  Put16(payload, 5);        // cch claims five characters
  payload.push_back(0x00);  // compressed
  payload.push_back('0');   // only one is present
  Bytes globals;
  Rec(globals, kRecFormat, payload);
  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("FORMAT"), std::string::npos);
  EXPECT_NE(workbook.error().message.find("out of bounds"), std::string::npos);
}

TEST(M2StylesTest, FontTooShortIsError) {
  Bytes globals;
  Rec(globals, kRecFont, Bytes(15, 0x00));
  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("FONT"), std::string::npos);
  EXPECT_NE(workbook.error().message.find("too short"), std::string::npos);
}

TEST(M2StylesTest, FontNamePastEndIsError) {
  Bytes payload(16, 0x00);
  payload[14] = 4;     // cch = 4
  payload[15] = 0x01;  // UTF-16, so eight bytes are required
  Bytes globals;
  Rec(globals, kRecFont, payload);
  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("FONT"), std::string::npos);
  EXPECT_NE(workbook.error().message.find("out of bounds"), std::string::npos);
}

TEST(M2StylesTest, XfFontIndexOutOfRangeIsError) {
  Bytes globals;
  Rec(globals, kRecFont, FontPayload("Arial"));
  Rec(globals, kRecXf, XfPayload(2, 0));  // only font 0 exists
  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("font index"), std::string::npos);
}

TEST(M2StylesTest, XfFontIndexWithoutFontsIsError) {
  Bytes globals;
  Rec(globals, kRecXf, XfPayload(1, 0));  // no FONT record at all
  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("font index"), std::string::npos);
}

TEST(M2StylesTest, CellXfIndexOutOfRangeIsError) {
  Bytes globals;
  Rec(globals, kRecXf, XfPayload(0, 0));
  auto workbook = ParseWorkbook(BuildWorkbook(
      {{"S", 0x0000,
        SheetWithRecords({{kRecNumber, NumberCell(0, 0, 3, 1.0)}})}},
      Bytes{}, globals));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("XF index"), std::string::npos);
}

// IXFCell ([MS-XLS] §2.5.168): a non-zero ixfe must reference a cell XF
// (grbit.fStyle = 0), never a style XF.
TEST(M2StylesTest, CellIxfeReferencingStyleXfIsError) {
  Bytes globals;
  Rec(globals, kRecXf, XfPayload(0, 0));               // cell XF at index 0
  Rec(globals, kRecXf, XfPayload(0, 0, true, 0xFFF));  // style XF at index 1
  auto workbook = ParseWorkbook(BuildWorkbook(
      {{"S", 0x0000,
        SheetWithRecords({{kRecNumber, NumberCell(0, 0, 1, 1.0)}})}},
      Bytes{}, globals));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("style XF"), std::string::npos);
}

TEST(M2StylesTest, CellIxfeZeroIsAllowedWithXfTable) {
  Bytes globals;
  Rec(globals, kRecXf, XfPayload(0, 0));               // cell XF at index 0
  Rec(globals, kRecXf, XfPayload(0, 0, true, 0xFFF));  // style XF at index 1
  auto workbook = ParseWorkbook(BuildWorkbook(
      {{"S", 0x0000,
        SheetWithRecords({{kRecNumber, NumberCell(0, 0, 0, 1.0)}})}},
      Bytes{}, globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
}

TEST(M2StylesTest, BuiltinNumberFormatTable) {
  EXPECT_EQ(model::BuiltinNumberFormatCode(0), "General");
  EXPECT_EQ(model::BuiltinNumberFormatCode(2), "0.00");
  EXPECT_EQ(model::BuiltinNumberFormatCode(13), "# ?\?/??");
  EXPECT_EQ(model::BuiltinNumberFormatCode(14), "mm-dd-yy");
  EXPECT_EQ(model::BuiltinNumberFormatCode(49), "@");
  EXPECT_TRUE(model::BuiltinNumberFormatCode(5).empty());
  EXPECT_TRUE(model::BuiltinNumberFormatCode(23).empty());
  EXPECT_TRUE(model::BuiltinNumberFormatCode(41).empty());
  EXPECT_TRUE(model::BuiltinNumberFormatCode(164).empty());
  EXPECT_EQ(model::kFirstCustomNumberFormatId, 164);
}

}  // namespace
}  // namespace xlscraft::xls
