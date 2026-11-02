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
#include <variant>

#include "model/workbook.h"
#include "tests/xls_test_util.h"
#include "xls/record_codes.h"
#include "xls/workbook_parser.h"

namespace xlscraft::xls {
namespace {

using test::Bof;
using test::BofWith;
using test::BoundSheetCompressed;
using test::BuildWorkbook;
using test::Bytes;
using test::CodepagePayload;
using test::LabelSst;
using test::Put16;
using test::Put32;
using test::Rec;
using test::Set32;
using test::SheetPlan;
using test::SheetWith;
using test::Sst;

uint32_t SstIndex(const model::Cell& cell) {
  return std::get<model::Text>(cell.value).sst_index;
}

TEST(M1SheetTest, WalksWorksheetAndDecodesLabelSst) {
  const Bytes stream = BuildWorkbook(
      {{"Alpha", 0x0000,
        SheetWith({LabelSst(0, 0, 15, 0), LabelSst(1, 2, 0, 1)})}},
      Sst({"Hello", "World"}));

  auto workbook = ParseWorkbook(stream);
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets.size(), 1u);
  const model::SheetEntry& sheet = workbook->sheets[0];
  EXPECT_EQ(sheet.name, "Alpha");
  ASSERT_EQ(sheet.cells.size(), 2u);
  EXPECT_EQ(sheet.cells[0].row, 0);
  EXPECT_EQ(sheet.cells[0].col, 0);
  EXPECT_EQ(sheet.cells[0].xf_index, 15);
  EXPECT_EQ(SstIndex(sheet.cells[0]), 0u);
  EXPECT_EQ(sheet.cells[1].row, 1);
  EXPECT_EQ(sheet.cells[1].col, 2);
  EXPECT_EQ(SstIndex(sheet.cells[1]), 1u);
  ASSERT_EQ(workbook->sst.size(), 2u);
  EXPECT_EQ(workbook->sst[0], "Hello");
  EXPECT_EQ(workbook->sst[1], "World");
}

TEST(M1SheetTest, WalksEveryWorksheetSubstream) {
  const Bytes stream =
      BuildWorkbook({{"One", 0x0000, SheetWith({LabelSst(0, 0, 0, 0)})},
                     {"Two", 0x0000, SheetWith({LabelSst(3, 4, 0, 1)})}},
                    Sst({"first", "second"}));

  auto workbook = ParseWorkbook(stream);
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets.size(), 2u);
  ASSERT_EQ(workbook->sheets[0].cells.size(), 1u);
  EXPECT_EQ(SstIndex(workbook->sheets[0].cells[0]), 0u);
  ASSERT_EQ(workbook->sheets[1].cells.size(), 1u);
  EXPECT_EQ(workbook->sheets[1].cells[0].row, 3);
  EXPECT_EQ(workbook->sheets[1].cells[0].col, 4);
  EXPECT_EQ(SstIndex(workbook->sheets[1].cells[0]), 1u);
}

TEST(M1SheetTest, SstContinuesArePartOfTheGlobalsChain) {
  // The string "abc" splits: "ab" in the SST record, "c" in a Continue that
  // starts with a fresh fHighByte byte.
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  Bytes sst;
  Put32(sst, 1);
  Put32(sst, 1);
  Put16(sst, 3);
  sst.push_back(0x00);
  sst.insert(sst.end(), {'a', 'b'});
  Rec(stream, kRecSst, sst);
  Bytes continuation;
  continuation.push_back(0x00);
  continuation.push_back('c');
  Rec(stream, kRecContinue, continuation);
  const size_t pos_at = stream.size() + 4;
  Rec(stream, kRecBoundSheet, BoundSheetCompressed(0, 0x0000, "S"));
  Rec(stream, kRecEof, Bytes{});
  Set32(stream, pos_at, static_cast<uint32_t>(stream.size()));
  const Bytes sheet = SheetWith({LabelSst(0, 0, 0, 0)});
  stream.insert(stream.end(), sheet.begin(), sheet.end());

  auto workbook = ParseWorkbook(stream);
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sst.size(), 1u);
  EXPECT_EQ(workbook->sst[0], "abc");
  ASSERT_EQ(workbook->sheets[0].cells.size(), 1u);
  EXPECT_EQ(SstIndex(workbook->sheets[0].cells[0]), 0u);
}

TEST(M1SheetTest, NonWorksheetSubstreamIsNotWalked) {
  // A chart sheet keeps its BoundSheet8 entry, but its substream is neither
  // read nor required to exist.
  const Bytes stream =
      BuildWorkbook({{"Chart", 0x0200, Bytes{}},
                     {"Data", 0x0000, SheetWith({LabelSst(0, 0, 0, 0)})}},
                    Sst({"x"}));

  auto workbook = ParseWorkbook(stream);
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets.size(), 2u);
  EXPECT_EQ(workbook->sheets[0].type, model::SheetType::kChart);
  EXPECT_TRUE(workbook->sheets[0].cells.empty());
  ASSERT_EQ(workbook->sheets[1].cells.size(), 1u);
}

TEST(M1SheetTest, NestedSubstreamsAreSkipped) {
  Bytes body;
  Rec(body, kRecBof, test::SheetBof());
  Rec(body, kRecLabelSst, LabelSst(0, 0, 0, 0));
  Rec(body, kRecBof, BofWith(0x0600, 0x0020));  // embedded chart
  Rec(body, kRecLabelSst, LabelSst(5, 5, 0, 0));
  Rec(body, kRecEof, Bytes{});
  Rec(body, kRecLabelSst, LabelSst(1, 1, 0, 0));
  Rec(body, kRecEof, Bytes{});

  const Bytes stream = BuildWorkbook({{"S", 0x0000, body}}, Sst({"x"}));
  auto workbook = ParseWorkbook(stream);
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets[0].cells.size(), 2u);
  EXPECT_EQ(workbook->sheets[0].cells[0].row, 0);
  EXPECT_EQ(workbook->sheets[0].cells[1].row, 1);
}

TEST(M1SheetTest, SheetOffsetPastEndIsError) {
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  Rec(stream, kRecBoundSheet, BoundSheetCompressed(0xFFFFFF00u, 0x0000, "S"));
  Rec(stream, kRecEof, Bytes{});

  auto workbook = ParseWorkbook(stream);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("out of bounds"), std::string::npos);
}

TEST(M1SheetTest, SheetOffsetNotAtBofIsError) {
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  Rec(stream, kRecBoundSheet, BoundSheetCompressed(4, 0x0000, "S"));
  Rec(stream, kRecCodepage, CodepagePayload(1252));
  Rec(stream, kRecEof, Bytes{});

  auto workbook = ParseWorkbook(stream);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("does not start with BOF"),
            std::string::npos);
}

TEST(M1SheetTest, SheetBofMustBeAWorksheet) {
  // lbPlyPos 0 points at the globals BOF (dt = 0x0005).
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  Rec(stream, kRecBoundSheet, BoundSheetCompressed(0, 0x0000, "S"));
  Rec(stream, kRecEof, Bytes{});

  auto workbook = ParseWorkbook(stream);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("not a worksheet"),
            std::string::npos);
}

TEST(M1SheetTest, SheetBofWrongVersionIsError) {
  Bytes body;
  Rec(body, kRecBof, BofWith(0x0500, 0x0010));
  Rec(body, kRecEof, Bytes{});

  auto workbook = ParseWorkbook(BuildWorkbook({{"S", 0x0000, body}}));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("BIFF8"), std::string::npos);
}

TEST(M1SheetTest, SheetBofTooShortIsError) {
  Bytes body;
  Rec(body, kRecBof, Bytes{0x00, 0x06});
  Rec(body, kRecEof, Bytes{});

  auto workbook = ParseWorkbook(BuildWorkbook({{"S", 0x0000, body}}));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("too short"), std::string::npos);
}

TEST(M1SheetTest, MissingSheetEofIsError) {
  Bytes body;
  Rec(body, kRecBof, test::SheetBof());
  Rec(body, kRecLabelSst, LabelSst(0, 0, 0, 0));

  auto workbook =
      ParseWorkbook(BuildWorkbook({{"S", 0x0000, body}}, Sst({"x"})));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("no EOF"), std::string::npos);
}

TEST(M1SheetTest, ColumnOutsideGridIsError) {
  auto workbook = ParseWorkbook(BuildWorkbook(
      {{"S", 0x0000, SheetWith({LabelSst(0, 256, 0, 0)})}}, Sst({"x"})));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("BIFF8 grid"), std::string::npos);
}

TEST(M1SheetTest, LabelSstTooShortIsError) {
  auto workbook = ParseWorkbook(
      BuildWorkbook({{"S", 0x0000, SheetWith({Bytes{0x00}})}}, Sst({"x"})));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("too short"), std::string::npos);
}

TEST(M1SheetTest, SharedStringIndexOutOfRangeIsError) {
  auto workbook = ParseWorkbook(BuildWorkbook(
      {{"S", 0x0000, SheetWith({LabelSst(0, 0, 0, 5)})}}, Sst({"only"})));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("out of range"), std::string::npos);
}

}  // namespace
}  // namespace xlscraft::xls
