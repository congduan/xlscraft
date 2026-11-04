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

#include <algorithm>
#include <cstdint>
#include <limits>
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

namespace xlscraft::xlsx {
namespace {

using test::Bytes;
using test::Part;

model::Cell NumberCell(uint16_t row, uint16_t col, double value) {
  model::Cell cell;
  cell.row = row;
  cell.col = col;
  cell.value = model::Number{value};
  return cell;
}

model::Cell StyledNumberCell(uint16_t row, uint16_t col, uint16_t xf,
                             double value) {
  model::Cell cell = NumberCell(row, col, value);
  cell.xf_index = xf;
  return cell;
}

model::Cell InlineTextCell(uint16_t row, uint16_t col, std::string text) {
  model::Cell cell;
  cell.row = row;
  cell.col = col;
  cell.value = model::InlineText{std::move(text)};
  return cell;
}

model::SheetEntry Sheet(std::string name, std::vector<model::Cell> cells) {
  model::SheetEntry sheet;
  sheet.name = std::move(name);
  sheet.cells = std::move(cells);
  return sheet;
}

// One sheet, two XFs (General and the custom "0.00"), one font and the
// FORMAT record that defines the custom code.
model::Workbook StyledWorkbook() {
  model::Workbook workbook;
  workbook.sheets.push_back(Sheet("S", {StyledNumberCell(0, 0, 1, 3.5)}));

  model::Font font;
  font.height_twips = 200;
  font.name = "Arial";
  workbook.styles.fonts.push_back(font);

  workbook.styles.xfs.push_back(model::Xf{});
  model::Xf custom;
  custom.format_index = 164;
  workbook.styles.xfs.push_back(custom);
  workbook.styles.number_formats.push_back(model::NumberFormat{164, "0.00"});
  return workbook;
}

std::string StylesXml(const model::Workbook& workbook) {
  auto package = Write(workbook);
  EXPECT_TRUE(package.has_value()) << package.error().message;
  return package.has_value() ? Part(*package, "xl/styles.xml") : std::string();
}

std::string SheetXml(const model::Workbook& workbook) {
  auto package = Write(workbook);
  EXPECT_TRUE(package.has_value()) << package.error().message;
  return package.has_value() ? Part(*package, "xl/worksheets/sheet1.xml")
                             : std::string();
}

TEST(M2XlsxTest, WritesNumberCellWithoutTypeAttribute) {
  model::Workbook workbook;
  workbook.sheets.push_back(Sheet("N", {NumberCell(0, 0, 3.5)}));

  const std::string sheet = SheetXml(workbook);
  EXPECT_NE(sheet.find("<sheetData><row r=\"1\"><c r=\"A1\"><v>3.5</v></c>"
                       "</row></sheetData>"),
            std::string::npos)
      << sheet;
  EXPECT_EQ(sheet.find(" t="), std::string::npos) << sheet;
  EXPECT_EQ(sheet.find(" s="), std::string::npos) << sheet;
}

TEST(M2XlsxTest, UsesShortestRoundTripDoubleText) {
  model::Workbook workbook;
  workbook.sheets.push_back(
      Sheet("N", {NumberCell(0, 0, 0.1), NumberCell(0, 1, 12.34),
                  NumberCell(0, 2, 1.0), NumberCell(0, 3, -1.5)}));

  const std::string sheet = SheetXml(workbook);
  EXPECT_NE(sheet.find("<c r=\"A1\"><v>0.1</v></c>"), std::string::npos)
      << sheet;
  EXPECT_NE(sheet.find("<c r=\"B1\"><v>12.34</v></c>"), std::string::npos)
      << sheet;
  EXPECT_NE(sheet.find("<c r=\"C1\"><v>1</v></c>"), std::string::npos) << sheet;
  EXPECT_NE(sheet.find("<c r=\"D1\"><v>-1.5</v></c>"), std::string::npos)
      << sheet;
}

TEST(M2XlsxTest, NormalizesNegativeZero) {
  model::Workbook workbook;
  workbook.sheets.push_back(Sheet("N", {NumberCell(0, 0, -0.0)}));

  const std::string sheet = SheetXml(workbook);
  EXPECT_NE(sheet.find("<c r=\"A1\"><v>0</v></c>"), std::string::npos) << sheet;
  EXPECT_EQ(sheet.find("-0"), std::string::npos) << sheet;
}

TEST(M2XlsxTest, MapsNonFiniteNumbersToNumError) {
  {
    model::Workbook workbook;
    workbook.sheets.push_back(Sheet(
        "N", {NumberCell(0, 0, std::numeric_limits<double>::quiet_NaN())}));
    const std::string sheet = SheetXml(workbook);
    EXPECT_NE(sheet.find("<c r=\"A1\" t=\"e\"><v>#NUM!</v></c>"),
              std::string::npos)
        << sheet;
  }
  {
    model::Workbook workbook;
    workbook.sheets.push_back(Sheet(
        "N", {NumberCell(0, 0, std::numeric_limits<double>::infinity())}));
    const std::string sheet = SheetXml(workbook);
    EXPECT_NE(sheet.find("<c r=\"A1\" t=\"e\"><v>#NUM!</v></c>"),
              std::string::npos)
        << sheet;
  }
}

TEST(M2XlsxTest, WritesBooleanAndErrorCells) {
  model::Cell boolean;
  boolean.row = 0;
  boolean.col = 0;
  boolean.value = model::Bool{true};

  model::Cell error;
  error.row = 0;
  error.col = 1;
  error.value = model::ErrorValue{0x07};

  model::Workbook workbook;
  workbook.sheets.push_back(Sheet("N", {boolean, error}));

  const std::string sheet = SheetXml(workbook);
  EXPECT_NE(sheet.find("<c r=\"A1\" t=\"b\"><v>1</v></c>"), std::string::npos)
      << sheet;
  EXPECT_NE(sheet.find("<c r=\"B1\" t=\"e\"><v>#DIV/0!</v></c>"),
            std::string::npos)
      << sheet;
}

TEST(M2XlsxTest, RejectsUnknownErrorCode) {
  model::Cell error;
  error.value = model::ErrorValue{0x99};

  model::Workbook workbook;
  workbook.sheets.push_back(Sheet("N", {error}));

  auto package = Write(workbook);
  ASSERT_FALSE(package.has_value());
  EXPECT_NE(package.error().message.find("error code"), std::string::npos);
}

TEST(M2XlsxTest, WritesInlineLabelString) {
  model::Workbook workbook;
  workbook.sheets.push_back(Sheet("L", {InlineTextCell(0, 0, "inline")}));

  const std::string sheet = SheetXml(workbook);
  EXPECT_NE(sheet.find("<c r=\"A1\" t=\"inlineStr\"><is><t>inline</t></is>"
                       "</c>"),
            std::string::npos)
      << sheet;
}

TEST(M2XlsxTest, PreservesInlineStringWhitespace) {
  model::Workbook workbook;
  workbook.sheets.push_back(Sheet("L", {InlineTextCell(0, 0, " padded ")}));

  const std::string sheet = SheetXml(workbook);
  EXPECT_NE(sheet.find("<is><t xml:space=\"preserve\"> padded </t></is>"),
            std::string::npos)
      << sheet;
}

TEST(M2XlsxTest, ConvertsLabelWorkbookEndToEnd) {
  const Bytes workbook_stream = xls::test::BuildWorkbook(
      {{"Sheet1", 0x0000,
        xls::test::SheetWithRecords(
            {{xls::kRecLabel, xls::test::LabelCell(0, 0, 0, "inline")},
             {xls::kRecLabel,
              xls::test::LabelCellUtf16(1, 0, 0, u"宽字符")}})}});

  cfb::test::CfbBuilder builder;
  builder.AddStream("Workbook", workbook_stream);
  const Bytes container = builder.Build();

  auto reader = cfb::CfbReader::Open(container);
  ASSERT_TRUE(reader.has_value()) << reader.error().message;
  auto stream = reader->ReadStream("Workbook");
  ASSERT_TRUE(stream.has_value()) << stream.error().message;

  auto workbook = xls::ParseWorkbook(*stream);
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  auto package = Write(*workbook);
  ASSERT_TRUE(package.has_value()) << package.error().message;

  const std::string sheet = Part(*package, "xl/worksheets/sheet1.xml");
  EXPECT_NE(sheet.find("<c r=\"A1\" t=\"inlineStr\"><is><t>inline</t></is>"
                       "</c>"),
            std::string::npos)
      << sheet;
  EXPECT_NE(sheet.find("<c r=\"A2\" t=\"inlineStr\"><is><t>宽字符</t></is>"
                       "</c>"),
            std::string::npos)
      << sheet;
}

TEST(M2XlsxTest, WritesStyledBlankPlaceholder) {
  model::Cell blank;
  blank.row = 0;
  blank.col = 1;
  blank.xf_index = 1;

  model::Workbook workbook;
  workbook.sheets.push_back(Sheet("B", {blank}));
  workbook.styles.xfs.push_back(model::Xf{});
  workbook.styles.xfs.push_back(model::Xf{});

  const std::string sheet = SheetXml(workbook);
  EXPECT_NE(sheet.find("<sheetData><row r=\"1\"><c r=\"B1\" s=\"1\"/></row>"
                       "</sheetData>"),
            std::string::npos)
      << sheet;
}

TEST(M2XlsxTest, SkipsBlankCellWithIgnoredXfOrNoStyles) {
  {
    // No styles part: there is no table a non-zero ixfe could reference.
    model::Cell blank;
    blank.row = 0;
    blank.col = 0;
    blank.xf_index = 5;
    model::Workbook workbook;
    workbook.sheets.push_back(Sheet("B", {blank}));
    const std::string sheet = SheetXml(workbook);
    EXPECT_EQ(sheet.find("<c "), std::string::npos) << sheet;
    EXPECT_EQ(sheet.find("<row"), std::string::npos) << sheet;
  }
  {
    // ixfe 0 means "ignore the format index" ([MS-XLS] §2.5.168 IXFCell),
    // so the placeholder adds nothing.
    model::Cell blank;
    model::Workbook workbook;
    workbook.sheets.push_back(Sheet("B", {blank}));
    workbook.styles.xfs.push_back(model::Xf{});
    const std::string sheet = SheetXml(workbook);
    EXPECT_EQ(sheet.find("<c "), std::string::npos) << sheet;
    EXPECT_EQ(sheet.find("<row"), std::string::npos) << sheet;
  }
}

TEST(M2XlsxTest, ConvertsBlankWorkbookEndToEnd) {
  Bytes globals;
  xls::test::Rec(globals, xls::kRecXf, xls::test::XfPayload(0, 0, true, 0xFFF));
  xls::test::Rec(globals, xls::kRecXf, xls::test::XfPayload(0, 0));

  const Bytes workbook_stream = xls::test::BuildWorkbook(
      {{"Sheet1", 0x0000,
        xls::test::SheetWithRecords(
            {{xls::kRecBlank, xls::test::BlankCell(0, 1, 1)},
             {xls::kRecMulBlank, xls::test::MulBlankCell(1, 0, {1, 0})}})}},
      Bytes{}, globals);

  cfb::test::CfbBuilder builder;
  builder.AddStream("Workbook", workbook_stream);
  const Bytes container = builder.Build();

  auto reader = cfb::CfbReader::Open(container);
  ASSERT_TRUE(reader.has_value()) << reader.error().message;
  auto stream = reader->ReadStream("Workbook");
  ASSERT_TRUE(stream.has_value()) << stream.error().message;

  auto workbook = xls::ParseWorkbook(*stream);
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  auto package = Write(*workbook);
  ASSERT_TRUE(package.has_value()) << package.error().message;

  const std::string sheet = Part(*package, "xl/worksheets/sheet1.xml");
  // The only cell XF sits at combined index 1 (index 0 is the style XF), so
  // after the split it is cellXfs index 0.
  EXPECT_NE(sheet.find("<sheetData><row r=\"1\"><c r=\"B1\" s=\"0\"/></row>"
                       "<row r=\"2\"><c r=\"A2\" s=\"0\"/></row></sheetData>"),
            std::string::npos)
      << sheet;
}

TEST(M2XlsxTest, SkipsBlankCells) {
  model::Workbook workbook;
  model::Cell blank;
  blank.row = 0;
  blank.col = 1;
  workbook.sheets.push_back(
      Sheet("N", {NumberCell(0, 0, 5), blank, NumberCell(0, 2, 6)}));

  const std::string sheet = SheetXml(workbook);
  EXPECT_NE(sheet.find("<row r=\"1\"><c r=\"A1\"><v>5</v></c>"
                       "<c r=\"C1\"><v>6</v></c></row>"),
            std::string::npos)
      << sheet;
}

TEST(M2XlsxTest, ConvertsNumericWorkbookEndToEnd) {
  const Bytes workbook_stream = xls::test::BuildWorkbook(
      {{"Sheet1", 0x0000,
        xls::test::SheetWithRecords(
            {{xls::kRecNumber, xls::test::NumberCell(0, 0, 0, 3.5)},
             {xls::kRecRk, xls::test::RkCell(0, 1, 0, xls::test::RkInt(42))},
             {xls::kRecMulRk,
              xls::test::MulRkCell(1, 0,
                                   {{0, xls::test::RkInt(100)},
                                    {0, xls::test::RkDouble(2.5)},
                                    {0, xls::test::RkInt(1234, true)}})}})}});

  cfb::test::CfbBuilder builder;
  builder.AddStream("Workbook", workbook_stream);
  const Bytes container = builder.Build();

  auto reader = cfb::CfbReader::Open(container);
  ASSERT_TRUE(reader.has_value()) << reader.error().message;
  auto stream = reader->ReadStream("Workbook");
  ASSERT_TRUE(stream.has_value()) << stream.error().message;

  auto workbook = xls::ParseWorkbook(*stream);
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  auto package = Write(*workbook);
  ASSERT_TRUE(package.has_value()) << package.error().message;

  const std::string sheet = Part(*package, "xl/worksheets/sheet1.xml");
  EXPECT_NE(sheet.find("<sheetData><row r=\"1\"><c r=\"A1\"><v>3.5</v></c>"
                       "<c r=\"B1\"><v>42</v></c></row><row r=\"2\">"
                       "<c r=\"A2\"><v>100</v></c><c r=\"B2\"><v>2.5</v></c>"
                       "<c r=\"C2\"><v>12.34</v></c></row></sheetData>"),
            std::string::npos)
      << sheet;
}

TEST(M2XlsxTest, AddsStylesPartAndRelationships) {
  auto package = Write(StyledWorkbook());
  ASSERT_TRUE(package.has_value()) << package.error().message;

  const std::vector<std::string> names = test::PartNames(*package);
  EXPECT_NE(std::find(names.begin(), names.end(), "xl/styles.xml"), names.end())
      << "styles.xml missing";

  const std::string types = Part(*package, "[Content_Types].xml");
  EXPECT_NE(types.find("PartName=\"/xl/styles.xml\""), std::string::npos)
      << types;
  EXPECT_NE(types.find("application/vnd.openxmlformats-officedocument."
                       "spreadsheetml.styles+xml"),
            std::string::npos)
      << types;

  const std::string rels = Part(*package, "xl/_rels/workbook.xml.rels");
  EXPECT_NE(rels.find("<Relationship Id=\"rId3\" Type=\"http://schemas."
                      "openxmlformats.org/officeDocument/2006/relationships/"
                      "styles\" Target=\"styles.xml\"/>"),
            std::string::npos)
      << rels;
}

TEST(M2XlsxTest, WritesCustomNumberFormatAndCellXf) {
  const std::string styles = StylesXml(StyledWorkbook());
  EXPECT_NE(styles.find("<numFmts count=\"1\"><numFmt numFmtId=\"164\" "
                        "formatCode=\"0.00\"/></numFmts>"),
            std::string::npos)
      << styles;
  EXPECT_NE(styles.find("<cellXfs count=\"2\"><xf numFmtId=\"0\" fontId=\"0\" "
                        "fillId=\"0\" borderId=\"0\" xfId=\"0\"/><xf "
                        "numFmtId=\"164\" fontId=\"0\" fillId=\"0\" "
                        "borderId=\"0\" xfId=\"0\" applyNumberFormat=\"1\"/>"
                        "</cellXfs>"),
            std::string::npos)
      << styles;

  auto package = Write(StyledWorkbook());
  ASSERT_TRUE(package.has_value()) << package.error().message;
  const std::string sheet = Part(*package, "xl/worksheets/sheet1.xml");
  EXPECT_NE(sheet.find("<c r=\"A1\" s=\"1\"><v>3.5</v></c>"), std::string::npos)
      << sheet;
}

TEST(M2XlsxTest, BuiltinNumberFormatIsNotEmitted) {
  model::Workbook workbook;
  workbook.sheets.push_back(Sheet("N", {StyledNumberCell(0, 0, 1, 1.5)}));
  workbook.styles.xfs.push_back(model::Xf{});
  model::Xf xf;
  xf.format_index = 2;  // built-in "0.00"
  workbook.styles.xfs.push_back(xf);

  const std::string styles = StylesXml(workbook);
  EXPECT_EQ(styles.find("<numFmt "), std::string::npos) << styles;
  EXPECT_NE(styles.find("<xf numFmtId=\"2\" fontId=\"0\" fillId=\"0\" "
                        "borderId=\"0\" xfId=\"0\" applyNumberFormat=\"1\"/>"),
            std::string::npos)
      << styles;
}

TEST(M2XlsxTest, WritesLocaleDependentFormatRecord) {
  // 5-8 and 41-44 are absent from ECMA-376 §18.8.30's built-in table, so a
  // FORMAT record for one must be written even though its id is below 164.
  model::Workbook workbook;
  workbook.sheets.push_back(Sheet("N", {StyledNumberCell(0, 0, 1, 1.0)}));
  workbook.styles.xfs.push_back(model::Xf{});
  model::Xf xf;
  xf.format_index = 5;
  workbook.styles.xfs.push_back(xf);
  workbook.styles.number_formats.push_back(
      model::NumberFormat{5, "\"$\"#,##0_);(\"$\"#,##0)"});

  const std::string styles = StylesXml(workbook);
  EXPECT_NE(styles.find("<numFmts count=\"1\"><numFmt numFmtId=\"5\" "
                        "formatCode=\"&quot;$&quot;#,##0_);(&quot;$&quot;#,##"
                        "0)\"/></numFmts>"),
            std::string::npos)
      << styles;
}

TEST(M2XlsxTest, WritesFontFlagsAndFontId) {
  model::Workbook workbook;
  workbook.sheets.push_back(Sheet("N", {StyledNumberCell(0, 0, 1, 1.0)}));

  model::Font plain;
  plain.height_twips = 200;
  plain.name = "Arial";
  workbook.styles.fonts.push_back(plain);

  model::Font styled;
  styled.height_twips = 280;  // 14 pt
  styled.weight = 700;
  styled.italic = true;
  styled.strikeout = true;
  styled.underline = 1;
  styled.name = "Times New Roman";
  workbook.styles.fonts.push_back(styled);

  workbook.styles.xfs.push_back(model::Xf{});
  model::Xf xf;
  xf.font_index = 1;
  workbook.styles.xfs.push_back(xf);

  const std::string styles = StylesXml(workbook);
  EXPECT_NE(styles.find("<fonts count=\"2\"><font><sz val=\"10\"/>"
                        "<name val=\"Arial\"/></font><font><b/><i/><strike/>"
                        "<u/><sz val=\"14\"/><name val=\"Times New Roman\"/>"
                        "</font></fonts>"),
            std::string::npos)
      << styles;
  EXPECT_NE(styles.find("<xf numFmtId=\"0\" fontId=\"1\" fillId=\"0\" "
                        "borderId=\"0\" xfId=\"0\" applyFont=\"1\"/>"),
            std::string::npos)
      << styles;
}

TEST(M2XlsxTest, RejectsCellXfOutOfRange) {
  model::Workbook workbook;
  workbook.sheets.push_back(Sheet("N", {StyledNumberCell(0, 0, 2, 1.0)}));
  workbook.styles.xfs.push_back(model::Xf{});

  auto package = Write(workbook);
  ASSERT_FALSE(package.has_value());
  EXPECT_NE(package.error().message.find("XF index"), std::string::npos);
}

TEST(M2XlsxTest, RejectsXfFontOutOfRange) {
  model::Workbook workbook;
  workbook.sheets.push_back(Sheet("N", {StyledNumberCell(0, 0, 0, 1.0)}));
  model::Xf xf;
  xf.font_index = 3;  // no FONT records at all
  workbook.styles.xfs.push_back(xf);

  auto package = Write(workbook);
  ASSERT_FALSE(package.has_value());
  EXPECT_NE(package.error().message.find("font index"), std::string::npos);
}

TEST(M2XlsxTest, ConvertsStyledWorkbookEndToEnd) {
  // FONT + FORMAT(164, "0.00") + two XFs; the Number cell uses XF 1.
  Bytes globals;
  xls::test::Rec(globals, xls::kRecFont, xls::test::FontPayload("Arial", 200));
  xls::test::Rec(globals, xls::kRecFormat,
                 xls::test::FormatPayload(164, "0.00"));
  xls::test::Rec(globals, xls::kRecXf, xls::test::XfPayload(0, 0, true, 0xFFF));
  xls::test::Rec(globals, xls::kRecXf, xls::test::XfPayload(0, 164));

  const Bytes workbook_stream = xls::test::BuildWorkbook(
      {{"Sheet1", 0x0000,
        xls::test::SheetWithRecords(
            {{xls::kRecNumber, xls::test::NumberCell(0, 0, 1, 3.5)}})}},
      Bytes{}, globals);

  cfb::test::CfbBuilder builder;
  builder.AddStream("Workbook", workbook_stream);
  const Bytes container = builder.Build();

  auto reader = cfb::CfbReader::Open(container);
  ASSERT_TRUE(reader.has_value()) << reader.error().message;
  auto stream = reader->ReadStream("Workbook");
  ASSERT_TRUE(stream.has_value()) << stream.error().message;

  auto workbook = xls::ParseWorkbook(*stream);
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  auto package = Write(*workbook);
  ASSERT_TRUE(package.has_value()) << package.error().message;

  // The only cell XF sits at combined index 1, so the split leaves it at
  // cellXfs index 0.
  const std::string sheet = Part(*package, "xl/worksheets/sheet1.xml");
  EXPECT_NE(sheet.find("<c r=\"A1\" s=\"0\"><v>3.5</v></c>"), std::string::npos)
      << sheet;

  const std::string styles = Part(*package, "xl/styles.xml");
  EXPECT_NE(styles.find("<numFmt numFmtId=\"164\" formatCode=\"0.00\"/>"),
            std::string::npos)
      << styles;
  EXPECT_NE(styles.find("<cellXfs count=\"1\">"), std::string::npos) << styles;
  EXPECT_NE(styles.find("numFmtId=\"164\""), std::string::npos) << styles;
}

}  // namespace
}  // namespace xlscraft::xlsx
