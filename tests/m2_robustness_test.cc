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
#include <string>
#include <vector>

#include "tests/xls_test_util.h"
#include "xls/record_codes.h"
#include "xls/sheet_parser.h"
#include "xls/workbook_parser.h"

namespace xlscraft::xls {
namespace {

using test::Bytes;

// Records the worksheet dispatcher decodes. Every one of them rejects an
// empty payload, which is what makes the probe's expectation unambiguous:
// only unknown ids (and the EOF that closes the substream) may succeed.
bool IsDecodedSheetRecord(uint16_t id) {
  switch (id) {
    case kRecLabelSst:
    case kRecLabel:
    case kRecBlank:
    case kRecNumber:
    case kRecRk:
    case kRecMulRk:
    case kRecMulBlank:
    case kRecBoolErr:
    case kRecColInfo:
    case kRecRow:
    case kRecDefColWidth:
    case kRecDefaultRowHeight:
    case kRecMergeCells:
    case kRecFormula:
    case kRecArray:
    case kRecSharedFmla:
    case kRecIndex:
    case kRecWindow2:
    case kRecPane:
    case kRecScl:
    case kRecSetup:
    case kRecLeftMargin:
    case kRecRightMargin:
    case kRecTopMargin:
    case kRecBottomMargin:
    case kRecVerticalPageBreaks:
    case kRecHorizontalPageBreaks:
      return true;
    default:
      return false;
  }
}

// Records the globals dispatcher decodes; every one rejects an empty payload.
bool IsGlobalsRecord(uint16_t id) {
  switch (id) {
    case kRecCodepage:
    case kRecFilePass:
    case kRecBoundSheet:
    case kRecSst:
    case kRecFont:
    case kRecFormat:
    case kRecXf:
    case kRecWindow1:
    case kRecDate1904:
    case kRecLbl:
    case kRecStyle:
    case kRecPalette:
    case kRecFnGroupCount:
      return true;
    default:
      return false;
  }
}

// Every 16-bit record id is fed through the worksheet dispatcher once. An
// unknown id must be skipped cleanly, never crash and never produce a cell;
// a known id must fail through std::expected rather than abort. BOF is
// special: an empty nested BOF consumes the trailing EOF, so the substream
// completes without one and ParseSheet reports that error.
TEST(M2RobustnessTest, EveryRecordIdIsDispatchedInASheet) {
  for (uint32_t value = 0; value <= 0xFFFF; ++value) {
    const auto id = static_cast<uint16_t>(value);
    Bytes substream;
    test::Rec(substream, kRecBof, test::SheetBof());
    test::Rec(substream, id, Bytes{});
    test::Rec(substream, kRecEof, Bytes{});

    auto sheet = ParseSheet(substream, 0);
    if (id == kRecBof) {
      ASSERT_FALSE(sheet.has_value()) << "record id " << id;
      continue;
    }
    if (id == kRecEof) {
      ASSERT_TRUE(sheet.has_value()) << "record id " << id;
      EXPECT_TRUE(sheet->cells.empty()) << "record id " << id;
      continue;
    }
    if (IsDecodedSheetRecord(id)) {
      EXPECT_FALSE(sheet.has_value()) << "record id " << id;
      continue;
    }
    ASSERT_TRUE(sheet.has_value())
        << "record id " << id << ": " << sheet.error().message;
    EXPECT_TRUE(sheet->cells.empty()) << "record id " << id;
  }
}

// The same sweep over the workbook-globals dispatcher. The globals substream
// keeps its own switch, so coverage of one does not imply the other.
TEST(M2RobustnessTest, EveryRecordIdIsDispatchedInTheGlobals) {
  for (uint32_t value = 0; value <= 0xFFFF; ++value) {
    const auto id = static_cast<uint16_t>(value);
    Bytes stream;
    test::Rec(stream, kRecBof, test::Bof());
    test::Rec(stream, id, Bytes{});
    test::Rec(stream, kRecEof, Bytes{});

    auto workbook = ParseGlobals(stream);
    if (id == kRecEof) {
      // This record closes the globals substream before the trailing EOF.
      ASSERT_TRUE(workbook.has_value()) << "record id " << id;
      EXPECT_TRUE(workbook->sheets.empty()) << "record id " << id;
      continue;
    }
    if (IsGlobalsRecord(id)) {
      EXPECT_FALSE(workbook.has_value()) << "record id " << id;
      continue;
    }
    ASSERT_TRUE(workbook.has_value())
        << "record id " << id << ": " << workbook.error().message;
    EXPECT_TRUE(workbook->sheets.empty()) << "record id " << id;
    EXPECT_TRUE(workbook->styles.fonts.empty()) << "record id " << id;
    EXPECT_TRUE(workbook->styles.xfs.empty()) << "record id " << id;
  }
}

// ---- M5: deterministic fuzz -------------------------------------------
//
// A fixed-seed xorshift PRNG applies byte-level mutations to structurally
// valid workbooks; every run must come back through std::expected - never a
// crash, never a hang. The seed fixes the whole byte sequence, so a failure
// is reproducible from the seed and iteration count alone.

// Deterministic 64-bit xorshift64*; the shift triple and the 0x2545F491
// multiplier are the standard recommendation.
class FuzzRandom {
 public:
  explicit FuzzRandom(uint64_t seed) : state_(seed == 0 ? 1 : seed) {}

  uint64_t Next() {
    state_ ^= state_ >> 33;
    state_ ^= state_ << 17;
    state_ ^= state_ >> 29;
    return state_ * 0x2545F4914F6CDD1Dull;
  }

  // A byte position in [0, size), or 0 when the buffer is empty.
  size_t Position(size_t size) {
    return size == 0 ? 0 : static_cast<size_t>(Next() % size);
  }

 private:
  uint64_t state_;
};

// The three mutation operators: bit flip, byte overwrite, truncation. Each
// round applies one of them at a deterministic position.
void Mutate(Bytes& bytes, FuzzRandom& random) {
  if (bytes.empty()) {
    bytes.push_back(static_cast<uint8_t>(random.Next()));
    return;
  }
  const size_t at = random.Position(bytes.size());
  switch (random.Next() % 3) {
    case 0:
      bytes[at] ^= static_cast<uint8_t>(1u << (random.Next() % 8));
      break;
    case 1:
      bytes[at] = static_cast<uint8_t>(random.Next());
      break;
    default:
      bytes.resize(at);
      break;
  }
}

// A FORMULA record with a numeric cached value and a ptgInt "3" expression.
Bytes FuzzFormulaPayload(uint16_t row, uint16_t col) {
  Bytes payload;
  test::Put16(payload, row);
  test::Put16(payload, col);
  test::Put16(payload, 1);                            // ixfe
  test::Put64(payload, 0x4045800000000000ull);        // 42.5
  test::Put16(payload, 0);                            // grbit: flags only
  test::Put32(payload, 0);                            // chn
  test::Put16(payload, 3);                            // rgce size
  payload.insert(payload.end(), {0x1E, 0x03, 0x00});  // ptgInt 3
  return payload;
}

// A structured workbook exercising globals (FONT/FORMAT/XF/WINDOW1), SST and
// a sheet with cells, geometry and a formula: the widest synthetic mutation
// surface in the test suite.
Bytes FuzzSeedWorkbook() {
  const Bytes sst = test::Sst({"alpha", "beta"});
  Bytes globals;
  test::Rec(globals, kRecFont, test::FontPayload("Arial"));
  test::Rec(globals, kRecFormat, test::FormatPayload(5, "0.00"));
  test::Rec(globals, kRecXf, test::XfPayload(0, 5));
  Bytes window1;
  for (int i = 0; i < 9; ++i) {
    test::Put16(window1, i == 4 ? 0x003B : i);
  }
  test::Rec(globals, kRecWindow1, window1);
  const Bytes sheet_body = test::SheetWithRecords({
      {kRecColInfo, test::ColInfoPayload(0, 3, 3000, 1)},
      {kRecDefColWidth, test::DefColWidthPayload(10)},
      {kRecRow, test::RowPayload(0, 240, 1)},
      {kRecLabelSst, test::LabelSst(0, 0, 1, 0)},
      {kRecLabelSst, test::LabelSst(1, 0, 1, 1)},
      {kRecNumber, test::NumberCell(0, 1, 1, 42.5)},
      {kRecRk, test::RkCell(1, 1, 1, test::RkInt(7))},
      {kRecMulRk,
       test::MulRkCell(2, 0, {{1, test::RkInt(1)}, {1, test::RkInt(2)}})},
      {kRecBoolErr, test::BoolCell(3, 0, 1, true)},
      {kRecMergeCells, test::MergeCellsPayload({{4, 5, 0, 1}})},
      {kRecFormula, FuzzFormulaPayload(6, 0)},
  });
  return test::BuildWorkbook({{"Sheet1", 0, sheet_body}}, sst, globals);
}

// Mutation rounds for one seed. Each round restarts from the freshly built
// seed workbook and applies 1..3 chained mutations, so a mid-chain truncation
// never collapses the remaining rounds onto an empty buffer. 300 rounds keep
// the whole sweep (3 entry points x 8 seeds) around a few thousand parse
// attempts - well under a second per entry point while covering every byte of
// the seed many times.
constexpr int kFuzzRounds = 300;
constexpr int kFuzzMaxChain = 3;

// The eight seeds every entry point sweeps. Distinct bit patterns exercise
// different position/modulo sequences over the same structural surface.
constexpr uint64_t kFuzzSeeds[] = {
    1ull, 0xDEADBEEFull, 0x123456789ABCDEFull, 0x00C0FFEEull,
    7ull, 0x5EED5EEDull, 0x0D15EA5Eull,        0x1111111111111111ull,
};

// ParseGlobals survives every mutation: rejection or clean success, never a
// crash. Mutated boundsheet positions rarely land on real substreams, so a
// successful globals parse is still a valid outcome here.
TEST(M5FuzzTest, GlobalsSurvivesDeterministicMutations) {
  for (const uint64_t seed : kFuzzSeeds) {
    FuzzRandom random(seed);
    for (int i = 0; i < kFuzzRounds; ++i) {
      Bytes bytes = FuzzSeedWorkbook();
      const int chain = 1 + static_cast<int>(random.Next() % kFuzzMaxChain);
      for (int m = 0; m < chain; ++m) {
        Mutate(bytes, random);
      }
      auto workbook = ParseGlobals(bytes);
      if (!workbook.has_value()) {
        EXPECT_FALSE(workbook.error().message.empty()) << "seed " << seed;
      }
    }
  }
}

// ParseWorkbook - globals plus every reachable sheet substream - survives
// the same sweep.
TEST(M5FuzzTest, WholeWorkbookSurvivesDeterministicMutations) {
  for (const uint64_t seed : kFuzzSeeds) {
    FuzzRandom random(seed);
    for (int i = 0; i < kFuzzRounds; ++i) {
      Bytes bytes = FuzzSeedWorkbook();
      const int chain = 1 + static_cast<int>(random.Next() % kFuzzMaxChain);
      for (int m = 0; m < chain; ++m) {
        Mutate(bytes, random);
      }
      auto workbook = ParseWorkbook(bytes);
      if (!workbook.has_value()) {
        EXPECT_FALSE(workbook.error().message.empty()) << "seed " << seed;
      }
    }
  }
}

// ParseSheet with the offset argument mutated independently of the stream:
// out-of-range offsets are rejected, in-range ones are bounded by the
// subspan logic itself.
TEST(M5FuzzTest, SheetParserSurvivesMutatedStreamsAndOffsets) {
  for (const uint64_t seed : kFuzzSeeds) {
    FuzzRandom random(seed);
    for (int i = 0; i < kFuzzRounds; ++i) {
      Bytes bytes = FuzzSeedWorkbook();
      const int chain = 1 + static_cast<int>(random.Next() % kFuzzMaxChain);
      for (int m = 0; m < chain; ++m) {
        Mutate(bytes, random);
      }
      const uint32_t offset = static_cast<uint32_t>(
          random.Position(bytes.size() + 8) + (random.Next() % 2 ? 0 : 4));
      auto sheet = ParseSheet(bytes, offset);
      if (!sheet.has_value()) {
        EXPECT_FALSE(sheet.error().message.empty()) << "seed " << seed;
      }
    }
  }
}

// Corruption messages carry the failing record's stream offset, so a hex
// dump of the input can be aligned with the error. Both detection points of
// RecordStream - truncated header and payload out of bounds - annotate, and
// so does the per-record dispatch in ParseGlobals.
TEST(M5FuzzTest, CorruptionErrorsCarryStreamOffset) {
  Bytes stream;
  test::Rec(stream, kRecBof, test::Bof());
  // A payload that declares more data than the stream holds.
  Bytes trailing = {0x12, 0x34};
  Bytes oversized;
  test::Put16(oversized, 0xFFFF);
  oversized.insert(oversized.end(), trailing.begin(), trailing.end());
  stream.insert(stream.end(), oversized.begin(), oversized.end());

  RecordStream records(stream);
  ASSERT_TRUE(records.Next().has_value());  // BOF parses
  auto bad = records.Next();
  ASSERT_FALSE(bad.has_value());
  EXPECT_NE(bad.error().message.find("at offset 20"), std::string::npos)
      << bad.error().message;

  // A header with fewer than 4 bytes left.
  Bytes short_stream = {0x01, 0x02};
  RecordStream short_records(short_stream);
  auto truncated = short_records.Next();
  ASSERT_FALSE(truncated.has_value());
  EXPECT_NE(truncated.error().message.find("at offset 0"), std::string::npos)
      << truncated.error().message;

  // The globals dispatcher stamps rec.offset onto handler errors: a
  // CODEPAGE record that is too short sits right after the BOF at offset 20.
  Bytes globals;
  test::Rec(globals, kRecBof, test::Bof());
  test::Rec(globals, kRecCodepage, Bytes{0x01});
  auto workbook = ParseGlobals(globals);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("at offset 20"), std::string::npos)
      << workbook.error().message;
}

// ParseSheet subspan errors report positions in the whole Workbook stream:
// the offset argument shifts RecordStream's base, and the message reflects
// that, not the position inside the subspan.
TEST(M5FuzzTest, SheetSubstreamErrorsUseWholeStreamOffsets) {
  Bytes stream;
  test::Rec(stream, kRecBof, test::Bof());
  test::Rec(stream, kRecCodepage, test::CodepagePayload(1252));
  test::Rec(stream, kRecEof, Bytes{});
  // Append a sheet substream whose first record after the BOF is corrupt:
  // a DEFCOLWIDTH that declares 2 payload bytes but supplies only 1.
  Bytes sheet_body;
  test::Rec(sheet_body, kRecBof, test::SheetBof());
  sheet_body.insert(sheet_body.end(),
                    {kRecDefColWidth & 0xFF, (kRecDefColWidth >> 8) & 0xFF,
                     0x02, 0x00, 0x0A});
  const size_t sheet_offset = stream.size();
  stream.insert(stream.end(), sheet_body.begin(), sheet_body.end());

  auto sheet = ParseSheet(stream, static_cast<uint32_t>(sheet_offset));
  ASSERT_FALSE(sheet.has_value()) << sheet.error().message;
  // Exactly one stamp: the outer ParseSheet boundary annotates the handler
  // error; no double "at offset" suffix may accumulate.
  const std::string message = sheet.error().message;
  const std::string suffix = "at offset " + std::to_string(sheet_offset + 20);
  EXPECT_EQ(message.rfind(suffix) + suffix.size(), message.size()) << message;
  EXPECT_EQ(message.find("at offset"), message.size() - suffix.size())
      << message;
}

}  // namespace
}  // namespace xlscraft::xls
