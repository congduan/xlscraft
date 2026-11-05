// Copyright 2026 The xlscraft Authors. All Rights Reserved.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//      http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

// C API for embedding xlscraft. The interface is pure C (C99 or later) and
// performs no file IO. The caller provides the input buffer; on success the
// library allocates the output buffer with malloc and ownership passes to the
// caller, who releases it with xlscraft_free().
// The implementation is C++ but no exception or C++ object ever crosses this
// boundary.

#ifndef SRC_API_API_H_
#define SRC_API_API_H_

#include <stddef.h>
#include <stdint.h>

// Export/visibility decoration. The default build produces a static library,
// so the macro expands to nothing; a shared build may define it before
// including this header (e.g. __declspec(dllexport) or
// __attribute__((visibility("default")))).
#ifndef XLSCRAFT_API
#define XLSCRAFT_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

// Result codes returned by xlscraft_convert. The numeric values are part of
// the ABI and must not change.
typedef enum xlscraft_status {
  // Conversion succeeded; *out_data/*out_size hold the .xlsx package.
  XLSCRAFT_OK = 0,
  // A required argument was NULL, the input was empty, or `data` is not a
  // readable Compound File Binary container with a Workbook stream.
  XLSCRAFT_ERROR_INVALID_INPUT = 1,
  // The Workbook stream is a CFB stream but its BIFF8 records are corrupt,
  // unsupported, or encrypted with a missing/incorrect password.
  XLSCRAFT_ERROR_PARSE = 2,
  // The workbook parsed but could not be serialized as SpreadsheetML (for
  // example it has no worksheet to write).
  XLSCRAFT_ERROR_WRITE = 3,
  // Allocation or another unexpected internal failure.
  XLSCRAFT_ERROR_INTERNAL = 4
} xlscraft_status;

// Optional conversion context. Pass NULL to xlscraft_convert when no options
// are needed; the all-zero structure means the same thing.
typedef struct xlscraft_options {
  // Workbook password as a NUL-terminated UTF-8 string. NULL means "not
  // supplied" (an encrypted workbook then fails with a message asking for a
  // password); a pointer to "" means an empty password was supplied, which
  // Excel treats as a real password. A password on an unencrypted workbook is
  // ignored.
  const char* password;
} xlscraft_options;

// Converts an in-memory .xls (Excel 97-2003, CFB/BIFF8) image to an in-memory
// .xlsx (ECMA-376) package.
//
// `data`/`size` is the complete .xls file. `options` may be NULL.
// On success `*out_data` points to a malloc-allocated buffer of `*out_size`
// bytes and the caller must release it with xlscraft_free(). On any failure
// `*out_data` is NULL and `*out_size` is 0.
//
// `err_buf` is optional: when it is non-NULL and `err_cap` is non-zero, a
// NUL-terminated diagnostic is written there (truncated to err_cap - 1 bytes)
// on failure, or an empty string on success. Passing NULL with a zero
// capacity disables diagnostics.
//
// Returns one of the xlscraft_status values; the return type is int so
// the ABI does not depend on the compiler's enum representation.
XLSCRAFT_API int xlscraft_convert(const uint8_t* data, size_t size,
                                  const xlscraft_options* options,
                                  uint8_t** out_data, size_t* out_size,
                                  char* err_buf, size_t err_cap);

// Releases a buffer returned through xlscraft_convert's `out_data`. Passing
// NULL is a no-op.
XLSCRAFT_API void xlscraft_free(void* data);

#ifdef __cplusplus
}  // extern "C"
#endif

#endif  // SRC_API_API_H_
