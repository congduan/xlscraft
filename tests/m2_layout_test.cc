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
#include <expected>
#include <limits>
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
using test::ColInfoPayload;
using test::DefaultRowHeightPayload;
using test::DefColWidthPayload;
using test::NumberCell;
using test::Rec;
using test::RowPayload;
using test::SheetWithRecords;
using test::XfPayload;
using xlsx::test::Part;

// ColInfo.grbit ([MS-XLS] §2.4.53).
constexpr uint16_t kColHidden = 0x0001;
constexpr uint16_t kColUserSet = 0x0002;
// ColInfo grbit bits 8..10 carry the outline level, bit 12 is fCollapsed
// ([MS-XLS] §2.4.53; product behavior per LibreOffice impop.cxx Colinfo()).
constexpr uint16_t kColOutlineLevel1 = 1 << 8;
constexpr uint16_t kColCollapsed = 0x1000;

// Row option byte ([MS-XLS] §2.4.221).
constexpr uint8_t kRowHidden = 0x20;
constexpr uint8_t kRowCustomHeight = 0x40;
constexpr uint8_t kRowFormatted = 0x80;
// Row option byte ([MS-XLS] §2.4.221): bits 0..2 are the outline level,
// bit 4 is fCollapsed; the option byte is the low half of the grbit word
// at offset 12 and packs hidden/customHeight/formatted too.
constexpr uint16_t kRowOutlineLevel1 = 1;
constexpr uint16_t kRowOutlineLevel2 = 2;
constexpr uint16_t kRowCollapsed = 0x0010;

// DefaultRowHeight.grbit ([MS-XLS] §2.4.87).
constexpr uint16_t kDefaultRowUnsynced = 0x0001;
constexpr uint16_t kDefaultRowZeroHeight = 0x0002;

std::expected<model::Workbook, Error> ParseOneSheet(
    std::initializer_list<std::pair<uint16_t, Bytes>> records,
    const Bytes& globals = Bytes{}) {
  return ParseWorkbook(BuildWorkbook({{"S", 0x0000, SheetWithRecords(records)}},
                                     Bytes{}, globals));
}

std::string SheetXml(const model::Workbook& workbook) {
  auto package = xlsx::Write(workbook);
  EXPECT_TRUE(package.has_value()) << package.error().message;
  return package.has_value() ? Part(*package, "xl/worksheets/sheet1.xml")
                             : std::string();
}

// A worksheet with a single numeric cell in A1, so row attributes have a row
// element to attach to.
model::Workbook OneCellWorkbook() {
  model::Workbook workbook;
  model::SheetEntry sheet;
  sheet.name = "S";
  model::Cell cell;
  cell.value = model::Number{1.0};
  sheet.cells.push_back(cell);
  workbook.sheets.push_back(std::move(sheet));
  return workbook;
}

model::RowInfo RowHeight(uint16_t row, uint16_t height_twips) {
  model::RowInfo info;
  info.row = row;
  info.height_twips = height_twips;
  return info;
}

TEST(M2LayoutTest, WriterMapsNonFiniteIrNumberToNumError) {
  // Defence in depth: even if an IR Number bypasses the parser, the writer
  // emits #NUM! instead of failing the package.
  model::Workbook workbook = OneCellWorkbook();
  std::get<model::Number>(workbook.sheets[0].cells[0].value).value =
      std::numeric_limits<double>::infinity();
  const std::string xml = SheetXml(workbook);
  EXPECT_NE(xml.find("t=\"e\""), std::string::npos) << xml;
  EXPECT_NE(xml.find("#NUM!"), std::string::npos) << xml;
}

TEST(M2LayoutTest, DecodesColumnInfo) {
  auto workbook =
      ParseOneSheet({{kRecColInfo, ColInfoPayload(1, 3, 2560, 15,
                                                  kColHidden | kColUserSet)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const std::vector<model::ColumnInfo>& columns = workbook->sheets[0].columns;
  ASSERT_EQ(columns.size(), 1u);
  EXPECT_EQ(columns[0].first, 1);
  EXPECT_EQ(columns[0].last, 3);
  EXPECT_EQ(columns[0].width_256, 2560);
  EXPECT_EQ(columns[0].xf_index, 15);
  EXPECT_TRUE(columns[0].hidden);
  EXPECT_TRUE(columns[0].user_set);
}

TEST(M2LayoutTest, DecodesColumnInfoWithoutFlags) {
  auto workbook = ParseOneSheet({{kRecColInfo, ColInfoPayload(4, 4, 512, 0)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const model::ColumnInfo& column = workbook->sheets[0].columns[0];
  EXPECT_FALSE(column.hidden);
  EXPECT_FALSE(column.user_set);
}

TEST(M2LayoutTest, DecodesRowHeightAndFlags) {
  auto workbook = ParseOneSheet(
      {{kRecRow, RowPayload(4, 330, 15, kRowCustomHeight | kRowFormatted)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const std::vector<model::RowInfo>& rows = workbook->sheets[0].rows;
  ASSERT_EQ(rows.size(), 1u);
  EXPECT_EQ(rows[0].row, 4);
  EXPECT_EQ(rows[0].height_twips, 330);
  EXPECT_EQ(rows[0].xf_index, 15);
  EXPECT_TRUE(rows[0].custom_height);
  EXPECT_FALSE(rows[0].hidden);
  EXPECT_TRUE(rows[0].formatted);
}

TEST(M2LayoutTest, DecodesHiddenRow) {
  auto workbook = ParseOneSheet({{kRecRow, RowPayload(0, 255, 0, kRowHidden)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const model::RowInfo& row = workbook->sheets[0].rows[0];
  EXPECT_TRUE(row.hidden);
  EXPECT_FALSE(row.custom_height);
}
TEST(M2LayoutTest, DecodesRowOutlineLevelAndCollapsed) {
  // Row option byte bits 0..2 are the outline level and bit 4 is fCollapsed
  // ([MS-XLS] §2.4.221); both map to SpreadsheetML <row> attributes.
  auto workbook = ParseOneSheet(
      {{kRecRow, RowPayload(6, 255, 0, kRowOutlineLevel2 | kRowCollapsed)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const model::RowInfo& row = workbook->sheets[0].rows[0];
  EXPECT_EQ(row.outline_level, 2);
  EXPECT_TRUE(row.collapsed);
  EXPECT_FALSE(row.hidden);
  const std::string xml = SheetXml(*workbook);
  EXPECT_NE(xml.find("outlineLevel=\"2\""), std::string::npos) << xml;
  EXPECT_NE(xml.find("collapsed=\"1\""), std::string::npos) << xml;
}

TEST(M2LayoutTest, DecodesColumnOutlineLevelAndCollapsed) {
  // ColInfo grbit bits 8..10 are the outline level and bit 12 is fCollapsed
  // ([MS-XLS] §2.4.53); both map to SpreadsheetML <col> attributes.
  auto workbook = ParseOneSheet(
      {{kRecColInfo,
        ColInfoPayload(2, 5, 2560, 0, kColOutlineLevel1 | kColCollapsed)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const model::ColumnInfo& column = workbook->sheets[0].columns[0];
  EXPECT_EQ(column.outline_level, 1);
  EXPECT_TRUE(column.collapsed);
  EXPECT_FALSE(column.hidden);
  const std::string xml = SheetXml(*workbook);
  EXPECT_NE(xml.find("outlineLevel=\"1\""), std::string::npos) << xml;
  EXPECT_NE(xml.find("collapsed=\"1\""), std::string::npos) << xml;
}

TEST(M2LayoutTest, OutlineOnlyRowWithoutCellsStillEmitsRow) {
  // A row carrying nothing but outline state needs its <row> element, the
  // same rule as hidden or custom-height rows.
  auto workbook =
      ParseOneSheet({{kRecRow, RowPayload(3, 255, 0, kRowOutlineLevel1)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const std::string xml = SheetXml(*workbook);
  EXPECT_NE(xml.find("outlineLevel=\"1\""), std::string::npos) << xml;
}

TEST(M2LayoutTest, WriterClampsHandAssembledOutlineLevelToSeven) {
  // Defence in depth: the parser caps levels at 7 already; the writer must
  // uphold the cap even for an IR assembled by hand.
  model::Workbook workbook = OneCellWorkbook();
  model::RowInfo info = RowHeight(0, 255);
  info.outline_level = 15;
  workbook.sheets[0].rows.push_back(info);
  const std::string xml = SheetXml(workbook);
  EXPECT_NE(xml.find("outlineLevel=\"7\""), std::string::npos) << xml;
  EXPECT_EQ(xml.find("outlineLevel=\"15\""), std::string::npos) << xml;
}

TEST(M2LayoutTest, IgnoresRowXfWhenNotFormatted) {
  // Row.ixfe_val is undefined unless fGhostDirty is set ([MS-XLS] §2.4.221),
  // so a stale index must not fail the workbook even when XFs exist.
  Bytes globals;
  Rec(globals, kRecXf, XfPayload(0, 0));
  auto workbook = ParseOneSheet(
      {{kRecRow, RowPayload(0, 300, 9, kRowCustomHeight)}}, globals);
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  EXPECT_EQ(workbook->sheets[0].rows[0].xf_index, 0);
  EXPECT_FALSE(workbook->sheets[0].rows[0].formatted);
}

TEST(M2LayoutTest, DecodesDefaultGeometry) {
  auto workbook =
      ParseOneSheet({{kRecDefColWidth, DefColWidthPayload(8)},
                     {kRecDefaultRowHeight,
                      DefaultRowHeightPayload(300, kDefaultRowUnsynced)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const model::SheetEntry& sheet = workbook->sheets[0];
  ASSERT_TRUE(sheet.default_col_width.has_value());
  EXPECT_EQ(*sheet.default_col_width, 8);
  ASSERT_TRUE(sheet.default_row_height.has_value());
  EXPECT_EQ(sheet.default_row_height->height_twips, 300);
  EXPECT_TRUE(sheet.default_row_height->custom_height);
  EXPECT_FALSE(sheet.default_row_height->zero_height);
}

TEST(M2LayoutTest, DefaultRowHeightZeroHeightKeepsUnhiddenHeight) {
  // With fDyZero set the height field is miyRwHidden, the height to restore
  // when the row is unhidden ([MS-XLS] §2.4.87).
  auto workbook =
      ParseOneSheet({{kRecDefaultRowHeight,
                      DefaultRowHeightPayload(255, kDefaultRowZeroHeight)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_TRUE(workbook->sheets[0].default_row_height.has_value());
  EXPECT_TRUE(workbook->sheets[0].default_row_height->zero_height);
  EXPECT_EQ(workbook->sheets[0].default_row_height->height_twips, 255);
}

TEST(M2LayoutTest, ColumnInfoTooShortIsError) {
  auto workbook = ParseOneSheet({{kRecColInfo, Bytes{}}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("COLINFO record too short"),
            std::string::npos)
      << workbook.error().message;
}

TEST(M2LayoutTest, ColumnInfoColLastBeforeFirstIsError) {
  auto workbook = ParseOneSheet({{kRecColInfo, ColInfoPayload(5, 4, 256, 0)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("colLast"), std::string::npos)
      << workbook.error().message;
}

TEST(M2LayoutTest, ColumnInfoColumnOutsideGridIsIgnoredWithWarning) {
  auto workbook =
      ParseOneSheet({{kRecColInfo, ColInfoPayload(0, 256, 256, 0)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  EXPECT_TRUE(workbook->sheets[0].columns.empty());
  ASSERT_EQ(workbook->sheets[0].warnings.size(), 1u);
  EXPECT_NE(workbook->sheets[0].warnings[0].find("COLINFO"), std::string::npos);
  EXPECT_NE(workbook->sheets[0].warnings[0].find("0..256"), std::string::npos);
}

TEST(M2LayoutTest, ColumnInfoOutsideGridDoesNotDropALaterValidRecord) {
  auto workbook =
      ParseOneSheet({{kRecColInfo, ColInfoPayload(300, 300, 256, 0)},
                     {kRecColInfo, ColInfoPayload(1, 3, 512, 0)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const std::vector<model::ColumnInfo>& columns = workbook->sheets[0].columns;
  ASSERT_EQ(columns.size(), 1u);
  EXPECT_EQ(columns[0].first, 1);
  EXPECT_EQ(columns[0].last, 3);
  EXPECT_EQ(columns[0].width_256, 512);
  ASSERT_EQ(workbook->sheets[0].warnings.size(), 1u);
}

TEST(M2LayoutTest, ColumnInfoFirstOutsideGridIsIgnored) {
  auto workbook =
      ParseOneSheet({{kRecColInfo, ColInfoPayload(256, 300, 256, 0)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  EXPECT_TRUE(workbook->sheets[0].columns.empty());
  ASSERT_EQ(workbook->sheets[0].warnings.size(), 1u);
}

TEST(M2LayoutTest, ColumnInfoXfIndexOutOfRangeIsError) {
  Bytes globals;
  Rec(globals, kRecXf, XfPayload(0, 0));
  auto workbook =
      ParseOneSheet({{kRecColInfo, ColInfoPayload(0, 0, 256, 5)}}, globals);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("COLINFO XF index"),
            std::string::npos)
      << workbook.error().message;
}

TEST(M2LayoutTest, RowTooShortIsError) {
  auto workbook = ParseOneSheet({{kRecRow, Bytes(15, 0)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("ROW record too short"),
            std::string::npos)
      << workbook.error().message;
}

TEST(M2LayoutTest, RowColMacBeforeColMicIsError) {
  auto workbook = ParseOneSheet({{kRecRow, RowPayload(0, 300, 0, 0, 5, 4)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("colMac"), std::string::npos)
      << workbook.error().message;
}

TEST(M2LayoutTest, RowHeightOutOfRangeIsError) {
  {
    auto workbook = ParseOneSheet({{kRecRow, RowPayload(0, 1, 0)}});
    ASSERT_FALSE(workbook.has_value());
    EXPECT_NE(workbook.error().message.find("height"), std::string::npos)
        << workbook.error().message;
  }
  {
    auto workbook = ParseOneSheet({{kRecRow, RowPayload(0, 8193, 0)}});
    ASSERT_FALSE(workbook.has_value());
    EXPECT_NE(workbook.error().message.find("height"), std::string::npos)
        << workbook.error().message;
  }
}

TEST(M2LayoutTest, RowXfIndexOutOfRangeIsError) {
  Bytes globals;
  Rec(globals, kRecXf, XfPayload(0, 0));
  auto workbook =
      ParseOneSheet({{kRecRow, RowPayload(0, 300, 5, kRowFormatted)}}, globals);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("ROW XF index"), std::string::npos)
      << workbook.error().message;
}

TEST(M2LayoutTest, ColumnInfoXfIndexReferencingStyleXfIsError) {
  // ColInfo.ixfe is an IXFCell ([MS-XLS] §2.5.168): a non-zero index MUST
  // reference a cell XF, never a style XF.
  Bytes globals;
  Rec(globals, kRecXf, XfPayload(0, 0));        // cell XF, index 0
  Rec(globals, kRecXf, XfPayload(0, 0, true));  // style XF, index 1
  auto workbook =
      ParseOneSheet({{kRecColInfo, ColInfoPayload(0, 0, 256, 1)}}, globals);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("COLINFO ixfe references a style XF"),
            std::string::npos)
      << workbook.error().message;
}

TEST(M2LayoutTest, RowXfIndexReferencingStyleXfIsError) {
  // Row.ixfe_val has the same IXFCell semantics as ColInfo.ixfe.
  Bytes globals;
  Rec(globals, kRecXf, XfPayload(0, 0));        // cell XF, index 0
  Rec(globals, kRecXf, XfPayload(0, 0, true));  // style XF, index 1
  auto workbook =
      ParseOneSheet({{kRecRow, RowPayload(0, 300, 1, kRowFormatted)}}, globals);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("ROW ixfe references a style XF"),
            std::string::npos)
      << workbook.error().message;
}

TEST(M2LayoutTest, DefColWidthTooShortIsError) {
  auto workbook = ParseOneSheet({{kRecDefColWidth, Bytes{}}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("DEFCOLWIDTH record too short"),
            std::string::npos)
      << workbook.error().message;
}

TEST(M2LayoutTest, DefColWidthOutOfRangeIsError) {
  auto workbook = ParseOneSheet({{kRecDefColWidth, DefColWidthPayload(256)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("DEFCOLWIDTH width"),
            std::string::npos)
      << workbook.error().message;
}

TEST(M2LayoutTest, DefaultRowHeightTooShortIsError) {
  auto workbook = ParseOneSheet({{kRecDefaultRowHeight, Bytes(2, 0)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("DEFAULTROWHEIGHT record too short"),
            std::string::npos)
      << workbook.error().message;
}

TEST(M2LayoutTest, DefaultRowHeightOutOfRangeIsError) {
  auto workbook =
      ParseOneSheet({{kRecDefaultRowHeight, DefaultRowHeightPayload(0)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("DEFAULTROWHEIGHT height"),
            std::string::npos)
      << workbook.error().message;
}

TEST(M2LayoutTest, DuplicateDefaultGeometryIsError) {
  {
    auto workbook = ParseOneSheet({{kRecDefColWidth, DefColWidthPayload(8)},
                                   {kRecDefColWidth, DefColWidthPayload(9)}});
    ASSERT_FALSE(workbook.has_value());
    EXPECT_NE(workbook.error().message.find("duplicate DEFCOLWIDTH"),
              std::string::npos)
        << workbook.error().message;
  }
  {
    auto workbook =
        ParseOneSheet({{kRecDefaultRowHeight, DefaultRowHeightPayload(300)},
                       {kRecDefaultRowHeight, DefaultRowHeightPayload(255)}});
    ASSERT_FALSE(workbook.has_value());
    EXPECT_NE(workbook.error().message.find("duplicate DEFAULTROWHEIGHT"),
              std::string::npos)
        << workbook.error().message;
  }
}

TEST(M2LayoutTest, WritesColumnWidthAndFlags) {
  model::Workbook workbook = OneCellWorkbook();
  model::ColumnInfo column;
  column.first = 0;
  column.last = 2;
  column.width_256 = 2560;  // 10 characters
  column.user_set = true;
  workbook.sheets[0].columns.push_back(column);

  const std::string sheet = SheetXml(workbook);
  EXPECT_NE(sheet.find("<cols><col min=\"1\" max=\"3\" width=\"10.00000000\" "
                       "customWidth=\"1\"/></cols>"),
            std::string::npos)
      << sheet;
}

TEST(M2LayoutTest, WritesColumnWidthAsStoredColdx) {
  // coldx already includes the 5-pixel cell padding: Excel computes it as
  // visible_chars * MDW + 5 px before storing. SpreadsheetML <width> carries
  // the same character-unit value, so no padding is added on conversion.
  model::Workbook workbook = OneCellWorkbook();
  model::ColumnInfo column;
  column.first = 0;
  column.last = 0;
  column.width_256 = 2560;
  workbook.sheets[0].columns.push_back(column);

  const std::string sheet = SheetXml(workbook);
  const size_t at = sheet.find("width=\"");
  ASSERT_NE(at, std::string::npos) << sheet;
  const size_t begin = at + 7;
  const size_t end = sheet.find('"', begin);
  ASSERT_NE(end, std::string::npos) << sheet;
  const double width = std::stod(sheet.substr(begin, end - begin));
  EXPECT_NEAR(width, 10.0, 1e-8) << sheet;
}

TEST(M2LayoutTest, WritesHiddenColumn) {
  model::Workbook workbook = OneCellWorkbook();
  model::ColumnInfo column;
  column.first = 4;
  column.last = 4;
  column.width_256 = 512;  // 2 characters
  column.hidden = true;
  workbook.sheets[0].columns.push_back(column);

  const std::string sheet = SheetXml(workbook);
  EXPECT_NE(sheet.find("<col min=\"5\" max=\"5\" width=\"2.00000000\" "
                       "hidden=\"1\"/>"),
            std::string::npos)
      << sheet;
}

TEST(M2LayoutTest, WritesRowHeightAndCustomFlag) {
  model::Workbook workbook = OneCellWorkbook();
  model::RowInfo row = RowHeight(0, 330);
  row.custom_height = true;
  workbook.sheets[0].rows.push_back(row);

  const std::string sheet = SheetXml(workbook);
  EXPECT_NE(sheet.find("<row r=\"1\" ht=\"16.5\" customHeight=\"1\">"
                       "<c r=\"A1\"><v>1</v></c></row>"),
            std::string::npos)
      << sheet;
}

TEST(M2LayoutTest, WritesHiddenRowWithoutCells) {
  model::Workbook workbook = OneCellWorkbook();
  model::RowInfo row = RowHeight(2, 255);
  row.hidden = true;
  workbook.sheets[0].rows.push_back(row);

  const std::string sheet = SheetXml(workbook);
  EXPECT_NE(sheet.find("<row r=\"3\" ht=\"12.75\" hidden=\"1\"/></sheetData>"),
            std::string::npos)
      << sheet;
}

TEST(M2LayoutTest, WritesAutoRowHeightWhenDiffersFromDefault) {
  // fUnsynced = 0 still carries an automatic height. When it differs from
  // DefaultRowHeight the row must keep it, or it falls back to the default.
  auto workbook =
      ParseOneSheet({{kRecDefaultRowHeight, DefaultRowHeightPayload(240)},
                     {kRecRow, RowPayload(0, 420, 0)},
                     {kRecNumber, NumberCell(0, 0, 0, 1.0)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const std::string sheet = SheetXml(*workbook);
  EXPECT_NE(sheet.find("<row r=\"1\" ht=\"21\">"), std::string::npos) << sheet;
  EXPECT_EQ(sheet.find("customHeight"), std::string::npos) << sheet;
}

TEST(M2LayoutTest, OmitsRowHeightWhenEqualsDefault) {
  auto workbook =
      ParseOneSheet({{kRecDefaultRowHeight, DefaultRowHeightPayload(240)},
                     {kRecRow, RowPayload(0, 240, 0)},
                     {kRecNumber, NumberCell(0, 0, 0, 1.0)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const std::string sheet = SheetXml(*workbook);
  EXPECT_NE(sheet.find("<row r=\"1\"><c r=\"A1\"><v>1</v></c></row>"),
            std::string::npos)
      << sheet;
}

TEST(M2LayoutTest, LastRowRecordWins) {
  model::Workbook workbook = OneCellWorkbook();
  model::RowInfo first = RowHeight(0, 300);
  first.custom_height = true;
  model::RowInfo second = RowHeight(0, 400);
  second.custom_height = true;
  workbook.sheets[0].rows.push_back(first);
  workbook.sheets[0].rows.push_back(second);

  const std::string sheet = SheetXml(workbook);
  EXPECT_NE(sheet.find("<row r=\"1\" ht=\"20\" customHeight=\"1\">"),
            std::string::npos)
      << sheet;
  EXPECT_EQ(sheet.find("ht=\"15\""), std::string::npos) << sheet;
}

TEST(M2LayoutTest, WritesSheetFormatPr) {
  model::Workbook workbook = OneCellWorkbook();
  workbook.sheets[0].default_col_width = 8;
  model::DefaultRowHeight height;
  height.height_twips = 300;
  workbook.sheets[0].default_row_height = height;

  const std::string sheet = SheetXml(workbook);
  EXPECT_NE(sheet.find("<worksheet xmlns=\"http://schemas.openxmlformats.org/"
                       "spreadsheetml/2006/main\">"
                       "<sheetFormatPr defaultColWidth=\"8\" "
                       "defaultRowHeight=\"15\"/><sheetData>"),
            std::string::npos)
      << sheet;
}

TEST(M2LayoutTest, WritesZeroHeightAndCustomDefault) {
  model::Workbook workbook = OneCellWorkbook();
  model::DefaultRowHeight height;
  height.height_twips = 255;
  height.zero_height = true;
  height.custom_height = true;
  workbook.sheets[0].default_row_height = height;

  const std::string sheet = SheetXml(workbook);
  EXPECT_NE(sheet.find("<sheetFormatPr defaultRowHeight=\"12.75\" "
                       "zeroHeight=\"1\" customHeight=\"1\"/>"),
            std::string::npos)
      << sheet;
}

TEST(M2LayoutTest, DefaultColWidthNeedsDefaultRowHeight) {
  // ECMA-376 §18.3.1.87 requires defaultRowHeight when sheetFormatPr is
  // present; a lone DefColWidth cannot produce the element.
  model::Workbook workbook = OneCellWorkbook();
  workbook.sheets[0].default_col_width = 8;

  const std::string sheet = SheetXml(workbook);
  EXPECT_EQ(sheet.find("sheetFormatPr"), std::string::npos) << sheet;
  EXPECT_EQ(sheet.find("defaultColWidth"), std::string::npos) << sheet;
}

TEST(M2LayoutTest, OrdersGeometryBeforeSheetData) {
  model::Workbook workbook = OneCellWorkbook();
  workbook.sheets[0].default_col_width = 8;
  model::DefaultRowHeight height;
  height.height_twips = 300;
  workbook.sheets[0].default_row_height = height;
  model::ColumnInfo column;
  column.first = 0;
  column.last = 0;
  column.width_256 = 2560;
  workbook.sheets[0].columns.push_back(column);

  const std::string sheet = SheetXml(workbook);
  const size_t format = sheet.find("<sheetFormatPr");
  const size_t cols = sheet.find("<cols>");
  const size_t data = sheet.find("<sheetData>");
  ASSERT_NE(format, std::string::npos) << sheet;
  ASSERT_NE(cols, std::string::npos) << sheet;
  ASSERT_NE(data, std::string::npos) << sheet;
  EXPECT_LT(format, cols) << sheet;
  EXPECT_LT(cols, data) << sheet;
}

TEST(M2LayoutTest, ConvertsLayoutWorkbookEndToEnd) {
  const Bytes stream = BuildWorkbook(
      {{"S", 0x0000,
        SheetWithRecords(
            {{kRecDefColWidth, DefColWidthPayload(8)},
             {kRecDefaultRowHeight, DefaultRowHeightPayload(300)},
             {kRecColInfo, ColInfoPayload(0, 1, 2560, 0, kColUserSet)},
             {kRecRow, RowPayload(0, 330, 0, kRowCustomHeight)},
             {kRecNumber, NumberCell(0, 0, 0, 3.5)}})}});
  auto workbook = ParseWorkbook(stream);
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;

  const std::string sheet = SheetXml(*workbook);
  EXPECT_NE(sheet.find("<sheetFormatPr defaultColWidth=\"8\" "
                       "defaultRowHeight=\"15\"/><cols><col min=\"1\" "
                       "max=\"2\" width=\"10.00000000\" customWidth=\"1\"/>"
                       "</cols><sheetData><row r=\"1\" ht=\"16.5\" "
                       "customHeight=\"1\"><c r=\"A1\"><v>3.5</v></c></row>"
                       "</sheetData>"),
            std::string::npos)
      << sheet;
}

TEST(M2LayoutTest, WritesColumnStyleWhenXfPresent) {
  // ColInfo.ixfe non-zero ([MS-XLS] §2.4.53) maps to ECMA-376 §18.3.1.13
  // <col style> + customFormat="1": the style applies to cells in the column
  // that carry no explicit format.
  model::Workbook workbook = OneCellWorkbook();
  workbook.styles.xfs.resize(4);  // cell XFs at indices 0..3
  model::ColumnInfo column;
  column.first = 0;
  column.last = 1;
  column.width_256 = 2560;
  column.xf_index = 3;
  column.user_set = true;
  workbook.sheets[0].columns.push_back(column);

  const std::string sheet = SheetXml(workbook);
  EXPECT_NE(sheet.find("<col min=\"1\" max=\"2\" width=\"10.00000000\" "
                       "style=\"3\" customFormat=\"1\" customWidth=\"1\"/>"),
            std::string::npos)
      << sheet;
}

TEST(M2LayoutTest, OmitsColumnStyleWhenXfIsZero) {
  model::Workbook workbook = OneCellWorkbook();
  workbook.styles.xfs.resize(2);
  model::ColumnInfo column;
  column.first = 0;
  column.last = 0;
  column.width_256 = 2560;
  column.xf_index = 0;
  column.user_set = true;
  workbook.sheets[0].columns.push_back(column);

  const std::string sheet = SheetXml(workbook);
  EXPECT_EQ(sheet.find("customFormat"), std::string::npos) << sheet;
  EXPECT_EQ(sheet.find("style="), std::string::npos) << sheet;
}

TEST(M2LayoutTest, OmitsColumnStyleWithoutXfs) {
  // Regression guard: a workbook without styles keeps its zero-style shape.
  model::Workbook workbook = OneCellWorkbook();
  model::ColumnInfo column;
  column.first = 0;
  column.last = 0;
  column.width_256 = 2560;
  column.xf_index = 3;  // stale index, ignored: no styles part exists
  column.user_set = true;
  workbook.sheets[0].columns.push_back(column);

  const std::string sheet = SheetXml(workbook);
  EXPECT_EQ(sheet.find("customFormat"), std::string::npos) << sheet;
  EXPECT_EQ(sheet.find("style="), std::string::npos) << sheet;
}

TEST(M2LayoutTest, WritesRowStyleWhenFormatted) {
  // Row.ixfe_val is meaningful only when fGhostDirty is set ([MS-XLS]
  // §2.4.221); formatted rows map to ECMA-376 §18.3.1.61 <row s> +
  // customFormat="1".
  model::Workbook workbook = OneCellWorkbook();
  workbook.styles.xfs.resize(3);  // cell XFs at indices 0..2
  model::RowInfo row = RowHeight(0, 330);
  row.custom_height = true;
  row.xf_index = 2;
  row.formatted = true;
  workbook.sheets[0].rows.push_back(row);

  const std::string sheet = SheetXml(workbook);
  EXPECT_NE(sheet.find("<row r=\"1\" s=\"2\" customFormat=\"1\" "
                       "ht=\"16.5\" customHeight=\"1\">"),
            std::string::npos)
      << sheet;
}

TEST(M2LayoutTest, OmitsRowStyleWhenNotFormatted) {
  // A stale ixfe_val without fGhostDirty must not produce a row style.
  model::Workbook workbook = OneCellWorkbook();
  workbook.styles.xfs.resize(2);
  model::RowInfo row = RowHeight(0, 330);
  row.custom_height = true;
  row.xf_index = 1;
  row.formatted = false;
  workbook.sheets[0].rows.push_back(row);

  const std::string sheet = SheetXml(workbook);
  EXPECT_EQ(sheet.find("customFormat"), std::string::npos) << sheet;
  EXPECT_EQ(sheet.find("s=\"1\""), std::string::npos) << sheet;
}

TEST(M2LayoutTest, FormattedRowWithoutCellsStillEmitsRow) {
  model::Workbook workbook = OneCellWorkbook();
  workbook.sheets[0].cells.clear();
  workbook.styles.xfs.resize(2);
  model::RowInfo row = RowHeight(2, 255);
  row.xf_index = 1;
  row.formatted = true;
  workbook.sheets[0].rows.push_back(row);

  const std::string sheet = SheetXml(workbook);
  EXPECT_NE(sheet.find("<row r=\"3\" s=\"1\" customFormat=\"1\" "
                       "ht=\"12.75\"/></sheetData>"),
            std::string::npos)
      << sheet;
}

TEST(M2LayoutTest, OmitsRowStyleWithoutXfs) {
  model::Workbook workbook = OneCellWorkbook();
  model::RowInfo row = RowHeight(0, 330);
  row.custom_height = true;
  row.xf_index = 2;
  row.formatted = true;
  workbook.sheets[0].rows.push_back(row);

  const std::string sheet = SheetXml(workbook);
  EXPECT_EQ(sheet.find("customFormat"), std::string::npos) << sheet;
  EXPECT_EQ(sheet.find("s=\"2\""), std::string::npos) << sheet;
}

}  // namespace
}  // namespace xlscraft::xls
