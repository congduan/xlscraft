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
#include <string_view>
#include <vector>

#include "base/binary.h"
#include "tests/xls_test_util.h"
#include "xls/sst.h"

namespace xlscraft::xls {
namespace {

using test::Bytes;
using test::Put16;
using test::Put32;

// SST counts ([MS-XLS] §2.4.265) followed by any number of strings.
Bytes SstHeader(uint32_t total, uint32_t unique) {
  Bytes payload;
  Put32(payload, total);
  Put32(payload, unique);
  return payload;
}

// XLUnicodeRichExtendedString non-variable header ([MS-XLS] §2.5.293).
void StringHeader(Bytes& out, uint16_t cch, uint8_t flags) {
  Put16(out, cch);
  out.push_back(flags);
}

void AppendLatin1(Bytes& out, std::string_view text) {
  out.insert(out.end(), text.begin(), text.end());
}

void AppendUtf16(Bytes& out, std::u16string_view text) {
  for (const char16_t unit : text) {
    Put16(out, static_cast<uint16_t>(unit));
  }
}

std::expected<SharedStrings, Error> Parse(std::vector<Bytes> segments) {
  std::vector<base::Bytes> views;
  views.reserve(segments.size());
  for (const Bytes& segment : segments) {
    views.emplace_back(segment);
  }
  return ParseSst(views);
}

TEST(M1SstTest, ParsesCompressedStringsAndCounts) {
  Bytes payload = SstHeader(3, 2);
  StringHeader(payload, 5, 0x00);
  AppendLatin1(payload, "Hello");
  StringHeader(payload, 5, 0x00);
  AppendLatin1(payload, "World");

  auto sst = Parse({payload});
  ASSERT_TRUE(sst.has_value()) << sst.error().message;
  EXPECT_EQ(sst->total, 3u);  // cstTotal counts references, not uniques
  ASSERT_EQ(sst->strings.size(), 2u);
  EXPECT_EQ(sst->strings[0], "Hello");
  EXPECT_EQ(sst->strings[1], "World");
}

TEST(M1SstTest, CompressedStringIsLatin1) {
  // [MS-XLS] §2.5.240: fHighByte = 0 bytes are U+0000..U+00FF directly, not
  // text in the workbook's ANSI code page. 0x80 is U+0080, not CP1252 '€'.
  Bytes payload = SstHeader(1, 1);
  StringHeader(payload, 2, 0x00);
  payload.push_back('A');
  payload.push_back(0x80);

  auto sst = Parse({payload});
  ASSERT_TRUE(sst.has_value()) << sst.error().message;
  ASSERT_EQ(sst->strings.size(), 1u);
  EXPECT_EQ(sst->strings[0], "A\xC2\x80");
}

TEST(M1SstTest, NextStringMayStartAtContinuationBoundary) {
  // The first string ends exactly at the record boundary; the continuation
  // starts with the next string's header, not with an fHighByte byte.
  Bytes first = SstHeader(2, 2);
  StringHeader(first, 1, 0x00);
  AppendLatin1(first, "a");
  Bytes continuation;
  StringHeader(continuation, 1, 0x00);
  AppendLatin1(continuation, "b");

  auto sst = Parse({first, continuation});
  ASSERT_TRUE(sst.has_value()) << sst.error().message;
  ASSERT_EQ(sst->strings.size(), 2u);
  EXPECT_EQ(sst->strings[0], "a");
  EXPECT_EQ(sst->strings[1], "b");
}

TEST(M1SstTest, ParsesUtf16Strings) {
  Bytes payload = SstHeader(2, 1);
  StringHeader(payload, 2, 0x01);
  AppendUtf16(payload, u"表格");

  auto sst = Parse({payload});
  ASSERT_TRUE(sst.has_value()) << sst.error().message;
  ASSERT_EQ(sst->strings.size(), 1u);
  EXPECT_EQ(sst->strings[0], "\xE8\xA1\xA8\xE6\xA0\xBC");
}

TEST(M1SstTest, CompressedStringContinuesAsUtf16) {
  // "ab" is compressed inside the SST record; the continuation re-declares
  // fHighByte = 1 and supplies "c" as a UTF-16 code unit.
  Bytes first = SstHeader(1, 1);
  StringHeader(first, 3, 0x00);
  AppendLatin1(first, "ab");
  Bytes continuation;
  continuation.push_back(0x01);
  AppendUtf16(continuation, u"c");

  auto sst = Parse({first, continuation});
  ASSERT_TRUE(sst.has_value()) << sst.error().message;
  ASSERT_EQ(sst->strings.size(), 1u);
  EXPECT_EQ(sst->strings[0], "abc");
}

TEST(M1SstTest, Utf16StringContinuesAsCompressed) {
  Bytes first = SstHeader(1, 1);
  StringHeader(first, 3, 0x01);
  AppendUtf16(first, u"ab");
  Bytes continuation;
  continuation.push_back(0x00);
  AppendLatin1(continuation, "c");

  auto sst = Parse({first, continuation});
  ASSERT_TRUE(sst.has_value()) << sst.error().message;
  ASSERT_EQ(sst->strings.size(), 1u);
  EXPECT_EQ(sst->strings[0], "abc");
}

TEST(M1SstTest, EncodingFlipsAtEveryContinuation) {
  Bytes first = SstHeader(1, 1);
  StringHeader(first, 4, 0x00);
  AppendLatin1(first, "ab");
  Bytes second;
  second.push_back(0x01);
  AppendUtf16(second, u"c");
  Bytes third;
  third.push_back(0x00);
  AppendLatin1(third, "d");

  auto sst = Parse({first, second, third});
  ASSERT_TRUE(sst.has_value()) << sst.error().message;
  ASSERT_EQ(sst->strings.size(), 1u);
  EXPECT_EQ(sst->strings[0], "abcd");
}

TEST(M1SstTest, SurrogatePairMayStraddleContinuation) {
  Bytes first = SstHeader(1, 1);
  StringHeader(first, 2, 0x01);
  Put16(first, 0xD83D);  // high surrogate of U+1F600
  Bytes continuation;
  continuation.push_back(0x01);
  Put16(continuation, 0xDE00);  // low surrogate

  auto sst = Parse({first, continuation});
  ASSERT_TRUE(sst.has_value()) << sst.error().message;
  ASSERT_EQ(sst->strings.size(), 1u);
  EXPECT_EQ(sst->strings[0], "\xF0\x9F\x98\x80");
}

TEST(M1SstTest, RichStringRunsAreSkipped) {
  // fRichSt (bit 3): cRun = 2, one character, then 8 bytes of FormatRun.
  Bytes payload = SstHeader(1, 1);
  StringHeader(payload, 1, 0x08);
  Put16(payload, 2);
  AppendLatin1(payload, "A");
  for (uint8_t i = 0; i < 8; ++i) {
    payload.push_back(i);
  }

  auto sst = Parse({payload});
  ASSERT_TRUE(sst.has_value()) << sst.error().message;
  ASSERT_EQ(sst->strings.size(), 1u);
  EXPECT_EQ(sst->strings[0], "A");
}

TEST(M1SstTest, RichStringRunsMaySpanContinuationWithoutFlagByte) {
  Bytes first = SstHeader(1, 1);
  StringHeader(first, 1, 0x08);
  Put16(first, 2);
  AppendLatin1(first, "A");
  first.insert(first.end(), {0x01, 0x02, 0x03, 0x04});
  Bytes continuation{0x05, 0x06, 0x07, 0x08};

  auto sst = Parse({first, continuation});
  ASSERT_TRUE(sst.has_value()) << sst.error().message;
  ASSERT_EQ(sst->strings.size(), 1u);
  EXPECT_EQ(sst->strings[0], "A");
}

TEST(M1SstTest, PhoneticExtRstIsSkipped) {
  // fExtSt (bit 2): cbExtRst = 6 bytes after the character.
  Bytes payload = SstHeader(1, 1);
  StringHeader(payload, 1, 0x04);
  Put32(payload, 6);
  AppendLatin1(payload, "A");
  for (uint8_t i = 0; i < 6; ++i) {
    payload.push_back(i);
  }

  auto sst = Parse({payload});
  ASSERT_TRUE(sst.has_value()) << sst.error().message;
  ASSERT_EQ(sst->strings.size(), 1u);
  EXPECT_EQ(sst->strings[0], "A");
}

TEST(M1SstTest, ExtRstMaySpanContinuationWithoutFlagByte) {
  Bytes first = SstHeader(1, 1);
  StringHeader(first, 1, 0x04);
  Put32(first, 6);
  AppendLatin1(first, "A");
  first.insert(first.end(), {0x10, 0x11});
  Bytes continuation{0x12, 0x13, 0x14, 0x15};

  auto sst = Parse({first, continuation});
  ASSERT_TRUE(sst.has_value()) << sst.error().message;
  ASSERT_EQ(sst->strings.size(), 1u);
  EXPECT_EQ(sst->strings[0], "A");
}

TEST(M1SstTest, RichAndPhoneticFieldsTogetherAreSkipped) {
  // flags 0x0C: cRun (2) precedes cbExtRst (4), then rgb, rgRun, ExtRst.
  Bytes payload = SstHeader(1, 1);
  StringHeader(payload, 1, 0x0C);
  Put16(payload, 1);  // cRun
  Put32(payload, 4);  // cbExtRst
  AppendLatin1(payload, "A");
  for (uint8_t i = 0; i < 4; ++i) {
    payload.push_back(i);  // one FormatRun
  }
  for (uint8_t i = 0; i < 4; ++i) {
    payload.push_back(0xF0 + i);  // ExtRst
  }

  auto sst = Parse({payload});
  ASSERT_TRUE(sst.has_value()) << sst.error().message;
  ASSERT_EQ(sst->strings.size(), 1u);
  EXPECT_EQ(sst->strings[0], "A");
}

TEST(M1SstTest, EmptyTableIsValid) {
  Bytes payload = SstHeader(0, 0);
  auto sst = Parse({payload});
  ASSERT_TRUE(sst.has_value()) << sst.error().message;
  EXPECT_EQ(sst->total, 0u);
  EXPECT_TRUE(sst->strings.empty());
}

TEST(M1SstTest, ShortRecordIsError) {
  Bytes payload;
  Put32(payload, 1);
  auto sst = Parse({payload});
  ASSERT_FALSE(sst.has_value());
  EXPECT_NE(sst.error().message.find("too short"), std::string::npos);
}

TEST(M1SstTest, TruncatedStringIsError) {
  Bytes payload = SstHeader(1, 1);
  StringHeader(payload, 4, 0x00);
  AppendLatin1(payload, "ab");  // declares four characters

  auto sst = Parse({payload});
  ASSERT_FALSE(sst.has_value());
  EXPECT_NE(sst.error().message.find("truncated"), std::string::npos);
}

TEST(M1SstTest, HeaderSplitAcrossContinuationIsError) {
  // Non-variable fields must stay in one record ([MS-XLS] §2.5.293), so a
  // continuation cannot begin inside cch/flags.
  Bytes first = SstHeader(1, 1);
  first.push_back(0x05);  // low byte of cch only
  Bytes continuation{0x00, 'A', 'B', 'C', 'D', 'E'};

  auto sst = Parse({first, continuation});
  ASSERT_FALSE(sst.has_value());
  EXPECT_NE(sst.error().message.find("header"), std::string::npos);
}

TEST(M1SstTest, EmptyContinuationIsError) {
  Bytes first = SstHeader(1, 1);
  StringHeader(first, 2, 0x00);
  AppendLatin1(first, "a");
  Bytes continuation;

  auto sst = Parse({first, continuation});
  ASSERT_FALSE(sst.has_value());
  EXPECT_NE(sst.error().message.find("Continue"), std::string::npos);
}

TEST(M1SstTest, Utf16SplitAtOddByteIsError) {
  Bytes first = SstHeader(1, 1);
  StringHeader(first, 2, 0x01);
  Put16(first, u'a');
  Bytes continuation{0x01, 0x00};  // one byte of the second character

  auto sst = Parse({first, continuation});
  ASSERT_FALSE(sst.has_value());
  EXPECT_NE(sst.error().message.find("UTF-16"), std::string::npos);
}

TEST(M1SstTest, NegativeExtRstSizeIsError) {
  Bytes payload = SstHeader(1, 1);
  StringHeader(payload, 0, 0x04);
  Put32(payload, 0xFFFFFFFFu);  // cbExtRst is a signed integer

  auto sst = Parse({payload});
  ASSERT_FALSE(sst.has_value());
  EXPECT_NE(sst.error().message.find("cbExtRst"), std::string::npos);
}

TEST(M1SstTest, UnpairedSurrogateBecomesReplacementCharacter) {
  Bytes payload = SstHeader(1, 1);
  StringHeader(payload, 1, 0x01);
  Put16(payload, 0xD800);

  auto sst = Parse({payload});
  ASSERT_TRUE(sst.has_value()) << sst.error().message;
  ASSERT_EQ(sst->strings.size(), 1u);
  EXPECT_EQ(sst->strings[0], "\xEF\xBF\xBD");
}

}  // namespace
}  // namespace xlscraft::xls
