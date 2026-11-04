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

// M3 xlsx-writer gate: FORMULA cells with cached string/bool/error results
// must reach the sheet XML as <c t="str">/<c t="b">/<c t="e"> cells with
// <f> before <v> (ECMA-376 §18.3.1.40). Closes the M3 simplification
// "cached string/bool/error results are not rendered into <c>".

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <expected>
#include <limits>
#include <string>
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

using Bytes = std::vector<uint8_t>;
using test::Part;
using xls::kRecBof;
using xls::kRecEof;
using xls::kRecFormula;
using xls::kRecString;

// The cached-num field sits after row (2) + col (2) + ixfe (2).
constexpr size_t kCachedNumOffset = 6;

// A FORMULA record with a numeric FormulaValue and a ptgInt `3` expression,
// so the formula text is "3".
Bytes FormulaPayload(uint16_t row, uint16_t col, double cached) {
  Bytes payload;
  xls::test::Put16(payload, row);
  xls::test::Put16(payload, col);
  xls::test::Put16(payload, 0);  // ixfe
  uint64_t bits = 0;
  std::memcpy(&bits, &cached, sizeof(bits));
  for (size_t i = 0; i < 8; ++i) {
    payload.push_back(static_cast<uint8_t>(bits >> (8 * i)));
  }
  xls::test::Put16(payload, 0);           // grbit: flags only
  xls::test::Put32(payload, 0);           // chn
  const Bytes rgce = {0x1E, 0x03, 0x00};  // ptgInt 3
  xls::test::Put16(payload, static_cast<uint16_t>(rgce.size()));
  payload.insert(payload.end(), rgce.begin(), rgce.end());
  return payload;
}

// A FORMULA with a tagged FormulaValue ([MS-XLS] §2.5.133): type 0x00 string,
// 0x01 boolean, 0x02 error, 0x03 blank string; the payload byte is the
// boolean value or BErr code. fExprO is 0xFFFF.
Bytes SpecialFormulaPayload(uint16_t row, uint16_t col, uint8_t type,
                            uint8_t cached_byte) {
  Bytes payload;
  xls::test::Put16(payload, row);
  xls::test::Put16(payload, col);
  xls::test::Put16(payload, 0);  // ixfe
  payload.insert(payload.end(),
                 {type, 0x00, cached_byte, 0x00, 0x00, 0x00, 0xFF, 0xFF});
  xls::test::Put16(payload, 0);           // grbit: flags only
  xls::test::Put32(payload, 0);           // chn
  const Bytes rgce = {0x1E, 0x03, 0x00};  // ptgInt 3
  xls::test::Put16(payload, static_cast<uint16_t>(rgce.size()));
  payload.insert(payload.end(), rgce.begin(), rgce.end());
  return payload;
}

// A STRING record carrying a compressed (one byte per char) text.
Bytes StringPayload(std::string_view text) {
  Bytes payload;
  xls::test::Put16(payload, static_cast<uint16_t>(text.size()));
  payload.push_back(0x00);  // fHighByte = 0
  payload.insert(payload.end(), text.begin(), text.end());
  return payload;
}

// Builds the workbook container for one worksheet substream and converts it
// all the way to the sheet1.xml part.
std::expected<std::string, std::string> ConvertSheet(const Bytes& body) {
  const Bytes workbook_stream =
      xls::test::BuildWorkbook({{"Sheet1", 0x0000, body}}, Bytes{}, Bytes{});
  cfb::test::CfbBuilder builder;
  builder.AddStream("Workbook", workbook_stream);
  const Bytes container = builder.Build();
  auto reader = cfb::CfbReader::Open(container);
  if (!reader) {
    return std::unexpected(reader.error().message);
  }
  auto stream = reader->ReadStream("Workbook");
  if (!stream) {
    return std::unexpected(stream.error().message);
  }
  auto workbook = xls::ParseWorkbook(*stream);
  if (!workbook) {
    return std::unexpected(workbook.error().message);
  }
  auto package = Write(*workbook);
  if (!package) {
    return std::unexpected(package.error().message);
  }
  return Part(*package, "xl/worksheets/sheet1.xml");
}

TEST(M3XlsxTest, NonFiniteCachedNumberWritesNumError) {
  Bytes body;
  xls::test::Rec(body, kRecBof, xls::test::SheetBof());
  xls::test::Rec(
      body, kRecFormula,
      FormulaPayload(0, 0, std::numeric_limits<double>::quiet_NaN()));
  xls::test::Rec(body, kRecEof, Bytes{});

  auto sheet = ConvertSheet(body);
  ASSERT_TRUE(sheet.has_value()) << sheet.error();
  EXPECT_NE(sheet->find("<c r=\"A1\" t=\"e\"><f>3</f><v>#NUM!</v></c>"),
            std::string::npos)
      << *sheet;
}

TEST(M3XlsxTest, StringCachedFormulaWritesStrValue) {
  Bytes body;
  xls::test::Rec(body, kRecBof, xls::test::SheetBof());
  // FormulaValue type 0x00 (string); the STRING record carries "HI".
  xls::test::Rec(body, kRecFormula, SpecialFormulaPayload(0, 0, 0x00, 0x00));
  xls::test::Rec(body, kRecString, StringPayload("HI"));
  xls::test::Rec(body, kRecEof, Bytes{});

  auto sheet = ConvertSheet(body);
  ASSERT_TRUE(sheet.has_value()) << sheet.error();
  EXPECT_NE(sheet->find("<c r=\"A1\" t=\"str\"><f>3</f><v>HI</v></c>"),
            std::string::npos)
      << *sheet;
}

TEST(M3XlsxTest, BoolCachedFormulaWritesBoolValue) {
  Bytes body;
  xls::test::Rec(body, kRecBof, xls::test::SheetBof());
  // FormulaValue type 0x01 (boolean), payload byte 1 = TRUE.
  xls::test::Rec(body, kRecFormula, SpecialFormulaPayload(0, 0, 0x01, 0x01));
  xls::test::Rec(body, kRecEof, Bytes{});

  auto sheet = ConvertSheet(body);
  ASSERT_TRUE(sheet.has_value()) << sheet.error();
  EXPECT_NE(sheet->find("<c r=\"A1\" t=\"b\"><f>3</f><v>1</v></c>"),
            std::string::npos)
      << *sheet;
}

TEST(M3XlsxTest, ErrorCachedFormulaWritesErrorValue) {
  Bytes body;
  xls::test::Rec(body, kRecBof, xls::test::SheetBof());
  // FormulaValue type 0x02 (error), payload byte 7 = #DIV/0!.
  xls::test::Rec(body, kRecFormula, SpecialFormulaPayload(0, 0, 0x02, 0x07));
  xls::test::Rec(body, kRecEof, Bytes{});

  auto sheet = ConvertSheet(body);
  ASSERT_TRUE(sheet.has_value()) << sheet.error();
  EXPECT_NE(sheet->find("<c r=\"A1\" t=\"e\"><f>3</f><v>#DIV/0!</v></c>"),
            std::string::npos)
      << *sheet;
}

TEST(M3XlsxTest, BlankStringCachedFormulaWritesNoValue) {
  Bytes body;
  xls::test::Rec(body, kRecBof, xls::test::SheetBof());
  // FormulaValue type 0x03 (blank string): no STRING record follows and the
  // writer emits only <f>.
  xls::test::Rec(body, kRecFormula, SpecialFormulaPayload(0, 0, 0x03, 0x00));
  xls::test::Rec(body, kRecEof, Bytes{});

  auto sheet = ConvertSheet(body);
  ASSERT_TRUE(sheet.has_value()) << sheet.error();
  EXPECT_NE(sheet->find("<c r=\"A1\"><f>3</f></c>"), std::string::npos)
      << *sheet;
}

TEST(M3XlsxTest, ErrorCachedFormulaWithUnknownCodeFails) {
  Bytes body;
  xls::test::Rec(body, kRecBof, xls::test::SheetBof());
  // Error cache with a code ErrorText does not map: fail loudly rather than
  // emitting a wrong <v>.
  xls::test::Rec(body, kRecFormula, SpecialFormulaPayload(0, 0, 0x02, 66));
  xls::test::Rec(body, kRecEof, Bytes{});

  auto sheet = ConvertSheet(body);
  ASSERT_FALSE(sheet.has_value());
  EXPECT_NE(sheet.error().find("unknown BOOLERR error code"), std::string::npos)
      << sheet.error();
}

}  // namespace
}  // namespace xlscraft::xlsx
