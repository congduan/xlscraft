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

// M7 batch 3: drives the built CLI as a subprocess, the way a user would.
// Inputs are synthetic CFB/BIFF8 images from the shared test helpers; the
// resulting .xlsx is read back with the library's zip helper.

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "tests/cfb_test_util.h"
#include "tests/xls_test_util.h"
#include "tests/xlsx_test_util.h"
#include "xls/record_codes.h"

#ifndef XLSCRAFT_CLI_BIN
#error "XLSCRAFT_CLI_BIN must name the built CLI binary"
#endif

namespace xlscraft::cli {
namespace {

using Bytes = std::vector<uint8_t>;

// Password and synthetic encrypted stream of the public msoffcrypto-tool
// fixture; the same bytes drive M7ApiTest and M6EncryptionTest.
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

Bytes XlsContainer(const Bytes& workbook_stream) {
  cfb::test::CfbBuilder builder;
  builder.AddStream("Workbook", workbook_stream);
  return builder.Build();
}

// One worksheet, Data!A1 = 42.
Bytes PlainXls() {
  Bytes sheet;
  xls::test::Rec(sheet, xls::kRecBof, xls::test::SheetBof());
  xls::test::Rec(sheet, xls::kRecNumber, xls::test::NumberCell(0, 0, 0, 42.0));
  xls::test::Rec(sheet, xls::kRecEof, Bytes{});
  return XlsContainer(xls::test::BuildWorkbook({{"Data", 0x0000, sheet}}));
}

// Data!A1 and Data!B3 plus Notes!A5: 2 sheets, 3 decoded cells.
Bytes SummaryXls() {
  Bytes data;
  xls::test::Rec(data, xls::kRecBof, xls::test::SheetBof());
  xls::test::Rec(data, xls::kRecNumber, xls::test::NumberCell(0, 0, 0, 1.0));
  xls::test::Rec(data, xls::kRecLabel, xls::test::LabelCell(2, 1, 0, "note"));
  xls::test::Rec(data, xls::kRecEof, Bytes{});

  Bytes notes;
  xls::test::Rec(notes, xls::kRecBof, xls::test::SheetBof());
  xls::test::Rec(notes, xls::kRecNumber, xls::test::NumberCell(4, 0, 0, 2.0));
  xls::test::Rec(notes, xls::kRecEof, Bytes{});

  return XlsContainer(xls::test::BuildWorkbook(
      {{"Data", 0x0000, data}, {"Notes", 0x0000, notes}}));
}

Bytes EncryptedXls() {
  return XlsContainer(FromHex(kGoldenEncryptedHex));
}

std::string ProcessId() {
#ifdef _WIN32
  return std::to_string(static_cast<long>(::_getpid()));
#else
  return std::to_string(static_cast<long>(::getpid()));
#endif
}

std::string UniqueTag() {
  const auto now = std::chrono::steady_clock::now().time_since_epoch();
  return ProcessId() + "_" +
         std::to_string(
             std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
}

// Quotes one argument for the platform shell used by std::system.
std::string Quote(std::string_view value) {
#ifdef _WIN32
  return std::string("\"") + std::string(value) + "\"";
#else
  std::string quoted = "'";
  for (const char c : value) {
    if (c == '\'') {
      quoted += "'\\''";
    } else {
      quoted += c;
    }
  }
  quoted += '\'';
  return quoted;
#endif
}

int DecodeExit(int status) {
#ifdef _WIN32
  return status;
#else
  if (status == -1 || !WIFEXITED(status)) {
    return -1;
  }
  return WEXITSTATUS(status);
#endif
}

std::string ReadText(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

Bytes ReadBytes(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  return Bytes(std::istreambuf_iterator<char>(in),
               std::istreambuf_iterator<char>());
}

class M7CliTest : public ::testing::Test {
 protected:
  struct ProcessResult {
    int exit_code = -1;
    std::string out;
    std::string err;
  };

  void SetUp() override {
    std::error_code error;
    const std::filesystem::path root =
        std::filesystem::temp_directory_path(error);
    ASSERT_FALSE(error) << error.message();
    dir_ = root / ("xlscraft_cli_test_" + UniqueTag());
    ASSERT_TRUE(std::filesystem::create_directories(dir_, error))
        << error.message();
  }

  void TearDown() override {
    std::error_code error;
    std::filesystem::remove_all(dir_, error);
  }

  ProcessResult Run(const std::vector<std::string>& args) {
    ++run_count_;
    const std::string stem = "run_" + std::to_string(run_count_);
    const std::filesystem::path out_path = dir_ / (stem + ".out");
    const std::filesystem::path err_path = dir_ / (stem + ".err");
    const std::string binary = std::filesystem::path(XLSCRAFT_CLI_BIN).string();
    std::string command = Quote(binary);
    for (const std::string& arg : args) {
      command += ' ';
      command += Quote(arg);
    }
    command +=
        " >" + Quote(out_path.string()) + " 2>" + Quote(err_path.string());
    const int status = std::system(command.c_str());
    ProcessResult result;
    result.exit_code = DecodeExit(status);
    result.out = ReadText(out_path);
    result.err = ReadText(err_path);
    return result;
  }

  bool WriteInput(const std::filesystem::path& path, const Bytes& bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(out);
  }

  std::filesystem::path dir_;
  int run_count_ = 0;
};

TEST_F(M7CliTest, ConvertWritesDefaultOutputNextToInput) {
  const std::filesystem::path input = dir_ / "plain.xls";
  ASSERT_TRUE(WriteInput(input, PlainXls()));

  const ProcessResult result = Run({"convert", input.string()});

  EXPECT_EQ(result.exit_code, 0) << result.err;
  EXPECT_TRUE(result.out.empty());
  EXPECT_TRUE(result.err.empty());
  const std::filesystem::path output = dir_ / "plain.xlsx";
  ASSERT_TRUE(std::filesystem::exists(output));

  const Bytes package = ReadBytes(output);
  const std::string sheet =
      xlsx::test::Part(package, "xl/worksheets/sheet1.xml");
  ASSERT_FALSE(sheet.empty());
  EXPECT_NE(sheet.find("<c r=\"A1\"><v>42</v></c>"), std::string::npos)
      << sheet;
}

TEST_F(M7CliTest, ConvertHonoursDashO) {
  const std::filesystem::path input = dir_ / "plain.xls";
  const std::filesystem::path output = dir_ / "explicit.xlsx";
  ASSERT_TRUE(WriteInput(input, PlainXls()));

  const ProcessResult result =
      Run({"convert", "-o", output.string(), input.string()});

  EXPECT_EQ(result.exit_code, 0) << result.err;
  EXPECT_TRUE(result.out.empty());
  EXPECT_TRUE(result.err.empty());
  ASSERT_TRUE(std::filesystem::exists(output));
  EXPECT_FALSE(std::filesystem::exists(dir_ / "plain.xlsx"));
}

TEST_F(M7CliTest, ConvertDecryptsWithPasswordAndPositionalOutput) {
  const std::filesystem::path input = dir_ / "encrypted.xls";
  const std::filesystem::path output = dir_ / "encrypted.xlsx";
  ASSERT_TRUE(WriteInput(input, EncryptedXls()));

  const ProcessResult result = Run(
      {"convert", "--password", kPassword, input.string(), output.string()});

  EXPECT_EQ(result.exit_code, 0) << result.err;
  EXPECT_TRUE(result.err.empty());
  ASSERT_TRUE(std::filesystem::exists(output));
  const std::string sheet =
      xlsx::test::Part(ReadBytes(output), "xl/worksheets/sheet1.xml");
  EXPECT_NE(sheet.find("<v>42</v>"), std::string::npos) << sheet;
}

TEST_F(M7CliTest, ConvertRejectsWrongPassword) {
  const std::filesystem::path input = dir_ / "encrypted.xls";
  const std::filesystem::path output = dir_ / "encrypted.xlsx";
  ASSERT_TRUE(WriteInput(input, EncryptedXls()));

  const ProcessResult result =
      Run({"convert", "--password", "wrong", input.string(), output.string()});

  EXPECT_EQ(result.exit_code, 1);
  EXPECT_TRUE(result.out.empty());
  EXPECT_NE(result.err.find("workbook password is incorrect"),
            std::string::npos)
      << result.err;
  EXPECT_FALSE(std::filesystem::exists(output));
}

TEST_F(M7CliTest, ConvertRejectsMissingPassword) {
  const std::filesystem::path input = dir_ / "encrypted.xls";
  const std::filesystem::path output = dir_ / "encrypted.xlsx";
  ASSERT_TRUE(WriteInput(input, EncryptedXls()));

  const ProcessResult result =
      Run({"convert", input.string(), output.string()});

  EXPECT_EQ(result.exit_code, 1);
  EXPECT_NE(result.err.find("a password is required"), std::string::npos)
      << result.err;
  EXPECT_FALSE(std::filesystem::exists(output));
}

TEST_F(M7CliTest, InspectPrintsSheetSummary) {
  const std::filesystem::path input = dir_ / "summary.xls";
  ASSERT_TRUE(WriteInput(input, SummaryXls()));

  const ProcessResult result = Run({"inspect", input.string()});

  EXPECT_EQ(result.exit_code, 0) << result.err;
  EXPECT_TRUE(result.err.empty());
  EXPECT_NE(result.out.find("sheets: 2"), std::string::npos) << result.out;
  EXPECT_NE(result.out.find("Data (worksheet, visible): A1:B3, 2 cells"),
            std::string::npos)
      << result.out;
  EXPECT_NE(result.out.find("Notes (worksheet, visible): A5, 1 cells"),
            std::string::npos)
      << result.out;
  EXPECT_NE(result.out.find("cell count: 3"), std::string::npos) << result.out;
  EXPECT_NE(result.out.find("shared strings: 0"), std::string::npos)
      << result.out;
}

TEST_F(M7CliTest, MissingFileFails) {
  const ProcessResult result =
      Run({"convert", (dir_ / "missing.xls").string()});

  EXPECT_EQ(result.exit_code, 1);
  EXPECT_TRUE(result.out.empty());
  EXPECT_NE(result.err.find("cannot open input file"), std::string::npos)
      << result.err;
}

TEST_F(M7CliTest, NonCompoundFileFails) {
  const std::filesystem::path input = dir_ / "garbage.xls";
  ASSERT_TRUE(WriteInput(
      input, Bytes{'n', 'o', 't', ' ', 'a', 'n', ' ', 'x', 'l', 's'}));

  const ProcessResult result = Run({"convert", input.string()});

  EXPECT_EQ(result.exit_code, 1);
  EXPECT_TRUE(result.out.empty());
  EXPECT_NE(result.err.find("invalid CFB signature"), std::string::npos)
      << result.err;
  EXPECT_FALSE(std::filesystem::exists(dir_ / "garbage.xlsx"));
}

TEST_F(M7CliTest, MissingCommandIsUsageError) {
  const ProcessResult result = Run({});

  EXPECT_EQ(result.exit_code, 2);
  EXPECT_TRUE(result.out.empty());
  EXPECT_NE(result.err.find("usage: xlscraft convert"), std::string::npos)
      << result.err;
}

}  // namespace
}  // namespace xlscraft::cli
