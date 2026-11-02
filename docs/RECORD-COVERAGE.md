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
| EOF — sheet substream boundaries | 0x000A | §2.4.103 | ☐ | sheet slicing follows from `SheetEntry::boundsheet_pos` |
| SST | 0x00FC | §2.4.265 | ☐ | `model::Workbook::sst` reserved, left empty |
| Continue | 0x003C | §2.4.58 | ☐ | required by the SST batch |
| LabelSst | 0x00FD | §2.4.149 | ☐ | cell batch |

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
