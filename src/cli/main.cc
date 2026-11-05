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

// Command line front end. The C API is buffer-only; this layer owns path
// handling, diagnostics and exit codes around the same library chain
// (CfbReader -> ParseWorkbook -> Write) that src/api/api.cc assembles.
// Failures travel through std::expected; nothing here throws or catches.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cfb/cfb_reader.h"
#include "model/workbook.h"
#include "xls/workbook_parser.h"
#include "xlsx/writer.h"

namespace xlscraft::cli {
namespace {

using Bytes = std::vector<uint8_t>;

// Exit status contract: 0 success, 1 file or conversion failure, 2 bad usage.
constexpr int kExitOk = 0;
constexpr int kExitFailure = 1;
constexpr int kExitUsage = 2;

constexpr std::string_view kProgram = "xlscraft";

constexpr std::string_view kUsage =
    "usage: xlscraft convert [--password <password>] [-o <output.xlsx>] [-v] "
    "<input.xls> [output.xlsx]\n"
    "       xlscraft inspect [--password <password>] [-v] <input.xls>\n"
    "\n"
    "convert writes <input>.xlsx next to the input file unless an output\n"
    "path is given. inspect prints a workbook summary and writes nothing.\n";

constexpr std::string_view kPasswordOption = "--password=";

void PrintUsage(std::ostream& out) {
  out << kUsage;
}

// One line on stderr, non-zero exit.
int Fail(const std::string& message) {
  std::cerr << kProgram << ": " << message << '\n';
  return kExitFailure;
}

int UsageError(const std::string& message) {
  std::cerr << kProgram << ": " << message << '\n';
  PrintUsage(std::cerr);
  return kExitUsage;
}

struct CommandOptions {
  std::string input;
  std::optional<std::string> output;
  std::optional<std::string> password;
  bool verbose = false;
  bool help = false;
};

// Parses the arguments after the subcommand. `accept_output` is true for
// convert; inspect takes no output path.
std::expected<CommandOptions, std::string> ParseCommandLine(
    int argc, char** argv, bool accept_output) {
  CommandOptions options;
  std::vector<std::string> positional;
  for (int i = 2; i < argc; ++i) {
    const std::string_view arg = argv[i];
    if (arg == "--") {
      for (++i; i < argc; ++i) {
        positional.emplace_back(argv[i]);
      }
      break;
    }
    if (arg == "-h" || arg == "--help") {
      options.help = true;
      return options;
    }
    if (arg == "-v" || arg == "--verbose") {
      options.verbose = true;
      continue;
    }
    if (arg == "--password") {
      if (i + 1 >= argc) {
        return std::unexpected("--password needs a value");
      }
      options.password = std::string(argv[++i]);
      continue;
    }
    if (arg.starts_with(kPasswordOption)) {
      options.password = std::string(arg.substr(kPasswordOption.size()));
      continue;
    }
    if (accept_output && (arg == "-o" || arg == "--output")) {
      if (i + 1 >= argc) {
        return std::unexpected("-o needs a path");
      }
      if (options.output.has_value()) {
        return std::unexpected("more than one output path was given");
      }
      options.output = std::string(argv[++i]);
      continue;
    }
    if (arg.size() > 1 && arg.front() == '-') {
      return std::unexpected("unknown option: " + std::string(arg));
    }
    positional.emplace_back(arg);
  }
  if (options.help) {
    return options;
  }
  if (positional.empty()) {
    return std::unexpected("missing input file");
  }
  const size_t max_positional = accept_output ? 2u : 1u;
  if (positional.size() > max_positional) {
    return std::unexpected("too many arguments");
  }
  options.input = std::move(positional[0]);
  if (positional.size() == 2) {
    if (options.output.has_value()) {
      return std::unexpected("more than one output path was given");
    }
    options.output = std::move(positional[1]);
  }
  return options;
}

std::expected<Bytes, std::string> ReadFile(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return std::unexpected("cannot open input file");
  }
  in.seekg(0, std::ios::end);
  const std::streamoff size = in.tellg();
  if (size < 0) {
    return std::unexpected("cannot read input file");
  }
  in.seekg(0, std::ios::beg);
  Bytes data(static_cast<size_t>(size));
  if (!data.empty() && !in.read(reinterpret_cast<char*>(data.data()),
                                static_cast<std::streamsize>(data.size()))) {
    return std::unexpected("cannot read input file");
  }
  return data;
}

std::expected<void, std::string> WriteFile(const std::filesystem::path& path,
                                           std::span<const uint8_t> data) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) {
    return std::unexpected("cannot open output file: " + path.string());
  }
  out.write(reinterpret_cast<const char*>(data.data()),
            static_cast<std::streamsize>(data.size()));
  out.close();
  if (!out) {
    return std::unexpected("cannot write output file: " + path.string());
  }
  return {};
}

std::filesystem::path DefaultOutput(const std::filesystem::path& input) {
  std::filesystem::path output = input;
  output.replace_extension(".xlsx");
  return output;
}

struct ParsedWorkbook {
  model::Workbook workbook;
  std::vector<std::string> warnings;
};

// CFB container -> Workbook stream -> IR. Sheet warnings are qualified with
// the sheet name so the CLI can print them as they are.
std::expected<ParsedWorkbook, std::string> LoadWorkbook(
    std::span<const uint8_t> bytes,
    const std::optional<std::string>& password) {
  auto reader = cfb::CfbReader::Open(bytes);
  if (!reader) {
    return std::unexpected(reader.error().message);
  }
  auto stream = reader->ReadStream("Workbook");
  if (!stream) {
    return std::unexpected(stream.error().message);
  }
  ParsedWorkbook parsed;
  parsed.warnings = reader->warnings();
  xls::ParseOptions options;
  options.password = password;
  auto workbook = xls::ParseWorkbook(*stream, options);
  if (!workbook) {
    return std::unexpected(workbook.error().message);
  }
  parsed.workbook = std::move(*workbook);
  for (const model::SheetEntry& sheet : parsed.workbook.sheets) {
    for (const std::string& warning : sheet.warnings) {
      parsed.warnings.push_back("sheet \"" + sheet.name + "\": " + warning);
    }
  }
  return parsed;
}

void PrintWarnings(const std::vector<std::string>& warnings) {
  for (const std::string& warning : warnings) {
    std::cerr << kProgram << ": warning: " << warning << '\n';
  }
}

std::string ColumnName(uint32_t column) {
  std::string name;
  for (uint32_t value = column + 1; value > 0; value = (value - 1) / 26) {
    name.insert(name.begin(), static_cast<char>('A' + (value - 1) % 26));
  }
  return name;
}

// Bounding box of the decoded cells. A sheet with no cells has no dimension
// and prints as "empty"; a single cell prints as one reference.
std::string CellRange(const model::SheetEntry& sheet) {
  if (sheet.cells.empty()) {
    return "empty";
  }
  uint32_t min_row = sheet.cells.front().row;
  uint32_t max_row = min_row;
  uint32_t min_col = sheet.cells.front().col;
  uint32_t max_col = min_col;
  for (const model::Cell& cell : sheet.cells) {
    min_row = std::min<uint32_t>(min_row, cell.row);
    max_row = std::max<uint32_t>(max_row, cell.row);
    min_col = std::min<uint32_t>(min_col, cell.col);
    max_col = std::max<uint32_t>(max_col, cell.col);
  }
  const std::string first = ColumnName(min_col) + std::to_string(min_row + 1);
  const std::string last = ColumnName(max_col) + std::to_string(max_row + 1);
  return first == last ? first : first + ":" + last;
}

const char* SheetTypeName(model::SheetType type) {
  switch (type) {
    case model::SheetType::kWorksheet:
      return "worksheet";
    case model::SheetType::kMacroSheet:
      return "macro";
    case model::SheetType::kChart:
      return "chart";
    case model::SheetType::kVbaModule:
      return "vba";
  }
  return "unknown";
}

const char* VisibilityName(model::SheetVisibility visibility) {
  switch (visibility) {
    case model::SheetVisibility::kVisible:
      return "visible";
    case model::SheetVisibility::kHidden:
      return "hidden";
    case model::SheetVisibility::kVeryHidden:
      return "very hidden";
  }
  return "unknown";
}

void PrintSummary(const model::Workbook& workbook, std::string_view path,
                  bool verbose) {
  std::cout << "file: " << path << '\n';
  std::cout << "codepage: " << workbook.codepage;
  if (!workbook.codepage_name.empty()) {
    std::cout << " (" << workbook.codepage_name << ')';
  }
  std::cout << '\n';
  std::cout << "sheets: " << workbook.sheets.size() << '\n';
  size_t cell_count = 0;
  for (const model::SheetEntry& sheet : workbook.sheets) {
    cell_count += sheet.cells.size();
    std::cout << "  " << sheet.name << " (" << SheetTypeName(sheet.type) << ", "
              << VisibilityName(sheet.visibility) << "): " << CellRange(sheet)
              << ", " << sheet.cells.size() << " cells\n";
  }
  std::cout << "cell count: " << cell_count << '\n';
  std::cout << "shared strings: " << workbook.sst.size() << '\n';
  if (verbose) {
    std::cout << "styles: " << workbook.styles.fonts.size() << " fonts, "
              << workbook.styles.xfs.size() << " xfs, "
              << workbook.styles.number_formats.size() << " number formats\n";
    std::cout << "defined names: " << workbook.defined_names.size() << '\n';
    std::cout << "windows: " << workbook.windows.size() << '\n';
  }
}

int RunConvert(int argc, char** argv) {
  auto options = ParseCommandLine(argc, argv, true);
  if (!options) {
    return UsageError(options.error());
  }
  if (options->help) {
    PrintUsage(std::cout);
    return kExitOk;
  }
  auto data = ReadFile(options->input);
  if (!data) {
    return Fail(options->input + ": " + data.error());
  }
  if (data->empty()) {
    return Fail(options->input + ": input file is empty");
  }
  const std::filesystem::path output =
      options->output.has_value() ? std::filesystem::path(*options->output)
                                  : DefaultOutput(options->input);
  if (output.lexically_normal() ==
      std::filesystem::path(options->input).lexically_normal()) {
    return Fail("refusing to overwrite the input file: " + options->input);
  }
  auto parsed = LoadWorkbook(*data, options->password);
  if (!parsed) {
    return Fail(options->input + ": " + parsed.error());
  }
  PrintWarnings(parsed->warnings);
  auto package = xlsx::Write(parsed->workbook);
  if (!package) {
    return Fail(options->input + ": " + package.error().message);
  }
  auto written = WriteFile(output, *package);
  if (!written) {
    return Fail(written.error());
  }
  if (options->verbose) {
    size_t cells = 0;
    for (const model::SheetEntry& sheet : parsed->workbook.sheets) {
      cells += sheet.cells.size();
    }
    std::cout << "converted " << options->input << " -> " << output.string()
              << " (" << parsed->workbook.sheets.size() << " sheets, " << cells
              << " cells, " << package->size() << " bytes)\n";
  }
  return kExitOk;
}

int RunInspect(int argc, char** argv) {
  auto options = ParseCommandLine(argc, argv, false);
  if (!options) {
    return UsageError(options.error());
  }
  if (options->help) {
    PrintUsage(std::cout);
    return kExitOk;
  }
  auto data = ReadFile(options->input);
  if (!data) {
    return Fail(options->input + ": " + data.error());
  }
  if (data->empty()) {
    return Fail(options->input + ": input file is empty");
  }
  auto parsed = LoadWorkbook(*data, options->password);
  if (!parsed) {
    return Fail(options->input + ": " + parsed.error());
  }
  PrintWarnings(parsed->warnings);
  PrintSummary(parsed->workbook, options->input, options->verbose);
  return kExitOk;
}

}  // namespace

int Main(int argc, char** argv) {
  if (argc < 2) {
    return UsageError("missing command");
  }
  const std::string_view command = argv[1];
  if (command == "convert") {
    return RunConvert(argc, argv);
  }
  if (command == "inspect") {
    return RunInspect(argc, argv);
  }
  if (command == "-h" || command == "--help" || command == "help") {
    PrintUsage(std::cout);
    return kExitOk;
  }
  return UsageError("unknown command: " + std::string(command));
}

}  // namespace xlscraft::cli

int main(int argc, char** argv) {
  return xlscraft::cli::Main(argc, argv);
}
