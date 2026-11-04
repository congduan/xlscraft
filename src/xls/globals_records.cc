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

#include "xls/globals_records.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/binary.h"
#include "xls/formula.h"
#include "xls/unicode.h"

namespace xlscraft::xls::detail {
namespace {

using base::Bytes;

// Window1 ([MS-XLS] §2.4.345): xWn, yWn, dxWn, dyWn, grbit, itabCur,
// itabFirst, ctabSel, wTabRatio.
constexpr size_t kWindow1Size = 18;
constexpr size_t kWindow1XOffset = 0;
constexpr size_t kWindow1YOffset = 2;
constexpr size_t kWindow1WidthOffset = 4;
constexpr size_t kWindow1HeightOffset = 6;
constexpr size_t kWindow1FlagsOffset = 8;
constexpr size_t kWindow1ActiveTabOffset = 10;
constexpr size_t kWindow1FirstTabOffset = 12;
constexpr size_t kWindow1SelectedTabsOffset = 14;
constexpr size_t kWindow1TabRatioOffset = 16;
constexpr uint16_t kWindow1HiddenFlag = 0x0001;
constexpr uint16_t kWindow1IconicFlag = 0x0002;
constexpr uint16_t kWindow1VeryHiddenFlag = 0x0004;
constexpr uint16_t kWindow1HorizontalScrollFlag = 0x0008;
constexpr uint16_t kWindow1VerticalScrollFlag = 0x0010;
constexpr uint16_t kWindow1TabsFlag = 0x0020;

// Date1904 ([MS-XLS] §2.4.77): one 16-bit Boolean.
constexpr size_t kDate1904Size = 2;

// Lbl ([MS-XLS] §2.4.150): grbit, chKey, cch, cce, reserved3, itab, four
// reserved bytes, then the name and rgce.
constexpr size_t kLblHeaderSize = 14;
constexpr size_t kLblGrbitOffset = 0;
constexpr size_t kLblCchOffset = 3;
constexpr size_t kLblCceOffset = 4;
constexpr size_t kLblItabOffset = 8;
constexpr size_t kLblNameFlagsOffset = kLblHeaderSize;
constexpr size_t kLblNameCharsOffset = kLblHeaderSize + 1;
constexpr uint16_t kLblHiddenFlag = 0x0001;
constexpr uint16_t kLblBuiltinFlag = 0x0020;
constexpr uint8_t kStringHighByteFlag = 0x01;

// Style ([MS-XLS] §2.4.269): a 16-bit bitfield, then either a BuiltInStyle
// (two bytes) or an XLUnicodeString.
constexpr size_t kStyleFieldsOffset = 0;
constexpr size_t kStyleMinSize = 2;
constexpr size_t kStyleBuiltinSize = 4;
constexpr size_t kStyleUserMinSize = 5;
constexpr size_t kStyleUserCchOffset = 2;
constexpr size_t kStyleUserFlagsOffset = 4;
constexpr size_t kStyleUserCharsOffset = 5;
constexpr uint16_t kStyleIxfeMask = 0x0FFF;
constexpr uint16_t kStyleBuiltinFlag = 0x8000;
constexpr size_t kStyleBuiltinIdOffset = 2;
constexpr size_t kStyleOutlineLevelOffset = 3;
constexpr uint8_t kStyleMaxOutlineLevel = 6;
// Values of BuiltInStyle.istyBuiltIn ([MS-XLS] §2.5.16); 1 and 2 carry an
// outline level, the rest map to the ECMA-376 built-in style names.
constexpr uint8_t kBuiltinNormal = 0;
constexpr uint8_t kBuiltinRowLevel = 1;
constexpr uint8_t kBuiltinColLevel = 2;
constexpr uint8_t kBuiltinComma = 3;
constexpr uint8_t kBuiltinCurrency = 4;
constexpr uint8_t kBuiltinPercent = 5;
constexpr uint8_t kBuiltinComma0 = 6;
constexpr uint8_t kBuiltinCurrency0 = 7;
constexpr uint8_t kBuiltinHyperlink = 8;
constexpr uint8_t kBuiltinFollowedHyperlink = 9;

// Palette ([MS-XLS] §2.4.188): ccv then ccv LongRGB entries. BIFF8 defines
// 56 palette slots, which replace indexed colours 8..63 of SpreadsheetML's
// 64-colour table.
constexpr size_t kPaletteCountOffset = 0;
constexpr size_t kPaletteColorsOffset = 2;
constexpr size_t kPaletteColorSize = 4;
constexpr size_t kPaletteMaxColors = 56;

// BuiltInFnGroupCount ([MS-XLS] §2.4.30): one 16-bit count.
constexpr size_t kFnGroupCountSize = 2;

size_t StringCharBytes(uint16_t cch, bool high_byte) {
  return high_byte ? static_cast<size_t>(cch) * 2 : static_cast<size_t>(cch);
}

std::string BuiltinStyleName(uint8_t id, uint8_t outline_level) {
  switch (id) {
    case kBuiltinNormal:
      return "Normal";
    case kBuiltinRowLevel:
    case kBuiltinColLevel: {
      const int level =
          outline_level <= kStyleMaxOutlineLevel ? outline_level + 1 : 1;
      return std::string(id == kBuiltinRowLevel ? "RowLevel_" : "ColLevel_") +
             std::to_string(level);
    }
    case kBuiltinComma:
      return "Comma";
    case kBuiltinCurrency:
      return "Currency";
    case kBuiltinPercent:
      return "Percent";
    case kBuiltinComma0:
      return "Comma [0]";
    case kBuiltinCurrency0:
      return "Currency [0]";
    case kBuiltinHyperlink:
      return "Hyperlink";
    case kBuiltinFollowedHyperlink:
      return "Followed Hyperlink";
    default:
      return "Style" + std::to_string(id);
  }
}

}  // namespace

std::expected<model::WindowGeometry, Error> ParseWindow1(const Record& rec) {
  const Bytes data = rec.data;
  if (data.size() < kWindow1Size) {
    return std::unexpected(Error{"WINDOW1 record too short"});
  }
  model::WindowGeometry window;
  window.x = static_cast<int16_t>(base::U16(data, kWindow1XOffset));
  window.y = static_cast<int16_t>(base::U16(data, kWindow1YOffset));
  window.width = static_cast<int16_t>(base::U16(data, kWindow1WidthOffset));
  window.height = static_cast<int16_t>(base::U16(data, kWindow1HeightOffset));
  const uint16_t flags = base::U16(data, kWindow1FlagsOffset);
  window.hidden = (flags & kWindow1HiddenFlag) != 0;
  window.iconic = (flags & kWindow1IconicFlag) != 0;
  window.very_hidden = (flags & kWindow1VeryHiddenFlag) != 0;
  window.show_horizontal_scrollbar =
      (flags & kWindow1HorizontalScrollFlag) != 0;
  window.show_vertical_scrollbar = (flags & kWindow1VerticalScrollFlag) != 0;
  window.show_tabs = (flags & kWindow1TabsFlag) != 0;
  window.active_tab = base::U16(data, kWindow1ActiveTabOffset);
  window.first_tab = base::U16(data, kWindow1FirstTabOffset);
  window.selected_tabs = base::U16(data, kWindow1SelectedTabsOffset);
  window.tab_ratio = base::U16(data, kWindow1TabRatioOffset);
  return window;
}

std::expected<bool, Error> ParseDate1904(const Record& rec) {
  if (rec.data.size() < kDate1904Size) {
    return std::unexpected(Error{"DATE1904 record too short"});
  }
  return base::U16(rec.data, 0) != 0;
}

std::expected<std::optional<model::DefinedName>, Error> ParseLbl(
    const Record& rec) {
  const Bytes data = rec.data;
  if (data.size() < kLblHeaderSize) {
    return std::unexpected(Error{"LBL record too short"});
  }
  const uint16_t grbit = base::U16(data, kLblGrbitOffset);
  if ((grbit & kLblBuiltinFlag) != 0) {
    // Built-in names (Print_Area, _xlnm.*) are encoded as an index, not a
    // string; rendering them needs the built-in name table, which this batch
    // does not carry.
    return std::optional<model::DefinedName>();
  }
  const uint8_t cch = data[kLblCchOffset];
  if (cch == 0) {
    return std::optional<model::DefinedName>();
  }
  const uint16_t cce = base::U16(data, kLblCceOffset);
  const bool high_byte = (data[kLblNameFlagsOffset] & kStringHighByteFlag) != 0;
  const size_t char_bytes = StringCharBytes(cch, high_byte);
  if (data.size() - kLblNameCharsOffset < char_bytes) {
    return std::unexpected(Error{"LBL name out of bounds"});
  }
  const size_t rgce_offset = kLblNameCharsOffset + char_bytes;
  if (data.size() - rgce_offset < cce) {
    return std::unexpected(Error{"LBL formula out of bounds"});
  }
  const Bytes chars = data.subspan(kLblNameCharsOffset, char_bytes);
  auto expression = ParseRpnTokens(data.subspan(rgce_offset, cce));
  if (!expression) {
    // ptgRef3d and friends arrive with the external-reference batch.
    return std::optional<model::DefinedName>();
  }
  auto text = FormulaToText(*expression);
  if (!text || text->empty()) {
    return std::optional<model::DefinedName>();
  }
  model::DefinedName name;
  name.name = high_byte ? Utf16BytesToUtf8(chars) : Latin1ToUtf8(chars);
  name.formula = std::move(*text);
  name.sheet_index = base::U16(data, kLblItabOffset);
  name.hidden = (grbit & kLblHiddenFlag) != 0;
  return std::optional<model::DefinedName>(std::move(name));
}

std::expected<model::NamedStyle, Error> ParseStyle(const Record& rec) {
  const Bytes data = rec.data;
  if (data.size() < kStyleMinSize) {
    return std::unexpected(Error{"STYLE record too short"});
  }
  const uint16_t fields = base::U16(data, kStyleFieldsOffset);
  model::NamedStyle style;
  style.xf_index = static_cast<uint16_t>(fields & kStyleIxfeMask);
  style.builtin = (fields & kStyleBuiltinFlag) != 0;
  if (style.builtin) {
    if (data.size() < kStyleBuiltinSize) {
      return std::unexpected(Error{"STYLE built-in data too short"});
    }
    style.builtin_id = data[kStyleBuiltinIdOffset];
    style.outline_level = data[kStyleOutlineLevelOffset];
    style.name = BuiltinStyleName(style.builtin_id, style.outline_level);
    return style;
  }
  if (data.size() < kStyleUserMinSize) {
    return std::unexpected(Error{"STYLE name out of bounds"});
  }
  const uint16_t cch = base::U16(data, kStyleUserCchOffset);
  const bool high_byte =
      (data[kStyleUserFlagsOffset] & kStringHighByteFlag) != 0;
  const size_t char_bytes = StringCharBytes(cch, high_byte);
  if (data.size() - kStyleUserCharsOffset < char_bytes) {
    return std::unexpected(Error{"STYLE name out of bounds"});
  }
  const Bytes chars = data.subspan(kStyleUserCharsOffset, char_bytes);
  style.name = high_byte ? Utf16BytesToUtf8(chars) : Latin1ToUtf8(chars);
  return style;
}

std::expected<std::vector<model::RgbColor>, Error> ParsePalette(
    const Record& rec) {
  const Bytes data = rec.data;
  if (data.size() < kPaletteColorsOffset) {
    return std::unexpected(Error{"PALETTE record too short"});
  }
  const auto ccv = static_cast<int16_t>(base::U16(data, kPaletteCountOffset));
  if (ccv <= 0) {
    return std::unexpected(Error{"PALETTE has no colors"});
  }
  if (static_cast<size_t>(ccv) > kPaletteMaxColors) {
    return std::unexpected(Error{"PALETTE ccv is out of range"});
  }
  const size_t count = static_cast<size_t>(ccv);
  if (data.size() - kPaletteColorsOffset < count * kPaletteColorSize) {
    return std::unexpected(Error{"PALETTE colors out of bounds"});
  }
  std::vector<model::RgbColor> colors;
  colors.reserve(count);
  for (size_t i = 0; i < count; ++i) {
    const size_t at = kPaletteColorsOffset + i * kPaletteColorSize;
    colors.push_back(model::RgbColor{data[at], data[at + 1], data[at + 2]});
  }
  return colors;
}

std::expected<uint16_t, Error> ParseBuiltInFnGroupCount(const Record& rec) {
  if (rec.data.size() < kFnGroupCountSize) {
    return std::unexpected(Error{"BUILTINFNGROUPCOUNT record too short"});
  }
  return base::U16(rec.data, 0);
}

}  // namespace xlscraft::xls::detail
