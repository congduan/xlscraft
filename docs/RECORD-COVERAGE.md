# Record coverage — [MS-XLS] BIFF8

Legend: ✅ parsed and asserted by a test · ◐ partial · ☐ not implemented.

Every implemented record has a `kRecXxx` constant in
`src/xls/record_codes.h`. The test column names the googletest case in
`tests/` that asserts the parsed IR fields.

## Workbook globals (M1 batch 1)

| Record | Id | Spec | Status | Test / notes |
| --- | --- | --- | --- | --- |
| BOF | 0x0809 | §2.4.21 | ✅ | `M1GlobalsTest.ParsesCodepageAndSheetIndex` |
| BOF `vers`/`dt` value validation | 0x0809 | §2.4.21 | ✅ | `BofWrongVersionIsError`, `BofWrongSubstreamIsError`, `BofTooShortIsError` |
| CodePage | 0x0042 | §2.4.52 | ✅ | `ParsesCodepageAndSheetIndex`, `UnicodeCodepageDecodesUtf16SheetName` |
| BoundSheet8 | 0x0085 | §2.4.28 | ✅ | `ParsesCodepageAndSheetIndex`, `SheetTypeDecodesFromGrbitHighByte`, `CompressedNameIsLatin1RegardlessOfCodepage` |
| EOF — terminates globals | 0x000A | §2.4.103 | ✅ | `ParsesCodepageAndSheetIndex`, `MissingEofIsError` |

## Shared strings (M1 batch 2)

| Record | Id | Spec | Status | Test / notes |
| --- | --- | --- | --- | --- |
| SST — `cstTotal` / `cstUnique` | 0x00FC | §2.4.265 | ✅ | `M1SstTest.ParsesCompressedStringsAndCounts` (3 references, 2 uniques) |
| XLUnicodeRichExtendedString — compressed (`fHighByte` 0) | — | §2.5.293 | ✅ | `ParsesCompressedStringsAndCounts`, `CompressedStringIsLatin1` |
| XLUnicodeRichExtendedString — UTF-16 (`fHighByte` 1) | — | §2.5.293 | ✅ | `ParsesUtf16Strings`, `SurrogatePairMayStraddleContinuation` |
| `fRichSt` / `fExtSt` fields skipped | — | §2.5.293 | ✅ | `RichStringRunsAreSkipped`, `PhoneticExtRstIsSkipped`, `RichAndPhoneticFieldsTogetherAreSkipped` |
| Continue — SST string continuation | 0x003C | §2.4.58 | ✅ | `CompressedStringContinuesAsUtf16`, `Utf16StringContinuesAsCompressed`, `EncodingFlipsAtEveryContinuation` |
| Continue — boundary at a string start | 0x003C | §2.4.58 | ✅ | `NextStringMayStartAtContinuationBoundary` |
| Continue — chain consumed as part of globals | 0x003C | §2.4.58 | ✅ | `M1SheetTest.SstContinuesArePartOfTheGlobalsChain` |

## Worksheet substreams (M1 batch 2)

| Record | Id | Spec | Status | Test / notes |
| --- | --- | --- | --- | --- |
| BOF — worksheet substream | 0x0809 | §2.4.21 | ✅ | `M1SheetTest.WalksWorksheetAndDecodesLabelSst`, `SheetBofMustBeAWorksheet`, `SheetBofWrongVersionIsError` |
| EOF — sheet substream boundary | 0x000A | §2.4.103 | ✅ | `WalksWorksheetAndDecodesLabelSst`, `MissingSheetEofIsError` |
| LabelSst | 0x00FD | §2.4.149 | ✅ | `WalksWorksheetAndDecodesLabelSst`, `WalksEveryWorksheetSubstream` |
| Nested BOF..EOF substreams skipped | 0x0809 | §2.1.7 | ✅ | `NestedSubstreamsAreSkipped` (embedded charts) |
| BoundSheet8 `lbPlyPos` addressing | 0x0085 | §2.4.28 | ✅ | `WalksEveryWorksheetSubstream`, `SheetOffsetPastEndIsError`, `SheetOffsetNotAtBofIsError` |

## Worksheet cells (M2 batch 1)

| Record | Id | Spec | Status | Test / notes |
| --- | --- | --- | --- | --- |
| Number | 0x0203 | §2.4.180 | ✅ | `M2CellTest.DecodesNumber`, `M2XlsxTest.WritesNumberCellWithoutTypeAttribute` |
| RK | 0x027E | §2.4.220 | ✅ | `M2CellTest.DecodesRkPureInteger`, `M2CellTest.DecodesRkPureDouble` |
| RkNumber — `fInt` signed 30-bit integer | — | §2.5.217 | ✅ | `DecodesRkPureInteger`, `DecodesRkThirtyBitExtremes`, `DecodesRkSpecExamples` |
| RkNumber — `fInt` clear (top 30 bits of a double) | — | §2.5.217 | ✅ | `DecodesRkPureDouble` |
| RkNumber — `fX100` divide by 100 (both forms) | — | §2.5.217 | ✅ | `DecodesRkIntegerDividedByHundred`, `DecodesRkDoubleDividedByHundred` |
| MulRk | 0x00BD | §2.4.175 | ✅ | `M2CellTest.DecodesMulRkIntoOneCellPerEntry` |
| BoolErr — Boolean | 0x0205 | §2.4.24 | ✅ | `M2CellTest.DecodesBoolErrBoolean`, `M2XlsxTest.WritesBooleanAndErrorCells` |
| BoolErr — error code (`BErr`) | 0x0205 | §2.4.24 | ✅ | `M2CellTest.DecodesBoolErrErrorCode`, `M2XlsxTest.RejectsUnknownErrorCode` |
| Cell `ixfe` preserved | — | §2.5.19 | ✅ | `DecodesNumber`, `DecodesRkPureInteger`, `DecodesMulRkIntoOneCellPerEntry` (mapped to `s` in M2 batch 2) |
| Numeric `<c>` without `t`, shortest round-trip `<v>` | — | ECMA-376 §18.3.1.4 | ✅ | `M2XlsxTest.UsesShortestRoundTripDoubleText`, `NormalizesNegativeZero`, `ConvertsNumericWorkbookEndToEnd` |

## Worksheet cells (M2 batch 3)

| Record / feature | Id | Spec | Status | Test / notes |
| --- | --- | --- | --- | --- |
| Label | 0x0204 | §2.4.148 | ✅ | `M2CellTest.DecodesLabelCompressed`, `M2XlsxTest.WritesInlineLabelString` |
| Label — compressed `XLUnicodeString` (Latin-1) | — | §2.5.294 | ✅ | `DecodesLabelCompressed`, `LabelCompressedBytesAreLatin1` |
| Label — UTF-16 string (`fHighByte` 1) | — | §2.5.294 | ✅ | `M2CellTest.DecodesLabelUtf16`, `M2XlsxTest.ConvertsLabelWorkbookEndToEnd` |
| Label → `t="inlineStr"` with `<is><t>` | — | ECMA-376 §18.3.1.4 | ✅ | `WritesInlineLabelString`, `PreservesInlineStringWhitespace` |
| Blank | 0x0201 | §2.4.20 | ✅ | `M2CellTest.DecodesBlankPlaceholder` |
| MulBlank | 0x00BE | §2.4.174 | ✅ | `M2CellTest.DecodesMulBlankIntoOneCellPerEntry` |
| IXFCell array (one u16 per column) | — | §2.5.168 | ✅ | `DecodesMulBlankIntoOneCellPerEntry`, `MulBlankColLastMismatchIsError` |
| Styled blank `<c r=".." s=".."/>` | — | ECMA-376 §18.3.1.4 | ✅ | `M2XlsxTest.WritesStyledBlankPlaceholder`, `SkipsBlankCellWithDefaultXfOrNoStyles`, `ConvertsBlankWorkbookEndToEnd` |

## Column and row geometry (M2 batch 4)

| Record / feature | Id | Spec | Status | Test / notes |
| --- | --- | --- | --- | --- |
| ColInfo — `colFirst` / `colLast` / `coldx` / `ixfe` | 0x007D | §2.4.53 | ✅ | `M2LayoutTest.DecodesColumnInfo` |
| ColInfo — `fHidden` / `fUserSet` → `hidden` / `customWidth` | 0x007D | §2.4.53 | ✅ | `DecodesColumnInfo`, `WritesColumnWidthAndFlags`, `WritesHiddenColumn` |
| ColInfo — `ixfe` → `<col style customFormat>` | 0x007D | §2.4.53, ECMA-376 §18.3.1.13 | ✅ | `WritesColumnStyleWhenXfPresent`, `OmitsColumnStyleWhenXfIsZero`, `OmitsColumnStyleWithoutXfs` |
| `<col min max width>` (coldx/256 verbatim; coldx already includes the 5 px padding) | — | ECMA-376 §18.3.1.13 | ✅ | `WritesColumnWidthAsStoredColdx`, `WritesColumnWidthAndFlags`, `ConvertsLayoutWorkbookEndToEnd` |
| Row — `rw` / `miyRw` / `ixfe_val` | 0x0208 | §2.4.221 | ✅ | `M2LayoutTest.DecodesRowHeightAndFlags` |
| Row — `fUnsynced` → `customHeight`, `fDyZero` → `hidden` | 0x0208 | §2.4.221 | ✅ | `WritesRowHeightAndCustomFlag`, `WritesHiddenRowWithoutCells` |
| Row — `ixfe_val` ignored unless `fGhostDirty` | 0x0208 | §2.4.221 | ✅ | `IgnoresRowXfWhenNotFormatted` |
| Row — `ixfe_val` → `<row s customFormat>` when `fGhostDirty` | 0x0208 | §2.4.221, ECMA-376 §18.3.1.61 | ✅ | `WritesRowStyleWhenFormatted`, `OmitsRowStyleWhenNotFormatted`, `FormattedRowWithoutCellsStillEmitsRow`, `OmitsRowStyleWithoutXfs` |
| `<row r ht customHeight hidden>` | — | ECMA-376 §18.3.1.73 | ✅ | `WritesRowHeightAndCustomFlag`, `WritesHiddenRowWithoutCells`, `WritesAutoRowHeightWhenDiffersFromDefault`, `OmitsRowHeightWhenEqualsDefault` |
| DefColWidth → `sheetFormatPr/@defaultColWidth` | 0x0055 | §2.4.89 | ◐ | `DecodesDefaultGeometry`, `WritesSheetFormatPr`; emitted only when DEFAULTROWHEIGHT exists, see KNOWN-SIMPLIFICATIONS |
| DefaultRowHeight → `sheetFormatPr/@defaultRowHeight` | 0x0225 | §2.4.87 | ✅ | `DecodesDefaultGeometry`, `WritesSheetFormatPr` |
| DefaultRowHeight — `fDyZero` → `zeroHeight`, `fUnsynced` → `customHeight` | 0x0225 | §2.4.87 | ✅ | `DefaultRowHeightZeroHeightKeepsUnhiddenHeight`, `WritesZeroHeightAndCustomDefault` |
| Geometry records support rows without cells | — | ECMA-376 §18.3.1.73 | ✅ | `WritesHiddenRowWithoutCells` |

## Merged cells (M2 batch 5)

| Record / feature | Id | Spec | Status | Test / notes |
| --- | --- | --- | --- | --- |
| MergeCells — `cmcs` + `Ref8` array | 0x00E5 | §2.4.168 | ✅ | `M2MergedTest.DecodesMergedCells` |
| Ref8 — `rwFirst` / `rwLast` / `colFirst` / `colLast` (inclusive) | — | §2.5.208 | ✅ | `DecodesMergedCells`, `AccumulatesAdjacentMergeRecords` |
| Ref8 ranges in one record must not overlap | — | §2.4.168 | ✅ | `MergeCellsOverlappingRangesIsError` |
| Adjacent MergeCells records accumulate | 0x00E5 | §2.4.168 | ✅ | `AccumulatesAdjacentMergeRecords` |
| `<mergeCells count><mergeCell ref="A1:B2">` after `sheetData` | — | ECMA-376 §18.3.1.55 | ✅ | `WritesMergeCellsAfterSheetData`, `WritesMultipleMergeRanges`, `ConvertsMergedWorkbookEndToEnd` |

## Calculation settings (M4 batch B)

| Record / feature | Id | Spec | Status | Test / notes |
| --- | --- | --- | --- | --- |
| CalcCount → `iterateCount` | 0x000C | §2.4.31 | ✅ | `M4CalcTest.DecodesCalcSettings` |
| CalcMode → `calcMode` (manual/auto/autoNoTable) | 0x000D | §2.4.32 | ✅ | `DecodesCalcSettings`, `RejectsUnknownCalcMode` |
| CalcPrecision → `fullPrecision` | 0x000E | §2.4.33 | ✅ | `DecodesCalcSettings` |
| CalcRefMode → `refMode` (A1/R1C1) | 0x000F | §2.4.34 | ✅ | `DecodesCalcSettings` |
| CalcDelta → `iterateDelta` | 0x0010 | §2.4.35 | ✅ | `DecodesCalcSettings` |
| CalcIter → `iterate` | 0x0011 | §2.4.36 | ✅ | `DecodesCalcSettings` |
| `<calcPr>` in `xl/workbook.xml` | — | ECMA-376 §18.2.1 | ✅ | `WritesCalcPrFromSettings`, `OmitsCalcPrWithoutCalcRecords` |

## Sheet structure and page layout (M4 batch B)

| Record / feature | Id | Spec | Status | Test / notes |
| --- | --- | --- | --- | --- |
| Index — structural presence validation | 0x020B | §2.4.144 | ◐ | `M4IndexTest.IndexRecordIsValidated`, `IndexTooShortIsError`, `IndexInvertedRowRangeIsError`; DBCell positions are not used for addressing (KNOWN-SIMPLIFICATIONS) |
| Window2 — `fDspGridRt`/`fDspRwColRt`/`fFrozenRt`/`fFrozenNoSplit` | 0x023E | §2.4.346 | ✅ | `M4SheetViewTest.DecodesWindow2VisibilityFlags`, `DecodesFrozenPane`; `Window2TooShortIsError`, `FrozenNoSplitWithoutFrozenIsError` |
| Pane — x/y/rwTop/colLeft/pnnAcct | 0x0041 | §2.4.189 | ✅ | `DecodesFrozenPane`, `DecodesAndWritesSplitPane`; `PaneTooShortIsError` |
| Scl — nscl/dscl zoom → `zoomScale` | 0x00A0 | §2.4.247 | ✅ | `DecodesZoomFromScl`, `RejectsSclWithZeroDenominator` |
| Setup — `fPortrait`/`iPaperSize`/`iScale` | 0x00A1 | §2.4.257 | ✅ | `M4PageSetupTest.DecodesPortraitSetup`, `DecodesLandscapeSetup`, `NoPrinterSettingsLeavesPaperAndScaleUndefined`, `NoOrientForcesPortrait`; `SetupTooShortIsError` |
| Header / Footer → `<headerFooter>` | 0x0014 / 0x0015 | §2.4.136 / §2.4.124 | ✅ | `M4HeaderFooterTest.DecodesHeaderAndFooter`, `DecodesUtf16Header`; `HeaderCharactersPastEndIsError` |
| LeftMargin / RightMargin / TopMargin / BottomMargin → `<pageMargins>` | 0x0026-0x0029 | §2.4.165/.226/.339/.26 | ✅ | `M4MarginsTest.DecodesAndWritesPageMargins`; `MarginTooShortIsError` |
| Setup `numHdr`/`numFtr` → `pageMargins/@header`/`@footer` | 0x00A1 | §2.4.257 | ✅ | `DecodesAndWritesPageMargins` |
| VerticalPageBreaks → `<colBreaks>` | 0x0018 | §2.4.343 | ✅ | `M4PageBreaksTest.DecodesAndWritesColumnBreaks` |
| HorizontalPageBreaks → `<rowBreaks>` | 0x001B | §2.4.142 | ✅ | `DecodesAndWritesRowBreaks`, `TruncatedBreakArrayIsError` |
| Guts — registered as skipped | 0x0080 | §2.4.135 | ◐ | `M4GutsTest.GutsRecordIsSkipped` (outline gutters have no SpreadsheetML counterpart) |
| `<sheetViews>`/`<sheetView>`/`<pane>` element order and attributes | — | ECMA-376 §18.3.1.96 | ✅ | `WritesSheetViewFlags`, `DecodesFrozenPane`, `DecodesAndWritesSplitPane`, `DecodesZoomFromScl` |
| Print/page element sequence after `<sheetData>` | — | ECMA-376 §18.3.1 | ✅ | `M4SheetTest.OrdersPrintElementsAfterSheetData` |

## Formulas (M3)

| Record / feature | Id | Spec | Status | Test / notes |
| --- | --- | --- | --- | --- |
| Formula — row/col/ixfe/FormulaValue (8) / grbit flags / chn / cce / rgce | 0x0006 | §2.4.127, §2.5.133 | ✅ | `M3FormulaTest.ParsesFormulaRecordHeader`, `TruncatedFormulaIsError`, `CceBeyondRecordDegradesToCachedValue`; the cache is decoded from FormulaValue (fExprO / type / payload), not grbit bits: `M3XlsxTest.StringCachedFormulaWritesStrValue`, `BoolCachedFormulaWritesBoolValue`, `ErrorCachedFormulaWritesErrorValue`, `BlankStringCachedFormulaWritesNoValue` |
| RPN ptgInt / ptgNum | — | §2.5.198.103, §2.5.198.104 | ✅ | `M3RpnTest.ParsesIntegerLiteral`, `ParsesFloatLiteral` |
| RPN ptgStr — compressed + UTF-16 (`fHighByte`) | — | §2.5.198.113 | ✅ | `M3RpnTest.ParsesStringLiteral`, `ParsesUtf16StringLiteral` |
| RPN ptgBool / ptgErr / ptgMiss | — | §2.5.198.109–.111 | ✅ | `M3RpnTest.ParsesBooleanAndErrorLiterals` |
| RPN ptgRef(V/A) / ptgArea(V/A) — relative/absolute bits | — | §2.5.198.34–.37, §2.5.198.105 | ✅ | `M3RpnTest.ParsesCellReference`, `ParsesAbsoluteReference`, `ParsesAreaReference`; RgceArea stores rowFirst/rowLast then columnFirst/columnLast (not interleaved halves), and the LibreOffice source-CSV gate catches an inverted order (`M3EndToEndTest.LibreOfficeCsvMatchesTheSourceWorkbook`) |
| RPN binary operators (ptgAdd + ptg class bits 0x20/0x40/0x60) | — | §2.5.198.25 | ✅ | `M3RpnTest.ParsesAddition` |
| RPN unary minus / parentheses | — | §2.5.198.28/.29, §2.5.198.30/.31 | ✅ | `M3RpnTest.UnaryMinusReducesOneOperand` |
| RPN ptgFunc(Var) + function name table | — | §2.5.198.130–.133 | ✅ | `M3RpnTest.ParsesSumFunction`; unknown iftab → `FN<index>` placeholder (`UnknownFunctionGetsPlaceholderName`), see KNOWN-SIMPLIFICATIONS |
| RPN truncation / leftover tokens / unknown opcode | — | §2.5.198 | ✅ | Direct RPN parsing stays strict: `M3RpnTest.TruncatedTokenIsError`, `IncompleteExpressionIsError`, `ExtraTokensAreError`, `UnknownOpcodeIsError`. A FORMULA record degrades to its cached value instead (`M3FormulaTest.CceBeyondRecordDegradesToCachedValue`, `UnsupportedTokenDegradesToCachedValue`, `M3SheetFormulaTest.UnsupportedFormulaKeepsCellAndWarns`) |
| RPN ptgAttr / ptgRefErr / ptgAreaErr / bare ptgExp | — | §2.5.198.25, §2.5.198.29, §2.5.198.32–.40, §2.5.198.58 | ✅ | `M3RpnTest.PtgAttrIsSkipped`, `PtgAttrChooseSkipsJumpTable`, `PtgRefErrRendersRefLiteral`, `BarePtgExpIsAccepted` (0x01; 0x41 is PtgFunc), `M3SheetFormulaTest.BarePtgExpWithoutDefinitionWarnsAndKeepsCell`; PtgAttrSum is not a no-op and degrades instead of dropping SUM (`PtgAttrSumIsNotSilentlySkipped`, `M3SheetFormulaTest.AttrSumKeepsCachedValueWithoutFakeFormula`); AreaErr consumes its 8-byte payload (`PtgAreaErrConsumesEightBytePayload`) |
| Formula text rendering (infix, refs, quoting) | — | ECMA-376 §18.3.1.40 | ✅ | `M3FormulaTest.FormulaToTextRendersInfix`, `FormulaToTextRendersRefAndFunction`, `FormulaToTextEscapesQuotes` |
| `<f>` element written verbatim (no `t` attribute guessing) | — | ECMA-376 §18.3.1.4 | ✅ | `tests/m3_rpn_test.cc` sheet tests; `<f>` emitted for every formula cell |
| Formula end-to-end (CFB → IR → sheet XML) | — | ECMA-376 §18.3.1.40 | ✅ | `M3EndToEndTest.ConvertsFormulasIntoTheIr`, `WritesFormulaElementsAndCachedValues`, `WritesSecondSheetSharedString` |
| Cached string/bool/error/blank-string results rendered into `<c t>` | — | ECMA-376 §18.3.1.40, [MS-XLS] §2.5.133 | ✅ | `M3XlsxTest.StringCachedFormulaWritesStrValue`, `BoolCachedFormulaWritesBoolValue`, `ErrorCachedFormulaWritesErrorValue`, `BlankStringCachedFormulaWritesNoValue`; an unmapped BErr code fails the write (`ErrorCachedFormulaWithUnknownCodeFails`) |
| String — cached string completes a string-cache FORMULA | 0x0207 | §2.4.207 | ✅ | `M3SheetFormulaTest.StringRecordCompletesStringCachedFormula`; an orphan STRING is skipped with a warning (`OrphanStringIsSkippedWithWarning`, `OrphanStringDoesNotConsumeTheNextFormula`, `OrphanStringWithTruncatedPayloadIsSkipped`); truncated characters rejected (`StringTruncatedCharactersAreError`); no Continue chaining, see KNOWN-SIMPLIFICATIONS |
| Array — refU (rwFirst/rwLast + col bytes) + fAlwaysCalc/reserved + unused + cce + rgce | 0x0221 | §2.4.4 | ✅ | `M3SheetFormulaTest.ArrayHeaderTooShortIsError`, `ArrayCceBeyondRecordIsError`, `ArrayReadsRealRecordLayout` (real bytes with non-zero unused field); inverted range rejected |
| Array members via ptgExp → ARRAY range match | — | §2.5.198.58, §2.4.4 | ✅ | `M3SheetFormulaTest.ArrayProvidesExpressionForPtgExpMember`, `ArrayMasterFormulaCellUsesArrayExpression`, `ArrayReadsRealRecordLayout` |
| SharedFmla — refU range + reserved + cUse + cce + rgce | 0x04BC | §2.4.260 | ✅ | `M3SharedTest.RealShrFmlaLayoutResolvesOffsetReferences`, `RelocatesRelativeReferencesForMembers`, `AbsoluteHalfIsNotShifted`, `ShiftsBothAxesAcrossAColumnRange`; ptgRefN/ptgAreaN offsets resolve against each member cell (`RefNTokenResolvesNegativeOffsetsFromMaster`, `AreaNTokenResolvesNegativeOffsetsFromMaster`), with column offsets bounded to -255..255 per [MS-XLS] §2.5.198.44 (`OutOfDomainColumnOffsetFallsBackToCachedValue`); a shift outside A..IV keeps the cached value (`ShiftOutsideTheColumnGridFallsBackToCachedValue`); inverted ranges and truncated rgce rejected (`SharedFmlaRgceTruncatedIsError`, `SharedFmlaWithoutFormulaIsError`) |
| ptgExp — member resolves against its SHRFMLA master | — | §2.5.198.58 | ✅ | PtgExp is 0x01 with plain row/column fields (0x41 is PtgFunc). Each relative reference half shifts by the member's offset from the master; absolute halves stay put. A missing or unusable definition keeps only the cached value (no `<f>`) and records a warning (`MissingDefinitionKeepsCachedValueWithoutFormula`, `MemberOutsideDefinitionRangeFallsBack`, `BrokenDefinitionLeavesMemberWithoutFormula`, `DefinitionAfterMemberStillResolves`) |

## Workbook globals (M4 batch A)

| Record / feature | Id | Spec | Status | Test / notes |
| --- | --- | --- | --- | --- |
| Window1 → `Workbook::windows` → `<bookViews>/<workbookView>` | 0x003D | §2.4.345 | ✅ | `M4GlobalsTest.ParsesWindow1Geometry`, `WritesBookViewsDateSystemAndDefinedNames` |
| Window1 flags (`fHidden`/`fVeryHidden`/`fIconic`/scroll/tabs/`wTabRatio`) | 0x003D | §2.4.345 | ✅ | `ParsesWindow1Geometry`, `WritesLocalDefinedNameAndVeryHiddenWindow` |
| Date1904 → `workbookPr/@date1904` | 0x0022 | §2.4.77 | ✅ | `ParsesDate1904`, `WritesBookViewsDateSystemAndDefinedNames` |
| WriteAccess — read-only metadata, skipped | 0x005C | §2.4.349 | ✅ | `RecognizedSkippedRecordsAreNotUnknown` |
| FilePass — family classification, RC4 CryptoAPI password check and stream decryption | 0x002F | §2.4.117, [MS-OFFCRYPTO] §2.3.5 | ✅ | Pre-scanned before record parsing. `wEncryptionType` 0x0000 names XOR obfuscation; 0x0001 reads `EncryptionVersionInfo.vMajor` ([MS-OFFCRYPTO] §2.3.5.1/§2.3.6.1) and names basic RC4 (0x0001) or RC4 CryptoAPI (0x0002-0x0004). RC4 CryptoAPI parses EncryptionHeader/EncryptionVerifier, verifies the SHA-1 verifier and decrypts the Workbook stream in 1024-byte key blocks derived by [MS-OFFCRYPTO] §2.3.5.2; record headers and BOF/FilePass/UsrExcl/FileLock/InterfaceHdr/RRDInfo/RRDHead stay plaintext but consume keystream, as does `BoundSheet8.lbPlyPos`. XOR and basic RC4 still reject. Tests: `M6EncryptionTest.*`, `M6CryptoSha1Test.*`, `M6CryptoRc4Test.*`, `M6CryptoKeyDerivationTest.*`, `M1GlobalsTest.FilePassReportsDedicatedEncryptionError`, `FilePassIsDetectedBeforeEncryptedRecords` |
| SupBook — external link, skipped and counted | 0x01AE | §2.4.271 | ✅ | `ExternalLinkRecordsAreCountedNotParsed` |
| ExternSheet — external link, skipped and counted | 0x0017 | §2.4.106 | ✅ | `ExternalLinkRecordsAreCountedNotParsed` |
| ExternName — external link, skipped and counted | 0x0023 | §2.4.105 | ✅ | `ExternalLinkRecordsAreCountedNotParsed` |
| Lbl — defined name, name + RPN formula text → `<definedNames>` | 0x0018 | §2.4.150 | ✅ | `ParsesDefinedNameConstant`, `WritesBookViewsDateSystemAndDefinedNames` |
| Lbl — `itab` → `localSheetId`, `fHidden` → `hidden` | 0x0018 | §2.4.150 | ✅ | `WritesLocalDefinedNameAndVeryHiddenWindow` |
| Lbl — ptgRef3d/ptgArea3d formulas, skipped and counted | 0x0018 | §2.4.150 | ◐ | `DefinedNameWithPtgRef3dIsSkipped`; see KNOWN-SIMPLIFICATIONS |
| Style — user-defined named style → `<cellStyles>` | 0x0293 | §2.4.269 | ✅ | `ParsesUserNamedStyle`, `WritesNamedStyles` |
| Style — built-in `istyBuiltIn`/`iLevel` → style name | 0x0293 | §2.4.269, §2.5.16 | ✅ | `ParsesBuiltinNamedStyle`, `WritesNamedStyles` |
| Palette — 56 LongRGB overrides → `<colors>/<indexedColors>` | 0x0092 | §2.4.188, §2.5.177 | ✅ | `ParsesPalette`, `WritesPaletteOverridesIntoStyles` |
| XCT — external cell cache, skipped | 0x0059 | §2.4.352 | ✅ | `RecognizedSkippedRecordsAreNotUnknown` |
| CRN — external cell cache entry, skipped | 0x005A | §2.4.65 | ✅ | `RecognizedSkippedRecordsAreNotUnknown` |
| FileSharing — read-only recommendation, skipped | 0x005B | §2.4.118 | ✅ | `RecognizedSkippedRecordsAreNotUnknown` |
| HLink — worksheet-level record, deferred to M4 batch B | 0x01B8 | §2.4.140 | ☐ | constant registered; `RecognizedSkippedRecordsAreNotUnknown` |
| BuiltInFnGroupCount → `builtin_fn_group_count` | 0x009C | §2.4.30 | ✅ | `ParsesBuiltInFnGroupCount` |
| MsoDrawingGroup — container length skipped | 0x00EB | §2.4.171 | ✅ | `RecognizedSkippedRecordsAreNotUnknown` |
| Unknown globals records counted in `diagnostics.unknown_records` | — | — | ✅ | `UnknownGlobalsRecordsAreCounted` |

## Styles (M2 batch 2)

| Record / feature | Id | Spec | Status | Test / notes |
| --- | --- | --- | --- | --- |
| XF — `ifnt` / `ifmt` / `fStyle` / `ixfParent` | 0x00E0 | §2.4.173 | ✅ | `M2StylesTest.ParsesXfFontAndFormat` |
| XF — fStyle=1 splits into `<cellStyleXfs>`; cell/col/row `ixfe` remaps to cellXfs index | 0x00E0 | §2.5.19, ECMA-376 §18.8.10 | ✅ | `SplitsStyleAndCellXfs`, `StyleXfIndexSurvives`, `ColInfoXfMustPointAtCellXf` |
| XF — collection order is the `ixfe` index | 0x00E0 | §2.5.19 | ✅ | `ParsesXfFontAndFormat`, `M2XlsxTest.WritesCustomNumberFormatAndCellXf` |
| XF — fill `fls` / `icvFore` / `icvBack` → `<fill><patternFill>` (`fgColor`/`bgColor`) | 0x00E0 | §2.5.20 | ✅ | `M4StylesTest.ParsesXfFill`, `WritesSolidFill`, `DeduplicatesIdenticalFills`, `FillRoundTripsThroughParserAndWriter` |
| XF — borders `dgLeft`/`dgRight`/`dgTop`/`dgBottom` + `icv*` → `<border>` | 0x00E0 | §2.5.20 | ✅ | `M4StylesTest.ParsesXfBorder`, `WritesBorderEdges`, `DeduplicatesIdenticalBorders`, `BorderRoundTripsThroughParserAndWriter` |
| XF — diagonal `grbitDiag`/`dgDiag`/`icvDiag` → `<border diagonalUp/Down>` + `<diagonal>` | 0x00E0 | §2.5.20 | ✅ | `M4StylesTest.ParsesXfDiagonalBorder`, `UnknownDiagonalStyleIsDroppedAndCounted`, `DiagonalWithoutStyleIsNotApplied`, `WritesDiagonalBorder`, `DiagonalBorderRoundTripsThroughParserAndWriter` |
| XF — alignment `alc`/`fWrap`/`alcV`/`trot`/`cIndent`/`fShrinkToFit`/`fJustLast`/`iReadOrder` → `<alignment>` | 0x00E0 | §2.5.20 | ✅ | `M4StylesTest.ParsesXfAlignment`, `ParsesJustLastAndReadingOrder`, `WritesCellAlignment`, `WritesJustLastLineAndReadingOrder`, `WritesVerticalTextRotation`, `AlignmentRoundTripsThroughParserAndWriter` |
| XF — protection `fLocked` / `fHidden` → `<protection>` | 0x00E0 | §2.4.173 | ✅ | `M4StylesTest.ParsesXfProtection`, `DefaultProtectionIsNotEmitted`, `WritesUnlockedHiddenProtection`, `ProtectionRoundTripsThroughParserAndWriter` |
| Font — name, height, colour index, weight, attribute bits | 0x0031 | §2.4.146 | ✅ | `ParsesXfFontAndFormat`, `M2XlsxTest.WritesFontFlagsAndFontId` |
| Font — bFamily / bCharSet → `<family>` / `<charset>` | 0x0031 | §2.4.146, ECMA-376 §18.8.22 | ✅ | `WritesFontCharsetAndFamily`, `FontCharsetFamilyRoundTripsThroughParserAndWriter` |
| Format — `ifmt` + compressed `XLUnicodeString` | 0x041E | §2.4.166 | ✅ | `ParsesXfFontAndFormat` |
| Format — UTF-16 string (`fHighByte` 1) | 0x041E | §2.4.166 | ✅ | `DecodesUtf16FormatString` |
| Built-in number format table (ECMA-376 §18.8.30 list) | — | ECMA-376 §18.8.30 | ✅ | `M2StylesTest.BuiltinNumberFormatTable` |
| `<numFmts>` for non-built-in ids (custom ≥ 164, locale-dependent 5-8/41-44) | — | ECMA-376 §18.8.30 | ✅ | `M2XlsxTest.WritesCustomNumberFormatAndCellXf`, `WritesLocaleDependentFormatRecord`, `ConvertsStyledWorkbookEndToEnd` |
| Built-in id referenced without a `<numFmt>` entry | — | ECMA-376 §18.8.30 | ✅ | `M2XlsxTest.BuiltinNumberFormatIsNotEmitted` |
| `s` attribute (`ixfe` → cellXfs index) | — | ECMA-376 §18.3.1.4 | ✅ | `WritesCustomNumberFormatAndCellXf`, `ConvertsStyledWorkbookEndToEnd` |
| `xl/styles.xml` part, Content_Types override, workbook relationship | — | ECMA-376 Part 2 | ✅ | `M2XlsxTest.AddsStylesPartAndRelationships` |
| Styles part omitted when the stream has no style records | — | — | ✅ | `M1XlsxTest.WritesTheRequiredParts`, `M2XlsxTest.WritesNumberCellWithoutTypeAttribute` |

## xlsx output (M1 batch 2)

The writer is asserted at XML-fragment level, not just "conversion succeeded"
(`tests/m1_xlsx_test.cc`): `[Content_Types].xml`, `_rels/.rels`,
`xl/workbook.xml`, `xl/_rels/workbook.xml.rels`, `xl/worksheets/sheetN.xml`
and `xl/sharedStrings.xml`. M2 batch 1 adds type-less numeric cells
(`tests/m2_xlsx_test.cc`): exact `<c>`/`<v>` text, `t="b"`, `t="e"` and the
no-`s`-attribute rule while styles are still unmapped. M2 batch 2 adds
`xl/styles.xml` (`tests/m2_xlsx_test.cc`): `<numFmts>` for custom codes,
`<fonts>`, `cellXfs`, and the `s="<ixfe>"` attribute on every cell once the
workbook carries style records. M2 batch 3 adds `t="inlineStr"` cells for
`Label` and empty `<c r=".." s=".."/>` placeholders for styled `Blank`/
`MulBlank` records. M2 batch 4 adds `sheetFormatPr`, `<cols>` and row
attributes (`ht`, `customHeight`, `hidden`) from `ColInfo`, `Row`,
`DefColWidth` and `DefaultRowHeight`. M2 batch 5 adds `<mergeCells>` /
`<mergeCell ref>` after `<sheetData>` from `MergeCells`. M4 batch B adds
`<calcPr>` to `xl/workbook.xml`, and `<sheetViews>`/`<pane>`, `<pageMargins>`,
`<pageSetup>`, `<headerFooter>`, `<rowBreaks>` and `<colBreaks>` to the sheet
part.

## Robustness cases

| Case | Test |
| --- | --- |
| Empty stream | `M1GlobalsTest.EmptyStreamIsError` |
| Stream not starting with BOF | `M1GlobalsTest.MissingBofIsError` |
| Record payload past end of stream | `M1GlobalsTest.RecordPayloadPastEndIsError` |
| Truncated record header | `M1GlobalsTest.TruncatedRecordHeaderIsError` |
| BoundSheet8 name past end of record | `M1GlobalsTest.BoundSheetNamePastEndIsError` |
| Unknown records skipped | `M1GlobalsTest.UnknownRecordsAreSkipped` |
| Reserved hsState (3) rejected | `M1GlobalsTest.ReservedHsStateIsError` |
| Unknown sheet type rejected | `M1GlobalsTest.UnknownSheetTypeIsError` |
| BOF too short / wrong vers / wrong dt | `M1GlobalsTest.BofTooShortIsError`, `BofWrongVersionIsError`, `BofWrongSubstreamIsError` |
| SST record shorter than its 8-byte header | `M1SstTest.ShortRecordIsError` |
| SST string declares more characters than the chain holds | `M1SstTest.TruncatedStringIsError` |
| SST non-variable fields split across Continue | `M1SstTest.HeaderSplitAcrossContinuationIsError` |
| Empty Continue while characters are pending | `M1SstTest.EmptyContinuationIsError` |
| UTF-16 string split at an odd byte | `M1SstTest.Utf16SplitAtOddByteIsError` |
| Negative `cbExtRst` | `M1SstTest.NegativeExtRstSizeIsError` |
| Unpaired surrogate | `M1SstTest.UnpairedSurrogateBecomesReplacementCharacter` |
| Sheet `lbPlyPos` past end / not at BOF / wrong `dt` | `M1SheetTest.SheetOffsetPastEndIsError`, `SheetOffsetNotAtBofIsError`, `SheetBofMustBeAWorksheet` |
| Sheet substream without EOF | `M1SheetTest.MissingSheetEofIsError` |
| LabelSst record too short | `M1SheetTest.LabelSstTooShortIsError` |
| LabelSst column outside A..IV | `M1SheetTest.ColumnOutsideGridIsError` |
| LabelSst index outside the SST | `M1SheetTest.SharedStringIndexOutOfRangeIsError` |
| Number / RK / MulRk / BoolErr record too short | `M2CellTest.NumberTooShortIsError`, `RkTooShortIsError`, `MulRkTooShortIsError`, `BoolErrTooShortIsError` |
| MulRk RkRec array truncated | `M2CellTest.MulRkTruncatedArrayIsError` |
| MulRk column outside A..IV | `M2CellTest.MulRkColumnOutsideGridIsError` |
| Label record too short / string past the end of its record | `M2CellTest.LabelTooShortIsError`, `LabelStringPastEndIsError` |
| Blank record too short | `M2CellTest.BlankTooShortIsError` |
| MulBlank record too short / truncated IXFCell array | `M2CellTest.MulBlankTooShortIsError`, `MulBlankTruncatedArrayIsError` |
| MulBlank colLast disagrees with the IXFCell count | `M2CellTest.MulBlankColLastMismatchIsError` |
| MulBlank column outside A..IV | `M2CellTest.MulBlankColumnOutsideGridIsError` |
| ColInfo too short / colLast before colFirst / column outside A..IV | `M2LayoutTest.ColumnInfoTooShortIsError`, `ColumnInfoColLastBeforeFirstIsError`; an out-of-grid range is ignored with a warning (`ColumnInfoColumnOutsideGridIsIgnoredWithWarning`, `ColumnInfoOutsideGridDoesNotDropALaterValidRecord`, `ColumnInfoFirstOutsideGridIsIgnored`) |
| Row too short / colMac before colMic / height out of range | `M2LayoutTest.RowTooShortIsError`, `RowColMacBeforeColMicIsError`, `RowHeightOutOfRangeIsError` |
| DefColWidth too short / width out of range / duplicate | `M2LayoutTest.DefColWidthTooShortIsError`, `DefColWidthOutOfRangeIsError`, `DuplicateDefaultGeometryIsError` |
| DefaultRowHeight too short / height out of range / duplicate | `M2LayoutTest.DefaultRowHeightTooShortIsError`, `DefaultRowHeightOutOfRangeIsError`, `DuplicateDefaultGeometryIsError` |
| ColInfo / Row ixfe outside the XF collection or pointing at a style XF | `M2LayoutTest.ColumnInfoXfIndexOutOfRangeIsError`, `RowXfIndexOutOfRangeIsError`, `ColumnInfoXfIndexReferencingStyleXfIsError`, `RowXfIndexReferencingStyleXfIsError` |
| MergeCells too short / truncated Ref8 array / inverted range / overlapping ranges / column outside A..IV / `cmcs` > 1026 | `M2MergedTest.MergeCellsTooShortIsError`, `MergeCellsTruncatedRangeArrayIsError`, `MergeCellsInvertedRowRangeIsError`, `MergeCellsInvertedColumnRangeIsError`, `MergeCellsOverlappingRangesIsError`, `MergeCellsColumnOutsideGridIsError`, `MergeCellsRangeCountAboveLimitIsError` |
| Inverted merge range in the IR (writer) | `M2MergedTest.RejectsInvertedMergeRangeInTheIr` |
| All 65536 record ids dispatched (worksheet switch) | `M2RobustnessTest.EveryRecordIdIsDispatchedInASheet` |
| All 65536 record ids dispatched (globals switch) | `M2RobustnessTest.EveryRecordIdIsDispatchedInTheGlobals` |
| Formula record too short / cce past the record / bad RPN | `M3FormulaTest.TruncatedFormulaIsError`, `CceBeyondRecordDegradesToCachedValue`, `M3RpnTest.TruncatedTokenIsError`, `IncompleteExpressionIsError`, `ExtraTokensAreError`, `UnknownOpcodeIsError`; unsupported tokens keep the cell with a cached value and a warning (`UnsupportedTokenDegradesToCachedValue`) |
| Non-finite NUMBER/RK/FORMULA cache (NaN/Inf) | `M2CellTest.NonFiniteNumberBecomesNumError`, `M3SheetFormulaTest.NonFiniteCachedNumberBecomesNumError`; e2e `M3XlsxTest.NonFiniteCachedNumberWritesNumError`, writer fallback `M2LayoutTest.WriterMapsNonFiniteIrNumberToNumError` |
| STRING without a parked FORMULA / STRING characters past the record | An orphan STRING is skipped with a warning (`M3SheetFormulaTest.OrphanStringIsSkippedWithWarning`, `OrphanStringDoesNotConsumeTheNextFormula`, `OrphanStringWithTruncatedPayloadIsSkipped`); truncated characters still reject (`StringTruncatedCharactersAreError`) |
| ARRAY header too short / cce past the record / inverted range / real layout | `M3SheetFormulaTest.ArrayHeaderTooShortIsError`, `ArrayCceBeyondRecordIsError`, `ArrayReadsRealRecordLayout` |
| SHRFMLA without a preceding FORMULA / truncated rgce / real layout / shift outside A..IV | `M3SharedTest.SharedFmlaWithoutFormulaIsError`, `SharedFmlaRgceTruncatedIsError`, `RealShrFmlaLayoutResolvesOffsetReferences`, `ShiftOutsideTheColumnGridFallsBackToCachedValue`; a definition that cannot be rendered leaves its members with cached values only, no `<f>` (`BrokenDefinitionLeavesMemberWithoutFormula`) |
| Warning list flood (more than 64 degradations in one sheet) | 64 details are kept and one "N more warnings suppressed" summary is appended (`M3SheetFormulaTest.WarningListIsCappedWithSummary`) |
| Index too short / misaligned rgibRw / inverted row range | `M4IndexTest.IndexTooShortIsError`, `IndexInvertedRowRangeIsError` |
| Window2 too short / fFrozenNoSplit without fFrozen | `M4SheetViewTest.Window2TooShortIsError`, `FrozenNoSplitWithoutFrozenIsError` |
| Pane too short | `M4SheetViewTest.PaneTooShortIsError` |
| Scl zero numerator/denominator or zoom outside 10-400% | `M4SheetViewTest.RejectsSclWithZeroDenominator` |
| Setup too short | `M4PageSetupTest.SetupTooShortIsError` |
| Header/Footer carries fewer characters than declared | `M4HeaderFooterTest.HeaderCharactersPastEndIsError` |
| Margin too short | `M4MarginsTest.MarginTooShortIsError` |
| Page break count exceeds the limit / truncated array / inverted range | `M4PageBreaksTest.TruncatedBreakArrayIsError` |
| XF record too short | `M2StylesTest.XfTooShortIsError` |
| Reserved XF enum values (fill pattern 19-63, border style 14-15, text rotation 181-254, vertical alignment 5-7) | dropped to the SpreadsheetML default and counted in `diagnostics.unmapped_xf_values` (`M4StylesTest.ReservedFillPatternIsDroppedAndCounted`, `UnknownBorderStyleIsDroppedAndCounted`, `ReservedAlignmentValuesAreDropped`) |
| FORMAT string past the end of its record | `M2StylesTest.FormatTruncatedStringIsError` |
| FONT record / font name too short | `M2StylesTest.FontTooShortIsError`, `FontNamePastEndIsError` |
| XF font index outside the FONT collection | `M2StylesTest.XfFontIndexOutOfRangeIsError`, `XfFontIndexWithoutFontsIsError` |
| Cell `ixfe` outside the XF collection (parser) | `M2StylesTest.CellXfIndexOutOfRangeIsError` |
| Cell `ixfe` / XF font index outside the tables (writer) | `M2XlsxTest.RejectsCellXfOutOfRange`, `RejectsXfFontOutOfRange` |
| Non-finite Number/RK value (writer) | `M2XlsxTest.MapsNonFiniteNumbersToNumError`; parser-side mapping in `M2CellTest.NonFiniteNumberBecomesNumError` |
| Unknown BoolErr error code (writer) | `M2XlsxTest.RejectsUnknownErrorCode` |
| Cell references an unknown shared string (writer) | `M1XlsxTest.RejectsCellWithUnknownSharedString` |
| Workbook with no worksheet (writer) | `M1XlsxTest.RejectsWorkbookWithoutWorksheet` |
| Window1 record shorter than 18 bytes | `M4GlobalsTest.Window1TooShortIsError` |
| Date1904 record shorter than 2 bytes | `M4GlobalsTest.Date1904TooShortIsError` |
| LBL name or rgce past the end of its record | `M4GlobalsTest.DefinedNameFormulaPastEndIsError` |
| STYLE user name past the end of its record | `M4GlobalsTest.StyleNamePastEndIsError` |
| PALETTE `ccv` above 56 / rgColor array truncated | `M4GlobalsTest.PaletteCountBeyondSpecIsError`, `PaletteColorsPastEndIsError` |
