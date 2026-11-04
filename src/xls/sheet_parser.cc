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

#include "xls/sheet_parser.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "base/binary.h"
#include "xls/formula.h"
#include "xls/record_codes.h"
#include "xls/unicode.h"

namespace xlscraft::xls {
namespace {

using base::Bytes;

// BOF ([MS-XLS] §2.4.21): a worksheet substream declares BIFF8 vers = 0x0600
// and dt = 0x0010.
constexpr size_t kBofFieldSize = 4;
constexpr uint16_t kBofVersBiff8 = 0x0600;
constexpr uint16_t kBofDtWorksheet = 0x0010;

// Cell records share the Cell structure ([MS-XLS] §2.5.19): rw (2), col (2),
// ixfe (2). The value-specific fields follow at offset 6.
constexpr size_t kCellRowOffset = 0;
constexpr size_t kCellColOffset = 2;
constexpr size_t kCellXfOffset = 4;

// LabelSst (§2.4.149): Cell + isst (4).
constexpr size_t kLabelSstSize = 10;
constexpr size_t kLabelSstIndexOffset = 6;

// Label (§2.4.148): Cell + XLUnicodeString (§2.5.294): cch (2), flags (1),
// then one or two bytes per character.
constexpr size_t kLabelCchOffset = 6;
constexpr size_t kLabelFlagsOffset = 8;
constexpr size_t kLabelCharsOffset = 9;
constexpr size_t kLabelHeaderSize = kLabelCharsOffset;
constexpr uint8_t kLabelHighByteFlag = 0x01;

// Blank (§2.4.20): a bare Cell structure with no value fields.
constexpr size_t kBlankSize = 6;

// MulBlank (§2.4.174): rw (2), colFirst (2), one IXFCell (2) per column,
// colLast (2).
constexpr size_t kMulBlankHeaderSize = 4;
constexpr size_t kMulBlankFooterSize = 2;
constexpr size_t kIxfeSize = 2;

// Number (§2.4.180): Cell + num (8-byte IEEE 754 double).
constexpr size_t kNumberSize = 14;
constexpr size_t kNumberValueOffset = 6;

// RK (§2.4.220): Cell + RkRec (6) = ixfe (2) + RkNumber (4).
constexpr size_t kRkSize = 10;
constexpr size_t kRkValueOffset = 6;

// MulRk (§2.4.175): rw (2), colFirst (2), rgrkrec (6 bytes per RkRec),
// colLast (2).
constexpr size_t kMulRkHeaderSize = 4;
constexpr size_t kMulRkFooterSize = 2;
constexpr size_t kRkRecSize = 6;
constexpr size_t kRkRecXfOffset = 0;
constexpr size_t kRkRecValueOffset = 2;

// BoolErr (§2.4.24): Cell + Bes ([MS-XLS] §2.5.10): bBoolErr (1), fError (1).
constexpr size_t kBoolErrSize = 8;
constexpr size_t kBoolErrValueOffset = 6;
constexpr size_t kBoolErrIsErrorOffset = 7;

// RkNumber ([MS-XLS] §2.5.217) flag bits.
constexpr uint32_t kRkDivideByHundred = 0x1u;
constexpr uint32_t kRkInteger = 0x2u;
constexpr uint32_t kRkValueMask = 0xFFFFFFFCu;
constexpr uint32_t kRkSignBit = 0x80000000u;
constexpr int64_t kTwoTo32 = 0x100000000LL;

// BIFF8 grid limit: columns A..IV (256 columns). Rows fit the u16 field.
constexpr uint16_t kMaxCol = 255;

// BErr #NUM! ([MS-XLS] §2.5.198.2): SpreadsheetML has no NaN/Inf literal, so
// non-finite cached numbers are written as this error value.
constexpr uint8_t kNumErrorCode = 0x24;

// ColInfo ([MS-XLS] §2.4.53): colFirst (2), colLast (2), coldx (2), ixfe (2),
// grbit (2), unused2 (2). The grbit bits used here are fHidden and fUserSet;
// outline level and fCollapsed are decoded below, best fit and phonetic
// flags stay unmapped.
constexpr size_t kColInfoSize = 12;
constexpr size_t kColInfoFirstOffset = 0;
constexpr size_t kColInfoLastOffset = 2;
constexpr size_t kColInfoWidthOffset = 4;
constexpr size_t kColInfoXfOffset = 6;
constexpr size_t kColInfoFlagsOffset = 8;
constexpr uint16_t kColInfoHiddenFlag = 0x0001;
constexpr uint16_t kColInfoUserSetFlag = 0x0002;
// grbit bits 8..10 carry the outline level, bit 12 is fCollapsed; the
// SpreadsheetML outline cap is 7 (ECMA-376 §18.3.1.13).
constexpr uint16_t kColInfoOutlineMask = 0x0700;
constexpr uint16_t kColInfoOutlineShift = 8;
constexpr uint16_t kColInfoCollapsedFlag = 0x1000;
constexpr uint8_t kMaxOutlineLevel = 7;

// Row ([MS-XLS] §2.4.221): rw through unused1 (12 bytes), the option byte,
// reserved3 (1 byte, MUST be 1), then ixfe_val and the border flags.
constexpr size_t kRowSize = 16;
constexpr size_t kRowIndexOffset = 0;
constexpr size_t kRowColMicOffset = 2;
constexpr size_t kRowColMacOffset = 4;
constexpr size_t kRowHeightOffset = 6;
constexpr size_t kRowOptionOffset = 12;
constexpr size_t kRowXfOffset = 14;
constexpr uint8_t kRowHiddenFlag = 0x20;
constexpr uint8_t kRowCustomHeightFlag = 0x40;
constexpr uint8_t kRowFormattedFlag = 0x80;
// The option byte at kRowOptionOffset packs everything: bits 0..2 are the
// outline level and bit 4 is fCollapsed ([MS-XLS] §2.4.221).
constexpr uint8_t kRowOutlineMask = 0x07;
constexpr uint8_t kRowCollapsedFlag = 0x10;
constexpr uint16_t kRowXfMask = 0x0FFF;
constexpr uint16_t kRowMinHeight = 2;
constexpr uint16_t kRowMaxHeight = 8192;
constexpr uint16_t kRowMaxColMic = 255;
constexpr uint16_t kRowMaxColMac = 256;

// DefaultRowHeight ([MS-XLS] §2.4.87): grbit (2), miyRw (2).
constexpr size_t kDefaultRowHeightSize = 4;
constexpr size_t kDefaultRowHeightFlagsOffset = 0;
constexpr size_t kDefaultRowHeightHeightOffset = 2;
constexpr uint16_t kDefaultRowCustomHeightFlag = 0x0001;
constexpr uint16_t kDefaultRowZeroHeightFlag = 0x0002;
constexpr uint16_t kDefaultRowMaxHeight = 8179;

// DefColWidth ([MS-XLS] §2.4.89): cchdefColWidth (2).
constexpr size_t kDefColWidthSize = 2;
constexpr uint16_t kDefColWidthMax = 255;

// MergeCells ([MS-XLS] §2.4.168): cmcs (2), then one Ref8 ([MS-XLS]
// §2.5.208) per range: rwFirst, rwLast, colFirst, colLast (2 bytes each).
// Both dimensions are zero-based and inclusive. A record carries at most
// 1026 ranges; larger merge sets are split across adjacent records.
constexpr size_t kMergeCellsHeaderSize = 2;
constexpr size_t kMergeCellsCountOffset = 0;
constexpr size_t kRef8Size = 8;
constexpr size_t kRef8RowFirstOffset = 0;
constexpr size_t kRef8RowLastOffset = 2;
constexpr size_t kRef8ColFirstOffset = 4;
constexpr size_t kRef8ColLastOffset = 6;
constexpr uint16_t kMergeCellsMaxRanges = 1026;

// RefU ([MS-XLS] §2.5.211): rwFirst (2), rwLast (2), colFirst (1), colLast
// (1). BIFF8 has 256 columns, so the column endpoints are one byte each.
constexpr size_t kRefUSize = 6;
constexpr size_t kRefURowFirstOffset = 0;
constexpr size_t kRefURowLastOffset = 2;
constexpr size_t kRefUColFirstOffset = 4;
constexpr size_t kRefUColLastOffset = 5;

std::expected<model::Cell, Error> ReadCellHeader(Bytes data, size_t minimum,
                                                 const char* record_name) {
  if (data.size() < minimum) {
    return std::unexpected(
        Error{std::string(record_name) + " record too short"});
  }
  model::Cell cell;
  cell.row = base::U16(data, kCellRowOffset);
  cell.col = base::U16(data, kCellColOffset);
  cell.xf_index = base::U16(data, kCellXfOffset);
  if (cell.col > kMaxCol) {
    return std::unexpected(
        Error{std::string(record_name) + " column is outside the BIFF8 grid"});
  }
  return cell;
}

std::expected<model::Cell, Error> ParseLabelSst(const Record& rec) {
  auto cell = ReadCellHeader(rec.data, kLabelSstSize, "LABELSST");
  if (!cell) {
    return cell;
  }
  cell->value = model::Text{base::U32(rec.data, kLabelSstIndexOffset)};
  return cell;
}

// Label ([MS-XLS] §2.4.148) inlines an XLUnicodeString ([MS-XLS] §2.5.294).
// Unlike an SST string it has no rich/phonetic fields and no Continue chain,
// so the characters must fit inside this record.
std::expected<model::Cell, Error> ParseLabel(const Record& rec) {
  auto cell = ReadCellHeader(rec.data, kLabelHeaderSize, "LABEL");
  if (!cell) {
    return cell;
  }
  const uint16_t cch = base::U16(rec.data, kLabelCchOffset);
  const bool high_byte =
      (rec.data[kLabelFlagsOffset] & kLabelHighByteFlag) != 0;
  const size_t char_bytes =
      high_byte ? static_cast<size_t>(cch) * 2 : static_cast<size_t>(cch);
  if (rec.data.size() - kLabelCharsOffset < char_bytes) {
    return std::unexpected(Error{"LABEL string out of bounds"});
  }
  const Bytes chars = rec.data.subspan(kLabelCharsOffset, char_bytes);
  cell->value = model::InlineText{high_byte ? detail::Utf16BytesToUtf8(chars)
                                            : detail::Latin1ToUtf8(chars)};
  return cell;
}

// Blank ([MS-XLS] §2.4.20) is a formatting placeholder: it carries only the
// Cell structure, so the decoded cell keeps its ixfe and a Blank value.
std::expected<model::Cell, Error> ParseBlank(const Record& rec) {
  return ReadCellHeader(rec.data, kBlankSize, "BLANK");
}

// MulBlank ([MS-XLS] §2.4.174): a row slice of styled blanks. Every entry is
// an IXFCell ([MS-XLS] §2.5.168), so the payload between colFirst and colLast
// must hold exactly one u16 per column.
std::expected<std::vector<model::Cell>, Error> ParseMulBlank(
    const Record& rec) {
  if (rec.data.size() < kMulBlankHeaderSize + kMulBlankFooterSize) {
    return std::unexpected(Error{"MULBLANK record too short"});
  }
  const size_t entries_size =
      rec.data.size() - kMulBlankHeaderSize - kMulBlankFooterSize;
  if (entries_size % kIxfeSize != 0) {
    return std::unexpected(
        Error{"MULBLANK record has a truncated IXFCell array"});
  }
  const uint16_t row = base::U16(rec.data, kCellRowOffset);
  const uint32_t col_first = base::U16(rec.data, kCellColOffset);
  const uint32_t col_last =
      base::U16(rec.data, rec.data.size() - kMulBlankFooterSize);
  const size_t count = entries_size / kIxfeSize;
  if (count == 0 || col_last < col_first || col_last - col_first != count - 1) {
    return std::unexpected(
        Error{"MULBLANK colLast does not match the IXFCell array"});
  }
  std::vector<model::Cell> cells;
  cells.reserve(count);
  for (size_t i = 0; i < count; ++i) {
    const uint32_t col = col_first + i;
    if (col > kMaxCol) {
      return std::unexpected(
          Error{"MULBLANK column is outside the BIFF8 grid"});
    }
    model::Cell cell;
    cell.row = row;
    cell.col = static_cast<uint16_t>(col);
    cell.xf_index = base::U16(rec.data, kMulBlankHeaderSize + i * kIxfeSize);
    cells.push_back(std::move(cell));
  }
  return cells;
}

std::expected<model::Cell, Error> ParseNumber(const Record& rec) {
  auto cell = ReadCellHeader(rec.data, kNumberSize, "NUMBER");
  if (!cell) {
    return cell;
  }
  const uint64_t bits = base::U64(rec.data, kNumberValueOffset);
  double value = 0.0;
  std::memcpy(&value, &bits, sizeof(value));
  cell->value = model::Number{value};
  return cell;
}

// A1-style cell name for warning text (zero-based inputs).
std::string CellName(uint16_t row, uint16_t col) {
  std::string name;
  uint32_t value = col;
  for (;;) {
    name.insert(name.begin(), static_cast<char>('A' + value % 26));
    if (value < 26) {
      break;
    }
    value = value / 26 - 1;
  }
  return name + std::to_string(row + 1);
}

// Detailed warnings kept per sheet. Beyond the cap the details are dropped
// but still counted, so a pathological substream cannot grow SheetData
// without bound; Finish() appends one summary line.
constexpr size_t kMaxDetailedWarnings = 64;

class WarningLog {
 public:
  void Add(std::string message) {
    if (entries_.size() < kMaxDetailedWarnings) {
      entries_.push_back(std::move(message));
    } else {
      ++suppressed_;
    }
  }

  // Appends the "N more warnings suppressed" summary when the cap was hit.
  void Finish() {
    if (suppressed_ > 0) {
      entries_.push_back(std::to_string(suppressed_) +
                         " more warnings suppressed");
      suppressed_ = 0;
    }
  }

  std::vector<std::string> Take() {
    return std::move(entries_);
  }

 private:
  std::vector<std::string> entries_;
  size_t suppressed_ = 0;
};

// Replaces a non-finite numeric cell with #NUM! and records why. BIFF8 can
// carry NaN/Inf in a NUMBER/RK field; SpreadsheetML cannot represent either,
// and one such cell must not reject the package.
void DegradeNonFiniteNumber(model::Cell* cell, const char* record_name,
                            WarningLog& warnings) {
  auto* number = std::get_if<model::Number>(&cell->value);
  if (number == nullptr || std::isfinite(number->value)) {
    return;
  }
  warnings.Add(std::string(record_name) + " at " +
               CellName(cell->row, cell->col) +
               " has a non-finite value; wrote #NUM!");
  cell->value = model::ErrorValue{kNumErrorCode};
}

// Converts the cached result of a FormulaCell ([MS-XLS] §2.5.133) into the IR
// without rendering the expression. The writer emits only <v> when `text`
// stays empty.
model::FormulaText CachedFormulaText(FormulaCell formula,
                                     WarningLog* warnings) {
  model::FormulaText out;
  out.result_kind =
      static_cast<model::FormulaText::ResultKind>(formula.result_kind);
  out.number_value = formula.number_value;
  out.string_value = std::move(formula.string_value);
  out.bool_value = formula.bool_value;
  out.error_code = formula.error_code;
  if (out.result_kind == model::FormulaText::ResultKind::kNumber &&
      !std::isfinite(out.number_value)) {
    out.result_kind = model::FormulaText::ResultKind::kError;
    out.error_code = kNumErrorCode;
    if (warnings != nullptr) {
      warnings->Add("cached number at " + CellName(formula.row, formula.col) +
                    " is not finite; wrote #NUM!");
    }
  }
  return out;
}

// Renders the expression when possible and always carries the cached value.
model::FormulaText ToFormulaText(FormulaCell formula, WarningLog* warnings) {
  auto text = FormulaToText(formula.expression);
  model::FormulaText out = CachedFormulaText(std::move(formula), warnings);
  if (text) {
    out.text = std::move(*text);
  } else if (warnings != nullptr) {
    // Degrade to the cached value and keep the cell: one unsupported RPN
    // token must not discard an otherwise readable workbook.
    warnings->Add("formula at " + CellName(formula.row, formula.col) +
                  " could not be rendered (" + text.error().message +
                  "); kept its cached value");
  }
  return out;
}

// Formula ([MS-XLS] §2.4.127): Cell + num (8) + grbit (2) + chn (4) + cce (2)
// + rgce. The FORMULA record size before rgce.
constexpr size_t kFormulaHeaderSize = 22;

// SHRFMLA ([MS-XLS] §2.4.260): refU (6) + reserved (1) + cUse (1) + cce (2) +
// rgce (cce). The record repeats the shared expression for the FORMULA cell
// it follows — the group master — and its refU range bounds the members.
constexpr size_t kSharedFmlaCceOffset = kRefUSize + 2;
constexpr size_t kSharedFmlaRgceOffset = kRefUSize + 4;
constexpr size_t kSharedFmlaHeaderSize = kSharedFmlaRgceOffset;

// STRING ([MS-XLS] §2.4.207): XLUnicodeString ([MS-XLS] §2.5.294): cch (2),
// flags (1, bit 0 = fHighByte), then one or two bytes per character. The
// record follows a FORMULA whose cached result is a string.
constexpr size_t kStringCchOffset = 0;
constexpr size_t kStringFlagsOffset = 2;
constexpr size_t kStringCharsOffset = 3;
constexpr size_t kStringHeaderSize = kStringCharsOffset;

// ARRAY ([MS-XLS] §2.4.4): refU (6) + fAlwaysCalc/reserved (2) + unused (4) +
// cce (2) + rgce (cce).
constexpr size_t kArrayCceOffset = kRefUSize + 6;
constexpr size_t kArrayRgceOffset = kRefUSize + 8;
constexpr size_t kArrayHeaderSize = kArrayRgceOffset;

// SHRFMLA ([MS-XLS] §2.4.260) state: the definition's refU range, the master
// cell whose FORMULA record immediately precedes the record, and the shared
// expression. Members (FORMULA with a lone ptgExp) are relocated from the
// master's address.
struct SharedDefinition {
  uint16_t row_first = 0;
  uint16_t row_last = 0;
  uint16_t col_first = 0;
  uint16_t col_last = 0;
  uint16_t master_row = 0;
  uint16_t master_col = 0;
  FormulaNode expression;
};

// Formula state within one worksheet substream.
//
// A shared/array member (FORMULA whose rgce is a single ptgExp) usually
// follows its definition, so it resolves immediately; when it does not, it
// parks in `unresolved` until a later ARRAY/SHRFMLA record arrives. A FORMULA
// with a string cache waits for the STRING record that MUST follow it.
struct FormulaState {
  FormulaCell string_pending;
  bool has_string_pending = false;
  // Most recent FORMULA, which the following SHRFMLA takes as its master.
  FormulaCell last_formula;
  bool has_last_formula = false;
  std::vector<FormulaCell> unresolved;
  std::vector<SharedDefinition> shared;
};

// One parsed ARRAY record: the range the array formula covers plus its
// shared expression. Members are matched by ptgExp target cell.
struct ArrayDefinition {
  uint16_t row_first = 0;
  uint16_t row_last = 0;
  uint16_t col_first = 0;
  uint16_t col_last = 0;
  FormulaNode expression;
};

// True when the ptgExp target `row`/`col` lands inside the ARRAY's refU range.
bool ArrayCovers(const ArrayDefinition& array, uint16_t row, uint16_t col) {
  return row >= array.row_first && row <= array.row_last &&
         col >= array.col_first && col <= array.col_last;
}

model::Cell MaterializeFormula(FormulaCell formula, WarningLog* warnings) {
  model::Cell cell;
  cell.row = formula.row;
  cell.col = formula.col;
  cell.xf_index = formula.xf_index;
  cell.value = ToFormulaText(std::move(formula), warnings);
  return cell;
}

// Materializes only the cached result: no <f> is written. Used when the
// expression is a ptgExp whose shared definition never resolved, because the
// master reference is not this cell's formula.
model::Cell MaterializeCachedFormula(FormulaCell formula,
                                     WarningLog* warnings) {
  model::Cell cell;
  cell.row = formula.row;
  cell.col = formula.col;
  cell.xf_index = formula.xf_index;
  cell.value = CachedFormulaText(std::move(formula), warnings);
  return cell;
}

// Replaces a member's lone ptgExp with the concrete expression from a
// matching SHRFMLA definition (relocated to the member's address) or from a
// covering ARRAY range (used verbatim). Returns false when neither applies,
// leaving the ptgExp placeholder in the expression.
bool ResolveMemberExpression(FormulaCell* member, const FormulaState& state,
                             const std::vector<ArrayDefinition>& arrays) {
  const auto* exp = std::get_if<FormulaExp>(&member->expression.token);
  if (exp == nullptr) {
    return false;
  }
  for (const SharedDefinition& definition : state.shared) {
    if (exp->cell.row != definition.master_row ||
        exp->cell.col != definition.master_col) {
      continue;
    }
    // The refU range bounds the group; a member outside it is corruption and
    // must not inherit the definition.
    if (member->row < definition.row_first ||
        member->row > definition.row_last ||
        member->col < definition.col_first ||
        member->col > definition.col_last) {
      continue;
    }
    auto relocated = RelocateFormula(
        definition.expression,
        FormulaBaseCell{definition.master_row, definition.master_col},
        FormulaBaseCell{member->row, member->col});
    if (!relocated) {
      return false;
    }
    member->expression = std::move(*relocated);
    return true;
  }
  for (const ArrayDefinition& array : arrays) {
    if (!ArrayCovers(array, exp->cell.row, exp->cell.col)) {
      continue;
    }
    member->expression = array.expression;  // members share it verbatim
    return true;
  }
  return false;
}

// Retries every parked member against the definitions collected so far,
// appending the ones that now resolve in submission order.
void ResolvePendingMembers(FormulaState& state,
                           const std::vector<ArrayDefinition>& arrays,
                           std::vector<model::Cell>& cells,
                           WarningLog& warnings) {
  auto member = state.unresolved.begin();
  while (member != state.unresolved.end()) {
    if (!ResolveMemberExpression(&*member, state, arrays)) {
      ++member;
      continue;
    }
    cells.push_back(MaterializeFormula(std::move(*member), &warnings));
    member = state.unresolved.erase(member);
  }
}

// Returns the decoded cell, or nullopt while the FORMULA is parked (awaiting
// a STRING record or a definition for its ptgExp).
std::expected<std::optional<model::Cell>, Error> ParseFormulaCell(
    const Record& rec, FormulaState& state,
    const std::vector<ArrayDefinition>& arrays, WarningLog& warnings) {
  auto cell = ReadCellHeader(rec.data, kFormulaHeaderSize, "FORMULA");
  if (!cell) {
    return std::unexpected(
        ErrorAt(std::move(cell.error().message), rec.offset));
  }
  auto formula = ParseFormula(rec.data, {});
  if (!formula) {
    return std::unexpected(Error{"FORMULA: " + formula.error().message});
  }
  state.last_formula = *formula;
  state.has_last_formula = true;

  // A lone ptgExp ([MS-XLS] §2.5.198.58) marks a shared-formula member or
  // an array-formula member: the expression lives in the SHRFMLA or ARRAY
  // record that defines the range.
  const bool is_member =
      std::holds_alternative<FormulaExp>(formula->expression.token);
  if (is_member) {
    if (formula->result_kind == FormulaCell::ResultKind::kString) {
      // A string cache still needs the following STRING record; attach the
      // definition now so the completed cell carries the relocated text.
      ResolveMemberExpression(&*formula, state, arrays);
      state.string_pending = std::move(*formula);
      state.has_string_pending = true;
      return std::nullopt;
    }
    if (ResolveMemberExpression(&*formula, state, arrays)) {
      return std::optional<model::Cell>{
          MaterializeFormula(std::move(*formula), &warnings)};
    }
    state.unresolved.push_back(std::move(*formula));
    return std::nullopt;
  }
  // A string cache ([MS-XLS] §2.5.267 type 3) parks the cell too: the cached
  // text arrives in the STRING record that follows the FORMULA.
  if (formula->result_kind == FormulaCell::ResultKind::kString) {
    state.string_pending = std::move(*formula);
    state.has_string_pending = true;
    return std::nullopt;
  }
  return std::optional<model::Cell>{
      MaterializeFormula(std::move(*formula), &warnings)};
}

// Completes a parked string-cache FORMULA with the cached text from its
// STRING record ([MS-XLS] §2.4.207). A STRING without a parked FORMULA is
// orphaned (the FORMULA may have been skipped or the substream is corrupt):
// the record is ignored with a warning instead of rejecting the workbook.
std::expected<std::optional<model::Cell>, Error> CompleteStringFormula(
    const Record& rec, FormulaState& state, WarningLog& warnings) {
  if (!state.has_string_pending) {
    warnings.Add(
        "STRING record has no pending string-cache formula; ignored it");
    return std::optional<model::Cell>{};
  }
  if (rec.data.size() < kStringHeaderSize) {
    return std::unexpected(Error{"STRING record too short"});
  }
  const uint16_t cch = base::U16(rec.data, kStringCchOffset);
  const bool high_byte =
      (rec.data[kStringFlagsOffset] & kLabelHighByteFlag) != 0;
  const size_t char_bytes =
      high_byte ? static_cast<size_t>(cch) * 2 : static_cast<size_t>(cch);
  if (rec.data.size() - kStringCharsOffset < char_bytes) {
    return std::unexpected(Error{"STRING characters out of bounds"});
  }
  const Bytes chars = rec.data.subspan(kStringCharsOffset, char_bytes);
  FormulaCell formula = std::move(state.string_pending);
  state.has_string_pending = false;
  formula.string_value =
      high_byte ? detail::Utf16BytesToUtf8(chars) : detail::Latin1ToUtf8(chars);
  if (std::holds_alternative<FormulaExp>(formula.expression.token)) {
    // The shared definition never arrived: the master reference is not this
    // member's formula, so only the cached value (here the STRING text) is
    // written and the degradation is recorded.
    warnings.Add("shared formula at " + CellName(formula.row, formula.col) +
                 " could not be resolved from a definition; kept its cached "
                 "value");
    return std::optional<model::Cell>{
        MaterializeCachedFormula(std::move(formula), &warnings)};
  }
  return std::optional<model::Cell>{
      MaterializeFormula(std::move(formula), &warnings)};
}

// Parses one ARRAY record ([MS-XLS] §2.4.4) into the substream's array
// table: refU (6) + fAlwaysCalc/reserved (2) + unused (4) + cce (2) + rgce.
// An expression using an unsupported RPN token yields nullopt: the definition
// is ignored with a warning instead of rejecting the workbook.
std::expected<std::optional<ArrayDefinition>, Error> ParseArray(
    const Record& rec) {
  if (rec.data.size() < kArrayHeaderSize) {
    return std::unexpected(Error{"ARRAY record too short"});
  }
  ArrayDefinition array;
  array.row_first = base::U16(rec.data, kRefURowFirstOffset);
  array.row_last = base::U16(rec.data, kRefURowLastOffset);
  array.col_first = rec.data[kRefUColFirstOffset];
  array.col_last = rec.data[kRefUColLastOffset];
  if (array.row_first > array.row_last || array.col_first > array.col_last) {
    return std::unexpected(Error{"ARRAY range is inverted"});
  }
  if (array.col_first > kMaxCol || array.col_last > kMaxCol) {
    return std::unexpected(Error{"ARRAY column is outside the BIFF8 grid"});
  }
  const uint16_t cce = base::U16(rec.data, kArrayCceOffset);
  if (rec.data.size() - kArrayRgceOffset < cce) {
    return std::unexpected(Error{"ARRAY rgce is truncated"});
  }
  auto expression = ParseRpnTokens(rec.data.subspan(kArrayRgceOffset, cce));
  if (!expression) {
    return std::optional<ArrayDefinition>{};
  }
  array.expression = std::move(*expression);
  return std::optional<ArrayDefinition>{std::move(array)};
}

// Registers a SHRFMLA ([MS-XLS] §2.4.260) definition. The record MUST follow
// the master FORMULA ([MS-XLS] §2.4.260), whose cell is the definition's
// origin; the refU range only bounds which cells may be members. Members
// parked before this record resolve here.
std::expected<void, Error> AppendSharedFmla(
    const Record& rec, FormulaState& state,
    const std::vector<ArrayDefinition>& arrays, std::vector<model::Cell>& cells,
    WarningLog& warnings) {
  if (!state.has_last_formula) {
    return std::unexpected(
        Error{"SHRFMLA arrives without a preceding FORMULA record"});
  }
  if (rec.data.size() < kSharedFmlaHeaderSize) {
    return std::unexpected(Error{"SHRFMLA record too short"});
  }
  SharedDefinition definition;
  definition.row_first = base::U16(rec.data, kRefURowFirstOffset);
  definition.row_last = base::U16(rec.data, kRefURowLastOffset);
  definition.col_first = rec.data[kRefUColFirstOffset];
  definition.col_last = rec.data[kRefUColLastOffset];
  if (definition.row_first > definition.row_last ||
      definition.col_first > definition.col_last) {
    return std::unexpected(Error{"SHRFMLA range is inverted"});
  }
  if (definition.col_first > kMaxCol || definition.col_last > kMaxCol) {
    return std::unexpected(Error{"SHRFMLA column is outside the BIFF8 grid"});
  }
  const uint16_t cce = base::U16(rec.data, kSharedFmlaCceOffset);
  if (rec.data.size() - kSharedFmlaRgceOffset < cce) {
    return std::unexpected(Error{"SHRFMLA rgce is truncated"});
  }
  auto expression = ParseRpnTokens(
      rec.data.subspan(kSharedFmlaRgceOffset, cce),
      FormulaBaseCell{state.last_formula.row, state.last_formula.col});
  if (!expression) {
    warnings.Add("SHRFMLA at " +
                 CellName(state.last_formula.row, state.last_formula.col) +
                 " could not be rendered (" + expression.error().message +
                 "); ignored the shared definition");
    return {};
  }
  definition.master_row = state.last_formula.row;
  definition.master_col = state.last_formula.col;
  definition.expression = std::move(*expression);
  state.shared.push_back(std::move(definition));
  ResolvePendingMembers(state, arrays, cells, warnings);
  return {};
}

// RkNumber ([MS-XLS] §2.5.217): bit 0 divides the decoded value by 100;
// bit 1 selects a signed 30-bit integer, otherwise the 30 bits are the most
// significant half of an IEEE 754 double whose low 34 bits are zero.
double DecodeRk(uint32_t rk) {
  const uint32_t raw = rk & kRkValueMask;
  double value = 0.0;
  if ((rk & kRkInteger) != 0) {
    // Sign-extend the 30-bit value without relying on implementation-defined
    // arithmetic right shift. `raw` is a multiple of four, so the division is
    // exact and yields the integer the spec describes.
    const int64_t signed_raw = (raw & kRkSignBit) != 0
                                   ? static_cast<int64_t>(raw) - kTwoTo32
                                   : static_cast<int64_t>(raw);
    value = static_cast<double>(signed_raw / 4);
  } else {
    const uint64_t bits = static_cast<uint64_t>(raw) << 32;
    std::memcpy(&value, &bits, sizeof(value));
  }
  if ((rk & kRkDivideByHundred) != 0) {
    value /= 100.0;
  }
  return value;
}

std::expected<model::Cell, Error> ParseRk(const Record& rec) {
  auto cell = ReadCellHeader(rec.data, kRkSize, "RK");
  if (!cell) {
    return cell;
  }
  cell->value = model::Number{DecodeRk(base::U32(rec.data, kRkValueOffset))};
  return cell;
}

std::expected<std::vector<model::Cell>, Error> ParseMulRk(const Record& rec) {
  if (rec.data.size() < kMulRkHeaderSize + kMulRkFooterSize) {
    return std::unexpected(Error{"MULRK record too short"});
  }
  const size_t entries_size =
      rec.data.size() - kMulRkHeaderSize - kMulRkFooterSize;
  if (entries_size % kRkRecSize != 0) {
    return std::unexpected(Error{"MULRK record has a truncated RkRec array"});
  }
  const uint16_t row = base::U16(rec.data, kCellRowOffset);
  const uint32_t col_first = base::U16(rec.data, kCellColOffset);
  const uint32_t col_last =
      base::U16(rec.data, rec.data.size() - kMulRkFooterSize);
  const size_t count = entries_size / kRkRecSize;
  // MulRk ([MS-XLS] §2.4.175): the RkRec array covers colFirst..colLast, so
  // the entry count is determined by the two column fields and must agree
  // with the payload length. A single entry has colFirst == colLast.
  if (count == 0 || col_last < col_first || col_last - col_first != count - 1) {
    return std::unexpected(
        Error{"MULRK colLast does not match the RkRec array"});
  }
  std::vector<model::Cell> cells;
  cells.reserve(count);
  for (size_t i = 0; i < count; ++i) {
    const size_t entry = kMulRkHeaderSize + i * kRkRecSize;
    const uint32_t col = col_first + i;
    if (col > kMaxCol) {
      return std::unexpected(Error{"MULRK column is outside the BIFF8 grid"});
    }
    model::Cell cell;
    cell.row = row;
    cell.col = static_cast<uint16_t>(col);
    cell.xf_index = base::U16(rec.data, entry + kRkRecXfOffset);
    cell.value =
        model::Number{DecodeRk(base::U32(rec.data, entry + kRkRecValueOffset))};
    cells.push_back(std::move(cell));
  }
  return cells;
}

std::expected<model::Cell, Error> ParseBoolErr(const Record& rec) {
  auto cell = ReadCellHeader(rec.data, kBoolErrSize, "BOOLERR");
  if (!cell) {
    return cell;
  }
  const uint8_t raw = rec.data[kBoolErrValueOffset];
  const uint8_t is_error = rec.data[kBoolErrIsErrorOffset];
  if (is_error == 0) {
    // Bes ([MS-XLS] §2.5.10): the Boolean form admits 0x00 and 0x01, but
    // the product-behavior note records that Excel can save an error code
    // in the value field with fError = 0. Anything above 1 is therefore
    // degraded to an error cell instead of rejecting the workbook.
    cell->value = raw > 1 ? model::CellValue{model::ErrorValue{raw}}
                          : model::CellValue{model::Bool{raw != 0}};
  } else if (is_error == 1) {
    cell->value = model::ErrorValue{raw};
  } else {
    return std::unexpected(Error{"BOOLERR fError is not 0 or 1"});
  }
  return cell;
}

// ColInfo ([MS-XLS] §2.4.53): a formatted column range. coldx is in 1/256th
// of a character width; the writer adds SpreadsheetML's cell padding when it
// emits <col width>. A range outside A..IV is ignored (nullopt): real
// Excel-produced files carry degenerate ranges that LibreOffice also ignores,
// and one such record must not discard the sheet.
std::expected<std::optional<model::ColumnInfo>, Error> ParseColInfo(
    const Record& rec) {
  if (rec.data.size() < kColInfoSize) {
    return std::unexpected(Error{"COLINFO record too short"});
  }
  model::ColumnInfo column;
  column.first = base::U16(rec.data, kColInfoFirstOffset);
  column.last = base::U16(rec.data, kColInfoLastOffset);
  if (column.first > kMaxCol || column.last > kMaxCol) {
    return std::optional<model::ColumnInfo>{};
  }
  if (column.last < column.first) {
    return std::unexpected(Error{"COLINFO colLast is before colFirst"});
  }
  column.width_256 = base::U16(rec.data, kColInfoWidthOffset);
  column.xf_index = base::U16(rec.data, kColInfoXfOffset);
  const uint16_t flags = base::U16(rec.data, kColInfoFlagsOffset);
  column.hidden = (flags & kColInfoHiddenFlag) != 0;
  column.user_set = (flags & kColInfoUserSetFlag) != 0;
  const uint16_t outline =
      (flags & kColInfoOutlineMask) >> kColInfoOutlineShift;
  column.outline_level = outline > kMaxOutlineLevel
                             ? kMaxOutlineLevel
                             : static_cast<uint8_t>(outline);
  column.collapsed = (flags & kColInfoCollapsedFlag) != 0;
  return std::optional<model::ColumnInfo>{column};
}

// Row ([MS-XLS] §2.4.221): the row's height and visibility. colMic/colMac
// delimit the populated columns and have no SpreadsheetML counterpart; they
// are validated but not stored. ixfe_val is undefined unless fGhostDirty is
// set, so an unformatted row always reports index 0.
std::expected<model::RowInfo, Error> ParseRow(const Record& rec) {
  if (rec.data.size() < kRowSize) {
    return std::unexpected(Error{"ROW record too short"});
  }
  const uint16_t col_mic = base::U16(rec.data, kRowColMicOffset);
  const uint16_t col_mac = base::U16(rec.data, kRowColMacOffset);
  if (col_mic > kRowMaxColMic || col_mac > kRowMaxColMac) {
    return std::unexpected(Error{"ROW column range is outside the BIFF8 grid"});
  }
  if (col_mac < col_mic) {
    return std::unexpected(Error{"ROW colMac is before colMic"});
  }
  model::RowInfo row;
  row.row = base::U16(rec.data, kRowIndexOffset);
  row.height_twips = base::U16(rec.data, kRowHeightOffset);
  if (row.height_twips < kRowMinHeight || row.height_twips > kRowMaxHeight) {
    return std::unexpected(Error{"ROW height is outside the BIFF8 range"});
  }
  const uint8_t options = rec.data[kRowOptionOffset];
  row.hidden = (options & kRowHiddenFlag) != 0;
  row.custom_height = (options & kRowCustomHeightFlag) != 0;
  row.formatted = (options & kRowFormattedFlag) != 0;
  row.outline_level = options & kRowOutlineMask;
  row.collapsed = (options & kRowCollapsedFlag) != 0;
  row.xf_index = row.formatted
                     ? static_cast<uint16_t>(base::U16(rec.data, kRowXfOffset) &
                                             kRowXfMask)
                     : 0;
  return row;
}

// DefaultRowHeight ([MS-XLS] §2.4.87): the height of empty rows. When
// fDyZero is set the height field is miyRwHidden, the height to restore when
// the row is unhidden.
std::expected<model::DefaultRowHeight, Error> ParseDefaultRowHeight(
    const Record& rec) {
  if (rec.data.size() < kDefaultRowHeightSize) {
    return std::unexpected(Error{"DEFAULTROWHEIGHT record too short"});
  }
  const uint16_t flags = base::U16(rec.data, kDefaultRowHeightFlagsOffset);
  model::DefaultRowHeight height;
  height.height_twips = base::U16(rec.data, kDefaultRowHeightHeightOffset);
  height.custom_height = (flags & kDefaultRowCustomHeightFlag) != 0;
  height.zero_height = (flags & kDefaultRowZeroHeightFlag) != 0;
  if ((!height.zero_height && height.height_twips == 0) ||
      height.height_twips > kDefaultRowMaxHeight) {
    return std::unexpected(
        Error{"DEFAULTROWHEIGHT height is outside the BIFF8 range"});
  }
  return height;
}

// DefColWidth ([MS-XLS] §2.4.89): the default column width in characters.
std::expected<uint16_t, Error> ParseDefColWidth(const Record& rec) {
  if (rec.data.size() < kDefColWidthSize) {
    return std::unexpected(Error{"DEFCOLWIDTH record too short"});
  }
  const uint16_t width = base::U16(rec.data, 0);
  if (width > kDefColWidthMax) {
    return std::unexpected(
        Error{"DEFCOLWIDTH width is outside the BIFF8 range"});
  }
  return width;
}

// Two Ref8 ranges overlap when both their row and column intervals
// intersect; ranges that only share an edge are disjoint.
bool RangesOverlap(const model::MergeRange& a, const model::MergeRange& b) {
  return a.row_first <= b.row_last && b.row_first <= a.row_last &&
         a.col_first <= b.col_last && b.col_first <= a.col_last;
}

// MergeCells ([MS-XLS] §2.4.168): cmcs specifies how many Ref8 ranges
// follow; trailing bytes after the array are ignored like the other
// fixed-layout records. Excel splits a merge set larger than 1026 ranges
// across adjacent records, which AppendSheetRecord accumulates into the same
// list.
std::expected<std::vector<model::MergeRange>, Error> ParseMergeCells(
    const Record& rec) {
  if (rec.data.size() < kMergeCellsHeaderSize) {
    return std::unexpected(Error{"MERGEDCELLS record too short"});
  }
  const uint16_t count = base::U16(rec.data, kMergeCellsCountOffset);
  if (count > kMergeCellsMaxRanges) {
    return std::unexpected(Error{"MERGEDCELLS range count exceeds 1026"});
  }
  if (rec.data.size() - kMergeCellsHeaderSize <
      static_cast<size_t>(count) * kRef8Size) {
    return std::unexpected(Error{"MERGEDCELLS range array is truncated"});
  }
  std::vector<model::MergeRange> ranges;
  ranges.reserve(count);
  for (size_t i = 0; i < count; ++i) {
    const size_t at = kMergeCellsHeaderSize + i * kRef8Size;
    model::MergeRange range;
    range.row_first = base::U16(rec.data, at + kRef8RowFirstOffset);
    range.row_last = base::U16(rec.data, at + kRef8RowLastOffset);
    range.col_first = base::U16(rec.data, at + kRef8ColFirstOffset);
    range.col_last = base::U16(rec.data, at + kRef8ColLastOffset);
    if (range.row_first > range.row_last) {
      return std::unexpected(Error{"MERGEDCELLS row range is inverted"});
    }
    if (range.col_first > range.col_last) {
      return std::unexpected(Error{"MERGEDCELLS column range is inverted"});
    }
    // Colx ([MS-XLS] §2.5.54) permits 0x00FF as the "all columns" sentinel,
    // so the BIFF8 A..IV grid is the upper bound for either endpoint.
    if (range.col_first > kMaxCol || range.col_last > kMaxCol) {
      return std::unexpected(
          Error{"MERGEDCELLS column is outside the BIFF8 grid"});
    }
    // §2.4.168 requires the ranges in one record to be pairwise disjoint.
    // Adjacent records are accumulated without a cross-record check.
    const bool overlaps = std::any_of(ranges.begin(), ranges.end(),
                                      [&range](const model::MergeRange& other) {
                                        return RangesOverlap(range, other);
                                      });
    if (overlaps) {
      return std::unexpected(Error{"MERGEDCELLS ranges overlap"});
    }
    ranges.push_back(range);
  }
  return ranges;
}

// Window2 ([MS-XLS] §2.4.346): 18-byte sheet window record. Only the grbit
// display flags and the freeze state are kept; rwTop/colLeft are the window
// scroll origin, not the pane split, which Pane carries.
constexpr size_t kWindow2Size = 18;
constexpr size_t kWindow2FlagsOffset = 0;
constexpr uint16_t kWindow2GridFlag = 0x0002;           // fDspGridRt
constexpr uint16_t kWindow2RowColFlag = 0x0004;         // fDspRwColRt
constexpr uint16_t kWindow2FrozenFlag = 0x0008;         // fFrozenRt
constexpr uint16_t kWindow2FrozenNoSplitFlag = 0x0100;  // fFrozenNoSplit
constexpr uint16_t kRwColIndexMask = 0x3FFF;

// Pane ([MS-XLS] §2.4.189): x, y, rwTop, colLeft, pnnAcct, reserved.
constexpr size_t kPaneSize = 10;
constexpr size_t kPaneXOffset = 0;
constexpr size_t kPaneYOffset = 2;
constexpr size_t kPaneTopRowOffset = 4;
constexpr size_t kPaneLeftColOffset = 6;
constexpr size_t kPaneActiveOffset = 8;
constexpr uint8_t kPaneTopLeft = 3;  // PaneType: 0 bottomRight .. 3 topLeft
constexpr uint16_t kPaneMaxSplit = 32767;

// Scl ([MS-XLS] §2.4.247): nscl / dscl, constrained to 1/10..4 by the spec.
constexpr size_t kSclSize = 4;
constexpr int32_t kSclMinZoom = 10;
constexpr int32_t kSclMaxZoom = 400;

// Setup ([MS-XLS] §2.4.257): 34 bytes. Only paper size, scale, orientation
// and the header/footer margins are mapped; resolution/copies/page start and
// the fit-to-page counters have no counterpart in this batch.
constexpr size_t kSetupSize = 34;
constexpr size_t kSetupPaperOffset = 0;
constexpr size_t kSetupScaleOffset = 2;
constexpr size_t kSetupFlagsOffset = 10;
constexpr size_t kSetupHeaderMarginOffset = 16;
constexpr size_t kSetupFooterMarginOffset = 24;
constexpr uint16_t kSetupPortraitFlag = 0x0002;
constexpr uint16_t kSetupNoPrinterFlag = 0x0004;
constexpr uint16_t kSetupNoOrientFlag = 0x0040;
constexpr uint16_t kSetupMinScale = 10;
constexpr uint16_t kSetupMaxScale = 400;
constexpr double kMarginMaxInches = 49.0;

// Header/Footer ([MS-XLS] §2.4.136, §2.4.124) carry an optional
// XLUnicodeString ([MS-XLS] §2.5.294); a zero-length record means empty text.
constexpr size_t kHeaderFooterCchOffset = 0;
constexpr size_t kHeaderFooterFlagsOffset = 2;
constexpr size_t kHeaderFooterCharsOffset = 3;

// LeftMargin/RightMargin/TopMargin/BottomMargin ([MS-XLS] §2.4.165, .226,
// .339, .26): a single Xnum in inches.
constexpr size_t kMarginSize = 8;

// VerticalPageBreaks/HorizontalPageBreaks ([MS-XLS] §2.4.343, §2.4.142):
// cbrk (2) followed by cbrk Break structures, each id/min/max (2 bytes each).
constexpr size_t kPageBreaksHeaderSize = 2;
constexpr size_t kBreakSize = 6;
constexpr size_t kBreakIdOffset = 0;
constexpr size_t kBreakMinOffset = 2;
constexpr size_t kBreakMaxOffset = 4;
constexpr uint16_t kVerticalBreaksMax = 255;
constexpr uint16_t kHorizontalBreaksMax = 1026;

// Index ([MS-XLS] §2.4.144): reserved, rwMic, rwMac, ibXF, then one
// FilePointer per DBCell record. Positions are validated only structurally;
// the parser does not use them for addressing.
constexpr size_t kIndexHeaderSize = 16;
constexpr size_t kIndexRowFirstOffset = 4;
constexpr size_t kIndexRowLastOffset = 8;
constexpr size_t kIndexPointerSize = 4;
constexpr uint32_t kIndexEmptyRow = 0;

// Little-endian IEEE 754 double at `at` ([MS-XLS] §2.5.342 Xnum).
double ReadDouble(Bytes data, size_t at) {
  const uint64_t bits = base::U64(data, at);
  double value = 0.0;
  std::memcpy(&value, &bits, sizeof(value));
  return value;
}

// Window2 ([MS-XLS] §2.4.346): display flags and the frozen-pane state. The
// Pane record supplies the split coordinates; the two records may appear in
// either order, so the flags live on SheetProps and the writer combines them.
std::expected<void, Error> ParseWindow2(const Record& rec,
                                        model::SheetProps& props) {
  if (rec.data.size() < kWindow2Size) {
    return std::unexpected(Error{"WINDOW2 record too short"});
  }
  const uint16_t flags = base::U16(rec.data, kWindow2FlagsOffset);
  const bool frozen = (flags & kWindow2FrozenFlag) != 0;
  const bool frozen_no_split = (flags & kWindow2FrozenNoSplitFlag) != 0;
  if (frozen_no_split && !frozen) {
    return std::unexpected(Error{"WINDOW2 FROZENNOSPLIT requires FFROZEN"});
  }
  props.window2_seen = true;
  props.show_gridlines = (flags & kWindow2GridFlag) != 0;
  props.show_rowcol = (flags & kWindow2RowColFlag) != 0;
  props.frozen = frozen;
  props.frozen_no_split = frozen_no_split;
  return {};
}

// Pane ([MS-XLS] §2.4.189): split position, lower-right pane origin and the
// active pane. x/y are cells when the panes are frozen and twips otherwise.
std::expected<model::FreezePanes, Error> ParsePane(const Record& rec) {
  if (rec.data.size() < kPaneSize) {
    return std::unexpected(Error{"PANE record too short"});
  }
  model::FreezePanes pane;
  pane.x = base::U16(rec.data, kPaneXOffset);
  pane.y = base::U16(rec.data, kPaneYOffset);
  pane.top_row = static_cast<uint16_t>(base::U16(rec.data, kPaneTopRowOffset) &
                                       kRwColIndexMask);
  pane.left_col = static_cast<uint16_t>(
      base::U16(rec.data, kPaneLeftColOffset) & kRwColIndexMask);
  pane.active_pane = rec.data[kPaneActiveOffset];
  if (pane.active_pane > kPaneTopLeft) {
    return std::unexpected(Error{"PANE active pane is invalid"});
  }
  if (pane.x > kPaneMaxSplit || pane.y > kPaneMaxSplit) {
    return std::unexpected(Error{"PANE split position is out of range"});
  }
  return pane;
}

// Scl ([MS-XLS] §2.4.247): the zoom fraction nscl/dscl as an integer percent.
std::expected<uint16_t, Error> ParseScl(const Record& rec) {
  if (rec.data.size() < kSclSize) {
    return std::unexpected(Error{"SCL record too short"});
  }
  const int32_t numerator = base::S16(rec.data, 0);
  const int32_t denominator = base::S16(rec.data, 2);
  if (numerator <= 0 || denominator <= 0) {
    return std::unexpected(Error{"SCL zoom fraction is not positive"});
  }
  const int64_t scaled = static_cast<int64_t>(numerator) * 100;
  const int64_t percent = (scaled + denominator / 2) / denominator;
  if (percent < kSclMinZoom || percent > kSclMaxZoom) {
    return std::unexpected(Error{"SCL zoom is outside 10-400%"});
  }
  return static_cast<uint16_t>(percent);
}

// Setup ([MS-XLS] §2.4.257). fNoPls makes paper size, scale and orientation
// undefined; fNoOrient forces portrait. numHdr/numFtr are the header and
// footer margins the pageMargins element needs.
std::expected<void, Error> ParseSetup(const Record& rec,
                                      model::SheetProps& props) {
  if (rec.data.size() < kSetupSize) {
    return std::unexpected(Error{"SETUP record too short"});
  }
  const uint16_t flags = base::U16(rec.data, kSetupFlagsOffset);
  const bool no_printer = (flags & kSetupNoPrinterFlag) != 0;
  const bool no_orient = (flags & kSetupNoOrientFlag) != 0;

  model::PageSetup setup;
  if (no_orient) {
    setup.orientation = model::PageSetup::Orientation::kPortrait;
  } else if (!no_printer) {
    setup.orientation = (flags & kSetupPortraitFlag) != 0
                            ? model::PageSetup::Orientation::kPortrait
                            : model::PageSetup::Orientation::kLandscape;
  }
  if (!no_printer) {
    const uint16_t paper_size = base::U16(rec.data, kSetupPaperOffset);
    if (paper_size != 0) {
      setup.paper_size = paper_size;
      setup.paper_size_set = true;
    }
    const uint16_t scale = base::U16(rec.data, kSetupScaleOffset);
    if (scale != 0) {
      if (scale < kSetupMinScale || scale > kSetupMaxScale) {
        return std::unexpected(Error{"SETUP iScale is outside 10-400%"});
      }
      setup.scale = scale;
      setup.scale_set = true;
    }
  }

  const double header = ReadDouble(rec.data, kSetupHeaderMarginOffset);
  const double footer = ReadDouble(rec.data, kSetupFooterMarginOffset);
  if (!std::isfinite(header) || !std::isfinite(footer) || header < 0.0 ||
      footer < 0.0 || header >= kMarginMaxInches ||
      footer >= kMarginMaxInches) {
    return std::unexpected(Error{"SETUP margin is out of range"});
  }
  props.page_setup = setup;
  props.margins.header = header;
  props.margins.header_set = true;
  props.margins.footer = footer;
  props.margins.footer_set = true;
  return {};
}

// Header ([MS-XLS] §2.4.136) / Footer ([MS-XLS] §2.4.124): an optional
// XLUnicodeString, so a zero-length record is a valid empty string.
std::expected<std::string, Error> ParseHeaderFooter(const Record& rec,
                                                    const char* name) {
  if (rec.data.empty()) {
    return std::string{};
  }
  if (rec.data.size() < kHeaderFooterCharsOffset) {
    return std::unexpected(Error{std::string(name) + " record too short"});
  }
  const uint16_t cch = base::U16(rec.data, kHeaderFooterCchOffset);
  const bool high_byte =
      (rec.data[kHeaderFooterFlagsOffset] & kLabelHighByteFlag) != 0;
  const size_t char_bytes =
      high_byte ? static_cast<size_t>(cch) * 2 : static_cast<size_t>(cch);
  if (rec.data.size() - kHeaderFooterCharsOffset < char_bytes) {
    return std::unexpected(
        Error{std::string(name) + " characters out of bounds"});
  }
  const Bytes chars = rec.data.subspan(kHeaderFooterCharsOffset, char_bytes);
  return high_byte ? detail::Utf16BytesToUtf8(chars)
                   : detail::Latin1ToUtf8(chars);
}

// One margin record: a single Xnum in inches, within Excel's 0..49 range.
std::expected<double, Error> ParseMargin(const Record& rec, const char* name) {
  if (rec.data.size() < kMarginSize) {
    return std::unexpected(Error{std::string(name) + " record too short"});
  }
  const double value = ReadDouble(rec.data, 0);
  if (!std::isfinite(value) || value < 0.0 || value >= kMarginMaxInches) {
    return std::unexpected(Error{std::string(name) + " value is out of range"});
  }
  return value;
}

// VerticalPageBreaks/HorizontalPageBreaks ([MS-XLS] §2.4.343, §2.4.142).
// `vertical` selects the cbrk limit and the error names; the Break layout
// (id, min, max) is identical for both.
std::expected<std::vector<model::PageBreak>, Error> ParsePageBreaks(
    const Record& rec, bool vertical) {
  const char* name = vertical ? "VERTICALPAGEBREAKS" : "HORIZONTALPAGEBREAKS";
  if (rec.data.size() < kPageBreaksHeaderSize) {
    return std::unexpected(Error{std::string(name) + " record too short"});
  }
  const uint16_t count = base::U16(rec.data, 0);
  const uint16_t limit = vertical ? kVerticalBreaksMax : kHorizontalBreaksMax;
  if (count > limit) {
    return std::unexpected(
        Error{std::string(name) + " break count exceeds the limit"});
  }
  if (rec.data.size() - kPageBreaksHeaderSize <
      static_cast<size_t>(count) * kBreakSize) {
    return std::unexpected(
        Error{std::string(name) + " break array is truncated"});
  }
  std::vector<model::PageBreak> breaks;
  breaks.reserve(count);
  for (size_t i = 0; i < count; ++i) {
    const size_t at = kPageBreaksHeaderSize + i * kBreakSize;
    model::PageBreak brk;
    brk.id = base::U16(rec.data, at + kBreakIdOffset);
    brk.min = base::U16(rec.data, at + kBreakMinOffset);
    brk.max = base::U16(rec.data, at + kBreakMaxOffset);
    if (brk.max <= brk.min) {
      return std::unexpected(
          Error{std::string(name) + " break range is inverted"});
    }
    breaks.push_back(brk);
  }
  return breaks;
}

// Index ([MS-XLS] §2.4.144): presence and structural validation only. The
// rgibRw file pointers are not used for addressing; only their count is kept.
std::expected<model::SheetIndex, Error> ParseIndex(const Record& rec) {
  if (rec.data.size() < kIndexHeaderSize) {
    return std::unexpected(Error{"INDEX record too short"});
  }
  if ((rec.data.size() - kIndexHeaderSize) % kIndexPointerSize != 0) {
    return std::unexpected(Error{"INDEX rgibRw array is truncated"});
  }
  model::SheetIndex index;
  index.row_first = base::U32(rec.data, kIndexRowFirstOffset);
  index.row_last = base::U32(rec.data, kIndexRowLastOffset);
  index.dbcell_count = static_cast<uint32_t>(
      (rec.data.size() - kIndexHeaderSize) / kIndexPointerSize);
  if (index.row_last != kIndexEmptyRow && index.row_last <= index.row_first) {
    return std::unexpected(Error{"INDEX rwMac is not greater than rwMic"});
  }
  return index;
}

std::expected<void, Error> AppendCells(
    const Record& rec, std::vector<model::Cell>& cells,
    FormulaState& formula_state, const std::vector<ArrayDefinition>& arrays,
    WarningLog& warnings) {
  switch (rec.id) {
    case kRecLabelSst: {
      auto cell = ParseLabelSst(rec);
      if (!cell) {
        return std::unexpected(
            ErrorAt(std::move(cell.error().message), rec.offset));
      }
      cells.push_back(std::move(*cell));
      return {};
    }
    case kRecLabel: {
      auto cell = ParseLabel(rec);
      if (!cell) {
        return std::unexpected(
            ErrorAt(std::move(cell.error().message), rec.offset));
      }
      cells.push_back(std::move(*cell));
      return {};
    }
    case kRecBlank: {
      auto cell = ParseBlank(rec);
      if (!cell) {
        return std::unexpected(
            ErrorAt(std::move(cell.error().message), rec.offset));
      }
      cells.push_back(std::move(*cell));
      return {};
    }
    case kRecNumber: {
      auto cell = ParseNumber(rec);
      if (!cell) {
        return std::unexpected(
            ErrorAt(std::move(cell.error().message), rec.offset));
      }
      DegradeNonFiniteNumber(&*cell, "NUMBER", warnings);
      cells.push_back(std::move(*cell));
      return {};
    }
    case kRecRk: {
      auto cell = ParseRk(rec);
      if (!cell) {
        return std::unexpected(
            ErrorAt(std::move(cell.error().message), rec.offset));
      }
      DegradeNonFiniteNumber(&*cell, "RK", warnings);
      cells.push_back(std::move(*cell));
      return {};
    }
    case kRecMulRk: {
      auto batch = ParseMulRk(rec);
      if (!batch) {
        return std::unexpected(
            ErrorAt(std::move(batch.error().message), rec.offset));
      }
      for (model::Cell& cell : *batch) {
        DegradeNonFiniteNumber(&cell, "MULRK", warnings);
      }
      cells.insert(cells.end(), std::make_move_iterator(batch->begin()),
                   std::make_move_iterator(batch->end()));
      return {};
    }
    case kRecMulBlank: {
      auto batch = ParseMulBlank(rec);
      if (!batch) {
        return std::unexpected(
            ErrorAt(std::move(batch.error().message), rec.offset));
      }
      cells.insert(cells.end(), std::make_move_iterator(batch->begin()),
                   std::make_move_iterator(batch->end()));
      return {};
    }
    case kRecBoolErr: {
      auto cell = ParseBoolErr(rec);
      if (!cell) {
        return std::unexpected(
            ErrorAt(std::move(cell.error().message), rec.offset));
      }
      cells.push_back(std::move(*cell));
      return {};
    }
    case kRecFormula: {
      auto cell = ParseFormulaCell(rec, formula_state, arrays, warnings);
      if (!cell) {
        return std::unexpected(
            ErrorAt(std::move(cell.error().message), rec.offset));
      }
      // A shared/array member that already found its definition yields a
      // cell; one still waiting stays parked in the formula state.
      if (cell->has_value()) {
        cells.push_back(std::move(**cell));
      }
      return {};
    }
    case kRecString: {
      auto cell = CompleteStringFormula(rec, formula_state, warnings);
      if (!cell) {
        return std::unexpected(
            ErrorAt(std::move(cell.error().message), rec.offset));
      }
      if (cell->has_value()) {
        cells.push_back(std::move(**cell));
      }
      return {};
    }
    case kRecSharedFmla: {
      auto appended =
          AppendSharedFmla(rec, formula_state, arrays, cells, warnings);
      if (!appended) {
        return std::unexpected(
            ErrorAt(std::move(appended.error().message), rec.offset));
      }
      return {};
    }
    default:
      return {};
  }
}

// Appends one worksheet-substream record: geometry records (including merge
// ranges) keep record order, cell records decode through AppendCells, ARRAY
// records fill the substream's array table, and unmapped records contribute
// nothing. Formula state (the parked FORMULA awaiting its completing record)
// rides across calls.
std::expected<void, Error> AppendSheetRecord(
    const Record& rec, SheetData& sheet, FormulaState& formula_state,
    std::vector<ArrayDefinition>& arrays, WarningLog& warnings) {
  switch (rec.id) {
    case kRecArray: {
      auto array = ParseArray(rec);
      if (!array) {
        return std::unexpected(
            ErrorAt(std::move(array.error().message), rec.offset));
      }
      if (!array->has_value()) {
        warnings.Add(
            "ARRAY definition could not be rendered; ignored the array "
            "formula");
        return {};
      }
      // Parked members may be covered by this ARRAY; register it before the
      // retry so the new definition participates.
      arrays.push_back(std::move(**array));
      ResolvePendingMembers(formula_state, arrays, sheet.cells, warnings);
      return {};
    }
    case kRecColInfo: {
      auto column = ParseColInfo(rec);
      if (!column) {
        return std::unexpected(
            ErrorAt(std::move(column.error().message), rec.offset));
      }
      if (!column->has_value()) {
        const uint16_t first = base::U16(rec.data, kColInfoFirstOffset);
        const uint16_t last = base::U16(rec.data, kColInfoLastOffset);
        warnings.Add("COLINFO range " + std::to_string(first) + ".." +
                     std::to_string(last) +
                     " is outside the BIFF8 grid; ignored the record");
        return {};
      }
      sheet.columns.push_back(**column);
      return {};
    }
    case kRecRow: {
      auto row = ParseRow(rec);
      if (!row) {
        return std::unexpected(
            ErrorAt(std::move(row.error().message), rec.offset));
      }
      sheet.rows.push_back(*row);
      return {};
    }
    case kRecDefColWidth: {
      if (sheet.default_col_width.has_value()) {
        return std::unexpected(Error{"duplicate DEFCOLWIDTH record"});
      }
      auto width = ParseDefColWidth(rec);
      if (!width) {
        return std::unexpected(
            ErrorAt(std::move(width.error().message), rec.offset));
      }
      sheet.default_col_width = *width;
      return {};
    }
    case kRecMergeCells: {
      auto ranges = ParseMergeCells(rec);
      if (!ranges) {
        return std::unexpected(
            ErrorAt(std::move(ranges.error().message), rec.offset));
      }
      sheet.merges.insert(sheet.merges.end(),
                          std::make_move_iterator(ranges->begin()),
                          std::make_move_iterator(ranges->end()));
      return {};
    }
    case kRecDefaultRowHeight: {
      if (sheet.default_row_height.has_value()) {
        return std::unexpected(Error{"duplicate DEFAULTROWHEIGHT record"});
      }
      auto height = ParseDefaultRowHeight(rec);
      if (!height) {
        return std::unexpected(
            ErrorAt(std::move(height.error().message), rec.offset));
      }
      sheet.default_row_height = *height;
      return {};
    }
    case kRecIndex: {
      auto index = ParseIndex(rec);
      if (!index) {
        return std::unexpected(
            ErrorAt(std::move(index.error().message), rec.offset));
      }
      sheet.props.index = *index;
      return {};
    }
    case kRecWindow2: {
      auto parsed = ParseWindow2(rec, sheet.props);
      if (!parsed) {
        return std::unexpected(
            ErrorAt(std::move(parsed.error().message), rec.offset));
      }
      return {};
    }
    case kRecPane: {
      auto pane = ParsePane(rec);
      if (!pane) {
        return std::unexpected(
            ErrorAt(std::move(pane.error().message), rec.offset));
      }
      sheet.props.freeze_panes = *pane;
      return {};
    }
    case kRecScl: {
      auto zoom = ParseScl(rec);
      if (!zoom) {
        return std::unexpected(
            ErrorAt(std::move(zoom.error().message), rec.offset));
      }
      sheet.props.zoom = *zoom;
      return {};
    }
    case kRecSetup: {
      auto parsed = ParseSetup(rec, sheet.props);
      if (!parsed) {
        return std::unexpected(
            ErrorAt(std::move(parsed.error().message), rec.offset));
      }
      return {};
    }
    case kRecHeader: {
      auto text = ParseHeaderFooter(rec, "HEADER");
      if (!text) {
        return std::unexpected(
            ErrorAt(std::move(text.error().message), rec.offset));
      }
      sheet.props.header_footer.header = std::move(*text);
      sheet.props.header_footer.header_set = true;
      return {};
    }
    case kRecFooter: {
      auto text = ParseHeaderFooter(rec, "FOOTER");
      if (!text) {
        return std::unexpected(
            ErrorAt(std::move(text.error().message), rec.offset));
      }
      sheet.props.header_footer.footer = std::move(*text);
      sheet.props.header_footer.footer_set = true;
      return {};
    }
    case kRecLeftMargin: {
      auto value = ParseMargin(rec, "LEFTMARGIN");
      if (!value) {
        return std::unexpected(
            ErrorAt(std::move(value.error().message), rec.offset));
      }
      sheet.props.margins.left = *value;
      sheet.props.margins.left_set = true;
      return {};
    }
    case kRecRightMargin: {
      auto value = ParseMargin(rec, "RIGHTMARGIN");
      if (!value) {
        return std::unexpected(
            ErrorAt(std::move(value.error().message), rec.offset));
      }
      sheet.props.margins.right = *value;
      sheet.props.margins.right_set = true;
      return {};
    }
    case kRecTopMargin: {
      auto value = ParseMargin(rec, "TOPMARGIN");
      if (!value) {
        return std::unexpected(
            ErrorAt(std::move(value.error().message), rec.offset));
      }
      sheet.props.margins.top = *value;
      sheet.props.margins.top_set = true;
      return {};
    }
    case kRecBottomMargin: {
      auto value = ParseMargin(rec, "BOTTOMMARGIN");
      if (!value) {
        return std::unexpected(
            ErrorAt(std::move(value.error().message), rec.offset));
      }
      sheet.props.margins.bottom = *value;
      sheet.props.margins.bottom_set = true;
      return {};
    }
    case kRecVerticalPageBreaks: {
      auto breaks = ParsePageBreaks(rec, true);
      if (!breaks) {
        return std::unexpected(
            ErrorAt(std::move(breaks.error().message), rec.offset));
      }
      sheet.props.col_breaks = std::move(*breaks);
      return {};
    }
    case kRecHorizontalPageBreaks: {
      auto breaks = ParsePageBreaks(rec, false);
      if (!breaks) {
        return std::unexpected(
            ErrorAt(std::move(breaks.error().message), rec.offset));
      }
      sheet.props.row_breaks = std::move(*breaks);
      return {};
    }
    case kRecGuts:
      // Outline gutter sizes have no SpreadsheetML counterpart; registered
      // as skipped in docs/KNOWN-SIMPLIFICATIONS.md.
      return {};
    default:
      return AppendCells(rec, sheet.cells, formula_state, arrays, warnings);
  }
}

}  // namespace

std::expected<SheetData, Error> ParseSheet(Bytes stream, uint32_t offset) {
  if (offset > stream.size() || stream.size() - offset < kRecordHeaderSize) {
    return std::unexpected(Error{"sheet substream offset is out of bounds"});
  }
  RecordStream records(stream.subspan(offset), offset);
  auto first = records.Next();
  if (!first) {
    return std::unexpected(std::move(first.error()));
  }
  if (!first->has_value()) {
    return std::unexpected(Error{"sheet substream is empty"});
  }
  if ((*first)->id != kRecBof) {
    return std::unexpected(Error{"sheet substream does not start with BOF"});
  }
  const Bytes bof = (*first)->data;
  if (bof.size() < kBofFieldSize) {
    return std::unexpected(Error{"sheet BOF record too short"});
  }
  if (base::U16(bof, 0) != kBofVersBiff8) {
    return std::unexpected(Error{"sheet BOF vers is not BIFF8 (0x0600)"});
  }
  if (base::U16(bof, 2) != kBofDtWorksheet) {
    return std::unexpected(Error{"sheet BOF dt is not a worksheet (0x0010)"});
  }

  SheetData sheet;
  FormulaState formula_state;
  std::vector<ArrayDefinition> arrays;
  WarningLog warnings;
  int nested = 0;
  for (;;) {
    auto next = records.Next();
    if (!next) {
      return std::unexpected(std::move(next.error()));
    }
    if (!next->has_value()) {
      return std::unexpected(Error{"sheet substream has no EOF"});
    }
    const Record& rec = **next;
    if (rec.id == kRecBof) {
      ++nested;
      continue;
    }
    if (rec.id == kRecEof) {
      if (nested == 0) {
        break;
      }
      --nested;
      continue;
    }
    if (nested > 0) {
      continue;
    }
    auto appended =
        AppendSheetRecord(rec, sheet, formula_state, arrays, warnings);
    if (!appended) {
      return std::unexpected(
          ErrorAt(std::move(appended.error().message), rec.offset));
    }
  }
  // Members whose definition never arrived (missing SHRFMLA, or a ptgExp
  // that points outside this sheet) still produce a cell, but only with their
  // cached result: the ptgExp target is the master's address, not this cell's
  // formula, so writing it as <f> would make a recalculation compute the
  // wrong thing. A warning records the degradation.
  ResolvePendingMembers(formula_state, arrays, sheet.cells, warnings);
  for (FormulaCell& member : formula_state.unresolved) {
    warnings.Add("shared formula at " + CellName(member.row, member.col) +
                 " could not be resolved from a definition; kept its cached "
                 "value");
    sheet.cells.push_back(
        MaterializeCachedFormula(std::move(member), &warnings));
  }
  warnings.Finish();
  sheet.warnings = warnings.Take();
  return sheet;
}

}  // namespace xlscraft::xls
