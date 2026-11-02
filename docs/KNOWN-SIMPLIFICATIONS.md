# Known simplifications

Deliberate gaps in the current implementation. Each entry names the affected
specification section, the observable consequence, and where the full
behaviour is planned.

## Workbook globals (M1 batch 1, 2026-11-02)

### Sheet visibility is a bool

`model::SheetEntry::visible` collapses BoundSheet8 `hsState`
([MS-XLS] §2.4.28) values 0 (visible), 1 (hidden) and 2 (very hidden) into a
single boolean. Very-hidden sheets therefore cannot be told apart from
ordinary hidden ones, and an xlsx writer cannot emit
`state="veryHidden"` yet.

**Plan:** replace the bool with a three-state enum when the xlsx writer starts
mapping sheet visibility.

### BOF `vers`/`dt` are not validated

`ParseWorkbook` requires the first record to be BOF but accepts any payload.
[MS-XLS] §2.4.21 requires `vers == 0x0600` and `dt == 0x0005` for the globals
substream. A BIFF5/BIFF7 stream would currently be parsed as BIFF8 instead of
being rejected.

**Plan:** validate both fields together with the full substream walk, where
sheet BOFs are also checked.

### BoundSheet8 sheet type is ignored

The `dt` field ([MS-XLS] §2.4.28) distinguishes worksheets, macro sheets,
chart sheets and VBA modules. All entries are kept in `Workbook::sheets`
without their type.

**Plan:** model the type before chart/macro substreams are skipped during
sheet parsing.

### SST is an empty placeholder

`model::Workbook::sst` exists so the shape of the IR is stable, but the SST
record and its Continue chains are not parsed yet, so the vector is always
empty. Cells that reference the table cannot be resolved until the SST batch
lands ([MS-XLS] §2.4.265).
