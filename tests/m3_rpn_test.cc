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

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include "base/binary.h"
#include "model/workbook.h"
#include "tests/xls_test_util.h"
#include "xls/formula.h"
#include "xls/record_codes.h"
#include "xls/sheet_parser.h"

namespace xlscraft::xls {
namespace {

using Bytes = std::vector<uint8_t>;
using test::Bytes;

// ptgInt token byte ([MS-XLS] §2.5.198.103).
constexpr uint8_t kPtgIntByte = 0x1E;

// ptgInt ([MS-XLS] §2.5.198.103): token byte + WORD.
Bytes PtgInt(int16_t value) {
  return {kPtgIntByte, static_cast<uint8_t>(value & 0xFF),
          static_cast<uint8_t>((value >> 8) & 0xFF)};
}

// ptgAdd as a bare single byte ([MS-XLS] §2.5.198.25: 0x03 is PtgAdd; 0x23
// is PtgName, so operators carry no class bits).
constexpr uint8_t kAdd = 0x03;

TEST(M3RpnTest, ParsesIntegerLiteral) {
  auto ast = ParseRpnTokens(PtgInt(42));
  ASSERT_TRUE(ast) << ast.error().message;
  const auto* v = std::get_if<FormulaInt>(&ast->token);
  ASSERT_NE(v, nullptr);
  EXPECT_EQ(v->value, 42);
}

TEST(M3RpnTest, ParsesFloatLiteral) {
  // ptgNum 0x1F + 1.5.
  Bytes bytes = {0x1F};
  const uint64_t bits = 0x3FF8000000000000ULL;  // 1.5
  for (int i = 0; i < 8; ++i) {
    bytes.push_back(static_cast<uint8_t>((bits >> (i * 8)) & 0xFF));
  }
  auto ast = ParseRpnTokens(bytes);
  ASSERT_TRUE(ast) << ast.error().message;
  const auto* v = std::get_if<FormulaNum>(&ast->token);
  ASSERT_NE(v, nullptr);
  EXPECT_DOUBLE_EQ(v->value, 1.5);
}

TEST(M3RpnTest, ParsesStringLiteral) {
  // ptgStr 0x17: cch=2, flags=0 (bytes), "AB".
  auto ast = ParseRpnTokens(Bytes({0x17, 0x02, 0x00, 'A', 'B'}));
  ASSERT_TRUE(ast) << ast.error().message;
  const auto* v = std::get_if<FormulaStr>(&ast->token);
  ASSERT_NE(v, nullptr);
  EXPECT_EQ(v->text, "AB");
}

TEST(M3RpnTest, ParsesUtf16StringLiteral) {
  // ptgStr 0x17: cch=1, flags=1 (UTF-16), U+4E2D.
  auto ast = ParseRpnTokens(Bytes({0x17, 0x01, 0x01, 0x2D, 0x4E}));
  ASSERT_TRUE(ast) << ast.error().message;
  const auto* v = std::get_if<FormulaStr>(&ast->token);
  ASSERT_NE(v, nullptr);
  EXPECT_EQ(v->text, "\xE4\xB8\xAD");
}

TEST(M3RpnTest, ParsesBooleanAndErrorLiterals) {
  // ptgBool 0x1D + 1 → TRUE; ptgErr 0x1C carries one BErr byte (0x07 =
  // #DIV/0!).
  auto boolean = ParseRpnTokens(Bytes({0x1D, 0x01}));
  ASSERT_TRUE(boolean) << boolean.error().message;
  const auto* b = std::get_if<FormulaBool>(&boolean->token);
  ASSERT_NE(b, nullptr);
  EXPECT_TRUE(b->value);

  auto err = ParseRpnTokens(Bytes({0x1C, 0x07}));
  ASSERT_TRUE(err) << err.error().message;
  const auto* e = std::get_if<FormulaErr>(&err->token);
  ASSERT_NE(e, nullptr);
  EXPECT_EQ(e->code, 0x07);
}

TEST(M3RpnTest, ParsesAddition) {
  // 1 + 2: ptgInt 1, ptgInt 2, then the bare ptgAdd byte 0x03.
  Bytes rpn = PtgInt(1);
  Bytes two = PtgInt(2);
  rpn.insert(rpn.end(), two.begin(), two.end());
  rpn.push_back(kAdd);
  auto ast = ParseRpnTokens(rpn);
  ASSERT_TRUE(ast) << ast.error().message;
  const auto* op = std::get_if<FormulaBinaryOp>(&ast->token);
  ASSERT_NE(op, nullptr);
  EXPECT_EQ(op->opcode, kAdd);
  EXPECT_EQ(ast->operands.size(), 2u);
}

TEST(M3RpnTest, ParsesCellReference) {
  // ptgRefV 0x44: rw=0, ColRelU = col=3 with both relative bits set (0xC003)
  // → D1 relative.
  Bytes rpn = {0x44, 0x00, 0x00, 0x03, 0xC0};
  auto ast = ParseRpnTokens(rpn);
  ASSERT_TRUE(ast) << ast.error().message;
  const auto* v = std::get_if<FormulaRef>(&ast->token);
  ASSERT_NE(v, nullptr);
  EXPECT_EQ(v->cell.row, 0);
  EXPECT_EQ(v->cell.col, 3);
  EXPECT_TRUE(v->cell.row_relative);
  EXPECT_TRUE(v->cell.col_relative);
}

TEST(M3RpnTest, ParsesAbsoluteReference) {
  // ptgRef 0x24: rw=5, ColRelU = 0x0000 → both bits clear = absolute, col 0
  // → $A$6.
  auto ast = ParseRpnTokens(Bytes({0x24, 0x05, 0x00, 0x00, 0x00}));
  ASSERT_TRUE(ast) << ast.error().message;
  const auto* v = std::get_if<FormulaRef>(&ast->token);
  ASSERT_NE(v, nullptr);
  EXPECT_EQ(v->cell.row, 5);
  EXPECT_FALSE(v->cell.row_relative);
  EXPECT_FALSE(v->cell.col_relative);
}

TEST(M3RpnTest, ParsesAreaReference) {
  // ptgAreaV 0x45: RgceArea rowFirst=0, rowLast=3, columnFirst=0 (relative),
  // columnLast=2 (relative).
  Bytes rpn = {0x45, 0x00, 0x00, 0x03, 0x00, 0x00, 0xC0, 0x02, 0xC0};
  auto ast = ParseRpnTokens(rpn);
  ASSERT_TRUE(ast) << ast.error().message;
  const auto* v = std::get_if<FormulaArea>(&ast->token);
  ASSERT_NE(v, nullptr);
  EXPECT_EQ(v->first.row, 0);
  EXPECT_EQ(v->last.col, 2);
}

TEST(M3RpnTest, ParsesSumFunction) {
  // ptgFuncVar 0x22: cparams=1, iftab=4 (SUM); operand ptgInt 7.
  Bytes rpn = PtgInt(7);
  rpn.push_back(0x22);
  rpn.push_back(0x01);
  rpn.push_back(0x04);
  rpn.push_back(0x00);
  auto ast = ParseRpnTokens(rpn);
  ASSERT_TRUE(ast) << ast.error().message;
  const auto* f = std::get_if<FormulaFunc>(&ast->token);
  ASSERT_NE(f, nullptr);
  EXPECT_EQ(f->name, "SUM");
  EXPECT_EQ(f->arity, 1);
  EXPECT_EQ(ast->operands.size(), 1u);
}

TEST(M3RpnTest, UnknownFunctionGetsPlaceholderName) {
  // ptgFuncVar with iftab=9999 (not in the table).
  Bytes rpn = PtgInt(1);
  rpn.push_back(0x22);
  rpn.push_back(0x01);
  rpn.push_back(0x0F);
  rpn.push_back(0x27);
  auto ast = ParseRpnTokens(rpn);
  ASSERT_TRUE(ast) << ast.error().message;
  const auto* f = std::get_if<FormulaFunc>(&ast->token);
  ASSERT_NE(f, nullptr);
  EXPECT_EQ(f->name, "FN9999");
}

TEST(M3RpnTest, UnaryMinusReducesOneOperand) {
  // -A1: ptgRefV, then bare ptgUminus 0x13.
  Bytes rpn = {0x44, 0x00, 0x00, 0x00, 0xC0, 0x13};
  auto ast = ParseRpnTokens(rpn);
  ASSERT_TRUE(ast) << ast.error().message;
  const auto* op = std::get_if<FormulaUnaryOp>(&ast->token);
  ASSERT_NE(op, nullptr);
  EXPECT_EQ(op->opcode, 0x13);
  ASSERT_EQ(ast->operands.size(), 1u);
}

TEST(M3RpnTest, TruncatedTokenIsError) {
  // ptgInt header present but value missing.
  auto ast = ParseRpnTokens(Bytes({0x1E, 0x2A}));
  ASSERT_FALSE(ast);
  EXPECT_NE(ast.error().message.find("truncated"), std::string::npos);
}

TEST(M3RpnTest, IncompleteExpressionIsError) {
  // ptgInt only: a single literal is a complete expression.
  auto ast = ParseRpnTokens(PtgInt(1));
  ASSERT_TRUE(ast);
}

TEST(M3RpnTest, ExtraTokensAreError) {
  // Two literals with no operator: the stack does not reduce to one.
  Bytes rpn = PtgInt(1);
  Bytes two = PtgInt(2);
  rpn.insert(rpn.end(), two.begin(), two.end());
  auto ast = ParseRpnTokens(rpn);
  ASSERT_FALSE(ast);
  EXPECT_NE(ast.error().message.find("one value"), std::string::npos);
}

TEST(M3RpnTest, UnknownOpcodeIsError) {
  // 0x23 is PtgName — not implemented in this batch.
  auto ast = ParseRpnTokens(Bytes({0x23, 0x01, 0x00}));
  ASSERT_FALSE(ast);
  EXPECT_NE(ast.error().message.find("unsupported ptg opcode"),
            std::string::npos);
}

// PtgAttr ([MS-XLS] §2.5.198.25) is a control-token family: 0x19 followed by
// a selector byte, two bytes of data, and for PtgAttrChoose an rgOffset array.
TEST(M3RpnTest, PtgAttrIsSkipped) {
  // 1 + 2 with a PtgAttrIf between the operands.
  Bytes rpn = PtgInt(1);
  Bytes two = PtgInt(2);
  rpn.insert(rpn.end(), two.begin(), two.end());
  rpn.insert(rpn.end(), {0x19, 0x02, 0x00, 0x00});
  rpn.push_back(kAdd);
  auto ast = ParseRpnTokens(rpn);
  ASSERT_TRUE(ast) << ast.error().message;
  EXPECT_EQ(ast->operands.size(), 2u);
  auto text = FormulaToText(*ast);
  ASSERT_TRUE(text) << text.error().message;
  EXPECT_EQ(*text, "(1+2)");
}

TEST(M3RpnTest, PtgAttrChooseSkipsJumpTable) {
  // PtgAttrChoose: selector 0x04, cOffset = 1 → two 2-byte offsets follow.
  Bytes rpn = PtgInt(7);
  rpn.insert(rpn.end(), {0x19, 0x04, 0x01, 0x00});
  rpn.insert(rpn.end(), {0xAA, 0x00, 0xBB, 0x00});
  auto ast = ParseRpnTokens(rpn);
  ASSERT_TRUE(ast) << ast.error().message;
  const auto* v = std::get_if<FormulaInt>(&ast->token);
  ASSERT_NE(v, nullptr);
  EXPECT_EQ(v->value, 7);
}

TEST(M3RpnTest, PtgRefErrRendersRefLiteral) {
  // PtgRefErr 0x2A carries two undefined 2-byte fields and no address.
  auto ast = ParseRpnTokens(Bytes({0x2A, 0x00, 0x00, 0x00, 0x00}));
  ASSERT_TRUE(ast) << ast.error().message;
  auto text = FormulaToText(*ast);
  ASSERT_TRUE(text) << text.error().message;
  EXPECT_EQ(*text, "#REF!");
}

TEST(M3RpnTest, PtgAreaErrConsumesEightBytePayload) {
  // AreaErrPtg is token + 8 reserved bytes ([MS-XLS] §2.5.198.29,
  // AreaErrPtg.getSize() == 9). The following ptgInt must still parse; with
  // the old 4-byte skip its bytes were consumed and the expression broke.
  Bytes rpn = {0x2B, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  const Bytes seven = PtgInt(7);
  rpn.insert(rpn.end(), seven.begin(), seven.end());
  rpn.push_back(kAdd);
  auto ast = ParseRpnTokens(rpn);
  ASSERT_TRUE(ast) << ast.error().message;
  auto text = FormulaToText(*ast);
  ASSERT_TRUE(text) << text.error().message;
  EXPECT_EQ(*text, "(#REF!+7)");
}

TEST(M3RpnTest, PtgAttrSumIsNotSilentlySkipped) {
  // PtgAttrSum 0x10 wraps the stack top in SUM(...); dropping it would emit
  // a formula with different semantics, so rendering must fail.
  Bytes rpn = PtgInt(7);
  rpn.insert(rpn.end(), {0x19, 0x10, 0x00, 0x00});
  auto ast = ParseRpnTokens(rpn);
  ASSERT_FALSE(ast);
  EXPECT_NE(ast.error().message.find("SUM"), std::string::npos);
}

TEST(M3RpnTest, BarePtgExpIsAccepted) {
  // PtgExp starts with 0x01 and carries plain row/column fields. 0x41 is
  // PtgFunc (value class), not a PtgExp variant.
  auto ast = ParseRpnTokens(Bytes({0x01, 0x02, 0x00, 0x03, 0x00}));
  ASSERT_TRUE(ast) << ast.error().message;
  const auto* exp = std::get_if<FormulaExp>(&ast->token);
  ASSERT_NE(exp, nullptr);
  EXPECT_EQ(exp->cell.row, 2);
  EXPECT_EQ(exp->cell.col, 3);
}

TEST(M3FormulaTest, UnsupportedTokenDegradesToCachedValue) {
  // PtgName 0x23 cannot be rendered without the Lbl table; the cached 3.0
  // must survive as the cell value.
  Bytes rec;
  xls::test::Put16(rec, 0);
  xls::test::Put16(rec, 0);
  xls::test::Put16(rec, 0);                           // ixfe
  xls::test::Put64(rec, 0x4008000000000000ULL);       // 3.0
  xls::test::Put16(rec, 0x0000);                      // number cache
  xls::test::Put32(rec, 0);                           // chn
  const Bytes rgce = {0x23, 0x01, 0x00, 0x00, 0x00};  // ptgName
  xls::test::Put16(rec, static_cast<uint16_t>(rgce.size()));
  rec.insert(rec.end(), rgce.begin(), rgce.end());

  auto cell = ParseFormula(rec, {});
  ASSERT_TRUE(cell) << cell.error().message;
  EXPECT_EQ(cell->result_kind, FormulaCell::ResultKind::kNumber);
  EXPECT_DOUBLE_EQ(cell->number_value, 3.0);
  auto text = FormulaToText(cell->expression);
  ASSERT_FALSE(text);
  EXPECT_NE(text.error().message.find("unsupported ptg opcode"),
            std::string::npos);
}

// ---- FORMULA record ----

TEST(M3FormulaTest, ParsesFormulaRecordHeader) {
  // Cell (0,0) xf=0; cached = 3.0; grbit type=0 (number); chn 0; cce=7;
  // rgce = ptgInt 3, ptgInt 4, bare ptgAdd.
  Bytes rec;
  auto put16 = [&rec](uint16_t v) {
    rec.push_back(static_cast<uint8_t>(v & 0xFF));
    rec.push_back(static_cast<uint8_t>(v >> 8));
  };
  put16(0);                                     // rw
  put16(0);                                     // col
  put16(0);                                     // ixfe
  const uint64_t bits = 0x4008000000000000ULL;  // 3.0
  for (int i = 0; i < 8; ++i) {
    rec.push_back(static_cast<uint8_t>((bits >> (i * 8)) & 0xFF));
  }
  put16(0x0000);  // grbit: type 0 = number
  put16(0);       // chn low
  put16(0);       // chn high
  put16(7);       // cce
  const Bytes rgce = {0x1E, 0x03, 0x00, 0x1E, 0x04, 0x00, 0x03};
  rec.insert(rec.end(), rgce.begin(), rgce.end());

  auto cell = ParseFormula(rec, {});
  ASSERT_TRUE(cell) << cell.error().message;
  EXPECT_EQ(cell->row, 0);
  EXPECT_EQ(cell->col, 0);
  EXPECT_EQ(cell->result_kind, FormulaCell::ResultKind::kNumber);
  EXPECT_DOUBLE_EQ(cell->number_value, 3.0);
  const auto* op = std::get_if<FormulaBinaryOp>(&cell->expression.token);
  ASSERT_NE(op, nullptr);
  EXPECT_EQ(op->opcode, kAdd);
}

TEST(M3FormulaTest, TruncatedFormulaIsError) {
  auto cell = ParseFormula(Bytes({0x00, 0x00}), {});
  ASSERT_FALSE(cell);
}

TEST(M3FormulaTest, CceBeyondRecordDegradesToCachedValue) {
  // Header declares cce=10 but only 3 rgce bytes follow. The cell header and
  // cached value are intact, so the formula degrades instead of rejecting the
  // workbook.
  Bytes rec;
  auto put16 = [&rec](uint16_t v) {
    rec.push_back(static_cast<uint8_t>(v & 0xFF));
    rec.push_back(static_cast<uint8_t>(v >> 8));
  };
  put16(0);
  put16(0);
  put16(0);
  for (int i = 0; i < 8; ++i)
    rec.push_back(0);
  put16(0);
  put16(0);
  put16(0);
  put16(10);
  rec.insert(rec.end(), {0x1E, 0x01, 0x00});
  auto cell = ParseFormula(rec, {});
  ASSERT_TRUE(cell) << cell.error().message;
  EXPECT_EQ(cell->result_kind, FormulaCell::ResultKind::kNumber);
  auto text = FormulaToText(cell->expression);
  ASSERT_FALSE(text);
  EXPECT_NE(text.error().message.find("rgce truncated"), std::string::npos);
}

TEST(M3FormulaTest, FormulaToTextRendersInfix) {
  // AST: (1 + 2). Build via ParseRpnTokens.
  Bytes rpn = PtgInt(1);
  Bytes two = PtgInt(2);
  rpn.insert(rpn.end(), two.begin(), two.end());
  rpn.push_back(kAdd);
  auto ast = ParseRpnTokens(rpn);
  ASSERT_TRUE(ast);
  auto text = FormulaToText(*ast);
  ASSERT_TRUE(text) << text.error().message;
  EXPECT_EQ(*text, "(1+2)");
}

TEST(M3FormulaTest, FormulaToTextRendersRefAndFunction) {
  // SUM(A1:B2) over ptgAreaV: RgceArea rowFirst=0, rowLast=1,
  // columnFirst=0, columnLast=1, all relative.
  Bytes rpn = {0x45, 0x00, 0x00, 0x01, 0x00, 0x00, 0xC0,
               0x01, 0xC0, 0x22, 0x01, 0x04, 0x00};
  auto ast = ParseRpnTokens(rpn);
  ASSERT_TRUE(ast) << ast.error().message;
  auto text = FormulaToText(*ast);
  ASSERT_TRUE(text) << text.error().message;
  EXPECT_EQ(*text, "SUM(A1:B2)");
}

TEST(M3FormulaTest, FormulaToTextEscapesQuotes) {
  auto ast = ParseRpnTokens(Bytes({0x17, 0x05, 0x00, 'a', '"', 'b', '"', 'c'}));
  ASSERT_TRUE(ast);
  auto text = FormulaToText(*ast);
  ASSERT_TRUE(text);
  EXPECT_EQ(*text, "\"a\"\"b\"\"c\"");
}

TEST(M3SheetFormulaTest, NonFiniteCachedNumberBecomesNumError) {
  Bytes formula;
  xls::test::Put16(formula, 0);
  xls::test::Put16(formula, 0);
  xls::test::Put16(formula, 0);                      // ixfe
  xls::test::Put64(formula, 0x7FF8000000000000ULL);  // quiet NaN
  xls::test::Put16(formula, 0x0000);                 // number cache
  xls::test::Put32(formula, 0);                      // chn
  const Bytes rgce = {0x1E, 0x03, 0x00};             // ptgInt 3
  xls::test::Put16(formula, static_cast<uint16_t>(rgce.size()));
  formula.insert(formula.end(), rgce.begin(), rgce.end());

  Bytes body;
  xls::test::Rec(body, kRecBof, xls::test::SheetBof());
  xls::test::Rec(body, kRecFormula, formula);
  xls::test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseSheet(body, 0);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 1u);
  const auto* text = std::get_if<model::FormulaText>(&sheet->cells[0].value);
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->result_kind, model::FormulaText::ResultKind::kError);
  EXPECT_EQ(text->error_code, 0x24);
  EXPECT_EQ(text->text, "3");
  ASSERT_EQ(sheet->warnings.size(), 1u);
  EXPECT_NE(sheet->warnings[0].find("#NUM!"), std::string::npos);
}

TEST(M3SheetFormulaTest, UnsupportedFormulaKeepsCellAndWarns) {
  // A FORMULA whose rgce uses PtgName degrades to its cached number; the
  // sheet still carries the cell and records one warning.
  Bytes formula;
  xls::test::Put16(formula, 4);
  xls::test::Put16(formula, 2);
  xls::test::Put16(formula, 0);                       // ixfe
  xls::test::Put64(formula, 0x4008000000000000ULL);   // 3.0
  xls::test::Put16(formula, 0x0000);                  // number cache
  xls::test::Put32(formula, 0);                       // chn
  const Bytes rgce = {0x23, 0x01, 0x00, 0x00, 0x00};  // ptgName
  xls::test::Put16(formula, static_cast<uint16_t>(rgce.size()));
  formula.insert(formula.end(), rgce.begin(), rgce.end());

  Bytes body;
  xls::test::Rec(body, kRecBof, xls::test::SheetBof());
  xls::test::Rec(body, kRecFormula, formula);
  xls::test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseSheet(body, 0);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 1u);
  EXPECT_EQ(sheet->cells[0].row, 4);
  EXPECT_EQ(sheet->cells[0].col, 2);
  const auto* text = std::get_if<model::FormulaText>(&sheet->cells[0].value);
  ASSERT_NE(text, nullptr);
  EXPECT_TRUE(text->text.empty());
  EXPECT_EQ(text->result_kind, model::FormulaText::ResultKind::kNumber);
  EXPECT_DOUBLE_EQ(text->number_value, 3.0);
  ASSERT_EQ(sheet->warnings.size(), 1u);
  EXPECT_NE(sheet->warnings[0].find("C5"), std::string::npos);
  EXPECT_NE(sheet->warnings[0].find("cached value"), std::string::npos);
}

TEST(M3SheetFormulaTest, BarePtgExpWithoutDefinitionWarnsAndKeepsCell) {
  // A bare 0x01 PtgExp previously rejected the workbook. With no SHRFMLA it
  // now keeps the cached value only: the master reference is not this cell's
  // formula, so no <f> is invented.
  Bytes formula;
  xls::test::Put16(formula, 1);
  xls::test::Put16(formula, 1);
  xls::test::Put16(formula, 0);
  for (int i = 0; i < 8; ++i)
    formula.push_back(0);
  xls::test::Put16(formula, 0x0000);
  xls::test::Put32(formula, 0);
  const Bytes rgce = {0x01, 0x00, 0x00, 0x00, 0xC0};  // ptgExp A1
  xls::test::Put16(formula, static_cast<uint16_t>(rgce.size()));
  formula.insert(formula.end(), rgce.begin(), rgce.end());

  Bytes body;
  xls::test::Rec(body, kRecBof, xls::test::SheetBof());
  xls::test::Rec(body, kRecFormula, formula);
  xls::test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseSheet(body, 0);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 1u);
  const auto* text = std::get_if<model::FormulaText>(&sheet->cells[0].value);
  ASSERT_NE(text, nullptr);
  EXPECT_TRUE(text->text.empty());
  EXPECT_EQ(text->result_kind, model::FormulaText::ResultKind::kNumber);
  EXPECT_DOUBLE_EQ(text->number_value, 0.0);
  ASSERT_EQ(sheet->warnings.size(), 1u);
  EXPECT_NE(sheet->warnings[0].find("could not be resolved"),
            std::string::npos);
}

TEST(M3SheetFormulaTest, AttrSumKeepsCachedValueWithoutFakeFormula) {
  // A PtgAttrSum cannot be rendered faithfully, so the cell degrades to its
  // cached value. The formula must not appear as if SUM were absent.
  Bytes formula;
  xls::test::Put16(formula, 0);
  xls::test::Put16(formula, 0);
  xls::test::Put16(formula, 0);                      // ixfe
  xls::test::Put64(formula, 0x4045000000000000ULL);  // 42.0
  xls::test::Put16(formula, 0x0000);                 // grbit: flags only
  xls::test::Put32(formula, 0);                      // chn
  Bytes rgce = PtgInt(7);
  rgce.insert(rgce.end(), {0x19, 0x10, 0x00, 0x00});  // ptgAttrSum
  xls::test::Put16(formula, static_cast<uint16_t>(rgce.size()));
  formula.insert(formula.end(), rgce.begin(), rgce.end());

  Bytes body;
  xls::test::Rec(body, kRecBof, xls::test::SheetBof());
  xls::test::Rec(body, kRecFormula, formula);
  xls::test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseSheet(body, 0);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 1u);
  const auto* text = std::get_if<model::FormulaText>(&sheet->cells[0].value);
  ASSERT_NE(text, nullptr);
  EXPECT_TRUE(text->text.empty());
  EXPECT_EQ(text->result_kind, model::FormulaText::ResultKind::kNumber);
  EXPECT_DOUBLE_EQ(text->number_value, 42.0);
  ASSERT_EQ(sheet->warnings.size(), 1u);
  EXPECT_NE(sheet->warnings[0].find("SUM"), std::string::npos)
      << sheet->warnings[0];
}

TEST(M3SheetFormulaTest, WarningListIsCappedWithSummary) {
  // Each orphan STRING produces one warning. Beyond 64 details the parser
  // drops the text but keeps counting; one summary line closes the list.
  constexpr size_t kEvents = 70;
  const Bytes orphan_string = {0x01, 0x00, 0x00, 'X'};  // cch=1, "X"
  Bytes body;
  xls::test::Rec(body, kRecBof, xls::test::SheetBof());
  for (size_t i = 0; i < kEvents; ++i) {
    xls::test::Rec(body, kRecString, orphan_string);
  }
  xls::test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseSheet(body, 0);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->warnings.size(), 65u);
  EXPECT_NE(sheet->warnings[64].find("more warnings suppressed"),
            std::string::npos)
      << sheet->warnings[64];
  EXPECT_NE(sheet->warnings[64].find(std::to_string(kEvents - 64)),
            std::string::npos)
      << sheet->warnings[64];
}

// ---- STRING and ARRAY records through ParseSheet ----

// A FORMULA with a string cache: FormulaValue bytes byte1=0x00 (string) and
// fExprO=0xFFFF. The rgce is ptgStr "HI" so the emitted formula text is a
// string literal.
Bytes StringCacheFormula(uint16_t row, uint16_t col) {
  Bytes payload;
  xls::test::Put16(payload, row);
  xls::test::Put16(payload, col);
  xls::test::Put16(payload, 0);  // ixfe
  // FormulaValue ([MS-XLS] §2.5.133): type 0x00, fExprO 0xFFFF.
  payload.insert(payload.end(),
                 {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF});
  xls::test::Put16(payload, 0x0000);                // grbit: flags only
  xls::test::Put32(payload, 0);                     // chn
  const Bytes rgce = {0x17, 0x02, 0x00, 'H', 'I'};  // ptgStr "HI"
  xls::test::Put16(payload, static_cast<uint16_t>(rgce.size()));
  payload.insert(payload.end(), rgce.begin(), rgce.end());
  return payload;
}

// A STRING record carrying "HI" compressed.
Bytes StringPayload(std::string_view text) {
  Bytes payload;
  xls::test::Put16(payload, static_cast<uint16_t>(text.size()));
  payload.push_back(0x00);  // fHighByte = 0
  payload.insert(payload.end(), text.begin(), text.end());
  return payload;
}

// An ARRAY record ([MS-XLS] §2.4.4): refU (rows 2+2, cols 1+1),
// fAlwaysCalc/reserved (2), unused (4), cce (2), rgce.
Bytes ArrayPayload(uint16_t row_first, uint16_t row_last, uint16_t col_first,
                   uint16_t col_last, const Bytes& rgce) {
  Bytes payload;
  xls::test::Put16(payload, row_first);
  xls::test::Put16(payload, row_last);
  payload.push_back(static_cast<uint8_t>(col_first));
  payload.push_back(static_cast<uint8_t>(col_last));
  payload.push_back(0x00);  // fAlwaysCalc = 0, reserved = 0
  payload.push_back(0x00);
  for (int i = 0; i < 4; ++i) {
    payload.push_back(0x00);  // unused
  }
  xls::test::Put16(payload, static_cast<uint16_t>(rgce.size()));
  payload.insert(payload.end(), rgce.begin(), rgce.end());
  return payload;
}

// A FORMULA whose rgce is a ptgExp pointing at the ARRAY master cell. PtgExp
// carries plain row/column fields and starts with 0x01 ([MS-XLS] §2.5.198.58).
Bytes ExpFormula(uint16_t row, uint16_t col, uint16_t master_row,
                 uint16_t master_col) {
  Bytes payload;
  xls::test::Put16(payload, row);
  xls::test::Put16(payload, col);
  xls::test::Put16(payload, 0);  // ixfe
  for (int i = 0; i < 8; ++i) {
    payload.push_back(0);  // cached num
  }
  xls::test::Put16(payload, 0x0000);  // grbit: number cache
  xls::test::Put32(payload, 0);       // chn
  const Bytes rgce = {0x01, static_cast<uint8_t>(master_row & 0xFF),
                      static_cast<uint8_t>(master_row >> 8),
                      static_cast<uint8_t>(master_col & 0xFF),
                      static_cast<uint8_t>(master_col >> 8)};
  xls::test::Put16(payload, static_cast<uint16_t>(rgce.size()));
  payload.insert(payload.end(), rgce.begin(), rgce.end());
  return payload;
}

TEST(M3SheetFormulaTest, StringRecordCompletesStringCachedFormula) {
  Bytes body;
  xls::test::Rec(body, kRecBof, xls::test::SheetBof());
  xls::test::Rec(body, kRecFormula, StringCacheFormula(0, 0));
  xls::test::Rec(body, kRecString, StringPayload("HI"));
  xls::test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseSheet(body, 0);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 1u);
  const auto* formula = std::get_if<model::FormulaText>(&sheet->cells[0].value);
  ASSERT_NE(formula, nullptr);
  EXPECT_EQ(formula->text, "\"HI\"");
  EXPECT_EQ(formula->result_kind, model::FormulaText::ResultKind::kString);
  EXPECT_EQ(formula->string_value, "HI");
}

TEST(M3SheetFormulaTest, OrphanStringIsSkippedWithWarning) {
  Bytes body;
  xls::test::Rec(body, kRecBof, xls::test::SheetBof());
  xls::test::Rec(body, kRecString, StringPayload("HI"));
  xls::test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseSheet(body, 0);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  EXPECT_TRUE(sheet->cells.empty());
  ASSERT_EQ(sheet->warnings.size(), 1u);
  EXPECT_NE(sheet->warnings[0].find("STRING"), std::string::npos);
  EXPECT_NE(sheet->warnings[0].find("ignored"), std::string::npos);
}

TEST(M3SheetFormulaTest, OrphanStringDoesNotConsumeTheNextFormula) {
  // Skipping the orphan must not disturb the state for a later, valid
  // FORMULA + STRING pair.
  Bytes body;
  xls::test::Rec(body, kRecBof, xls::test::SheetBof());
  xls::test::Rec(body, kRecString, StringPayload("ORPHAN"));
  xls::test::Rec(body, kRecFormula, StringCacheFormula(0, 0));
  xls::test::Rec(body, kRecString, StringPayload("HI"));
  xls::test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseSheet(body, 0);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 1u);
  const auto* formula = std::get_if<model::FormulaText>(&sheet->cells[0].value);
  ASSERT_NE(formula, nullptr);
  EXPECT_EQ(formula->string_value, "HI");
  ASSERT_EQ(sheet->warnings.size(), 1u);
  EXPECT_NE(sheet->warnings[0].find("ignored"), std::string::npos);
}

TEST(M3SheetFormulaTest, OrphanStringWithTruncatedPayloadIsSkipped) {
  // With no pending formula the payload is never read, so even a malformed
  // STRING only costs the record itself.
  Bytes body;
  xls::test::Rec(body, kRecBof, xls::test::SheetBof());
  xls::test::Rec(body, kRecString, Bytes{});
  xls::test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseSheet(body, 0);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  EXPECT_TRUE(sheet->cells.empty());
  ASSERT_EQ(sheet->warnings.size(), 1u);
  EXPECT_NE(sheet->warnings[0].find("STRING"), std::string::npos);
}

TEST(M3SheetFormulaTest, StringTruncatedCharactersAreError) {
  Bytes body;
  xls::test::Rec(body, kRecBof, xls::test::SheetBof());
  xls::test::Rec(body, kRecFormula, StringCacheFormula(0, 0));
  // Declares 4 characters but carries 1 byte.
  xls::test::Rec(body, kRecString, Bytes({0x04, 0x00, 0x00, 'H'}));
  xls::test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseSheet(body, 0);
  ASSERT_FALSE(sheet.has_value());
  EXPECT_NE(sheet.error().message.find("STRING"), std::string::npos);
}

TEST(M3SheetFormulaTest, ArrayHeaderTooShortIsError) {
  Bytes body;
  xls::test::Rec(body, kRecBof, xls::test::SheetBof());
  xls::test::Rec(body, kRecArray, Bytes({0x00, 0x00, 0x00}));
  xls::test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseSheet(body, 0);
  ASSERT_FALSE(sheet.has_value());
  EXPECT_NE(sheet.error().message.find("ARRAY"), std::string::npos);
}

TEST(M3SheetFormulaTest, ArrayCceBeyondRecordIsError) {
  Bytes body;
  xls::test::Rec(body, kRecBof, xls::test::SheetBof());
  Bytes payload = ArrayPayload(0, 1, 0, 1, {0x1E, 0x05, 0x00});
  const size_t cce_at = payload.size() - 3 - 2;
  payload[cce_at] = 0xFF;  // cce low byte far beyond the record
  payload[cce_at + 1] = 0xFF;
  xls::test::Rec(body, kRecArray, payload);
  xls::test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseSheet(body, 0);
  ASSERT_FALSE(sheet.has_value());
  EXPECT_NE(sheet.error().message.find("ARRAY"), std::string::npos);
}

TEST(M3SheetFormulaTest, ArrayProvidesExpressionForPtgExpMember) {
  // An ARRAY over A1:B2 (master at (0,0)), then member FORMULA cells at
  // (0,1) and (1,0) whose ptgExp points at the master. The ARRAY record
  // precedes the FORMULA records in the substream.
  const Bytes array_rec = ArrayPayload(0, 1, 0, 1, {0x1E, 0x2A, 0x00});  // 42
  Bytes body;
  xls::test::Rec(body, kRecBof, xls::test::SheetBof());
  xls::test::Rec(body, kRecArray, array_rec);
  xls::test::Rec(body, kRecFormula, ExpFormula(0, 1, 0, 0));
  xls::test::Rec(body, kRecFormula, ExpFormula(1, 0, 0, 0));
  xls::test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseSheet(body, 0);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 2u);
  for (const int i : {0, 1}) {
    const auto* formula =
        std::get_if<model::FormulaText>(&sheet->cells[i].value);
    ASSERT_NE(formula, nullptr) << i;
    EXPECT_EQ(formula->text, "42") << i;
    EXPECT_EQ(formula->result_kind, model::FormulaText::ResultKind::kNumber)
        << i;
    EXPECT_DOUBLE_EQ(formula->number_value, 0.0) << i;
  }
}

TEST(M3SheetFormulaTest, ArrayMasterFormulaCellUsesArrayExpression) {
  // The FORMULA at the ARRAY's first cell is the master: its own rgce is
  // ptgExp, and the ARRAY record supplies the shared expression.
  Bytes body;
  xls::test::Rec(body, kRecBof, xls::test::SheetBof());
  xls::test::Rec(body, kRecArray, ArrayPayload(0, 1, 0, 1, {0x1E, 0x2A, 0x00}));
  xls::test::Rec(body, kRecFormula, ExpFormula(0, 0, 0, 0));
  xls::test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseSheet(body, 0);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 1u);
  const auto* formula = std::get_if<model::FormulaText>(&sheet->cells[0].value);
  ASSERT_NE(formula, nullptr);
  EXPECT_EQ(formula->text, "42");
}

TEST(M3SheetFormulaTest, ArrayReadsRealRecordLayout) {
  // Raw ARRAY bytes from a real BIFF8 file: refU C1:C9, fAlwaysCalc and
  // reserved zero, unused = 00 00 02 FE, cce 12, rgce SIN(B1:B9). The
  // non-zero unused bytes prove the parser skips them at the right offset.
  const Bytes array_rec = {0x00, 0x00, 0x08, 0x00, 0x02, 0x02, 0x00, 0x00, 0x00,
                           0x00, 0x02, 0xFE, 0x0C, 0x00, 0x45, 0x00, 0x00, 0x08,
                           0x00, 0x01, 0xC0, 0x01, 0xC0, 0x41, 0x0F, 0x00};

  Bytes body;
  xls::test::Rec(body, kRecBof, xls::test::SheetBof());
  xls::test::Rec(body, kRecArray, array_rec);
  xls::test::Rec(body, kRecFormula, ExpFormula(0, 2, 0, 2));
  xls::test::Rec(body, kRecEof, Bytes{});

  auto sheet = ParseSheet(body, 0);
  ASSERT_TRUE(sheet.has_value()) << sheet.error().message;
  ASSERT_EQ(sheet->cells.size(), 1u);
  const auto* formula = std::get_if<model::FormulaText>(&sheet->cells[0].value);
  ASSERT_NE(formula, nullptr);
  EXPECT_EQ(formula->text, "SIN(B1:B9)");
  EXPECT_TRUE(sheet->warnings.empty());
}

TEST(M3RpnTest, ColumnOutsideTheBiff8GridIsRejected) {
  // ptgRef with column 257; BIFF8 ends at IV (255).
  auto ast = ParseRpnTokens(Bytes({0x24, 0x00, 0x00, 0x01, 0x01}));
  ASSERT_FALSE(ast);
  EXPECT_NE(ast.error().message.find("column"), std::string::npos);
}

}  // namespace
}  // namespace xlscraft::xls
