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

#ifndef SRC_MODEL_WORKBOOK_H_
#define SRC_MODEL_WORKBOOK_H_

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace xlscraft::model {

// BoundSheet8.hsState ([MS-XLS] §2.4.28 / §2.5.14): sheet visibility.
enum class SheetVisibility {
  kVisible,     // hsState 0
  kHidden,      // hsState 1
  kVeryHidden,  // hsState 2
};

// BoundSheet8.dt ([MS-XLS] §2.4.28 / §2.5.15): substream type behind the
// sheet entry.
enum class SheetType {
  kWorksheet,   // dt 0x0000
  kMacroSheet,  // dt 0x0001
  kChart,       // dt 0x0002
  kVbaModule,   // dt 0x0006 (BIFF8)
};

// Cell value, format-neutral. DESIGN §4 keeps the value as a variant so a
// cell cannot hold a stale field from a previous kind. M2 batch1 produces
// Text, Number, Bool and ErrorValue; batch3 adds InlineText; Formula arrives
// in M3.
struct Blank {};

struct Number {
  double value = 0.0;
};

struct Text {
  uint32_t sst_index = 0;  // index into Workbook::sst
};

// A string carried by the cell record itself (LABEL). It stays separate from
// Text so the shared-string table keeps its original count and order: the
// writer emits it as an inline string instead of mutating Workbook::sst.
struct InlineText {
  std::string text;  // UTF-8
};

struct Bool {
  bool value = false;
};

// A formula cell ([MS-XLS] §2.4.127): the expression is carried as
// SpreadsheetML formula text (A1 references, infix operators) rendered by the
// xls layer's RPN parser. The cached result rides along ([MS-XLS] §2.5.267)
// so the writer can emit <v> without re-evaluating the formula. An empty
// `text` means the expression could not be rendered; only the cached value
// is written then (see docs/KNOWN-SIMPLIFICATIONS.md).
struct FormulaText {
  std::string text;
  enum class ResultKind { kNumber, kString, kBool, kError, kEmpty };
  ResultKind result_kind = ResultKind::kEmpty;
  double number_value = 0.0;
  std::string string_value;
  bool bool_value = false;
  uint8_t error_code = 0;
};

struct ErrorValue {
  uint8_t code = 0;  // BErr ([MS-XLS] §2.5.198.2)
};

using CellValue = std::variant<Blank, Number, Text, InlineText, Bool,
                               ErrorValue, FormulaText>;

// One cell decoded from a worksheet substream. `xf_index` is the Cell
// structure's ixfe ([MS-XLS] §2.5.19): a zero-based index into
// Workbook::styles.xfs, preserved verbatim. M2 batch2 maps it to the same
// index in the SpreadsheetML cellXfs table.
struct Cell {
  uint16_t row = 0;       // BIFF8 rw, zero-based
  uint16_t col = 0;       // BIFF8 col, zero-based
  uint16_t xf_index = 0;  // ixfe: index into Workbook::styles.xfs
  CellValue value;        // defaults to Blank
};

// FONT ([MS-XLS] §2.4.146): the parts of the record the styles model keeps.
// Colour palette resolution and the finer effect flags belong to M4; they are
// collected here so the mapping does not have to re-parse the binary later.
struct Font {
  uint16_t height_twips = 0;  // dyHeight, 1/20 point
  uint16_t color_index = 0;   // icv, palette index (0 = black when color_set)
  uint16_t weight = 400;      // bls; 700 and above renders bold
  uint16_t script = 0;        // sss: 0 normal, 1 superscript, 2 subscript
  uint8_t underline = 0;      // uls: 0 none, 1/0x21 single, 2/0x22 double
  uint8_t family = 0;         // bFamily
  uint8_t charset = 0;        // bCharSet
  bool italic = false;        // grbit.fItalic
  bool strikeout = false;     // grbit.fStrikeOut
  bool outline = false;       // grbit.fOutline
  bool shadow = false;        // grbit.fShadow
  bool condense = false;      // grbit.fCondense
  bool extend = false;        // grbit.fExtend
  // False for directly constructed fonts so the writer omits <color>; true
  // once a FONT record was decoded (icv 0 is explicit black, 0x7FFF automatic).
  bool color_set = false;
  std::string name;  // fontName, UTF-8
};

// Fill ([MS-XLS] §2.5.20 CellXF): the fls pattern plus the two IcvXF colour
// indexes. Values stay in their BIFF8 encoding so the parser does not guess
// at semantics; the writer maps them to ECMA-376. `applied` is false when the
// fill renders as none, which lets the writer reuse fill id 0.
struct XfFill {
  uint8_t pattern = 0;     // fls: FillPattern
  uint8_t fore_color = 0;  // icvFore: IcvXF, 0 = not specified
  uint8_t back_color = 0;  // icvBack: IcvXF, 0 = not specified
  bool applied = false;    // pattern != 0: the cell carries a visible fill
};

// Border ([MS-XLS] §2.5.20 CellXF): one BorderStyle and one IcvXF colour per
// edge, plus the diagonal line (dgDiag/icvDiag) and its direction flags
// (grbitDiag: 0x40000000 down, 0x80000000 up).
struct XfBorder {
  uint8_t left_style = 0;    // dgLeft: BorderStyle
  uint8_t right_style = 0;   // dgRight
  uint8_t top_style = 0;     // dgTop
  uint8_t bottom_style = 0;  // dgBottom
  uint8_t left_color = 0;    // icvLeft
  uint8_t right_color = 0;   // icvRight
  uint8_t top_color = 0;     // icvTop
  uint8_t bottom_color = 0;  // icvBottom
  uint8_t diag_style = 0;    // dgDiag: BorderStyle of the diagonal line
  uint8_t diag_color = 0;    // icvDiag
  bool diag_up = false;      // fdiagUp: BL -> TR
  bool diag_down = false;    // fdiagDown: TL -> BR
  bool applied = false;      // an edge has a line style, or a diagonal renders
};

// Alignment ([MS-XLS] §2.5.20 CellXF): alc/alcV plus wrap, shrink-to-fit,
// indent and text rotation. `applied` is false when every field equals the
// SpreadsheetML default, so the writer omits an empty <alignment>.
struct XfAlignment {
  uint8_t horizontal = 0;      // alc: HorizAlign, 0 = general
  uint8_t vertical = 2;        // alcV: VertAlign, 2 = bottom
  uint8_t rotation = 0;        // trot: XFPropTextRotation (§2.5.289)
  uint8_t indent = 0;          // cIndent
  uint8_t reading_order = 0;   // iReadOrder: 0 context, 1 LTR, 2 RTL
  bool wrap = false;           // fWrap
  bool shrink_to_fit = false;  // fShrinkToFit
  bool justify_last = false;   // fJustLast: justify the last text line
  bool applied = false;        // any field differs from the default
};

// XF ([MS-XLS] §2.4.173): a cell or cell-style format record. The style
// sub-structures keep their BIFF8 values; the writer maps them to ECMA-376.
struct Xf {
  uint16_t font_index = 0;    // ifnt, normalized: index into styles.fonts
  uint16_t format_index = 0;  // ifmt: numFmtId (built-in or FORMAT record)
  uint16_t parent = 0;        // ixfParent: index into the XF collection
  bool locked = true;         // grbit.fLocked; SpreadsheetML's default too
  bool hidden = false;        // grbit.fHidden
  bool is_style = false;      // grbit.fStyle: cell style XF, not a cell XF
  XfAlignment alignment;      // CellXF alc/fWrap/alcV/trot/cIndent
  XfFill fill;                // CellXF fls/icvFore/icvBack
  XfBorder border;            // CellXF dg*/icv*
};

// FORMAT ([MS-XLS] §2.4.166): a custom number format string. Built-in
// identifiers never need a record, so this vector normally holds only ids in
// the custom range (>= 164).
struct NumberFormat {
  uint16_t id = 0;   // ifmt
  std::string code;  // stFormat, UTF-8
};

// A named cell style ([MS-XLS] §2.4.269 Style). Built-in styles carry no
// name string in the record; `name` holds the synthesized ECMA-376 name.
struct NamedStyle {
  std::string name;           // UTF-8
  uint16_t xf_index = 0;      // ixfe: index into Styles::xfs
  bool builtin = false;       // grbit.fBuiltIn
  uint8_t builtin_id = 0;     // BuiltInStyle.istyBuiltIn
  uint8_t outline_level = 0;  // BuiltInStyle.iLevel
};

// The workbook's style tables in record order. A record's position is its
// index: XF.ifnt indexes `fonts` and Cell.xf_index indexes `xfs`.
struct Styles {
  std::vector<Font> fonts;
  std::vector<Xf> xfs;
  std::vector<NumberFormat> number_formats;
  std::vector<NamedStyle> named_styles;  // STYLE records in record order
};

// ColInfo ([MS-XLS] §2.4.53): formatting for a range of columns. `width_256`
// is the record's coldx in 1/256th of a character width; the writer divides
// by 256 and adds SpreadsheetML's 5-pixel cell padding before emitting
// <col width>.
struct ColumnInfo {
  uint16_t first = 0;         // colFirst, zero-based
  uint16_t last = 0;          // colLast, zero-based
  uint16_t width_256 = 0;     // coldx
  uint16_t xf_index = 0;      // ixfe: index into Workbook::styles.xfs
  bool hidden = false;        // fHidden
  bool user_set = false;      // fUserSet: width differs from DefColWidth
  uint8_t outline_level = 0;  // grbit bits 8..10 ([MS-XLS] §2.4.53)
  bool collapsed = false;     // grbit.fCollapsed ([MS-XLS] §2.4.53)
};

// Row ([MS-XLS] §2.4.221): height and visibility of one row. `height_twips`
// is miyRw; the writer converts it to points.
struct RowInfo {
  uint16_t row = 0;            // rw, zero-based
  uint16_t height_twips = 0;   // miyRw
  uint16_t xf_index = 0;       // ixfe_val, meaningful when `formatted`
  bool hidden = false;         // fDyZero
  bool custom_height = false;  // fUnsynced
  bool formatted = false;      // fGhostDirty
  uint8_t outline_level = 0;   // grbit bits 0..2 ([MS-XLS] §2.4.221)
  bool collapsed = false;      // grbit.fCollapsed ([MS-XLS] §2.4.221)
};

// Ref8 ([MS-XLS] §2.5.208): a rectangular range of cells, zero-based and
// inclusive in both dimensions. One MergeCells record holds up to 1026 of
// these ([MS-XLS] §2.4.168); the writer renders each as an ECMA-376
// `mergeCell/@ref` such as "A1:B2".
struct MergeRange {
  uint16_t row_first = 0;  // rwFirst.rw
  uint16_t row_last = 0;   // rwLast.rw
  uint16_t col_first = 0;  // colFirst.col
  uint16_t col_last = 0;   // colLast.col
};

// DefaultRowHeight ([MS-XLS] §2.4.87): the default height of empty rows.
// With `zero_height` the record's height field is miyRwHidden, the height to
// restore when the row is unhidden.
struct DefaultRowHeight {
  uint16_t height_twips = 0;   // miyRw / miyRwHidden
  bool custom_height = false;  // fUnsynced
  bool zero_height = false;    // fDyZero
};

// Index ([MS-XLS] §2.4.144): the row range with data and the file positions
// of the DBCell records that make cell lookup O(1). The converter validates
// the record structure only; the positions are not used for addressing.
struct SheetIndex {
  uint32_t row_first = 0;     // rwMic: first row with data
  uint32_t row_last = 0;      // rwMac: one past the last row with data
  uint32_t dbcell_count = 0;  // number of rgibRw file pointers
};

// Pane ([MS-XLS] §2.4.189): split position and active pane. `x`/`y` hold
// frozen-pane column/row counts when WINDOW2 marks the panes frozen, and
// twips (1/20 point) for an unfrozen split.
struct FreezePanes {
  uint16_t x = 0;           // xSplit
  uint16_t y = 0;           // ySplit
  uint16_t top_row = 0;     // rwTop: first row of the lower-right pane
  uint16_t left_col = 0;    // colLeft: first column of the lower-right pane
  uint8_t active_pane = 0;  // PaneType: 0 bottomRight .. 3 topLeft
};

// Setup ([MS-XLS] §2.4.257): paper size, print scale and orientation. Only
// values that are defined (fNoPls/fNoOrient clear) are marked set.
struct PageSetup {
  enum class Orientation { kDefault, kPortrait, kLandscape };
  Orientation orientation = Orientation::kDefault;
  uint16_t paper_size = 0;  // iPaperSize
  uint16_t scale = 0;       // iScale, percent
  bool paper_size_set = false;
  bool scale_set = false;
};

// Header ([MS-XLS] §2.4.136) and Footer ([MS-XLS] §2.4.124) text. The
// ampersand commands (&L/&C/&R, &P, ...) are shared with SpreadsheetML and
// pass through verbatim.
struct HeaderFooter {
  std::string header;  // UTF-8
  std::string footer;  // UTF-8
  bool header_set = false;
  bool footer_set = false;
};

// LeftMargin/RightMargin/TopMargin/BottomMargin ([MS-XLS] §2.4.165, .226,
// .339, .26) and the header/footer margins carried by Setup. All are inches.
struct PageMargins {
  double left = 0.0;
  double right = 0.0;
  double top = 0.0;
  double bottom = 0.0;
  double header = 0.0;
  double footer = 0.0;
  bool left_set = false;
  bool right_set = false;
  bool top_set = false;
  bool bottom_set = false;
  bool header_set = false;
  bool footer_set = false;
};

// One entry of VerticalPageBreaks/HorizontalPageBreaks ([MS-XLS] §2.4.343,
// §2.4.142). `id` is the zero-based first row/column after the break; `min`
// and `max` delimit the rows/columns the break spans.
struct PageBreak {
  uint16_t id = 0;
  uint16_t max = 0;
  uint16_t min = 0;
};

// Sheet view and page-layout settings ([MS-XLS] Window2/Pane/Scl, Index and
// the print records). Absent optional fields mean "record not present", so
// the writer can distinguish a default from an explicit value.
struct SheetProps {
  bool window2_seen = false;                // WINDOW2 record present
  bool show_gridlines = true;               // WINDOW2.fDspGridRt
  bool show_rowcol = true;                  // WINDOW2.fDspRwColRt
  bool frozen = false;                      // WINDOW2.fFrozenRt
  bool frozen_no_split = false;             // WINDOW2.fFrozenNoSplit
  std::optional<uint16_t> zoom;             // Scl, percent
  std::optional<FreezePanes> freeze_panes;  // Pane
  std::optional<SheetIndex> index;          // Index
  std::optional<PageSetup> page_setup;      // Setup
  HeaderFooter header_footer;
  PageMargins margins;
  std::vector<PageBreak> row_breaks;  // HorizontalPageBreaks
  std::vector<PageBreak> col_breaks;  // VerticalPageBreaks
};

// One entry of the workbook's sheet index, decoded from BoundSheet8
// ([MS-XLS] §2.4.28), together with the contents of the sheet substream
// located by `boundsheet_pos`.
struct SheetEntry {
  std::string name;         // UTF-8
  uint32_t boundsheet_pos;  // lbPlyPos: stream offset of the sheet's BOF
  SheetVisibility visibility = SheetVisibility::kVisible;
  SheetType type = SheetType::kWorksheet;
  std::vector<Cell> cells;          // decoded cells in record order
  std::vector<ColumnInfo> columns;  // ColInfo records in record order
  std::vector<RowInfo> rows;        // Row records in record order
  std::vector<MergeRange> merges;   // MergeCells ranges in record order
  // Non-fatal conditions met while decoding this sheet, in stream order.
  // Callers surface them (the CLI when it lands); a conversion still
  // produces a package.
  std::vector<std::string> warnings;
  std::optional<uint16_t> default_col_width;           // DefColWidth, chars
  std::optional<DefaultRowHeight> default_row_height;  // DefaultRowHeight
  SheetProps props;                                    // view / print settings
};

// True when the sheet substream is a worksheet and should be written to the
// output workbook; macro/chart/VBA substreams are skipped.
inline bool IsWritable(SheetType type) {
  return type == SheetType::kWorksheet;
}

// Window1 ([MS-XLS] §2.4.345): geometry and view flags of one workbook
// window. Positions and sizes are in twips, the unit SpreadsheetML
// bookViews/workbookView expects as well.
struct WindowGeometry {
  int16_t x = 0;                          // xWn
  int16_t y = 0;                          // yWn
  int16_t width = 0;                      // dxWn
  int16_t height = 0;                     // dyWn
  bool hidden = false;                    // grbit.fHidden
  bool very_hidden = false;               // grbit.fVeryHidden
  bool iconic = false;                    // grbit.fIconic
  bool show_horizontal_scrollbar = true;  // fDspHScroll
  bool show_vertical_scrollbar = true;    // fDspVScroll
  bool show_tabs = true;                  // fBotAdornment
  uint16_t active_tab = 0;                // itabCur
  uint16_t first_tab = 0;                 // itabFirst
  uint16_t selected_tabs = 1;             // ctabSel
  uint16_t tab_ratio = 600;  // wTabRatio, per mille of the scroll bar width
};

// A defined name ([MS-XLS] §2.4.150 Lbl) rendered to SpreadsheetML formula
// text. `sheet_index` is the record's one-based itab, 0 for a global name.
struct DefinedName {
  std::string name;          // UTF-8
  std::string formula;       // A1 text without a leading '='
  uint16_t sheet_index = 0;  // itab; 0 = workbook scope
  bool hidden = false;       // grbit.fHidden
};

// A colour in the custom workbook palette ([MS-XLS] §2.5.177 LongRGB).
struct RgbColor {
  uint8_t red = 0;
  uint8_t green = 0;
  uint8_t blue = 0;
};

// Non-fatal conditions met while decoding the globals substream. One warning
// per record would be unbounded on hostile input, so the parser only keeps
// counters; the conditions themselves are documented in
// docs/KNOWN-SIMPLIFICATIONS.md.
struct Diagnostics {
  uint32_t unknown_records = 0;        // globals records with no handler
  uint32_t external_link_records = 0;  // SupBook/ExternSheet/ExternName
  uint32_t skipped_defined_names = 0;  // Lbl not renderable by this batch
  // Reserved XF enumeration values (fill patterns 19-63, border styles
  // 14-15, text rotations 181-254, vertical alignments 5-7). Each occurrence
  // is reset to the SpreadsheetML default and counted here.
  uint32_t unmapped_xf_values = 0;
};

// Calculation settings from the globals CalcCount/CalcMode/CalcPrecision/
// CalcRefMode/CalcDelta/CalcIter records ([MS-XLS] §2.4.31-36). Each field
// keeps a `*_set` flag so the writer only emits what the stream declared.
struct CalcSettings {
  uint16_t mode = 1;  // CalcMode: 0 manual, 1 automatic, 0xFFFF autoNoTable
  bool mode_set = false;
  bool a1_mode = true;  // CalcRefMode fA1Mode: 1 A1, 0 R1C1
  bool ref_mode_set = false;
  bool iterate = false;  // CalcIter fIter
  bool iterate_set = false;
  uint16_t iterations = 100;  // CalcCount cIterations
  bool iterations_set = false;
  double delta = 0.0;  // CalcDelta num
  bool delta_set = false;
  bool full_precision = true;  // CalcPrecision fFullPrecision
  bool precision_set = false;
};

// Format-neutral workbook globals ([MS-XLS] §2.1.7.2). Layers above the
// parser see this type only, never raw BIFF records.
struct Workbook {
  uint16_t codepage = 0;           // CODEPAGE record cv ([MS-XLS] §2.4.52)
  std::string codepage_name;       // canonical name, empty when unknown
  std::vector<SheetEntry> sheets;  // in BoundSheet8 order
  std::vector<std::string> sst;    // unique shared strings, UTF-8, SST order
  uint32_t sst_total = 0;          // SST cstTotal: references incl. duplicates
  Styles styles;                   // FONT/XF/FORMAT tables in record order
  std::vector<WindowGeometry> windows;     // WINDOW1 records in record order
  bool date1904 = false;                   // DATE1904 f1904DateSystem
  std::vector<DefinedName> defined_names;  // LBL records that rendered
  std::vector<RgbColor> palette;           // PALETTE overrides, index 8 onward
  uint16_t builtin_fn_group_count = 0;     // BUILTINFNGROUPCOUNT count
  Diagnostics diagnostics;                 // aggregated skip counters
  std::optional<CalcSettings> calc;        // Calc* records, nullopt when absent
};

}  // namespace xlscraft::model

#endif  // SRC_MODEL_WORKBOOK_H_
