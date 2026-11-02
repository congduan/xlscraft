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
| Cell `ixfe` preserved verbatim | — | §2.5.19 | ✅ | `DecodesNumber`, `DecodesRkPureInteger`, `DecodesMulRkIntoOneCellPerEntry` (mapping lands in M2 batch 2) |
| Numeric `<c>` without `t`, shortest round-trip `<v>` | — | ECMA-376 §18.3.1.4 | ✅ | `M2XlsxTest.UsesShortestRoundTripDoubleText`, `NormalizesNegativeZero`, `ConvertsNumericWorkbookEndToEnd` |

## xlsx output (M1 batch 2)

The writer is asserted at XML-fragment level, not just "conversion succeeded"
(`tests/m1_xlsx_test.cc`): `[Content_Types].xml`, `_rels/.rels`,
`xl/workbook.xml`, `xl/_rels/workbook.xml.rels`, `xl/worksheets/sheetN.xml`
and `xl/sharedStrings.xml`. M2 batch 1 adds type-less numeric cells
(`tests/m2_xlsx_test.cc`): exact `<c>`/`<v>` text, `t="b"`, `t="e"` and the
no-`s`-attribute rule while styles are still unmapped.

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
| Non-finite Number/RK value (writer) | `M2XlsxTest.RejectsNonFiniteNumbers` |
| Unknown BoolErr error code (writer) | `M2XlsxTest.RejectsUnknownErrorCode` |
| Cell references an unknown shared string (writer) | `M1XlsxTest.RejectsCellWithUnknownSharedString` |
| Workbook with no worksheet (writer) | `M1XlsxTest.RejectsWorkbookWithoutWorksheet` |
