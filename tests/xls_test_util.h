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

#ifndef TESTS_XLS_TEST_UTIL_H_
#define TESTS_XLS_TEST_UTIL_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "model/workbook.h"
#include "xls/record_codes.h"

namespace xlscraft::xls::test {

using Bytes = std::vector<uint8_t>;

inline void Put16(Bytes& out, uint16_t value) {
  out.push_back(static_cast<uint8_t>(value & 0xFF));
  out.push_back(static_cast<uint8_t>(value >> 8));
}

inline void Put32(Bytes& out, uint32_t value) {
  Put16(out, static_cast<uint16_t>(value & 0xFFFF));
  Put16(out, static_cast<uint16_t>(value >> 16));
}

inline void Put64(Bytes& out, uint64_t value) {
  Put32(out, static_cast<uint32_t>(value & 0xFFFFFFFFu));
  Put32(out, static_cast<uint32_t>(value >> 32));
}

// Overwrites a little-endian u32 already present in `out`.
inline void Set32(Bytes& out, size_t at, uint32_t value) {
  for (size_t i = 0; i < 4; ++i) {
    out[at + i] = static_cast<uint8_t>(value >> (8 * i));
  }
}

// Wraps `payload` in a BIFF8 record header ([MS-XLS] §2.1.4).
inline void Rec(Bytes& out, uint16_t id, const Bytes& payload) {
  Put16(out, id);
  Put16(out, static_cast<uint16_t>(payload.size()));
  out.insert(out.end(), payload.begin(), payload.end());
}

inline Bytes BofWith(uint16_t vers, uint16_t dt) {
  Bytes payload;
  Put16(payload, vers);
  Put16(payload, dt);
  Put16(payload, 0x0DBB);      // rupBuild
  Put16(payload, 0x07CD);      // rupYear
  Put16(payload, 0x0000);      // bfh
  Put16(payload, 0x0000);      // sfo
  Put32(payload, 0x00000000);  // reserved
  return payload;  // BIFF8 BOF is 16 bytes; readers assume that length
}

// A minimal but structurally valid globals BOF: vers=0x0600, dt=0x0005.
inline Bytes Bof() {
  return BofWith(0x0600, 0x0005);
}

// A worksheet substream BOF: vers=0x0600, dt=0x0010.
inline Bytes SheetBof() {
  return BofWith(0x0600, 0x0010);
}

inline Bytes CodepagePayload(uint16_t codepage) {
  Bytes payload;
  Put16(payload, codepage);
  return payload;
}

// BoundSheet8 with a compressed (fHighByte = 0) name. Each character is one
// byte, so the input is limited to code points below 0x100.
inline Bytes BoundSheetCompressed(uint32_t pos, uint16_t grbit,
                                  std::string_view name) {
  Bytes payload;
  Put32(payload, pos);
  Put16(payload, grbit);
  payload.push_back(static_cast<uint8_t>(name.size()));
  payload.push_back(0x00);
  for (const char c : name) {
    payload.push_back(static_cast<uint8_t>(c));
  }
  return payload;
}

inline Bytes BoundSheetUtf16(uint32_t pos, uint16_t grbit,
                             std::u16string_view name) {
  Bytes payload;
  Put32(payload, pos);
  Put16(payload, grbit);
  payload.push_back(static_cast<uint8_t>(name.size()));
  payload.push_back(0x01);
  for (const char16_t c : name) {
    Put16(payload, static_cast<uint16_t>(c));
  }
  return payload;
}

inline Bytes LabelSst(uint16_t row, uint16_t col, uint16_t xf, uint32_t isst) {
  Bytes payload;
  Put16(payload, row);
  Put16(payload, col);
  Put16(payload, xf);
  Put32(payload, isst);
  return payload;
}

// LABEL ([MS-XLS] §2.4.148): Cell + XLUnicodeString (§2.5.294), compressed
// (fHighByte = 0) form. Each character is one Latin-1 byte.
inline Bytes LabelCell(uint16_t row, uint16_t col, uint16_t xf,
                       std::string_view text) {
  Bytes payload;
  Put16(payload, row);
  Put16(payload, col);
  Put16(payload, xf);
  Put16(payload, static_cast<uint16_t>(text.size()));
  payload.push_back(0x00);
  payload.insert(payload.end(), text.begin(), text.end());
  return payload;
}

// LABEL with a UTF-16 (fHighByte = 1) string.
inline Bytes LabelCellUtf16(uint16_t row, uint16_t col, uint16_t xf,
                            std::u16string_view text) {
  Bytes payload;
  Put16(payload, row);
  Put16(payload, col);
  Put16(payload, xf);
  Put16(payload, static_cast<uint16_t>(text.size()));
  payload.push_back(0x01);
  for (const char16_t c : text) {
    Put16(payload, static_cast<uint16_t>(c));
  }
  return payload;
}

// NUMBER ([MS-XLS] §2.4.180): rw, col, ixfe, then an 8-byte IEEE 754 double.
inline Bytes NumberCell(uint16_t row, uint16_t col, uint16_t xf, double value) {
  Bytes payload;
  Put16(payload, row);
  Put16(payload, col);
  Put16(payload, xf);
  uint64_t bits = 0;
  std::memcpy(&bits, &value, sizeof(bits));
  Put64(payload, bits);
  return payload;
}

// RkNumber ([MS-XLS] §2.5.217) encoding of a signed 30-bit integer. Bit 1
// selects the integer form and bit 0 the "stored value is 100x" flag.
inline uint32_t RkInt(int32_t value, bool times_hundred = false) {
  return (static_cast<uint32_t>(value) << 2) | 0x2u |
         (times_hundred ? 0x1u : 0x0u);
}

// RkNumber encoding of a double. Only doubles whose low 34 mantissa bits are
// zero can round-trip through the 30-bit form; the helper masks them off.
inline uint32_t RkDouble(double value, bool times_hundred = false) {
  uint64_t bits = 0;
  std::memcpy(&bits, &value, sizeof(bits));
  const uint32_t high = static_cast<uint32_t>(bits >> 32);
  return (high & 0xFFFFFFFCu) | (times_hundred ? 0x1u : 0x0u);
}

// RK ([MS-XLS] §2.4.220): rw, col, ixfe, RkNumber.
inline Bytes RkCell(uint16_t row, uint16_t col, uint16_t xf, uint32_t rk) {
  Bytes payload;
  Put16(payload, row);
  Put16(payload, col);
  Put16(payload, xf);
  Put32(payload, rk);
  return payload;
}

// MULRK ([MS-XLS] §2.4.175): rw, colFirst, an array of (ixfe, RkNumber), then
// colLast. Each entry occupies one consecutive column starting at colFirst.
inline Bytes MulRkCell(
    uint16_t row, uint16_t col_first,
    const std::vector<std::pair<uint16_t, uint32_t>>& entries) {
  Bytes payload;
  Put16(payload, row);
  Put16(payload, col_first);
  for (const auto& [xf, rk] : entries) {
    Put16(payload, xf);
    Put32(payload, rk);
  }
  uint16_t col_last = col_first;
  if (!entries.empty()) {
    col_last = static_cast<uint16_t>(col_first + entries.size() - 1);
  }
  Put16(payload, col_last);
  return payload;
}

// BOOLERR ([MS-XLS] §2.4.24) in boolean form: bBoolErr = 0/1, fError = 0.
inline Bytes BoolCell(uint16_t row, uint16_t col, uint16_t xf, bool value) {
  Bytes payload;
  Put16(payload, row);
  Put16(payload, col);
  Put16(payload, xf);
  payload.push_back(value ? 1 : 0);
  payload.push_back(0x00);
  return payload;
}

// BOOLERR in error form: bBoolErr carries the BErr code, fError = 1.
inline Bytes ErrorCell(uint16_t row, uint16_t col, uint16_t xf, uint8_t code) {
  Bytes payload;
  Put16(payload, row);
  Put16(payload, col);
  Put16(payload, xf);
  payload.push_back(code);
  payload.push_back(0x01);
  return payload;
}

// BLANK ([MS-XLS] §2.4.20): a Cell structure and nothing else.
inline Bytes BlankCell(uint16_t row, uint16_t col, uint16_t xf) {
  Bytes payload;
  Put16(payload, row);
  Put16(payload, col);
  Put16(payload, xf);
  return payload;
}

// MULBLANK ([MS-XLS] §2.4.174): rw, colFirst, one IXFCell per column, then
// colLast. Each entry occupies one consecutive column starting at colFirst.
inline Bytes MulBlankCell(uint16_t row, uint16_t col_first,
                          const std::vector<uint16_t>& xfs) {
  Bytes payload;
  Put16(payload, row);
  Put16(payload, col_first);
  for (const uint16_t xf : xfs) {
    Put16(payload, xf);
  }
  uint16_t col_last = col_first;
  if (!xfs.empty()) {
    col_last = static_cast<uint16_t>(col_first + xfs.size() - 1);
  }
  Put16(payload, col_last);
  return payload;
}

// XF ([MS-XLS] §2.4.173): ifnt, ifmt, then the flag word. The alignment and
// border body is padded to the 20-byte record Excel writes but stays zero.
inline Bytes XfPayload(uint16_t font_index, uint16_t format_index,
                       bool style = false, uint16_t parent = 0) {
  Bytes payload;
  Put16(payload, font_index);
  Put16(payload, format_index);
  uint16_t flags = 0x0001;  // fLocked, as Excel writes it
  if (style) {
    flags |= 0x0004;
  }
  flags |= static_cast<uint16_t>((parent & 0x0FFF) << 4);
  Put16(payload, flags);
  payload.resize(20, 0);
  return payload;
}

// FORMAT ([MS-XLS] §2.4.166) with a compressed (fHighByte = 0) format string.
inline Bytes FormatPayload(uint16_t ifmt, std::string_view code) {
  Bytes payload;
  Put16(payload, ifmt);
  Put16(payload, static_cast<uint16_t>(code.size()));
  payload.push_back(0x00);
  payload.insert(payload.end(), code.begin(), code.end());
  return payload;
}

// FORMAT with a UTF-16 (fHighByte = 1) format string.
inline Bytes FormatPayload(uint16_t ifmt, std::u16string_view code) {
  Bytes payload;
  Put16(payload, ifmt);
  Put16(payload, static_cast<uint16_t>(code.size()));
  payload.push_back(0x01);
  for (const char16_t c : code) {
    Put16(payload, static_cast<uint16_t>(c));
  }
  return payload;
}

// FONT ([MS-XLS] §2.4.146). The font name is UTF-16, which the spec requires
// for BIFF8; colour defaults to the automatic index.
inline Bytes FontPayload(std::string_view name, uint16_t height_twips = 200,
                         bool italic = false, bool bold = false,
                         uint16_t color = 0x7FFF, uint8_t underline = 0) {
  Bytes payload;
  Put16(payload, height_twips);
  Put16(payload, italic ? 0x0002 : 0x0000);  // grbit.fItalic
  Put16(payload, color);                     // icv
  Put16(payload, bold ? 700 : 400);          // bls
  Put16(payload, 0);                         // sss
  payload.push_back(underline);              // uls
  payload.push_back(0x00);                   // bFamily
  payload.push_back(0x00);                   // bCharSet
  payload.push_back(0x00);                   // unused3
  payload.push_back(static_cast<uint8_t>(name.size()));
  payload.push_back(0x01);  // fHighByte
  for (const char c : name) {
    payload.push_back(static_cast<uint8_t>(c));
    payload.push_back(0x00);
  }
  return payload;
}

// ColInfo ([MS-XLS] §2.4.53): colFirst, colLast, coldx (1/256 character
// width), ixfe, grbit, then the trailing unused word.
inline Bytes ColInfoPayload(uint16_t col_first, uint16_t col_last,
                            uint16_t width_256, uint16_t ixfe,
                            uint16_t grbit = 0) {
  Bytes payload;
  Put16(payload, col_first);
  Put16(payload, col_last);
  Put16(payload, width_256);
  Put16(payload, ixfe);
  Put16(payload, grbit);
  Put16(payload, 0);
  return payload;
}

// Row ([MS-XLS] §2.4.221): rw, colMic, colMac, miyRw, reserved1, unused1,
// the option byte, reserved3 (MUST be 1), then ixfe_val and the border bits.
inline Bytes RowPayload(uint16_t row, uint16_t height_twips, uint16_t ixfe,
                        uint8_t option_flags = 0, uint16_t col_mic = 0,
                        uint16_t col_mac = 1) {
  Bytes payload;
  Put16(payload, row);
  Put16(payload, col_mic);
  Put16(payload, col_mac);
  Put16(payload, height_twips);
  Put16(payload, 0);  // reserved1
  Put16(payload, 0);  // unused1
  payload.push_back(option_flags);
  payload.push_back(0x01);  // reserved3
  Put16(payload, static_cast<uint16_t>(ixfe & 0x0FFF));
  return payload;
}

// DefColWidth ([MS-XLS] §2.4.89): the default width in characters.
inline Bytes DefColWidthPayload(uint16_t width) {
  Bytes payload;
  Put16(payload, width);
  return payload;
}

// DefaultRowHeight ([MS-XLS] §2.4.87): grbit (fUnsynced, fDyZero, ...) then
// the default height in twips.
inline Bytes DefaultRowHeightPayload(uint16_t height_twips,
                                     uint16_t grbit = 0) {
  Bytes payload;
  Put16(payload, grbit);
  Put16(payload, height_twips);
  return payload;
}

// MergeCells ([MS-XLS] §2.4.168): cmcs (2), then one Ref8 ([MS-XLS]
// §2.5.208) per range: rwFirst, rwLast, colFirst, colLast. Both dimensions
// are zero-based and inclusive.
inline Bytes MergeCellsPayload(
    const std::vector<std::array<uint16_t, 4>>& ranges) {
  Bytes payload;
  Put16(payload, static_cast<uint16_t>(ranges.size()));
  for (const std::array<uint16_t, 4>& range : ranges) {
    Put16(payload, range[0]);
    Put16(payload, range[1]);
    Put16(payload, range[2]);
    Put16(payload, range[3]);
  }
  return payload;
}

// Little-endian IEEE 754 double (Xnum, [MS-XLS] §2.5.342).
inline void PutDouble(Bytes& out, double value) {
  uint64_t bits = 0;
  std::memcpy(&bits, &value, sizeof(bits));
  Put64(out, bits);
}

// CalcCount ([MS-XLS] §2.4.31): cIterations.
inline Bytes CalcCountPayload(uint16_t iterations) {
  Bytes payload;
  Put16(payload, iterations);
  return payload;
}

// CalcMode ([MS-XLS] §2.4.32): 0 manual, 1 automatic, 0xFFFF automatic
// except tables.
inline Bytes CalcModePayload(uint16_t mode) {
  Bytes payload;
  Put16(payload, mode);
  return payload;
}

// CalcPrecision ([MS-XLS] §2.4.33): fFullPrecision.
inline Bytes CalcPrecisionPayload(uint16_t full_precision) {
  Bytes payload;
  Put16(payload, full_precision);
  return payload;
}

// CalcRefMode ([MS-XLS] §2.4.34): fA1Mode (1 = A1, 0 = R1C1).
inline Bytes CalcRefModePayload(uint16_t a1_mode) {
  Bytes payload;
  Put16(payload, a1_mode);
  return payload;
}

// CalcDelta ([MS-XLS] §2.4.35): num (Xnum).
inline Bytes CalcDeltaPayload(double delta) {
  Bytes payload;
  PutDouble(payload, delta);
  return payload;
}

// CalcIter ([MS-XLS] §2.4.36): fIter.
inline Bytes CalcIterPayload(uint16_t iterate) {
  Bytes payload;
  Put16(payload, iterate);
  return payload;
}

// Window2 ([MS-XLS] §2.4.346): grbit, rwTop, colLeft, icvHdr, reserved2,
// wScaleSLV, wScaleNormal, unused, reserved3 (18 bytes).
inline Bytes Window2Payload(uint16_t grbit, uint16_t rw_top = 0,
                            uint16_t col_left = 0, uint16_t scale_normal = 0) {
  Bytes payload;
  Put16(payload, grbit);
  Put16(payload, rw_top);
  Put16(payload, col_left);
  Put16(payload, 0x0040);  // icvHdr
  Put16(payload, 0);       // reserved2
  Put16(payload, 0);       // wScaleSLV
  Put16(payload, scale_normal);
  Put16(payload, 0);  // unused
  Put16(payload, 0);  // reserved3
  return payload;
}

// Pane ([MS-XLS] §2.4.189): x, y, rwTop, colLeft, pnnAcct, reserved.
inline Bytes PanePayload(uint16_t x, uint16_t y, uint16_t top_row,
                         uint16_t left_col, uint8_t active_pane = 0) {
  Bytes payload;
  Put16(payload, x);
  Put16(payload, y);
  Put16(payload, top_row);
  Put16(payload, left_col);
  payload.push_back(active_pane);
  payload.push_back(0x00);
  return payload;
}

// Scl ([MS-XLS] §2.4.247): nscl / dscl gives the zoom fraction.
inline Bytes SclPayload(uint16_t numerator, uint16_t denominator) {
  Bytes payload;
  Put16(payload, numerator);
  Put16(payload, denominator);
  return payload;
}

// Setup ([MS-XLS] §2.4.257): 34 bytes. grbit bits used by tests:
// fPortrait = 0x0002, fNoPls = 0x0004, fNoOrient = 0x0040.
inline Bytes SetupPayload(uint16_t paper_size, uint16_t scale,
                          uint16_t grbit = 0x0002, double header_margin = 0.5,
                          double footer_margin = 0.5) {
  Bytes payload;
  Put16(payload, paper_size);  // iPaperSize
  Put16(payload, scale);       // iScale
  Put16(payload, 1);           // iPageStart
  Put16(payload, 1);           // iFitWidth
  Put16(payload, 1);           // iFitHeight
  Put16(payload, grbit);
  Put16(payload, 0x0015);  // iRes
  Put16(payload, 0);       // iVRes
  PutDouble(payload, header_margin);
  PutDouble(payload, footer_margin);
  Put16(payload, 1);  // iCopies
  return payload;
}

// Header ([MS-XLS] §2.4.136) / Footer ([MS-XLS] §2.4.124) compressed text.
inline Bytes HeaderFooterPayload(std::string_view text) {
  Bytes payload;
  Put16(payload, static_cast<uint16_t>(text.size()));
  payload.push_back(0x00);
  payload.insert(payload.end(), text.begin(), text.end());
  return payload;
}

// Header/Footer with a UTF-16 (fHighByte = 1) string.
inline Bytes HeaderFooterPayload(std::u16string_view text) {
  Bytes payload;
  Put16(payload, static_cast<uint16_t>(text.size()));
  payload.push_back(0x01);
  for (const char16_t c : text) {
    Put16(payload, static_cast<uint16_t>(c));
  }
  return payload;
}

// LeftMargin/RightMargin/TopMargin/BottomMargin ([MS-XLS] §2.4.165, .226,
// .339, .26): a single Xnum in inches.
inline Bytes MarginPayload(double inches) {
  Bytes payload;
  PutDouble(payload, inches);
  return payload;
}

// HorizontalPageBreaks ([MS-XLS] §2.4.142) / VerticalPageBreaks (§2.4.343):
// cbrk (2), then one {id, min, max} triple per break. `breaks` entries are
// {id, min, max}; the binary structure order is id, min, max.
inline Bytes PageBreaksPayload(
    const std::vector<std::array<uint16_t, 3>>& breaks) {
  Bytes payload;
  Put16(payload, static_cast<uint16_t>(breaks.size()));
  for (const std::array<uint16_t, 3>& brk : breaks) {
    Put16(payload, brk[0]);  // id / row / col
    Put16(payload, brk[1]);  // min / colStart / rowStart
    Put16(payload, brk[2]);  // max / colEnd / rowEnd
  }
  return payload;
}

// Index ([MS-XLS] §2.4.144): reserved (4), rwMic (4), rwMac (4), ibXF (4),
// then one FilePointer (4) per DBCell record.
inline Bytes IndexPayload(uint32_t row_first, uint32_t row_last,
                          const std::vector<uint32_t>& dbcell_positions) {
  Bytes payload;
  Put32(payload, 0);  // reserved
  Put32(payload, row_first);
  Put32(payload, row_last);
  Put32(payload, 0x0100);  // ibXF: DefColWidth file position
  for (const uint32_t position : dbcell_positions) {
    Put32(payload, position);
  }
  return payload;
}

// Guts ([MS-XLS] §2.4.135): outline levels and gutter sizes; the converter
// registers it as skipped.
inline Bytes GutsPayload() {
  Bytes payload;
  for (int i = 0; i < 8; ++i) {
    Put16(payload, 0);
  }
  return payload;
}

// SST payload with compressed strings; counts equal the number of strings.
inline Bytes Sst(std::initializer_list<std::string_view> strings) {
  Bytes payload;
  Put32(payload, static_cast<uint32_t>(strings.size()));
  Put32(payload, static_cast<uint32_t>(strings.size()));
  for (const std::string_view text : strings) {
    Put16(payload, static_cast<uint16_t>(text.size()));
    payload.push_back(0x00);
    payload.insert(payload.end(), text.begin(), text.end());
  }
  return payload;
}

// A worksheet substream: BOF, one LabelSst record per payload, then EOF.
inline Bytes SheetWith(const std::vector<Bytes>& labels) {
  Bytes body;
  Rec(body, kRecBof, SheetBof());
  for (const Bytes& label : labels) {
    Rec(body, kRecLabelSst, label);
  }
  Rec(body, kRecEof, Bytes{});
  return body;
}

// A worksheet substream with arbitrary (record id, payload) pairs in order.
inline Bytes SheetWithRecords(
    std::initializer_list<std::pair<uint16_t, Bytes>> records) {
  Bytes body;
  Rec(body, kRecBof, SheetBof());
  for (const auto& [id, payload] : records) {
    Rec(body, id, payload);
  }
  Rec(body, kRecEof, Bytes{});
  return body;
}

struct SheetPlan {
  std::string name;
  uint16_t grbit = 0;
  Bytes body;  // BOF..EOF, empty for substreams a batch does not read
};

// Builds globals with one BoundSheet8 per plan, appends each plan's substream
// and patches lbPlyPos so it points at the substream's absolute offset.
// `globals` holds already-wrapped records (FONT/XF/FORMAT/...) inserted
// before the BoundSheet8 entries.
inline Bytes BuildWorkbook(std::vector<SheetPlan> sheets,
                           const Bytes& sst = Bytes{},
                           const Bytes& globals = Bytes{}) {
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  Rec(stream, kRecCodepage, CodepagePayload(1252));
  stream.insert(stream.end(), globals.begin(), globals.end());
  if (!sst.empty()) {
    Rec(stream, kRecSst, sst);
  }
  std::vector<size_t> pos_at;
  pos_at.reserve(sheets.size());
  for (const SheetPlan& sheet : sheets) {
    pos_at.push_back(stream.size() + 4);  // after the record header
    Rec(stream, kRecBoundSheet,
        BoundSheetCompressed(0, sheet.grbit, sheet.name));
  }
  Rec(stream, kRecEof, Bytes{});
  for (size_t i = 0; i < sheets.size(); ++i) {
    Set32(stream, pos_at[i], static_cast<uint32_t>(stream.size()));
    stream.insert(stream.end(), sheets[i].body.begin(), sheets[i].body.end());
  }
  return stream;
}

}  // namespace xlscraft::xls::test

#endif  // TESTS_XLS_TEST_UTIL_H_
