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

// M3 end-to-end gate: build a real CFB .xls with numeric and formula cells on
// sheet 1 and a shared-string cell on sheet 2, run the production conversion
// chain (CfbReader -> ParseWorkbook -> Write), assert the resulting worksheet
// XML, then let LibreOffice render both the source .xls and the converted
// .xlsx to CSV and require identical text.

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <system_error>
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

// Token bytes ([MS-XLS] §2.5.198.25).
constexpr uint8_t kPtgMul = 0x05;
constexpr uint8_t kPtgGt = 0x0D;
constexpr uint8_t kPtgRefV = 0x44;
constexpr uint8_t kPtgAreaV = 0x45;
constexpr uint8_t kPtgFuncVar = 0x22;
constexpr uint8_t kPtgStr = 0x17;
constexpr uint8_t kPtgInt = 0x1E;

// FormulaValue ([MS-XLS] §2.5.133) tagged string cache: type 0x00, fExprO
// 0xFFFF. The STRING record that follows carries the text.
constexpr uint8_t kStringValueType = 0x00;

// RgceLoc ([MS-XLS] §2.5.19.4) with both relative bits set.
Bytes RelativeRef(uint8_t token, uint16_t row, uint16_t col) {
  Bytes out = {token};
  xls::test::Put16(out, row);
  xls::test::Put16(out, static_cast<uint16_t>(col | 0xC000));
  return out;
}

Bytes IntToken(int16_t value) {
  Bytes out = {kPtgInt};
  xls::test::Put16(out, static_cast<uint16_t>(value));
  return out;
}

// ptgStr with a compressed (one byte per character) literal.
Bytes StrToken(std::string_view text) {
  Bytes out = {kPtgStr};
  out.push_back(static_cast<uint8_t>(text.size()));
  out.push_back(0x00);
  out.insert(out.end(), text.begin(), text.end());
  return out;
}

// FORMULA ([MS-XLS] §2.4.127) with a numeric FormulaValue; grbit carries no
// cache type. The caller supplies the RPN tokens.
Bytes FormulaRecord(uint16_t row, uint16_t col, double cached,
                    const Bytes& rgce) {
  Bytes payload;
  xls::test::Put16(payload, row);
  xls::test::Put16(payload, col);
  xls::test::Put16(payload, 0);  // ixfe
  uint64_t bits = 0;
  std::memcpy(&bits, &cached, sizeof(bits));
  xls::test::Put64(payload, bits);
  xls::test::Put16(payload, 0);  // grbit: flags only
  xls::test::Put32(payload, 0);  // chn
  xls::test::Put16(payload, static_cast<uint16_t>(rgce.size()));
  payload.insert(payload.end(), rgce.begin(), rgce.end());
  return payload;
}

// FORMULA with a tagged string FormulaValue ([MS-XLS] §2.5.133).
Bytes StringFormulaRecord(uint16_t row, uint16_t col, const Bytes& rgce) {
  Bytes payload;
  xls::test::Put16(payload, row);
  xls::test::Put16(payload, col);
  xls::test::Put16(payload, 0);  // ixfe
  payload.insert(payload.end(),
                 {kStringValueType, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF});
  xls::test::Put16(payload, 0);  // grbit: flags only
  xls::test::Put32(payload, 0);  // chn
  xls::test::Put16(payload, static_cast<uint16_t>(rgce.size()));
  payload.insert(payload.end(), rgce.begin(), rgce.end());
  return payload;
}

// STRING ([MS-XLS] §2.4.207): cached text for a string-result FORMULA.
Bytes StringRecord(std::string_view text) {
  Bytes payload;
  xls::test::Put16(payload, static_cast<uint16_t>(text.size()));
  payload.push_back(0x00);  // fHighByte = 0
  payload.insert(payload.end(), text.begin(), text.end());
  return payload;
}

// =SUM(A1:A2): ptgAreaV over rows 0..1 then ptgFuncVar(1, SUM). RgceArea
// stores both rows first, then both columns ([MS-XLS] §2.5.198.105).
Bytes SumFormula() {
  return Bytes{kPtgAreaV,   0x00, 0x00, 0x01, 0x00,  // rowFirst=0, rowLast=1
               0x00,        0xC0, 0x00, 0xC0,   // columnFirst=0, columnLast=0
               kPtgFuncVar, 0x01, 0x04, 0x00};  // SUM(area)
}

// =A1*2.
Bytes MultiplyFormula() {
  Bytes rgce = RelativeRef(kPtgRefV, 0, 0);
  const Bytes two = IntToken(2);
  rgce.insert(rgce.end(), two.begin(), two.end());
  rgce.push_back(kPtgMul);
  return rgce;
}

// =IF(A1>0,"yes","no").
Bytes IfFormula() {
  Bytes rgce = RelativeRef(kPtgRefV, 0, 0);
  const Bytes zero = IntToken(0);
  rgce.insert(rgce.end(), zero.begin(), zero.end());
  rgce.push_back(kPtgGt);
  const Bytes yes = StrToken("yes");
  const Bytes no = StrToken("no");
  rgce.insert(rgce.end(), yes.begin(), yes.end());
  rgce.insert(rgce.end(), no.begin(), no.end());
  rgce.push_back(kPtgFuncVar);
  rgce.push_back(0x03);       // cparams
  xls::test::Put16(rgce, 1);  // iftab IF
  return rgce;
}

// DIMENSIONS ([MS-XLS] §2.4.93): the used range, in 4-byte row fields for
// BIFF8. Real producers emit it right after the sheet BOF.
Bytes DimensionsRecord(uint32_t rows, uint16_t cols) {
  Bytes payload;
  xls::test::Put32(payload, 0);     // rwMic
  xls::test::Put32(payload, rows);  // rwMac
  xls::test::Put16(payload, 0);     // colMic
  xls::test::Put16(payload, cols);  // colMac
  return payload;
}

struct BuiltWorkbook {
  Bytes container;  // the .xls file bytes
  Bytes package;    // the converted .xlsx file bytes
  model::Workbook workbook;
};

std::expected<BuiltWorkbook, std::string> BuildAndConvert() {
  Bytes sheet1;
  xls::test::Rec(sheet1, xls::kRecBof, xls::test::SheetBof());
  xls::test::Rec(sheet1, xls::kRecDimensions, DimensionsRecord(3, 2));
  xls::test::Rec(sheet1, xls::kRecNumber, xls::test::NumberCell(0, 0, 0, 1.0));
  xls::test::Rec(sheet1, xls::kRecNumber, xls::test::NumberCell(1, 0, 0, 2.0));
  xls::test::Rec(sheet1, xls::kRecFormula,
                 FormulaRecord(2, 0, 3.0, SumFormula()));
  xls::test::Rec(sheet1, xls::kRecFormula,
                 FormulaRecord(0, 1, 2.0, MultiplyFormula()));
  xls::test::Rec(sheet1, xls::kRecFormula,
                 StringFormulaRecord(1, 1, IfFormula()));
  xls::test::Rec(sheet1, xls::kRecString, StringRecord("yes"));
  xls::test::Rec(sheet1, xls::kRecEof, Bytes{});

  Bytes sheet2;
  xls::test::Rec(sheet2, xls::kRecBof, xls::test::SheetBof());
  xls::test::Rec(sheet2, xls::kRecDimensions, DimensionsRecord(1, 1));
  xls::test::Rec(sheet2, xls::kRecLabelSst, xls::test::LabelSst(0, 0, 0, 0));
  xls::test::Rec(sheet2, xls::kRecEof, Bytes{});

  const Bytes stream = xls::test::BuildWorkbook(
      {{"Sheet1", 0x0000, sheet1}, {"Data", 0x0000, sheet2}},
      xls::test::Sst({"hello"}), Bytes{});
  cfb::test::CfbBuilder builder;
  builder.AddStream("Workbook", stream);
  BuiltWorkbook built;
  built.container = builder.Build();

  auto reader = cfb::CfbReader::Open(built.container);
  if (!reader) {
    return std::unexpected(reader.error().message);
  }
  auto workbook_stream = reader->ReadStream("Workbook");
  if (!workbook_stream) {
    return std::unexpected(workbook_stream.error().message);
  }
  auto workbook = xls::ParseWorkbook(*workbook_stream);
  if (!workbook) {
    return std::unexpected(workbook.error().message);
  }
  auto package = Write(*workbook);
  if (!package) {
    return std::unexpected(package.error().message);
  }
  built.package = std::move(*package);
  built.workbook = std::move(*workbook);
  return built;
}

TEST(M3EndToEndTest, ConvertsFormulasIntoTheIr) {
  auto built = BuildAndConvert();
  ASSERT_TRUE(built.has_value()) << built.error();
  ASSERT_EQ(built->workbook.sheets.size(), 2u);
  const model::SheetEntry& sheet = built->workbook.sheets[0];

  const auto find = [&sheet](uint16_t row,
                             uint16_t col) -> const model::FormulaText* {
    for (const model::Cell& cell : sheet.cells) {
      if (cell.row == row && cell.col == col) {
        return std::get_if<model::FormulaText>(&cell.value);
      }
    }
    return nullptr;
  };
  const model::FormulaText* sum = find(2, 0);
  ASSERT_NE(sum, nullptr);
  EXPECT_EQ(sum->text, "SUM(A1:A2)");
  EXPECT_DOUBLE_EQ(sum->number_value, 3.0);

  const model::FormulaText* product = find(0, 1);
  ASSERT_NE(product, nullptr);
  // FormulaToText parenthesizes every binary operator so the RPN tree can be
  // flattened without relying on Excel's precedence rules.
  EXPECT_EQ(product->text, "(A1*2)");
  EXPECT_DOUBLE_EQ(product->number_value, 2.0);

  const model::FormulaText* conditional = find(1, 1);
  ASSERT_NE(conditional, nullptr);
  EXPECT_EQ(conditional->text, "IF((A1>0),\"yes\",\"no\")");
  EXPECT_EQ(conditional->result_kind, model::FormulaText::ResultKind::kString);
  EXPECT_EQ(conditional->string_value, "yes");
  EXPECT_TRUE(sheet.warnings.empty());
}

TEST(M3EndToEndTest, WritesFormulaElementsAndCachedValues) {
  auto built = BuildAndConvert();
  ASSERT_TRUE(built.has_value()) << built.error();
  const std::string sheet = Part(built->package, "xl/worksheets/sheet1.xml");
  ASSERT_FALSE(sheet.empty());
  EXPECT_NE(sheet.find("<c r=\"A3\"><f>SUM(A1:A2)</f><v>3</v></c>"),
            std::string::npos)
      << sheet;
  EXPECT_NE(sheet.find("<c r=\"B1\"><f>(A1*2)</f><v>2</v></c>"),
            std::string::npos)
      << sheet;
  // The '>' in the comparison is XML-escaped by pugixml's text writer.
  EXPECT_NE(sheet.find("<c r=\"B2\" t=\"str\"><f>IF((A1&gt;0),\"yes\",\"no\")"
                       "</f><v>yes</v></c>"),
            std::string::npos)
      << sheet;
}

TEST(M3EndToEndTest, WritesSecondSheetSharedString) {
  auto built = BuildAndConvert();
  ASSERT_TRUE(built.has_value()) << built.error();
  const std::string sheet2 = Part(built->package, "xl/worksheets/sheet2.xml");
  ASSERT_FALSE(sheet2.empty());
  EXPECT_NE(sheet2.find("<c r=\"A1\" t=\"s\"><v>0</v></c>"), std::string::npos)
      << sheet2;
  const std::string workbook = Part(built->package, "xl/workbook.xml");
  EXPECT_NE(
      workbook.find("<sheet name=\"Sheet1\" sheetId=\"1\" r:id=\"rId1\"/>"),
      std::string::npos)
      << workbook;
  EXPECT_NE(workbook.find("<sheet name=\"Data\" sheetId=\"2\" r:id=\"rId2\"/>"),
            std::string::npos)
      << workbook;
}

std::string ReadText(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

void WriteText(const std::filesystem::path& path, const Bytes& bytes) {
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
}

void NormalizeNewlines(std::string* text) {
  text->erase(std::remove(text->begin(), text->end(), '\r'), text->end());
}

TEST(M3EndToEndTest, LibreOfficeCsvMatchesTheSourceWorkbook) {
#if defined(_WIN32)
  GTEST_SKIP() << "LibreOffice CSV gate is exercised on POSIX hosts";
#else
  const auto stamp =
      std::chrono::steady_clock::now().time_since_epoch().count();
  std::random_device random;
  const std::filesystem::path dir = std::filesystem::temp_directory_path() /
                                    ("xlscraft_e2e_" + std::to_string(stamp) +
                                     "_" + std::to_string(random()));
  std::error_code error;
  ASSERT_TRUE(std::filesystem::create_directories(dir, error))
      << error.message();
  const auto cleanup = [&dir, &error] {
    std::filesystem::remove_all(dir, error);
  };

  // This box ships LibreOffice Writer/Math but not Calc: soffice accepts the
  // command and still fails to load even a plain CSV. Probe with a CSV and
  // skip instead of pinning the gate to an installed package list.
  const std::filesystem::path probe_dir = dir / "probe";
  const std::filesystem::path probe_out = dir / "probe_out";
  ASSERT_TRUE(std::filesystem::create_directories(probe_dir, error));
  ASSERT_TRUE(std::filesystem::create_directories(probe_out, error));
  const std::filesystem::path probe = probe_dir / "probe.csv";
  WriteText(probe, Bytes{'a', ',', 'b', '\n', '1', ',', '2', '\n'});
  const std::filesystem::path probe_profile = dir / "probe_profile";
  const std::string probe_command =
      "soffice --headless --norestore "
      "-env:UserInstallation=file://" +
      probe_profile.string() + " --convert-to csv --outdir \"" +
      probe_out.string() + "\" \"" + probe.string() + "\" >/dev/null 2>&1";
  const int probe_status = std::system(probe_command.c_str());
  (void)probe_status;  // the output file is the real capability signal
  if (!std::filesystem::exists(probe_out / "probe.csv")) {
    cleanup();
    GTEST_SKIP() << "LibreOffice Calc is not installed";
  }

  auto built = BuildAndConvert();
  ASSERT_TRUE(built.has_value());
  const std::filesystem::path source = dir / "test.xls";
  const std::filesystem::path converted = dir / "out.xlsx";
  const std::filesystem::path profile = dir / "profile";
  WriteText(source, built->container);
  WriteText(converted, built->package);

  const std::string command =
      "soffice --headless --norestore "
      "-env:UserInstallation=file://" +
      profile.string() + " --convert-to csv --outdir \"" + dir.string() +
      "\" \"" + source.string() + "\" \"" + converted.string() +
      "\" >/dev/null 2>&1";
  ASSERT_EQ(std::system(command.c_str()), 0) << "soffice conversion failed";

  std::string source_csv = ReadText(dir / "test.csv");
  std::string csv = ReadText(dir / "out.csv");
  ASSERT_FALSE(source_csv.empty()) << "LibreOffice produced no source CSV";
  ASSERT_FALSE(csv.empty()) << "LibreOffice produced no converted CSV";
  NormalizeNewlines(&source_csv);
  NormalizeNewlines(&csv);
  // A1=1, B1=A1*2, A2=2, B2=IF(A1>0,"yes","no"), A3=SUM(A1:A2).
  EXPECT_EQ(source_csv, "1,2\n2,yes\n3,\n");
  EXPECT_EQ(csv, source_csv);
  // Keep the artifacts when requested so the report can quote the CSVs.
  if (::testing::Test::HasFailure() ||
      std::getenv("XLSCRAFT_KEEP_E2E") != nullptr) {
    return;
  }
  cleanup();
#endif
}

}  // namespace
}  // namespace xlscraft::xlsx
