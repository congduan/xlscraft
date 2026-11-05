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

#include "xls/workbook_parser.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/binary.h"
#include "base/charset.h"
#include "xls/globals_records.h"
#include "xls/record_codes.h"
#include "xls/sheet_parser.h"
#include "xls/sst.h"
#include "xls/unicode.h"

namespace xlscraft::xls {
namespace {

using base::Bytes;

// BoundSheet8 fields preceding stName ([MS-XLS] §2.4.28): lbPlyPos (4 bytes),
// grbit (2 bytes), then ShortXLUnicodeString's cch (1 byte) and fHighByte
// (1 byte).
constexpr size_t kBoundSheetHeaderSize = 8;
constexpr size_t kBoundSheetPosOffset = 0;
constexpr size_t kBoundSheetGrbitOffset = 4;
constexpr size_t kBoundSheetCchOffset = 6;
constexpr size_t kBoundSheetHighByteOffset = 7;

// grbit ([MS-XLS] §2.5.14): low two bits hsState (visibility), high byte dt
// (substream type); reserved bits in between are ignored.
constexpr uint16_t kHsStateMask = 0x0003;
constexpr uint8_t kHighByteFlag = 0x01;
constexpr uint16_t kSheetTypeShift = 8;

// BOF ([MS-XLS] §2.4.21): field layout and the constants required of a
// workbook globals substream.
constexpr size_t kBofFieldSize = 4;  // vers (2) + dt (2)
constexpr uint16_t kBofVersBiff8 = 0x0600;
constexpr uint16_t kBofDtGlobals = 0x0005;

// FILEPASS ([MS-XLS] §2.4.117): wEncryptionType 0x0000 selects XOR
// obfuscation, 0x0001 selects RC4. An RC4 payload starts with
// EncryptionVersionInfo ([MS-OFFCRYPTO] §2.1.4): vMajor 0x0001 selects the
// basic RC4 header (§2.3.6.1); 0x0002..0x0004 select the RC4 CryptoAPI header
// (§2.3.5.1).
constexpr size_t kFilePassTypeOffset = 0;
constexpr size_t kFilePassVersionMajorOffset = 2;
constexpr size_t kFilePassVersionMinorOffset = 4;
constexpr size_t kFilePassXorMinSize =
    6;  // wEncryptionType (2) + XORObfuscation (4)
constexpr size_t kFilePassRc4MinSize = 6;  // version major + minor
constexpr uint16_t kFilePassXor = 0x0000;
constexpr uint16_t kFilePassRc4 = 0x0001;
constexpr uint16_t kRc4BasicMajor = 0x0001;
constexpr uint16_t kRc4BasicMinor = 0x0001;
constexpr uint16_t kRc4CryptoApiMajorMin = 0x0002;
constexpr uint16_t kRc4CryptoApiMajorMax = 0x0004;
constexpr uint16_t kRc4CryptoApiMinor = 0x0002;

// XF ([MS-XLS] §2.4.173): ifnt (2), ifmt (2), the flag word (2), then the
// 14-byte CellXF body. CellXF ([MS-XLS] §2.5.20) packs alignment into the
// first four bytes, borders into the next four, and fill into the last six.
constexpr size_t kXfMinSize = 20;
constexpr size_t kXfFontOffset = 0;
constexpr size_t kXfFormatOffset = 2;
constexpr size_t kXfFlagsOffset = 4;
constexpr uint16_t kXfLockedFlag = 0x0001;
constexpr uint16_t kXfHiddenFlag = 0x0002;
constexpr uint16_t kXfStyleFlag = 0x0004;
constexpr uint16_t kXfParentMask = 0xFFF0;
constexpr uint16_t kXfParentShift = 4;

// CellXF alignment: alc (3 bits), fWrap (1), alcV (3 bits), fJustLast (1),
// then trot (1 byte) and cIndent/fShrinkToFit/reserved1/iReadOrder (1 byte).
constexpr size_t kXfAlignOffset = 6;
constexpr size_t kXfRotationOffset = 7;
constexpr size_t kXfIndentOffset = 8;
constexpr uint8_t kXfHorizontalMask = 0x07;
constexpr uint8_t kXfWrapFlag = 0x08;
constexpr uint8_t kXfJustLastFlag = 0x80;  // fJustLast, high bit of alc byte
constexpr uint8_t kXfVerticalMask = 0x70;
constexpr uint8_t kXfVerticalShift = 4;
constexpr uint8_t kXfIndentMask = 0x0F;
constexpr uint8_t kXfShrinkFlag = 0x10;
constexpr uint8_t kXfReadOrderMask = 0xC0;
constexpr uint8_t kXfReadOrderShift = 6;
constexpr uint8_t kMaxReadOrder = 2;          // iReadOrder 0..2
constexpr uint8_t kMaxHorizontalAlign = 7;    // HorizAlign 0..7
constexpr uint8_t kDefaultVerticalAlign = 2;  // bottom
constexpr uint8_t kMaxVerticalAlign = 4;      // VertAlign 0..4
constexpr uint8_t kVerticalTextRotation = 255;

// CellXF border: dgLeft/dgRight/dgTop/dgBottom (4 bits each) and
// icvLeft/icvRight/grbitDiag in the first DWORD; icvTop/icvBottom/icvDiag/
// dgDiag/fHasXFExt/fls in the second; icvFore/icvBack in the trailing WORD.
constexpr size_t kXfBorderOffset = 10;
constexpr size_t kXfBorderColorsOffset = 14;
constexpr size_t kXfFillColorsOffset = 18;
constexpr uint32_t kXfBorderLeftStyleMask = 0x0000000F;
constexpr uint32_t kXfBorderRightStyleMask = 0x000000F0;
constexpr uint32_t kXfBorderTopStyleMask = 0x00000F00;
constexpr uint32_t kXfBorderBottomStyleMask = 0x0000F000;
constexpr uint32_t kXfBorderLeftColorMask = 0x007F0000;
constexpr uint32_t kXfBorderRightColorMask = 0x3F800000;
constexpr uint32_t kXfBorderLeftColorShift = 16;
constexpr uint32_t kXfBorderRightColorShift = 23;
constexpr uint32_t kXfBorderTopColorMask = 0x0000007F;
constexpr uint32_t kXfBorderBottomColorMask = 0x00003F80;
constexpr uint32_t kXfBorderBottomColorShift = 7;
constexpr uint32_t kXfDiagDownFlag = 0x40000000;  // fdiagDown: TL -> BR
constexpr uint32_t kXfDiagUpFlag = 0x80000000;    // fdiagUp: BL -> TR
constexpr uint32_t kXfDiagColorMask = 0x001FC000;
constexpr uint32_t kXfDiagColorShift = 14;
constexpr uint32_t kXfDiagStyleMask = 0x01E00000;
constexpr uint32_t kXfDiagStyleShift = 21;
constexpr uint32_t kXfFillPatternMask = 0xFC000000;
constexpr uint32_t kXfFillPatternShift = 26;
constexpr uint8_t kMaxFillPattern = 18;  // FillPattern 0..18
constexpr uint8_t kMaxBorderStyle = 13;  // BorderStyle 0..13
// Defensive ceiling on FONT/XF records in the globals substream. Real
// workbooks hold far fewer; the cap keeps a crafted stream from growing the
// style tables (and the writer's dedup passes) without bound.
constexpr size_t kMaxFontRecords = 4096;
constexpr size_t kMaxXfRecords = 4096;
constexpr uint16_t kXfFillForeColorMask = 0x007F;
constexpr uint16_t kXfFillBackColorMask = 0x3F80;
constexpr uint16_t kXfFillBackColorShift = 7;
// IcvXF ([MS-XLS] §2.5.20) allows 0x48 as an alias of 0x40, the system
// foreground. The writer only understands 0..65, so fold the alias here.
constexpr uint8_t kIcvAutoColorAlias = 0x48;
constexpr uint8_t kIcvSystemForeground = 0x40;

uint8_t IcvOrSystemForeground(uint8_t index) {
  return index == kIcvAutoColorAlias ? kIcvSystemForeground : index;
}

// FORMAT ([MS-XLS] §2.4.166): ifmt (2), then stFormat as an XLUnicodeString
// (cch u16, flags u8, characters).
constexpr size_t kFormatIdOffset = 0;
constexpr size_t kFormatCchOffset = 2;
constexpr size_t kFormatFlagsOffset = 4;
constexpr size_t kFormatCharsOffset = 5;
constexpr uint8_t kStringHighByteFlag = 0x01;

// FONT ([MS-XLS] §2.4.146): dyHeight through unused3, then fontName as a
// ShortXLUnicodeString (cch u8, flags u8, characters).
constexpr size_t kFontHeightOffset = 0;
constexpr size_t kFontFlagsOffset = 2;
constexpr size_t kFontColorOffset = 4;
constexpr size_t kFontWeightOffset = 6;
constexpr size_t kFontScriptOffset = 8;
constexpr size_t kFontUnderlineOffset = 10;
constexpr size_t kFontFamilyOffset = 11;
constexpr size_t kFontCharsetOffset = 12;
constexpr size_t kFontNameOffset = 14;       // cch
constexpr size_t kFontNameCharsOffset = 16;  // first character
constexpr uint16_t kFontItalicFlag = 0x0002;
constexpr uint16_t kFontStrikeOutFlag = 0x0008;
constexpr uint16_t kFontOutlineFlag = 0x0010;
constexpr uint16_t kFontShadowFlag = 0x0020;
constexpr uint16_t kFontCondenseFlag = 0x0040;
constexpr uint16_t kFontExtendFlag = 0x0080;

// XLUnicodeString ([MS-XLS] §2.5.293): fHighByte selects one or two bytes
// per character.
size_t StringCharBytes(uint16_t cch, bool high_byte) {
  return high_byte ? static_cast<size_t>(cch) * 2 : static_cast<size_t>(cch);
}

std::expected<model::SheetEntry, Error> ParseBoundSheet(const Record& rec) {
  const Bytes data = rec.data;
  if (data.size() < kBoundSheetHeaderSize) {
    return std::unexpected(Error{"BOUNDSHEET record too short"});
  }
  const uint8_t cch = data[kBoundSheetCchOffset];
  const bool high_byte = (data[kBoundSheetHighByteOffset] & kHighByteFlag) != 0;
  const size_t char_bytes =
      high_byte ? static_cast<size_t>(cch) * 2 : static_cast<size_t>(cch);
  if (data.size() - kBoundSheetHeaderSize < char_bytes) {
    return std::unexpected(Error{"BOUNDSHEET name out of bounds"});
  }
  const Bytes chars = data.subspan(kBoundSheetHeaderSize, char_bytes);

  model::SheetEntry entry;
  entry.boundsheet_pos = base::U32(data, kBoundSheetPosOffset);
  const uint16_t grbit = base::U16(data, kBoundSheetGrbitOffset);
  switch (grbit & kHsStateMask) {
    case 0:
      entry.visibility = model::SheetVisibility::kVisible;
      break;
    case 1:
      entry.visibility = model::SheetVisibility::kHidden;
      break;
    case 2:
      entry.visibility = model::SheetVisibility::kVeryHidden;
      break;
    default:
      return std::unexpected(Error{"BOUNDSHEET hsState 3 is reserved"});
  }
  switch (grbit >> kSheetTypeShift) {
    case 0x0000:
      entry.type = model::SheetType::kWorksheet;
      break;
    case 0x0001:
      entry.type = model::SheetType::kMacroSheet;
      break;
    case 0x0002:
      entry.type = model::SheetType::kChart;
      break;
    case 0x0006:
      entry.type = model::SheetType::kVbaModule;
      break;
    default:
      return std::unexpected(Error{"BOUNDSHEET dt is not a known sheet type"});
  }
  entry.name =
      high_byte ? detail::Utf16BytesToUtf8(chars) : detail::Latin1ToUtf8(chars);
  return entry;
}

// FontIndex ([MS-XLS] §2.5.30): the ifnt value stored in an XF references the
// font collection, but identifier 4 is skipped — fonts 0-3 are the first four
// FONT records and identifier 5 references the fifth. Returns the index into
// the parsed FONT record vector; identifier 4 is a spec-level gap that real
// writers never emit, so it is rejected as invalid.
std::expected<uint16_t, Error> NormalizeFontIndex(uint16_t ifnt) {
  if (ifnt == 4) {
    return std::unexpected(Error{"XF references undefined font index 4"});
  }
  return ifnt < 5 ? ifnt : static_cast<uint16_t>(ifnt - 1);
}

// Reserved BorderStyle values (14, 15) have no ECMA-376 counterpart. The
// edge is dropped and the event counted so the caller can surface it.
uint8_t BorderStyleOrNone(uint32_t raw, model::Diagnostics& diagnostics) {
  if (raw > kMaxBorderStyle) {
    ++diagnostics.unmapped_xf_values;
    return 0;
  }
  return static_cast<uint8_t>(raw);
}

// XF ([MS-XLS] §2.4.173): a cell's ixfe indexes the collection of XF
// records in the order they appear in the globals substream. The CellXF
// body ([MS-XLS] §2.5.20) supplies alignment, borders and fill; StyleXF
// records use the same byte offsets, so one parser covers both.
std::expected<model::Xf, Error> ParseXf(const Record& rec,
                                        model::Diagnostics& diagnostics) {
  const Bytes data = rec.data;
  if (data.size() < kXfMinSize) {
    return std::unexpected(Error{"XF record too short"});
  }
  model::Xf xf;
  auto font_index = NormalizeFontIndex(base::U16(data, kXfFontOffset));
  if (!font_index) {
    return std::unexpected(std::move(font_index.error()));
  }
  xf.font_index = *font_index;
  xf.format_index = base::U16(data, kXfFormatOffset);
  const uint16_t flags = base::U16(data, kXfFlagsOffset);
  xf.locked = (flags & kXfLockedFlag) != 0;
  xf.hidden = (flags & kXfHiddenFlag) != 0;
  xf.is_style = (flags & kXfStyleFlag) != 0;
  xf.parent = static_cast<uint16_t>((flags & kXfParentMask) >> kXfParentShift);

  const uint8_t align = data[kXfAlignOffset];
  xf.alignment.horizontal = align & kXfHorizontalMask;
  xf.alignment.wrap = (align & kXfWrapFlag) != 0;
  xf.alignment.vertical =
      static_cast<uint8_t>((align & kXfVerticalMask) >> kXfVerticalShift);
  xf.alignment.justify_last = (align & kXfJustLastFlag) != 0;
  if (xf.alignment.vertical > kMaxVerticalAlign) {
    xf.alignment.vertical = kDefaultVerticalAlign;
    ++diagnostics.unmapped_xf_values;
  }
  xf.alignment.rotation = data[kXfRotationOffset];
  if (xf.alignment.rotation > 180 &&
      xf.alignment.rotation != kVerticalTextRotation) {
    xf.alignment.rotation = 0;
    ++diagnostics.unmapped_xf_values;
  }
  const uint8_t indent = data[kXfIndentOffset];
  xf.alignment.indent = indent & kXfIndentMask;
  xf.alignment.shrink_to_fit = (indent & kXfShrinkFlag) != 0;
  xf.alignment.reading_order =
      static_cast<uint8_t>((indent & kXfReadOrderMask) >> kXfReadOrderShift);
  if (xf.alignment.reading_order > kMaxReadOrder) {
    xf.alignment.reading_order = 0;
    ++diagnostics.unmapped_xf_values;
  }
  xf.alignment.applied =
      xf.alignment.horizontal != 0 ||
      xf.alignment.vertical != kDefaultVerticalAlign ||
      xf.alignment.rotation != 0 || xf.alignment.indent != 0 ||
      xf.alignment.reading_order != 0 || xf.alignment.justify_last ||
      xf.alignment.wrap || xf.alignment.shrink_to_fit;

  const uint32_t border = base::U32(data, kXfBorderOffset);
  xf.border.left_style =
      BorderStyleOrNone(border & kXfBorderLeftStyleMask, diagnostics);
  xf.border.right_style =
      BorderStyleOrNone((border & kXfBorderRightStyleMask) >> 4, diagnostics);
  xf.border.top_style =
      BorderStyleOrNone((border & kXfBorderTopStyleMask) >> 8, diagnostics);
  xf.border.bottom_style =
      BorderStyleOrNone((border & kXfBorderBottomStyleMask) >> 12, diagnostics);
  xf.border.left_color =
      static_cast<uint8_t>(IcvOrSystemForeground(static_cast<uint8_t>(
          (border & kXfBorderLeftColorMask) >> kXfBorderLeftColorShift)));
  xf.border.right_color = IcvOrSystemForeground(static_cast<uint8_t>(
      (border & kXfBorderRightColorMask) >> kXfBorderRightColorShift));

  const uint32_t border_colors = base::U32(data, kXfBorderColorsOffset);
  xf.border.top_color = IcvOrSystemForeground(
      static_cast<uint8_t>(border_colors & kXfBorderTopColorMask));
  xf.border.bottom_color = IcvOrSystemForeground(static_cast<uint8_t>(
      (border_colors & kXfBorderBottomColorMask) >> kXfBorderBottomColorShift));
  xf.border.diag_down = (border & kXfDiagDownFlag) != 0;
  xf.border.diag_up = (border & kXfDiagUpFlag) != 0;
  xf.border.diag_color = IcvOrSystemForeground(static_cast<uint8_t>(
      (border_colors & kXfDiagColorMask) >> kXfDiagColorShift));
  xf.border.diag_style = BorderStyleOrNone(
      (border_colors & kXfDiagStyleMask) >> kXfDiagStyleShift, diagnostics);
  xf.border.applied =
      xf.border.left_style != 0 || xf.border.right_style != 0 ||
      xf.border.top_style != 0 || xf.border.bottom_style != 0 ||
      (xf.border.diag_style != 0 && (xf.border.diag_up || xf.border.diag_down));

  xf.fill.pattern = static_cast<uint8_t>((border_colors & kXfFillPatternMask) >>
                                         kXfFillPatternShift);
  if (xf.fill.pattern > kMaxFillPattern) {
    xf.fill.pattern = 0;
    ++diagnostics.unmapped_xf_values;
  }
  const uint16_t fill_colors = base::U16(data, kXfFillColorsOffset);
  xf.fill.fore_color = IcvOrSystemForeground(
      static_cast<uint8_t>(fill_colors & kXfFillForeColorMask));
  xf.fill.back_color = IcvOrSystemForeground(static_cast<uint8_t>(
      (fill_colors & kXfFillBackColorMask) >> kXfFillBackColorShift));
  xf.fill.applied = xf.fill.pattern != 0;
  return xf;
}

// FORMAT ([MS-XLS] §2.4.166): ifmt plus the custom format string.
std::expected<model::NumberFormat, Error> ParseFormat(const Record& rec) {
  const Bytes data = rec.data;
  if (data.size() < kFormatCharsOffset) {
    return std::unexpected(Error{"FORMAT record too short"});
  }
  const uint16_t cch = base::U16(data, kFormatCchOffset);
  const bool high_byte = (data[kFormatFlagsOffset] & kStringHighByteFlag) != 0;
  const size_t char_bytes = StringCharBytes(cch, high_byte);
  if (data.size() - kFormatCharsOffset < char_bytes) {
    return std::unexpected(Error{"FORMAT string out of bounds"});
  }
  model::NumberFormat format;
  format.id = base::U16(data, kFormatIdOffset);
  const Bytes chars = data.subspan(kFormatCharsOffset, char_bytes);
  format.code =
      high_byte ? detail::Utf16BytesToUtf8(chars) : detail::Latin1ToUtf8(chars);
  return format;
}

// FONT ([MS-XLS] §2.4.146). The spec requires a UTF-16 font name, but the
// compressed form is accepted as well.
std::expected<model::Font, Error> ParseFont(const Record& rec) {
  const Bytes data = rec.data;
  if (data.size() < kFontNameCharsOffset) {
    return std::unexpected(Error{"FONT record too short"});
  }
  const uint16_t cch = data[kFontNameOffset];
  const bool high_byte = (data[kFontNameOffset + 1] & kStringHighByteFlag) != 0;
  const size_t char_bytes = StringCharBytes(cch, high_byte);
  if (data.size() - kFontNameCharsOffset < char_bytes) {
    return std::unexpected(Error{"FONT name out of bounds"});
  }
  model::Font font;
  font.height_twips = base::U16(data, kFontHeightOffset);
  const uint16_t flags = base::U16(data, kFontFlagsOffset);
  font.italic = (flags & kFontItalicFlag) != 0;
  font.strikeout = (flags & kFontStrikeOutFlag) != 0;
  font.outline = (flags & kFontOutlineFlag) != 0;
  font.shadow = (flags & kFontShadowFlag) != 0;
  font.condense = (flags & kFontCondenseFlag) != 0;
  font.extend = (flags & kFontExtendFlag) != 0;
  font.color_index = base::U16(data, kFontColorOffset);
  font.color_set = true;
  font.weight = base::U16(data, kFontWeightOffset);
  font.script = base::U16(data, kFontScriptOffset);
  font.underline = data[kFontUnderlineOffset];
  font.family = data[kFontFamilyOffset];
  font.charset = data[kFontCharsetOffset];
  const Bytes name = data.subspan(kFontNameCharsOffset, char_bytes);
  font.name =
      high_byte ? detail::Utf16BytesToUtf8(name) : detail::Latin1ToUtf8(name);
  return font;
}

// Consumes the SST and the Continue records that follow it. The SST payload is
// the first segment; each record after it extends the table. Any other record
// ends the chain and is returned through `pending` for the caller to handle.
std::expected<void, Error> ReadSstChain(RecordStream& records, Record first,
                                        std::optional<Record>& pending,
                                        model::Workbook& workbook) {
  std::vector<Bytes> segments{first.data};
  for (;;) {
    auto next = records.Next();
    if (!next) {
      return std::unexpected(std::move(next.error()));
    }
    if (!next->has_value()) {
      // End of stream while the chain was open: let the globals loop report
      // the missing EOF, which names the real problem.
      return {};
    }
    if ((*next)->id != kRecContinue) {
      pending = **next;
      break;
    }
    segments.push_back((*next)->data);
  }
  auto strings = ParseSst(segments);
  if (!strings) {
    return std::unexpected(
        ErrorAt(std::move(strings.error().message), first.offset));
  }
  workbook.sst_total = strings->total;
  workbook.sst = std::move(strings->strings);
  return {};
}

// CalcCount/CalcMode/CalcPrecision/CalcRefMode/CalcDelta/CalcIter
// ([MS-XLS] §2.4.31-36) belong to the workbook globals. This focused pass
// reads them without touching the main globals walk; a stream without any of
// the records leaves Workbook::calc unset, so no <calcPr> is written.
std::expected<std::optional<model::CalcSettings>, Error> ParseCalcSettings(
    Bytes stream) {
  RecordStream records(stream);
  model::CalcSettings calc;
  bool found = false;
  for (;;) {
    auto next = records.Next();
    if (!next) {
      return std::unexpected(std::move(next.error()));
    }
    if (!next->has_value()) {
      break;
    }
    const Record& rec = **next;
    if (rec.id == kRecEof) {
      break;  // end of the globals substream
    }
    switch (rec.id) {
      case kRecCalcCount: {
        if (rec.data.size() < 2) {
          return std::unexpected(
              ErrorAt("CALCCOUNT record too short", rec.offset));
        }
        calc.iterations = base::U16(rec.data, 0);
        calc.iterations_set = true;
        found = true;
        break;
      }
      case kRecCalcMode: {
        if (rec.data.size() < 2) {
          return std::unexpected(
              ErrorAt("CALCMODE record too short", rec.offset));
        }
        const uint16_t mode = base::U16(rec.data, 0);
        if (mode != 0 && mode != 1 && mode != 0xFFFF) {
          return std::unexpected(
              ErrorAt("CALCMODE value is invalid", rec.offset));
        }
        calc.mode = mode;
        calc.mode_set = true;
        found = true;
        break;
      }
      case kRecCalcPrecision: {
        if (rec.data.size() < 2) {
          return std::unexpected(
              ErrorAt("CALCPRECISION record too short", rec.offset));
        }
        const uint16_t value = base::U16(rec.data, 0);
        if (value > 1) {
          return std::unexpected(
              ErrorAt("CALCPRECISION value is not 0 or 1", rec.offset));
        }
        calc.full_precision = value != 0;
        calc.precision_set = true;
        found = true;
        break;
      }
      case kRecCalcRefMode: {
        if (rec.data.size() < 2) {
          return std::unexpected(
              ErrorAt("CALCREFMODE record too short", rec.offset));
        }
        const uint16_t value = base::U16(rec.data, 0);
        if (value > 1) {
          return std::unexpected(
              ErrorAt("CALCREFMODE value is not 0 or 1", rec.offset));
        }
        calc.a1_mode = value != 0;
        calc.ref_mode_set = true;
        found = true;
        break;
      }
      case kRecCalcDelta: {
        if (rec.data.size() < 8) {
          return std::unexpected(
              ErrorAt("CALCDELTA record too short", rec.offset));
        }
        const uint64_t bits = base::U64(rec.data, 0);
        double delta = 0.0;
        std::memcpy(&delta, &bits, sizeof(delta));
        if (!std::isfinite(delta) || delta < 0.0) {
          return std::unexpected(
              ErrorAt("CALCDELTA value is out of range", rec.offset));
        }
        calc.delta = delta;
        calc.delta_set = true;
        found = true;
        break;
      }
      case kRecCalcIter: {
        if (rec.data.size() < 2) {
          return std::unexpected(
              ErrorAt("CALCITER record too short", rec.offset));
        }
        const uint16_t value = base::U16(rec.data, 0);
        if (value > 1) {
          return std::unexpected(
              ErrorAt("CALCITER value is not 0 or 1", rec.offset));
        }
        calc.iterate = value != 0;
        calc.iterate_set = true;
        found = true;
        break;
      }
      default:
        break;
    }
  }
  if (!found) {
    return std::optional<model::CalcSettings>{};
  }
  return std::optional<model::CalcSettings>{std::move(calc)};
}

// FILEPASS ([MS-XLS] §2.4.117) marks an encrypted workbook and MUST appear
// before the encrypted records. Scanning ahead is required: the records after
// it are encrypted, so parsing them as FONT/FORMAT produces misleading
// "out of bounds" errors. This only classifies the marker; no de-obfuscation
// is attempted.
struct FilePassInfo {
  uint16_t encryption_type = 0;  // wEncryptionType
  uint16_t version_major = 0;    // RC4 EncryptionVersionInfo.vMajor
  uint16_t version_minor = 0;    // RC4 EncryptionVersionInfo.vMinor
};

std::expected<std::optional<FilePassInfo>, Error> ScanFilePass(Bytes stream) {
  RecordStream records(stream);
  for (;;) {
    auto next = records.Next();
    if (!next || !next->has_value()) {
      return std::optional<FilePassInfo>{};  // malformed: main loop reports
    }
    const Record& rec = **next;
    if (rec.id == kRecEof) {
      return std::optional<FilePassInfo>{};
    }
    if (rec.id != kRecFilePass) {
      continue;
    }
    if (rec.data.size() < 2) {
      return std::unexpected(ErrorAt("FILEPASS record too short", rec.offset));
    }
    FilePassInfo info;
    info.encryption_type = base::U16(rec.data, kFilePassTypeOffset);
    if (info.encryption_type == kFilePassXor) {
      if (rec.data.size() < kFilePassXorMinSize) {
        return std::unexpected(
            ErrorAt("FILEPASS XORObfuscation is too short", rec.offset));
      }
      return std::optional<FilePassInfo>{info};
    }
    if (info.encryption_type != kFilePassRc4) {
      return std::unexpected(
          ErrorAt(std::format("unknown FILEPASS wEncryptionType 0x{:04X}",
                              info.encryption_type),
                  rec.offset));
    }
    if (rec.data.size() < kFilePassRc4MinSize) {
      return std::unexpected(
          ErrorAt("FILEPASS RC4 header is too short", rec.offset));
    }
    info.version_major = base::U16(rec.data, kFilePassVersionMajorOffset);
    info.version_minor = base::U16(rec.data, kFilePassVersionMinorOffset);
    if (info.version_major != kRc4BasicMajor &&
        (info.version_major < kRc4CryptoApiMajorMin ||
         info.version_major > kRc4CryptoApiMajorMax)) {
      return std::unexpected(
          ErrorAt(std::format("unknown FILEPASS RC4 version 0x{:04X}.0x{:04X}",
                              info.version_major, info.version_minor),
                  rec.offset));
    }
    // [MS-OFFCRYPTO] §2.3.6.1 pins basic RC4 at 1.1 and §2.3.5.1 pins RC4
    // CryptoAPI at major 2..4 with minor 2; reject mismatched minor versions.
    const bool basic = info.version_major == kRc4BasicMajor;
    const bool minor_ok = basic ? info.version_minor == kRc4BasicMinor
                                : info.version_minor == kRc4CryptoApiMinor;
    if (!minor_ok) {
      return std::unexpected(
          ErrorAt(std::format("unknown FILEPASS RC4 version 0x{:04X}.0x{:04X}",
                              info.version_major, info.version_minor),
                  rec.offset));
    }
    return std::optional<FilePassInfo>{info};
  }
}

// Names the encryption family so the caller knows which password path (or
// which rejection) applies. Once a password is supplied the error changes
// from "not supported" to "not implemented yet": the option is wired through
// the parser API, but M6 batch 1 does not verify or decrypt.
std::string FilePassMessage(const FilePassInfo& info,
                            const ParseOptions& options) {
  std::string message = "workbook is encrypted (FILEPASS ";
  if (info.encryption_type == kFilePassXor) {
    message += "wEncryptionType 0x0000: XOR obfuscation)";
  } else if (info.version_major == kRc4BasicMajor) {
    message +=
        std::format("wEncryptionType 0x0001, RC4 version 0x{:04X}.0x{:04X})",
                    info.version_major, info.version_minor);
  } else {
    message += std::format(
        "wEncryptionType 0x0001, RC4 CryptoAPI version 0x{:04X}.0x{:04X})",
        info.version_major, info.version_minor);
  }
  if (!options.password.has_value()) {
    message += "; decryption is not supported";
  } else if (info.encryption_type == kFilePassXor) {
    message += "; password supplied but XOR obfuscation is not supported";
  } else {
    message += "; password supplied but RC4 decryption is not yet implemented";
  }
  return message;
}

}  // namespace

std::expected<model::Workbook, Error> ParseGlobals(
    Bytes stream, const ParseOptions& options) {
  RecordStream records(stream);
  auto first = records.Next();
  if (!first) {
    return std::unexpected(std::move(first.error()));
  }
  if (!first->has_value()) {
    return std::unexpected(Error{"workbook stream is empty"});
  }
  if ((*first)->id != kRecBof) {
    return std::unexpected(
        ErrorAt("workbook globals do not start with BOF", (*first)->offset));
  }
  if (const Bytes bof = (*first)->data; bof.size() < kBofFieldSize) {
    return std::unexpected(ErrorAt("BOF record too short", (*first)->offset));
  } else {
    // [MS-XLS] §2.4.21: the globals substream BOF has vers = 0x0600 (BIFF8)
    // and dt = 0x0005 (workbook globals).
    const uint16_t vers = base::U16(bof, 0);
    const uint16_t dt = base::U16(bof, 2);
    if (vers != kBofVersBiff8) {
      return std::unexpected(
          ErrorAt("BOF vers is not BIFF8 (0x0600)", (*first)->offset));
    }
    if (dt != kBofDtGlobals) {
      return std::unexpected(
          ErrorAt("BOF dt is not workbook globals (0x0005)", (*first)->offset));
    }
  }

  // Encryption is detected before record parsing so encrypted payloads never
  // reach FONT/FORMAT handlers and surface as misleading bounds errors.
  auto file_pass = ScanFilePass(stream);
  if (!file_pass) {
    return std::unexpected(std::move(file_pass.error()));
  }
  if (file_pass->has_value()) {
    return std::unexpected(Error{FilePassMessage(**file_pass, options)});
  }

  model::Workbook workbook;
  bool has_sst = false;
  std::optional<Record> pending;
  for (;;) {
    if (!pending.has_value()) {
      auto next = records.Next();
      if (!next) {
        return std::unexpected(std::move(next.error()));
      }
      if (!next->has_value()) {
        return std::unexpected(Error{"workbook globals have no EOF"});
      }
      pending = **next;
    }
    const Record rec = *pending;
    pending.reset();

    if (rec.id == kRecEof) {
      break;
    }
    switch (rec.id) {
      case kRecCodepage: {
        if (rec.data.size() < 2) {
          return std::unexpected(
              ErrorAt("CODEPAGE record too short", rec.offset));
        }
        workbook.codepage = base::U16(rec.data, 0);
        workbook.codepage_name =
            std::string(base::CodepageName(workbook.codepage));
        break;
      }
      case kRecBoundSheet: {
        auto sheet = ParseBoundSheet(rec);
        if (!sheet) {
          return std::unexpected(
              ErrorAt(std::move(sheet.error().message), rec.offset));
        }
        workbook.sheets.push_back(std::move(*sheet));
        break;
      }
      case kRecSst: {
        if (has_sst) {
          return std::unexpected(ErrorAt("duplicate SST record", rec.offset));
        }
        has_sst = true;
        auto read = ReadSstChain(records, rec, pending, workbook);
        if (!read) {
          return std::unexpected(std::move(read.error()));
        }
        break;
      }
      case kRecFont: {
        if (workbook.styles.fonts.size() >= kMaxFontRecords) {
          return std::unexpected(ErrorAt("too many FONT records", rec.offset));
        }
        auto font = ParseFont(rec);
        if (!font) {
          return std::unexpected(
              ErrorAt(std::move(font.error().message), rec.offset));
        }
        workbook.styles.fonts.push_back(std::move(*font));
        break;
      }
      case kRecFormat: {
        auto format = ParseFormat(rec);
        if (!format) {
          return std::unexpected(
              ErrorAt(std::move(format.error().message), rec.offset));
        }
        workbook.styles.number_formats.push_back(std::move(*format));
        break;
      }
      case kRecXf: {
        if (workbook.styles.xfs.size() >= kMaxXfRecords) {
          return std::unexpected(ErrorAt("too many XF records", rec.offset));
        }
        auto xf = ParseXf(rec, workbook.diagnostics);
        if (!xf) {
          return std::unexpected(
              ErrorAt(std::move(xf.error().message), rec.offset));
        }
        workbook.styles.xfs.push_back(*xf);
        break;
      }
      case kRecWindow1: {
        auto window = detail::ParseWindow1(rec);
        if (!window) {
          return std::unexpected(
              ErrorAt(std::move(window.error().message), rec.offset));
        }
        workbook.windows.push_back(*window);
        break;
      }
      case kRecDate1904: {
        auto date1904 = detail::ParseDate1904(rec);
        if (!date1904) {
          return std::unexpected(
              ErrorAt(std::move(date1904.error().message), rec.offset));
        }
        workbook.date1904 = *date1904;
        break;
      }
      case kRecLbl: {
        auto name = detail::ParseLbl(rec);
        if (!name) {
          return std::unexpected(
              ErrorAt(std::move(name.error().message), rec.offset));
        }
        if (*name) {
          workbook.defined_names.push_back(std::move(**name));
        } else {
          ++workbook.diagnostics.skipped_defined_names;
        }
        break;
      }
      case kRecStyle: {
        auto style = detail::ParseStyle(rec);
        if (!style) {
          return std::unexpected(
              ErrorAt(std::move(style.error().message), rec.offset));
        }
        workbook.styles.named_styles.push_back(std::move(*style));
        break;
      }
      case kRecPalette: {
        auto palette = detail::ParsePalette(rec);
        if (!palette) {
          return std::unexpected(
              ErrorAt(std::move(palette.error().message), rec.offset));
        }
        workbook.palette = std::move(*palette);
        break;
      }
      case kRecFnGroupCount: {
        auto count = detail::ParseBuiltInFnGroupCount(rec);
        if (!count) {
          return std::unexpected(
              ErrorAt(std::move(count.error().message), rec.offset));
        }
        workbook.builtin_fn_group_count = *count;
        break;
      }
      // External-reference records describe links into other workbooks. The
      // converter writes values, not links, so they are skipped as a group
      // and only counted (the count surfaces coverage gaps).
      case kRecSupBook:
      case kRecExternSheet:
      case kRecExternName:
        ++workbook.diagnostics.external_link_records;
        break;
      // Recognized records with no SpreadsheetML counterpart in this batch.
      case kRecWriteAccess:  // author metadata is not carried over
      case kRecXct:          // external cell cache; values are not written
      case kRecCrn:
      case kRecFileSharing:      // read-only recommendation, no IR field
      case kRecMsoDrawingGroup:  // drawing container, M4 batch B
      case kRecHLink:            // worksheet-level record, M4 batch B
        break;
      default:
        // Unknown records are skipped: RecordStream already consumed exactly
        // `rec.size` payload bytes. One warning per record would be unbounded,
        // so only the aggregate is kept.
        ++workbook.diagnostics.unknown_records;
        break;
    }
  }
  // FontIndex ([MS-XLS] §2.5.30): ifnt values 0-3 map directly; 4 is a gap
  // (the built-in fourth font is never a record) and n >= 5 references FONT
  // record n - 1. ParseXf already normalized ifnt into the fonts vector
  // index, so a plain bounds check detects corruption here. With no FONT
  // record at all, only the implicit default (0) is valid.
  for (const model::Xf& xf : workbook.styles.xfs) {
    const bool dangling = workbook.styles.fonts.empty()
                              ? xf.font_index != 0
                              : xf.font_index >= workbook.styles.fonts.size();
    if (dangling) {
      return std::unexpected(Error{"XF font index is out of range"});
    }
  }
  return workbook;
}

std::expected<model::Workbook, Error> ParseWorkbook(
    Bytes stream, const ParseOptions& options) {
  auto workbook = ParseGlobals(stream, options);
  if (!workbook) {
    return workbook;
  }
  auto calc = ParseCalcSettings(stream);
  if (!calc) {
    return std::unexpected(std::move(calc.error()));
  }
  workbook->calc = std::move(*calc);
  for (auto& sheet : workbook->sheets) {
    if (!model::IsWritable(sheet.type)) {
      continue;
    }
    auto data = ParseSheet(stream, sheet.boundsheet_pos);
    if (!data) {
      return std::unexpected(std::move(data.error()));
    }
    for (const model::Cell& cell : data->cells) {
      const auto* text = std::get_if<model::Text>(&cell.value);
      if (text != nullptr && text->sst_index >= workbook->sst.size()) {
        return std::unexpected(
            Error{"LABELSST shared-string index is out of range"});
      }
      // ixfe ([MS-XLS] §2.5.168 IXFCell) indexes the XF collection. When the
      // stream carries no XF record at all (synthetic or degenerate input)
      // every cell uses the implicit default format, so there is nothing to
      // validate. Otherwise the index must be in range, and 0 means "ignore
      // the format index" while any other value must reference a cell XF
      // (grbit.fStyle = 0), never a style XF.
      if (!workbook->styles.xfs.empty()) {
        if (cell.xf_index >= workbook->styles.xfs.size()) {
          return std::unexpected(Error{"cell XF index is out of range"});
        }
        if (cell.xf_index != 0 &&
            workbook->styles.xfs[cell.xf_index].is_style) {
          return std::unexpected(Error{"cell ixfe references a style XF"});
        }
      }
    }
    // ColInfo.ixfe and Row.ixfe_val are IXFCell indexes too ([MS-XLS]
    // §2.5.168). Both are bounds-checked, and a non-zero value must point at
    // a cell XF; style XFs are not valid geometry formats. Rows only carry a
    // meaningful index when fGhostDirty is set.
    if (!workbook->styles.xfs.empty()) {
      for (const model::ColumnInfo& column : data->columns) {
        if (column.xf_index >= workbook->styles.xfs.size()) {
          return std::unexpected(Error{"COLINFO XF index is out of range"});
        }
        if (column.xf_index != 0 &&
            workbook->styles.xfs[column.xf_index].is_style) {
          return std::unexpected(Error{"COLINFO ixfe references a style XF"});
        }
      }
      for (const model::RowInfo& row : data->rows) {
        if (!row.formatted) {
          continue;
        }
        if (row.xf_index >= workbook->styles.xfs.size()) {
          return std::unexpected(Error{"ROW XF index is out of range"});
        }
        if (row.xf_index != 0 && workbook->styles.xfs[row.xf_index].is_style) {
          return std::unexpected(Error{"ROW ixfe references a style XF"});
        }
      }
    }
    sheet.cells = std::move(data->cells);
    sheet.columns = std::move(data->columns);
    sheet.rows = std::move(data->rows);
    sheet.merges = std::move(data->merges);
    sheet.warnings = std::move(data->warnings);
    sheet.default_col_width = data->default_col_width;
    sheet.default_row_height = data->default_row_height;
    sheet.props = std::move(data->props);
  }
  return workbook;
}

}  // namespace xlscraft::xls
