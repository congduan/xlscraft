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
#include <variant>
#include <vector>

#include "model/workbook.h"
#include "tests/xls_test_util.h"
#include "xls/record_codes.h"
#include "xls/workbook_parser.h"

namespace xlscraft::xls {
namespace {

using test::BoolCell;
using test::BuildWorkbook;
using test::Bytes;
using test::ErrorCell;
using test::MulRkCell;
using test::NumberCell;
using test::Put16;
using test::Put32;
using test::RkCell;
using test::RkDouble;
using test::RkInt;
using test::SheetWithRecords;

const model::Number& AsNumber(const model::Cell& cell) {
  return std::get<model::Number>(cell.value);
}

std::expected<model::Workbook, Error> ParseOneSheet(
    std::initializer_list<std::pair<uint16_t, Bytes>> records) {
  return ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWithRecords(records)}}));
}

TEST(M2CellTest, DecodesNumber) {
  auto workbook = ParseOneSheet({{kRecNumber, NumberCell(2, 3, 15, 3.5)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets[0].cells.size(), 1u);
  const model::Cell& cell = workbook->sheets[0].cells[0];
  EXPECT_EQ(cell.row, 2);
  EXPECT_EQ(cell.col, 3);
  EXPECT_EQ(cell.xf_index, 15);
  ASSERT_TRUE(std::holds_alternative<model::Number>(cell.value));
  EXPECT_DOUBLE_EQ(AsNumber(cell).value, 3.5);
}

TEST(M2CellTest, NonFiniteNumberBecomesNumError) {
  // SpreadsheetML has no NaN/Inf literal; both degrade to #NUM! with a
  // warning instead of rejecting the package.
  auto workbook = ParseOneSheet({
      {kRecNumber,
       NumberCell(0, 0, 0, std::numeric_limits<double>::quiet_NaN())},
      {kRecNumber,
       NumberCell(0, 1, 0, std::numeric_limits<double>::infinity())},
  });
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets[0].cells.size(), 2u);
  for (const model::Cell& cell : workbook->sheets[0].cells) {
    const auto* error = std::get_if<model::ErrorValue>(&cell.value);
    ASSERT_NE(error, nullptr);
    EXPECT_EQ(error->code, 0x24);
  }
  ASSERT_EQ(workbook->sheets[0].warnings.size(), 2u);
  EXPECT_NE(workbook->sheets[0].warnings[0].find("#NUM!"), std::string::npos);
}

TEST(M2CellTest, DecodesRkPureInteger) {
  auto workbook = ParseOneSheet({{kRecRk, RkCell(1, 1, 7, RkInt(-1234))}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets[0].cells.size(), 1u);
  const model::Cell& cell = workbook->sheets[0].cells[0];
  EXPECT_EQ(cell.row, 1);
  EXPECT_EQ(cell.col, 1);
  EXPECT_EQ(cell.xf_index, 7);
  ASSERT_TRUE(std::holds_alternative<model::Number>(cell.value));
  EXPECT_DOUBLE_EQ(AsNumber(cell).value, -1234.0);
}

TEST(M2CellTest, DecodesRkIntegerDividedByHundred) {
  auto workbook = ParseOneSheet({{kRecRk, RkCell(0, 0, 0, RkInt(1234, true))}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets[0].cells.size(), 1u);
  EXPECT_DOUBLE_EQ(AsNumber(workbook->sheets[0].cells[0]).value, 12.34);
}

TEST(M2CellTest, DecodesRkPureDouble) {
  auto workbook = ParseOneSheet({{kRecRk, RkCell(0, 0, 0, RkDouble(-1.5))}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets[0].cells.size(), 1u);
  EXPECT_DOUBLE_EQ(AsNumber(workbook->sheets[0].cells[0]).value, -1.5);
}

TEST(M2CellTest, DecodesRkDoubleDividedByHundred) {
  auto workbook =
      ParseOneSheet({{kRecRk, RkCell(0, 0, 0, RkDouble(2.5, true))}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets[0].cells.size(), 1u);
  EXPECT_DOUBLE_EQ(AsNumber(workbook->sheets[0].cells[0]).value, 0.025);
}

TEST(M2CellTest, DecodesRkSpecExamples) {
  // [MS-XLS] §2.5.217 and the OpenOffice format notes both use these exact
  // encodings: 0x3FF00000 is the top half of 1.0, and 0x004B5646 is the
  // integer 1234321 with bit 0 flipping it to 12343.21.
  auto workbook = ParseOneSheet({{kRecRk, RkCell(0, 0, 0, 0x3FF00000u)},
                                 {kRecRk, RkCell(0, 1, 0, 0x3FF00001u)},
                                 {kRecRk, RkCell(0, 2, 0, 0x004B5646u)},
                                 {kRecRk, RkCell(0, 3, 0, 0x004B5647u)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const std::vector<model::Cell>& cells = workbook->sheets[0].cells;
  ASSERT_EQ(cells.size(), 4u);
  EXPECT_DOUBLE_EQ(AsNumber(cells[0]).value, 1.0);
  EXPECT_DOUBLE_EQ(AsNumber(cells[1]).value, 0.01);
  EXPECT_DOUBLE_EQ(AsNumber(cells[2]).value, 1234321.0);
  EXPECT_DOUBLE_EQ(AsNumber(cells[3]).value, 12343.21);
}

TEST(M2CellTest, DecodesRkThirtyBitExtremes) {
  // The 30-bit signed range is [-2^29, 2^29 - 1]; sign extension must not
  // leak the flag bits into the value.
  auto workbook = ParseOneSheet({{kRecRk, RkCell(0, 0, 0, RkInt(-536870912))},
                                 {kRecRk, RkCell(0, 1, 0, RkInt(536870911))}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets[0].cells.size(), 2u);
  EXPECT_DOUBLE_EQ(AsNumber(workbook->sheets[0].cells[0]).value, -536870912.0);
  EXPECT_DOUBLE_EQ(AsNumber(workbook->sheets[0].cells[1]).value, 536870911.0);
}

TEST(M2CellTest, DecodesMulRkIntoOneCellPerEntry) {
  auto workbook = ParseOneSheet(
      {{kRecMulRk,
        MulRkCell(
            4, 2,
            {{1, RkInt(7)}, {2, RkDouble(2.5)}, {3, RkInt(1234, true)}})}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const std::vector<model::Cell>& cells = workbook->sheets[0].cells;
  ASSERT_EQ(cells.size(), 3u);
  EXPECT_EQ(cells[0].row, 4);
  EXPECT_EQ(cells[0].col, 2);
  EXPECT_EQ(cells[0].xf_index, 1);
  EXPECT_DOUBLE_EQ(AsNumber(cells[0]).value, 7.0);
  EXPECT_EQ(cells[1].row, 4);
  EXPECT_EQ(cells[1].col, 3);
  EXPECT_EQ(cells[1].xf_index, 2);
  EXPECT_DOUBLE_EQ(AsNumber(cells[1]).value, 2.5);
  EXPECT_EQ(cells[2].row, 4);
  EXPECT_EQ(cells[2].col, 4);
  EXPECT_EQ(cells[2].xf_index, 3);
  EXPECT_DOUBLE_EQ(AsNumber(cells[2]).value, 12.34);
}

TEST(M2CellTest, InterleavesNumericAndTextRecordsInRecordOrder) {
  auto workbook = ParseWorkbook(BuildWorkbook(
      {{"S", 0x0000,
        SheetWithRecords({{kRecNumber, NumberCell(0, 0, 0, 1.25)},
                          {kRecLabelSst, test::LabelSst(0, 1, 0, 0)},
                          {kRecMulRk, MulRkCell(1, 0, {{0, RkInt(9)}})}})}},
      test::Sst({"x"})));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const std::vector<model::Cell>& cells = workbook->sheets[0].cells;
  ASSERT_EQ(cells.size(), 3u);
  EXPECT_DOUBLE_EQ(AsNumber(cells[0]).value, 1.25);
  EXPECT_EQ(std::get<model::Text>(cells[1].value).sst_index, 0u);
  EXPECT_DOUBLE_EQ(AsNumber(cells[2]).value, 9.0);
}

TEST(M2CellTest, DecodesLabelCompressed) {
  auto workbook =
      ParseOneSheet({{kRecLabel, test::LabelCell(3, 4, 6, "Hello")}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets[0].cells.size(), 1u);
  const model::Cell& cell = workbook->sheets[0].cells[0];
  EXPECT_EQ(cell.row, 3);
  EXPECT_EQ(cell.col, 4);
  EXPECT_EQ(cell.xf_index, 6);
  ASSERT_TRUE(std::holds_alternative<model::InlineText>(cell.value));
  EXPECT_EQ(std::get<model::InlineText>(cell.value).text, "Hello");
}

TEST(M2CellTest, DecodesLabelUtf16) {
  auto workbook =
      ParseOneSheet({{kRecLabel, test::LabelCellUtf16(0, 0, 0, u"Grüße")}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets[0].cells.size(), 1u);
  ASSERT_TRUE(std::holds_alternative<model::InlineText>(
      workbook->sheets[0].cells[0].value));
  EXPECT_EQ(
      std::get<model::InlineText>(workbook->sheets[0].cells[0].value).text,
      "Grüße");
}

TEST(M2CellTest, LabelCompressedBytesAreLatin1) {
  // XLUnicodeString's compressed form maps each byte directly to
  // U+0000..U+00FF ([MS-XLS] §2.5.294), not through the workbook code page.
  auto workbook = ParseOneSheet(
      {{kRecLabel, test::LabelCell(0, 0, 0, std::string_view("caf\xE9", 4))}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets[0].cells.size(), 1u);
  EXPECT_EQ(
      std::get<model::InlineText>(workbook->sheets[0].cells[0].value).text,
      "café");
}

TEST(M2CellTest, LabelTooShortIsError) {
  auto workbook = ParseOneSheet({{kRecLabel, Bytes(8, 0x00)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("LABEL"), std::string::npos);
  EXPECT_NE(workbook.error().message.find("too short"), std::string::npos);
}

TEST(M2CellTest, LabelStringPastEndIsError) {
  Bytes payload = test::LabelCell(0, 0, 0, "abc");
  payload[6] = 0x05;  // cch claims five characters, the record holds three
  auto workbook = ParseOneSheet({{kRecLabel, std::move(payload)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("LABEL"), std::string::npos);
  EXPECT_NE(workbook.error().message.find("out of bounds"), std::string::npos);
}

TEST(M2CellTest, DecodesBlankPlaceholder) {
  auto workbook = ParseOneSheet({{kRecBlank, test::BlankCell(2, 3, 5)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets[0].cells.size(), 1u);
  const model::Cell& cell = workbook->sheets[0].cells[0];
  EXPECT_EQ(cell.row, 2);
  EXPECT_EQ(cell.col, 3);
  EXPECT_EQ(cell.xf_index, 5);
  EXPECT_TRUE(std::holds_alternative<model::Blank>(cell.value));
}

TEST(M2CellTest, DecodesMulBlankIntoOneCellPerEntry) {
  auto workbook =
      ParseOneSheet({{kRecMulBlank, test::MulBlankCell(4, 2, {1, 2, 3})}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const std::vector<model::Cell>& cells = workbook->sheets[0].cells;
  ASSERT_EQ(cells.size(), 3u);
  for (size_t i = 0; i < cells.size(); ++i) {
    EXPECT_EQ(cells[i].row, 4);
    EXPECT_EQ(cells[i].col, 2 + i);
    EXPECT_EQ(cells[i].xf_index, i + 1);
    EXPECT_TRUE(std::holds_alternative<model::Blank>(cells[i].value));
  }
}

TEST(M2CellTest, BlankTooShortIsError) {
  auto workbook = ParseOneSheet({{kRecBlank, Bytes(5, 0x00)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("BLANK"), std::string::npos);
  EXPECT_NE(workbook.error().message.find("too short"), std::string::npos);
}

TEST(M2CellTest, MulBlankTooShortIsError) {
  auto workbook = ParseOneSheet({{kRecMulBlank, Bytes(5, 0x00)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("MULBLANK"), std::string::npos);
  EXPECT_NE(workbook.error().message.find("too short"), std::string::npos);
}

TEST(M2CellTest, MulBlankTruncatedArrayIsError) {
  // 4-byte header + 3 bytes cannot hold a whole IXFCell array.
  auto workbook = ParseOneSheet({{kRecMulBlank, Bytes(9, 0x00)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("MULBLANK"), std::string::npos);
  EXPECT_NE(workbook.error().message.find("truncated"), std::string::npos);
}

TEST(M2CellTest, MulBlankColLastMismatchIsError) {
  // One IXFCell at column 3 must carry colLast = 3 ([MS-XLS] §2.4.174).
  Bytes payload;
  Put16(payload, 0);  // row
  Put16(payload, 3);  // colFirst
  Put16(payload, 0);  // ixfe
  Put16(payload, 4);  // colLast disagrees with the single entry
  auto workbook = ParseOneSheet({{kRecMulBlank, std::move(payload)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("colLast"), std::string::npos);
}

TEST(M2CellTest, MulBlankColumnOutsideGridIsError) {
  auto workbook =
      ParseOneSheet({{kRecMulBlank, test::MulBlankCell(0, 255, {0, 0})}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("BIFF8 grid"), std::string::npos);
}

TEST(M2CellTest, DecodesBoolErrBoolean) {
  auto workbook = ParseOneSheet({{kRecBoolErr, BoolCell(0, 0, 3, true)},
                                 {kRecBoolErr, BoolCell(1, 0, 3, false)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets[0].cells.size(), 2u);
  EXPECT_EQ(workbook->sheets[0].cells[0].xf_index, 3);
  EXPECT_TRUE(std::get<model::Bool>(workbook->sheets[0].cells[0].value).value);
  EXPECT_FALSE(std::get<model::Bool>(workbook->sheets[0].cells[1].value).value);
}

TEST(M2CellTest, DecodesBoolErrErrorCode) {
  auto workbook = ParseOneSheet({{kRecBoolErr, ErrorCell(0, 0, 0, 0x07)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets[0].cells.size(), 1u);
  ASSERT_TRUE(std::holds_alternative<model::ErrorValue>(
      workbook->sheets[0].cells[0].value));
  EXPECT_EQ(
      std::get<model::ErrorValue>(workbook->sheets[0].cells[0].value).code,
      0x07);
}

TEST(M2CellTest, NumberTooShortIsError) {
  auto workbook = ParseOneSheet({{kRecNumber, Bytes{0x00, 0x00, 0x00}}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("NUMBER"), std::string::npos);
  EXPECT_NE(workbook.error().message.find("too short"), std::string::npos);
}

TEST(M2CellTest, RkTooShortIsError) {
  auto workbook = ParseOneSheet({{kRecRk, Bytes(9, 0x00)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("RK"), std::string::npos);
  EXPECT_NE(workbook.error().message.find("too short"), std::string::npos);
}

TEST(M2CellTest, MulRkTooShortIsError) {
  auto workbook = ParseOneSheet({{kRecMulRk, Bytes(5, 0x00)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("MULRK"), std::string::npos);
  EXPECT_NE(workbook.error().message.find("too short"), std::string::npos);
}

TEST(M2CellTest, MulRkTruncatedArrayIsError) {
  // 6-byte header + 5 bytes cannot hold one 6-byte RkRec.
  auto workbook = ParseOneSheet({{kRecMulRk, Bytes(11, 0x00)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("MULRK"), std::string::npos);
  EXPECT_NE(workbook.error().message.find("truncated"), std::string::npos);
}

TEST(M2CellTest, MulRkColumnOutsideGridIsError) {
  auto workbook = ParseOneSheet(
      {{kRecMulRk, MulRkCell(0, 255, {{0, RkInt(1)}, {0, RkInt(2)}})}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("BIFF8 grid"), std::string::npos);
}

TEST(M2CellTest, MulRkColLastMismatchIsError) {
  // One RkRec starting at column 3 must carry colLast = 3; a truncated
  // array claiming colLast = 4 ([MS-XLS] §2.4.175) is rejected.
  Bytes payload;
  Put16(payload, 0);  // row
  Put16(payload, 3);  // colFirst
  Put16(payload, 0);  // ixfe
  Put32(payload, RkInt(7));
  Put16(payload, 4);  // colLast disagrees with the single entry
  auto workbook = ParseOneSheet({{kRecMulRk, std::move(payload)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("colLast"), std::string::npos);
}

TEST(M2CellTest, BoolErrInvalidBooleanByteIsError) {
  // Bes ([MS-XLS] §2.5.10) admits only 0x00 and 0x01 in the Boolean form,
  // but Excel can save an error code there with fError = 0; the value is
  // degraded to an error cell instead of rejecting the workbook.
  Bytes payload;
  Put16(payload, 1);        // row
  Put16(payload, 2);        // col
  Put16(payload, 0);        // ixfe
  payload.push_back(0x02);  // invalid bBoolErr
  payload.push_back(0x00);  // fError = 0
  auto workbook = ParseOneSheet({{kRecBoolErr, std::move(payload)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const auto& cell = workbook->sheets[0].cells[0];
  const auto* error = std::get_if<model::ErrorValue>(&cell.value);
  ASSERT_NE(error, nullptr);
  EXPECT_EQ(error->code, 0x02);
}

TEST(M2CellTest, BoolErrTooShortIsError) {
  auto workbook = ParseOneSheet({{kRecBoolErr, Bytes(7, 0x00)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("BOOLERR"), std::string::npos);
  EXPECT_NE(workbook.error().message.find("too short"), std::string::npos);
}

}  // namespace
}  // namespace xlscraft::xls
