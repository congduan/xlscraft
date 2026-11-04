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

#include "xls/formula.h"

#include <cmath>
#include <cstring>
#include <optional>
#include <string>
#include <utility>

namespace xlscraft::xls {
namespace {

using base::Bytes;

// Ptg first-byte identifiers ([MS-XLS] §2.5.198.25). The table maps every
// first byte to exactly one Ptg structure: binary/unary operators 0x03..0x18
// are single bytes without class variants, while value-class duplicates of
// the operand tokens exist at 0x40..0x7D (e.g. PtgRef 0x24 / 0x44 / 0x64).
// Stripping "class bits" from an operator byte is therefore wrong: 0x23 is
// PtgName, not ptgAdd-with-class.
constexpr uint8_t kPtgExp = 0x01;    // PtgExp (shared formula reference)
constexpr uint8_t kPtgAdd = 0x03;    // 0x04 Sub, 0x05 Mul, 0x06 Div
constexpr uint8_t kPtgPower = 0x07;  // 0x08 Concat, 0x09..0x0E comparisons
constexpr uint8_t kPtgNe = 0x0E;     // last binary operator
constexpr uint8_t kPtgUplus = 0x12;
constexpr uint8_t kPtgUminus = 0x13;
constexpr uint8_t kPtgPercent = 0x14;
constexpr uint8_t kPtgParen = 0x15;
constexpr uint8_t kPtgMissArg = 0x16;
constexpr uint8_t kPtgStr = 0x17;
constexpr uint8_t kPtgAttr =
    0x19;                          // control-token family (second byte selects)
constexpr uint8_t kPtgErr = 0x1C;  // one BErr byte (§2.5.198.2)
constexpr uint8_t kPtgBool = 0x1D;
constexpr uint8_t kPtgInt = 0x1E;
constexpr uint8_t kPtgNum = 0x1F;
constexpr uint8_t kPtgFunc = 0x21;
constexpr uint8_t kPtgFuncVar = 0x22;
constexpr uint8_t kPtgRef = 0x24;      // 0x44 value class, 0x64 array class
constexpr uint8_t kPtgArea = 0x25;     // 0x45 value class, 0x65 array class
constexpr uint8_t kPtgRefErr = 0x2A;   // 0x4A value class, 0x6A array class
constexpr uint8_t kPtgAreaErr = 0x2B;  // 0x4B value class, 0x6B array class
constexpr uint8_t kPtgRefN = 0x2C;     // 0x4C value class, 0x6C array class
constexpr uint8_t kPtgAreaN = 0x2D;    // 0x4D value class, 0x6D array class

// PtgAttr (0x19, [MS-XLS] §2.5.198.25) is a family selected by the second
// byte. Most forms are control tokens that push no value, so the text
// renderer can skip them; PtgAttrSum is the exception because it applies a
// SUM() to the stack top. PtgAttrChoose alone carries a variable-length
// rgOffset array; its count is cOffset + 1 ([MS-XLS] §2.5.198.34).
constexpr uint8_t kPtgAttrSemi = 0x01;
constexpr uint8_t kPtgAttrIf = 0x02;
constexpr uint8_t kPtgAttrChoose = 0x04;
constexpr uint8_t kPtgAttrGoto = 0x08;
constexpr uint8_t kPtgAttrSum = 0x10;
constexpr uint8_t kPtgAttrBaxcel = 0x20;
constexpr uint8_t kPtgAttrBaxcelSemi = 0x21;
constexpr uint8_t kPtgAttrSpace = 0x40;
constexpr uint8_t kPtgAttrSpaceSemi = 0x41;
constexpr uint8_t kPtgAttrChooseFlag = 0x04;

// BErr #REF! ([MS-XLS] §2.5.198.2): ptgRefErr/ptgAreaErr denote references
// whose target was deleted, which Excel renders as #REF!.
constexpr uint8_t kBErrRef = 0x17;

// FormulaValue ([MS-XLS] §2.5.133): the eight cached bytes are a plain Xnum
// (little-endian IEEE double) unless the trailing fExprO word is 0xFFFF, in
// which case spec byte1 (offset 0) selects the tagged kind and spec byte3
// (offset 2) carries the boolean or BErr payload. byte2 and byte4..6 are
// undefined and MUST be ignored. This is independent of the FORMULA grbit
// word, which only carries fShared/fRecursive and friends.
constexpr uint16_t kFormulaValueSpecial = 0xFFFF;
constexpr size_t kFormulaValueTypeOffset = 0;
constexpr size_t kFormulaValuePayloadOffset = 2;
constexpr uint8_t kFormulaValueString = 0x00;
constexpr uint8_t kFormulaValueBoolean = 0x01;
constexpr uint8_t kFormulaValueError = 0x02;
constexpr uint8_t kFormulaValueBlankString = 0x03;

// Class variants share the operand layout of their base token: adding 0x20
// (value class) or 0x40 (array class) to a base in 0x01..0x3D yields the
// variant byte ([MS-XLS] §2.5.198.25 table columns).
constexpr uint8_t kPtgClassMask = 0x60;
constexpr uint8_t kPtgBaseMask = 0x1F;

// Well-known iftab/ifu indexes ([MS-XLS] §3.1.2 function table). Unknown
// indexes render as FN<index> so the formula still emits.
const char* FunctionName(uint16_t ifu) {
  switch (ifu) {
    case 0:
      return "COUNT";
    case 1:
      return "IF";
    case 2:
      return "ISNA";
    case 3:
      return "ISERROR";
    case 4:
      return "SUM";
    case 5:
      return "AVERAGE";
    case 6:
      return "MIN";
    case 7:
      return "MAX";
    case 8:
      return "ROW";
    case 9:
      return "COLUMN";
    case 10:
      return "NA";
    case 11:
      return "NPV";
    case 12:
      return "STDEV";
    case 13:
      return "DOLLAR";
    case 14:
      return "FIXED";
    case 15:
      return "SIN";
    case 16:
      return "COS";
    case 17:
      return "TAN";
    case 18:
      return "ATAN";
    case 19:
      return "PI";
    case 20:
      return "SQRT";
    case 21:
      return "EXP";
    case 22:
      return "LN";
    case 23:
      return "LOG10";
    case 24:
      return "ABS";
    case 25:
      return "INT";
    case 26:
      return "SIGN";
    case 27:
      return "ROUND";
    case 28:
      return "LOOKUP";
    case 29:
      return "INDEX";
    case 30:
      return "LEN";
    case 34:
      return "LOWER";
    case 35:
      return "UPPER";
    case 36:
      return "MID";
    case 37:
      return "OFFSET";
    case 41:
      return "AND";
    case 42:
      return "OR";
    case 46:
      return "VALUE";
    case 53:
      return "MOD";
    case 76:
      return "CONCATENATE";
    case 82:
      return "LOOKUP";
    case 100:
      return "VLOOKUP";
    case 101:
      return "HLOOKUP";
    default:
      return nullptr;
  }
}

struct Reader {
  Bytes data;
  size_t pos = 0;

  bool Has(size_t n) const {
    return pos + n <= data.size();
  }
  bool U8(uint8_t* out) {
    if (!Has(1))
      return false;
    *out = data[pos++];
    return true;
  }
  bool U16(uint16_t* out) {
    if (!Has(2))
      return false;
    *out = static_cast<uint16_t>(data[pos] | (data[pos + 1] << 8));
    pos += 2;
    return true;
  }
  bool F64(double* out) {
    if (!Has(8))
      return false;
    uint64_t bits = 0;
    for (int i = 7; i >= 0; --i) {
      bits = (bits << 8) | data[pos + i];
    }
    pos += 8;
    double value = 0;
    std::memcpy(&value, &bits, sizeof(value));
    *out = value;
    return true;
  }
};

// ColRelU/ColRelNegU ([MS-XLS] §2.5.198.44, §2.5.50): the low 14 bits carry
// the column (a coordinate for RgceLoc, a signed offset when colRelative is
// set for RgceLocRel), bit 14 is fColRel and bit 15 is fRwRel. BIFF8 has only
// 256 columns (A..IV).
constexpr uint16_t kColFieldMask = 0x3FFF;
constexpr uint16_t kColRelativeBit = 0x4000;
constexpr uint16_t kRowRelativeBit = 0x8000;
constexpr uint16_t kMaxBiff8Col = 255;

// RgceLoc ([MS-XLS] §2.5.198.110): the row and column are coordinates even
// when their relativity bits are set.
void DecodeLoc(uint16_t row, uint16_t col_field, RefPart* out) {
  out->row = row;
  out->col = col_field & kColFieldMask;
  out->row_relative = (col_field & kRowRelativeBit) != 0;
  out->col_relative = (col_field & kColRelativeBit) != 0;
}

// Sign-extends a two's-complement 16-bit row offset.
int32_t SignedRowOffset(uint16_t row) {
  const int32_t raw = static_cast<int32_t>(row);
  return raw >= 0x8000 ? raw - 0x10000 : raw;
}

// Sign-extends the 14-bit column offset of a ColRelNegU ([MS-XLS] §2.5.198.44).
int32_t SignedColOffset(uint16_t col) {
  const int32_t raw = static_cast<int32_t>(col & kColFieldMask);
  return raw >= 0x2000 ? raw - 0x4000 : raw;
}

// RgceLocRel ([MS-XLS] §2.5.198.111): a relative half is an offset from the
// cell the formula is evaluated at. Keep the raw signed offset here and let
// RelocateFormula resolve it against the member cell. Decoding against the
// master first would wrap values such as -1 to the opposite edge of the grid
// before the member delta is applied, so a valid member reference could look
// out of range.
void DecodeLocRel(uint16_t row, uint16_t col_field, RefPart* out) {
  out->row_relative = (col_field & kRowRelativeBit) != 0;
  out->col_relative = (col_field & kColRelativeBit) != 0;
  out->row = row;
  out->col = col_field & kColFieldMask;
  out->offset_relative = true;
}

// One reference half ([MS-XLS] §2.5.198.110 RgceLoc): rw (2) then ColRelU (2).
bool ReadRefHalf(Reader* r, RefPart* out) {
  uint16_t row = 0;
  uint16_t col_field = 0;
  if (!r->U16(&row) || !r->U16(&col_field)) {
    return false;
  }
  DecodeLoc(row, col_field, out);
  return true;
}

// One offset-based reference half (RgceLocRel) for ptgRefN.
bool ReadRefHalfRel(Reader* r, RefPart* out) {
  uint16_t row = 0;
  uint16_t col_field = 0;
  if (!r->U16(&row) || !r->U16(&col_field)) {
    return false;
  }
  DecodeLocRel(row, col_field, out);
  return true;
}

// RgceArea ([MS-XLS] §2.5.198.105): rowFirst, rowLast, columnFirst,
// columnLast. Each column is a ColRelU whose bits describe *that* endpoint's
// relativity. Note the rows come first as a pair; this is not four RgceLoc
// halves interleaved.
bool ReadArea(Reader* r, RefPart* first, RefPart* last) {
  uint16_t row_first = 0;
  uint16_t row_last = 0;
  uint16_t col_first = 0;
  uint16_t col_last = 0;
  if (!r->U16(&row_first) || !r->U16(&row_last) || !r->U16(&col_first) ||
      !r->U16(&col_last)) {
    return false;
  }
  DecodeLoc(row_first, col_first, first);
  DecodeLoc(row_last, col_last, last);
  return true;
}

// RgceAreaRel ([MS-XLS] §2.5.198.106) for ptgAreaN; the columns are
// ColRelNegU so relative endpoints are offsets from the evaluated cell.
bool ReadAreaRel(Reader* r, RefPart* first, RefPart* last) {
  uint16_t row_first = 0;
  uint16_t row_last = 0;
  uint16_t col_first = 0;
  uint16_t col_last = 0;
  if (!r->U16(&row_first) || !r->U16(&row_last) || !r->U16(&col_first) ||
      !r->U16(&col_last)) {
    return false;
  }
  DecodeLocRel(row_first, col_first, first);
  DecodeLocRel(row_last, col_last, last);
  return true;
}

// ptgStr carries an XLUnicodeStringNoCch ([MS-XLS] §2.5.244): cch (1 byte),
// flags (1 byte), then the characters. The 8/16-bit switch applies per
// string; HighByte-surrogate text is BIFF5-era and rejected.
bool ReadPtgStr(Reader* r, Bytes rgce, FormulaStr* out) {
  uint8_t cch = 0;
  uint8_t flags = 0;
  if (!r->U8(&cch) || !r->U8(&flags)) {
    return false;
  }
  const bool wide = (flags & 0x01) != 0;
  const size_t bytes = static_cast<size_t>(cch) * (wide ? 2 : 1);
  if (!r->Has(bytes)) {
    return false;
  }
  std::string text(reinterpret_cast<const char*>(rgce.data() + r->pos), bytes);
  r->pos += bytes;
  if (wide) {
    // UTF-16LE → UTF-8, basic multilingual plane. Surrogate pairs are not
    // produced by Excel formula string literals.
    std::string utf8;
    for (size_t i = 0; i + 1 < text.size(); i += 2) {
      const uint16_t cp =
          static_cast<uint16_t>(static_cast<uint8_t>(text[i]) |
                                (static_cast<uint8_t>(text[i + 1]) << 8));
      if (cp < 0x80) {
        utf8 += static_cast<char>(cp);
      } else if (cp < 0x800) {
        utf8 += static_cast<char>(0xC0 | (cp >> 6));
        utf8 += static_cast<char>(0x80 | (cp & 0x3F));
      } else {
        utf8 += static_cast<char>(0xE0 | (cp >> 12));
        utf8 += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        utf8 += static_cast<char>(0x80 | (cp & 0x3F));
      }
    }
    out->text = std::move(utf8);
  } else {
    out->text = std::move(text);
  }
  return true;
}

// Outcome of skipping one PtgAttr control token ([MS-XLS] §2.5.198.25). The
// caller needs to tell a truncated token from one whose value semantics cannot
// be reproduced in A1 text.
enum class AttrSkip {
  kOk,
  kUnsupported,  // PtgAttrSum: meaningful, but not a no-op
  kTruncated,
};

// Skips one PtgAttr control token ([MS-XLS] §2.5.198.25). The second byte
// selects the form; every form is 4 bytes except PtgAttrChoose, which appends
// an rgOffset array of cOffset + 1 2-byte offsets. Unknown selector values are
// rejected so a mis-parse cannot silently consume formula bytes.
//
// PtgAttrSum is *not* a no-op: it wraps the top of the stack in SUM(...)
// (§2.5.198.25). Dropping the wrapper would emit a formula with different
// semantics, so it fails the render and lets the caller keep the cached
// value instead. PtgAttrBaxcel/BaxcelSemi carry no value semantics and stay
// skippable.
AttrSkip SkipPtgAttr(Reader* r) {
  uint8_t grbit = 0;
  uint16_t data = 0;
  if (!r->U8(&grbit) || !r->U16(&data)) {
    return AttrSkip::kTruncated;
  }
  switch (grbit) {
    case kPtgAttrSemi:
    case kPtgAttrIf:
    case kPtgAttrGoto:
    case kPtgAttrBaxcel:
    case kPtgAttrBaxcelSemi:
    case kPtgAttrSpace:
    case kPtgAttrSpaceSemi:
      return AttrSkip::kOk;
    case kPtgAttrSum:
      return AttrSkip::kUnsupported;
    case kPtgAttrChoose: {
      const size_t offsets = static_cast<size_t>(data) + 1;
      if (offsets > (r->data.size() - r->pos) / 2) {
        return AttrSkip::kTruncated;
      }
      r->pos += offsets * 2;
      return AttrSkip::kOk;
    }
    default:
      return AttrSkip::kTruncated;
  }
}

}  // namespace

std::expected<FormulaNode, FormulaError> ParseRpnTokens(
    Bytes rgce, std::optional<FormulaBaseCell> base_cell) {
  Reader r{rgce, 0};
  std::vector<FormulaNode> stack;

  auto pop = [&stack](FormulaNode* out) -> bool {
    if (stack.empty())
      return false;
    *out = std::move(stack.back());
    stack.pop_back();
    return true;
  };
  auto push_node = [&stack](FormulaNode node) {
    stack.push_back(std::move(node));
  };
  auto fail = [](std::string msg) -> std::expected<FormulaNode, FormulaError> {
    return std::unexpected(FormulaError{std::move(msg)});
  };
  auto take = [&](size_t n) -> std::optional<std::vector<FormulaNode>> {
    if (stack.size() < n)
      return std::nullopt;
    std::vector<FormulaNode> taken(std::make_move_iterator(stack.end() - n),
                                   std::make_move_iterator(stack.end()));
    stack.resize(stack.size() - n);
    return taken;
  };

  while (r.pos < rgce.size()) {
    const uint8_t code = rgce[r.pos++];

    // --- Scalar value tokens ---
    if (code == kPtgInt) {
      uint16_t v = 0;
      if (!r.U16(&v))
        return fail("ptgInt truncated");
      FormulaInt t;
      t.value = static_cast<int16_t>(v);
      push_node(FormulaNode{t, {}});
      continue;
    }
    if (code == kPtgNum) {
      double v = 0;
      if (!r.F64(&v))
        return fail("ptgNum truncated");
      FormulaNum t;
      t.value = v;
      push_node(FormulaNode{t, {}});
      continue;
    }
    if (code == kPtgStr) {
      FormulaStr t;
      if (!ReadPtgStr(&r, rgce, &t))
        return fail("ptgStr truncated");
      push_node(FormulaNode{std::move(t), {}});
      continue;
    }
    if (code == kPtgBool) {
      uint8_t v = 0;
      if (!r.U8(&v))
        return fail("ptgBool truncated");
      FormulaBool t;
      t.value = v != 0;
      push_node(FormulaNode{t, {}});
      continue;
    }
    if (code == kPtgErr) {
      uint8_t v = 0;
      if (!r.U8(&v))
        return fail("ptgErr truncated");
      FormulaErr t;
      t.code = v;
      push_node(FormulaNode{t, {}});
      continue;
    }
    if (code == kPtgMissArg) {
      push_node(FormulaNode{FormulaMissing{}, {}});
      continue;
    }
    // PtgAttr: a control token that pushes no value. Skipping it keeps the
    // surrounding expression renderable; PtgAttrChoose carries its jump table
    // in the rgce and SkipPtgAttr consumes it. PtgAttrSum changes the value
    // (SUM wrapper), so it degrades instead of being skipped silently.
    if (code == kPtgAttr) {
      switch (SkipPtgAttr(&r)) {
        case AttrSkip::kOk:
          continue;
        case AttrSkip::kUnsupported:
          return fail(
              "ptgAttrSum requires a SUM() wrapper that the text renderer "
              "does not reconstruct");
        case AttrSkip::kTruncated:
          return fail("ptgAttr truncated");
      }
    }

    // --- Reference tokens (base + optional class bits) ---
    const uint8_t base = code & kPtgBaseMask;
    const bool is_ref = base == (kPtgRef & kPtgBaseMask);       // 0x04
    const bool is_area = base == (kPtgArea & kPtgBaseMask);     // 0x05
    const bool is_ref_n = base == (kPtgRefN & kPtgBaseMask);    // 0x0C
    const bool is_area_n = base == (kPtgAreaN & kPtgBaseMask);  // 0x0D
    const bool class_variant = (code & kPtgClassMask) != 0;
    if ((is_ref || is_area || is_ref_n || is_area_n) &&
        (class_variant || code == kPtgRef || code == kPtgArea ||
         code == kPtgRefN || code == kPtgAreaN)) {
      // A relative RgceLocRel column is a signed offset, not a grid coordinate,
      // so only coordinate halves are bounded here.
      auto col_in_grid = [](const RefPart& part) {
        return (part.offset_relative && part.col_relative) ||
               part.col <= kMaxBiff8Col;
      };
      if (is_ref || is_ref_n) {
        RefPart part;
        const bool ok = is_ref_n
                            ? (base_cell ? ReadRefHalfRel(&r, &part) : false)
                            : ReadRefHalf(&r, &part);
        if (!ok) {
          return fail(is_ref_n ? "ptgRefN needs a base cell or is truncated"
                               : "ptgRef truncated");
        }
        if (!col_in_grid(part)) {
          return fail("ptgRef column is outside the BIFF8 grid");
        }
        FormulaRef t;
        t.cell = part;
        push_node(FormulaNode{t, {}});
      } else {
        RefPart first;
        RefPart last;
        const bool ok =
            is_area_n ? (base_cell ? ReadAreaRel(&r, &first, &last) : false)
                      : ReadArea(&r, &first, &last);
        if (!ok) {
          return fail(is_area_n ? "ptgAreaN needs a base cell or is truncated"
                                : "ptgArea truncated");
        }
        if (!col_in_grid(first) || !col_in_grid(last)) {
          return fail("ptgArea column is outside the BIFF8 grid");
        }
        FormulaArea t;
        t.first = first;
        t.last = last;
        push_node(FormulaNode{t, {}});
      }
      continue;
    }

    // --- Deleted references (ptgRefErr / ptgAreaErr) ---
    // Both carry undefined reserved fields and no address. Excel renders them
    // as #REF!, which is unambiguous and keeps the formula text valid. The
    // payload widths differ: RefErrPtg is 4 reserved bytes (record size 5),
    // AreaErrPtg is 8 (record size 9) — [MS-XLS] §2.5.198.29 and Apache POI
    // AreaErrPtg.getSize().
    const bool is_ref_err = code == kPtgRefErr || code == (kPtgRefErr | 0x20) ||
                            code == (kPtgRefErr | 0x40);
    const bool is_area_err = code == kPtgAreaErr ||
                             code == (kPtgAreaErr | 0x20) ||
                             code == (kPtgAreaErr | 0x40);
    if (is_ref_err || is_area_err) {
      const size_t payload_size = is_area_err ? 8 : 4;
      if (!r.Has(payload_size)) {
        return fail(is_area_err ? "ptgAreaErr truncated"
                                : "ptgRefErr truncated");
      }
      r.pos += payload_size;
      FormulaErr t;
      t.code = kBErrRef;
      push_node(FormulaNode{t, {}});
      continue;
    }

    // --- Shared-formula reference (ptgExp) ---
    // The PtgExp identifier is 0x01 (7-bit ptg field, reserved high bit zero)
    // and its row/column are plain coordinates ([MS-XLS] §2.5.198.58). 0x41
    // is not a variant: it is PtgFunc with the value-class bit set, which the
    // function branch below handles.
    if (code == kPtgExp) {
      RefPart part;
      if (!ReadRefHalf(&r, &part))
        return fail("ptgExp truncated");
      FormulaExp t;
      t.cell = part;
      push_node(FormulaNode{t, {}});
      continue;
    }

    // --- Function tokens ---
    if (code == kPtgFunc || code == kPtgFunc + 0x20 ||
        code == kPtgFunc + 0x40) {
      uint16_t ifu = 0;
      if (!r.U16(&ifu))
        return fail("ptgFunc truncated");
      FormulaFunc f;
      f.ifu_index = ifu;
      const char* name = FunctionName(ifu);
      f.name = name != nullptr ? name : "FN" + std::to_string(ifu);
      // ptgFunc always takes exactly one argument from the stack ([MS-XLS]
      // §2.5.198.113); variable-argument functions use ptgFuncVar.
      f.arity = 1;
      f.variable_arity = false;
      auto args = take(f.arity);
      if (!args)
        return fail("ptgFunc missing operands");
      FormulaNode node{f, {}};
      node.operands = std::move(*args);
      push_node(std::move(node));
      continue;
    }
    if (code == kPtgFuncVar || code == kPtgFuncVar + 0x20 ||
        code == kPtgFuncVar + 0x40) {
      uint8_t cparams = 0;
      uint16_t ifu = 0;
      if (!r.U8(&cparams) || !r.U16(&ifu)) {
        return fail("ptgFuncVar truncated");
      }
      FormulaFunc f;
      f.ifu_index = ifu;
      const char* name = FunctionName(ifu);
      f.name = name != nullptr ? name : "FN" + std::to_string(ifu);
      f.arity = cparams & 0x7F;
      f.variable_arity = (cparams & 0x80) != 0;
      auto args = take(f.arity);
      if (!args)
        return fail("ptgFuncVar missing operands");
      FormulaNode node{f, {}};
      node.operands = std::move(*args);
      push_node(std::move(node));
      continue;
    }

    // --- Binary operators: bare single bytes 0x03..0x0E ---
    if (code >= kPtgAdd && code <= kPtgNe) {
      FormulaNode rhs;
      FormulaNode lhs;
      if (!pop(&rhs) || !pop(&lhs)) {
        return fail("binary operator missing operand");
      }
      FormulaBinaryOp op;
      op.opcode = code;
      FormulaNode node{op, {}};
      node.operands.push_back(std::move(lhs));
      node.operands.push_back(std::move(rhs));
      push_node(std::move(node));
      continue;
    }
    // --- Unary operators: bare single bytes 0x12/0x13/0x14, then ptgParen ---
    if (code == kPtgUplus || code == kPtgUminus || code == kPtgPercent) {
      FormulaNode operand;
      if (!pop(&operand))
        return fail("unary operator missing operand");
      FormulaUnaryOp op;
      op.opcode = code;
      FormulaNode node{op, {}};
      node.operands.push_back(std::move(operand));
      push_node(std::move(node));
      continue;
    }
    if (code == kPtgParen) {
      FormulaNode operand;
      if (!pop(&operand))
        return fail("ptgParen without operand");
      FormulaNode node{FormulaParen{}, {}};
      node.operands.push_back(std::move(operand));
      push_node(std::move(node));
      continue;
    }

    return fail("unsupported ptg opcode " + std::to_string(code));
  }

  if (stack.size() != 1) {
    return std::unexpected(
        FormulaError{"expression did not reduce to one value"});
  }
  return std::move(stack.front());
}

std::expected<FormulaCell, FormulaError> ParseFormula(
    Bytes data, const std::vector<FormulaCell>& /*shared_definitions*/) {
  Reader r{data, 0};
  FormulaCell cell;
  uint16_t row = 0;
  uint16_t col = 0;
  if (!r.U16(&row) || !r.U16(&col)) {
    return std::unexpected(FormulaError{"FORMULA header truncated"});
  }
  cell.row = row;
  cell.col = col;
  if (!r.U16(&cell.xf_index)) {
    return std::unexpected(FormulaError{"FORMULA ixfe truncated"});
  }
  // The cached result is a FormulaValue ([MS-XLS] §2.5.133), decoded from its
  // own bytes — not from the grbit word. Decode it before rgce so a truncated
  // formula still carries its cached value.
  if (!r.Has(8)) {
    return std::unexpected(FormulaError{"FORMULA cached value truncated"});
  }
  const uint8_t* cached_raw = r.data.data() + r.pos;
  r.pos += 8;
  const uint16_t f_expr_o = static_cast<uint16_t>(
      cached_raw[6] | (static_cast<uint16_t>(cached_raw[7]) << 8));
  if (f_expr_o != kFormulaValueSpecial) {
    uint64_t bits = 0;
    for (int i = 7; i >= 0; --i) {
      bits = (bits << 8) | cached_raw[i];
    }
    cell.result_kind = FormulaCell::ResultKind::kNumber;
    std::memcpy(&cell.number_value, &bits, sizeof(cell.number_value));
  } else {
    switch (cached_raw[kFormulaValueTypeOffset]) {
      case kFormulaValueString:
        cell.result_kind = FormulaCell::ResultKind::kString;  // STRING follows
        break;
      case kFormulaValueBoolean:
        cell.result_kind = FormulaCell::ResultKind::kBool;
        cell.bool_value = cached_raw[kFormulaValuePayloadOffset] != 0;
        break;
      case kFormulaValueError:
        cell.result_kind = FormulaCell::ResultKind::kError;
        cell.error_code = cached_raw[kFormulaValuePayloadOffset];
        break;
      case kFormulaValueBlankString:
        // No STRING record follows a blank string: the formula has a cached
        // empty result and only <f> is written.
        cell.result_kind = FormulaCell::ResultKind::kEmpty;
        break;
      default:
        cell.result_kind = FormulaCell::ResultKind::kEmpty;
        break;
    }
  }

  uint16_t grbit = 0;
  if (!r.U16(&grbit)) {
    return std::unexpected(FormulaError{"FORMULA grbit truncated"});
  }
  static_cast<void>(grbit);  // flags only (fShared/fRecursive); no cache type
  if (!r.Has(4)) {  // chn, ignored ([MS-XLS] §2.5.155: application cache)
    return std::unexpected(FormulaError{"FORMULA chn truncated"});
  }
  r.pos += 4;

  uint16_t cce = 0;
  if (!r.U16(&cce)) {
    // A FORMULA whose header is complete enough for the cached value still
    // produces a cell; the missing rgce only costs the formula text.
    cell.expression =
        FormulaNode{FormulaUnsupported{"FORMULA cce truncated"}, {}};
    return cell;
  }
  if (!r.Has(cce)) {
    cell.expression =
        FormulaNode{FormulaUnsupported{"FORMULA rgce truncated"}, {}};
    return cell;
  }

  // An unrecognized token degrades only the formula text. The cached result
  // and cell coordinates are already decoded, so the sheet still keeps the
  // cell instead of rejecting the workbook.
  auto expression = ParseRpnTokens(r.data.subspan(r.pos, cce));
  if (!expression) {
    cell.expression = FormulaNode{
        FormulaUnsupported{std::move(expression.error().message)}, {}};
    return cell;
  }
  cell.expression = std::move(*expression);
  return cell;
}

std::expected<FormulaNode, FormulaError> RelocateFormula(
    const FormulaNode& node, FormulaBaseCell source, FormulaBaseCell target) {
  const int32_t row_delta =
      static_cast<int32_t>(target.row) - static_cast<int32_t>(source.row);
  const int32_t col_delta =
      static_cast<int32_t>(target.col) - static_cast<int32_t>(source.col);

  // Plain relative halves (ptgRef/ptgArea) move by the member delta and must
  // stay on the grid.
  auto shift = [](uint16_t* value, int32_t delta, uint32_t limit,
                  const char* what) -> std::expected<void, FormulaError> {
    const int32_t moved = static_cast<int32_t>(*value) + delta;
    if (moved < 0 || static_cast<uint32_t>(moved) > limit) {
      return std::unexpected(FormulaError{std::string("shared formula ") +
                                          what + " is outside the grid"});
    }
    *value = static_cast<uint16_t>(moved);
    return {};
  };
  // RgceLocRel halves are offsets from the cell being materialized, so they
  // are resolved against `target`, not by shifting the master's result.
  // [MS-XLS] §2.5.198.111 adjusts an out-of-grid result by 0x10000 for rows
  // and 0x100 for columns, which is a wrap: no valid offset can escape.
  auto relocate_part = [&](RefPart* part) -> std::expected<void, FormulaError> {
    if (part->offset_relative) {
      // ColRelNegU ([MS-XLS] §2.5.198.44) is a signed offset limited to
      // -255..255; anything else is corruption, and wrapping it by 0x100
      // would mint a valid-looking reference (for example +256 landing back
      // on the member's own column).
      const int32_t col_offset = SignedColOffset(part->col);
      if (part->col_relative && (col_offset < -255 || col_offset > 255)) {
        return std::unexpected(
            FormulaError{"shared formula column offset is outside -255..255"});
      }
      if (part->row_relative) {
        const int32_t row =
            static_cast<int32_t>(target.row) + SignedRowOffset(part->row);
        part->row = static_cast<uint16_t>(static_cast<uint32_t>(row) & 0xFFFF);
      }
      if (part->col_relative) {
        const int32_t col =
            static_cast<int32_t>(target.col) + SignedColOffset(part->col);
        part->col =
            static_cast<uint16_t>(static_cast<uint32_t>(col) & kMaxBiff8Col);
      }
      part->offset_relative = false;
      return {};
    }
    if (part->row_relative) {
      auto moved = shift(&part->row, row_delta, 0xFFFF, "row");
      if (!moved) {
        return std::unexpected(std::move(moved.error()));
      }
    }
    if (part->col_relative) {
      auto moved = shift(&part->col, col_delta, kMaxBiff8Col, "column");
      if (!moved) {
        return std::unexpected(std::move(moved.error()));
      }
    }
    return {};
  };

  FormulaNode out;
  out.token = node.token;
  if (auto* ref = std::get_if<FormulaRef>(&out.token)) {
    auto moved = relocate_part(&ref->cell);
    if (!moved) {
      return std::unexpected(std::move(moved.error()));
    }
  } else if (auto* area = std::get_if<FormulaArea>(&out.token)) {
    auto first = relocate_part(&area->first);
    if (!first) {
      return std::unexpected(std::move(first.error()));
    }
    auto last = relocate_part(&area->last);
    if (!last) {
      return std::unexpected(std::move(last.error()));
    }
  }
  out.operands.reserve(node.operands.size());
  for (const FormulaNode& operand : node.operands) {
    auto relocated = RelocateFormula(operand, source, target);
    if (!relocated) {
      return std::unexpected(std::move(relocated.error()));
    }
    out.operands.push_back(std::move(*relocated));
  }
  return out;
}

std::expected<std::string, FormulaError> FormulaToText(
    const FormulaNode& node) {
  auto child = [&node](size_t i) -> std::expected<std::string, FormulaError> {
    if (i >= node.operands.size()) {
      return std::unexpected(FormulaError{"operator child out of range"});
    }
    return FormulaToText(node.operands[i]);
  };

  if (const auto* v = std::get_if<FormulaInt>(&node.token)) {
    return std::to_string(v->value);
  }
  if (const auto* n = std::get_if<FormulaNum>(&node.token)) {
    // Integers print bare; fractional values keep std::to_string's six
    // decimals trimmed of trailing zeros. Full shortest-round-trip text is
    // M3 batch 2 (it needs std::format).
    if (std::fmod(n->value, 1.0) == 0.0 && std::fabs(n->value) < 1e15) {
      return std::to_string(static_cast<long long>(n->value));
    }
    std::string text = std::to_string(n->value);
    while (text.size() > 1 && text.back() == '0') {
      text.pop_back();
    }
    if (text.back() == '.') {
      text.pop_back();
    }
    return text;
  }
  if (const auto* s = std::get_if<FormulaStr>(&node.token)) {
    std::string out = "\"";
    for (char c : s->text) {
      if (c == '"')
        out += "\"\"";
      else
        out += c;
    }
    out += "\"";
    return out;
  }
  if (const auto* b = std::get_if<FormulaBool>(&node.token)) {
    return b->value ? "TRUE" : "FALSE";
  }
  if (const auto* e = std::get_if<FormulaErr>(&node.token)) {
    switch (e->code) {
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
      default:
        return "#ERROR!";
    }
  }
  if (std::holds_alternative<FormulaMissing>(node.token)) {
    return std::string("");
  }
  auto ref_text = [](const RefPart& part) {
    std::string out;
    if (!part.col_relative)
      out += "$";
    const uint32_t col = static_cast<uint32_t>(part.col);
    if (col >= 26) {
      out += static_cast<char>('A' + col / 26 - 1);
    }
    out += static_cast<char>('A' + col % 26);
    if (!part.row_relative)
      out += "$";
    out += std::to_string(part.row + 1);
    return out;
  };
  if (const auto* ref = std::get_if<FormulaRef>(&node.token)) {
    return ref_text(ref->cell);
  }
  if (const auto* area = std::get_if<FormulaArea>(&node.token)) {
    return ref_text(area->first) + ":" + ref_text(area->last);
  }
  if (const auto* exp = std::get_if<FormulaExp>(&node.token)) {
    // Shared formula: the master's text is substituted in a later batch; the
    // reference itself is the placeholder.
    return ref_text(exp->cell);
  }
  if (const auto* bin = std::get_if<FormulaBinaryOp>(&node.token)) {
    auto lhs = child(0);
    if (!lhs)
      return lhs;
    auto rhs = child(1);
    if (!rhs)
      return rhs;
    std::string symbol;
    switch (bin->opcode) {
      case 0x03:
        symbol = "+";
        break;
      case 0x04:
        symbol = "-";
        break;
      case 0x05:
        symbol = "*";
        break;
      case 0x06:
        symbol = "/";
        break;
      case 0x07:
        symbol = "^";
        break;
      case 0x08:
        symbol = "&";
        break;
      case 0x09:
        symbol = "<";
        break;
      case 0x0A:
        symbol = "<=";
        break;
      case 0x0B:
        symbol = "=";
        break;
      case 0x0C:
        symbol = ">=";
        break;
      case 0x0D:
        symbol = ">";
        break;
      case 0x0E:
        symbol = "<>";
        break;
      default:
        return std::unexpected(FormulaError{"unknown binary operator"});
    }
    return "(" + *lhs + symbol + *rhs + ")";
  }
  if (const auto* un = std::get_if<FormulaUnaryOp>(&node.token)) {
    auto operand = child(0);
    if (!operand)
      return operand;
    if (un->opcode == kPtgPercent) {
      return "(" + *operand + "%)";
    }
    const char* symbol = un->opcode == kPtgUminus ? "-" : "+";
    return "(" + std::string(symbol) + *operand + ")";
  }
  if (std::holds_alternative<FormulaParen>(node.token)) {
    return child(0);
  }
  if (const auto* func = std::get_if<FormulaFunc>(&node.token)) {
    // Unknown indexes emit the _xlfn.FN<index> placeholder form; known names
    // map 1:1 to SpreadsheetML.
    std::string out = func->name;
    if (func->name.rfind("FN", 0) == 0 && func->name.size() > 2) {
      out = "_xlfn." + func->name;
    }
    out += "(";
    for (size_t i = 0; i < node.operands.size(); ++i) {
      if (i > 0)
        out += ",";
      auto arg = child(i);
      if (!arg)
        return arg;
      out += *arg;
    }
    out += ")";
    return out;
  }
  if (const auto* unsupported = std::get_if<FormulaUnsupported>(&node.token)) {
    return std::unexpected(FormulaError{unsupported->reason});
  }
  return std::unexpected(FormulaError{"unknown formula node"});
}

}  // namespace xlscraft::xls
