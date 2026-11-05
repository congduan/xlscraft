# xlscraft

A fast, dependency-free **.xls (Excel 97-2003 binary) → .xlsx** converter in
pure C++23. Clean-room [MS-CFB] and [MS-XLS] (BIFF8) parsers, a format-neutral
workbook IR, and an ECMA-376 SpreadsheetML writer — shipped as a single binary
with no runtime dependencies.

Sibling of [doccraft](https://github.com/congduan/doccraft) (.doc → .docx):
same architecture, same quality gates, same discipline.

> **Status: pre-release (M7).** The conversion layers, the C API and the CLI
> are in place; release engineering is the remaining milestone work. See the
> milestone table in [DESIGN.md](docs/DESIGN.md) for the roadmap.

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

## Command line

The build produces `build/src/cli/xlscraft`:

```bash
# Writes report.xlsx next to report.xls.
xlscraft convert report.xls

# Explicit output path and a workbook password.
xlscraft convert -o out/report.xlsx --password secret report.xls

# Workbook summary; writes nothing.
xlscraft inspect report.xls
```

`convert` is quiet on success; `-v` prints one statistics line. Failures print
one line on stderr and exit non-zero (2 for bad usage, 1 for file or
conversion errors). `inspect` reports the sheet table and the bounding box of
the decoded cells; `-v` adds style and workbook-level counts.

## Embedding (C API)

`src/api/api.h` is a pure C99 surface with no file IO: hand it a whole `.xls`
image in memory and it returns a malloc-owned `.xlsx` package.

```c
#include <stdio.h>

#include "api/api.h"

int convert(const uint8_t* xls, size_t xls_size) {
  uint8_t* xlsx = NULL;
  size_t xlsx_size = 0;
  char err[256];

  /* options may be NULL; a password is passed as UTF-8 in
     xlscraft_options::password. */
  int status = xlscraft_convert(xls, xls_size, NULL, &xlsx, &xlsx_size, err,
                                sizeof err);
  if (status != XLSCRAFT_OK) {
    fprintf(stderr, "xlscraft: %s\n", err);
    return status;
  }

  /* Write xlsx/xlsx_size wherever it belongs, then release the buffer. */
  xlscraft_free(xlsx);
  return XLSCRAFT_OK;
}
```

Build the library without the CLI or the test suite and link `xlscraft_api`:

```bash
cmake -B build -DXLSCRAFT_BUILD_CLI=OFF -DXLSCRAFT_BUILD_TESTS=OFF
cmake --build build -j
```

The target carries its own include directory (`src/`) and links the
`xlscraft_cfb` / `xlscraft_xls` / `xlscraft_xlsx` static libraries, so
`target_link_libraries(app PRIVATE xlscraft_api)` is enough. Failure details
travel only through `err_buf`; the five status codes in `api.h` are ABI-stable.
Every buffer is caller-owned on input and `xlscraft_free`-owned on output, and
no C++ exception crosses the boundary.

## License

[Apache-2.0](LICENSE). Parser follows
[[MS-XLS]](https://learn.microsoft.com/en-us/openspecs/office_file_formats/ms-xls/)
and [[MS-CFB]](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cfb/);
writer targets
[ECMA-376](https://ecma-international.org/publications-and-standards/standards/ecma-376/)
SpreadsheetML.
