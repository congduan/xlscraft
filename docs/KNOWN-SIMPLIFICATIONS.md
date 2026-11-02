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

The worksheet walk turns `LabelSst`, `Number`, `RK`, `MulRk` and `BoolErr`
records into cells. `Blank`, `MulBlank`, `Label` and `Formula` still pass
through unread, so a sheet that holds only those converts to an empty or
partial `sheetData`. `Label` (an inline BIFF8 string) is rare in files written
by Excel itself; `Formula` arrives in M3.

**Plan:** M2 fills in `Blank`/`MulBlank`; M3 adds formulas.

### `ixfe` is carried but not yet written

Every decoded cell keeps its raw `ixfe` in `model::Cell::xf_index`, but no
styles part exists yet, so cells are emitted without an `s` attribute and all
values use Excel's default formatting. Column widths and row heights are
likewise not emitted.

**Plan:** M2 batch 2 introduces the styles skeleton; M4 completes fonts, fills,
borders, number formats and geometry.

## Numeric cells (M2 batch 1, 2026-11-03)

### Number formats are not applied, so dates look like serials

SpreadsheetML distinguishes a date from a number only through the cell's
number format. Until XF/Format parsing lands, a `Number`/`RK` cell that Excel
displays as a date (for example 45000 shown as 2023-03-15) is written as the
raw serial `45000`. The value is preserved exactly; only its presentation is
missing.

**Plan:** M2 batch 2 wires `ixfe` to `cellXfs`; M4 adds `numFmt` entries.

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

### MULRK accepts a single entry with colFirst == colLast

[MS-XLS] §2.4.175 requires colLast > colFirst (and colFirst ≤ 254), but
rejecting the degenerate single-entry form would fail files written by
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
