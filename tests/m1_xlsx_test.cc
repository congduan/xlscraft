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
#include <vector>

#include "cfb/cfb_reader.h"
#include "model/workbook.h"
#include "tests/cfb_test_util.h"
#include "tests/xls_test_util.h"
#include "tests/xlsx_test_util.h"
#include "xls/workbook_parser.h"
#include "xlsx/writer.h"

namespace xlscraft::xlsx {
namespace {

using Bytes = std::vector<uint8_t>;
using test::Part;
using test::PartNames;

size_t Count(const std::string& text, std::string_view needle) {
  size_t count = 0;
  for (size_t at = text.find(needle); at != std::string::npos;
       at = text.find(needle, at + needle.size())) {
    ++count;
  }
  return count;
}

model::Cell TextCell(uint16_t row, uint16_t col, uint32_t sst_index) {
  model::Cell cell;
  cell.row = row;
  cell.col = col;
  cell.value = model::Text{sst_index};
  return cell;
}

model::SheetEntry Sheet(std::string name, std::vector<model::Cell> cells) {
  model::SheetEntry sheet;
  sheet.name = std::move(name);
  sheet.cells = std::move(cells);
  return sheet;
}

model::Workbook Sample() {
  model::Workbook workbook;
  workbook.sst = {"Hello", "World", "Third"};
  workbook.sst_total = 3;
  workbook.sheets.push_back(Sheet(
      "Alpha", {TextCell(0, 0, 0), TextCell(1, 0, 1), TextCell(0, 2, 2)}));
  return workbook;
}

TEST(M1XlsxTest, WritesTheRequiredParts) {
  auto package = Write(Sample());
  ASSERT_TRUE(package.has_value()) << package.error().message;
  const std::vector<std::string> names = PartNames(*package);
  const std::vector<std::string> expected = {
      "[Content_Types].xml",      "_rels/.rels",
      "xl/workbook.xml",          "xl/_rels/workbook.xml.rels",
      "xl/worksheets/sheet1.xml", "xl/sharedStrings.xml",
  };
  EXPECT_EQ(names, expected);
}

TEST(M1XlsxTest, SheetXmlSortsAndGroupsCells) {
  auto package = Write(Sample());
  ASSERT_TRUE(package.has_value()) << package.error().message;
  const std::string sheet = Part(*package, "xl/worksheets/sheet1.xml");
  EXPECT_NE(
      sheet.find("<sheetData><row r=\"1\"><c r=\"A1\" t=\"s\"><v>0</v></c>"
                 "<c r=\"C1\" t=\"s\"><v>2</v></c></row><row r=\"2\">"
                 "<c r=\"A2\" t=\"s\"><v>1</v></c></row></sheetData>"),
      std::string::npos)
      << sheet;
}

TEST(M1XlsxTest, SharedStringsFollowSstOrder) {
  auto package = Write(Sample());
  ASSERT_TRUE(package.has_value()) << package.error().message;
  const std::string strings = Part(*package, "xl/sharedStrings.xml");
  EXPECT_NE(strings.find("count=\"3\" uniqueCount=\"3\""), std::string::npos)
      << strings;
  EXPECT_NE(strings.find("<si><t>Hello</t></si><si><t>World</t></si>"
                         "<si><t>Third</t></si>"),
            std::string::npos)
      << strings;
}

TEST(M1XlsxTest, WorkbookXmlListsSheetsAndVisibility) {
  model::Workbook workbook = Sample();
  model::SheetEntry hidden = Sheet("Beta", {TextCell(0, 0, 0)});
  hidden.visibility = model::SheetVisibility::kVeryHidden;
  workbook.sheets.push_back(hidden);

  auto package = Write(workbook);
  ASSERT_TRUE(package.has_value()) << package.error().message;
  const std::string xml = Part(*package, "xl/workbook.xml");
  // r:id resolves through the officeDocument namespace, not the package one
  // used inside .rels parts (LibreOffice rejects the package otherwise).
  EXPECT_NE(xml.find("xmlns:r=\"http://schemas.openxmlformats.org/"
                     "officeDocument/2006/relationships\""),
            std::string::npos)
      << xml;
  EXPECT_NE(xml.find("<sheet name=\"Alpha\" sheetId=\"1\" r:id=\"rId1\"/>"),
            std::string::npos)
      << xml;
  EXPECT_NE(xml.find("<sheet name=\"Beta\" sheetId=\"2\" "
                     "state=\"veryHidden\" r:id=\"rId2\"/>"),
            std::string::npos)
      << xml;
}

TEST(M1XlsxTest, RelationshipsMapSheetsAndSharedStrings) {
  auto package = Write(Sample());
  ASSERT_TRUE(package.has_value()) << package.error().message;
  const std::string rels = Part(*package, "xl/_rels/workbook.xml.rels");
  EXPECT_NE(rels.find("<Relationship Id=\"rId1\" Type=\"http://schemas."
                      "openxmlformats.org/officeDocument/2006/relationships/"
                      "worksheet\" Target=\"worksheets/sheet1.xml\"/>"),
            std::string::npos)
      << rels;
  EXPECT_NE(rels.find("<Relationship Id=\"rId2\" Type=\"http://schemas."
                      "openxmlformats.org/officeDocument/2006/relationships/"
                      "sharedStrings\" Target=\"sharedStrings.xml\"/>"),
            std::string::npos)
      << rels;
}

TEST(M1XlsxTest, ContentTypesDeclareEveryPart) {
  auto package = Write(Sample());
  ASSERT_TRUE(package.has_value()) << package.error().message;
  const std::string types = Part(*package, "[Content_Types].xml");
  EXPECT_NE(types.find("PartName=\"/xl/workbook.xml\""), std::string::npos)
      << types;
  EXPECT_NE(types.find("PartName=\"/xl/worksheets/sheet1.xml\""),
            std::string::npos)
      << types;
  EXPECT_NE(types.find("PartName=\"/xl/sharedStrings.xml\""), std::string::npos)
      << types;
}

TEST(M1XlsxTest, SkipsNonWorksheetSheets) {
  model::Workbook workbook;
  workbook.sst = {"cell"};
  workbook.sst_total = 1;
  model::SheetEntry chart = Sheet("Chart", {});
  chart.type = model::SheetType::kChart;
  workbook.sheets.push_back(chart);
  workbook.sheets.push_back(Sheet("Data", {TextCell(0, 0, 0)}));

  auto package = Write(workbook);
  ASSERT_TRUE(package.has_value()) << package.error().message;
  const std::string xml = Part(*package, "xl/workbook.xml");
  EXPECT_EQ(xml.find("Chart"), std::string::npos) << xml;
  EXPECT_NE(xml.find("<sheet name=\"Data\" sheetId=\"1\" r:id=\"rId1\"/>"),
            std::string::npos)
      << xml;
  const std::string sheet = Part(*package, "xl/worksheets/sheet1.xml");
  EXPECT_NE(sheet.find("<c r=\"A1\" t=\"s\"><v>0</v></c>"), std::string::npos)
      << sheet;
}

TEST(M1XlsxTest, EscapesMarkupCharacters) {
  model::Workbook workbook;
  workbook.sst = {"a&b<c"};
  workbook.sst_total = 1;
  workbook.sheets.push_back(Sheet("S", {TextCell(0, 0, 0)}));

  auto package = Write(workbook);
  ASSERT_TRUE(package.has_value()) << package.error().message;
  const std::string strings = Part(*package, "xl/sharedStrings.xml");
  EXPECT_NE(strings.find("<si><t>a&amp;b&lt;c</t></si>"), std::string::npos)
      << strings;
}

TEST(M1XlsxTest, PreservesPaddingWhitespace) {
  model::Workbook workbook;
  workbook.sst = {" leading", "trailing ", "plain"};
  workbook.sst_total = 3;
  workbook.sheets.push_back(Sheet("S", {TextCell(0, 0, 0)}));

  auto package = Write(workbook);
  ASSERT_TRUE(package.has_value()) << package.error().message;
  const std::string strings = Part(*package, "xl/sharedStrings.xml");
  EXPECT_NE(strings.find("<si><t xml:space=\"preserve\"> leading</t></si>"),
            std::string::npos)
      << strings;
  EXPECT_NE(strings.find("<si><t xml:space=\"preserve\">trailing </t></si>"),
            std::string::npos)
      << strings;
  EXPECT_NE(strings.find("<si><t>plain</t></si>"), std::string::npos)
      << strings;
}

TEST(M1XlsxTest, ReplacesXmlControlCharacters) {
  model::Workbook workbook;
  workbook.sst = {
      "a\x01"
      "b"};
  workbook.sst_total = 1;
  workbook.sheets.push_back(Sheet("S", {TextCell(0, 0, 0)}));

  auto package = Write(workbook);
  ASSERT_TRUE(package.has_value()) << package.error().message;
  const std::string strings = Part(*package, "xl/sharedStrings.xml");
  EXPECT_NE(strings.find("<si><t>a\xEF\xBF\xBD"
                         "b</t></si>"),
            std::string::npos)
      << strings;
}

TEST(M1XlsxTest, ReplacesXmlNonCharactersAndInvalidUtf8) {
  model::Workbook workbook;
  workbook.sst = {
      // U+FFFE, U+FFFF, a lone UTF-16 surrogate encoded as WTF-8, DEL, C1
      // control U+0085, and a truncated 3-byte sequence at the end.
      "x\xEF\xBF\xBE\xEF\xBF\xBF\xED\xA0\x80\x7F\xC2\x85\xE2\x82"};
  workbook.sst_total = 1;
  workbook.sheets.push_back(Sheet("S", {TextCell(0, 0, 0)}));

  auto package = Write(workbook);
  ASSERT_TRUE(package.has_value()) << package.error().message;
  const std::string strings = Part(*package, "xl/sharedStrings.xml");
  // Every forbidden byte sequence collapses to U+FFFD: U+FFFE, U+FFFF,
  // the encoded surrogate, DEL, C1 U+0085, and the truncated 2-byte tail.
  const std::string expected =
      "<si><t>x\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD"
      "\xEF\xBF\xBD</t></si>";
  EXPECT_NE(strings.find(expected), std::string::npos) << strings;
  EXPECT_EQ(strings.find("\xC2\x85"), std::string::npos) << strings;
}

TEST(M1XlsxTest, ReplacesOverlongAndOutOfRangeUtf8) {
  model::Workbook workbook;
  workbook.sst = {
      // Overlong encodings (C0 80, E0 80 80, F0 80 80 80) and beyond the
      // Unicode scalar range (F4 90 80 80). C0 80 has no valid lead byte,
      // so both bytes are replaced individually; the other three sequences
      // parse but fail the shortest-form / range checks as one unit.
      "a\xC0\x80"
      "b\xE0\x80\x80"
      "c\xF0\x80\x80\x80"
      "d\xF4\x90\x80\x80"};
  workbook.sst_total = 1;
  workbook.sheets.push_back(Sheet("S", {TextCell(0, 0, 0)}));

  auto package = Write(workbook);
  ASSERT_TRUE(package.has_value()) << package.error().message;
  const std::string strings = Part(*package, "xl/sharedStrings.xml");
  const std::string expected =
      "<si><t>a\xEF\xBF\xBD\xEF\xBF\xBD"
      "b\xEF\xBF\xBD"
      "c\xEF\xBF\xBD"
      "d\xEF\xBF\xBD</t></si>";
  EXPECT_NE(strings.find(expected), std::string::npos) << strings;
}

TEST(M1XlsxTest, ResyncsAfterInterruptedUtf8Sequence) {
  model::Workbook workbook;
  workbook.sst = {
      // E2 82 41: a 3-byte lead and one valid continuation followed by an
      // invalid byte with more text afterward. The parser must consume the
      // bytes it actually validated (the lead and the continuation) so the
      // trailing text is preserved, then replace the sequence with U+FFFD.
      "x\xE2\x82"
      "41y"};
  workbook.sst_total = 1;
  workbook.sheets.push_back(Sheet("S", {TextCell(0, 0, 0)}));

  auto package = Write(workbook);
  ASSERT_TRUE(package.has_value()) << package.error().message;
  const std::string strings = Part(*package, "xl/sharedStrings.xml");
  const std::string expected =
      "<si><t>x\xEF\xBF\xBD"
      "41y</t></si>";
  EXPECT_NE(strings.find(expected), std::string::npos) << strings;
}

TEST(M1XlsxTest, SanitizesHostileSheetName) {
  model::Workbook workbook;
  workbook.sst = {"cell"};
  workbook.sst_total = 1;
  workbook.sheets.push_back(
      Sheet("Bad\x01\xEF\xBF\xBEName", {TextCell(0, 0, 0)}));

  auto package = Write(workbook);
  ASSERT_TRUE(package.has_value()) << package.error().message;
  const std::string xml = Part(*package, "xl/workbook.xml");
  EXPECT_EQ(xml.find("\x01"), std::string::npos) << xml;
  EXPECT_EQ(xml.find("\xEF\xBF\xBE"), std::string::npos) << xml;
  EXPECT_NE(xml.find("name=\"Bad\xEF\xBF\xBD\xEF\xBF\xBDName\""),
            std::string::npos)
      << xml;
}

TEST(M1XlsxTest, EmptyWorksheetHasSheetData) {
  model::Workbook workbook;
  workbook.sheets.push_back(Sheet("Empty", {}));

  auto package = Write(workbook);
  ASSERT_TRUE(package.has_value()) << package.error().message;
  const std::string sheet = Part(*package, "xl/worksheets/sheet1.xml");
  EXPECT_NE(sheet.find("<sheetData/>"), std::string::npos) << sheet;
}

TEST(M1XlsxTest, DuplicateCellsKeepTheLastRecord) {
  model::Workbook workbook;
  workbook.sst = {"first", "last"};
  workbook.sst_total = 2;
  workbook.sheets.push_back(Sheet("S", {TextCell(0, 0, 0), TextCell(0, 0, 1)}));

  auto package = Write(workbook);
  ASSERT_TRUE(package.has_value()) << package.error().message;
  const std::string sheet = Part(*package, "xl/worksheets/sheet1.xml");
  EXPECT_EQ(Count(sheet, "r=\"A1\""), 1u) << sheet;
  EXPECT_NE(sheet.find("<c r=\"A1\" t=\"s\"><v>1</v></c>"), std::string::npos)
      << sheet;
}

TEST(M1XlsxTest, WriteIsDeterministic) {
  const model::Workbook workbook = Sample();
  auto first = Write(workbook);
  auto second = Write(workbook);
  ASSERT_TRUE(first.has_value()) << first.error().message;
  ASSERT_TRUE(second.has_value()) << second.error().message;
  EXPECT_EQ(*first, *second);
}

TEST(M1XlsxTest, RejectsCellWithUnknownSharedString) {
  model::Workbook workbook;
  workbook.sst = {"only"};
  workbook.sst_total = 1;
  workbook.sheets.push_back(Sheet("S", {TextCell(0, 0, 7)}));

  auto package = Write(workbook);
  ASSERT_FALSE(package.has_value());
  EXPECT_NE(package.error().message.find("out of range"), std::string::npos);
}

TEST(M1XlsxTest, RejectsWorkbookWithoutWorksheet) {
  model::Workbook workbook;
  model::SheetEntry chart = Sheet("Chart", {});
  chart.type = model::SheetType::kChart;
  workbook.sheets.push_back(chart);

  auto package = Write(workbook);
  ASSERT_FALSE(package.has_value());
  EXPECT_NE(package.error().message.find("no worksheet"), std::string::npos);
}

TEST(M1XlsxTest, ConvertsCfbWorkbookEndToEnd) {
  const Bytes workbook_stream = xls::test::BuildWorkbook(
      {{"Sheet1", 0x0000,
        xls::test::SheetWith({xls::test::LabelSst(0, 0, 0, 0)})}},
      xls::test::Sst({"Hello"}));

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
  EXPECT_NE(sheet.find("<c r=\"A1\" t=\"s\"><v>0</v></c>"), std::string::npos)
      << sheet;
  const std::string strings = Part(*package, "xl/sharedStrings.xml");
  EXPECT_NE(strings.find("<si><t>Hello</t></si>"), std::string::npos)
      << strings;
  const std::string book = Part(*package, "xl/workbook.xml");
  EXPECT_NE(book.find("<sheet name=\"Sheet1\" sheetId=\"1\" r:id=\"rId1\"/>"),
            std::string::npos)
      << book;
}

}  // namespace
}  // namespace xlscraft::xlsx
