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

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "model/workbook.h"
#include "tests/xls_test_util.h"
#include "tests/xlsx_test_util.h"
#include "xls/record_codes.h"
#include "xls/workbook_parser.h"
#include "xlsx/writer.h"

namespace xlscraft::xls {
namespace {

using test::Bof;
using test::BuildWorkbook;
using test::Bytes;
using test::Put16;
using test::Rec;
using test::SheetWithRecords;
using test::XfPayload;

// Wraps globals records into a minimal BOF..EOF stream.
Bytes GlobalsStream(const Bytes& globals) {
  Bytes stream;
  Rec(stream, kRecBof, Bof());
  stream.insert(stream.end(), globals.begin(), globals.end());
  Rec(stream, kRecEof, Bytes{});
  return stream;
}

Bytes Window1Payload(int16_t x, int16_t y, int16_t width, int16_t height,
                     uint16_t flags, uint16_t active_tab = 0,
                     uint16_t first_tab = 0, uint16_t selected_tabs = 1,
                     uint16_t tab_ratio = 600) {
  Bytes payload;
  Put16(payload, static_cast<uint16_t>(x));
  Put16(payload, static_cast<uint16_t>(y));
  Put16(payload, static_cast<uint16_t>(width));
  Put16(payload, static_cast<uint16_t>(height));
  Put16(payload, flags);
  Put16(payload, active_tab);
  Put16(payload, first_tab);
  Put16(payload, selected_tabs);
  Put16(payload, tab_ratio);
  return payload;
}

Bytes Date1904Payload(uint16_t flag) {
  Bytes payload;
  Put16(payload, flag);
  return payload;
}

// Lbl ([MS-XLS] §2.4.150) with a compressed (Latin-1) name.
Bytes LblPayload(std::string_view name, const Bytes& rgce, uint16_t grbit = 0,
                 uint16_t itab = 0) {
  Bytes payload;
  Put16(payload, grbit);
  payload.push_back(0);  // chKey
  payload.push_back(static_cast<uint8_t>(name.size()));
  Put16(payload, static_cast<uint16_t>(rgce.size()));  // cce
  Put16(payload, 0);                                   // reserved3
  Put16(payload, itab);
  payload.insert(payload.end(), 4, 0);  // reserved4..7
  payload.push_back(0x00);              // fHighByte
  payload.insert(payload.end(), name.begin(), name.end());
  payload.insert(payload.end(), rgce.begin(), rgce.end());
  return payload;
}

// ptgInt ([MS-XLS] §2.5.198.77): one 16-bit literal.
Bytes RpnInt(uint16_t value) {
  Bytes rgce{0x1E};
  Put16(rgce, value);
  return rgce;
}

// ptgRef3d ([MS-XLS] §2.5.198.80): ixti plus a row/column pair. The batch A
// RPN layer does not render it yet.
Bytes RpnRef3d() {
  return Bytes{0x1A, 0x00, 0x00, 0x03, 0x00, 0x04, 0x00};
}

Bytes StyleUserPayload(std::string_view name, uint16_t ixfe) {
  Bytes payload;
  Put16(payload, static_cast<uint16_t>(ixfe & 0x0FFF));
  Put16(payload, static_cast<uint16_t>(name.size()));
  payload.push_back(0x00);  // fHighByte
  payload.insert(payload.end(), name.begin(), name.end());
  return payload;
}

Bytes StyleBuiltinPayload(uint16_t ixfe, uint8_t isty, uint8_t level) {
  Bytes payload;
  Put16(payload, static_cast<uint16_t>((ixfe & 0x0FFF) | 0x8000));
  payload.push_back(isty);
  payload.push_back(level);
  return payload;
}

Bytes PalettePayload(size_t count, uint8_t red, uint8_t green, uint8_t blue) {
  Bytes payload;
  Put16(payload, static_cast<uint16_t>(count));
  for (size_t i = 0; i < count; ++i) {
    payload.push_back(red);
    payload.push_back(green);
    payload.push_back(blue);
    payload.push_back(0);
  }
  return payload;
}

model::Workbook OneSheetWith(const Bytes& globals) {
  auto workbook = ParseWorkbook(BuildWorkbook(
      {{"Sheet1", 0x0000, SheetWithRecords({})}}, Bytes{}, globals));
  EXPECT_TRUE(workbook.has_value());
  return workbook.value_or(model::Workbook{});
}

std::string PartOf(const model::Workbook& workbook, const char* name) {
  auto package = xlsx::Write(workbook);
  EXPECT_TRUE(package.has_value());
  return xlsx::test::Part(package.value_or(Bytes{}), name);
}

TEST(M4GlobalsTest, ParsesWindow1Geometry) {
  Bytes globals;
  // fHidden | fIconic | fDspHScroll | fDspVScroll | fBotAdornment.
  Rec(globals, kRecWindow1,
      Window1Payload(480, 105, 19995, 15585, 0x003B, 1, 2, 1, 600));

  auto workbook = ParseGlobals(GlobalsStream(globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->windows.size(), 1u);
  const model::WindowGeometry& window = workbook->windows[0];
  EXPECT_EQ(window.x, 480);
  EXPECT_EQ(window.y, 105);
  EXPECT_EQ(window.width, 19995);
  EXPECT_EQ(window.height, 15585);
  EXPECT_TRUE(window.hidden);
  EXPECT_TRUE(window.iconic);
  EXPECT_FALSE(window.very_hidden);
  EXPECT_TRUE(window.show_horizontal_scrollbar);
  EXPECT_TRUE(window.show_vertical_scrollbar);
  EXPECT_TRUE(window.show_tabs);
  EXPECT_EQ(window.active_tab, 1);
  EXPECT_EQ(window.first_tab, 2);
  EXPECT_EQ(window.selected_tabs, 1);
  EXPECT_EQ(window.tab_ratio, 600);
}

TEST(M4GlobalsTest, Window1TooShortIsError) {
  Bytes globals;
  Rec(globals, kRecWindow1, Bytes(17, 0x00));

  auto workbook = ParseGlobals(GlobalsStream(globals));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("WINDOW1"), std::string::npos);
  EXPECT_NE(workbook.error().message.find("too short"), std::string::npos);
}

TEST(M4GlobalsTest, ParsesDate1904) {
  Bytes globals;
  Rec(globals, kRecDate1904, Date1904Payload(1));
  auto workbook = ParseGlobals(GlobalsStream(globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  EXPECT_TRUE(workbook->date1904);

  Bytes zero;
  Rec(zero, kRecDate1904, Date1904Payload(0));
  auto legacy = ParseGlobals(GlobalsStream(zero));
  ASSERT_TRUE(legacy.has_value()) << legacy.error().message;
  EXPECT_FALSE(legacy->date1904);
}

TEST(M4GlobalsTest, Date1904TooShortIsError) {
  Bytes globals;
  Rec(globals, kRecDate1904, Bytes{0x01});

  auto workbook = ParseGlobals(GlobalsStream(globals));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("DATE1904"), std::string::npos);
}

TEST(M4GlobalsTest, ExternalLinkRecordsAreCountedNotParsed) {
  Bytes globals;
  // SupBook header (ctab, cch), ExternSheet with one XTI, ExternName flag.
  Rec(globals, kRecSupBook, Bytes{0x01, 0x00, 0x00, 0x00});
  Rec(globals, kRecExternSheet,
      Bytes{0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
  Rec(globals, kRecExternName, Bytes{0x00, 0x00});

  auto workbook = ParseGlobals(GlobalsStream(globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  EXPECT_EQ(workbook->diagnostics.external_link_records, 3u);
  EXPECT_EQ(workbook->diagnostics.unknown_records, 0u);
  EXPECT_TRUE(workbook->defined_names.empty());
}

TEST(M4GlobalsTest, ParsesDefinedNameConstant) {
  Bytes globals;
  Rec(globals, kRecLbl, LblPayload("Answer", RpnInt(42), 0x0001));

  auto workbook = ParseGlobals(GlobalsStream(globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->defined_names.size(), 1u);
  const model::DefinedName& name = workbook->defined_names[0];
  EXPECT_EQ(name.name, "Answer");
  EXPECT_EQ(name.formula, "42");
  EXPECT_TRUE(name.hidden);
  EXPECT_EQ(name.sheet_index, 0);
  EXPECT_EQ(workbook->diagnostics.skipped_defined_names, 0u);
}

TEST(M4GlobalsTest, DefinedNameWithPtgRef3dIsSkipped) {
  Bytes globals;
  Rec(globals, kRecLbl, LblPayload("Remote", RpnRef3d()));

  auto workbook = ParseGlobals(GlobalsStream(globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  EXPECT_TRUE(workbook->defined_names.empty());
  EXPECT_EQ(workbook->diagnostics.skipped_defined_names, 1u);
}

TEST(M4GlobalsTest, DefinedNameFormulaPastEndIsError) {
  Bytes payload = LblPayload("Broken", RpnInt(1));
  payload.pop_back();  // cut the rgce short of cce

  Bytes globals;
  Rec(globals, kRecLbl, payload);
  auto workbook = ParseGlobals(GlobalsStream(globals));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("LBL formula"), std::string::npos);
}

TEST(M4GlobalsTest, ParsesUserNamedStyle) {
  Bytes globals;
  Rec(globals, kRecXf, XfPayload(0, 0));  // ixfe 0, Normal
  Rec(globals, kRecXf, XfPayload(0, 0));  // ixfe 1
  Rec(globals, kRecStyle, StyleUserPayload("Fancy", 1));

  auto workbook = ParseGlobals(GlobalsStream(globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->styles.named_styles.size(), 1u);
  const model::NamedStyle& style = workbook->styles.named_styles[0];
  EXPECT_EQ(style.name, "Fancy");
  EXPECT_EQ(style.xf_index, 1);
  EXPECT_FALSE(style.builtin);
}

TEST(M4GlobalsTest, ParsesBuiltinNamedStyle) {
  Bytes globals;
  // istyBuiltIn 3 is the Comma style ([MS-XLS] §2.5.16 example).
  Rec(globals, kRecStyle, StyleBuiltinPayload(0x010, 3, 0xFF));

  auto workbook = ParseGlobals(GlobalsStream(globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->styles.named_styles.size(), 1u);
  const model::NamedStyle& style = workbook->styles.named_styles[0];
  EXPECT_EQ(style.name, "Comma");
  EXPECT_TRUE(style.builtin);
  EXPECT_EQ(style.builtin_id, 3);
  EXPECT_EQ(style.xf_index, 0x010);
}

TEST(M4GlobalsTest, StyleNamePastEndIsError) {
  Bytes payload;
  Put16(payload, 0);       // ixfe, user style
  Put16(payload, 10);      // cch
  payload.push_back(0);    // fHighByte
  payload.push_back('A');  // one of ten characters

  Bytes globals;
  Rec(globals, kRecStyle, payload);
  auto workbook = ParseGlobals(GlobalsStream(globals));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("STYLE name"), std::string::npos);
}

TEST(M4GlobalsTest, ParsesPalette) {
  Bytes globals;
  Rec(globals, kRecPalette, PalettePayload(56, 0x11, 0x22, 0x33));

  auto workbook = ParseGlobals(GlobalsStream(globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  ASSERT_EQ(workbook->palette.size(), 56u);
  EXPECT_EQ(workbook->palette[0].red, 0x11);
  EXPECT_EQ(workbook->palette[0].green, 0x22);
  EXPECT_EQ(workbook->palette[0].blue, 0x33);
}

TEST(M4GlobalsTest, PaletteCountBeyondSpecIsError) {
  Bytes globals;
  Rec(globals, kRecPalette, PalettePayload(57, 0, 0, 0));

  auto workbook = ParseGlobals(GlobalsStream(globals));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("ccv"), std::string::npos);
}

TEST(M4GlobalsTest, PaletteColorsPastEndIsError) {
  Bytes payload;
  Put16(payload, 56);
  payload.insert(payload.end(), 8, 0);  // far short of 56 LongRGB entries

  Bytes globals;
  Rec(globals, kRecPalette, payload);
  auto workbook = ParseGlobals(GlobalsStream(globals));
  ASSERT_FALSE(workbook.has_value());
  EXPECT_NE(workbook.error().message.find("PALETTE colors"), std::string::npos);
}

TEST(M4GlobalsTest, ParsesBuiltInFnGroupCount) {
  Bytes globals;
  Bytes payload;
  Put16(payload, 16);
  Rec(globals, kRecFnGroupCount, payload);

  auto workbook = ParseGlobals(GlobalsStream(globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  EXPECT_EQ(workbook->builtin_fn_group_count, 16);
}

TEST(M4GlobalsTest, UnknownGlobalsRecordsAreCounted) {
  Bytes globals;
  Rec(globals, 0x1234, Bytes{0xDE, 0xAD});
  Rec(globals, 0x5678, Bytes{0x00});

  auto workbook = ParseGlobals(GlobalsStream(globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  EXPECT_EQ(workbook->diagnostics.unknown_records, 2u);
}

TEST(M4GlobalsTest, RecognizedSkippedRecordsAreNotUnknown) {
  Bytes globals;
  Rec(globals, kRecWriteAccess, Bytes{'c', 'o', 'n', 'g'});
  Rec(globals, kRecXct, Bytes{0x01, 0x00});
  Rec(globals, kRecCrn, Bytes{0x00, 0x00, 0x0A, 0x00});
  Rec(globals, kRecFileSharing, Bytes{0x00, 0x00, 0x00, 0x00});
  Rec(globals, kRecMsoDrawingGroup, Bytes(12, 0x00));
  Rec(globals, kRecHLink, Bytes(6, 0x00));

  auto workbook = ParseGlobals(GlobalsStream(globals));
  ASSERT_TRUE(workbook.has_value()) << workbook.error().message;
  EXPECT_EQ(workbook->diagnostics.unknown_records, 0u);
  EXPECT_EQ(workbook->diagnostics.external_link_records, 0u);
}

TEST(M4GlobalsTest, WritesBookViewsDateSystemAndDefinedNames) {
  Bytes globals;
  Rec(globals, kRecWindow1,
      Window1Payload(480, 105, 19995, 15585, 0x0038, 1, 2));
  Rec(globals, kRecDate1904, Date1904Payload(1));
  Rec(globals, kRecLbl, LblPayload("Answer", RpnInt(42), 0x0001));

  const model::Workbook workbook = OneSheetWith(globals);
  const std::string xml = PartOf(workbook, "xl/workbook.xml");
  EXPECT_NE(xml.find("<workbookPr date1904=\"1\"/>"), std::string::npos) << xml;
  EXPECT_NE(xml.find("<bookViews><workbookView xWindow=\"480\" "
                     "yWindow=\"105\" windowWidth=\"19995\" "
                     "windowHeight=\"15585\" showHorizontalScroll=\"1\" "
                     "showVerticalScroll=\"1\" showSheetTabs=\"1\" "
                     "tabRatio=\"600\" firstSheet=\"2\" activeTab=\"1\"/>"
                     "</bookViews>"),
            std::string::npos)
      << xml;
  EXPECT_NE(
      xml.find("<definedNames><definedName name=\"Answer\" hidden=\"1\">42"
               "</definedName></definedNames>"),
      std::string::npos)
      << xml;
}

TEST(M4GlobalsTest, WritesLocalDefinedNameAndVeryHiddenWindow) {
  Bytes globals;
  // fHidden and fVeryHidden: visibility keeps the stronger state.
  Rec(globals, kRecWindow1, Window1Payload(0, 0, 1000, 800, 0x0005));
  Rec(globals, kRecLbl, LblPayload("Local", RpnInt(7), 0, 1));

  const model::Workbook workbook = OneSheetWith(globals);
  const std::string xml = PartOf(workbook, "xl/workbook.xml");
  EXPECT_NE(xml.find("visibility=\"veryHidden\""), std::string::npos) << xml;
  EXPECT_NE(xml.find("<definedName name=\"Local\" localSheetId=\"0\">7"
                     "</definedName>"),
            std::string::npos)
      << xml;
}

TEST(M4GlobalsTest, WritesNamedStyles) {
  Bytes globals;
  Rec(globals, kRecXf, XfPayload(0, 0, true));
  Rec(globals, kRecXf, XfPayload(0, 0));
  Rec(globals, kRecStyle, StyleUserPayload("Fancy", 1));
  Rec(globals, kRecStyle, StyleBuiltinPayload(0, 3, 0xFF));

  const model::Workbook workbook = OneSheetWith(globals);
  const std::string styles = PartOf(workbook, "xl/styles.xml");
  EXPECT_NE(styles.find("<cellStyles count=\"3\"><cellStyle name=\"Normal\" "
                        "xfId=\"0\" builtinId=\"0\"/>"),
            std::string::npos)
      << styles;
  EXPECT_NE(styles.find("<cellStyle name=\"Fancy\" xfId=\"0\"/>"),
            std::string::npos)
      << styles;
  EXPECT_NE(styles.find("<cellStyle name=\"Comma\" xfId=\"0\"/>"),
            std::string::npos)
      << styles;
}

TEST(M4GlobalsTest, WritesPaletteOverridesIntoStyles) {
  Bytes globals;
  Bytes palette;
  Put16(palette, 56);
  // Index 8 gets a distinctive colour, the rest stay uniform.
  palette.push_back(0x12);
  palette.push_back(0x34);
  palette.push_back(0x56);
  palette.push_back(0x00);
  for (size_t i = 1; i < 56; ++i) {
    palette.push_back(0x11);
    palette.push_back(0x22);
    palette.push_back(0x33);
    palette.push_back(0x00);
  }
  Rec(globals, kRecPalette, palette);

  const model::Workbook workbook = OneSheetWith(globals);
  const std::string styles = PartOf(workbook, "xl/styles.xml");
  // 64 indexed colours, with the PALETTE values starting at index 8.
  size_t count = 0;
  for (size_t at = styles.find("<rgbColor "); at != std::string::npos;
       at = styles.find("<rgbColor ", at + 1)) {
    ++count;
  }
  EXPECT_EQ(count, 64u) << styles;
  EXPECT_NE(styles.find("<rgbColor rgb=\"FF123456\"/>"), std::string::npos)
      << styles;
  EXPECT_NE(styles.find("<rgbColor rgb=\"FF112233\"/>"), std::string::npos)
      << styles;
}

TEST(M4GlobalsTest, PaletteOnlyWorkbookGetsStylesPart) {
  Bytes globals;
  Rec(globals, kRecPalette, PalettePayload(56, 0x44, 0x55, 0x66));

  const model::Workbook workbook = OneSheetWith(globals);
  auto package = xlsx::Write(workbook);
  ASSERT_TRUE(package.has_value()) << package.error().message;
  const std::vector<std::string> names = xlsx::test::PartNames(*package);
  EXPECT_NE(std::find(names.begin(), names.end(), "xl/styles.xml"),
            names.end());
}

}  // namespace
}  // namespace xlscraft::xls
