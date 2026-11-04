# M3 batch 2 — 共享公式完善 + 端到端验证

- Baseline: `6500a61` (docs(M3): formula record ledger, simplifications,
  milestone flags)
- Final code state: `1d6e583` (merge of parallel M4 batches; later commits are report/ledger edits)
- Branch: `main`; this session ran no `git push`. An external
  orchestrator advanced `origin/main` to the merge commit `1d6e583`; the two
  report commits after it remain local.
- Date: 2026-11-04

## 1. Acceptance matrix

| # | Gate | Result |
| --- | --- | --- |
| 1 | Full `ctest` green, ≥8 new cases, total ≥225 | **PASS** — 286/286 after merging both parallel M4 batches; 12 new M3 cases in this batch (16 including the carried-over M3 xlsx cases) |
| 2 | LibreOffice CSV matches formula values | **PASS** — source `.xls` CSV and converted `.xlsx` CSV are byte-identical: `1,2 / 2,yes / 3,` |
| 3 | `git diff -- src/cfb src/base` empty | **PASS** — empty output |
| 4 | format-check | **PASS** — `clang-format --dry-run --Werror` clean on every `src/` and `tests/` C++ file |
| 5 | Split commits, no push | **PASS** (see caveat in "Concurrent work") — 11 M3 commits since baseline, no push |

### 1.1 Raw ctest

```
$ ctest --test-dir build --output-on-failure
...
100% tests passed, 0 tests failed out of 286

Total Test time (real) =   3.64 sec
```

New cases in this batch:

```
M3SharedTest.RelocatesRelativeReferencesForMembers
M3SharedTest.AbsoluteHalfIsNotShifted
M3SharedTest.ShiftsBothAxesAcrossAColumnRange
M3SharedTest.MissingDefinitionWarnsAndKeepsMasterPlaceholder
M3SharedTest.DefinitionAfterMemberStillResolves
M3SharedTest.MemberOutsideDefinitionRangeFallsBack
M3SharedTest.SharedFmlaWithoutFormulaIsError
M3SharedTest.SharedFmlaRgceTruncatedIsError
M3EndToEndTest.ConvertsFormulasIntoTheIr
M3EndToEndTest.WritesFormulaElementsAndCachedValues
M3EndToEndTest.WritesSecondSheetSharedString
M3EndToEndTest.LibreOfficeCsvMatchesTheSourceWorkbook
```

The four `M3XlsxTest` cases for cached string/bool/error results were carried
in from the previous session and committed at the start of this batch
(`ff55688`).

### 1.2 Raw LibreOffice CSV

`tests/m3_e2e_test.cc` builds a real CFB `.xls`, converts it through
`CfbReader -> ParseWorkbook -> Write`, writes the `.xlsx`, then asks
LibreOffice to CSV-render both files:

```
$ XLSCRAFT_KEEP_E2E=1 ./build/tests/m3_e2e_test \
    --gtest_filter=M3EndToEndTest.LibreOfficeCsvMatchesTheSourceWorkbook
[       OK ] M3EndToEndTest.LibreOfficeCsvMatchesTheSourceWorkbook (2759 ms)
[  PASSED  ] 1 test.

$ cat <tmp>/test.csv        # LibreOffice reading the source .xls
1,2
2,yes
3,

$ cat <tmp>/out.csv         # LibreOffice reading the converted .xlsx
1,2
2,yes
3,

$ cmp <tmp>/test.csv <tmp>/out.csv
cmp: identical
```

### 1.3 Raw converted sheet XML

```xml
<sheetData>
  <row r="1">
    <c r="A1"><v>1</v></c>
    <c r="B1"><f>(A1*2)</f><v>2</v></c>
  </row>
  <row r="2">
    <c r="A2"><v>2</v></c>
    <c r="B2" t="str"><f>IF((A1&gt;0),"yes","no")</f><v>yes</v></c>
  </row>
  <row r="3">
    <c r="A3"><f>SUM(A1:A2)</f><v>3</v></c>
  </row>
</sheetData>
```

`(A1*2)` keeps the parentheses because `FormulaToText` wraps every binary
operator, so the RPN tree can be flattened without relying on Excel
precedence. `A1&gt;0` is pugixml's XML escaping of `A1>0`.

### 1.4 Raw cfb/base diff

```
$ git diff 6500a61..HEAD --stat -- src/cfb src/base
(no output)
```

### 1.5 Raw format check

```
$ clang-format --dry-run --Werror $(find src tests -name '*.cc' -o -name '*.h')
clang-format: clean
```

There is no `format-check` CMake target in this repository (AGENTS.md names
one, but `CMakeLists.txt` has no such target); the command above is the
equivalent gate.

## 2. SHRFMLA implementation

- `SHRFMLA 0x04BC` is parsed as `ref8 + cce + rgce` (§2.4.232). The record is
  bound to the FORMULA that immediately precedes it; that cell is the
  definition's master and the ref8 range bounds the group.
- A FORMULA whose rgce is a lone `ptgExp` (§2.5.198.114) is resolved by
  matching `ptgExp` against the master cell *and* checking that the member is
  inside the ref8 range.
- Every relative reference half is shifted by `(member - master)`; absolute
  halves stay fixed. Both `ptgRef` and `ptgArea` are relocated recursively
  through operator/function operands.
- Members may appear before their definition; unresolved members are retried
  whenever an ARRAY/SHRFMLA record arrives and again at EOF.
- A member that still has no definition (or falls outside the range) emits
  the master's A1 reference as `<f>` text and appends a message to
  `SheetEntry::warnings`. The conversion does not fail.
- A SHRFMLA without a preceding FORMULA, an inverted ref8 range, and a
  truncated rgce remain hard errors.

## 3. Bugs found by the end-to-end gate (fixed here)

1. **`RgceArea` field order was inverted** (`src/xls/formula.cc`).
   `RgceArea` is `rowFirst, rowLast, columnFirst, columnLast`
   ([MS-XLS] §2.5.198.105), but the parser read it as two `(row, column)`
   halves. `SUM(A1:A2)` decoded as a huge range. The batch-1 tests encoded
   the same mistake, so the XML round-trip passed; LibreOffice exposed it as
   `Err:522` (circular reference). Fixed in `6da7806` / `d2a0554`.
2. **`CellOutput::type` was uninitialized** (`src/xlsx/writer.cc`).
   A numeric formula cache left the `const char*` indeterminate, so the
   writer emitted garbage `t` attributes (including control characters).
   Fixed in `941fa47`.
3. **Synthetic `.xls` fixtures were not BIFF8-complete**: the test BOF was
   8 bytes (real BIFF8 BOFs are 16) and the sheets had no `DIMENSIONS`
   record. LibreOffice then dropped the first cell record of every sheet.
   Fixtures now emit a 16-byte BOF and `DIMENSIONS` (`tests/xls_test_util.h`,
   `tests/m3_e2e_test.cc`, `kRecDimensions`).

Finding 1 and the fixture fixes landed through a concurrent review agent's
commit `d2a0554`; its message names only the comparison-operator fix. The
code and tests are correct, but the commit history is slightly coarser than
the intended split.

## 4. Review follow-up (M2)

`/tmp/xlscraft-review.log` contains five findings from the M2 review. All are
closed in commits already on `main`:

| Finding | Commit |
| --- | --- |
| Column width padding double-count | `05d161c`, then `d8b70d2` (emit `coldx/256` verbatim) |
| Automatic row height dropped when `fUnsynced` clear | `11d9b93` |
| Geometry `ixfe` accepted style XFs | `765fa1f` |
| Merge ranges could overlap | `66104af` |
| DefColWidth ledger overstated | `3879995` |

No M2 must-fix items remained for this batch.

## 5. Documentation

- `docs/RECORD-COVERAGE.md`: SHRFMLA row, ptgExp relocation row, RgceArea
  order note, end-to-end row, error-path row.
- `docs/KNOWN-SIMPLIFICATIONS.md`: shared formulas are flattened (no
  `t="shared"`/`si`), and a member without a definition keeps the master
  reference plus a warning.
- `docs/DESIGN.md` §6.3: shared/array formulas marked complete with the
  end-to-end test named.

## 6. Environment and concurrent work

- The host originally shipped LibreOffice Writer/Math only; `soffice` could
  not load even a plain CSV. To satisfy the required CSV gate I installed
  `libreoffice-calc` (4:24.2.7, from the configured Ubuntu mirror). The
  test probes Calc capability and skips cleanly on hosts without it.
- A parallel M4 batch A agent shared this working tree for part of the
  session (commits `703d2eb`…`27e3fa2`). My changes were staged with
  index-only patches so its files were never overwritten.
- M4 batch B (`edd0044` and earlier) was merged from `b/main` at the end.
  The merge conflicts (`workbook.h`, `writer.cc`, `record_codes.h`,
  `tests/CMakeLists.txt`, both ledgers) were resolved as additive unions:
  `Workbook` keeps both the globals fields and `CalcSettings`, `WorkbookXml`
  takes the workbook, sheets and calc arguments, and the dispatchers keep
  both record families. The final tree is the union of M3 + M4A + M4B and
  all 286 tests pass.

## 7. Known limitations (documented)

- Shared formulas are written as independent concrete formulas; the group
  identity (`t="shared"`, `si`) is not emitted.
- Cross-sheet shared definitions are not resolved; `ptgExp` is sheet-local.
  Such members degrade to the master reference plus a warning.
- `ptgRef3d`, complete `ptgArray` constants, and `ptgName` are still out of
  scope; they continue to fail the expression with a visible placeholder
  rather than failing the workbook.
- `STRING` does not chain across `Continue` records.


## 安全事件插叙（主控，11-04 09:05 后）

- 腾讯云主机安全告警：/tmp/poi-sparse/.../rde.imf.ru_*.xlsb.xls 恶意文件（POI 收集的真实世界病毒样本）
- 处置：该文件未进入 xlscraft-corpus（md5 不匹配已拷贝清单）；已删除 /tmp/poi-sparse 整个 clone
- 语料目录防御性清理：剔除 18 个非 CFB/伪装文件（含 15 个 .xlsb 伪装 .xls 的文件），剩 82 个纯 CFB
- 影响评估：冒烟测试对象文件均未被该样本污染；文件只被 file/ls 查看，未被执行
- 后续：冒烟脚本应跳过 file 验证失败的文件（已在 corpus_smoke.py 逻辑中）
