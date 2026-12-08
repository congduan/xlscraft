// Copyright 2026 The xlscraft Authors. All Rights Reserved.
//
// SPDX-License-Identifier: MIT
//
// Full license text: see the LICENSE file in the repository root.

#ifndef TESTS_XLSX_TEST_UTIL_H_
#define TESTS_XLSX_TEST_UTIL_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "miniz.h"

namespace xlscraft::xlsx::test {

using Bytes = std::vector<uint8_t>;

// Extracts one part from the package; returns an empty string when absent.
inline std::string Part(const Bytes& archive, const char* name) {
  mz_zip_archive zip = {};
  if (!mz_zip_reader_init_mem(&zip, archive.data(), archive.size(), 0)) {
    return {};
  }
  size_t size = 0;
  void* data = mz_zip_reader_extract_file_to_heap(&zip, name, &size, 0);
  std::string content;
  if (data != nullptr) {
    content.assign(static_cast<const char*>(data), size);
    mz_free(data);
  }
  mz_zip_reader_end(&zip);
  return content;
}

inline std::vector<std::string> PartNames(const Bytes& archive) {
  mz_zip_archive zip = {};
  std::vector<std::string> names;
  if (!mz_zip_reader_init_mem(&zip, archive.data(), archive.size(), 0)) {
    return names;
  }
  const mz_uint count = mz_zip_reader_get_num_files(&zip);
  for (mz_uint i = 0; i < count; ++i) {
    char buffer[256] = {};
    mz_zip_reader_get_filename(&zip, i, buffer, sizeof(buffer));
    names.emplace_back(buffer);
  }
  mz_zip_reader_end(&zip);
  return names;
}

}  // namespace xlscraft::xlsx::test

#endif  // TESTS_XLSX_TEST_UTIL_H_
