# [MS-XLS] BIFF8 record index — complete enumeration

Source: [MS-XLS] v7.0 §2.3.2 By Number (354 records, id 0x0006–0x1068),
cross-checked against §2.3.1 By Name (zero mismatches) and libxls/xlrd record
tables. 2 deprecated records (DbQuery, ParamQry) have no enumerated id —
superseded by DBQueryExt. Spec TOC lists 356 record sections (2.4.1–2.4.356);
the SXAddl family shares one record id across ~109 sdsType variants, counted
once here. This file is the implementation backlog; per-record implementation
status lives in RECORD-COVERAGE.md.

优先级 — 核心 = conversion must implement; 次要 = implement when reached;
可跳过 = deliberately skipped (register in KNOWN-SIMPLIFICATIONS.md when met).


## Workbook globals (61)

| Id | Record | Spec | 优先级 |
| --- | --- | --- | --- |
| 0x000A | EOF | §2.4.x | 核心 |
| 0x000C | CalcCount | §2.4.x | 核心 |
| 0x000D | CalcMode | §2.4.x | 核心 |
| 0x000E | CalcPrecision | §2.4.x | 核心 |
| 0x000F | CalcRefMode | §2.4.x | 核心 |
| 0x0010 | CalcDelta | §2.4.x | 核心 |
| 0x0011 | CalcIter | §2.4.x | 核心 |
| 0x0012 | Protect | §2.4.x | 核心 |
| 0x002F | FilePass | §2.4.x | 核心 |
| 0x003D | Window1 | §2.4.x | 核心 |
| 0x0042 | CodePage | §2.4.x | 核心 |
| 0x0059 | XCT | §2.4.x | 核心 |
| 0x005A | CRN | §2.4.x | 核心 |
| 0x005B | FileSharing | §2.4.x | 核心 |
| 0x005C | WriteAccess | §2.4.x | 核心 |
| 0x005F | CalcSaveRecalc | §2.4.x | 核心 |
| 0x0060 | Template | §2.4.x | 核心 |
| 0x0061 | Intl | §2.4.x | 核心 |
| 0x0080 | Guts | §2.4.x | 核心 |
| 0x0085 | BoundSheet8 | §2.4.x | 核心 |
| 0x008C | Country | §2.4.x | 核心 |
| 0x008D | HideObj | §2.4.x | 核心 |
| 0x00AE | ScenMan | §2.4.x | 核心 |
| 0x00DA | BookBool | §2.4.x | 核心 |
| 0x00DD | ScenarioProtect | §2.4.x | 核心 |
| 0x00DE | OleObjectSize | §2.4.x | 核心 |
| 0x00E1 | InterfaceHdr | §2.4.x | 核心 |
| 0x00E2 | InterfaceEnd | §2.4.x | 核心 |
| 0x00E9 | BkHim | §2.4.x | 核心 |
| 0x00EF | PhoneticInfo | §2.4.x | 核心 |
| 0x00FC | SST | §2.4.x | 核心 |
| 0x00FF | ExtSST | §2.4.x | 核心 |
| 0x0161 | DSF | §2.4.x | 核心 |
| 0x01AA | UserSViewBegin | §2.4.x | 核心 |
| 0x01AA | UserSViewBegin_Chart | §2.4.x | 核心 |
| 0x01AB | UserSViewEnd | §2.4.x | 核心 |
| 0x01AE | SupBook | §2.4.x | 核心 |
| 0x01AF | Prot4Rev | §2.4.x | 核心 |
| 0x01B6 | TxO | §2.4.x | 核心 |
| 0x01B7 | RefreshAll | §2.4.x | 核心 |
| 0x01BA | CodeName | §2.4.x | 核心 |
| 0x01BC | Prot4RevPass | §2.4.x | 核心 |
| 0x01C0 | Excel9File | §2.4.x | 核心 |
| 0x01C1 | RecalcId | §2.4.x | 核心 |
| 0x01C2 | EntExU2 | §2.4.x | 核心 |
| 0x0200 | Dimensions | §2.4.x | 核心 |
| 0x020B | Index | §2.4.x | 核心 |
| 0x0225 | DefaultRowHeight | §2.4.x | 核心 |
| 0x023E | Window2 | §2.4.x | 核心 |
| 0x0804 | ExtString | §2.4.x | 核心 |
| 0x0809 | BOF | §2.4.x | 核心 |
| 0x080B | WOpt | §2.4.x | 核心 |
| 0x0862 | SheetExt | §2.4.x | 核心 |
| 0x0863 | BookExt | §2.4.x | 核心 |
| 0x088C | Compat12 | §2.4.x | 核心 |
| 0x088D | DXF | §2.4.x | 核心 |
| 0x0897 | GUIDTypeLib | §2.4.x | 核心 |
| 0x089A | MTRSettings | §2.4.x | 核心 |
| 0x089B | CompressPictures | §2.4.x | 核心 |
| 0x08A3 | ForceFullCalculation | §2.4.x | 核心 |
| 0x105C | ClrtClient | §2.4.x | 核心 |

## Cells (18)

| Id | Record | Spec | 优先级 |
| --- | --- | --- | --- |
| 0x0006 | Formula | §2.4.x | 核心 |
| 0x00BD | MulRk | §2.4.x | 核心 |
| 0x00BE | MulBlank | §2.4.x | 核心 |
| 0x00FD | LabelSst | §2.4.x | 核心 |
| 0x0201 | Blank | §2.4.x | 核心 |
| 0x0203 | Number | §2.4.x | 核心 |
| 0x0204 | Label | §2.4.x | 核心 |
| 0x0205 | BoolErr | §2.4.x | 核心 |
| 0x0207 | String | §2.4.x | 核心 |
| 0x0208 | Row | §2.4.x | 核心 |
| 0x0221 | Array | §2.4.x | 核心 |
| 0x0236 | Table | §2.4.x | 核心 |
| 0x027E | RK | §2.4.x | 核心 |
| 0x04BC | ShrFmla | §2.4.x | 核心 |
| 0x0865 | CrErr | §2.4.x | 核心 |
| 0x088E | TableStyles | §2.4.x | 核心 |
| 0x088F | TableStyle | §2.4.x | 核心 |
| 0x0890 | TableStyleElement | §2.4.x | 核心 |

## Styles (14)

| Id | Record | Spec | 优先级 |
| --- | --- | --- | --- |
| 0x0031 | Font | §2.4.x | 核心 |
| 0x0090 | Sort | §2.4.x | 核心 |
| 0x0092 | Palette | §2.4.x | 核心 |
| 0x009B | FilterMode | §2.4.x | 核心 |
| 0x009D | AutoFilterInfo | §2.4.x | 核心 |
| 0x00E0 | XF | §2.4.x | 核心 |
| 0x0293 | Style | §2.4.x | 核心 |
| 0x041E | Format | §2.4.x | 核心 |
| 0x087C | XFCRC | §2.4.x | 核心 |
| 0x087D | XFExt | §2.4.x | 核心 |
| 0x0892 | StyleExt | §2.4.x | 核心 |
| 0x0895 | SortData | §2.4.x | 核心 |
| 0x0896 | Theme | §2.4.x | 核心 |
| 0x1026 | FontX | §2.4.x | 核心 |

## Formulas / Names (12)

| Id | Record | Spec | 优先级 |
| --- | --- | --- | --- |
| 0x0018 | Lbl | §2.4.x | 核心 |
| 0x0023 | ExternName | §2.4.x | 核心 |
| 0x005E | Uncalced | §2.4.x | 核心 |
| 0x009A | FnGroupName | §2.4.x | 核心 |
| 0x009C | BuiltInFnGroupCount | §2.4.x | 核心 |
| 0x01B9 | Lel | §2.4.x | 核心 |
| 0x0418 | BigName | §2.4.x | 核心 |
| 0x086C | CellWatch | §2.4.x | 核心 |
| 0x0893 | NamePublish | §2.4.x | 核心 |
| 0x0894 | NameCmt | §2.4.x | 核心 |
| 0x0898 | FnGrp12 | §2.4.x | 核心 |
| 0x0899 | NameFnGrp12 | §2.4.x | 核心 |

## Sheet structure (2)

| Id | Record | Spec | 优先级 |
| --- | --- | --- | --- |
| 0x00D7 | DBCell | §2.4.x | 核心 |
| 0x00E5 | MergeCells | §2.4.x | 核心 |

## Geometry (3)

| Id | Record | Spec | 优先级 |
| --- | --- | --- | --- |
| 0x0055 | DefColWidth | §2.4.x | 核心 |
| 0x007D | ColInfo | §2.4.x | 核心 |
| 0x00A0 | Scl | §2.4.x | 核心 |

## Conditional formatting (5)

| Id | Record | Spec | 优先级 |
| --- | --- | --- | --- |
| 0x01B0 | CondFmt | §2.4.x | 次要 |
| 0x01B1 | CF | §2.4.x | 次要 |
| 0x0879 | CondFmt12 | §2.4.x | 次要 |
| 0x087A | CF12 | §2.4.x | 次要 |
| 0x087B | CFEx | §2.4.x | 次要 |

## Data validation (2)

| Id | Record | Spec | 优先级 |
| --- | --- | --- | --- |
| 0x01B2 | DVal | §2.4.x | 次要 |
| 0x01BE | Dv | §2.4.x | 次要 |

## Print/page (34)

| Id | Record | Spec | 优先级 |
| --- | --- | --- | --- |
| 0x0013 | Password | §2.4.x | 次要 |
| 0x0014 | Header | §2.4.x | 次要 |
| 0x0015 | Footer | §2.4.x | 次要 |
| 0x0019 | WinProtect | §2.4.x | 次要 |
| 0x001A | VerticalPageBreaks | §2.4.x | 次要 |
| 0x001B | HorizontalPageBreaks | §2.4.x | 次要 |
| 0x001D | Selection | §2.4.x | 次要 |
| 0x0022 | Date1904 | §2.4.x | 次要 |
| 0x0026 | LeftMargin | §2.4.x | 次要 |
| 0x0027 | RightMargin | §2.4.x | 次要 |
| 0x0028 | TopMargin | §2.4.x | 次要 |
| 0x0029 | BottomMargin | §2.4.x | 次要 |
| 0x002A | PrintRowCol | §2.4.x | 次要 |
| 0x002B | PrintGrid | §2.4.x | 次要 |
| 0x0033 | PrintSize | §2.4.x | 次要 |
| 0x0040 | Backup | §2.4.x | 次要 |
| 0x0041 | Pane | §2.4.x | 次要 |
| 0x0081 | WsBool | §2.4.x | 次要 |
| 0x0083 | HCenter | §2.4.x | 次要 |
| 0x0084 | VCenter | §2.4.x | 次要 |
| 0x0086 | WriteProtect | §2.4.x | 次要 |
| 0x0097 | Sync | §2.4.x | 次要 |
| 0x0098 | LPr | §2.4.x | 次要 |
| 0x0099 | DxGCol | §2.4.x | 次要 |
| 0x009E | AutoFilter | §2.4.x | 次要 |
| 0x00A1 | Setup | §2.4.x | 次要 |
| 0x00AF | SCENARIO | §2.4.x | 次要 |
| 0x00B8 | DocRoute | §2.4.x | 次要 |
| 0x00B9 | RecipName | §2.4.x | 次要 |
| 0x00C1 | Mms | §2.4.x | 次要 |
| 0x0801 | WebPub | §2.4.x | 次要 |
| 0x0866 | HFPicture | §2.4.x | 次要 |
| 0x087E | AutoFilter12 | §2.4.x | 次要 |
| 0x089C | HeaderFooter | §2.4.x | 次要 |

## Objects / Notes (15)

| Id | Record | Spec | 优先级 |
| --- | --- | --- | --- |
| 0x001C | Note | §2.4.x | 次要 |
| 0x005D | Obj | §2.4.x | 次要 |
| 0x0063 | ObjProtect | §2.4.x | 次要 |
| 0x00D3 | ObProj | §2.4.x | 次要 |
| 0x00EB | MsoDrawingGroup | §2.4.x | 次要 |
| 0x00EC | MsoDrawing | §2.4.x | 次要 |
| 0x00ED | MsoDrawingSelection | §2.4.x | 次要 |
| 0x01B8 | HLink | §2.4.x | 次要 |
| 0x01BD | ObNoMacros | §2.4.x | 次要 |
| 0x0800 | HLinkTooltip | §2.4.x | 次要 |
| 0x0874 | DropDownObjIds | §2.4.x | 次要 |
| 0x08A4 | ShapePropsStream | §2.4.x | 次要 |
| 0x08A5 | TextPropsStream | §2.4.x | 次要 |
| 0x08A6 | RichTextStream | §2.4.x | 次要 |
| 0x1027 | ObjectLink | §2.4.x | 次要 |

## Struct / storage (12)

| Id | Record | Spec | 优先级 |
| --- | --- | --- | --- |
| 0x003C | Continue | §2.4.x | 次要 |
| 0x004D | Pls | §2.4.x | 次要 |
| 0x0082 | GridSet | §2.4.x | 次要 |
| 0x043C | ContinueBigName | §2.4.x | 次要 |
| 0x0812 | ContinueFrt | §2.4.x | 次要 |
| 0x0867 | FeatHdr | §2.4.x | 次要 |
| 0x0868 | Feat | §2.4.x | 次要 |
| 0x0871 | FeatHdr11 | §2.4.x | 次要 |
| 0x0872 | Feature11 | §2.4.x | 次要 |
| 0x0875 | ContinueFrt11 | §2.4.x | 次要 |
| 0x0878 | Feature12 | §2.4.x | 次要 |
| 0x087F | ContinueFrt12 | §2.4.x | 次要 |

## External data / Query (15)

| Id | Record | Spec | 优先级 |
| --- | --- | --- | --- |
| 0x0017 | ExternSheet | §2.4.x | 可跳过（外链数据，遇到时登记简化） |
| 0x0050 | DCon | §2.4.x | 可跳过（外链数据，遇到时登记简化） |
| 0x0051 | DConRef | §2.4.x | 可跳过（外链数据，遇到时登记简化） |
| 0x0052 | DConName | §2.4.x | 可跳过（外链数据，遇到时登记简化） |
| 0x00DC | DbOrParamQry | §2.4.x | 可跳过（外链数据，遇到时登记简化） |
| 0x01AD | Qsi | §2.4.x | 可跳过（外链数据，遇到时登记简化） |
| 0x01B5 | DconBin | §2.4.x | 可跳过（外链数据，遇到时登记简化） |
| 0x0802 | QsiSXTag | §2.4.x | 可跳过（外链数据，遇到时登记简化） |
| 0x0803 | DBQueryExt | §2.4.x | 可跳过（外链数据，遇到时登记简化） |
| 0x0805 | TxtQry | §2.4.x | 可跳过（外链数据，遇到时登记简化） |
| 0x0806 | Qsir | §2.4.x | 可跳过（外链数据，遇到时登记简化） |
| 0x0807 | Qsif | §2.4.x | 可跳过（外链数据，遇到时登记简化） |
| 0x080A | OleDbConn | §2.4.x | 可跳过（外链数据，遇到时登记简化） |
| 0x0813 | RealTimeData | §2.4.x | 可跳过（外链数据，遇到时登记简化） |
| 0x0876 | DConn | §2.4.x | 可跳过（外链数据，遇到时登记简化） |

## PivotTable (55)

| Id | Record | Spec | 优先级 |
| --- | --- | --- | --- |
| 0x00B0 | SxView | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00B1 | Sxvd | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00B2 | SXVI | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00B4 | SxIvd | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00B5 | SXLI | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00B6 | SXPI | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00C5 | SXDI | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00C6 | SXDB | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00C7 | SXFDB | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00C8 | SXDBB | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00C9 | SXNum | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00CA | SxBool | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00CB | SxErr | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00CC | SXInt | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00CD | SXString | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00CE | SXDtr | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00CF | SxNil | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00D0 | SXTbl | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00D1 | SXTBRGIITM | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00D2 | SxTbpg | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00D5 | SXStreamID | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00D8 | SXRng | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00D9 | SxIsxoper | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00E3 | SXVS | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00F0 | SxRule | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00F1 | SXEx | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00F2 | SxFilt | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00F4 | SxDXF | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00F5 | SxItm | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00F6 | SxName | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00F7 | SxSelect | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00F8 | SXPair | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00F9 | SxFmla | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x00FB | SxFormat | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x0100 | SXVDEx | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x0103 | SXFormula | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x0122 | SXDBEx | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x01BB | SXFDBType | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x080C | SXViewEx | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x080D | SXTH | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x080E | SXPIEx | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x080F | SXVDTEx | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x0810 | SXViewEx9 | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x0858 | SXViewLink | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x0859 | PivotChartBits | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x0864 | SXAddl | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x0877 | List12 | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x0884 | MDTInfo | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x0885 | MDXStr | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x0886 | MDXTuple | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x0887 | MDXSet | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x0888 | MDXProp | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x0889 | MDXKPI | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x088A | MDB | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |
| 0x088B | PLV | §2.4.x | 可跳过（透视表输出静态值，遇到时登记简化） |

## Chart (FRT) (76)

| Id | Record | Spec | 优先级 |
| --- | --- | --- | --- |
| 0x0850 | ChartFrtInfo | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x0851 | FrtWrapper | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x0852 | StartBlock | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x0853 | EndBlock | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x0854 | StartObject | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x0855 | EndObject | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x0856 | CatLab | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x0857 | YMult | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x085A | FrtFontList | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x086A | DataLabExt | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x086B | DataLabExtContents | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x089D | CrtLayout12 | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x089E | CrtMlFrt | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x089F | CrtMlFrtContinue | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x08A7 | CrtLayout12A | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1001 | Units | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1002 | Chart | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1003 | Series | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1006 | DataFormat | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1007 | LineFormat | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1009 | MarkerFormat | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x100A | AreaFormat | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x100B | PieFormat | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x100C | AttachedLabel | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x100D | SeriesText | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1014 | ChartFormat | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1015 | Legend | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1016 | SeriesList | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1017 | Bar | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1018 | Line | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1019 | Pie | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x101A | Area | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x101B | Scatter | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x101C | CrtLine | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x101D | Axis | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x101E | Tick | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x101F | ValueRange | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1020 | CatSerRange | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1021 | AxisLine | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1022 | CrtLink | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1024 | DefaultText | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1025 | Text | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1032 | Frame | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1033 | Begin | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1034 | End | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1035 | PlotArea | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x103A | Chart3d | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x103C | PicF | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x103D | DropBar | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x103E | Radar | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x103F | Surf | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1040 | RadarArea | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1041 | AxisParent | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1043 | LegendException | 2.4.153 | 可跳过（图表不转换，遇到时登记简化） |
| 0x1044 | ShtProps | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1045 | SerToCrt | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1046 | AxesUsed | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1048 | SBaseRef | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x104A | SerParent | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x104B | SerAuxTrend | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x104E | IFmtRecord | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x104F | Pos | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1050 | AlRuns | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1051 | BRAI | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x105B | SerAuxErrBar | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x105D | SerFmt | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x105F | Chart3DBarShape | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1060 | Fbi | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1061 | BopPop | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1062 | AxcExt | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1063 | Dat | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1064 | PlotGrowth | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1065 | SIIndex | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1066 | GelFrame | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1067 | BopPopCustom | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |
| 0x1068 | Fbi2 | §2.4.x | 可跳过（图表不转换，遇到时登记简化） |

## Shared / revision (RR) (30)

| Id | Record | Spec | 优先级 |
| --- | --- | --- | --- |
| 0x0137 | RRDInsDel | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x0138 | RRDHead | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x013B | RRDChgCell | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x013D | RRTabId | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x013E | RRDRenSheet | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x013F | RRSort | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x0140 | RRDMove | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x014A | RRFormat | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x014B | RRAutoFmt | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x014D | RRInsertSh | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x014E | RRDMoveBegin | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x014F | RRDMoveEnd | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x0150 | RRDInsDelBegin | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x0151 | RRDInsDelEnd | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x0152 | RRDConflict | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x0153 | RRDDefName | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x0154 | RRDRstEtxp | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x015F | LRng | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x0160 | UsesELFs | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x0191 | CUsr | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x0192 | CbUsr | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x0193 | UsrInfo | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x0194 | UsrExcl | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x0195 | FileLock | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x0196 | RRDInfo | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x0197 | BCUsrs | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x0198 | UsrChk | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x01A9 | UserBView | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x01AC | RRDUserView | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
| 0x0808 | RRDTQSIF | §2.4.x | 可跳过（共享会话/修订历史，遇到时登记简化） |
