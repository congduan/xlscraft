# Known simplifications

Deliberate gaps in the current implementation. Each entry names the affected
specification section, the observable consequence, and where the full
behaviour is planned.

## Workbook globals (M1 batch 1, 2026-11-02)

### Sheet substream types are kept but not yet walked

`model::SheetEntry` records BoundSheet8 `hsState` as a three-state
`SheetVisibility` and `dt` as a `SheetType`
([MS-XLS] §2.4.28), but macro/chart/VBA substreams are not parsed yet —
only worksheet substreams will be converted once the sheet batch lands.

**Plan:** skip non-worksheet substreams (emitting nothing for them) when
sheet parsing starts; revisit if chart output becomes a goal.

### SST is an empty placeholder

`model::Workbook::sst` exists so the shape of the IR is stable, but the SST
record and its Continue chains are not parsed yet, so the vector is always
empty. Cells that reference the table cannot be resolved until the SST batch
lands ([MS-XLS] §2.4.265).
