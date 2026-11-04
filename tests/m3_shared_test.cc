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

// SHRFMLA ([MS-XLS] §2.4.260) gate. A shared formula is written as a master
// FORMULA that carries the expression, a SHRFMLA record that repeats the
// expression plus the refU range it covers, and one FORMULA per member whose
// rgce is a single ptgExp pointing back at the master. Members must resolve
// the master definition and shift every *relative* reference by the member's
// offset from the master; absolute halves stay put.

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "model/workbook.h"
#include "tests/xls_test_util.h"
#include "xls/record_codes.h"
#include "xls/workbook_parser.h"

namespace xlscraft::xls {
namespace {

using Bytes = std::vector<uint8_t>;
using test::Put16;
using test::Put32;

// Token bytes ([MS-XLS] §2.5.198.25).
constexpr uint8_t kPtgAdd = 0x03;
constexpr uint8_t kPtgRefV = 0x44;
constexpr uint8_t kPtgRef = 0x24;
constexpr uint8_t kPtgRefN = 0x2C;
constexpr uint8_t kPtgAreaN = 0x2D;
constexpr uint8_t kPtgExp = 0x01;

// RgceLoc ([MS-XLS] §2.5.198.110): rw then ColRelU. Bit 15 is fRwRel, bit 14
// fColRel, low 14 bits the zero-based column.
Bytes RefToken(uint8_t token, uint16_t row, uint16_t col, bool row_relative,
               bool col_relative) {
  Bytes out = {token};
  Put16(out, row);
  uint16_t col_field = static_cast<uint16_t>(col & 0x3FFF);
  if (col_relative) {
    col_field |= 0x4000;
  }
  if (row_relative) {
    col_field |= 0x8000;
  }
  Put16(out, col_field);
  return out;
}

// RgceLocRel ([MS-XLS] §2.5.198.111): a relative half is an offset from the
// master cell, encoded with the same flag bits as RgceLoc.
Bytes RefNToken(uint16_t row_offset, int16_t col_offset) {
  Bytes out = {kPtgRefN};
  Put16(out, row_offset);
  uint16_t col_field = static_cast<uint16_t>(col_offset) & 0x3FFF;
  col_field |= 0xC000;  // fColRel | fRwRel
  Put16(out, col_field);
  return out;
}

// RgceAreaRel ([MS-XLS] §2.5.198.106) for ptgAreaN: two relative row/column
// offsets from the master cell.
Bytes AreaNToken(uint16_t row_first, uint16_t row_last, int16_t col_first,
                 int16_t col_last) {
  Bytes out = {kPtgAreaN};
  Put16(out, row_first);
  Put16(out, row_last);
  Put16(out, static_cast<uint16_t>((static_cast<uint16_t>(col_first) & 0x3FFF) |
                                   0xC000));
  Put16(out, static_cast<uint16_t>((static_cast<uint16_t>(col_last) & 0x3FFF) |
                                   0xC000));
  return out;
}

// ptgExp ([MS-XLS] §2.5.198.58): row and column of the shared-formula master.
// The ptg byte is 0x01; the column is a plain Col, not a ColRelU.
Bytes ExpToken(uint16_t master_row, uint16_t master_col) {
  Bytes out = {kPtgExp};
  Put16(out, master_row);
  Put16(out, master_col);
  return out;
}

Bytes IntToken(int16_t value) {
  Bytes out = {0x1E};
  Put16(out, static_cast<uint16_t>(value));
  return out;
}

// FORMULA ([MS-XLS] §2.4.127): Cell + cached num + grbit + chn + cce + rgce.
// A zero grbit selects the numeric cache.
Bytes FormulaRecord(uint16_t row, uint16_t col, double cached,
                    const Bytes& rgce) {
  Bytes payload;
  Put16(payload, row);
  Put16(payload, col);
  Put16(payload, 0);  // ixfe
  uint64_t bits = 0;
  std::memcpy(&bits, &cached, sizeof(bits));
  test::Put64(payload, bits);
  Put16(payload, 0x0000);  // grbit: numeric cache
  Put32(payload, 0);       // chn
  Put16(payload, static_cast<uint16_t>(rgce.size()));
  payload.insert(payload.end(), rgce.begin(), rgce.end());
  return payload;
}

// SHRFMLA ([MS-XLS] §2.4.260): refU (6) + reserved (1) + cUse (1) + cce (2) +
// rgce. The refU range uses zero-based, inclusive endpoints and one-byte
// columns. `c_use` counts the cells that actually use the shared formula; it
// is not the area of refU, so callers pass the number of FORMULA records they
// build the group from.
Bytes SharedFmlaRecord(uint16_t row_first, uint16_t row_last,
                       uint16_t col_first, uint16_t col_last, uint8_t c_use,
                       const Bytes& rgce) {
  Bytes payload;
  Put16(payload, row_first);
  Put16(payload, row_last);
  payload.push_back(static_cast<uint8_t>(col_first));
  payload.push_back(static_cast<uint8_t>(col_last));
  payload.push_back(0x00);  // reserved
  payload.push_back(c_use);
  Put16(payload, static_cast<uint16_t>(rgce.size()));
  payload.insert(payload.end(), rgce.begin(), rgce.end());
  return payload;
}

// Parses a one-sheet workbook built from `body` and returns the sheet entry.
std::expected<model::SheetEntry, Error> ParseOneSheet(const Bytes& body) {
  const Bytes stream =
      test::BuildWorkbook({{"Sheet1", 0x0000, body}}, Bytes{}, Bytes{});
  auto workbook = ParseWorkbook(stream);
  if (!workbook) {
    return std::unexpected(std::move(workbook.error()));
  }
  if (workbook->sheets.size() != 1) {
    return std::unexpected(Error{"expected exactly one sheet"});
  }
  return std::move(workbook->sheets[0]);
}

// Master A1 = B1+1, shared over A1:A3. Members A2/A3 point at A1.
Bytes RelativeShiftBody() {
  Bytes rgce = RefToken(kPtgRefV, 0, 1, true, true);  // B1
  const Bytes one = IntToken(1);
  rgce.insert(rgce.end(), one.begin(), one.end());
  rgce.push_back(kPtgAdd);

  Bytes body;
  test::Rec(body, kRecBof, test::SheetBof());
  test::Rec(body, kRecFormula, FormulaRecord(0, 0, 11.0, rgce));
  test::Rec(body, kRecSharedFmla, SharedFmlaRecord(0, 2, 0, 0, 3, rgce));
  test::Rec(body, kRecFormula, FormulaRecord(1, 0, 12.0, ExpToken(0, 0)));
  test::Rec(body, kRecFormula, FormulaRecord(2, 0, 13.0, ExpToken(0, 0)));
  test::Rec(body, kRecEof, Bytes{});
  return body;
}

TEST(M3SharedTest, RelocatesRelativeReferencesForMembers) {
  auto sheet = ParseOneSheet(RelativeShiftBody());
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 3u);
  const char* expected[] = {"(B1+1)", "(B2+1)", "(B3+1)"};
  for (size_t i = 0; i < 3; ++i) {
    const auto* formula =
        std::get_if<model::FormulaText>(&sheet->cells[i].value);
    ASSERT_NE(formula, nullptr) << i;
    EXPECT_EQ(formula->text, expected[i]) << i;
  }
  EXPECT_TRUE(sheet->warnings.empty());
}

TEST(M3SharedTest, AbsoluteHalfIsNotShifted) {
  // Master B2 = $A$1+1; member B4 must keep the absolute reference.
  Bytes rgce = RefToken(kPtgRef, 0, 0, false, false);  // $A$1
  const Bytes one = IntToken(1);
  rgce.insert(rgce.end(), one.begin(), one.end());
  rgce.push_back(kPtgAdd);

  Bytes body;
  test::Rec(body, kRecBof, test::SheetBof());
  test::Rec(body, kRecFormula, FormulaRecord(1, 1, 2.0, rgce));
  test::Rec(body, kRecSharedFmla, SharedFmlaRecord(1, 3, 1, 1, 2, rgce));
  test::Rec(body, kRecFormula, FormulaRecord(3, 1, 2.0, ExpToken(1, 1)));
  test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseOneSheet(body);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 2u);
  const auto* member = std::get_if<model::FormulaText>(&sheet->cells[1].value);
  ASSERT_NE(member, nullptr);
  EXPECT_EQ(member->text, "($A$1+1)");
}

TEST(M3SharedTest, ShiftsBothAxesAcrossAColumnRange) {
  // Master B2 = A1, shared over B2:C4. Member C4 is two rows down and one
  // column right of the master, so its relative reference moves from A1 to
  // B3 (row 0+2, column 0+1).
  const Bytes rgce = RefToken(kPtgRefV, 0, 0, true, true);  // A1

  Bytes body;
  test::Rec(body, kRecBof, test::SheetBof());
  test::Rec(body, kRecFormula, FormulaRecord(1, 1, 1.0, rgce));
  test::Rec(body, kRecSharedFmla, SharedFmlaRecord(1, 3, 1, 2, 2, rgce));
  test::Rec(body, kRecFormula, FormulaRecord(3, 2, 1.0, ExpToken(1, 1)));
  test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseOneSheet(body);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 2u);
  const auto* member = std::get_if<model::FormulaText>(&sheet->cells[1].value);
  ASSERT_NE(member, nullptr);
  EXPECT_EQ(member->text, "B3");
}

TEST(M3SharedTest, RealShrFmlaLayoutResolvesOffsetReferences) {
  // SHRFMLA bytes as a real BIFF8 writer emits them: refU rows 2..9, column
  // A, reserved (1), cUse (1), cce (9), then ptgRefN(-1, 0) + 45 + ptgAdd.
  // For master A2 this is A1+45; member A3 must become A2+45.
  const Bytes rgce = {kPtgRefN, 0xFF, 0xFF, 0x00, 0xC0, 0x1E, 0x2D, 0x00, 0x03};

  Bytes body;
  test::Rec(body, kRecBof, test::SheetBof());
  test::Rec(body, kRecFormula, FormulaRecord(1, 0, 45.0, ExpToken(1, 0)));
  test::Rec(body, kRecSharedFmla, SharedFmlaRecord(1, 8, 0, 0, 2, rgce));
  test::Rec(body, kRecFormula, FormulaRecord(2, 0, 46.0, ExpToken(1, 0)));
  test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseOneSheet(body);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 2u);
  const auto* master = std::get_if<model::FormulaText>(&sheet->cells[0].value);
  ASSERT_NE(master, nullptr);
  EXPECT_EQ(master->text, "(A1+45)");
  const auto* member = std::get_if<model::FormulaText>(&sheet->cells[1].value);
  ASSERT_NE(member, nullptr);
  EXPECT_EQ(member->text, "(A2+45)");
  EXPECT_TRUE(sheet->warnings.empty());
}

TEST(M3SharedTest, RefNTokenResolvesNegativeOffsetsFromMaster) {
  // Master C2 references B1 through offsets (-1, -1); member D3 is one row
  // down and one column right, so the same offsets point at C2.
  Bytes rgce = RefNToken(0xFFFF, -1);
  const Bytes one = IntToken(1);
  rgce.insert(rgce.end(), one.begin(), one.end());
  rgce.push_back(kPtgAdd);

  Bytes body;
  test::Rec(body, kRecBof, test::SheetBof());
  test::Rec(body, kRecFormula, FormulaRecord(1, 2, 2.0, ExpToken(1, 2)));
  test::Rec(body, kRecSharedFmla, SharedFmlaRecord(1, 2, 2, 3, 2, rgce));
  test::Rec(body, kRecFormula, FormulaRecord(2, 3, 3.0, ExpToken(1, 2)));
  test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseOneSheet(body);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 2u);
  const auto* master = std::get_if<model::FormulaText>(&sheet->cells[0].value);
  ASSERT_NE(master, nullptr);
  EXPECT_EQ(master->text, "(B1+1)");
  const auto* member = std::get_if<model::FormulaText>(&sheet->cells[1].value);
  ASSERT_NE(member, nullptr);
  EXPECT_EQ(member->text, "(C2+1)");
}

TEST(M3SharedTest, AreaNTokenResolvesNegativeOffsetsFromMaster) {
  // Master C2 holds the area B1:C1 as offsets (-1..0); member D3 shifts it to
  // C2:D2.
  const Bytes rgce = AreaNToken(0xFFFF, 0xFFFF, -1, 0);

  Bytes body;
  test::Rec(body, kRecBof, test::SheetBof());
  test::Rec(body, kRecFormula, FormulaRecord(1, 2, 1.0, ExpToken(1, 2)));
  test::Rec(body, kRecSharedFmla, SharedFmlaRecord(1, 2, 2, 3, 2, rgce));
  test::Rec(body, kRecFormula, FormulaRecord(2, 3, 1.0, ExpToken(1, 2)));
  test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseOneSheet(body);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 2u);
  const auto* master = std::get_if<model::FormulaText>(&sheet->cells[0].value);
  ASSERT_NE(master, nullptr);
  EXPECT_EQ(master->text, "B1:C1");
  const auto* member = std::get_if<model::FormulaText>(&sheet->cells[1].value);
  ASSERT_NE(member, nullptr);
  EXPECT_EQ(member->text, "C2:D2");
}

TEST(M3SharedTest, RefNColumnOffsetAtLeftEdgeRelocatesIntoGrid) {
  // Master A1, shared over A1:B1. The definition references one column left
  // (-1), which is off-grid for the master; member B1 must resolve to A1.
  const Bytes rgce = RefNToken(0x0000, -1);

  Bytes body;
  test::Rec(body, kRecBof, test::SheetBof());
  test::Rec(body, kRecFormula, FormulaRecord(0, 0, 1.0, IntToken(1)));
  test::Rec(body, kRecSharedFmla, SharedFmlaRecord(0, 0, 0, 1, 2, rgce));
  test::Rec(body, kRecFormula, FormulaRecord(0, 1, 1.0, ExpToken(0, 0)));
  test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseOneSheet(body);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 2u);
  const auto* member = std::get_if<model::FormulaText>(&sheet->cells[1].value);
  ASSERT_NE(member, nullptr);
  EXPECT_EQ(member->text, "A1");
  EXPECT_TRUE(sheet->warnings.empty());
}

TEST(M3SharedTest, RefNRowOffsetAtTopEdgeRelocatesIntoGrid) {
  // Master A1, shared over A1:A2. The definition references one row up (-1),
  // which is off-grid for the master; member A2 must resolve to A1.
  const Bytes rgce = RefNToken(0xFFFF, 0);

  Bytes body;
  test::Rec(body, kRecBof, test::SheetBof());
  test::Rec(body, kRecFormula, FormulaRecord(0, 0, 1.0, IntToken(1)));
  test::Rec(body, kRecSharedFmla, SharedFmlaRecord(0, 1, 0, 0, 2, rgce));
  test::Rec(body, kRecFormula, FormulaRecord(1, 0, 1.0, ExpToken(0, 0)));
  test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseOneSheet(body);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 2u);
  const auto* member = std::get_if<model::FormulaText>(&sheet->cells[1].value);
  ASSERT_NE(member, nullptr);
  EXPECT_EQ(member->text, "A1");
  EXPECT_TRUE(sheet->warnings.empty());
}

TEST(M3SharedTest, RefNRowOffsetWrapsAtTopOfGrid) {
  // [MS-XLS] §2.5.198.111: a relative row offset that leaves the grid is
  // adjusted by 0x10000. From member A1 (row 0) an offset of -1 therefore
  // wraps to the last row, A65536.
  const Bytes rgce = RefNToken(0xFFFF, 0);

  Bytes body;
  test::Rec(body, kRecBof, test::SheetBof());
  test::Rec(body, kRecFormula, FormulaRecord(1, 0, 1.0, IntToken(1)));
  test::Rec(body, kRecSharedFmla, SharedFmlaRecord(0, 1, 0, 0, 2, rgce));
  test::Rec(body, kRecFormula, FormulaRecord(0, 0, 1.0, ExpToken(1, 0)));
  test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseOneSheet(body);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 2u);
  const auto* member = std::get_if<model::FormulaText>(&sheet->cells[1].value);
  ASSERT_NE(member, nullptr);
  EXPECT_EQ(member->text, "A65536");
  EXPECT_TRUE(sheet->warnings.empty());
}

TEST(M3SharedTest, AreaNColumnOffsetAtLeftEdgeRelocatesIntoGrid) {
  // Master A1, shared over A1:B1. The area starts one column left (-1) and
  // ends at the master's column; member B1 must resolve to A1:B1.
  const Bytes rgce = AreaNToken(0x0000, 0x0000, -1, 0);

  Bytes body;
  test::Rec(body, kRecBof, test::SheetBof());
  test::Rec(body, kRecFormula, FormulaRecord(0, 0, 1.0, IntToken(1)));
  test::Rec(body, kRecSharedFmla, SharedFmlaRecord(0, 0, 0, 1, 2, rgce));
  test::Rec(body, kRecFormula, FormulaRecord(0, 1, 1.0, ExpToken(0, 0)));
  test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseOneSheet(body);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 2u);
  const auto* member = std::get_if<model::FormulaText>(&sheet->cells[1].value);
  ASSERT_NE(member, nullptr);
  EXPECT_EQ(member->text, "A1:B1");
  EXPECT_TRUE(sheet->warnings.empty());
}

TEST(M3SharedTest, RealMasterFormulaKeepsAbsoluteHalfUnshifted) {
  // The master FORMULA is a real member of the group (ptgExp back at itself
  // with fShared set) and its definition mixes a relative offset with an
  // absolute half: the member must relocate only the offset and keep $A$1.
  Bytes rgce = RefNToken(0x0000, -1);  // one column left
  const Bytes absolute = RefToken(kPtgRef, 0, 0, false, false);  // $A$1
  rgce.insert(rgce.end(), absolute.begin(), absolute.end());
  rgce.push_back(kPtgAdd);

  Bytes body;
  test::Rec(body, kRecBof, test::SheetBof());
  test::Rec(body, kRecFormula, FormulaRecord(1, 1, 1.0, ExpToken(1, 1)));
  test::Rec(body, kRecSharedFmla, SharedFmlaRecord(1, 2, 1, 1, 2, rgce));
  test::Rec(body, kRecFormula, FormulaRecord(2, 1, 1.0, ExpToken(1, 1)));
  test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseOneSheet(body);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 2u);
  const auto* master = std::get_if<model::FormulaText>(&sheet->cells[0].value);
  ASSERT_NE(master, nullptr);
  EXPECT_EQ(master->text, "(A2+$A$1)");
  const auto* member = std::get_if<model::FormulaText>(&sheet->cells[1].value);
  ASSERT_NE(member, nullptr);
  EXPECT_EQ(member->text, "(A3+$A$1)");
  EXPECT_TRUE(sheet->warnings.empty());
}

TEST(M3SharedTest, RealMasterColumnOffsetWrapsAtLeftEdge) {
  // Master B1 with a real ptgExp group over B1:C1. The definition references
  // one column left; for member C1 that offset lands on B1, and for the
  // master itself it resolves the same way [MS-XLS] §2.5.198.111 describes:
  // 0 - 1 wraps by 0x100 to column IV.
  const Bytes rgce = RefNToken(0x0000, -1);

  Bytes body;
  test::Rec(body, kRecBof, test::SheetBof());
  test::Rec(body, kRecFormula, FormulaRecord(0, 1, 1.0, ExpToken(0, 1)));
  test::Rec(body, kRecSharedFmla, SharedFmlaRecord(0, 0, 1, 2, 2, rgce));
  test::Rec(body, kRecFormula, FormulaRecord(0, 2, 1.0, ExpToken(0, 1)));
  test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseOneSheet(body);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 2u);
  const auto* master = std::get_if<model::FormulaText>(&sheet->cells[0].value);
  ASSERT_NE(master, nullptr);
  EXPECT_EQ(master->text, "A1");
  const auto* member = std::get_if<model::FormulaText>(&sheet->cells[1].value);
  ASSERT_NE(member, nullptr);
  EXPECT_EQ(member->text, "B1");
  EXPECT_TRUE(sheet->warnings.empty());
}

TEST(M3SharedTest, OutOfDomainColumnOffsetFallsBackToCachedValue) {
  // ColRelNegU ([MS-XLS] §2.5.198.44) is limited to -255..255. An offset of
  // +256 would wrap by 0x100 back onto the member's own column, minting a
  // valid-looking reference out of corruption; the member must keep only its
  // cached value instead.
  const Bytes rgce = RefNToken(0x0000, 256);

  Bytes body;
  test::Rec(body, kRecBof, test::SheetBof());
  test::Rec(body, kRecFormula, FormulaRecord(0, 0, 1.0, IntToken(1)));
  test::Rec(body, kRecSharedFmla, SharedFmlaRecord(0, 0, 0, 1, 2, rgce));
  test::Rec(body, kRecFormula, FormulaRecord(0, 1, 9.0, ExpToken(0, 0)));
  test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseOneSheet(body);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 2u);
  const auto* member = std::get_if<model::FormulaText>(&sheet->cells[1].value);
  ASSERT_NE(member, nullptr);
  EXPECT_TRUE(member->text.empty());
  EXPECT_EQ(member->result_kind, model::FormulaText::ResultKind::kNumber);
  EXPECT_DOUBLE_EQ(member->number_value, 9.0);
  ASSERT_EQ(sheet->warnings.size(), 1u);
  EXPECT_NE(sheet->warnings[0].find("shared formula"), std::string::npos)
      << sheet->warnings[0];
}

TEST(M3SharedTest, ShiftOutsideTheColumnGridFallsBackToCachedValue) {
  // Master A1 references column E; the member at IV1 (column 255) would land
  // on column 259, which is outside the BIFF8 grid. The member keeps only its
  // cached value instead of an invalid reference.
  const Bytes rgce = RefToken(kPtgRefV, 0, 4, true, true);  // E1

  Bytes body;
  test::Rec(body, kRecBof, test::SheetBof());
  test::Rec(body, kRecFormula, FormulaRecord(0, 0, 1.0, ExpToken(0, 0)));
  test::Rec(body, kRecSharedFmla, SharedFmlaRecord(0, 0, 0, 255, 2, rgce));
  test::Rec(body, kRecFormula, FormulaRecord(0, 255, 9.0, ExpToken(0, 0)));
  test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseOneSheet(body);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 2u);
  const auto* member = std::get_if<model::FormulaText>(&sheet->cells[1].value);
  ASSERT_NE(member, nullptr);
  EXPECT_TRUE(member->text.empty());
  EXPECT_EQ(member->result_kind, model::FormulaText::ResultKind::kNumber);
  EXPECT_DOUBLE_EQ(member->number_value, 9.0);
  ASSERT_EQ(sheet->warnings.size(), 1u);
  EXPECT_NE(sheet->warnings[0].find("shared formula"), std::string::npos)
      << sheet->warnings[0];
}

TEST(M3SharedTest, MissingDefinitionKeepsCachedValueWithoutFormula) {
  // ptgExp points at F6, but the substream carries no SHRFMLA for it. The
  // master reference must not become this cell's <f>: only the cached value
  // is kept.
  Bytes body;
  test::Rec(body, kRecBof, test::SheetBof());
  test::Rec(body, kRecFormula, FormulaRecord(0, 0, 7.0, ExpToken(5, 5)));
  test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseOneSheet(body);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 1u);
  const auto* formula = std::get_if<model::FormulaText>(&sheet->cells[0].value);
  ASSERT_NE(formula, nullptr);
  EXPECT_TRUE(formula->text.empty());
  EXPECT_EQ(formula->result_kind, model::FormulaText::ResultKind::kNumber);
  EXPECT_DOUBLE_EQ(formula->number_value, 7.0);
  ASSERT_EQ(sheet->warnings.size(), 1u);
  EXPECT_NE(sheet->warnings[0].find("shared formula"), std::string::npos)
      << sheet->warnings[0];
}

TEST(M3SharedTest, DefinitionAfterMemberStillResolves) {
  // ARRAY/SHRFMLA producers normally write the definition first, but the
  // parser collects unresolved members and resolves them when the record
  // arrives.
  const Bytes rgce = RefToken(kPtgRefV, 0, 0, true, true);  // A1
  Bytes body;
  test::Rec(body, kRecBof, test::SheetBof());
  test::Rec(body, kRecFormula, FormulaRecord(1, 0, 5.0, ExpToken(0, 0)));
  test::Rec(body, kRecFormula, FormulaRecord(0, 0, 5.0, rgce));
  test::Rec(body, kRecSharedFmla, SharedFmlaRecord(0, 1, 0, 0, 2, rgce));
  test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseOneSheet(body);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 2u);
  // The unresolved member was flushed after the definition arrived.
  const auto* member = std::get_if<model::FormulaText>(&sheet->cells[1].value);
  ASSERT_NE(member, nullptr);
  EXPECT_EQ(member->text, "A2");
}

TEST(M3SharedTest, MemberOutsideDefinitionRangeFallsBack) {
  // The definition covers A1:A2, but the member at A5 points at the master:
  // the refU range wins, so the member keeps only its cached value.
  Bytes body;
  test::Rec(body, kRecBof, test::SheetBof());
  test::Rec(body, kRecFormula, FormulaRecord(0, 0, 1.0, IntToken(42)));
  test::Rec(body, kRecSharedFmla,
            SharedFmlaRecord(0, 1, 0, 0, 1, IntToken(42)));
  test::Rec(body, kRecFormula, FormulaRecord(4, 0, 1.0, ExpToken(0, 0)));
  test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseOneSheet(body);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 2u);
  const auto* member = std::get_if<model::FormulaText>(&sheet->cells[1].value);
  ASSERT_NE(member, nullptr);
  EXPECT_TRUE(member->text.empty());
  EXPECT_DOUBLE_EQ(member->number_value, 1.0);
  ASSERT_EQ(sheet->warnings.size(), 1u);
  EXPECT_NE(sheet->warnings[0].find("shared formula"), std::string::npos);
}

TEST(M3SharedTest, BrokenDefinitionLeavesMemberWithoutFormula) {
  // The SHRFMLA definition's rgce uses an unsupported token, so it is dropped
  // with a warning. The member must not be given a fake formula: it keeps its
  // cached value only.
  Bytes body;
  test::Rec(body, kRecBof, test::SheetBof());
  test::Rec(body, kRecFormula, FormulaRecord(0, 0, 5.0, IntToken(5)));
  test::Rec(
      body, kRecSharedFmla,
      SharedFmlaRecord(0, 1, 0, 0, 2, Bytes{0x23, 0x01, 0x00}));  // ptgName
  test::Rec(body, kRecFormula, FormulaRecord(1, 0, 3.0, ExpToken(0, 0)));
  test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseOneSheet(body);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 2u);
  const auto* member = std::get_if<model::FormulaText>(&sheet->cells[1].value);
  ASSERT_NE(member, nullptr);
  EXPECT_TRUE(member->text.empty());
  EXPECT_EQ(member->result_kind, model::FormulaText::ResultKind::kNumber);
  EXPECT_DOUBLE_EQ(member->number_value, 3.0);
  ASSERT_EQ(sheet->warnings.size(), 2u);
  EXPECT_NE(sheet->warnings[0].find("SHRFMLA"), std::string::npos)
      << sheet->warnings[0];
  EXPECT_NE(sheet->warnings[1].find("could not be resolved"), std::string::npos)
      << sheet->warnings[1];
}

TEST(M3SharedTest, SharedFmlaWithoutFormulaIsError) {
  Bytes body;
  test::Rec(body, kRecBof, test::SheetBof());
  test::Rec(body, kRecSharedFmla, SharedFmlaRecord(0, 1, 0, 0, 2, IntToken(1)));
  test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseOneSheet(body);
  ASSERT_FALSE(sheet.has_value());
  EXPECT_NE(sheet.error().message.find("SHRFMLA"), std::string::npos);
}

TEST(M3SharedTest, SharedFmlaRgceTruncatedIsError) {
  Bytes body;
  test::Rec(body, kRecBof, test::SheetBof());
  test::Rec(body, kRecFormula, FormulaRecord(0, 0, 1.0, IntToken(1)));
  Bytes payload = SharedFmlaRecord(0, 1, 0, 0, 2, IntToken(1));
  // cce sits after refU (6) + reserved (1) + cUse (1); claim more bytes than
  // the record holds.
  payload[8] = 0xFF;
  payload[9] = 0x00;
  test::Rec(body, kRecSharedFmla, payload);
  test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseOneSheet(body);
  ASSERT_FALSE(sheet.has_value());
  EXPECT_NE(sheet.error().message.find("SHRFMLA"), std::string::npos);
}

}  // namespace
}  // namespace xlscraft::xls
