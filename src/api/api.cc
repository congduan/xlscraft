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

#include "api/api.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cfb/cfb_reader.h"
#include "xls/workbook_parser.h"
#include "xlsx/writer.h"

namespace {

// Writes `message` into the caller's diagnostic buffer, truncating to fit and
// always NUL-terminating. A NULL buffer or zero capacity disables output.
void WriteError(char* err_buf, size_t err_cap, std::string_view message) {
  if (err_buf == nullptr || err_cap == 0) {
    return;
  }
  const size_t count = std::min(message.size(), err_cap - 1);
  std::memcpy(err_buf, message.data(), count);
  err_buf[count] = '\0';
}

// Runs the conversion chain. `package` receives the .xlsx bytes only on
// success; `error` carries the diagnostic otherwise.
xlscraft_status Convert(const uint8_t* data, size_t size,
                        const xlscraft_options* options,
                        std::vector<uint8_t>* package, std::string* error) {
  std::optional<std::string> password;
  if (options != nullptr && options->password != nullptr) {
    // A non-NULL pointer, even to "", means a password was supplied.
    password = std::string(options->password);
  }

  auto reader =
      xlscraft::cfb::CfbReader::Open(std::span<const uint8_t>(data, size));
  if (!reader) {
    *error = reader.error().message;
    return XLSCRAFT_ERROR_INVALID_INPUT;
  }
  auto stream = reader->ReadStream("Workbook");
  if (!stream) {
    *error = stream.error().message;
    return XLSCRAFT_ERROR_INVALID_INPUT;
  }

  xlscraft::xls::ParseOptions parse_options;
  parse_options.password = std::move(password);
  auto workbook = xlscraft::xls::ParseWorkbook(*stream, parse_options);
  if (!workbook) {
    *error = workbook.error().message;
    return XLSCRAFT_ERROR_PARSE;
  }
  auto written = xlscraft::xlsx::Write(*workbook);
  if (!written) {
    *error = written.error().message;
    return XLSCRAFT_ERROR_WRITE;
  }
  *package = std::move(*written);
  return XLSCRAFT_OK;
}

}  // namespace

extern "C" int xlscraft_convert(const uint8_t* data, size_t size,
                                const xlscraft_options* options,
                                uint8_t** out_data, size_t* out_size,
                                char* err_buf, size_t err_cap) {
  // Reset the outputs first so every failure path leaves them in the
  // documented state.
  if (out_data != nullptr) {
    *out_data = nullptr;
  }
  if (out_size != nullptr) {
    *out_size = 0;
  }
  if (out_data == nullptr || out_size == nullptr) {
    WriteError(err_buf, err_cap,
               "invalid argument: out_data or out_size is NULL");
    return XLSCRAFT_ERROR_INVALID_INPUT;
  }
  if (data == nullptr || size == 0) {
    WriteError(err_buf, err_cap, "invalid argument: data is NULL or size is 0");
    return XLSCRAFT_ERROR_INVALID_INPUT;
  }
  if (err_buf != nullptr && err_cap > 0) {
    err_buf[0] = '\0';
  }

  std::vector<uint8_t> package;
  std::string error;
  xlscraft_status status = XLSCRAFT_ERROR_INTERNAL;
  // Internal code reports failures through std::expected; the only exception
  // that can reach here is an allocation failure. Catch everything so no
  // exception unwinds through the C ABI. The messages are static so handling
  // the failure cannot allocate again.
  try {
    status = Convert(data, size, options, &package, &error);
  } catch (const std::bad_alloc&) {
    WriteError(err_buf, err_cap, "internal error: out of memory");
    return XLSCRAFT_ERROR_INTERNAL;
  } catch (...) {
    WriteError(err_buf, err_cap, "internal error");
    return XLSCRAFT_ERROR_INTERNAL;
  }

  if (status != XLSCRAFT_OK) {
    WriteError(err_buf, err_cap, error);
    return status;
  }

  // The public buffer is malloc-owned so callers pair it with xlscraft_free()
  // (a plain free); never mix new[] with free.
  void* buffer = std::malloc(package.size());
  if (buffer == nullptr) {
    WriteError(err_buf, err_cap, "internal error: out of memory");
    return XLSCRAFT_ERROR_INTERNAL;
  }
  std::memcpy(buffer, package.data(), package.size());
  *out_data = static_cast<uint8_t*>(buffer);
  *out_size = package.size();
  return XLSCRAFT_OK;
}

extern "C" void xlscraft_free(void* data) {
  std::free(data);
}
