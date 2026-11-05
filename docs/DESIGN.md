# xlscraft design

[MS-XLS] (BIFF8, Excel 97-2003) to .xlsx (ECMA-376 SpreadsheetML) converter.
Same architecture as [doccraft](https://github.com/congduan/doccraft): four
one-way layers with a format-neutral IR as the only hub. This document is the
authoritative design record; AGENTS.md is the day-to-day manual.

## 1. Goals

1. High-fidelity conversion: cell values, formulas (compiled RPN → rewritten
   formula), styles (fonts, fills, borders, number formats), merges, multiple
   sheets, shared strings.
2. Single binary, no runtime dependencies; C API for embedding; six-platform
   (Linux/macOS/Windows/Android/iOS/WASM).
3. Robustness first: no crash on hostile input; graceful degradation with
   explicit warnings; reject what cannot be converted safely.
4. Performance: record-stream parsing is O(n); target ≥ 5 MB/s aggregate on
   real corpora, memory ~O(document).

Non-goals: .xlsx → .xls (write-back), macros/VBA conversion (preserved as
skipped), charts (deferred, recorded), legacy BIFF5 and earlier (deferred).

## 2. Architecture

```
src/cfb/    layer1  [MS-CFB] container reader (inherited from doccraft, xlscraft ns)
src/xls/    layer2  [MS-XLS] BIFF8 record-stream parser
src/model/  layer3  Workbook/Sheet/Cell/Style IR
src/xlsx/   layer4  SpreadsheetML writer (miniz + pugixml)
src/cli/            convert / inspect
src/api/            C API (buffer in/out)
src/base/           binary/charset/utf8 (shared leaf)
```

Dependency rules are in AGENTS.md §1 and enforced by review. The IR is the only
hub: `xls` produces it, `xlsx` consumes it, no layer skipping.

## 2.1 Third-party dependencies

- miniz 3.0.2 (zip container) — vendored via FetchContent, unmodified.
- pugixml v1.14 (XML writing) — vendored via FetchContent, unmodified.
- googletest v1.14 (tests only) — FetchContent, SYSTEM-isolated.

## 3. [MS-XLS] parsing strategy (layer2)

### 3.1 Record stream

The Workbook stream is a flat sequence of records: `id:u16, cb:u16, data[cb]`.
No FIB-style header — the first record must be BOF (0x0809, dt=0x0005 workbook
globals). Parsing is a single pass with a substream state machine:

```
Workbook globals (BOF..EOF)
  → per BOUNDSHEET: sheet substream (BOF..EOF)
  → (deferred) chart/macro substreams
```

Records inside a substream other than the expected set are skipped with a
counter warning; unknown record ids do not fail the conversion (forward
compatibility, matching Excel's own behaviour).

### 3.2 Subsystems (build order = milestone order)

| Subsystem | Key records | Notes |
|---|---|---|
| BOF/EOF substream walk | 0x0809, 0x000A | establishes parse frame |
| Bound sheets | 0x0085 | sheet name (SST-encoded), type, visibility |
| SST / continue strings | 0x00FC + Continue 0x003C | 8/16-bit flag can flip per continue segment; grbit bit 3 = fExtSt (rich), bit 2 = fHighByte |
| Cell records | LABELSST 0x00FD, NUMBER 0x0203, RK 0x027E, MULRK 0x00BD, BLANK/MULBLANK, BOOLERR 0x0205, FORMULA 0x0006 | 16-bit row / 16-bit col in BIFF8 (no BIFF8X arbitrary col for MULRK) |
| RK decode | — | 30-bit value; bit0 = ÷100, bit1 = integer; RK → double is lossless by spec |
| Formulas | 0x0006 + RPN ptg stream | parsed to AST in model; shared formulas 0x04BC; array 0x0221 |
| Styles | XF 0x00E0, FONT 0x0031, FORMAT 0x041E, PALETTE 0x0052, fills/borders via XF subfields | mapping to SpreadsheetML numFmt/fill/border ids |
| Merged cells | MERGEDCELLS 0x00E5 | range list |
| Column/row geometry | COLINFO 0x007D, ROW 0x0208, DEFCOLWIDTH 0x0055, DEFAULTROWHEIGHT 0x0225 | width kept in 1/256 character units; row height in twips → points at write time |
| Page setup | SETUP 0x00A1, MARGIN 0x0026-0x0029, HEADER/FOOTER 0x0014/0x0015, BREAKS 0x0018/0x001B, WINDOW2 0x023E, PANE 0x0041, SCL 0x00A0 | M4 batch B maps orientation/paper/scale, margins, header/footer, explicit page breaks and sheet views/panes; remaining print records listed in KNOWN-SIMPLIFICATIONS |
| Calculation settings | CALCCOUNT 0x000C … CALCITER 0x0011 | M4 batch B → workbook.xml `<calcPr>` |
| Encryption | FILEPASS 0x002F | Family-specific pre-scan; RC4 CryptoAPI password verification and Workbook stream decryption, with SHA-1/RC4 implemented in-tree. XOR and basic RC4 still reject. |

### 3.3 Reading discipline

- All reads through `base::U16/U32` on `Bytes` spans; no copies.
- Every record access bounds-checked against `cb`; a record that declares more
  data than the stream holds is a corruption error (with stream offset).
- The parser never trusts stored string lengths: they must fit inside the
  remaining record + continue chain, else corruption.

## 4. IR (layer3)

```cpp
struct Workbook { std::vector<Sheet> sheets; Codepage codepage; ... };
struct Sheet   { std::string name; std::vector<Row> rows; SheetProps props; };
struct Row     { uint32_t index; std::vector<Cell> cells; double height_pt; };
struct Cell    { uint32_t row, col; CellValue value; StyleRef style; };
struct CellValue { std::variant<Blank, Number, Text, InlineText, Bool, Error, Formula> };
struct Style   { Font font; Fill fill; Border border; NumFmt fmt; Align align; };
```

Styles are interned (XF index → canonicalized Style) so the writer can emit a
styles.xml with deduplicated entries, matching Excel's own dedup behaviour.

Until dedup lands (M4), M2 batch 2 emits one `cellXfs` entry per XF record so
`ixfe` stays a direct index. The ECMA-376 built-in number format table lives in
`src/model/number_format.h`: it is format-neutral knowledge shared by the
writer and its tests, and keeping it out of `src/xlsx/` avoids duplicating the
ids across layers.

## 5. Writing (layer4)

Output parts: `[Content_Types].xml`, `_rels/.rels`, `xl/workbook.xml`,
`xl/_rels/workbook.xml.rels`, `xl/styles.xml`, `xl/sharedStrings.xml`,
`xl/worksheets/sheetN.xml`. All XML written through pugixml; zip via miniz with
fixed timestamps for reproducible bytes (the doccraft golden-gate lesson).

Row/cell ordering: ascending, gap-free row elements; cells ascending by column
with explicit `r` references.

## 6. Feature checklist

Legend: ✅ asserted by a sample, ◐ partial, ☐ pending, N/A with reason.

### 6.1 Container (layer1)
- ✅ CFB read (FAT/MiniFAT/DIFAT, directory) — inherited, tested in doccraft M1
- ✅ Workbook stream extraction
- ✅ encrypted FILEPASS detection and RC4 CryptoAPI decryption

### 6.2 Workbook structure
- ✅ BOF/EOF substream walk (globals + worksheet substreams; nested
  BOF..EOF substreams skipped)
- ✅ BOUNDSHEET sheet table (name/type/visibility)
- ✅ SST shared strings with continue chains (rich runs and phonetic data
  skipped, docs/KNOWN-SIMPLIFICATIONS.md)
- ✅ code page (CODEPAGE 0x0042) → charset decode (globals + sheet names)
- ✅ WINDOW1 0x003D → `<bookViews>/<workbookView>` (twips geometry, view
  flags, active/first tab; M4 batch A)
- ✅ DATE1904 0x0022 → `workbookPr/@date1904` (M4 batch A)
- ◐ defined names (LBL 0x0018) → `<definedNames>`; formula text reuses the
  RPN layer, names that need ptgRef3d are skipped and counted
- ◐ external references (SupBook/ExternSheet/ExternName) skipped with a
  counter; WriteAccess/XCT/CRN/FileSharing/MsoDrawingGroup recognized and
  deliberately not mapped (M4 batch A)

### 6.3 Cells
- ✅ LABELSST (0x00FD) → shared-string cell (M1)
- ✅ LABEL (0x0204) → inline-string cell (`t="inlineStr"`); the text is not
  merged into the shared table, so the SST counts stay untouched
- ✅ NUMBER (0x0203) → numeric cell, shortest round-trip double text
- ✅ RK (0x027E) → numeric cell (30-bit integer/double + ÷100 flag)
- ✅ MULRK (0x00BD) → one numeric cell per RkRec, colLast validated
- ✅ BOOLERR (0x0205) → boolean or error code cell (a non-Boolean value
  with fError=0 degrades to an error cell, per the §2.5.10 note)
- ✅ BLANK (0x0201) / MULBLANK (0x00BE) → styled placeholders carrying only
  `ixfe`; written as `<c r=".." s=".."/>` when ixfe is non-zero, skipped for
  the default XF
- ✅ row/col bounds validation on all decoded cell records (BIFF8 A..IV grid)
- ✅ MERGEDCELLS (0x00E5) → `<mergeCells>` / `<mergeCell ref="A1:B2">`
  (M2 batch 5); adjacent records accumulate, ranges keep record order
- ✅ FORMULA + RPN (M3): FORMULA 0x0006 with ptgInt/Num/Str/Bool/Err/Miss,
  ptgRef/ptgArea (V/A), binary/unary/paren operators and ptgFunc with a
  function-name table → `<f>` formula text
- ✅ shared/array formulas (M3): SHRFMLA 0x04BC definitions relocate every
  relative reference half for each ptgExp member; ARRAY 0x0221 completes
  parked members with its expression verbatim; STRING 0x0207 completes
  string-cache FORMULAs. Cached string/bool/error results render as
  `<c t="str"/"b"/"e">` + `<v>` pairs (`tests/m3_xlsx_test.cc`). A member
  with no definition keeps only the cached value and records a warning.
  RgceLocRel halves (ptgRefN/ptgAreaN) carry signed offsets that are
  resolved against each member cell, with column offsets bounded to
  -255..255 per [MS-XLS] §2.5.198.44; an out-of-domain offset keeps the
  cached value.
  End-to-end coverage: `M3EndToEndTest` builds a real CFB workbook and
  asserts the converted sheet XML.

### 6.4 Styles
- ✅ XF → cellXfs mapping; the XF table splits on `grbit.fStyle` into
  `<cellStyleXfs>` (style XFs) and `<cellXfs>` (cell XFs); cell `s`, `<col
  style>` and `<row s>` remap the combined-table `ixfe` to its cellXfs
  index (M4 split batch, `SplitsStyleAndCellXfs`, `StyleXfIndexSurvives`)
- ✅ FORMAT number format strings (custom `<numFmt>`, ECMA-376 built-in table)
- ✅ FONT 0x0031 name/height/weight/bold/italic/underline/strikeout/icv
  colours plus `<family>` (bFamily) and `<charset>` (bCharSet) (M4 split
  batch, `WritesFontCharsetAndFamily`)
- ✅ STYLE 0x0293 → `<cellStyles>` names (user and built-in) with the real
  style-XF index in `xfId` (M4 split batch, `SplitsStyleAndCellXfs`);
  cellStyleXfs entries carry no `xfId` themselves and a style XF's 0xFFF
  `ixfParent` sentinel clamps to the root style XF
  (`CellXfParentRemapsToStyleXf`)
- ✅ PALETTE 0x0092 → `<colors>/<indexedColors>` overrides for indexes 8..63
  (M4 batch A)
- ✅ fills / borders (incl. diagonal `grbitDiag`/`dgDiag`/`icvDiag`) /
  alignment / protection → `<fill>`, `<border>`, `<alignment>`,
  `<protection>` (M4 batch C + diagonal batch)
- ✅ column widths (COLINFO) and row heights (ROW) → `<cols>` / `<row>`;
  default width/height → `<sheetFormatPr>` (M2 batch 4). Geometry styles
  (`<col style>`, `<row s>`) landed with the M4 geometry batch.

### 6.5 Robustness
- ✅ deterministic fuzz (record mutation) — a fixed-seed xorshift PRNG applies
  bit flips / byte overwrites / truncations to a structured synthetic workbook;
  three entry points (ParseGlobals, ParseWorkbook, ParseSheet incl. mutated
  offsets) must return through `std::expected` — never crash, never hang
  (`M5FuzzTest.*`, 3 entry points x 8 seeds x 300 rounds)
- ✅ corruption messages carry stream offset — `Record` exposes the record
  header's offset in the stream and `ErrorAt` appends "at offset N" to
  corruption messages; `ParseSheet` shifts the base so substream errors report
  whole-Workbook-stream positions (`M5FuzzTest.CorruptionErrorsCarryStreamOffset`,
  `SheetSubstreamErrorsUseWholeStreamOffsets`)
- ✅ 65536-opcode dispatch probe — every record id through the worksheet and
  globals switches; unknown ids are skipped, known ids fail cleanly
- ✅ graceful degradation — an unsupported formula token keeps the cell with
  its cached value and records a warning instead of rejecting the workbook;
  an orphan cached `String` is skipped with a warning; a `ColInfo` range
  outside A..IV is ignored with a warning; NaN/Inf numbers become `#NUM!`
  cells instead of failing the write; direct RPN parsing (tests) stays strict

### 6.6 Encryption
- ✅ FILEPASS (0x002F) family classification ([MS-XLS] §2.4.117):
  `wEncryptionType` 0x0000 is XOR obfuscation, 0x0001 is RC4. For RC4,
  `EncryptionVersionInfo.vMajor` ([MS-OFFCRYPTO] §2.3.5.1/§2.3.6.1)
  separates basic RC4 (0x0001) from RC4 CryptoAPI (0x0002-0x0004). The error
  names the family and version; truncated and unknown headers are corruption
  errors. `M6EncryptionTest.*`.
- ✅ RC4 CryptoAPI password verification and stream decryption (M6 batch 2):
  SHA-1 and RC4 live in `src/base/crypto`; FILEPASS/EncryptionHeader/
  EncryptionVerifier parsing and the record-aware stream walk live in
  `src/xls/encryption`. Key derivation is [MS-OFFCRYPTO] §2.3.5.2:
  `H0 = SHA1(salt + UTF-16LE(password))`, `Hfinal = SHA1(H0 + LE32(block))`,
  key = first `KeySize` bits of Hfinal (40-bit keys are padded to 128 bits
  with zeros). H0 is hashed once with the salt; there is no iteration counter
  (this is [MS-OFFCRYPTO] RC4 CryptoAPI, not ECMA-376 AES). The verifier is
  checked before any record is decrypted; a mismatch is reported as an
  incorrect password. The Workbook stream is
  decrypted in 1024-byte blocks from offset zero: record headers and the
  unencrypted records (BOF, FilePass, UsrExcl, FileLock, InterfaceHdr,
  RRDInfo, RRDHead) consume keystream but keep their plaintext bytes, as does
  `BoundSheet8.lbPlyPos`. The password comes from `ParseOptions::password`.
  `M6EncryptionTest.*`, `M6CryptoSha1Test.*`, `M6CryptoRc4Test.*`,
  `M6CryptoKeyDerivationTest.*`.
- ☐ XOR obfuscation and basic RC4 (1.1) decryption: both are classified and
  rejected with a family-specific message. The CLI forwards `--password` to
  `ParseOptions`; encrypted workbooks outside RC4 CryptoAPI still fail with
  the family-specific message. See KNOWN-SIMPLIFICATIONS.

### 6.7 Embedding, CLI & platforms
- ✅ C API (buffer in/out): `src/api/api.h` is a pure C surface around the
  existing library chain (`CfbReader` → `ParseWorkbook` → `Write`).
  `xlscraft_convert` takes the whole `.xls` image in memory, an optional
  password (NULL = absent, "" = supplied empty password), and an optional
  caller-owned diagnostic buffer; it returns a `.xlsx` package in a
  malloc-owned buffer released with `xlscraft_free`. Failures map to five
  stable status codes, and allocation failures are caught at the boundary so
  no exception crosses `extern "C"`. `M7ApiTest.*`.
- ✅ CLI (`src/cli/main.cc` → `build/src/cli/xlscraft`): `convert` reads a
  file, runs the same `CfbReader` → `ParseWorkbook` → `Write` chain, and
  writes the package next to the input (or to `-o`); `--password` forwards to
  `ParseOptions::password` and `-v` prints one statistics line. `inspect`
  prints the workbook summary from the IR (sheet count, per-sheet name, type,
  visibility, decoded-cell bounding box and cell count, totals) and writes
  nothing. Failures are one line on stderr with a non-zero exit status (2 for
  usage, 1 for file, parse or write failures); the success path is silent
  apart from parser warnings. `M7CliTest.*`.
- ✅ library-only build (WASM/mobile): `-DXLSCRAFT_BUILD_CLI=OFF
  -DXLSCRAFT_BUILD_TESTS=OFF` configures and builds `xlscraft_api` plus its
  static dependencies, with no CLI target and no googletest download. The
  `library-only` CI job gates this on all three platforms, and the real CLI
  is exercised by `M7CliTest` in the `build-test` job. No WASM or mobile
  toolchain is exercised yet — the gate is the desktop three-platform build.
- ✅ three-platform CI (linux-gcc / macos-clang / windows-msvc):
  `.github/workflows/build-matrix.yml` runs `build-test` (configure → build →
  `ctest`) and `library-only` on `ubuntu-24.04`, `macos-15` and
  `windows-latest`. The two LibreOffice-dependent cases skip on runners
  without Calc: `M3EndToEndTest.LibreOfficeCsvMatchesTheSourceWorkbook` and
  `corpus_hssf_smoke` (missing corpus directory).

### 6.8 Real-world corpus gate
- ✅ POI HSSF test data smoke: `corpus_hssf_smoke` runs the library chain over
  100 real-Excel Apache POI HSSF `.xls` files staged outside the repo
  (`XLSCRAFT_CORPUS_DIR`); hard gates are zero crashes, ≥ 50 files and
  ≥ 60 % converted. Baseline: 67 converted / 33 rejected / 0 crashes
  (REPORT.md). Exits 77 so CTest reports *skipped* when the corpus is absent.
- ☐ GOVDOCS1 xls.zip smoke — not implemented; see KNOWN-SIMPLIFICATIONS.
- ◐ text-consistency gate (xlsx → csv vs xls → csv via LibreOffice):
  implemented for one synthetic workbook
  (`M3EndToEndTest.LibreOfficeCsvMatchesTheSourceWorkbook`, which probes for
  Calc and skips when absent); corpus-wide CSV parity is still open. See
  KNOWN-SIMPLIFICATIONS.

### 6.9 Sheet views and print layout (M4 batch B)
- ✅ WINDOW2 (0x023E) display flags → `<sheetView showGridLines>` /
  `showRowColHeaders`; frozen state combines with Pane
- ✅ Pane (0x0041) → `<pane xSplit ySplit topLeftCell activePane state>`;
  Scl (0x00A0) → `zoomScale`
- ✅ Setup (0x00A1) → `<pageSetup paperSize scale orientation>`; header and
  footer margins also feed `<pageMargins>`
- ✅ Header/Footer (0x0014/0x0015) → `<headerFooter><oddHeader>/<oddFooter>`
- ✅ LeftMargin/RightMargin/TopMargin/BottomMargin (0x0026-0x0029) →
  `<pageMargins>`
- ✅ VerticalPageBreaks/HorizontalPageBreaks (0x0018/0x001B) →
  `<colBreaks>`/`<rowBreaks>`
- ✅ CalcCount…CalcIter (0x000C-0x0011) → `xl/workbook.xml` `<calcPr>`
- ◐ Index (0x020B) validated structurally, DBCell pointers not used
- ◐ Guts (0x0080) registered as skipped

## 7. Milestones

| M | Scope | Exit criteria |
|---|---|---|
| M0 | repo skeleton, base/cfb port, CI | ctest green on 3 platforms |
| M1 | BOF/BOUNDSHEET/SST/codepage + LABELSST text | xlsx with text opens in LibreOffice |
| M2 | number cells (RK/MULRK/NUMBER), styles skeleton | numbers + basic styles |
| M3 | formulas (RPN → xlsx formula), shared formulas | formula parity on corpus |
| M4 | full styles (fills/borders/numfmt/geometry), merges | visual compare vs LibreOffice |
| M5 | robustness (fuzz, corruption gates), record coverage ledger | fuzz corpus green |
| M6 | encryption (RC4 CryptoAPI) | password round-trip |
| M7 | C API, CLI, library build, release engineering | v0.9.0 tag + release archives |

## 8. Quality gates (same as doccraft)

- ctest fully green before commit; ASan build runs the suite.
- Golden gate: converted xlsx part-by-part SHA-256 stable for baseline corpus
  (fixed zip timestamps; see doccraft lesson — whole-file sha is noisy, part
  sha is deterministic).
- Corpus gate: real-world .xls from POI/GOVDOCS1 — success rate floor, zero
  crashes, triaged rejections.
- Text-consistency: converted output re-read by LibreOffice must agree with
  source text baselines.
- Performance baseline recorded per size tier; CI flags >30% regression.
