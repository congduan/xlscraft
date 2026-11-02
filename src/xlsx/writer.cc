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

#include "xlsx/writer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "miniz.h"
#include "pugixml.hpp"

namespace xlscraft::xlsx {
namespace {

constexpr std::string_view kSpreadsheetmlNamespace =
    "http://schemas.openxmlformats.org/spreadsheetml/2006/main";
constexpr std::string_view kRelationshipsNamespace =
    "http://schemas.openxmlformats.org/package/2006/relationships";
// The r: prefix on r:id uses the officeDocument relationship namespace, not
// the package one used inside .rels parts.
constexpr std::string_view kDocumentRelationshipsNamespace =
    "http://schemas.openxmlformats.org/officeDocument/2006/relationships";
constexpr std::string_view kContentTypesNamespace =
    "http://schemas.openxmlformats.org/package/2006/content-types";
constexpr std::string_view kOfficeDocumentRel =
    "http://schemas.openxmlformats.org/officeDocument/2006/relationships/"
    "officeDocument";
constexpr std::string_view kWorksheetRel =
    "http://schemas.openxmlformats.org/officeDocument/2006/relationships/"
    "worksheet";
constexpr std::string_view kSharedStringsRel =
    "http://schemas.openxmlformats.org/officeDocument/2006/relationships/"
    "sharedStrings";

constexpr std::string_view kWorkbookContentType =
    "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+"
    "xml";
constexpr std::string_view kWorksheetContentType =
    "application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml";
constexpr std::string_view kSharedStringsContentType =
    "application/vnd.openxmlformats-officedocument.spreadsheetml."
    "sharedStrings+xml";
constexpr std::string_view kRelationshipsContentType =
    "application/vnd.openxmlformats-package.relationships+xml";

// Every entry carries the same timestamp so repeated runs produce identical
// archive metadata. miniz derives the DOS date through localtime, so archive
// bytes still vary with the host time zone; the golden gate compares parts,
// not whole archives (docs/DESIGN.md §8).
constexpr MZ_TIME_T kZipTimestamp = 315532800;  // 1980-01-01T00:00:00Z

struct Part {
  std::string name;
  std::string data;
};

// XML 1.0 only allows #x9 | #xA | #xD | [#x20-#x7E] plus valid Unicode
// excluding surrogates and U+FFFE/U+FFFF. Replace every character a hostile
// SST or sheet name could smuggle in (C0/C1 controls, DEL, non-characters)
// with U+FFFD so the package stays parseable. Operates on validated UTF-8;
// invalid bytes are replaced too.
std::string XmlSafe(std::string_view text) {
  auto append_replacement = [](std::string& out) {
    out.append("\xEF\xBF\xBD");
  };
  std::string out;
  out.reserve(text.size());
  size_t i = 0;
  while (i < text.size()) {
    const auto byte = static_cast<unsigned char>(text[i]);
    if (byte < 0x80) {
      if (byte < 0x20 && byte != '\t' && byte != '\n' && byte != '\r') {
        append_replacement(out);
      } else if (byte == 0x7F) {
        append_replacement(out);
      } else {
        out.push_back(static_cast<char>(byte));
      }
      ++i;
      continue;
    }
    // Decode one UTF-8 sequence; malformed bytes become U+FFFD.
    size_t len = 0;
    uint32_t cp = 0;
    if (byte >= 0xC2 && byte <= 0xDF) {
      len = 2;
      cp = byte & 0x1F;
    } else if (byte >= 0xE0 && byte <= 0xEF) {
      len = 3;
      cp = byte & 0x0F;
    } else if (byte >= 0xF0 && byte <= 0xF4) {
      len = 4;
      cp = byte & 0x07;
    }
    // Number of bytes consumed for a malformed sequence: the whole
    // sequence length when it parses as a sequence, otherwise the single
    // leading byte.
    size_t step = 1;
    for (size_t k = 1; len != 0 && k < len && i + k < text.size(); ++k) {
      const auto cont = static_cast<unsigned char>(text[i + k]);
      if ((cont & 0xC0) != 0x80) {
        break;
      }
      cp = (cp << 6) | (cont & 0x3F);
      step = k + 1;
    }
    if (len == 0 || step < len) {
      append_replacement(out);
      i += step;
      continue;
    }
    // Enforce shortest form and the Unicode scalar range: overlong
    // sequences (e.g. E0 80 80) and anything above U+10FFFF (e.g.
    // F4 90 80 80) are malformed UTF-8, not characters.
    static constexpr uint32_t kMinCpByLen[4] = {0, 0x80, 0x800, 0x10000};
    if (cp < kMinCpByLen[len - 1] || cp > 0x10FFFF) {
      append_replacement(out);
      i += len;
      continue;
    }
    // Reject surrogates, C1 controls, and the non-characters
    // U+FFFE/U+FFFF.
    if ((cp >= 0xD800 && cp <= 0xDFFF) || (cp >= 0x80 && cp <= 0x9F) ||
        cp == 0xFFFE || cp == 0xFFFF) {
      append_replacement(out);
    } else {
      out.append(text.substr(i, len));
    }
    i += len;
  }
  return out;
}

bool StartsOrEndsWithWhitespace(std::string_view text) {
  if (text.empty()) {
    return false;
  }
  const auto is_space = [](char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
  };
  return is_space(text.front()) || is_space(text.back());
}

void Attr(pugi::xml_node node, const char* name, std::string_view value) {
  node.append_attribute(name).set_value(value.data(), value.size());
}

// pugixml is built without the STL string overloads, so collect output through
// its writer interface.
struct StringWriter : pugi::xml_writer {
  std::string out;

  void write(const void* data, size_t size) override {
    out.append(static_cast<const char*>(data), size);
  }
};

std::string Serialize(pugi::xml_document& document) {
  // Write the canonical OOXML declaration instead of pugixml's minimal
  // `<?xml version="1.0"?>`.
  pugi::xml_node declaration = document.prepend_child(pugi::node_declaration);
  declaration.append_attribute("version").set_value("1.0");
  declaration.append_attribute("encoding").set_value("UTF-8");
  declaration.append_attribute("standalone").set_value("yes");
  StringWriter writer;
  document.save(writer, "", pugi::format_raw, pugi::encoding_utf8);
  return std::move(writer.out);
}

// Excel column label for a zero-based column: 0 -> A, 25 -> Z, 26 -> AA.
std::string ColumnName(uint16_t col) {
  std::string name;
  uint32_t value = col;
  for (;;) {
    name.insert(name.begin(), static_cast<char>('A' + value % 26));
    if (value < 26) {
      return name;
    }
    value = value / 26 - 1;
  }
}

std::string CellReference(const model::Cell& cell) {
  return ColumnName(cell.col) + std::to_string(cell.row + 1);
}

// SpreadsheetML stores a number as text inside <v>. std::format's default
// floating-point format is the shortest decimal that round-trips, which is
// what Excel itself writes. Zero is normalized so -0 never reaches the file.
std::expected<std::string, Error> FormatNumber(double value) {
  if (!std::isfinite(value)) {
    return std::unexpected(Error{"cell number is not finite"});
  }
  if (value == 0.0) {
    return std::string("0");
  }
  return std::format("{}", value);
}

// BErr ([MS-XLS] §2.5.198.2) to the ST_CellType error literal.
std::expected<std::string_view, Error> ErrorText(uint8_t code) {
  switch (code) {
    case 0x00:
      return "#NULL!";
    case 0x07:
      return "#DIV/0!";
    case 0x0F:
      return "#VALUE!";
    case 0x17:
      return "#REF!";
    case 0x1D:
      return "#NAME?";
    case 0x24:
      return "#NUM!";
    case 0x2A:
      return "#N/A";
    case 0x2B:
      return "#GETTING_DATA";
    default:
      return std::unexpected(Error{"unknown BOOLERR error code"});
  }
}

struct CellOutput {
  const char* type;  // ST_CellType; nullptr leaves t off (numeric default)
  std::string text;  // <v> content
};

// Renders one cell value; Blank produces nullopt and is not written at all.
std::expected<std::optional<CellOutput>, Error> RenderCellValue(
    const model::Cell& cell, const model::Workbook& workbook) {
  if (const auto* text = std::get_if<model::Text>(&cell.value)) {
    if (text->sst_index >= workbook.sst.size()) {
      return std::unexpected(Error{"cell shared-string index is out of range"});
    }
    return CellOutput{"s", std::to_string(text->sst_index)};
  }
  if (const auto* number = std::get_if<model::Number>(&cell.value)) {
    auto formatted = FormatNumber(number->value);
    if (!formatted) {
      return std::unexpected(std::move(formatted.error()));
    }
    return CellOutput{nullptr, std::move(*formatted)};
  }
  if (const auto* boolean = std::get_if<model::Bool>(&cell.value)) {
    return CellOutput{"b", boolean->value ? "1" : "0"};
  }
  if (const auto* error = std::get_if<model::ErrorValue>(&cell.value)) {
    auto text = ErrorText(error->code);
    if (!text) {
      return std::unexpected(std::move(text.error()));
    }
    return CellOutput{"e", std::string(*text)};
  }
  return std::nullopt;  // model::Blank
}

std::vector<const model::SheetEntry*> WritableSheets(
    const model::Workbook& workbook) {
  std::vector<const model::SheetEntry*> sheets;
  for (const model::SheetEntry& sheet : workbook.sheets) {
    if (model::IsWritable(sheet.type)) {
      sheets.push_back(&sheet);
    }
  }
  return sheets;
}

std::string ContentTypesXml(size_t sheet_count) {
  pugi::xml_document document;
  pugi::xml_node root = document.append_child("Types");
  Attr(root, "xmlns", kContentTypesNamespace);

  pugi::xml_node rels = root.append_child("Default");
  Attr(rels, "Extension", "rels");
  Attr(rels, "ContentType", kRelationshipsContentType);

  pugi::xml_node xml = root.append_child("Default");
  Attr(xml, "Extension", "xml");
  Attr(xml, "ContentType", "application/xml");

  pugi::xml_node workbook = root.append_child("Override");
  Attr(workbook, "PartName", "/xl/workbook.xml");
  Attr(workbook, "ContentType", kWorkbookContentType);

  for (size_t i = 1; i <= sheet_count; ++i) {
    pugi::xml_node sheet = root.append_child("Override");
    Attr(sheet, "PartName",
         "/xl/worksheets/sheet" + std::to_string(i) + ".xml");
    Attr(sheet, "ContentType", kWorksheetContentType);
  }

  pugi::xml_node strings = root.append_child("Override");
  Attr(strings, "PartName", "/xl/sharedStrings.xml");
  Attr(strings, "ContentType", kSharedStringsContentType);
  return Serialize(document);
}

std::string RootRelsXml() {
  pugi::xml_document document;
  pugi::xml_node root = document.append_child("Relationships");
  Attr(root, "xmlns", kRelationshipsNamespace);
  pugi::xml_node rel = root.append_child("Relationship");
  Attr(rel, "Id", "rId1");
  Attr(rel, "Type", kOfficeDocumentRel);
  Attr(rel, "Target", "xl/workbook.xml");
  return Serialize(document);
}

std::string WorkbookXml(const std::vector<const model::SheetEntry*>& sheets) {
  pugi::xml_document document;
  pugi::xml_node root = document.append_child("workbook");
  Attr(root, "xmlns", kSpreadsheetmlNamespace);
  Attr(root, "xmlns:r", kDocumentRelationshipsNamespace);
  pugi::xml_node entries = root.append_child("sheets");
  for (size_t i = 0; i < sheets.size(); ++i) {
    const model::SheetEntry& sheet = *sheets[i];
    pugi::xml_node node = entries.append_child("sheet");
    Attr(node, "name", XmlSafe(sheet.name));
    Attr(node, "sheetId", std::to_string(i + 1));
    switch (sheet.visibility) {
      case model::SheetVisibility::kVisible:
        break;
      case model::SheetVisibility::kHidden:
        Attr(node, "state", "hidden");
        break;
      case model::SheetVisibility::kVeryHidden:
        Attr(node, "state", "veryHidden");
        break;
    }
    Attr(node, "r:id", "rId" + std::to_string(i + 1));
  }
  return Serialize(document);
}

std::string WorkbookRelsXml(size_t sheet_count) {
  pugi::xml_document document;
  pugi::xml_node root = document.append_child("Relationships");
  Attr(root, "xmlns", kRelationshipsNamespace);
  for (size_t i = 1; i <= sheet_count; ++i) {
    pugi::xml_node rel = root.append_child("Relationship");
    Attr(rel, "Id", "rId" + std::to_string(i));
    Attr(rel, "Type", kWorksheetRel);
    Attr(rel, "Target", "worksheets/sheet" + std::to_string(i) + ".xml");
  }
  pugi::xml_node strings = root.append_child("Relationship");
  Attr(strings, "Id", "rId" + std::to_string(sheet_count + 1));
  Attr(strings, "Type", kSharedStringsRel);
  Attr(strings, "Target", "sharedStrings.xml");
  return Serialize(document);
}

std::string SharedStringsXml(const model::Workbook& workbook) {
  pugi::xml_document document;
  pugi::xml_node root = document.append_child("sst");
  Attr(root, "xmlns", kSpreadsheetmlNamespace);
  const size_t unique = workbook.sst.size();
  const uint32_t count =
      std::max<uint32_t>(workbook.sst_total, static_cast<uint32_t>(unique));
  Attr(root, "count", std::to_string(count));
  Attr(root, "uniqueCount", std::to_string(unique));
  for (const std::string& text : workbook.sst) {
    pugi::xml_node item = root.append_child("si");
    pugi::xml_node node = item.append_child("t");
    if (StartsOrEndsWithWhitespace(text)) {
      Attr(node, "xml:space", "preserve");
    }
    const std::string safe = XmlSafe(text);
    node.text().set(safe.c_str());
  }
  return Serialize(document);
}

std::expected<std::string, Error> WorksheetXml(const model::Workbook& workbook,
                                               const model::SheetEntry& sheet) {
  std::vector<const model::Cell*> cells;
  cells.reserve(sheet.cells.size());
  for (const model::Cell& cell : sheet.cells) {
    cells.push_back(&cell);
  }
  std::stable_sort(cells.begin(), cells.end(),
                   [](const model::Cell* a, const model::Cell* b) {
                     if (a->row != b->row) {
                       return a->row < b->row;
                     }
                     return a->col < b->col;
                   });

  pugi::xml_document document;
  pugi::xml_node root = document.append_child("worksheet");
  Attr(root, "xmlns", kSpreadsheetmlNamespace);
  pugi::xml_node data = root.append_child("sheetData");
  pugi::xml_node row;
  uint32_t current_row = 0;
  bool has_row = false;
  for (size_t i = 0; i < cells.size(); ++i) {
    const model::Cell& cell = *cells[i];
    // A malformed substream can repeat a cell; the last record wins, as it
    // does in Excel. stable_sort keeps record order for equal coordinates.
    if (i + 1 < cells.size() && cells[i + 1]->row == cell.row &&
        cells[i + 1]->col == cell.col) {
      continue;
    }
    auto rendered = RenderCellValue(cell, workbook);
    if (!rendered) {
      return std::unexpected(std::move(rendered.error()));
    }
    if (!*rendered) {
      continue;  // Blank: no element at all.
    }
    if (!has_row || cell.row != current_row) {
      row = data.append_child("row");
      Attr(row, "r", std::to_string(cell.row + 1));
      current_row = cell.row;
      has_row = true;
    }
    pugi::xml_node node = row.append_child("c");
    Attr(node, "r", CellReference(cell));
    if ((*rendered)->type != nullptr) {
      Attr(node, "t", (*rendered)->type);
    }
    pugi::xml_node value = node.append_child("v");
    value.text().set((*rendered)->text.c_str());
  }
  return Serialize(document);
}

std::expected<std::vector<uint8_t>, Error> PackParts(
    const std::vector<Part>& parts) {
  mz_zip_archive archive = {};
  if (!mz_zip_writer_init_heap(&archive, 0, 0)) {
    return std::unexpected(Error{"ZIP init failed"});
  }
  bool ok = true;
  MZ_TIME_T timestamp = kZipTimestamp;
  for (const Part& part : parts) {
    if (!ok) {
      break;
    }
    ok = mz_zip_writer_add_mem_ex_v2(&archive, part.name.c_str(),
                                     part.data.data(), part.data.size(),
                                     nullptr, 0, MZ_DEFAULT_LEVEL, 0, 0,
                                     &timestamp, nullptr, 0, nullptr, 0) != 0;
  }
  void* data = nullptr;
  size_t size = 0;
  if (ok) {
    ok = mz_zip_writer_finalize_heap_archive(&archive, &data, &size) != 0;
  }
  mz_zip_writer_end(&archive);
  if (!ok) {
    if (data != nullptr) {
      mz_free(data);
    }
    return std::unexpected(Error{"ZIP write failed"});
  }
  const auto* bytes = static_cast<uint8_t*>(data);
  std::vector<uint8_t> out(bytes, bytes + size);
  mz_free(data);
  return out;
}

}  // namespace

std::expected<std::vector<uint8_t>, Error> Write(
    const model::Workbook& workbook) {
  const std::vector<const model::SheetEntry*> sheets = WritableSheets(workbook);
  if (sheets.empty()) {
    return std::unexpected(Error{"workbook has no worksheet to write"});
  }

  std::vector<Part> parts;
  parts.push_back({"[Content_Types].xml", ContentTypesXml(sheets.size())});
  parts.push_back({"_rels/.rels", RootRelsXml()});
  parts.push_back({"xl/workbook.xml", WorkbookXml(sheets)});
  parts.push_back(
      {"xl/_rels/workbook.xml.rels", WorkbookRelsXml(sheets.size())});
  for (size_t i = 0; i < sheets.size(); ++i) {
    auto xml = WorksheetXml(workbook, *sheets[i]);
    if (!xml) {
      return std::unexpected(std::move(xml.error()));
    }
    parts.push_back({"xl/worksheets/sheet" + std::to_string(i + 1) + ".xml",
                     std::move(*xml)});
  }
  parts.push_back({"xl/sharedStrings.xml", SharedStringsXml(workbook)});
  return PackParts(parts);
}

}  // namespace xlscraft::xlsx
