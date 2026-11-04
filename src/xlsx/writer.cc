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
#include <compare>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "miniz.h"
#include "pugixml.hpp"

#include "model/number_format.h"

namespace xlscraft::xlsx {
namespace {

// SpreadsheetML outline cap on <row outlineLevel>/<col outlineLevel>
// (ECMA-376 §18.3.1.13 / §18.3.1.61).
constexpr uint32_t kMaxOutlineLevelXml = 7;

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
constexpr std::string_view kStylesRel =
    "http://schemas.openxmlformats.org/officeDocument/2006/relationships/"
    "styles";

constexpr std::string_view kWorkbookContentType =
    "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+"
    "xml";
constexpr std::string_view kWorksheetContentType =
    "application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml";
constexpr std::string_view kSharedStringsContentType =
    "application/vnd.openxmlformats-officedocument.spreadsheetml."
    "sharedStrings+xml";
constexpr std::string_view kStylesContentType =
    "application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml";
constexpr std::string_view kRelationshipsContentType =
    "application/vnd.openxmlformats-package.relationships+xml";

// Every entry carries the same timestamp so repeated runs produce identical
// archive metadata. miniz derives the DOS date through localtime, so archive
// bytes still vary with the host time zone; the golden gate compares parts,
// not whole archives (docs/DESIGN.md §8).
constexpr MZ_TIME_T kZipTimestamp = 315532800;  // 1980-01-01T00:00:00Z

// BIFF8 ColInfo carries no font metrics, and a fresh workbook's Normal font
// is Calibri 11 with a maximum digit width of 7 px. That MDW matters only
// when recomputing widths from character counts, which the converter never
// does (coldx already includes the 5-pixel cell padding, see KNOWN-
// SIMPLIFICATIONS.md). M4 can derive MDW from the Normal font if ever needed.
constexpr int kColumnWidthDecimals = 8;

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

// ECMA-376 §18.3.1.54 mergeCell/@ref: first corner ":" last corner, both in
// A1 notation. Ref8 endpoints are inclusive, so no +1 is applied to the last
// row or column.
std::string MergeReference(const model::MergeRange& merge) {
  return ColumnName(merge.col_first) + std::to_string(merge.row_first + 1) +
         ":" + ColumnName(merge.col_last) + std::to_string(merge.row_last + 1);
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
  // ST_CellType; nullptr leaves t off (numeric default). It must be
  // initialized: a formula with a numeric cache only fills `text`.
  const char* type = nullptr;
  std::string text;            // <v> content or the inline string text
  bool inline_string = false;  // write <is><t> instead of <v>
  std::string formula;         // non-empty writes <f> before the value child
};

// Renders one cell value; Blank produces nullopt. The caller decides whether
// an empty value is a formatting placeholder that still needs an element.
std::expected<std::optional<CellOutput>, Error> RenderCellValue(
    const model::Cell& cell, const model::Workbook& workbook) {
  if (const auto* text = std::get_if<model::Text>(&cell.value)) {
    if (text->sst_index >= workbook.sst.size()) {
      return std::unexpected(Error{"cell shared-string index is out of range"});
    }
    return CellOutput{"s", std::to_string(text->sst_index), false, ""};
  }
  if (const auto* inline_text = std::get_if<model::InlineText>(&cell.value)) {
    return CellOutput{"inlineStr", inline_text->text, true, ""};
  }
  if (const auto* number = std::get_if<model::Number>(&cell.value)) {
    if (!std::isfinite(number->value)) {
      // BIFF8 can carry NaN/Inf, SpreadsheetML cannot. Degrade rather than
      // failing the whole package.
      return CellOutput{"e", std::string(*ErrorText(0x24)), false, ""};
    }
    auto formatted = FormatNumber(number->value);
    if (!formatted) {
      return std::unexpected(std::move(formatted.error()));
    }
    return CellOutput{nullptr, std::move(*formatted), false, ""};
  }
  if (const auto* boolean = std::get_if<model::Bool>(&cell.value)) {
    return CellOutput{"b", boolean->value ? "1" : "0", false, ""};
  }
  if (const auto* error = std::get_if<model::ErrorValue>(&cell.value)) {
    auto text = ErrorText(error->code);
    if (!text) {
      return std::unexpected(std::move(text.error()));
    }
    return CellOutput{"e", std::string(*text), false, ""};
  }
  if (const auto* formula = std::get_if<model::FormulaText>(&cell.value)) {
    // SpreadsheetML keeps the formula in <f> and the last calculated result
    // in <v> (ECMA-376 §18.3.1.40). A formula whose expression could not be
    // rendered writes only the cached value (see KNOWN-SIMPLIFICATIONS).
    CellOutput out;
    out.formula = formula->text;
    switch (formula->result_kind) {
      case model::FormulaText::ResultKind::kNumber: {
        if (!std::isfinite(formula->number_value)) {
          out.type = "e";
          out.text = std::string(*ErrorText(0x24));
          break;
        }
        auto formatted = FormatNumber(formula->number_value);
        if (!formatted) {
          return std::unexpected(std::move(formatted.error()));
        }
        out.text = std::move(*formatted);
        break;
      }
      case model::FormulaText::ResultKind::kString:
        // A string cache needs a STRING record that the parser does not
        // associate yet; the formula is written without <v> (logged).
        if (!formula->string_value.empty()) {
          out.text = formula->string_value;
          out.type = "str";
        }
        break;
      case model::FormulaText::ResultKind::kBool:
        out.type = "b";
        out.text = formula->bool_value ? "1" : "0";
        break;
      case model::FormulaText::ResultKind::kError: {
        auto text = ErrorText(formula->error_code);
        if (!text) {
          return std::unexpected(std::move(text.error()));
        }
        out.type = "e";
        out.text = std::string(*text);
        break;
      }
      case model::FormulaText::ResultKind::kEmpty:
        break;  // no cached value
    }
    return out;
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

// A styles part is needed as soon as any style record was collected. A
// workbook with no style data keeps the M1/M2 batch1 package shape: no
// styles.xml, no relationships and no `s` attributes.
bool HasStyles(const model::Workbook& workbook) {
  return !workbook.styles.xfs.empty() || !workbook.styles.fonts.empty() ||
         !workbook.styles.number_formats.empty() ||
         !workbook.styles.named_styles.empty() || !workbook.palette.empty();
}

// Rejects style references that cannot be expressed in the output tables.
// The parser applies the same rules to a binary stream; repeating them here
// covers workbooks assembled directly as the IR.
std::expected<void, Error> ValidateStyles(const model::Workbook& workbook) {
  const model::Styles& styles = workbook.styles;
  for (const model::Xf& xf : styles.xfs) {
    if (styles.fonts.empty() ? xf.font_index != 0
                             : xf.font_index >= styles.fonts.size()) {
      return std::unexpected(Error{"XF font index is out of range"});
    }
  }
  if (!styles.xfs.empty()) {
    for (const model::SheetEntry& sheet : workbook.sheets) {
      for (const model::Cell& cell : sheet.cells) {
        if (cell.xf_index >= styles.xfs.size()) {
          return std::unexpected(Error{"cell XF index is out of range"});
        }
      }
    }
  }
  return {};
}

// Rejects merge ranges whose endpoints are inverted; such a range would
// render as "B2:A1", which no SpreadsheetML consumer accepts. The parser
// already enforces [MS-XLS] §2.5.208 ordering, so this only guards an IR
// assembled directly.
std::expected<void, Error> ValidateMerges(const model::Workbook& workbook) {
  for (const model::SheetEntry& sheet : workbook.sheets) {
    for (const model::MergeRange& merge : sheet.merges) {
      if (merge.row_first > merge.row_last ||
          merge.col_first > merge.col_last) {
        return std::unexpected(Error{"merge range is inverted"});
      }
    }
  }
  return {};
}

// dyHeight is in twips ([MS-XLS] §2.4.146); SpreadsheetML <sz> is points.
std::string FormatPoints(uint16_t twips) {
  return std::format("{}", static_cast<double>(twips) / 20.0);
}

// Margin and calculation values are stored as doubles; the shortest
// round-trip text is what Excel itself writes.
std::string FormatDecimal(double value) {
  return std::format("{}", value);
}

// PaneType ([MS-XLS] §2.5.190): 0 bottomRight, 1 topRight, 2 bottomLeft,
// 3 topLeft. ST_Pane uses the same names in camel case.
std::string_view PaneName(uint8_t active_pane) {
  switch (active_pane) {
    case 1:
      return "topRight";
    case 2:
      return "bottomLeft";
    case 3:
      return "topLeft";
    default:
      return "bottomRight";
  }
}

// coldx is in 1/256th of a character width ([MS-XLS] §2.4.53). That width
// already includes the 5-pixel cell padding: it is computed in Excel as
// visible_chars * MDW + 5 pixels, stored, and SpreadsheetML <width> carries
// the same value expressed in character units. The padding must therefore not
// be added again on conversion.
std::string FormatColumnWidth(uint16_t width_256) {
  const double chars = static_cast<double>(width_256) / 256.0;
  return std::format("{:.{}f}", chars, kColumnWidthDecimals);
}

// <sheetViews> from WINDOW2/Pane/Scl ([MS-XLS] §2.4.346, §2.4.189, §2.4.247).
// The element appears only when the stream carried view information, so a
// workbook without those records keeps the M1 package shape.
void AppendSheetViews(pugi::xml_node root, const model::SheetProps& props) {
  if (!props.window2_seen && !props.zoom.has_value() &&
      !props.freeze_panes.has_value()) {
    return;
  }
  pugi::xml_node views = root.append_child("sheetViews");
  pugi::xml_node view = views.append_child("sheetView");
  Attr(view, "workbookViewId", "0");
  if (!props.show_gridlines) {
    Attr(view, "showGridLines", "0");
  }
  if (!props.show_rowcol) {
    Attr(view, "showRowColHeaders", "0");
  }
  if (props.zoom.has_value()) {
    Attr(view, "zoomScale", std::to_string(*props.zoom));
  }
  if (!props.freeze_panes.has_value()) {
    return;
  }
  const model::FreezePanes& pane = *props.freeze_panes;
  pugi::xml_node node = view.append_child("pane");
  if (pane.x != 0) {
    Attr(node, "xSplit", std::to_string(pane.x));
  }
  if (pane.y != 0) {
    Attr(node, "ySplit", std::to_string(pane.y));
  }
  Attr(node, "topLeftCell",
       ColumnName(pane.left_col) + std::to_string(pane.top_row + 1));
  Attr(node, "activePane", PaneName(pane.active_pane));
  if (props.frozen) {
    // fFrozenNoSplit = 1 is Excel's normal freeze (no split bars).
    Attr(node, "state", props.frozen_no_split ? "frozen" : "frozenSplit");
  } else {
    Attr(node, "state", "split");
  }
}

// <rowBreaks>/<colBreaks> from HorizontalPageBreaks/VerticalPageBreaks
// ([MS-XLS] §2.4.142, §2.4.343). `id`/`min`/`max` map one-to-one.
void AppendBreaks(pugi::xml_node root, const char* element,
                  const std::vector<model::PageBreak>& breaks) {
  pugi::xml_node node = root.append_child(element);
  const std::string count = std::to_string(breaks.size());
  Attr(node, "count", count);
  Attr(node, "manualBreakCount", count);
  for (const model::PageBreak& brk : breaks) {
    pugi::xml_node child = node.append_child("brk");
    Attr(child, "id", std::to_string(brk.id));
    Attr(child, "max", std::to_string(brk.max));
    Attr(child, "min", std::to_string(brk.min));
    Attr(child, "man", "1");
  }
}

// <pageMargins>, <pageSetup>, <headerFooter> and the break lists, in the
// ECMA-376 §18.3.1 element sequence. Each element is emitted only for a
// record that was present.
void AppendPageLayout(pugi::xml_node root, const model::SheetProps& props) {
  const model::PageMargins& margins = props.margins;
  if (margins.left_set || margins.right_set || margins.top_set ||
      margins.bottom_set || margins.header_set || margins.footer_set) {
    pugi::xml_node node = root.append_child("pageMargins");
    if (margins.left_set) {
      Attr(node, "left", FormatDecimal(margins.left));
    }
    if (margins.right_set) {
      Attr(node, "right", FormatDecimal(margins.right));
    }
    if (margins.top_set) {
      Attr(node, "top", FormatDecimal(margins.top));
    }
    if (margins.bottom_set) {
      Attr(node, "bottom", FormatDecimal(margins.bottom));
    }
    if (margins.header_set) {
      Attr(node, "header", FormatDecimal(margins.header));
    }
    if (margins.footer_set) {
      Attr(node, "footer", FormatDecimal(margins.footer));
    }
  }

  if (props.page_setup.has_value()) {
    const model::PageSetup& setup = *props.page_setup;
    const bool has_orientation =
        setup.orientation != model::PageSetup::Orientation::kDefault;
    if (setup.paper_size_set || setup.scale_set || has_orientation) {
      pugi::xml_node node = root.append_child("pageSetup");
      if (setup.paper_size_set) {
        Attr(node, "paperSize", std::to_string(setup.paper_size));
      }
      if (setup.scale_set) {
        Attr(node, "scale", std::to_string(setup.scale));
      }
      if (has_orientation) {
        Attr(node, "orientation",
             setup.orientation == model::PageSetup::Orientation::kPortrait
                 ? "portrait"
                 : "landscape");
      }
    }
  }

  const model::HeaderFooter& header_footer = props.header_footer;
  if (header_footer.header_set || header_footer.footer_set) {
    pugi::xml_node node = root.append_child("headerFooter");
    if (!header_footer.header.empty()) {
      pugi::xml_node header = node.append_child("oddHeader");
      header.text().set(XmlSafe(header_footer.header).c_str());
    }
    if (!header_footer.footer.empty()) {
      pugi::xml_node footer = node.append_child("oddFooter");
      footer.text().set(XmlSafe(header_footer.footer).c_str());
    }
  }

  if (!props.row_breaks.empty()) {
    AppendBreaks(root, "rowBreaks", props.row_breaks);
  }
  if (!props.col_breaks.empty()) {
    AppendBreaks(root, "colBreaks", props.col_breaks);
  }
}

// <calcPr> from the Calc* records ([MS-XLS] §2.4.31-36). Attribute values
// follow ECMA-376 §18.2.1: calcMode auto/manual/autoNoTable, refMode
// A1/R1C1, iterate and fullPrecision as booleans.
void AppendCalcPr(pugi::xml_node root, const model::CalcSettings& calc) {
  pugi::xml_node node = root.append_child("calcPr");
  if (calc.mode_set) {
    switch (calc.mode) {
      case 0:
        Attr(node, "calcMode", "manual");
        break;
      case 0xFFFF:
        Attr(node, "calcMode", "autoNoTable");
        break;
      default:
        Attr(node, "calcMode", "auto");
        break;
    }
  }
  if (calc.ref_mode_set) {
    Attr(node, "refMode", calc.a1_mode ? "A1" : "R1C1");
  }
  if (calc.iterate_set) {
    Attr(node, "iterate", calc.iterate ? "1" : "0");
  }
  if (calc.iterations_set) {
    Attr(node, "iterateCount", std::to_string(calc.iterations));
  }
  if (calc.delta_set) {
    Attr(node, "iterateDelta", FormatDecimal(calc.delta));
  }
  if (calc.precision_set) {
    Attr(node, "fullPrecision", calc.full_precision ? "1" : "0");
  }
}

// ECMA-376 §18.18.40/§18.18.88 ST_HorizontalAlignment and ST_VerticalAlignment.
// The BIFF8 HorizAlign/VertAlign values share this order; an out-of-range
// value is omitted rather than guessed.
constexpr std::string_view kHorizontalAlignments[] = {
    "general", "left",    "center",           "right",
    "fill",    "justify", "centerContinuous", "distributed",
};
constexpr std::string_view kVerticalAlignments[] = {
    "top", "center", "bottom", "justify", "distributed",
};
// trot ([MS-XLS] §2.5.289 XFPropTextRotation): 0..180 degrees, 255 vertical.
// The parser already drops 181..254, so the writer only sees valid values.
constexpr uint8_t kMaxTextRotation = 180;
constexpr uint8_t kVerticalTextRotation = 255;

void AppendAlignment(pugi::xml_node xf, const model::XfAlignment& alignment) {
  pugi::xml_node node = xf.append_child("alignment");
  if (alignment.horizontal != 0 &&
      alignment.horizontal < std::size(kHorizontalAlignments)) {
    Attr(node, "horizontal", kHorizontalAlignments[alignment.horizontal]);
  }
  if (alignment.vertical != 2 &&
      alignment.vertical < std::size(kVerticalAlignments)) {
    Attr(node, "vertical", kVerticalAlignments[alignment.vertical]);
  }
  // trot uses the same encoding as ST_TextRotation for 0..180 and 255.
  if (alignment.rotation != 0 &&
      (alignment.rotation <= kMaxTextRotation ||
       alignment.rotation == kVerticalTextRotation)) {
    Attr(node, "textRotation", std::to_string(alignment.rotation));
  }
  if (alignment.wrap) {
    Attr(node, "wrapText", "1");
  }
  if (alignment.indent != 0) {
    Attr(node, "indent", std::to_string(alignment.indent));
  }
  if (alignment.shrink_to_fit) {
    Attr(node, "shrinkToFit", "1");
  }
  if (alignment.justify_last) {
    Attr(node, "justifyLastLine", "1");
  }
  if (alignment.reading_order != 0) {
    Attr(node, "readingOrder", std::to_string(alignment.reading_order));
  }
}

// Appends one <xf> entry. `style_xf` entries live in cellStyleXfs, which
// per ECMA-376 §18.8.15 carries no xfId (that attribute belongs to cellXfs
// entries only); the sentinel parameter is ignored there.
void AppendCellXf(pugi::xml_node cell_xfs, const model::Xf& xf,
                  uint16_t fill_id, uint16_t border_id, uint16_t xf_id,
                  bool style_xf = false) {
  pugi::xml_node node = cell_xfs.append_child("xf");
  Attr(node, "numFmtId", std::to_string(xf.format_index));
  Attr(node, "fontId", std::to_string(xf.font_index));
  Attr(node, "fillId", std::to_string(fill_id));
  Attr(node, "borderId", std::to_string(border_id));
  if (!style_xf) {
    Attr(node, "xfId", std::to_string(xf_id));
  }
  if (xf.format_index != 0) {
    Attr(node, "applyNumberFormat", "1");
  }
  if (xf.font_index != 0) {
    Attr(node, "applyFont", "1");
  }
  if (fill_id != 0) {
    Attr(node, "applyFill", "1");
  }
  if (border_id != 0) {
    Attr(node, "applyBorder", "1");
  }
  if (xf.alignment.applied) {
    Attr(node, "applyAlignment", "1");
    AppendAlignment(node, xf.alignment);
  }
  // SpreadsheetML's defaults are locked, not hidden; emit the element only
  // when the BIFF8 flags differ.
  if (!xf.locked || xf.hidden) {
    Attr(node, "applyProtection", "1");
    pugi::xml_node protection = node.append_child("protection");
    if (!xf.locked) {
      Attr(protection, "locked", "0");
    }
    if (xf.hidden) {
      Attr(protection, "hidden", "1");
    }
  }
}

// Indexed colours 0..63 of SpreadsheetML's default palette. A BIFF8 PALETTE
// record replaces entries 8..63, so the writer starts from this table and
// applies the workbook's overrides on top. The first eight entries are the
// fixed system colours Excel reserves for indexes 0..7.
constexpr size_t kIndexedColorCount = 64;
constexpr uint8_t kIcvSystemForeground = 64;     // IcvXF alias of Icv 64
constexpr uint8_t kDefaultBackgroundIndex = 65;  // Icv: system background
constexpr uint8_t kMaxIcvIndex = 65;             // IcvXF: 0..65 incl. system
constexpr uint32_t kDefaultIndexedColors[kIndexedColorCount] = {
    0x000000, 0xFFFFFF, 0xFF0000, 0x00FF00, 0x0000FF, 0xFFFF00, 0xFF00FF,
    0x00FFFF, 0x000000, 0xFFFFFF, 0xFF0000, 0x00FF00, 0x0000FF, 0xFFFF00,
    0xFF00FF, 0x00FFFF, 0x800000, 0x008000, 0x000080, 0x808000, 0x800080,
    0x008080, 0xC0C0C0, 0x808080, 0x9999FF, 0x993366, 0xFFFFCC, 0xCCFFFF,
    0x660066, 0xFF8080, 0x0066CC, 0xCCCCFF, 0x000080, 0xFF00FF, 0xFFFF00,
    0x00FFFF, 0x800080, 0x800000, 0x008080, 0x0000FF, 0x00CCFF, 0xCCFFFF,
    0xCCFFCC, 0xFFFF99, 0x99CCFF, 0xFF99CC, 0xCC99FF, 0xFFCC99, 0x3366FF,
    0x33CCCC, 0x99CC00, 0xFFCC00, 0xFF9900, 0xFF6600, 0x666699, 0x969696,
    0x003366, 0x339966, 0x003300, 0x333300, 0x993300, 0x993366, 0x333399,
    0x333333,
};

// The first palette index a PALETTE record can override ([MS-XLS] §2.4.188:
// indexes 0..7 are the fixed system colours).
constexpr size_t kFirstPaletteColorIndex = 8;

std::string ArgbHex(uint32_t rgb) {
  return std::format("FF{:06X}", rgb);
}

// ECMA-376 §18.18.55 ST_PatternType. The BIFF8 FillPattern value shares this
// order for 0..18; a pattern outside the table is written as "none"
// (docs/KNOWN-SIMPLIFICATIONS.md).
constexpr std::string_view kPatternTypes[] = {
    "none",          "solid",          "mediumGray",   "darkGray",
    "lightGray",     "darkHorizontal", "darkVertical", "darkDown",
    "darkUp",        "darkGrid",       "darkTrellis",  "lightHorizontal",
    "lightVertical", "lightDown",      "lightUp",      "lightGrid",
    "lightTrellis",  "gray125",        "gray0625",
};

uint32_t IndexedColor(const model::Workbook& workbook, uint8_t index) {
  uint32_t rgb = kDefaultIndexedColors[index];
  if (index >= kFirstPaletteColorIndex) {
    const size_t override = index - kFirstPaletteColorIndex;
    if (override < workbook.palette.size()) {
      const model::RgbColor& color = workbook.palette[override];
      rgb = (static_cast<uint32_t>(color.red) << 16) |
            (static_cast<uint32_t>(color.green) << 8) | color.blue;
    }
  }
  return rgb;
}

// IcvXF ([MS-XLS] §2.5.20): 0 means the colour is not specified, 0x40 (64)
// is the automatic colour, 64/65 index the system foreground/background, and
// 0..63 index the palette. The 7-bit IcvXF fields cannot hold 0x48, but the
// 8-bit icvFore/icvBack of the fill colours can; the parser folds 0x48 into
// 64 before the writer ever sees it.
void AppendColor(pugi::xml_node parent, const char* name, uint8_t index,
                 const model::Workbook& workbook) {
  if (index == 0 || index > kMaxIcvIndex) {
    return;
  }
  pugi::xml_node color = parent.append_child(name);
  if (index == kIcvSystemForeground || index == kDefaultBackgroundIndex) {
    Attr(color, "indexed", std::to_string(index));
  } else {
    Attr(color, "rgb", ArgbHex(IndexedColor(workbook, index)));
  }
}

// FONT ([MS-XLS] §2.4.146) stores an Icv, not an IcvXF: 1..63 are palette
// indexes, 64/65 the system foreground/background, 0 is unset in this model
// and 0x7FFF means automatic (window text). Automatic and the chart-only Icv
// values (0x4D..0x4F, 0x51) get no <color>, which leaves the SpreadsheetML
// default in place.
void AppendFont(pugi::xml_node fonts, const model::Font& font,
                const model::Workbook& workbook) {
  pugi::xml_node node = fonts.append_child("font");
  if (font.weight >= 700) {
    node.append_child("b");
  }
  if (font.italic) {
    node.append_child("i");
  }
  if (font.strikeout) {
    node.append_child("strike");
  }
  if (font.underline != 0) {
    pugi::xml_node underline = node.append_child("u");
    if (font.underline == 0x02 || font.underline == 0x22) {
      Attr(underline, "val", "double");
    }
  }
  if (font.color_set && font.color_index == 0) {
    // A decoded FONT with icv 0 states black explicitly; keep it so the
    // element order stays colour-first.
    pugi::xml_node color = node.append_child("color");
    Attr(color, "rgb", "FF000000");
  } else if (font.color_index != 0 && font.color_index <= kMaxIcvIndex) {
    AppendColor(node, "color", static_cast<uint8_t>(font.color_index),
                workbook);
  }
  if (font.height_twips != 0) {
    pugi::xml_node size = node.append_child("sz");
    Attr(size, "val", FormatPoints(font.height_twips));
  }
  if (!font.name.empty()) {
    pugi::xml_node name = node.append_child("name");
    Attr(name, "val", XmlSafe(font.name));
  }
  if (font.family != 0) {
    pugi::xml_node family = node.append_child("family");
    Attr(family, "val", std::to_string(font.family));
  }
  if (font.charset != 0) {
    pugi::xml_node charset = node.append_child("charset");
    Attr(charset, "val", std::to_string(font.charset));
  }
}

struct FillKey {
  uint8_t pattern = 0;
  uint8_t fore = 0;
  uint8_t back = 0;
  bool operator==(const FillKey&) const = default;
  std::strong_ordering operator<=>(const FillKey&) const = default;
};

void AppendFill(pugi::xml_node fills, const FillKey& key,
                const model::Workbook& workbook) {
  pugi::xml_node fill = fills.append_child("fill");
  pugi::xml_node pattern = fill.append_child("patternFill");
  const bool known = key.pattern < std::size(kPatternTypes);
  Attr(pattern, "patternType", known ? kPatternTypes[key.pattern] : "none");
  if (!known || key.pattern == 0) {
    return;
  }
  AppendColor(pattern, "fgColor", key.fore, workbook);
  // A solid fill renders only icvFore. When the stream left icvBack unset,
  // write the default background index (Icv 65) so consumers do not inherit
  // a theme colour.
  if (key.pattern == 1 && key.back == 0) {
    Attr(pattern.append_child("bgColor"), "indexed",
         std::to_string(kDefaultBackgroundIndex));
  } else {
    AppendColor(pattern, "bgColor", key.back, workbook);
  }
}

// ECMA-376 §18.18.3 ST_BorderStyle. The BIFF8 BorderStyle value shares this
// order for 0..13; index 0 has no attribute (no line).
constexpr std::string_view kBorderStyles[] = {
    "",
    "thin",
    "medium",
    "dashed",
    "dotted",
    "thick",
    "double",
    "hair",
    "mediumDashed",
    "dashDot",
    "mediumDashDot",
    "dashDotDot",
    "mediumDashDotDot",
    "slantDashDot",
};

struct BorderKey {
  uint8_t left_style = 0;
  uint8_t right_style = 0;
  uint8_t top_style = 0;
  uint8_t bottom_style = 0;
  uint8_t left_color = 0;
  uint8_t right_color = 0;
  uint8_t top_color = 0;
  uint8_t bottom_color = 0;
  uint8_t diag_style = 0;
  uint8_t diag_color = 0;
  bool diag_up = false;
  bool diag_down = false;
  bool operator==(const BorderKey&) const = default;
  std::strong_ordering operator<=>(const BorderKey&) const = default;
};

void AppendBorderEdge(pugi::xml_node border, const char* name, uint8_t style,
                      uint8_t color, const model::Workbook& workbook) {
  pugi::xml_node edge = border.append_child(name);
  if (style != 0 && style < std::size(kBorderStyles)) {
    Attr(edge, "style", kBorderStyles[style]);
    AppendColor(edge, "color", color, workbook);
  }
}

void AppendBorder(pugi::xml_node borders, const BorderKey& key,
                  const model::Workbook& workbook) {
  pugi::xml_node border = borders.append_child("border");
  // ECMA-376 §18.8.4 (border) / §18.8.13 (diagonal): the diagonal direction
  // attributes live on the border element and are written only when true.
  if (key.diag_up) {
    Attr(border, "diagonalUp", "1");
  }
  if (key.diag_down) {
    Attr(border, "diagonalDown", "1");
  }
  AppendBorderEdge(border, "left", key.left_style, key.left_color, workbook);
  AppendBorderEdge(border, "right", key.right_style, key.right_color, workbook);
  AppendBorderEdge(border, "top", key.top_style, key.top_color, workbook);
  AppendBorderEdge(border, "bottom", key.bottom_style, key.bottom_color,
                   workbook);
  if (key.diag_style != 0) {
    AppendBorderEdge(border, "diagonal", key.diag_style, key.diag_color,
                     workbook);
    return;
  }
  border.append_child("diagonal");
}

// xl/styles.xml carries custom number formats, fonts, fills, borders and the
// XF table. M4 batch A added named styles and palette overrides; batch B
// splits the combined XF table into cellStyleXfs/cellXfs and exposes the
// combined-index -> cellXfs-index remap the worksheet writer needs.
std::vector<uint16_t> CellXfRemap(const model::Workbook& workbook) {
  const std::vector<model::Xf>& xf_list = workbook.styles.xfs;
  std::vector<uint16_t> remap(xf_list.size(), 0);
  uint16_t next = 0;
  for (size_t i = 0; i < xf_list.size(); ++i) {
    if (!xf_list[i].is_style) {
      remap[i] = next++;
    }
  }
  return remap;
}

std::string StylesXml(const model::Workbook& workbook) {
  pugi::xml_document document;
  pugi::xml_node root = document.append_child("styleSheet");
  Attr(root, "xmlns", kSpreadsheetmlNamespace);

  // A built-in identifier needs no <numFmt> entry: the consumer resolves it
  // from ECMA-376 §18.8.30. Everything else — custom ids and the
  // locale-dependent ids 5-8/41-44 — must carry its format code.
  std::vector<const model::NumberFormat*> custom;
  for (const model::NumberFormat& format : workbook.styles.number_formats) {
    const bool builtin = format.id < model::kFirstCustomNumberFormatId &&
                         !model::BuiltinNumberFormatCode(format.id).empty();
    if (builtin) {
      continue;
    }
    const bool duplicate =
        std::any_of(custom.begin(), custom.end(),
                    [&format](const model::NumberFormat* seen) {
                      return seen->id == format.id;
                    });
    if (!duplicate) {
      custom.push_back(&format);
    }
  }
  if (!custom.empty()) {
    pugi::xml_node formats = root.append_child("numFmts");
    Attr(formats, "count", std::to_string(custom.size()));
    for (const model::NumberFormat* format : custom) {
      pugi::xml_node node = formats.append_child("numFmt");
      Attr(node, "numFmtId", std::to_string(format->id));
      Attr(node, "formatCode", XmlSafe(format->code));
    }
  }

  // fontId 0 must exist even when the stream carried no FONT record.
  pugi::xml_node fonts = root.append_child("fonts");
  const std::vector<model::Font>& font_list = workbook.styles.fonts;
  Attr(fonts, "count", std::to_string(std::max<size_t>(font_list.size(), 1)));
  if (font_list.empty()) {
    model::Font fallback;
    fallback.height_twips = 200;  // 10 pt, Excel's pre-2007 default
    fallback.name = "Arial";
    AppendFont(fonts, fallback, workbook);
  } else {
    for (const model::Font& font : font_list) {
      AppendFont(fonts, font, workbook);
    }
  }

  // Deduplicate fills across the XF table. Index 0 is the mandatory "none"
  // fill; every XF without an applied fill keeps fillId 0. The XF count is
  // bounded by the parser, so the ids fit easily; a map keeps the pass linear.
  const std::vector<model::Xf>& xf_list = workbook.styles.xfs;
  std::vector<FillKey> fill_keys{{0, 0, 0}};
  std::map<FillKey, size_t> fill_lookup{{{FillKey{}, 0}}};
  std::vector<uint16_t> fill_ids(xf_list.size(), 0);
  for (size_t i = 0; i < xf_list.size(); ++i) {
    const model::Xf& xf = xf_list[i];
    if (!xf.fill.applied) {
      continue;
    }
    const FillKey key{xf.fill.pattern, xf.fill.fore_color, xf.fill.back_color};
    auto [it, inserted] = fill_lookup.emplace(key, fill_keys.size());
    if (inserted) {
      fill_keys.push_back(key);
    }
    fill_ids[i] = static_cast<uint16_t>(it->second);
  }

  pugi::xml_node fills = root.append_child("fills");
  Attr(fills, "count", std::to_string(fill_keys.size()));
  for (const FillKey& key : fill_keys) {
    AppendFill(fills, key, workbook);
  }

  // Deduplicate borders across the XF table. Index 0 is the mandatory empty
  // border; every XF without an applied border keeps borderId 0.
  std::vector<BorderKey> border_keys{{}};
  std::map<BorderKey, size_t> border_lookup{{{BorderKey{}, 0}}};
  std::vector<uint16_t> border_ids(xf_list.size(), 0);
  for (size_t i = 0; i < xf_list.size(); ++i) {
    const model::Xf& xf = xf_list[i];
    if (!xf.border.applied) {
      continue;
    }
    const BorderKey key{
        xf.border.left_style,   xf.border.right_style,  xf.border.top_style,
        xf.border.bottom_style, xf.border.left_color,   xf.border.right_color,
        xf.border.top_color,    xf.border.bottom_color, xf.border.diag_style,
        xf.border.diag_color,   xf.border.diag_up,      xf.border.diag_down};
    auto [it, inserted] = border_lookup.emplace(key, border_keys.size());
    if (inserted) {
      border_keys.push_back(key);
    }
    border_ids[i] = static_cast<uint16_t>(it->second);
  }

  pugi::xml_node borders = root.append_child("borders");
  Attr(borders, "count", std::to_string(border_keys.size()));
  for (const BorderKey& key : border_keys) {
    AppendBorder(borders, key, workbook);
  }

  pugi::xml_node style_xfs = root.append_child("cellStyleXfs");
  // Style XFs (grbit.fStyle = 1) move from the combined XF table into
  // cellStyleXfs so a named style can reference real formatting. With no
  // style XF in the stream, cellStyleXfs keeps the mandatory Normal entry.
  size_t style_xf_count = 0;
  for (const model::Xf& xf : xf_list) {
    if (xf.is_style) {
      ++style_xf_count;
    }
  }
  // The cellXfs-relative index each combined index maps to; a style XF gets
  // the cellStyleXfs-relative index it lands at (style XFs are rare, so a
  // linear scan keeps this allocation-free).
  std::vector<uint16_t> xf_remap(xf_list.size(), 0);
  Attr(style_xfs, "count", std::to_string(std::max<size_t>(style_xf_count, 1)));
  if (style_xf_count == 0) {
    pugi::xml_node style_xf = style_xfs.append_child("xf");
    Attr(style_xf, "numFmtId", "0");
    Attr(style_xf, "fontId", "0");
    Attr(style_xf, "fillId", "0");
    Attr(style_xf, "borderId", "0");
  } else {
    // A style XF's parent always points at another style XF ([MS-XLS]
    // §2.5.19): after the split both live in cellStyleXfs, so the index
    // passes through unchanged. Real producers also write the 0xFFF
    // "unset" sentinel there; it names nothing, so clamp it to the root
    // style XF instead of emitting a dangling xfId.
    static constexpr uint16_t kIxfeSentinel = 0x0FFF;
    uint16_t next = 0;
    for (size_t i = 0; i < xf_list.size(); ++i) {
      if (!xf_list[i].is_style) {
        continue;
      }
      xf_remap[i] = next++;
      const uint16_t style_xf_id =
          xf_list[i].parent == kIxfeSentinel ? 0 : xf_list[i].parent;
      AppendCellXf(style_xfs, xf_list[i], fill_ids[i], border_ids[i],
                   style_xf_id, /*style_xf=*/true);
    }
  }
  // One cellXf per cell XF record, in record order. Style XFs leave the
  // table, so cell `s`/<col style>/<row s> indexes are remapped through
  // CellXfRemap to keep pointing at the same formatting ([MS-XLS] §2.5.168
  // ixfe indexes the combined table; SpreadsheetML `s` indexes cellXfs).
  const std::vector<uint16_t> cell_remap = CellXfRemap(workbook);
  pugi::xml_node cell_xfs = root.append_child("cellXfs");
  uint16_t cell_xf_count = 0;
  for (const model::Xf& xf : xf_list) {
    if (!xf.is_style) {
      ++cell_xf_count;
    }
  }
  Attr(cell_xfs, "count", std::to_string(std::max<size_t>(cell_xf_count, 1)));
  if (cell_xf_count == 0) {
    AppendCellXf(cell_xfs, model::Xf{}, 0, 0, 0);
  } else {
    for (size_t i = 0; i < xf_list.size(); ++i) {
      if (xf_list[i].is_style) {
        continue;
      }
      // A cell XF's ixfParent indexes the combined table and always names a
      // style XF ([MS-XLS] §2.5.19); after the split it must reference that
      // XF's cellStyleXfs-relative index.
      const uint16_t parent = xf_list[i].parent;
      const uint16_t xf_id =
          parent < xf_remap.size() && xf_list[parent].is_style
              ? xf_remap[parent]
              : 0;
      AppendCellXf(cell_xfs, xf_list[i], fill_ids[i], border_ids[i], xf_id);
    }
  }

  // Named styles from STYLE records. With style XFs in the stream, each
  // name's ixfe points into the combined XF table and maps to the
  // cellStyleXfs-relative index through xf_remap; without them every name
  // maps to xfId 0 (the implicit Normal XF).
  std::vector<const model::NamedStyle*> named;
  for (const model::NamedStyle& candidate : workbook.styles.named_styles) {
    if (candidate.name.empty() || candidate.name == "Normal") {
      continue;
    }
    const bool duplicate =
        std::any_of(named.begin(), named.end(),
                    [&candidate](const model::NamedStyle* seen) {
                      return seen->name == candidate.name;
                    });
    if (!duplicate) {
      named.push_back(&candidate);
    }
  }
  pugi::xml_node cell_styles = root.append_child("cellStyles");
  Attr(cell_styles, "count", std::to_string(named.size() + 1));
  pugi::xml_node style = cell_styles.append_child("cellStyle");
  Attr(style, "name", "Normal");
  Attr(style, "xfId", "0");
  Attr(style, "builtinId", "0");
  for (const model::NamedStyle* named_style : named) {
    pugi::xml_node node = cell_styles.append_child("cellStyle");
    Attr(node, "name", XmlSafe(named_style->name));
    const uint16_t ixfe = named_style->xf_index;
    Attr(node, "xfId",
         std::to_string(ixfe < xf_remap.size() ? xf_remap[ixfe] : 0));
  }

  // PALETTE overrides indexed colours 8..63. SpreadsheetML's indexedColors
  // replaces the whole table, so the full 64 entries are written with the
  // workbook's colours applied over the defaults.
  if (!workbook.palette.empty()) {
    pugi::xml_node colors = root.append_child("colors");
    pugi::xml_node indexed = colors.append_child("indexedColors");
    for (size_t i = 0; i < kIndexedColorCount; ++i) {
      uint32_t rgb = kDefaultIndexedColors[i];
      if (i >= kFirstPaletteColorIndex) {
        const size_t override = i - kFirstPaletteColorIndex;
        if (override < workbook.palette.size()) {
          const model::RgbColor& color = workbook.palette[override];
          rgb = (static_cast<uint32_t>(color.red) << 16) |
                (static_cast<uint32_t>(color.green) << 8) | color.blue;
        }
      }
      pugi::xml_node node = indexed.append_child("rgbColor");
      Attr(node, "rgb", ArgbHex(rgb));
    }
  }
  return Serialize(document);
}

std::string ContentTypesXml(size_t sheet_count, bool has_styles) {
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

  if (has_styles) {
    pugi::xml_node styles = root.append_child("Override");
    Attr(styles, "PartName", "/xl/styles.xml");
    Attr(styles, "ContentType", kStylesContentType);
  }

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

std::string WorkbookXml(const model::Workbook& workbook,
                        const std::vector<const model::SheetEntry*>& sheets,
                        const std::optional<model::CalcSettings>& calc) {
  pugi::xml_document document;
  pugi::xml_node root = document.append_child("workbook");
  Attr(root, "xmlns", kSpreadsheetmlNamespace);
  Attr(root, "xmlns:r", kDocumentRelationshipsNamespace);
  // workbookPr precedes bookViews in the ECMA-376 workbook sequence
  // (§18.2.27). date1904 defaults to false, so the element is only worth
  // emitting when the workbook uses the 1904 date system.
  if (workbook.date1904) {
    pugi::xml_node properties = root.append_child("workbookPr");
    Attr(properties, "date1904", "1");
  }
  if (!workbook.windows.empty()) {
    pugi::xml_node views = root.append_child("bookViews");
    for (const model::WindowGeometry& window : workbook.windows) {
      pugi::xml_node view = views.append_child("workbookView");
      // Window1 geometry is already in twips, the unit workbookView uses.
      Attr(view, "xWindow", std::to_string(window.x));
      Attr(view, "yWindow", std::to_string(window.y));
      Attr(view, "windowWidth", std::to_string(window.width));
      Attr(view, "windowHeight", std::to_string(window.height));
      if (window.very_hidden) {
        Attr(view, "visibility", "veryHidden");
      } else if (window.hidden) {
        Attr(view, "visibility", "hidden");
      }
      if (window.iconic) {
        Attr(view, "minimized", "1");
      }
      Attr(view, "showHorizontalScroll",
           window.show_horizontal_scrollbar ? "1" : "0");
      Attr(view, "showVerticalScroll",
           window.show_vertical_scrollbar ? "1" : "0");
      Attr(view, "showSheetTabs", window.show_tabs ? "1" : "0");
      Attr(view, "tabRatio", std::to_string(window.tab_ratio));
      Attr(view, "firstSheet", std::to_string(window.first_tab));
      Attr(view, "activeTab", std::to_string(window.active_tab));
    }
  }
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
  // definedNames follows sheets in the workbook sequence (§18.2.27).
  if (!workbook.defined_names.empty()) {
    pugi::xml_node names = root.append_child("definedNames");
    for (const model::DefinedName& name : workbook.defined_names) {
      pugi::xml_node node = names.append_child("definedName");
      Attr(node, "name", XmlSafe(name.name));
      // itab is a one-based sheet index; localSheetId is zero-based.
      if (name.sheet_index > 0) {
        Attr(node, "localSheetId", std::to_string(name.sheet_index - 1));
      }
      if (name.hidden) {
        Attr(node, "hidden", "1");
      }
      const std::string text = XmlSafe(name.formula);
      node.text().set(text.c_str());
    }
  }
  // calcPr follows sheets in the ECMA-376 workbook element sequence.
  if (calc.has_value()) {
    AppendCalcPr(root, *calc);
  }
  return Serialize(document);
}

std::string WorkbookRelsXml(size_t sheet_count, bool has_styles) {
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
  if (has_styles) {
    pugi::xml_node styles = root.append_child("Relationship");
    Attr(styles, "Id", "rId" + std::to_string(sheet_count + 2));
    Attr(styles, "Type", kStylesRel);
    Attr(styles, "Target", "styles.xml");
  }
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

std::expected<std::string, Error> WorksheetXml(
    const model::Workbook& workbook, const model::SheetEntry& sheet,
    const std::vector<uint16_t>& xf_remap) {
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

  // Row records are keyed by row index; a later Row record overrides an
  // earlier one, which is how Excel resolves duplicates.
  std::map<uint32_t, const model::RowInfo*> row_info;
  for (const model::RowInfo& info : sheet.rows) {
    row_info[info.row] = &info;
  }

  pugi::xml_document document;
  pugi::xml_node root = document.append_child("worksheet");
  Attr(root, "xmlns", kSpreadsheetmlNamespace);

  // <sheetViews> precedes <sheetFormatPr> in the worksheet element sequence.
  AppendSheetViews(root, sheet.props);

  // ECMA-376 §18.3.1.87 makes defaultRowHeight required, so the element is
  // emitted only when a DefaultRowHeight record supplied one. DefColWidth
  // alone cannot produce it.
  if (sheet.default_row_height.has_value()) {
    pugi::xml_node format = root.append_child("sheetFormatPr");
    if (sheet.default_col_width.has_value()) {
      Attr(format, "defaultColWidth", std::to_string(*sheet.default_col_width));
    }
    Attr(format, "defaultRowHeight",
         FormatPoints(sheet.default_row_height->height_twips));
    if (sheet.default_row_height->zero_height) {
      Attr(format, "zeroHeight", "1");
    }
    if (sheet.default_row_height->custom_height) {
      Attr(format, "customHeight", "1");
    }
  }

  // <cols> must precede <sheetData> in the worksheet element sequence. When
  // the workbook has a styles part, a non-zero ColInfo.ixfe maps to <col
  // style> + customFormat="1" (ECMA-376 §18.3.1.13): the style applies to
  // cells in the column that carry no explicit format.
  const bool has_xfs = !workbook.styles.xfs.empty();
  if (!sheet.columns.empty()) {
    pugi::xml_node cols = root.append_child("cols");
    for (const model::ColumnInfo& column : sheet.columns) {
      pugi::xml_node node = cols.append_child("col");
      Attr(node, "min", std::to_string(column.first + 1));
      Attr(node, "max", std::to_string(column.last + 1));
      Attr(node, "width", FormatColumnWidth(column.width_256));
      if (has_xfs && column.xf_index != 0) {
        const uint16_t style =
            column.xf_index < xf_remap.size() ? xf_remap[column.xf_index] : 0;
        Attr(node, "style", std::to_string(style));
        Attr(node, "customFormat", "1");
      }
      if (column.hidden) {
        Attr(node, "hidden", "1");
      }
      // Defence in depth: the parser clamps to the SpreadsheetML cap already,
      // but an IR assembled by hand may carry a larger level.
      if (column.outline_level != 0) {
        Attr(node, "outlineLevel",
             std::to_string(std::min<uint32_t>(column.outline_level,
                                               kMaxOutlineLevelXml)));
      }
      if (column.collapsed) {
        Attr(node, "collapsed", "1");
      }
      if (column.user_set) {
        Attr(node, "customWidth", "1");
      }
    }
  }

  pugi::xml_node data = root.append_child("sheetData");
  // Cells keep no `s` attribute when the workbook has no styles at all;
  // with styles, every ixfe is remapped through xf_remap (see Write()).

  // Rows that carry cells and rows that carry geometry both need an element.
  std::vector<uint32_t> row_numbers;
  row_numbers.reserve(cells.size() + row_info.size());
  for (const model::Cell* cell : cells) {
    row_numbers.push_back(cell->row);
  }
  for (const auto& [index, info] : row_info) {
    row_numbers.push_back(index);
  }
  std::sort(row_numbers.begin(), row_numbers.end());
  row_numbers.erase(std::unique(row_numbers.begin(), row_numbers.end()),
                    row_numbers.end());

  size_t next_cell = 0;
  for (const uint32_t row_index : row_numbers) {
    const size_t begin = next_cell;
    while (next_cell < cells.size() && cells[next_cell]->row == row_index) {
      ++next_cell;
    }
    const auto found = row_info.find(row_index);
    const model::RowInfo* info =
        found == row_info.end() ? nullptr : found->second;
    // miyRw is meaningful even when fUnsynced is clear: a producer can store
    // an automatic height that differs from DefaultRowHeight. Writing ht in
    // that case keeps the row height, while customHeight stays tied to
    // fUnsynced so the cell keeps auto-fitting.
    const bool auto_height_differs =
        info != nullptr && sheet.default_row_height.has_value() &&
        info->height_twips != sheet.default_row_height->height_twips;
    // fGhostDirty (RowInfo::formatted) gates ixfe_val ([MS-XLS] §2.4.221);
    // ECMA-376 §18.3.1.61 writes it as <row s> + customFormat="1".
    const bool row_format =
        has_xfs && info != nullptr && info->formatted && info->xf_index != 0;
    const bool row_styled =
        info != nullptr &&
        (info->hidden || info->custom_height || auto_height_differs ||
         row_format || info->outline_level != 0 || info->collapsed);

    bool row_open = false;
    pugi::xml_node row;
    // A row element appears only when it carries a cell or row properties, so
    // a row holding nothing but skipped blanks stays absent.
    auto ensure_row = [&]() -> pugi::xml_node {
      if (row_open) {
        return row;
      }
      row = data.append_child("row");
      Attr(row, "r", std::to_string(row_index + 1));
      if (row_format) {
        const uint16_t style =
            info->xf_index < xf_remap.size() ? xf_remap[info->xf_index] : 0;
        Attr(row, "s", std::to_string(style));
        Attr(row, "customFormat", "1");
      }
      if (row_styled) {
        Attr(row, "ht", FormatPoints(info->height_twips));
        if (info->custom_height) {
          Attr(row, "customHeight", "1");
        }
        if (info->hidden) {
          Attr(row, "hidden", "1");
        }
        if (info->outline_level != 0) {
          Attr(row, "outlineLevel",
               std::to_string(std::min<uint32_t>(info->outline_level,
                                                 kMaxOutlineLevelXml)));
        }
        if (info->collapsed) {
          Attr(row, "collapsed", "1");
        }
      }
      row_open = true;
      return row;
    };
    if (row_styled) {
      ensure_row();
    }
    for (size_t i = begin; i < next_cell; ++i) {
      const model::Cell& cell = *cells[i];
      // A malformed substream can repeat a cell; the last record wins, as it
      // does in Excel. stable_sort keeps record order for equal coordinates.
      if (i + 1 < next_cell && cells[i + 1]->col == cell.col) {
        continue;
      }
      auto rendered = RenderCellValue(cell, workbook);
      if (!rendered) {
        return std::unexpected(std::move(rendered.error()));
      }
      // BLANK/MULBLANK carry no value, only an ixfe. A blank is written as a
      // styled placeholder when that ixfe points somewhere other than the
      // default XF; otherwise it is skipped, so a workbook without styles
      // keeps its zero-`s` shape.
      const bool styled_blank = !*rendered && has_xfs && cell.xf_index != 0;
      if (!*rendered && !styled_blank) {
        continue;
      }
      pugi::xml_node node = ensure_row().append_child("c");
      Attr(node, "r", CellReference(cell));
      if (has_xfs) {
        const uint16_t style =
            cell.xf_index < xf_remap.size() ? xf_remap[cell.xf_index] : 0;
        Attr(node, "s", std::to_string(style));
      }
      if (!*rendered) {
        continue;  // Styled blank: no t and no value child.
      }
      if ((*rendered)->type != nullptr) {
        Attr(node, "t", (*rendered)->type);
      }
      // <f> precedes <v> in the ECMA-376 cell content sequence (§18.3.1.40);
      // a formula with no cached value writes <f> alone.
      if (!(*rendered)->formula.empty()) {
        pugi::xml_node f = node.append_child("f");
        f.text().set(XmlSafe((*rendered)->formula).c_str());
        if ((*rendered)->text.empty()) {
          continue;
        }
      }
      if ((*rendered)->inline_string) {
        pugi::xml_node is = node.append_child("is");
        pugi::xml_node text = is.append_child("t");
        if (StartsOrEndsWithWhitespace((*rendered)->text)) {
          Attr(text, "xml:space", "preserve");
        }
        const std::string safe = XmlSafe((*rendered)->text);
        text.text().set(safe.c_str());
      } else {
        pugi::xml_node value = node.append_child("v");
        value.text().set((*rendered)->text.c_str());
      }
    }
  }

  // mergeCells follows sheetData in the ECMA-376 worksheet element sequence
  // (§18.3.1.55). Ranges keep record order; CellReference's 1-based A1 form
  // is reused through MergeReference.
  if (!sheet.merges.empty()) {
    pugi::xml_node merges = root.append_child("mergeCells");
    Attr(merges, "count", std::to_string(sheet.merges.size()));
    for (const model::MergeRange& merge : sheet.merges) {
      pugi::xml_node node = merges.append_child("mergeCell");
      Attr(node, "ref", MergeReference(merge));
    }
  }

  // pageMargins/pageSetup/headerFooter and the break lists follow mergeCells
  // in the ECMA-376 worksheet sequence (§18.3.1).
  AppendPageLayout(root, sheet.props);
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
  auto validated = ValidateStyles(workbook);
  if (!validated) {
    return std::unexpected(std::move(validated.error()));
  }
  auto merged = ValidateMerges(workbook);
  if (!merged) {
    return std::unexpected(std::move(merged.error()));
  }
  const bool has_styles = HasStyles(workbook);
  // The combined-index -> cellXfs-index remap the split XF tables produce;
  // worksheets apply it to every `s`/`style` attribute.
  const std::vector<uint16_t> xf_remap = CellXfRemap(workbook);

  std::vector<Part> parts;
  parts.push_back(
      {"[Content_Types].xml", ContentTypesXml(sheets.size(), has_styles)});
  parts.push_back({"_rels/.rels", RootRelsXml()});
  parts.push_back(
      {"xl/workbook.xml", WorkbookXml(workbook, sheets, workbook.calc)});
  parts.push_back({"xl/_rels/workbook.xml.rels",
                   WorkbookRelsXml(sheets.size(), has_styles)});
  for (size_t i = 0; i < sheets.size(); ++i) {
    auto xml = WorksheetXml(workbook, *sheets[i], xf_remap);
    if (!xml) {
      return std::unexpected(std::move(xml.error()));
    }
    parts.push_back({"xl/worksheets/sheet" + std::to_string(i + 1) + ".xml",
                     std::move(*xml)});
  }
  if (has_styles) {
    parts.push_back({"xl/styles.xml", StylesXml(workbook)});
  }
  parts.push_back({"xl/sharedStrings.xml", SharedStringsXml(workbook)});
  return PackParts(parts);
}

}  // namespace xlscraft::xlsx
