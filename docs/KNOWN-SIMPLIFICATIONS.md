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

### Only LabelSst cells are decoded

The worksheet walk turns `LabelSst` records into cells and skips every other
cell record. `Number`, `RK`, `MulRk`, `BoolErr`, `Blank`, `Formula` and
`Label` cells therefore disappear from the output until their batches land
(M2/M3). A sheet that holds only numeric cells converts to an empty
`sheetData`.

**Plan:** M2 adds numeric cells; M3 adds formulas.

### `ixfe` is carried but not yet written

`model::Cell::xf_index` keeps the LabelSst `ixfe`, but no styles part exists
yet, so cells are emitted without an `s` attribute and all text uses Excel's
default font. Column widths and row heights are likewise not emitted.

**Plan:** M2 introduces the styles skeleton; M4 completes fonts, fills,
borders, number formats and geometry.

### Dialog sheets are treated as worksheets

BoundSheet8 `dt = 0x0000` covers both worksheets and dialog sheets; the
distinction is `WsBool.fDialog` inside the substream ([MS-XLS] §2.4.21).
`WsBool` is not parsed yet, so a dialog sheet is converted as an ordinary
worksheet.

**Plan:** read `WsBool` when the sheet metadata batch lands and decide whether
to preserve or skip dialog sheets.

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
