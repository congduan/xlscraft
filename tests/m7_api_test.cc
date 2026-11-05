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

// M7 batch 1: drives the public C API from its C surface only. Inputs are
// synthetic CFB/BIFF8 images assembled by the test helpers; the encrypted
// golden stream is the same synthetic fixture used by m6_encryption_test.cc.

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "api/api.h"
#include "tests/cfb_test_util.h"
#include "tests/xls_test_util.h"
#include "tests/xlsx_test_util.h"
#include "xls/record_codes.h"

namespace xlscraft::api {
namespace {

using Bytes = std::vector<uint8_t>;

// Password and FILEPASS payload of the public msoffcrypto-tool fixture, copied
// from m6_encryption_test.cc (synthetic stream, public parameters only).
constexpr char kPassword[] = "Password1234_";

constexpr std::string_view kGoldenEncryptedHex =
    "0908100000060500bb0dcd0700000000000000002f00c8000100040002000c0000007e00"
    "00000c000000000000000168000004800000800000000100000000000000000000004d00"
    "6900630072006f0073006f0066007400200045006e00680061006e006300650064002000"
    "430072007900700074006f0067007200610070006800690063002000500072006f007600"
    "69006400650072002000760031002e003000000010000000ff6b27f7b025eb08a8aca2c4"
    "477cc064b948eea818830e56ce56a60c822e7cb31400000055bb40447d2bae6b938d9ff5"
    "4366053628abc43585000900090100003c7a63868feb0014004e62738cc209ec87352467"
    "6806b648ef854df86d0a0000000908100000061000bb0dcd07000000000000000003020e"
    "00dc6c53118e9059530b99145d92d80a000000";

Bytes FromHex(std::string_view hex) {
  Bytes out;
  out.reserve(hex.size() / 2);
  for (size_t i = 0; i + 1 < hex.size(); i += 2) {
    out.push_back(static_cast<uint8_t>(
        std::stoul(std::string(hex.substr(i, 2)), nullptr, 16)));
  }
  return out;
}

// Wraps a Workbook stream in a CFB container, as a real .xls file would be.
Bytes XlsContainer(const Bytes& workbook_stream) {
  cfb::test::CfbBuilder builder;
  builder.AddStream("Workbook", workbook_stream);
  return builder.Build();
}

// One worksheet with A1 = 42.
Bytes PlainWorkbookStream() {
  Bytes sheet;
  xls::test::Rec(sheet, xls::kRecBof, xls::test::SheetBof());
  xls::test::Rec(sheet, xls::kRecNumber, xls::test::NumberCell(0, 0, 0, 42.0));
  xls::test::Rec(sheet, xls::kRecEof, Bytes{});
  return xls::test::BuildWorkbook({{"Sheet1", 0x0000, sheet}});
}

Bytes PlainXls() {
  return XlsContainer(PlainWorkbookStream());
}

// An encrypted workbook (RC4 CryptoAPI, password kPassword).
Bytes EncryptedXls() {
  return XlsContainer(FromHex(kGoldenEncryptedHex));
}

struct Result {
  xlscraft_status status = XLSCRAFT_ERROR_INTERNAL;
  Bytes package;
  std::string error;
  // Raw out-parameters as returned by the API, before any copying. Used to
  // assert the documented error contract (*out_data == nullptr,
  // *out_size == 0); the pointer is only compared against nullptr, never
  // dereferenced after xlscraft_free().
  bool out_was_null = true;
  size_t raw_out_size = 0;
};

// Calls the API through its C surface and copies the output before freeing it.
Result Convert(const Bytes& input, const xlscraft_options* options,
               size_t err_cap = 256) {
  std::vector<char> err(err_cap, 'x');
  uint8_t* out = nullptr;
  size_t out_size = 0;
  const xlscraft_status status = static_cast<xlscraft_status>(
      xlscraft_convert(input.data(), input.size(), options, &out, &out_size,
                       err_cap == 0 ? nullptr : err.data(), err_cap));
  Result result;
  result.status = status;
  result.out_was_null = (out == nullptr);
  result.raw_out_size = out_size;
  if (out != nullptr) {
    result.package.assign(out, out + out_size);
    xlscraft_free(out);
  }
  if (err_cap > 0) {
    result.error.assign(err.data(), std::strlen(err.data()));
  }
  return result;
}

TEST(M7ApiTest, ConvertsPlainWorkbookToXlsxBytes) {
  const Result result = Convert(PlainXls(), nullptr);
  ASSERT_EQ(result.status, XLSCRAFT_OK) << result.error;
  ASSERT_GE(result.package.size(), 2u);
  EXPECT_EQ(result.package[0], 'P');
  EXPECT_EQ(result.package[1], 'K');
  EXPECT_TRUE(result.error.empty());

  const std::string sheet =
      xlsx::test::Part(result.package, "xl/worksheets/sheet1.xml");
  ASSERT_FALSE(sheet.empty());
  EXPECT_NE(sheet.find("<c r=\"A1\"><v>42</v></c>"), std::string::npos)
      << sheet;
}

TEST(M7ApiTest, EmptyOptionsBehaveLikeNoOptions) {
  const xlscraft_options options = {};
  const Result result = Convert(PlainXls(), &options);
  ASSERT_EQ(result.status, XLSCRAFT_OK) << result.error;
  EXPECT_EQ(result.package[0], 'P');
}

TEST(M7ApiTest, PasswordReachesDecryption) {
  xlscraft_options options = {};
  options.password = kPassword;
  const Result result = Convert(EncryptedXls(), &options);
  ASSERT_EQ(result.status, XLSCRAFT_OK) << result.error;
  ASSERT_GE(result.package.size(), 2u);
  EXPECT_EQ(result.package[0], 'P');
  EXPECT_EQ(result.package[1], 'K');
  const std::string sheet =
      xlsx::test::Part(result.package, "xl/worksheets/sheet1.xml");
  EXPECT_NE(sheet.find("<v>42</v>"), std::string::npos) << sheet;
}

TEST(M7ApiTest, WrongPasswordIsParseError) {
  xlscraft_options options = {};
  options.password = "not-the-password";
  const Result result = Convert(EncryptedXls(), &options);
  EXPECT_EQ(result.status, XLSCRAFT_ERROR_PARSE);
  EXPECT_NE(result.error.find("workbook password is incorrect"),
            std::string::npos)
      << result.error;
  EXPECT_TRUE(result.out_was_null);
  EXPECT_EQ(result.raw_out_size, 0u);
}

TEST(M7ApiTest, MissingPasswordIsParseError) {
  const Result result = Convert(EncryptedXls(), nullptr);
  EXPECT_EQ(result.status, XLSCRAFT_ERROR_PARSE);
  EXPECT_NE(result.error.find("a password is required"), std::string::npos)
      << result.error;
  EXPECT_TRUE(result.out_was_null);
  EXPECT_EQ(result.raw_out_size, 0u);
}

TEST(M7ApiTest, EmptyPasswordIsSuppliedNotAbsent) {
  // A non-NULL pointer to "" is a supplied empty password, so the failure is
  // "incorrect password" rather than "a password is required".
  xlscraft_options options = {};
  options.password = "";
  const Result result = Convert(EncryptedXls(), &options);
  EXPECT_EQ(result.status, XLSCRAFT_ERROR_PARSE);
  EXPECT_NE(result.error.find("workbook password is incorrect"),
            std::string::npos)
      << result.error;
}

TEST(M7ApiTest, RejectsNonCompoundFileAsInvalidInput) {
  const Bytes garbage = {'n', 'o', 't', ' ', 'a', 'n', ' ', 'x', 'l', 's'};
  const Result result = Convert(garbage, nullptr);
  EXPECT_EQ(result.status, XLSCRAFT_ERROR_INVALID_INPUT);
  EXPECT_FALSE(result.error.empty());
  EXPECT_TRUE(result.out_was_null);
  EXPECT_EQ(result.raw_out_size, 0u);
}

TEST(M7ApiTest, RejectsContainerWithoutWorkbookStream) {
  cfb::test::CfbBuilder builder;
  builder.AddStream("Data", Bytes{1, 2, 3, 4});
  const Bytes input = builder.Build();
  const Result result = Convert(input, nullptr);
  EXPECT_EQ(result.status, XLSCRAFT_ERROR_INVALID_INPUT);
  EXPECT_NE(result.error.find("stream not found"), std::string::npos)
      << result.error;
}

TEST(M7ApiTest, CorruptWorkbookStreamIsParseError) {
  const Result result = Convert(XlsContainer(Bytes(64, 0xCC)), nullptr);
  EXPECT_EQ(result.status, XLSCRAFT_ERROR_PARSE);
  EXPECT_FALSE(result.error.empty());
  EXPECT_TRUE(result.out_was_null);
  EXPECT_EQ(result.raw_out_size, 0u);
}

TEST(M7ApiTest, ChartOnlyWorkbookIsWriteError) {
  // dt 0x02 in the BoundSheet8 high byte marks a chart sheet. It parses into
  // the sheet table but has no worksheet the writer can emit.
  const Bytes stream = xls::test::BuildWorkbook({{"Chart", 0x0200, Bytes{}}});
  const Result result = Convert(XlsContainer(stream), nullptr);
  EXPECT_EQ(result.status, XLSCRAFT_ERROR_WRITE);
  EXPECT_NE(result.error.find("no worksheet"), std::string::npos)
      << result.error;
}

TEST(M7ApiTest, RejectsNullArguments) {
  const Bytes input = PlainXls();
  uint8_t* out = reinterpret_cast<uint8_t*>(1);
  size_t out_size = 99;
  char err[64] = {};

  EXPECT_EQ(
      xlscraft_convert(nullptr, 0, nullptr, &out, &out_size, err, sizeof(err)),
      XLSCRAFT_ERROR_INVALID_INPUT);
  EXPECT_EQ(out, nullptr);
  EXPECT_EQ(out_size, 0u);
  EXPECT_NE(err[0], '\0');

  out = reinterpret_cast<uint8_t*>(1);
  out_size = 99;
  EXPECT_EQ(xlscraft_convert(input.data(), input.size(), nullptr, nullptr,
                             &out_size, err, sizeof(err)),
            XLSCRAFT_ERROR_INVALID_INPUT);
  EXPECT_EQ(out_size, 0u);

  out = reinterpret_cast<uint8_t*>(1);
  EXPECT_EQ(xlscraft_convert(input.data(), input.size(), nullptr, &out, nullptr,
                             err, sizeof(err)),
            XLSCRAFT_ERROR_INVALID_INPUT);
  EXPECT_EQ(out, nullptr);

  out = reinterpret_cast<uint8_t*>(1);
  out_size = 99;
  EXPECT_EQ(xlscraft_convert(input.data(), 0, nullptr, &out, &out_size, err,
                             sizeof(err)),
            XLSCRAFT_ERROR_INVALID_INPUT);
  EXPECT_EQ(out, nullptr);
  EXPECT_EQ(out_size, 0u);
}

TEST(M7ApiTest, DiagnosticBufferIsOptionalAndTruncated) {
  const Bytes input = PlainXls();
  uint8_t* out = nullptr;
  size_t out_size = 0;
  EXPECT_EQ(xlscraft_convert(input.data(), input.size(), nullptr, &out,
                             &out_size, nullptr, 0),
            XLSCRAFT_OK);
  ASSERT_NE(out, nullptr);
  xlscraft_free(out);

  // Garbage in, 8-byte buffer out: the message is clipped to 7 characters
  // plus the terminating NUL.
  const Bytes garbage = {0x00, 0x01, 0x02};
  std::vector<char> err(8, 'x');
  out = nullptr;
  out_size = 0;
  EXPECT_EQ(xlscraft_convert(garbage.data(), garbage.size(), nullptr, &out,
                             &out_size, err.data(), err.size()),
            XLSCRAFT_ERROR_INVALID_INPUT);
  EXPECT_EQ(err[7], '\0');
  EXPECT_GT(std::strlen(err.data()), 0u);
  EXPECT_LT(std::strlen(err.data()), 8u);
}

TEST(M7ApiTest, FreeAcceptsNull) {
  xlscraft_free(nullptr);
}

}  // namespace
}  // namespace xlscraft::api
