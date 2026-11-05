# Known simplifications

Deliberate gaps in the current implementation. Each entry names the affected
specification section, the observable consequence, and where the full
behaviour is planned.

## Workbook globals (M1 batch 1, 2026-11-02)

### Non-worksheet substreams are indexed but not read

`model::SheetEntry` records BoundSheet8 `hsState` as a three-state
`SheetVisibility` and `dt` as a `SheetType` ([MS-XLS] §2.4.28). Macro, chart
and VBA substreams are kept in the sheet table but neither parsed nor written,
so an input that contains only such sheets is rejected with "no worksheet to
write" rather than producing an empty package.

**Plan:** revisit if chart or macro-sheet output becomes a goal.

## Shared strings and cells (M1 batch 2, 2026-11-02)

### Rich-text runs and phonetic data are dropped

XLUnicodeRichExtendedString carries optional `rgRun` formatting runs
(`fRichSt`, flags bit 3) and a phonetic `ExtRst` block (`fExtSt`, flags bit 2),
([MS-XLS] §2.5.293). Both are skipped, so the cell text is exact but per-run
formatting and East Asian phonetic guides do not survive conversion. The
skipping logic still respects Continue boundaries: neither field consumes a
continuation's `fHighByte` byte.

**Plan:** rich runs require the style model (M4); phonetic data has no
SpreadsheetML equivalent and may stay dropped.

### Only cell-value records are decoded

The worksheet walk turns `LabelSst`, `Label`, `Blank`, `MulBlank`, `Number`,
`RK`, `MulRk` and `BoolErr` records into cells. `Formula` still passes through
unread, so a formula cell converts to nothing. `Blank`/`MulBlank` become
`model::Blank` placeholders that keep their `ixfe`; `Label` becomes
`model::InlineText`.

**Plan:** M3 adds formulas.

## Styles skeleton (M2 batch 2, 2026-11-03)

### XF cells are mapped; cellXfs split and geometry styles are not

`model::Styles` records the XF collection, custom FORMAT strings and FONT
records. The writer emits `xl/styles.xml` with `<numFmts>` for every FORMAT id
that ECMA-376 §18.8.30 does not define (all custom ids plus the locale-
dependent 5-8 and 41-44), `<fonts>` (including icv colours), deduplicated
`<fills>` and `<borders>` (including the diagonal line and its direction
attributes), and one `cellXfs` entry per XF, so each cell's `ixfe` is written
as `s="<ixfe>"`. Fill pattern (`fls`), fill colours (`icvFore`/`icvBack`), the
four border edges plus `grbitDiag`/`dgDiag`/`icvDiag`, alignment (`alc`/
`alcV`/`trot`/`fWrap`/`cIndent`/`fShrinkToFit`/`fJustLast`/`iReadOrder`) and
protection (`fLocked`/`fHidden`) now reach the output.

Style XFs (`fStyle` 1) split out of the cellXfs stream into `cellStyleXfs`;
every `ixfe` (cell `s`, `<col style>`, `<row s>`) is remapped to its
cellXfs-relative index (`SplitsStyleAndCellXfs`, `StyleXfIndexSurvives`).
Column widths and row heights, including their XF styles, are emitted
(M4 geometry batch).

**Plan:** resolved 2026-11-05 — the split landed with the M4 styles batch.

### Reserved XF enumeration values fall back to the default

The style sub-structures have a few values with no ECMA-376 counterpart:

- `FillPattern` 19-63 (6-bit field) are reserved. They are reset to no fill
  (`patternType="none"`) and counted; patterns 0-18 map 1:1 to ST_PatternType.
- `BorderStyle` 14-15 are reserved. The affected edge is dropped (no line)
  and `diagnostics.unmapped_xf_values` is incremented.
- `XFPropTextRotation` 181-254 are reserved. The rotation is reset to 0 and
  counted; 0-180 and 255 (vertical text) pass through unchanged.
- `VertAlign` 5-7 are reserved. The alignment falls back to bottom (2) and is
  counted.
- `iReadOrder` 3 is reserved (2-bit field). It is reset to 0 (context
  dependent) and counted; 0-2 map to `readingOrder` 0-2.
- IcvXF 0x48 is an alias of 0x40, the system foreground. The parser folds it
  to 64 so the writer's 0-65 domain stays closed; a solid fill whose stream
  left `icvBack` unset writes `bgColor indexed="65"` (the system background).

`HorizAlign` fills its 3-bit field exactly (0-7), so it has no reserved
value. The counters are aggregated; no per-cell warning is produced for a
style problem, because the same XF can back thousands of cells.

Border and fill colours use 0 as "not specified" (no child element), 1-63 as
palette RGB, and 64/65 as the system foreground/background indexed colours.
A solid fill whose `icvBack` is unset is written with `<bgColor indexed="64"/>`,
matching Excel's own output. PALETTE overrides 8-63 are applied to every
emitted RGB colour.

**Plan:** permanent; a producer that emits a reserved value is out of spec.

### FORMAT strings do not span Continue records

`Format` is decoded from a single record. [MS-XLS] §2.4.166 caps the format
string at 255 characters and a BIFF8 record holds up to 8224 bytes, so a
conforming producer never splits one; a hand-crafted stream that does is
rejected as "FORMAT string out of bounds" rather than reassembled.

**Plan:** permanent unless a real corpus shows a producer that splits them.

## Numeric cells (M2 batch 1, 2026-11-03)

### Non-finite numeric cells are rejected

`Number` and `RK` can encode IEEE 754 NaN or infinity in a hostile or corrupt
stream, and SpreadsheetML has no literal for either. `Write` returns
"cell number is not finite" rather than emitting a `<v>` an XML consumer can
never evaluate.

**Plan:** permanent robustness rule; no lossless representation exists.

### Unknown BoolErr error codes and flags are rejected

`BoolErr` error cells map the eight `BErr` codes ([MS-XLS] §2.5.198.2) to
their SpreadsheetML literals. Any other code makes `Write` fail with
"unknown BOOLERR error code"; a record whose `fError` byte is neither 0 nor 1
is rejected while parsing. Excel only writes the enumerated values, so a
conforming file is unaffected.

**Plan:** permanent robustness rule.

### Dialog sheets are treated as worksheets

BoundSheet8 `dt = 0x0000` covers both worksheets and dialog sheets; the
distinction is `WsBool.fDialog` inside the substream ([MS-XLS] §2.4.21).
`WsBool` is not parsed yet, so a dialog sheet is converted as an ordinary
worksheet.

**Plan:** read `WsBool` when the sheet metadata batch lands and decide whether
to preserve or skip dialog sheets.

### MULRK and MULBLANK accept a single entry with colFirst == colLast

[MS-XLS] §2.4.175 and §2.4.174 require colLast > colFirst (and colFirst ≤ 254),
but rejecting the degenerate single-entry form would fail files written by
lenient producers. The entry-count equation (colLast - colFirst == count-1)
is still enforced, and colFirst ≥ 255 is caught by the shared A..IV grid
check.

**Plan:** permanent compatibility rule; tighten only if a real corpus
documents a consumer that relies on the distinction.

### XML control characters become U+FFFD

XML 1.0 cannot represent C0/C1 control characters, DEL, surrogates, or the
non-characters U+FFFE/U+FFFF. Any of these in a shared string or sheet name
(possible in a malformed or hand-crafted BIFF stream) is written as U+FFFD in
that position instead of producing a package no XML parser can read. Invalid
UTF-8 bytes are replaced as well.

**Plan:** permanent robustness rule; revisit only if a lossless side channel
for such bytes is required.

### ZIP timestamps are fixed, archive bytes are time-zone dependent

Every package entry gets the same DOS timestamp instead of the current time.
miniz converts it through `localtime`, so repeated runs on one host produce
identical archives but hosts in different time zones can differ in the ZIP
metadata. The golden gate therefore compares part-level SHA-256, never the
whole archive (docs/DESIGN.md §8).

## Inline strings and blank cells (M2 batch 3, 2026-11-03)

### LABEL text becomes an inline string

`Label` (0x0204) carries its text inside the cell record. The writer emits
`<c t="inlineStr"><is><t>…</t></is></c>` instead of appending the text to
`Workbook::sst`, so the shared-string count and order stay exactly as the
source SST declared them. The trade-off is that LABEL text is not
deduplicated against SST entries. Excel itself writes `LabelSst`; `Label`
appears in files from other producers and in older streams.

**Plan:** permanent; merging would rewrite SST counts for no visual gain.

### LABEL strings must fit in their record

The `XLUnicodeString` ([MS-XLS] §2.5.294) of a `Label` is decoded from that
single record; Continue records are not reassembled. Excel 97 and later write
cell text as `LabelSst`, so only a hand-crafted stream, or one from a
producer that splits a Label, reaches "LABEL string out of bounds"; no such
producer has been observed.

**Plan:** permanent unless a real corpus splits Label records.

### Blank cells with ixfe 0 are dropped

`BLANK`/`MULBLANK` carry only formatting. The writer emits `<c r=".." s="N"/>`
when N is non-zero and the workbook has an XF table; ixfe 0 means "ignore the
format index" per [MS-XLS] §2.5.168 IXFCell, so it is treated as unformatted
and skipped, which keeps unstyled workbooks free of empty cells and `s`
attributes. A stream that attached unusual formatting to XF 0 loses that
empty-cell outline, because an empty cell with no visual content is
indistinguishable from an absent cell in SpreadsheetML. (Excel's built-in
default cell format lives at index 15; index 0 is reserved by the spec, not
"the Normal style".)

**Plan:** permanent; real producers do not attach formatting to ixfe 0.

## Column and row geometry (M2 batch 4, 2026-11-03)

### Column widths assume a fixed 7-pixel maximum digit width

`ColInfo.coldx` is in 1/256th of a character width ([MS-XLS] §2.4.53). That
value already includes the 5-pixel cell padding: Excel computes the stored
width as `visible_chars * MDW + 5` pixels (4 px margin + 1 px gridline,
ECMA-376 §18.3.1.13) before writing coldx, and SpreadsheetML `<col width>`
carries the same value expressed in character units. The writer therefore
emits `coldx / 256` verbatim. BIFF8 ColInfo carries no font metrics, so MDW
matters only when recomputing widths, which the converter never does. Widths
are emitted with 8 decimals, enough to keep the 1/256-character resolution.
`customWidth` is written only from `fUserSet`; Excel may also set it after a
best-fit calculation, which is not mirrored.

`Row.miyRw` and `DefaultRowHeight` are in twips (§2.4.221, §2.4.87) and
divided by 20 for `ht` and `defaultRowHeight`. An automatic row height is
written as `ht` when it differs from `DefaultRowHeight` even though
`fUnsynced` is clear; `customHeight` still follows `fUnsynced`.

**Plan:** M4 derives MDW from the workbook's Normal font; the height mapping
is permanent.

### Column and row XF styles

Landed: a non-zero `ColInfo.ixfe` writes `<col style>` + `customFormat="1"`
(ECMA-376 §18.3.1.13) and a formatted row (`fGhostDirty`, §2.4.221) writes
`<row s>` + `customFormat="1"` (§18.3.1.61); both require a styles part and a
cell-XF index, and a formatted row without cells still emits its `<row>`.
See `M2LayoutTest.WritesColumnStyleWhenXfPresent` /
`WritesRowStyleWhenFormatted` and their omission counterparts. Still not
modelled: `fBestFit`, `fPhonetic`.

### Row/column outline level and collapsed state

Landed: ColInfo grbit bits 8..10 map to `<col outlineLevel>` and bit 12
(fCollapsed) to `<col collapsed>` (§2.4.53); Row grbit bits 0..2 map to
`<row outlineLevel>` and bit 4 (fCollapsed) to `<row collapsed>` (§2.4.221).
Levels are clamped to the SpreadsheetML cap of 7 (ECMA-376 §18.3.1.13/61).
See `M2LayoutTest.DecodesRowOutlineLevelAndCollapsed` /
`DecodesColumnOutlineLevelAndCollapsed`. Still not modelled: `fBestFit`,
`fPhonetic`, and Guts (0x0080) outline gutter sizes.

### Default column width alone is dropped

`<sheetFormatPr>` requires `defaultRowHeight` (ECMA-376 §18.3.1.87). A stream
that carries `DefColWidth` without `DefaultRowHeight` therefore produces no
`sheetFormatPr` and loses `defaultColWidth`; `DefaultRowHeight` with
`fDyZero = 0` always supplies the required attribute. `fExAsc`/`fExDsc` and
the thick-border flags of `DefaultRowHeight` have no M2 mapping.

**Plan:** M4; real producers write both records.

### Overlapping ColInfo ranges are emitted in record order

Each `ColInfo` record becomes its own `<col>` element in record order without
merging overlapping or adjacent ranges. Excel writes ranges in ascending,
non-overlapping order, so a conforming file is unaffected; a hand-crafted
stream with overlaps relies on the consumer's last-match rule.

**Plan:** permanent compatibility rule unless a corpus exposes overlaps.

### Row and default heights outside the spec range are rejected

`Row.miyRw` MUST be 2..8192 twips and `DefaultRowHeight` MUST be 1..8179 (or 0
when `fDyZero` is set). Values outside those ranges fail the conversion with
"ROW height is outside the BIFF8 range" or "DEFAULTROWHEIGHT height is outside
the BIFF8 range" rather than producing an out-of-range `ht`.

**Plan:** permanent robustness rule; widen only if a real producer writes
such values.

## Merged cells (M2 batch 5, 2026-11-03)

### Merge overlaps are rejected within a record, not across records

`MergeCells` ([MS-XLS] §2.4.168) requires the ranges in one record to be
pairwise disjoint; the parser rejects an overlap with "MERGEDCELLS ranges
overlap". Excel splits a merge set larger than 1026 ranges across adjacent
records, and those records are accumulated without a cross-record check, so
an overlap spanning a record boundary still reaches the writer verbatim.
Detection uses interval intersection on both axes and needs no cell grid.

**Plan:** revisit if a corpus contains cross-record overlaps that must be
rejected.

### A MergeCells record is capped at 1026 ranges

`cmcs` MUST be less than or equal to 1026 (§2.4.168): larger merge sets
arrive as adjacent records, which the parser accumulates. A single record
claiming more than 1026 ranges is rejected with "MERGEDCELLS range count
exceeds 1026" rather than trusting a corrupt count. Inverted
`rwFirst`/`rwLast` or `colFirst`/`colLast` (§2.5.208) are rejected as well,
and a column endpoint outside the BIFF8 A..IV grid fails even though `Colx`
reserves `0x00FF` for "all columns". A whole-row range (`rwFirst` 0,
`rwLast` 0xFFFF) is preserved and written as e.g. `A1:IV65536`.

**Plan:** permanent robustness rule.

## Formulas (M3, 2026-11-03)

### STRING does not span Continue records

The cached-string STRING record (0x0207, §2.4.207) is parsed as a single
record: characters that do not fit its payload are reported as "STRING
characters out of bounds" and truncate the conversion rather than being
stitched across Continue records. This predates M5 (it has been the behaviour
since M3) and no corpus file in the current gate trips it, but it remains a
real BIFF8 shape: a long cached string is split over one or more Continue
records, whose 8/16-bit character flag can change per segment.

**Plan:** replace the single-record read with a continuation-aware string
reader shared with the SST path, then lift this entry.

### Array formula members share the ARRAY expression verbatim

Every ptgExp member inside an ARRAY refU range emits the ARRAY's shared
expression as its `<f>` text; per-member relative-reference shifting (the
way Excel displays `=SUM(A1:A3)` differently in each member cell) is not
performed, and the shared-formula master/member distinction is not written
(`t="shared"` / `si` attributes are absent).

**Plan:** revisit when formula-text parity on the corpus requires it.

### Unknown iftab function names become FN<index> placeholders

ptgFunc/ptgFuncVar with a function index outside the implemented name table
render as `FN123` instead of failing, so unusual functions still convert
with a visible placeholder.

**Plan:** extend the function table from the corpus instead.

### Cached string/bool/error results are decoded from FormulaValue

The eight cached bytes of a FORMULA are a `FormulaValue` ([MS-XLS] §2.5.133),
not a double plus grbit bits. When the trailing `fExprO` word is `0xFFFF`,
spec byte1 (offset 0) selects string/bool/error/blank-string and spec byte3
(offset 2) carries the boolean or BErr payload; otherwise the whole field is
an Xnum. All four kinds reach the sheet XML (`tests/m3_xlsx_test.cc`): string
caches write `t="str"`, bool caches `t="b"`, error caches `t="e"` with the
[MS-XLS] §2.5.10 error text, and a blank-string cache writes only `<f>` with
no `<v>` and no STRING record. An error code outside the §2.5.10 table fails
the conversion instead of writing a wrong `<v>`.

### Shared formulas are flattened into independent formulas

A SHRFMLA member is written as a standalone `<f>` whose text is the
master's expression relocated to the member address; the workbook does not
emit `t="shared"` or the `si` group index. The visible formula is correct,
but Excel cannot treat the cells as one shared group, so editing the master
afterwards does not ripple to the members.

**Plan:** emit shared formula groups when corpus parity requires the
identity, not just the text.

### A shared-formula member with no definition keeps only its cached value

A ptgExp whose master cell has no usable SHRFMLA definition (the definition
is absent, its rgce could not be rendered, or the master lives in another
sheet) cannot be relocated. The master reference is not the member's formula,
so the cell converts with its cached value and no `<f>`; writing the
reference would make a recalculation compute the wrong thing. The sheet
records the degradation in its warnings, so the workbook is not failed. A
SHRFMLA record that arrives without a preceding FORMULA is still a hard
error.

**Plan:** keep the cached-value path; cross-sheet shared definitions are
outside the BIFF8 model used here.


## Workbook globals (M4 batch A, 2026-11-04)

### Defined names that reference other sheets are dropped

Lbl (0x0018) names are rendered to `<definedNames>` only when their
NameParsedFormula uses tokens the M3 RPN layer already understands. The
common case — `Sheet2!$A$1`, encoded as PtgRef3d — is not implemented yet,
so those names are skipped and counted in
`Workbook::diagnostics.skipped_defined_names`. Built-in names (`fBuiltin`,
for example Print_Area) are skipped the same way because their name field is
an index, not a string.

**Plan:** add PtgRef3d/PtgArea3d/PtgNameX (with ExternSheet resolution) to
the RPN layer, then resolve built-in name indexes.

### Named styles keep their XF reference

STYLE (0x0293) names are emitted as `<cellStyles>` entries whose `xfId` is
the style-XF-relative index the record's `ixfe` points at. Style XFs
(`fStyle` 1) split out of the XF collection into `cellStyleXfs`
(`SplitsStyleAndCellXfs`); an `ixfe` that points at a cell XF falls back to
`xfId="0"` (Normal).

**Plan:** resolved 2026-11-05 — real `cellStyleXfs` landed with the M4
styles batch.

### External workbook links are dropped by design

SupBook 0x01AE, ExternSheet 0x0017 and ExternName 0x0023 describe links into
other workbooks. The converter writes last-calculated values, not links, so
these records are skipped as a group and counted in
`Workbook::diagnostics.external_link_records`. The linked formulas
themselves already fall back to their cached value (M3).

### Recognizing records that carry no IR

WriteAccess 0x005C, XCT 0x0059, CRN 0x005A, FileSharing 0x005B,
MsoDrawingGroup 0x00EB and HLink 0x01B8 are recognized so they do not show
up as unknown records, but they are deliberately not mapped. HLink is
worksheet-level and belongs to M4 batch B. Unknown globals records are
aggregated in `Workbook::diagnostics.unknown_records` instead of producing
one warning per record, which would be unbounded on hostile input.

### The palette always writes 64 indexed colours

PALETTE (0x0092) holds 56 colours that replace indexed colours 8..63.
SpreadsheetML's `<indexedColors>` replaces the whole table, so the writer
emits all 64 entries: the fixed system colours 0..7, the BIFF8 default
palette, and the workbook's overrides on top.
## Sheet views and print layout (M4 batch B, 2026-11-04)

### Index is validated but not used for addressing

The Index record (0x020B, [MS-XLS] §2.4.144) is checked for its 16-byte
header, a 4-byte-aligned `rgibRw` array and a `rwMac`/`rwMic` range, and its
row range and DBCell count are kept in `model::SheetIndex`. The file pointers
themselves are not dereferenced: cell lookup stays a linear record walk, so a
corrupt DBCell position cannot break parsing but also buys no speedup.

**Plan:** use the Index as an addressing hint only if profiling demands it.

### Guts is skipped

Guts (0x0080, §2.4.135) carries outline gutter sizes and row/column outline
levels. Outline levels themselves now land via ColInfo/Row grbit (see the
outline entry above); SpreadsheetML has no direct gutter-size attribute, and
Guts is a summary record whose levels duplicate what ColInfo/Row carry, so the
record stays registered as skipped.

**Plan:** revisit only if a corpus sample shows Guts levels that disagree with
the per-row/per-column records.

### WINDOW2 scroll origin and wScaleNormal are dropped

Window2 also carries `rwTop`/`colLeft` (the top-left visible cell of the
window) and `wScaleNormal` (normal-view zoom). The converter uses Pane for
pane splits and Scl for zoom; the scroll origin and `wScaleNormal` are ignored.
When a stream has `wScaleNormal` but no Scl, no `zoomScale` is written.

**Plan:** fall back to `wScaleNormal` if corpus files omit Scl.

### Not every print record is mapped

This batch maps Setup (orientation/paper/scale and the header/footer margins),
Header, Footer, the four margin records and the two explicit break records.
PrintGrid (0x002B), PrintRowCol (0x002A), HCenter/VCenter (0x0083/0x0084),
PrintSize (0x0033), `iFitWidth`/`iFitHeight`, print resolution, copy count and
page start are not emitted. Automatic page breaks are never computed; only
explicit breaks survive.

**Plan:** add these when a corpus comparison shows visible differences.

### Setup orientation follows the fNoPls/fNoOrient rules literally

When `fNoPls` is set, paper size and scale are undefined and `fPortrait` is
ambiguous, so no `paperSize`, `scale` or (unless `fNoOrient` is set)
`orientation` attribute is written. A producer that sets `fNoPls` while still
storing a meaningful `fPortrait` therefore loses the orientation.

**Plan:** relax to reading `fPortrait` whenever `fNoOrient` is clear if real
files show the pattern.

### Header/footer ampersand commands pass through verbatim

BIFF header/footer text uses `&L`/`&C`/`&R`, `&P`, font and style toggles.
SpreadsheetML uses the same command syntax, so the text is copied into
`<oddHeader>`/`<oddFooter>` unchanged. BIFF-specific commands with no
SpreadsheetML counterpart are not rewritten or removed.

**Plan:** strip unsupported commands if a consumer rejects them.

## Real-world corpus gate (2026-11-04)

The first external corpus gate runs 100 Apache POI HSSF `.xls` files produced
by Microsoft Excel (90s–2010s). Baseline: **67 converted, 33 cleanly
rejected, 0 warnings, 0 crashes** (see REPORT.md). Every rejection below is a
`std::expected` error; none aborts or hangs. The clusters are recorded so the
next batch can decide what to lift, not because any single one is fatal.

### Formula token coverage degrades to the cached value (M5)

A `Formula` whose RPN stream uses a token outside the render set used to make
`ParseWorkbook` fail, so one unsupported formula discarded an otherwise
readable workbook. The parser now renders what is unambiguous and degrades
the rest: the cell keeps its cached result, the formula text is left empty,
and the sheet records a warning. 18/100 baseline files hit this cluster.

Handled without degradation:
- `ptgAttr` 0x19 control tokens are skipped (including the variable-length
  `PtgAttrChoose` jump table); they push no value.
- `ptgRefErr` 0x2A / `ptgAreaErr` 0x2B render as `#REF!`.
- bare `ptgExp` 0x01 is accepted like 0x41 and resolves through the same
  shared/array-formula path.

Degraded to the cached value (still counted as converted):
- `ptgName` 0x23 (the corpus cluster's "0x43 array-class add" is actually
  `PtgName` value class — [MS-XLS] §2.5.198.25),
- `ptgMemArea` 0x26 / `ptgMemFunc` 0x29,
- `ptgRef3d` 0x3A/0x5A and `ptgArea3d` 0x3B/0x5B: resolving `ixti` needs the
  EXTERNSHEET table, which this layer does not carry, so no sheet-qualified
  text is invented,
- `ptgArray` 0x20/0x40/0x60 (the "reserved 0x60" cluster is `PtgArray`),
- any truncated token payload.

**Plan:** landed in M5. Rendering 3-D references with `'Sheet'!A1:B2` needs an
EXTERNSHEET/SupBook mapping and stays open; until then those formulas degrade.

### An orphan cached STRING is skipped (M5)

BIFF8 stores a string-valued `Formula` as `Formula` followed by `String`.
Three baseline files carry a `String` record with no pending formula (or
across a record boundary the parser does not track), which used to reject the
whole workbook. The record is now ignored with a sheet warning; a later valid
`Formula`/`String` pair is unaffected. Once the formula-token lift stopped
rejecting first, eight corpus files reported orphan-STRING warnings; those
records no longer stop the conversion either.

**Plan:** landed in M5. Associating the remaining orphan STRING records with
their formula (some belong to degraded string-cached/array formulas) needs
formula-state work and is open.

### COLINFO ranges outside the BIFF8 grid are ignored (M5)

Three baseline files declare `colFirst`/`colLast` above 255. The parser used
to reject such a `ColInfo` record (and therefore the workbook). One of them
opens in LibreOffice but renders an empty sheet, so the range is degenerate
rather than a legal 256-column sentinel. The record is now ignored with a
sheet warning; other `ColInfo` records in the same sheet still apply.

**Plan:** landed in M5.

### BIFF5/7 "Book" streams are unsupported

Two files have no `Workbook` stream in the CFB container (BIFF5/7 names it
`Book`). The converter is BIFF8-only and reports `cfb: stream not found`.
This is a scope boundary, not a parser defect.

**Plan:** out of scope; a future version can detect `Book` and reject with a
version-specific message.

### XOR obfuscation and basic RC4 are classified but not decrypted

`xor-encryption-abc.xls` is XOR-obfuscated. FILEPASS is detected by a pre-scan
of the globals substream, so conversion rejects before ciphertext reaches the
FONT parser and surfaces as a misleading `FONT name out of bounds`.

The pre-scan reads the FILEPASS family ([MS-XLS] §2.4.117): XOR
(`wEncryptionType` 0x0000) and RC4 (0x0001) get separate messages, and the RC4
`EncryptionVersionInfo.vMajor` ([MS-OFFCRYPTO] §2.3.5.1/§2.3.6.1) separates
basic RC4 (0x0001) from RC4 CryptoAPI (0x0002-0x0004). Messages carry the
family, the `wEncryptionType` value and, for RC4, the version.

RC4 CryptoAPI is decrypted (M6 batch 2): the SHA-1 verifier is checked and the
Workbook stream is decrypted in 1024-byte key blocks ([MS-OFFCRYPTO] §2.3.5.2,
[MS-XLS] §2.2.10). The remaining gaps are:

- XOR obfuscation and basic RC4 (1.1) still reject. With a password the tail
  is `password supplied but XOR obfuscation is not supported` or
  `password supplied but basic RC4 decryption is not supported`; without one
  it is `decryption is not supported`.
- RC4 CryptoAPI without a password reports `a password is required`. A wrong
  password (including the empty string) reports
  `workbook password is incorrect` before any record is decrypted.
- Only the Workbook stream is decrypted. Header/verifier parsing accepts the
  RC4 (`AlgID` 0x6801) and SHA-1 (`AlgIDHash` 0x8004; per [MS-OFFCRYPTO]
  §2.3.5.1 the `EncryptionHeader.Flags` fCryptoAPI bit MUST be set and 0 is
  not an accepted `AlgIDHash` alias in the BIFF8 profile) combination, salt
  size 16 and a 20-byte verifier hash; other combinations are corruption.
  Document-property encryption streams are not read because conversion never
  consumes them.
- The user-facing CLI is M7, so there is no `--password` flag yet; the parse
  API is the plumbing boundary the CLI will call.

**Plan:** detection landed in M5, family classification and password plumbing
in M6 batch 1, RC4 CryptoAPI decryption in M6 batch 2. XOR and basic RC4
remain open.

### Non-finite cached values map to #NUM! (M5)

The baseline surfaced this as one file (`49761.xls`) with a NaN/Inf cached
number; after the earlier M5 lifts stopped other rejects first, ten corpus
files reach the same writer path. SpreadsheetML has no NaN/Inf literal. The
parser now turns the cell into a `#NUM!` error cell and records a warning;
the writer has the same fallback for any non-finite `Number` that reaches it
directly. The package is never rejected for this condition.

**Plan:** landed in M5. Most of the newly visible cases are formulas whose
cached slot is NaN while a `String` record follows, so the lost value is a
string cache rather than a real number; associating it correctly is the same
open formula-state work as the orphan STRING entry.

### Malformed record payloads stay strict

`FORMAT string out of bounds` (1) and `HEADER record too short` (1) come from
records whose declared lengths exceed the payload. The parser rejects rather
than truncating, which keeps silent corruption out of the output.

**Plan:** none; keep strict unless a real Excel file proves the encoding is
legal.

## Corruption offsets and deterministic fuzz (M5, 2026-11-05)

`Record` now carries the offset of its header within the stream it came from,
and `ErrorAt` appends "at offset N" to corruption messages; `ParseSheet`
passes the substream's position as `RecordStream`'s base so sheet errors
report whole-Workbook-stream offsets. Fuzz coverage is a fixed-seed xorshift
sweep (bit flip / byte overwrite / truncation, 8 seeds x 300 rounds per entry
point) over ParseGlobals, ParseWorkbook and ParseSheet — reproduction only
needs the seed and round count.

**Still not modelled:**
- The sweep is synthetic-only: no external fuzz corpus (afl/libFuzzer runs or
  harvested broken files) feeds the parser yet.
- Offset annotation stops at the two `RecordStream` detection points and the
  per-record dispatchers; deeper helper errors re-wrap the message but a few
  (e.g. sub-parser rejections that already embed context) keep their original
  text.
- The fuzz harness is a unit-test loop, not a coverage-guided fuzzer — no
  persistent corpus or `-fsanitize=fuzzer` build exists.

## C API boundaries (M7 batch 1, 2026-11-05)

`src/api/api.h` is the first embedding surface. It is deliberately small:
whole-buffer input and output, no file IO, no callbacks.

### Status codes are coarse

Five status values cover every failure: `XLSCRAFT_ERROR_INVALID_INPUT`,
`XLSCRAFT_ERROR_PARSE`, `XLSCRAFT_ERROR_WRITE`, and
`XLSCRAFT_ERROR_INTERNAL`, plus `XLSCRAFT_OK`. Argument errors and an
unreadable CFB container both report `INVALID_INPUT`; the diagnostic text in
`err_buf` is the only detail channel, and it is truncated silently to
`err_cap - 1` bytes. Parser warnings (skipped records, `#NUM!` fallbacks)
are not surfaced at all because `Write` returns only bytes or an error.

**Plan:** add structured detail only if an embedder asks for it; the status
values themselves are ABI and will not change meaning.

### Password encoding is UTF-8

`xlscraft_options::password` is a NUL-terminated UTF-8 string; it is converted
to UTF-16LE for the [MS-OFFCRYPTO] key derivation exactly like the parse
layer. Invalid UTF-8 sequences become U+FFFD, matching the rest of the parser,
so a password that is not valid UTF-8 will not match the one Excel used.
NULL and `""` are distinct: NULL means "not supplied", `""` means an empty
password was supplied.

### No version negotiation

The options struct has no `struct_size`/version field and the status values
are fixed. New optional inputs require a new function or a new options
structure; changing the existing layout would be a source and ABI break.
The API also expects a complete CFB-wrapped BIFF8 Workbook stream: raw BIFF
record streams and pre-BIFF8 versions are rejected rather than sniffed.

## Corpus gate debts (M7 batch 2, 2026-11-05)

DESIGN §6.8 lists three real-world gates. Only the Apache POI HSSF smoke is
wired into CTest (`corpus_hssf_smoke`); the other two are recorded here so the
gap is visible instead of implied by the checkboxes.

### GOVDOCS1 `xls.zip` smoke is not wired up

The POI corpus is staged by hand outside the repo, and `tests/corpus_smoke.py`
takes the directory from `XLSCRAFT_CORPUS_DIR` (default
`/home/ubuntu/xlscraft-corpus/poi-hssf`) and exits 77 when it is missing. No
equivalent harness exists for the GOVDOCS1 archive, so the second corpus gate
cannot run in CI or on a fresh checkout. The archive's `.xls` subset is
reached through its `by_type` index, the same staging shape doccraft uses for
its external corpora.

**Plan:** reuse `corpus_smoke.py` as the driver with a second corpus root,
stage the GOVDOCS1 `.xls` subset the same way as POI, and register a separate
CTest entry with the same skip code. Deferred in M7 batch 2 because the
download is manual and large; the gate is only meaningful with the archive
staged.

### Text consistency is proven on one workbook, not on a corpus

`M3EndToEndTest.LibreOfficeCsvMatchesTheSourceWorkbook` converts a synthetic
`.xls`, re-reads both the source and the `.xlsx` through LibreOffice, and
compares the CSVs. It probes for Calc first and skips where the package is
missing, so the check silently disappears on CI runners. Corpus-level parity
(converted `.xlsx` vs source `.xls` over the 100 POI files) is not automated,
and the existing suites assert IR fields and sheet XML fragments instead.

**Plan:** extend the same soffice probe to the corpus driver and diff CSVs
per file, keeping the skip code for hosts without Calc.

## Command line (M7 batch 3, 2026-11-05)

`src/cli/main.cc` is a thin file-IO and diagnostics layer over the same
library chain the C API uses.

### Passwords travel in argv

`--password` takes its value from the command line, so it is visible in
process listings and shell history. `--password=` supplies an empty password,
exactly like `""` at the C API; omitting the flag means "not supplied". No
interactive prompt or stdin source exists.

**Plan:** add a prompt or stdin mode if a caller needs it; the parse layer
already accepts the password as data.

### Output is written in place

`convert` refuses to use the input path as output, but it truncates an
existing output file and writes the package directly. A failure after the
file is opened (disk full, a special file) can leave a partial `.xlsx`;
conversion and parse failures happen before the file is created. `-` has no
special meaning: input and output are always files.

**Plan:** write a sibling temporary file and rename when atomic replacement
becomes a requirement.

### inspect reports decoded cells, not the Index record

Per-sheet dimensions are the bounding box of the cells the parser produced,
and a sheet with no cells prints as `empty`. Styled-but-blank rows or columns
that no cell record covers, and the Index record's row window, do not widen
the range.

**Plan:** none; the decoded-cell view is the honest one for a summary.
