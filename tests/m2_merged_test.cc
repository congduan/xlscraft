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
using test::MergeCellsPayload;
using test::NumberCell;
using test::Put16;
using test::Rec;
using test::SheetWithRecords;
using xlsx::test::Part;

std::expected<model::Workbook, Error> ParseOneSheet(
    std::initializer_list<std::pair<uint16_t, Bytes>> records) {
  return ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords(records)}}));
}

std::string SheetXml(const model::Workbook& workbook) {
  auto package = xlsx::Write(workbook);
  EXPECT_TRUE(package.has_value()) << package.error().message;
  return package.has_value() ? Part(*package, "xl/worksheets/sheet1.xml")
                             : std::string();
}

// A worksheet with a single numeric cell in A1, so the mergeCells element has
// a non-empty sheetData before it.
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

model::MergeRange Range(uint16_t row_first, uint16_t row_last,
                        uint16_t col_first, uint16_t col_last) {
  model::MergeRange range;
  range.row_first = row_first;
  range.row_last = row_last;
  range.col_first = col_first;
  range.col_last = col_last;
  return range;
}

TEST(M2MergedTest, DecodesMergedCells) {
  auto workbook =
      ParseOneSheet({{kRecMergeCells, MergeCellsPayload({{0, 1, 0, 1}})}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const std::vector<model::MergeRange>& merges = workbook->sheets[0].merges;
  ASSERT_EQ(merges.size(), 1u);
  EXPECT_EQ(merges[0].row_first, 0);
  EXPECT_EQ(merges[0].row_last, 1);
  EXPECT_EQ(merges[0].col_first, 0);
  EXPECT_EQ(merges[0].col_last, 1);
}

TEST(M2MergedTest, AccumulatesAdjacentMergeRecords) {
  // [MS-XLS] §2.4.168: more than 1026 merges are split across adjacent
  // MergeCells records, so every record must extend the same range list.
  auto workbook = ParseOneSheet(
      {{kRecMergeCells, MergeCellsPayload({{0, 1, 0, 1}, {2, 2, 3, 3}})},
       {kRecMergeCells, MergeCellsPayload({{5, 5, 0, 0}})}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const std::vector<model::MergeRange>& merges = workbook->sheets[0].merges;
  ASSERT_EQ(merges.size(), 3u);
  EXPECT_EQ(merges[0].row_first, 0);
  EXPECT_EQ(merges[0].row_last, 1);
  EXPECT_EQ(merges[1].row_first, 2);
  EXPECT_EQ(merges[1].col_last, 3);
  EXPECT_EQ(merges[2].row_first, 5);
  EXPECT_EQ(merges[2].col_first, 0);
}

TEST(M2MergedTest, MergeCellsOverlappingRangesIsError) {
  // [MS-XLS] §2.4.168 requires the Ref8 ranges in one record not to overlap.
  auto workbook = ParseOneSheet(
      {{kRecMergeCells, MergeCellsPayload({{0, 1, 0, 1}, {1, 2, 1, 2}})}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("MERGEDCELLS ranges overlap"),
            std::string::npos)
      << workbook.error().message;
}

TEST(M2MergedTest, WritesMergeCellsAfterSheetData) {
  model::Workbook workbook = OneCellWorkbook();
  workbook.sheets[0].merges.push_back(Range(0, 1, 0, 1));

  const std::string sheet = SheetXml(workbook);
  EXPECT_NE(sheet.find("<sheetData><row r=\"1\"><c r=\"A1\"><v>1</v></c>"
                       "</row></sheetData>"
                       "<mergeCells count=\"1\"><mergeCell ref=\"A1:B2\"/>"
                       "</mergeCells>"),
            std::string::npos)
      << sheet;
  // mergeCells follows sheetData in the ECMA-376 element sequence.
  const size_t data = sheet.find("</sheetData>");
  const size_t merges = sheet.find("<mergeCells");
  ASSERT_NE(data, std::string::npos) << sheet;
  ASSERT_NE(merges, std::string::npos) << sheet;
  EXPECT_LT(data, merges) << sheet;
}

TEST(M2MergedTest, WritesMultipleMergeRanges) {
  model::Workbook workbook = OneCellWorkbook();
  workbook.sheets[0].merges.push_back(Range(0, 0, 0, 2));  // A1:C1
  workbook.sheets[0].merges.push_back(Range(2, 4, 0, 0));  // A3:A5

  const std::string sheet = SheetXml(workbook);
  EXPECT_NE(sheet.find("<mergeCells count=\"2\">"
                       "<mergeCell ref=\"A1:C1\"/>"
                       "<mergeCell ref=\"A3:A5\"/></mergeCells>"),
            std::string::npos)
      << sheet;
}

TEST(M2MergedTest, ConvertsMergedWorkbookEndToEnd) {
  const Bytes stream = BuildWorkbook(
      {{"S", 0x0000,
        SheetWithRecords(
            {{kRecNumber, NumberCell(0, 0, 0, 42.0)},
             {kRecMergeCells, MergeCellsPayload({{0, 1, 0, 1}})}})}});
  auto workbook = ParseWorkbook(stream);
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets[0].merges.size(), 1u);

  const std::string sheet = SheetXml(*workbook);
  EXPECT_NE(sheet.find("<sheetData><row r=\"1\"><c r=\"A1\"><v>42</v></c>"
                       "</row></sheetData>"
                       "<mergeCells count=\"1\"><mergeCell ref=\"A1:B2\"/>"
                       "</mergeCells>"),
            std::string::npos)
      << sheet;
}

TEST(M2MergedTest, MergeCellsTooShortIsError) {
  auto workbook = ParseOneSheet({{kRecMergeCells, Bytes(1, 0)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("MERGEDCELLS record too short"),
            std::string::npos)
      << workbook.error().message;
}

TEST(M2MergedTest, MergeCellsTruncatedRangeArrayIsError) {
  Bytes payload = MergeCellsPayload({{0, 0, 0, 0}});
  payload[0] = 2;  // claim two Ref8 entries but supply one
  auto workbook = ParseOneSheet({{kRecMergeCells, payload}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(
      workbook.error().message.find("MERGEDCELLS range array is truncated"),
      std::string::npos)
      << workbook.error().message;
}

TEST(M2MergedTest, MergeCellsInvertedRowRangeIsError) {
  // Ref8.rwFirst.rw MUST be <= rwLast.rw ([MS-XLS] §2.5.208).
  auto workbook =
      ParseOneSheet({{kRecMergeCells, MergeCellsPayload({{2, 1, 0, 0}})}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("MERGEDCELLS row range is inverted"),
            std::string::npos)
      << workbook.error().message;
}

TEST(M2MergedTest, MergeCellsInvertedColumnRangeIsError) {
  auto workbook =
      ParseOneSheet({{kRecMergeCells, MergeCellsPayload({{0, 0, 2, 1}})}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(
      workbook.error().message.find("MERGEDCELLS column range is inverted"),
      std::string::npos)
      << workbook.error().message;
}

TEST(M2MergedTest, MergeCellsColumnOutsideGridIsError) {
  auto workbook =
      ParseOneSheet({{kRecMergeCells, MergeCellsPayload({{0, 0, 0, 256}})}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("BIFF8 grid"), std::string::npos)
      << workbook.error().message;
}

TEST(M2MergedTest, MergeCellsRangeCountAboveLimitIsError) {
  // cmcs MUST be <= 1026 ([MS-XLS] §2.4.168).
  Bytes payload;
  Put16(payload, 1027);
  auto workbook = ParseOneSheet({{kRecMergeCells, payload}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("1026"), std::string::npos)
      << workbook.error().message;
}

TEST(M2MergedTest, RejectsInvertedMergeRangeInTheIr) {
  // The writer repeats the ordering rule so an IR assembled without the
  // parser can never produce an inverted ref such as "B2:A1".
  model::Workbook workbook = OneCellWorkbook();
  workbook.sheets[0].merges.push_back(Range(2, 1, 0, 0));

  auto package = xlsx::Write(workbook);
  ASSERT_FALSE(package.has_value());
  EXPECT_NE(package.error().message.find("merge range is inverted"),
            std::string::npos)
      << package.error().message;
}

}  // namespace
}  // namespace xlscraft::xls
