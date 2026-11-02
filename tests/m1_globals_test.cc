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
#include <vector>

#include "xls/record_codes.h"
#include "xls/workbook_parser.h"

namespace xlscraft::xls {
namespace {

using Bytes = std::vector<uint8_t>;

void Put16(Bytes& out, uint16_t value) {
  out.push_back(static_cast<uint8_t>(value & 0xFF));
  out.push_back(static_cast<uint8_t>(value >> 8));
}

void Put32(Bytes& out, uint32_t value) {
  Put16(out, static_cast<uint16_t>(value & 0xFFFF));
  Put16(out, static_cast<uint16_t>(value >> 16));
}

// Wraps `payload` in a BIFF8 record header ([MS-XLS] §2.1.4).
void Rec(Bytes& out, uint16_t id, const Bytes& payload) {
  Put16(out, id);
  Put16(out, static_cast<uint16_t>(payload.size()));
  out.insert(out.end(), payload.begin(), payload.end());
}

// A minimal but structurally valid BOF: vers=0x0600, dt=0x0005 (globals).
Bytes Bof() {
  Bytes payload;
  Put16(payload, 0x0600);
  Put16(payload, 0x0005);
  Put16(payload, 0x0DBB);  // rupBuild
  Put16(payload, 0x07CD);  // rupYear
  return payload;
}

Bytes CodepagePayload(uint16_t codepage) {
  Bytes payload;
  Put16(payload, codepage);
  return payload;
}

// BoundSheet8 with a compressed (fHighByte = 0) name. Each character is one
// byte, so the input is limited to code points below 0x100.
Bytes BoundSheetCompressed(uint32_t pos, uint16_t grbit,
                           std::string_view name) {
  Bytes payload;
  Put32(payload, pos);
  Put16(payload, grbit);
  payload.push_back(static_cast<uint8_t>(name.size()));
  payload.push_back(0x00);
  for (const char c : name) {
    payload.push_back(static_cast<uint8_t>(c));
  }
  return payload;
}

Bytes BoundSheetUtf16(uint32_t pos, uint16_t grbit, std::u16string_view name) {
  Bytes payload;
  Put32(payload, pos);
  Put16(payload, grbit);
  payload.push_back(static_cast<uint8_t>(name.size()));
  payload.push_back(0x01);
  for (const char16_t c : name) {
    Put16(payload, static_cast<uint16_t>(c));
  }
  return payload;
}

TEST(M1GlobalsTest, ParsesCodepageAndSheetIndex) {
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  Rec(stream, kRecCodepage, CodepagePayload(1252));
  Rec(stream, kRecBoundSheet, BoundSheetCompressed(0x0100, 0x0000, "Alpha"));
  Rec(stream, kRecBoundSheet, BoundSheetCompressed(0x0200, 0x0001, "Beta"));
  Rec(stream, kRecBoundSheet, BoundSheetCompressed(0x0300, 0x0002, "Gamma"));
  Rec(stream, kRecEof, Bytes{});

  auto workbook = ParseWorkbook(stream);
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  EXPECT_EQ(workbook->codepage, 1252);
  EXPECT_EQ(workbook->codepage_name, "windows-1252");
  ASSERT_EQ(workbook->sheets.size(), 3u);

  EXPECT_EQ(workbook->sheets[0].name, "Alpha");
  EXPECT_EQ(workbook->sheets[0].boundsheet_pos, 0x0100u);
  EXPECT_TRUE(workbook->sheets[0].visible);

  EXPECT_EQ(workbook->sheets[1].name, "Beta");
  EXPECT_EQ(workbook->sheets[1].boundsheet_pos, 0x0200u);
  EXPECT_FALSE(workbook->sheets[1].visible);

  EXPECT_EQ(workbook->sheets[2].name, "Gamma");
  EXPECT_FALSE(workbook->sheets[2].visible);  // hsState 2: very hidden
  EXPECT_TRUE(workbook->sst.empty());
}

TEST(M1GlobalsTest, MissingBofIsError) {
  Bytes stream;
  Rec(stream, kRecCodepage, CodepagePayload(1252));
  Rec(stream, kRecEof, Bytes{});

  auto workbook = ParseWorkbook(stream);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("BOF"), std::string::npos);
}

TEST(M1GlobalsTest, EmptyStreamIsError) {
  auto workbook = ParseWorkbook(Bytes{});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("empty"), std::string::npos);
}

TEST(M1GlobalsTest, RecordPayloadPastEndIsError) {
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  Put16(stream, kRecCodepage);
  Put16(stream, 10);  // declares ten bytes, only two follow
  Put16(stream, 1252);

  auto workbook = ParseWorkbook(stream);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("out of bounds"), std::string::npos);
}

TEST(M1GlobalsTest, TruncatedRecordHeaderIsError) {
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  stream.push_back(0x42);  // half a header

  auto workbook = ParseWorkbook(stream);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("truncated"), std::string::npos);
}

TEST(M1GlobalsTest, UnknownRecordsAreSkipped) {
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  Rec(stream, 0x1234, Bytes{0xDE, 0xAD, 0xBE, 0xEF});
  Rec(stream, kRecCodepage, CodepagePayload(1252));
  Rec(stream, 0x5678, Bytes{0x00});
  Rec(stream, kRecEof, Bytes{});

  auto workbook = ParseWorkbook(stream);
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  EXPECT_EQ(workbook->codepage, 1252);
  EXPECT_TRUE(workbook->sheets.empty());
}

TEST(M1GlobalsTest, UnicodeCodepageDecodesUtf16SheetName) {
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  Rec(stream, kRecCodepage, CodepagePayload(1200));
  Rec(stream, kRecBoundSheet, BoundSheetUtf16(0x0400, 0x0000, u"表格"));
  Rec(stream, kRecEof, Bytes{});

  auto workbook = ParseWorkbook(stream);
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  EXPECT_EQ(workbook->codepage, 1200);
  EXPECT_EQ(workbook->codepage_name, "utf-16le");
  ASSERT_EQ(workbook->sheets.size(), 1u);
  EXPECT_EQ(workbook->sheets[0].name, "\xE8\xA1\xA8\xE6\xA0\xBC");
}

TEST(M1GlobalsTest, AnsiCodepageDecodesLatin1SheetName) {
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  Rec(stream, kRecCodepage, CodepagePayload(1252));
  Rec(stream, kRecBoundSheet, BoundSheetCompressed(0x0500, 0x0000, "Caf\xE9"));
  Rec(stream, kRecEof, Bytes{});

  auto workbook = ParseWorkbook(stream);
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets.size(), 1u);
  EXPECT_EQ(workbook->sheets[0].name, "Caf\xC3\xA9");
}

TEST(M1GlobalsTest, BoundSheetNamePastEndIsError) {
  Bytes payload;
  Put32(payload, 0x0600);
  Put16(payload, 0x0000);
  payload.push_back(4);     // cch = 4
  payload.push_back(0x00);  // compressed
  payload.push_back('A');   // only one of four characters

  Bytes stream;
  Rec(stream, kRecBof, Bof());
  Rec(stream, kRecBoundSheet, payload);
  Rec(stream, kRecEof, Bytes{});

  auto workbook = ParseWorkbook(stream);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("out of bounds"), std::string::npos);
}

TEST(M1GlobalsTest, MissingEofIsError) {
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  Rec(stream, kRecCodepage, CodepagePayload(1252));

  auto workbook = ParseWorkbook(stream);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("EOF"), std::string::npos);
}

}  // namespace
}  // namespace xlscraft::xls
