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

#ifndef SRC_XLS_FORMULA_H_
#define SRC_XLS_FORMULA_H_

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "base/binary.h"

namespace xlscraft::xls {

// Failure of the formula layer.
struct FormulaError {
  std::string message;
};

// Parsed expression token ([MS-XLS] §3, Rgce). The AST keeps the RPN order so
// FormulaToText can rebuild infix text with the right parentheses.
struct FormulaInt {
  int16_t value = 0;
};

struct FormulaNum {
  double value = 0.0;
};

struct FormulaStr {
  std::string text;  // UTF-8, unescaped
};

struct FormulaBool {
  bool value = false;
};

struct FormulaErr {
  uint8_t code = 0;  // BErr (§2.5.198.2)
};

struct FormulaMissing {};

// A cell or area reference half. The stored ColRelU bits ([MS-XLS]
// §2.5.19.2) mark *relativity*: a set bit means relative, a clear bit means
// absolute, so FormulaToText emits `$` where a bit is clear.
//
// RgceLocRel (ptgRefN/ptgAreaN, [MS-XLS] §2.5.198.111) writes relative axes
// as offsets from the cell the formula is evaluated at rather than as
// coordinates. Such a half sets `offset_relative`, and `row`/`col` keep the
// raw two's-complement offsets until RelocateFormula resolves them against a
// member cell.
struct RefPart {
  uint16_t row = 0;  // zero-based, or the raw signed row offset
  uint16_t col = 0;  // zero-based, or the raw signed 14-bit column offset
  bool row_relative = false;
  bool col_relative = false;
  bool offset_relative = false;
};

struct FormulaRef {
  RefPart cell;
};

struct FormulaArea {
  RefPart first;
  RefPart last;
};

// Function call: iftab/ifu ([MS-XLS] §3.1.2 function table) mapped to a
// SpreadsheetML name. Unknown indexes keep the placeholder `FN<index>` so a
// formula still emits.
struct FormulaFunc {
  uint16_t ifu_index = 0;
  std::string name;   // resolved name, e.g. "SUM"; "FN82" if unknown
  uint8_t arity = 0;  // ptgFuncVar argument count; 1 for ptgFunc
  bool variable_arity = false;
};

struct FormulaBinaryOp {
  uint8_t opcode = 0;  // 0x03 ptgAdd .. 0x0E ptgNe, single byte, no class bits
};

struct FormulaUnaryOp {
  uint8_t opcode = 0;  // 0x12 ptgUplus, 0x13 ptgUminus, 0x14 ptgPercent
};

struct FormulaParen {};  // 0x15 ptgParen

// Shared-formula reference (ptgExp): the cell holding the shared definition.
struct FormulaExp {
  RefPart cell;
};

// An RPN token the parser recognizes but cannot render to A1 text (ptgName,
// ptgMemArea, 3-D references without a sheet table, array constants, ...).
// The expression is kept only as an error marker so FormulaToText fails with
// the reason and the cell degrades to its cached value ([MS-XLS] §2.2.2).
struct FormulaUnsupported {
  std::string reason;
};

using FormulaToken =
    std::variant<FormulaInt, FormulaNum, FormulaStr, FormulaBool, FormulaErr,
                 FormulaMissing, FormulaRef, FormulaArea, FormulaFunc,
                 FormulaBinaryOp, FormulaUnaryOp, FormulaParen, FormulaExp,
                 FormulaUnsupported>;

// One node of the parsed expression: a token plus, for operators, the parsed
// operand sub-expressions it consumed while reading the RPN stream.
struct FormulaNode {
  FormulaToken token;
  std::vector<FormulaNode>
      operands;  // operands for Func/BinaryOp/UnaryOp/Paren
};

// A decoded FORMULA record: everything the writer needs to emit <f> and <v>.
struct FormulaCell {
  uint16_t row = 0;
  uint16_t col = 0;
  uint16_t xf_index = 0;
  FormulaNode expression;
  // Cached result ([MS-XLS] §2.5.133 FormulaValue). The eight cached bytes
  // are an Xnum unless fExprO is 0xFFFF, in which case a tagged kind selects
  // the value; `kind` carries the decoded form. kString means an accompanying
  // STRING record carries the cached text, while kEmpty also covers a blank
  // string cache (type 0x03), which has no STRING record.
  enum class ResultKind { kNumber, kString, kBool, kError, kEmpty };
  ResultKind result_kind = ResultKind::kEmpty;
  double number_value = 0.0;
  std::string string_value;
  bool bool_value = false;
  uint8_t error_code = 0;
};

// Parses a FORMULA record payload (Cell + num + grbit + chn + cce + rgce).
// `shared_definitions` is reserved for the shared-formula batch (ptgExp
// lookup); formulas that reference a missing definition keep a placeholder
// and do not fail the cell.
std::expected<FormulaCell, FormulaError> ParseFormula(
    base::Bytes data, const std::vector<FormulaCell>& shared_definitions);

// Renders an expression back to SpreadsheetML formula text (A1 references,
// infix operators, Excel function names).
std::expected<std::string, FormulaError> FormulaToText(const FormulaNode& node);

// Cell at which a formula is evaluated. RgceLocRel tokens (ptgRefN/ptgAreaN,
// [MS-XLS] §2.5.198.111) store their relative halves as offsets from this
// cell; they are resolved when a shared definition is relocated.
struct FormulaBaseCell {
  uint16_t row = 0;
  uint16_t col = 0;
};

// Rewrites every relative reference half for a shared-formula member. `source`
// is the master cell the definition was parsed at and `target` is the member
// being materialized: plain relative halves (ptgRef/ptgArea) move by the
// source-to-target delta, while RgceLocRel halves (ptgRefN/ptgAreaN) carry
// signed offsets that are resolved against `target` itself ([MS-XLS]
// §2.5.198.111: row wraps by 0x10000, column by 0x100). Absolute halves are
// copied unchanged. A plain shift that leaves the addressable grid is an
// error.
std::expected<FormulaNode, FormulaError> RelocateFormula(
    const FormulaNode& node, FormulaBaseCell source, FormulaBaseCell target);

// Parses a raw RPN token stream (the rgce of a FORMULA record). Exposed for
// tests; ParseFormula drives it. `base` is required for offset-based
// references (ptgRefN/ptgAreaN): their offsets are kept in the AST and must be
// resolved with RelocateFormula. Without it such a token is rejected rather
// than decoded as a coordinate.
std::expected<FormulaNode, FormulaError> ParseRpnTokens(
    base::Bytes rgce, std::optional<FormulaBaseCell> base = std::nullopt);

}  // namespace xlscraft::xls

#endif  // SRC_XLS_FORMULA_H_
