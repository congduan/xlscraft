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
#include <expected>
#include <string>
#include <utility>
#include <vector>

#include "model/workbook.h"
#include "tests/xls_test_util.h"
#include "tests/xlsx_test_util.h"
#include "xls/record_codes.h"
#include "xls/workbook_parser.h"
#include "xlsx/writer.h"

namespace xlscraft::xls {
namespace {

using test::BuildWorkbook;
using test::Bytes;
using test::CalcCountPayload;
using test::CalcDeltaPayload;
using test::CalcIterPayload;
using test::CalcModePayload;
using test::CalcPrecisionPayload;
using test::CalcRefModePayload;
using test::GutsPayload;
using test::HeaderFooterPayload;
using test::IndexPayload;
using test::MarginPayload;
using test::NumberCell;
using test::PageBreaksPayload;
using test::PanePayload;
using test::Rec;
using test::SclPayload;
using test::SetupPayload;
using test::SheetWithRecords;
using test::Window2Payload;
using xlsx::test::Part;

// Window2.grbit ([MS-XLS] §2.4.346).
constexpr uint16_t kWinGrid = 0x0002;
constexpr uint16_t kWinRowCol = 0x0004;
constexpr uint16_t kWinFrozen = 0x0008;
constexpr uint16_t kWinFrozenNoSplit = 0x0100;

// Setup.grbit ([MS-XLS] §2.4.257).
constexpr uint16_t kSetupPortrait = 0x0002;
constexpr uint16_t kSetupNoPls = 0x0004;
constexpr uint16_t kSetupNoOrient = 0x0040;

std::expected<model::Workbook, Error> ParseOneSheet(
    std::initializer_list<std::pair<uint16_t, Bytes>> records,
    const Bytes& globals = Bytes{}) {
  return ParseWorkbook(BuildWorkbook({{"S", 0x0000, SheetWithRecords(records)}},
                                     Bytes{}, globals));
}

std::string SheetXml(const model::Workbook& workbook) {
  auto package = xlsx::Write(workbook);
  EXPECT_TRUE(package.has_value()) << package.error().message;
  return package.has_value() ? Part(*package, "xl/worksheets/sheet1.xml")
                             : std::string();
}

std::string WorkbookXml(const model::Workbook& workbook) {
  auto package = xlsx::Write(workbook);
  EXPECT_TRUE(package.has_value()) << package.error().message;
  return package.has_value() ? Part(*package, "xl/workbook.xml")
                             : std::string();
}

model::Workbook EmptySheetWorkbook() {
  model::Workbook workbook;
  model::SheetEntry sheet;
  sheet.name = "S";
  workbook.sheets.push_back(std::move(sheet));
  return workbook;
}

// M4 sheet batch: CalcCount/CalcMode/CalcPrecision/CalcRefMode/CalcDelta/
// CalcIter feed Workbook::calc so the writer can emit <calcPr>.
TEST(M4CalcTest, DecodesCalcSettings) {
  Bytes globals;
  Rec(globals, kRecCalcCount, CalcCountPayload(200));
  Rec(globals, kRecCalcMode, CalcModePayload(0));
  Rec(globals, kRecCalcPrecision, CalcPrecisionPayload(0));
  Rec(globals, kRecCalcRefMode, CalcRefModePayload(0));
  Rec(globals, kRecCalcDelta, CalcDeltaPayload(0.001));
  Rec(globals, kRecCalcIter, CalcIterPayload(1));

  auto workbook = ParseOneSheet({}, globals);
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_TRUE(workbook->calc.has_value());
  const model::CalcSettings& calc = *workbook->calc;
  EXPECT_EQ(calc.mode, 0);
  EXPECT_TRUE(calc.mode_set);
  EXPECT_FALSE(calc.a1_mode);
  EXPECT_TRUE(calc.ref_mode_set);
  EXPECT_FALSE(calc.full_precision);
  EXPECT_TRUE(calc.precision_set);
  EXPECT_TRUE(calc.iterate);
  EXPECT_TRUE(calc.iterate_set);
  EXPECT_EQ(calc.iterations, 200);
  EXPECT_TRUE(calc.iterations_set);
  EXPECT_DOUBLE_EQ(calc.delta, 0.001);
  EXPECT_TRUE(calc.delta_set);
}

TEST(M4CalcTest, RejectsUnknownCalcMode) {
  Bytes globals;
  Rec(globals, kRecCalcMode, CalcModePayload(2));
  auto workbook = ParseOneSheet({}, globals);
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("CALCMODE"), std::string::npos)
      << workbook.error().message;
}

TEST(M4CalcTest, WritesCalcPrFromSettings) {
  model::Workbook workbook = EmptySheetWorkbook();
  model::CalcSettings calc;
  calc.mode = 0;
  calc.mode_set = true;
  calc.a1_mode = false;
  calc.ref_mode_set = true;
  calc.full_precision = false;
  calc.precision_set = true;
  calc.iterate = true;
  calc.iterate_set = true;
  calc.iterations = 200;
  calc.iterations_set = true;
  calc.delta = 0.001;
  calc.delta_set = true;
  workbook.calc = calc;

  const std::string xml = WorkbookXml(workbook);
  EXPECT_NE(xml.find("<calcPr calcMode=\"manual\" refMode=\"R1C1\" "
                     "iterate=\"1\" iterateCount=\"200\" "
                     "iterateDelta=\"0.001\" fullPrecision=\"0\"/>"),
            std::string::npos)
      << xml;
}

TEST(M4CalcTest, OmitsCalcPrWithoutCalcRecords) {
  model::Workbook workbook = EmptySheetWorkbook();
  const std::string xml = WorkbookXml(workbook);
  EXPECT_EQ(xml.find("calcPr"), std::string::npos) << xml;
}

// M4 sheet batch: WINDOW2/Pane/Scl drive <sheetViews>.
TEST(M4SheetViewTest, DecodesWindow2VisibilityFlags) {
  auto workbook = ParseOneSheet(
      {{kRecWindow2, Window2Payload(static_cast<uint16_t>(kWinGrid))}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const model::SheetProps& props = workbook->sheets[0].props;
  EXPECT_TRUE(props.window2_seen);
  EXPECT_TRUE(props.show_gridlines);
  EXPECT_FALSE(props.show_rowcol);
  EXPECT_FALSE(props.frozen);
}

TEST(M4SheetViewTest, WritesSheetViewFlags) {
  auto workbook = ParseOneSheet({{kRecWindow2, Window2Payload(0x0000)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const std::string sheet = SheetXml(*workbook);
  EXPECT_NE(sheet.find("<sheetViews><sheetView workbookViewId=\"0\" "
                       "showGridLines=\"0\" showRowColHeaders=\"0\"/>"
                       "</sheetViews>"),
            std::string::npos)
      << sheet;
}

TEST(M4SheetViewTest, DecodesFrozenPane) {
  // fFrozenNoSplit = 1 is Excel's normal "Freeze Panes": frozen, no split
  // bars ([MS-XLS] §2.4.346).
  const uint16_t grbit = kWinGrid | kWinRowCol | kWinFrozen | kWinFrozenNoSplit;
  auto workbook = ParseOneSheet({{kRecWindow2, Window2Payload(grbit)},
                                 {kRecPane, PanePayload(2, 1, 1, 2, 0)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const model::SheetProps& props = workbook->sheets[0].props;
  EXPECT_TRUE(props.frozen);
  EXPECT_TRUE(props.frozen_no_split);
  ASSERT_TRUE(props.freeze_panes.has_value());
  EXPECT_EQ(props.freeze_panes->x, 2);
  EXPECT_EQ(props.freeze_panes->y, 1);
  EXPECT_EQ(props.freeze_panes->top_row, 1);
  EXPECT_EQ(props.freeze_panes->left_col, 2);

  const std::string sheet = SheetXml(*workbook);
  EXPECT_NE(sheet.find("<pane xSplit=\"2\" ySplit=\"1\" topLeftCell=\"C2\" "
                       "activePane=\"bottomRight\" state=\"frozen\"/>"),
            std::string::npos)
      << sheet;
}

TEST(M4SheetViewTest, DecodesAndWritesSplitPane) {
  auto workbook =
      ParseOneSheet({{kRecWindow2, Window2Payload(kWinGrid | kWinRowCol)},
                     {kRecPane, PanePayload(1200, 600, 3, 4, 2)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_TRUE(workbook->sheets[0].props.freeze_panes.has_value());

  const std::string sheet = SheetXml(*workbook);
  EXPECT_NE(sheet.find("<pane xSplit=\"1200\" ySplit=\"600\" "
                       "topLeftCell=\"E4\" activePane=\"bottomLeft\" "
                       "state=\"split\"/>"),
            std::string::npos)
      << sheet;
}

TEST(M4SheetViewTest, DecodesZoomFromScl) {
  auto workbook = ParseOneSheet({{kRecScl, SclPayload(125, 100)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_TRUE(workbook->sheets[0].props.zoom.has_value());
  EXPECT_EQ(*workbook->sheets[0].props.zoom, 125);

  const std::string sheet = SheetXml(*workbook);
  EXPECT_NE(sheet.find("zoomScale=\"125\""), std::string::npos) << sheet;
}

TEST(M4SheetViewTest, RejectsSclWithZeroDenominator) {
  auto workbook = ParseOneSheet({{kRecScl, SclPayload(100, 0)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("SCL"), std::string::npos)
      << workbook.error().message;
}

TEST(M4SheetViewTest, Window2TooShortIsError) {
  auto workbook = ParseOneSheet({{kRecWindow2, Bytes(10, 0)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("WINDOW2 record too short"),
            std::string::npos)
      << workbook.error().message;
}

TEST(M4SheetViewTest, FrozenNoSplitWithoutFrozenIsError) {
  auto workbook =
      ParseOneSheet({{kRecWindow2, Window2Payload(kWinFrozenNoSplit)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("FROZENNOSPLIT"), std::string::npos)
      << workbook.error().message;
}

TEST(M4SheetViewTest, PaneTooShortIsError) {
  auto workbook = ParseOneSheet({{kRecPane, Bytes(4, 0)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("PANE record too short"),
            std::string::npos)
      << workbook.error().message;
}

// M4 sheet batch: Setup/orientation/paper/scale.
TEST(M4PageSetupTest, DecodesPortraitSetup) {
  auto workbook =
      ParseOneSheet({{kRecSetup, SetupPayload(9, 90, kSetupPortrait)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_TRUE(workbook->sheets[0].props.page_setup.has_value());
  const model::PageSetup& setup = *workbook->sheets[0].props.page_setup;
  EXPECT_EQ(setup.orientation, model::PageSetup::Orientation::kPortrait);
  EXPECT_EQ(setup.paper_size, 9);
  EXPECT_TRUE(setup.paper_size_set);
  EXPECT_EQ(setup.scale, 90);
  EXPECT_TRUE(setup.scale_set);

  const std::string sheet = SheetXml(*workbook);
  EXPECT_NE(sheet.find("<pageSetup paperSize=\"9\" scale=\"90\" "
                       "orientation=\"portrait\"/>"),
            std::string::npos)
      << sheet;
}

TEST(M4PageSetupTest, DecodesLandscapeSetup) {
  auto workbook = ParseOneSheet({{kRecSetup, SetupPayload(1, 100, 0x0000)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_TRUE(workbook->sheets[0].props.page_setup.has_value());
  EXPECT_EQ(workbook->sheets[0].props.page_setup->orientation,
            model::PageSetup::Orientation::kLandscape);
}

TEST(M4PageSetupTest, NoPrinterSettingsLeavesPaperAndScaleUndefined) {
  auto workbook =
      ParseOneSheet({{kRecSetup, SetupPayload(9, 90, kSetupNoPls)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const model::PageSetup& setup = *workbook->sheets[0].props.page_setup;
  EXPECT_FALSE(setup.paper_size_set);
  EXPECT_FALSE(setup.scale_set);
  EXPECT_EQ(setup.orientation, model::PageSetup::Orientation::kDefault);
}

TEST(M4PageSetupTest, NoOrientForcesPortrait) {
  auto workbook =
      ParseOneSheet({{kRecSetup, SetupPayload(9, 100, kSetupNoOrient)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  EXPECT_EQ(workbook->sheets[0].props.page_setup->orientation,
            model::PageSetup::Orientation::kPortrait);
}

TEST(M4PageSetupTest, SetupTooShortIsError) {
  auto workbook = ParseOneSheet({{kRecSetup, Bytes(10, 0)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("SETUP record too short"),
            std::string::npos)
      << workbook.error().message;
}

// M4 sheet batch: Header/Footer.
TEST(M4HeaderFooterTest, DecodesHeaderAndFooter) {
  auto workbook =
      ParseOneSheet({{kRecHeader, HeaderFooterPayload("&Lleft&CPage &P")},
                     {kRecFooter, HeaderFooterPayload("&Rright")}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const model::HeaderFooter& hf = workbook->sheets[0].props.header_footer;
  EXPECT_TRUE(hf.header_set);
  EXPECT_TRUE(hf.footer_set);
  EXPECT_EQ(hf.header, "&Lleft&CPage &P");
  EXPECT_EQ(hf.footer, "&Rright");

  const std::string sheet = SheetXml(*workbook);
  EXPECT_NE(sheet.find("<headerFooter><oddHeader>&amp;Lleft&amp;CPage "
                       "&amp;P</oddHeader><oddFooter>&amp;Rright</oddFooter>"
                       "</headerFooter>"),
            std::string::npos)
      << sheet;
}

TEST(M4HeaderFooterTest, DecodesUtf16Header) {
  auto workbook = ParseOneSheet({{kRecHeader, HeaderFooterPayload(u"页眉")}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  EXPECT_EQ(workbook->sheets[0].props.header_footer.header, "页眉");
}

TEST(M4HeaderFooterTest, HeaderCharactersPastEndIsError) {
  Bytes payload;
  test::Put16(payload, 5);
  payload.push_back(0x00);
  payload.push_back('a');
  auto workbook = ParseOneSheet({{kRecHeader, payload}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("HEADER"), std::string::npos)
      << workbook.error().message;
}

// M4 sheet batch: page margins (four records plus Setup's header/footer).
TEST(M4MarginsTest, DecodesAndWritesPageMargins) {
  auto workbook = ParseOneSheet(
      {{kRecLeftMargin, MarginPayload(0.7)},
       {kRecRightMargin, MarginPayload(0.7)},
       {kRecTopMargin, MarginPayload(0.75)},
       {kRecBottomMargin, MarginPayload(0.75)},
       {kRecSetup, SetupPayload(9, 100, kSetupPortrait, 0.3, 0.3)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const model::PageMargins& margins = workbook->sheets[0].props.margins;
  EXPECT_TRUE(margins.left_set);
  EXPECT_DOUBLE_EQ(margins.left, 0.7);
  EXPECT_DOUBLE_EQ(margins.right, 0.7);
  EXPECT_DOUBLE_EQ(margins.top, 0.75);
  EXPECT_DOUBLE_EQ(margins.bottom, 0.75);
  EXPECT_TRUE(margins.header_set);
  EXPECT_DOUBLE_EQ(margins.header, 0.3);
  EXPECT_TRUE(margins.footer_set);
  EXPECT_DOUBLE_EQ(margins.footer, 0.3);

  const std::string sheet = SheetXml(*workbook);
  EXPECT_NE(sheet.find("<pageMargins left=\"0.7\" right=\"0.7\" "
                       "top=\"0.75\" bottom=\"0.75\" header=\"0.3\" "
                       "footer=\"0.3\"/>"),
            std::string::npos)
      << sheet;
}

TEST(M4MarginsTest, MarginTooShortIsError) {
  auto workbook = ParseOneSheet({{kRecLeftMargin, Bytes(4, 0)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("LEFTMARGIN record too short"),
            std::string::npos)
      << workbook.error().message;
}

// M4 sheet batch: explicit page breaks.
TEST(M4PageBreaksTest, DecodesAndWritesColumnBreaks) {
  auto workbook = ParseOneSheet(
      {{kRecVerticalPageBreaks, PageBreaksPayload({{3, 0, 100}})}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const std::vector<model::PageBreak>& breaks =
      workbook->sheets[0].props.col_breaks;
  ASSERT_EQ(breaks.size(), 1u);
  EXPECT_EQ(breaks[0].id, 3);
  EXPECT_EQ(breaks[0].min, 0);
  EXPECT_EQ(breaks[0].max, 100);

  const std::string sheet = SheetXml(*workbook);
  EXPECT_NE(sheet.find("<colBreaks count=\"1\" manualBreakCount=\"1\">"
                       "<brk id=\"3\" max=\"100\" min=\"0\" man=\"1\"/>"
                       "</colBreaks>"),
            std::string::npos)
      << sheet;
}

TEST(M4PageBreaksTest, DecodesAndWritesRowBreaks) {
  auto workbook = ParseOneSheet(
      {{kRecHorizontalPageBreaks, PageBreaksPayload({{4, 0, 255}})}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  const std::vector<model::PageBreak>& breaks =
      workbook->sheets[0].props.row_breaks;
  ASSERT_EQ(breaks.size(), 1u);
  EXPECT_EQ(breaks[0].id, 4);

  const std::string sheet = SheetXml(*workbook);
  EXPECT_NE(sheet.find("<rowBreaks count=\"1\" manualBreakCount=\"1\">"
                       "<brk id=\"4\" max=\"255\" min=\"0\" man=\"1\"/>"
                       "</rowBreaks>"),
            std::string::npos)
      << sheet;
}

TEST(M4PageBreaksTest, TruncatedBreakArrayIsError) {
  Bytes payload;
  test::Put16(payload, 2);  // declares two breaks
  test::Put16(payload, 1);
  test::Put16(payload, 10);
  test::Put16(payload, 0);
  auto workbook = ParseOneSheet({{kRecHorizontalPageBreaks, payload}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("truncated"), std::string::npos)
      << workbook.error().message;
}

// M4 sheet batch: Index is validated but not used for addressing.
TEST(M4IndexTest, IndexRecordIsValidated) {
  auto workbook =
      ParseOneSheet({{kRecIndex, IndexPayload(3, 7, {0x100, 0x200})}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_TRUE(workbook->sheets[0].props.index.has_value());
  const model::SheetIndex& index = *workbook->sheets[0].props.index;
  EXPECT_EQ(index.row_first, 3u);
  EXPECT_EQ(index.row_last, 7u);
  EXPECT_EQ(index.dbcell_count, 2u);
}

TEST(M4IndexTest, IndexTooShortIsError) {
  auto workbook = ParseOneSheet({{kRecIndex, Bytes(12, 0)}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("INDEX record too short"),
            std::string::npos)
      << workbook.error().message;
}

TEST(M4IndexTest, IndexInvertedRowRangeIsError) {
  auto workbook = ParseOneSheet({{kRecIndex, IndexPayload(7, 3, {})}});
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("INDEX"), std::string::npos)
      << workbook.error().message;
}

// M4 sheet batch: Guts is registered as skipped.
TEST(M4GutsTest, GutsRecordIsSkipped) {
  auto workbook = ParseOneSheet(
      {{kRecGuts, GutsPayload()}, {kRecNumber, NumberCell(0, 0, 0, 1.0)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  EXPECT_EQ(workbook->sheets[0].cells.size(), 1u);
  EXPECT_FALSE(workbook->sheets[0].props.index.has_value());
}

// Element order inside <worksheet> and the end-to-end conversion.
TEST(M4SheetTest, OrdersPrintElementsAfterSheetData) {
  auto workbook = ParseOneSheet(
      {{kRecWindow2, Window2Payload(kWinGrid | kWinRowCol)},
       {kRecPane, PanePayload(1, 1, 1, 1, 0)},
       {kRecScl, SclPayload(125, 100)},
       {kRecSetup, SetupPayload(9, 90, kSetupPortrait)},
       {kRecHeader, HeaderFooterPayload("&Lhead")},
       {kRecFooter, HeaderFooterPayload("&Rfoot")},
       {kRecLeftMargin, MarginPayload(0.7)},
       {kRecRightMargin, MarginPayload(0.7)},
       {kRecTopMargin, MarginPayload(0.75)},
       {kRecBottomMargin, MarginPayload(0.75)},
       {kRecVerticalPageBreaks, PageBreaksPayload({{3, 0, 100}})},
       {kRecHorizontalPageBreaks, PageBreaksPayload({{4, 0, 255}})},
       {kRecNumber, NumberCell(0, 0, 0, 1.0)}});
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;

  const std::string sheet = SheetXml(*workbook);
  const size_t views = sheet.find("<sheetViews>");
  const size_t data = sheet.find("<sheetData>");
  const size_t margins = sheet.find("<pageMargins");
  const size_t setup = sheet.find("<pageSetup");
  const size_t header = sheet.find("<headerFooter>");
  const size_t rows = sheet.find("<rowBreaks");
  const size_t cols = sheet.find("<colBreaks");
  ASSERT_NE(views, std::string::npos) << sheet;
  ASSERT_NE(data, std::string::npos) << sheet;
  ASSERT_NE(margins, std::string::npos) << sheet;
  ASSERT_NE(setup, std::string::npos) << sheet;
  ASSERT_NE(header, std::string::npos) << sheet;
  ASSERT_NE(rows, std::string::npos) << sheet;
  ASSERT_NE(cols, std::string::npos) << sheet;
  EXPECT_LT(views, data) << sheet;
  EXPECT_LT(data, margins) << sheet;
  EXPECT_LT(margins, setup) << sheet;
  EXPECT_LT(setup, header) << sheet;
  EXPECT_LT(header, rows) << sheet;
  EXPECT_LT(rows, cols) << sheet;
}

}  // namespace
}  // namespace xlscraft::xls
