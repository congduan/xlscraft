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

model::SheetEntry Sheet(std::string name, std::vector<model::Cell> cells) {
  model::SheetEntry sheet;
  sheet.name = std::move(name);
  sheet.cells = std::move(cells);
  return sheet;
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

TEST(M2XlsxTest, RejectsNonFiniteNumbers) {
  {
    model::Workbook workbook;
    workbook.sheets.push_back(Sheet(
        "N", {NumberCell(0, 0, std::numeric_limits<double>::quiet_NaN())}));
    auto package = Write(workbook);
    ASSERT_FALSE(package.has_value());
    EXPECT_NE(package.error().message.find("finite"), std::string::npos);
  }
  {
    model::Workbook workbook;
    workbook.sheets.push_back(Sheet(
        "N", {NumberCell(0, 0, std::numeric_limits<double>::infinity())}));
    auto package = Write(workbook);
    ASSERT_FALSE(package.has_value());
    EXPECT_NE(package.error().message.find("finite"), std::string::npos);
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

}  // namespace
}  // namespace xlscraft::xlsx
