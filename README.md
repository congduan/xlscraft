# xlscraft

A fast, dependency-free **.xls (Excel 97-2003 binary) → .xlsx** converter in
pure C++23. Clean-room [MS-CFB] and [MS-XLS] (BIFF8) parsers, a format-neutral
workbook IR, and an ECMA-376 SpreadsheetML writer — shipped as a single binary
with no runtime dependencies.

Sibling of [doccraft](https://github.com/congduan/doccraft) (.doc → .docx):
same architecture, same quality gates, same discipline.

> **Status: pre-release (M0).** The design and quality plan are complete
> ([DESIGN.md](docs/DESIGN.md)); record-level parsing lands milestone by
> milestone. See the milestone table for the roadmap.

## Goals

- High fidelity: values, formulas, styles, merges, multiple sheets, shared strings.
- Single binary, no runtime dependencies; C API for embedding; six platforms.
- Robustness: zero crashes on hostile input; graceful degradation with explicit
  warnings; part-level reproducible output.

## Platforms

Linux / macOS / Windows (CLI binary + library), Android / iOS / WebAssembly
(library + C API, `XLSCRAFT_BUILD_CLI=OFF`).

## Building

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

See [AGENTS.md](AGENTS.md) for the full development manual and
[DESIGN.md](docs/DESIGN.md) for the architecture and milestone plan.

## License

[Apache-2.0](LICENSE). Parser follows
[[MS-XLS]](https://learn.microsoft.com/en-us/openspecs/office_file_formats/ms-xls/)
and [[MS-CFB]](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cfb/);
writer targets
[ECMA-376](https://ecma-international.org/publications-and-standards/standards/ecma-376/)
SpreadsheetML.
