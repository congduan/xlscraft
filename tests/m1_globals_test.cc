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

#include "model/workbook.h"
#include "tests/xls_test_util.h"
#include "xls/record_codes.h"
#include "xls/workbook_parser.h"

namespace xlscraft::xls {
namespace {

using test::Bof;
using test::BofWith;
using test::BoundSheetCompressed;
using test::BoundSheetUtf16;
using test::Bytes;
using test::CodepagePayload;
using test::Put16;
using test::Put32;
using test::Rec;

TEST(M1GlobalsTest, ParsesCodepageAndSheetIndex) {
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  Rec(stream, kRecCodepage, CodepagePayload(1252));
  Rec(stream, kRecBoundSheet, BoundSheetCompressed(0x0100, 0x0000, "Alpha"));
  Rec(stream, kRecBoundSheet, BoundSheetCompressed(0x0200, 0x0001, "Beta"));
  Rec(stream, kRecBoundSheet, BoundSheetCompressed(0x0300, 0x0002, "Gamma"));
  Rec(stream, kRecEof, Bytes{});

  auto workbook = ParseGlobals(stream);
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  EXPECT_EQ(workbook->codepage, 1252);
  EXPECT_EQ(workbook->codepage_name, "windows-1252");
  ASSERT_EQ(workbook->sheets.size(), 3u);

  EXPECT_EQ(workbook->sheets[0].name, "Alpha");
  EXPECT_EQ(workbook->sheets[0].boundsheet_pos, 0x0100u);
  EXPECT_EQ(workbook->sheets[0].visibility, model::SheetVisibility::kVisible);
  EXPECT_EQ(workbook->sheets[0].type, model::SheetType::kWorksheet);

  EXPECT_EQ(workbook->sheets[1].name, "Beta");
  EXPECT_EQ(workbook->sheets[1].boundsheet_pos, 0x0200u);
  EXPECT_EQ(workbook->sheets[1].visibility, model::SheetVisibility::kHidden);

  EXPECT_EQ(workbook->sheets[2].name, "Gamma");
  EXPECT_EQ(workbook->sheets[2].visibility,
            model::SheetVisibility::kVeryHidden);  // hsState 2
  EXPECT_TRUE(workbook->sst.empty());
}

TEST(M1GlobalsTest, SheetTypeDecodesFromGrbitHighByte) {
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  Rec(stream, kRecCodepage, CodepagePayload(1252));
  // grbit high byte: 0x00 worksheet, 0x01 macro, 0x02 chart, 0x06 VBA.
  Rec(stream, kRecBoundSheet, BoundSheetCompressed(0x0100, 0x0000, "WS"));
  Rec(stream, kRecBoundSheet, BoundSheetCompressed(0x0200, 0x0100, "Mac"));
  Rec(stream, kRecBoundSheet, BoundSheetCompressed(0x0300, 0x0200, "Chart"));
  Rec(stream, kRecBoundSheet, BoundSheetCompressed(0x0400, 0x0600, "VBA"));
  Rec(stream, kRecEof, Bytes{});

  auto workbook = ParseGlobals(stream);
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets.size(), 4u);
  EXPECT_EQ(workbook->sheets[0].type, model::SheetType::kWorksheet);
  EXPECT_EQ(workbook->sheets[1].type, model::SheetType::kMacroSheet);
  EXPECT_EQ(workbook->sheets[2].type, model::SheetType::kChart);
  EXPECT_EQ(workbook->sheets[3].type, model::SheetType::kVbaModule);
  EXPECT_TRUE(model::IsWritable(workbook->sheets[0].type));
  EXPECT_FALSE(model::IsWritable(workbook->sheets[1].type));
  EXPECT_FALSE(model::IsWritable(workbook->sheets[2].type));
  EXPECT_FALSE(model::IsWritable(workbook->sheets[3].type));
}

TEST(M1GlobalsTest, ReservedHsStateIsError) {
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  Rec(stream, kRecBoundSheet, BoundSheetCompressed(0x0100, 0x0003, "X"));
  Rec(stream, kRecEof, Bytes{});

  auto workbook = ParseGlobals(stream);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("hsState"), std::string::npos);
}

TEST(M1GlobalsTest, UnknownSheetTypeIsError) {
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  Rec(stream, kRecBoundSheet,
      BoundSheetCompressed(0x0100, 0x0300, "Dlg"));  // dt 3: dialog, unused
  Rec(stream, kRecEof, Bytes{});

  auto workbook = ParseGlobals(stream);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("sheet type"), std::string::npos);
}

TEST(M1GlobalsTest, BofTooShortIsError) {
  Bytes stream;
  Rec(stream, kRecBof, Bytes{0x00, 0x06});  // only vers, no dt

  auto workbook = ParseGlobals(stream);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("too short"), std::string::npos);
}

TEST(M1GlobalsTest, BofWrongVersionIsError) {
  Bytes stream;
  Rec(stream, kRecBof, BofWith(0x0500, 0x0005));  // BIFF5

  auto workbook = ParseGlobals(stream);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("BIFF8"), std::string::npos);
}

TEST(M1GlobalsTest, BofWrongSubstreamIsError) {
  Bytes stream;
  Rec(stream, kRecBof, BofWith(0x0600, 0x0010));  // dt 0x0010: worksheet

  auto workbook = ParseGlobals(stream);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("globals"), std::string::npos);
}

TEST(M1GlobalsTest, MissingBofIsError) {
  Bytes stream;
  Rec(stream, kRecCodepage, CodepagePayload(1252));
  Rec(stream, kRecEof, Bytes{});

  auto workbook = ParseGlobals(stream);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("BOF"), std::string::npos);
}

TEST(M1GlobalsTest, EmptyStreamIsError) {
  auto workbook = ParseGlobals(Bytes{});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("empty"), std::string::npos);
}

TEST(M1GlobalsTest, RecordPayloadPastEndIsError) {
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  Put16(stream, kRecCodepage);
  Put16(stream, 10);  // declares ten bytes, only two follow
  Put16(stream, 1252);

  auto workbook = ParseGlobals(stream);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("out of bounds"), std::string::npos);
}

TEST(M1GlobalsTest, TruncatedRecordHeaderIsError) {
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  stream.push_back(0x42);  // half a header

  auto workbook = ParseGlobals(stream);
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

  auto workbook = ParseGlobals(stream);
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

  auto workbook = ParseGlobals(stream);
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  EXPECT_EQ(workbook->codepage, 1200);
  EXPECT_EQ(workbook->codepage_name, "utf-16le");
  ASSERT_EQ(workbook->sheets.size(), 1u);
  EXPECT_EQ(workbook->sheets[0].name, "\xE8\xA1\xA8\xE6\xA0\xBC");
}

TEST(M1GlobalsTest, CompressedNameIsLatin1RegardlessOfCodepage) {
  // [MS-XLS] §2.5.240: fHighByte = 0 bytes are U+0000..U+00FF directly, even
  // though the workbook declares a non-Unicode code page. 0x80 must be
  // U+0080, not the CP1252 '€' (U+20AC).
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  Rec(stream, kRecCodepage, CodepagePayload(1252));
  Rec(stream, kRecBoundSheet,
      BoundSheetCompressed(0x0500, 0x0000, "Caf\xE9\x80"));
  Rec(stream, kRecEof, Bytes{});

  auto workbook = ParseGlobals(stream);
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->sheets.size(), 1u);
  EXPECT_EQ(workbook->sheets[0].name, "Caf\xC3\xA9\xC2\x80");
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

  auto workbook = ParseGlobals(stream);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("out of bounds"), std::string::npos);
}

TEST(M1GlobalsTest, MissingEofIsError) {
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  Rec(stream, kRecCodepage, CodepagePayload(1252));

  auto workbook = ParseGlobals(stream);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("EOF"), std::string::npos);
}

TEST(M1GlobalsTest, FilePassReportsDedicatedEncryptionError) {
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  // FILEPASS wEncryptionType 0x0000 (XOR): key + verificationBytes.
  Rec(stream, kRecFilePass, Bytes{0x00, 0x00, 0x34, 0x12, 0x56, 0x78});
  Rec(stream, kRecEof, Bytes{});

  auto workbook = ParseGlobals(stream);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("encrypted"), std::string::npos)
      << workbook.error().message;
  EXPECT_NE(workbook.error().message.find("FILEPASS"), std::string::npos)
      << workbook.error().message;
}

TEST(M1GlobalsTest, FilePassIsDetectedBeforeEncryptedRecords) {
  // The FONT record before FILEPASS is deliberately malformed. A sequential
  // parser would report "FONT record too short"; the pre-scan must name
  // encryption instead, because everything after FILEPASS is ciphertext.
  Bytes file_pass;
  Put16(file_pass, 0x0001);  // wEncryptionType: RC4
  Put16(file_pass, 0x0002);  // version 2.2: RC4 CryptoAPI
  Put16(file_pass, 0x0002);
  Put32(file_pass, 0x00000004);             // flags dword
  Put32(file_pass, 32);                     // EncryptionHeader size
  Put32(file_pass, 0x00000004);             // EncryptionHeader.Flags
  Put32(file_pass, 0);                      // SizeExtra
  Put32(file_pass, 0x00006801);             // AlgID: RC4
  Put32(file_pass, 0x00008004);             // AlgIDHash: SHA-1
  Put32(file_pass, 128);                    // KeySize
  Put32(file_pass, 1);                      // ProviderType
  Put32(file_pass, 0);                      // Reserved1
  Put32(file_pass, 0);                      // Reserved2
  Put32(file_pass, 16);                     // SaltSize
  file_pass.resize(file_pass.size() + 16);  // Salt
  file_pass.resize(file_pass.size() + 16);  // EncryptedVerifier
  Put32(file_pass, 20);                     // VerifierHashSize
  file_pass.resize(file_pass.size() + 20);  // EncryptedVerifierHash

  Bytes stream;
  Rec(stream, kRecBof, Bof());
  Rec(stream, kRecFont, Bytes{0x00});
  Rec(stream, kRecFilePass, file_pass);
  Rec(stream, kRecEof, Bytes{});

  auto workbook = ParseGlobals(stream);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("encrypted"), std::string::npos)
      << workbook.error().message;
  EXPECT_EQ(workbook.error().message.find("FONT"), std::string::npos)
      << workbook.error().message;
}

TEST(M1GlobalsTest, WithoutFilePassParsesNormally) {
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  Rec(stream, kRecCodepage, CodepagePayload(1252));
  Rec(stream, kRecEof, Bytes{});

  auto workbook = ParseGlobals(stream);
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  EXPECT_EQ(workbook->codepage, 1252);
}

}  // namespace
}  // namespace xlscraft::xls
