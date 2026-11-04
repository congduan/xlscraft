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

// Corpus gate driver:
//   corpus_convert convert <input.xls> -o <output.xlsx>
//
// The corpus smoke test needs the production conversion chain
// (CfbReader -> ParseWorkbook -> Write) before the user-facing CLI lands in
// M7. This driver stays in tests/ and adds no product code: it only wires the
// existing library entry points together and prints a machine-readable status
// line per file. The argument shape matches the planned `xlscraft convert`
// command so the script can switch binaries without changes.
//
// Exit codes are the classification input for tests/corpus_smoke.py:
//   0  converted; any sheet warnings are printed as "WARN <text>"
//   1  rejected cleanly; reason printed as "REJECT <text>"
//   2  usage or local I/O failure (not a property of the input document)

#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "cfb/cfb_reader.h"
#include "model/workbook.h"
#include "xls/workbook_parser.h"
#include "xlsx/writer.h"

namespace {

constexpr int kExitConverted = 0;
constexpr int kExitRejected = 1;
constexpr int kExitUsage = 2;

std::expected<std::vector<uint8_t>, std::string> ReadFile(
    const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return std::unexpected("cannot open input: " + path.string());
  }
  return std::vector<uint8_t>(std::istreambuf_iterator<char>(in),
                              std::istreambuf_iterator<char>());
}

void PrintWarnings(const xlscraft::model::Workbook& workbook) {
  for (const xlscraft::model::SheetEntry& sheet : workbook.sheets) {
    for (const std::string& warning : sheet.warnings) {
      std::cout << "WARN " << sheet.name << ": " << warning << '\n';
    }
  }
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 5 || std::string_view(argv[1]) != "convert" ||
      std::string_view(argv[3]) != "-o") {
    std::cerr << "usage: corpus_convert convert <input.xls> -o <output.xlsx>\n";
    return kExitUsage;
  }
  const std::filesystem::path input = argv[2];
  const std::filesystem::path output = argv[4];

  auto bytes = ReadFile(input);
  if (!bytes) {
    std::cerr << "REJECT " << bytes.error() << '\n';
    return kExitUsage;
  }

  auto reader = xlscraft::cfb::CfbReader::Open(*bytes);
  if (!reader) {
    std::cout << "REJECT cfb: " << reader.error().message << '\n';
    return kExitRejected;
  }

  // BIFF8 stores the globals stream as "Workbook"; BIFF5/7 used "Book" and is
  // out of scope, so a missing Workbook stream is a clean rejection.
  auto stream = reader->ReadStream("Workbook");
  if (!stream) {
    std::cout << "REJECT cfb: " << stream.error().message << '\n';
    return kExitRejected;
  }

  auto workbook = xlscraft::xls::ParseWorkbook(*stream);
  if (!workbook) {
    std::cout << "REJECT xls: " << workbook.error().message << '\n';
    return kExitRejected;
  }

  auto package = xlscraft::xlsx::Write(*workbook);
  if (!package) {
    std::cout << "REJECT xlsx: " << package.error().message << '\n';
    return kExitRejected;
  }

  std::ofstream out(output, std::ios::binary);
  if (!out) {
    std::cerr << "REJECT cannot write output: " << output.string() << '\n';
    return kExitUsage;
  }
  out.write(reinterpret_cast<const char*>(package->data()),
            static_cast<std::streamsize>(package->size()));
  if (!out) {
    std::cerr << "REJECT cannot write output: " << output.string() << '\n';
    return kExitUsage;
  }

  PrintWarnings(*workbook);
  return kExitConverted;
}
