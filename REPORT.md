# Real-world corpus gate — Apache POI HSSF baseline

- Baseline HEAD: `bae99bc` (286 synthetic tests green, no real `.xls` ever run)
- Date: 2026-11-04
- Branch: `main`; this session ran no `git push`
- Corpus: `/home/ubuntu/xlscraft-corpus/poi-hssf/` (outside the repo)
- Result: **100 files, 67 converted, 0 warnings, 33 clean rejections, 0
  crashes**

## 1. Acceptance summary

| # | Gate | Result |
| --- | --- | --- |
| 1 | Corpus ≥50 real CFB `.xls` | **PASS** — 100 files, all OLE2 magic, md5-unique |
| 2 | Full `ctest` green, existing 286 tests no regression | **PASS** — 287/287 (286 gtest + `corpus_hssf_smoke`) |
| 3 | Zero crashes; every rejection registered | **PASS** — 0 crashes/timeouts; 33/33 listed in §4 and clustered in KNOWN-SIMPLIFICATIONS |
| 4 | First baseline numbers in REPORT.md | **PASS** — §4 |
| 5 | Split commits, not pushed | **PASS** — §7 |

## 2. Corpus

Source: `apache/poi`, `test-data/spreadsheet/` (HSSF samples produced by
Excel from the 1990s–2010s). It is the spreadsheet sibling of the
`poi-test-data` directory doccraft uses, not the same files.

```bash
git clone --depth 1 --filter=blob:none --sparse \
    https://github.com/apache/poi /tmp/poi-sparse
cd /tmp/poi-sparse
git sparse-checkout set test-data/spreadsheet
```

The directory holds 418 `.xls`; 397 are ≤500 KiB. Selection keeps files that
`file(1)` identifies as Microsoft Excel with a CFB container, drops POI's
`clusterfuzz-*` fuzz cases (corrupted inputs rather than Excel output), sorts
by size and takes the 100 smallest. md5 deduplication removed one duplicate.
The sparse clone was deleted after extraction; only `.xls` files were copied.

Raw corpus checks:

```
$ ls *.xls | wc -l
100
$ md5sum *.xls | awk '{print $1}' | sort -u | wc -l
100
$ du -sh .
1.5M
$ ls -S | head -1
44840.xls              # 16,896 bytes: keeps the whole gate fast
# OLE2 signature d0 cf 11 e0 a1 b1 1a e1 on every file
$ for f in *.xls; do head -c8 "$f" | xxd -p; done | grep -c d0cf11e0a1b11ae1
100
```

### Security note on the external `cf1688e` commit

An external main-control commit (`cf1688e`) purged 18 files as "non-CFB /
disguised `.xlsb`" after a malware alert. That classification came from
`file(1)` text: for these 18 valid workbooks `file` abbreviates the
description to `CDFV2 Microsoft Excel` instead of `Composite Document File
V2 ...`. All 18 carry the OLE2 magic above, and all 100 corpus files were
re-checked with magic bytes. They were restored by re-running the documented
selection; the gate itself now also rejects anything without the OLE2 magic
before invoking the converter.

The sample named in the alert
(`rde.imf.ru_..._vodootvedenie_2020.xlsb.xls`) is a ZIP-based `.xlsb`
disguised with an extra `.xls` suffix. It was never selected (it fails the
CFB check) and was deleted from the sparse clone immediately. Corpus files
are only opened by the converter, never executed.

## 3. Harness

The repository has no user-facing CLI yet (M0–M4 deliver libraries; the CLI
is M7). `tests/corpus_convert.cc` is therefore a **test-only** driver that
wires the production chain exactly as the CLI will:

```
CfbReader::Open -> ReadStream("Workbook") -> xls::ParseWorkbook -> xlsx::Write
```

It accepts `convert <in.xls> -o <out.xlsx>` and returns:

| Exit | Meaning | stdout |
| --- | --- | --- |
| 0 | converted | `WARN <sheet>: <text>` per parser warning |
| 1 | clean rejection | `REJECT <layer>: <reason>` |
| 2 | usage / local I/O failure (counted as a gate failure) | — |
| signal / timeout / other | crash | — |

`tests/corpus_smoke.py` runs every file with a 60 s per-file timeout and
classifies the result as success / warning / reject / crash. Hard gates:
corpus ≥50 files, **0 crashes**, converted rate ≥60 %. Rejections are written
one per line to `/tmp/xlscraft-corpus-report.md`, clustered by a normalized
reason (numbers and hex folded).

CTest registration:

```cmake
add_test(NAME corpus_hssf_smoke COMMAND ${Python3_EXECUTABLE}
         ${CMAKE_SOURCE_DIR}/tests/corpus_smoke.py
         $<TARGET_FILE:corpus_convert>)
set_tests_properties(corpus_hssf_smoke PROPERTIES
                     SKIP_RETURN_CODE 77
                     TIMEOUT 900)
```

When the corpus directory is absent the script exits 77 and CTest reports the
test as **Skipped**, not failed.

## 4. First baseline

Raw run:

```
$ python3 tests/corpus_smoke.py build/tests/corpus_convert
...
Summary: 100 files | success 67 | warning 0 | reject 33 | crash 0
Converted: 67/100 (67.0%)
Report: /tmp/xlscraft-corpus-report.md
PASS: 0 crashes, converted rate above the floor
```

| Result | Count | Share |
| --- | ---: | ---: |
| success | 67 | 67.0% |
| warning | 0 | 0.0% |
| reject | 33 | 33.0% |
| crash | 0 | 0.0% |
| **converted (success + warning)** | **67** | **67.0%** |

All 100 conversions finished in at most 0.01 s each; there were no hangs. Zero
warnings means no file reached the shared-formula degradation path that is
the only current `SheetEntry::warnings` producer on this corpus.

### Rejection clusters (9)

| Count | Cluster | Layer |
| ---: | --- | --- |
| 18 | unsupported formula ptg opcode | xls |
| 3 | `STRING` without a preceding string-cache `FORMULA` | xls |
| 3 | `COLINFO` column outside the BIFF8 grid | xls |
| 3 | `ptgExp` payload truncated | xls |
| 2 | no `Workbook` stream (BIFF5/7 `Book`) | cfb |
| 1 | non-finite cached number | xlsx |
| 1 | `FORMAT` string out of bounds | xls |
| 1 | `HEADER` record too short | xls |
| 1 | `FONT` name out of bounds (masked encryption) | xls |

The opcode cluster is dominated by `ptgAttr` 0x19 (6), then
`ptgName` 0x23, `ptgMemArea` 0x26, `ptgMemFunc` 0x29, `ptgAreaErr` 0x2B,
`ptgArea3d` 0x3B, array-class binary operators 0x43 (2), class-tagged
`ptgSheet` 0x5A, reserved 0x60 (2) and bare `ptgExp` 0x01 (2). Each is
recorded with its lift path in `docs/KNOWN-SIMPLIFICATIONS.md`.

### All 33 rejected files

| File | Reason |
| --- | --- |
| 13224.xls | xls: FORMULA: unsupported ptg opcode 67 |
| 14330-2.xls | xls: FORMULA: unsupported ptg opcode 25 |
| 25695.xls | xls: STRING arrives without a preceding string-cache FORMULA |
| 27272_1.xls | xls: COLINFO column is outside the BIFF8 grid |
| 27349-vlookupAcrossSheets.xls | xls: FORMULA: unsupported ptg opcode 25 |
| 27364.xls | xls: FORMULA: unsupported ptg opcode 90 |
| 30978-deleted.xls | xls: FORMULA: unsupported ptg opcode 35 |
| 37630.xls | xls: FORMULA: unsupported ptg opcode 96 |
| 42016.xls | xls: FORMULA: unsupported ptg opcode 1 |
| 43623.xls | xls: FORMULA: ptgExp truncated |
| 44297.xls | xls: FORMULA: unsupported ptg opcode 25 |
| 44636.xls | xls: COLINFO column is outside the BIFF8 grid |
| 49612.xls | xls: FORMULA: unsupported ptg opcode 67 |
| 49761.xls | xlsx: cell number is not finite |
| 49896.xls | xls: FORMULA: unsupported ptg opcode 59 |
| 53433.xls | xls: STRING arrives without a preceding string-cache FORMULA |
| 59074.xls | cfb: stream not found |
| 61045_govdocs1_626534.xls | xls: FORMAT string out of bounds |
| 61287.xls | xls: HEADER record too short |
| 64130.xls | cfb: stream not found |
| AreaErrPtg.xls | xls: FORMULA: unsupported ptg opcode 43 |
| ErrPtg.xls | xls: FORMULA: ptgExp truncated |
| IfFormulaTest.xls | xls: FORMULA: unsupported ptg opcode 25 |
| IntersectionPtg.xls | xls: FORMULA: unsupported ptg opcode 38 |
| RangePtg.xls | xls: FORMULA: unsupported ptg opcode 41 |
| SimpleWithChoose.xls | xls: FORMULA: unsupported ptg opcode 25 |
| SimpleWithFormula.xls | xls: STRING arrives without a preceding string-cache FORMULA |
| SingleLetterRanges.xls | xls: FORMULA: unsupported ptg opcode 25 |
| StringFormulas.xls | xls: FORMULA: ptgExp truncated |
| comments.xls | xls: COLINFO column is outside the BIFF8 grid |
| ex42564-elementOrder.xls | xls: FORMULA: unsupported ptg opcode 96 |
| ex45672.xls | xls: FORMULA: unsupported ptg opcode 1 |
| xor-encryption-abc.xls | xls: FONT name out of bounds |

No product code was changed: none of these rejected inputs crashed, hung, or
produced a package. One unsupported formula currently rejects an otherwise
readable workbook; that is the top candidate for the next batch (degrade to
the cached value with a warning).

## 5. CTest integration

Full suite after the change:

```
$ ctest --test-dir build --output-on-failure
...
284/287 Test #284: M4IndexTest.IndexInvertedRowRangeIsError ................. Passed
285/287 Test #285: M4GutsTest.GutsRecordIsSkipped ........................... Passed
286/287 Test #286: M4SheetTest.OrdersPrintElementsAfterSheetData ............ Passed
287/287 Test #287: corpus_hssf_smoke ....................................... Passed  0.30 sec

100% tests passed, 0 tests failed out of 287

Total Test time (real) =   4.62 sec
```

Missing-corpus skip:

```
$ XLSCRAFT_CORPUS_DIR=/tmp/does-not-exist \
    ctest --test-dir build -R corpus_hssf_smoke -V
287: POI HSSF corpus not present - skipping (download to /tmp/does-not-exist)
1/1 Test #287: corpus_hssf_smoke ................***Skipped   0.04 sec

The following tests did not run:
    287 - corpus_hssf_smoke (Skipped)
```

The 286 pre-existing gtest cases all pass; the new case is the only addition.

## 6. Limits of this baseline

- The 100 files are the smallest real-Excel samples, chosen to keep the gate
  fast. They are not a size- or feature-stratified sample; large workbooks,
  charts, pivot tables and VBA are unrepresented.
- One unfiltered pass over the 100 smallest files regardless of provenance
  scored 51 % because POI's directory mixes in `clusterfuzz-*` corrupted
  workbooks and non-Excel containers. Those are deliberately outside this
  "real-world" baseline.
- Success is measured by the converter returning a package, not by comparing
  cell values with LibreOffice. The M3 end-to-end test covers text parity on a
  synthetic workbook; corpus-level CSV parity is a later gate.

## 7. Commits

| Commit | Scope |
| --- | --- |
| `bae99bc` | baseline (286 tests) |
| `cf1688e` | external main-control commit: initial corpus smoke file |
| `e51fcb2` | test-only converter driver, magic-based corpus validation, CTest gate |
| `2dee85d` | rejection cluster ledger in KNOWN-SIMPLIFICATIONS |
| report commit | this REPORT.md rewrite (no push) |

## 8. M5 graceful-degradation re-test (2026-11-04)

After the M5 robustness batch, the same 100-file POI HSSF corpus was re-run
with the same driver and classification rules. The §4 baseline numbers above
are unchanged; this section records the new result.

```
$ cmake --build build -j 2
[100%] Built target m4_sheet_test

$ ctest --test-dir build --output-on-failure
100% tests passed, 0 tests failed out of 305

$ python3 tests/corpus_smoke.py build/tests/corpus_convert
Summary: 100 files | success 70 | warning 21 | reject 9 | crash 0
Converted: 91/100 (91.0%)
PASS: 0 crashes, converted rate above the floor
```

| Result | Baseline (§4) | M5 | Delta |
| --- | ---: | ---: | ---: |
| converted (success + warning) | 67 | 91 | +24 |
| clean reject | 33 | 9 | -24 |
| crash | 0 | 0 | 0 |

Remaining rejection clusters:

| Count | Reason |
| ---: | --- |
| 2 | `xls: SHRFMLA column is outside the BIFF8 grid` |
| 2 | `cfb: stream not found` (BIFF5/7 `Book`, out of scope) |
| 1 | `xls: ARRAY range is inverted` |
| 1 | `xls: FORMAT string out of bounds` |
| 1 | `xls: HEADER record too short` |
| 1 | `xls: SHRFMLA range is inverted` |
| 1 | `xls: workbook is encrypted (FILEPASS); decryption is not supported` |

The 21 converted-with-warning files use the new degradation paths:
unsupported RPN tokens keep their cached value, orphan cached `STRING`
records are skipped, out-of-grid `COLINFO` records are ignored, and NaN/Inf
numbers become `#NUM!`. Warnings are counted as converted by the gate. The
net lift is +24 rather than the sum of the cluster sizes because the
clusters overlap: a file that previously rejected on an unsupported formula
could only then reveal an orphan `STRING` or a non-finite cached value.

Commits in this batch (local, not pushed):

| Commit | Scope |
| --- | --- |
| `bb26d49` | `fix(M5)`: degrade unsupported formula tokens to cached values |
| `f4adb27` | `fix(M5)`: skip orphan cached STRING records with a warning |
| `4e8506a` | `fix(M5)`: ignore out-of-grid COLINFO ranges with a warning |
| `08d9ec5` | `fix(M5)`: map non-finite numbers to `#NUM!` instead of rejecting |
| `8c25f4f` | `fix(M5)`: detect FILEPASS before parsing encrypted records |

## 9. M5 fix round (2026-11-04, after review of `ecce772..2c720a4`)

Baseline: `2c720a4`. Five review findings were fixed; the remaining
cached-STRING/Continue limitation was recorded in
`docs/KNOWN-SIMPLIFICATIONS.md` without a code change.

- FORMULA cached results now decode from `FormulaValue` ([MS-XLS]
  §2.5.133), not from grbit bits: string/bool/error/blank-string when
  `fExprO == 0xFFFF`, Xnum otherwise.
- `PtgAttrSum` is no longer skipped: it fails the text render and the cell
  keeps its cached value instead of emitting a formula with SUM dropped.
- `ptgAreaErr` consumes its full 8-byte payload (AreaErrPtg size 9);
  `ptgRefErr` stays at 4.
- An unresolved ptgExp member is written with its cached value only, never
  with the master reference as `<f>`.
- Per-sheet detailed warnings are capped at 64; overflow appends one
  `N more warnings suppressed` line.

Verification:

```
$ cmake --build build -j 2
[100%] Built target m3_rpn_test

$ ctest --test-dir build --output-on-failure
100% tests passed, 0 tests failed out of 311

$ clang-format --dry-run --Werror (src/ tests/)
format: clean

$ git diff -- src/cfb src/base | wc -l
0
```

Corpus re-run against the same 100 POI HSSF files:

```
$ python3 tests/corpus_smoke.py build/tests/corpus_convert
Summary: 100 files | success 73 | warning 18 | reject 9 | crash 0
Converted: 91/100 (91.0%)
PASS: 0 crashes, converted rate above the floor
```

| Result | §8 (M5) | §9 (fix round) | Delta |
| --- | ---: | ---: | ---: |
| success | 70 | 73 | +3 |
| warning | 21 | 18 | -3 |
| clean reject | 9 | 9 | 0 |
| crash | 0 | 0 | 0 |
| converted (success + warning) | 91 | 91 | 0 |

The warning set changed rather than the converted rate: `44297.xls`,
`AreaErrPtg.xls` and `SingleLetterRanges.xls` now warn because their
`PtgAttrSum` formula is no longer silently rendered without SUM, while the
FormulaValue fix removes spurious cached-value degradations from formulas
whose string/bool/error result had been read as a double. Remaining rejects
are the same clusters as §8.

Commits in this round (local, not pushed):

| Commit | Scope |
| --- | --- |
| `0159867` | `fix(M5)`: correct formula cache decoding and degradation paths |
| (this commit) | `docs`: register the cached-STRING Continue limit and this report |
