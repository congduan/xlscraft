cmake_minimum_required(VERSION 3.20)
project(xlscraft LANGUAGES C CXX VERSION 0.1.0)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(XLSCRAFT_BUILD_CLI "Build the xlscraft command line tool" ON)
option(XLSCRAFT_BUILD_TESTS "Build the test suite (fetches googletest)" ON)
option(XLSCRAFT_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)

if(XLSCRAFT_BUILD_TESTS AND NOT XLSCRAFT_BUILD_CLI)
  message(FATAL_ERROR
    "XLSCRAFT_BUILD_TESTS requires XLSCRAFT_BUILD_CLI: the test suite drives "
    "the CLI binary. Configure with -DXLSCRAFT_BUILD_TESTS=OFF for a "
    "library-only build.")
endif()

if(MSVC)
  add_compile_options(/W4 /permissive- /utf-8)
  if(XLSCRAFT_WARNINGS_AS_ERRORS)
    add_compile_options(/WX)
  endif()
else()
  add_compile_options(-Wall -Wextra -Wpedantic)
  if(XLSCRAFT_WARNINGS_AS_ERRORS)
    add_compile_options(-Werror)
  endif()
endif()

# Formatting gate from AGENTS.md. clang-format is a developer tool, not a
# build dependency: the targets exist in every configuration but fail loudly
# when the tool is missing rather than pretending the sources are clean.
find_program(XLSCRAFT_CLANG_FORMAT_EXE NAMES clang-format)
if(XLSCRAFT_CLANG_FORMAT_EXE)
  file(GLOB_RECURSE XLSCRAFT_FORMAT_SOURCES CONFIGURE_DEPENDS
       "${CMAKE_SOURCE_DIR}/src/*.cc" "${CMAKE_SOURCE_DIR}/src/*.h"
       "${CMAKE_SOURCE_DIR}/tests/*.cc" "${CMAKE_SOURCE_DIR}/tests/*.h")
  add_custom_target(format-check
    COMMAND ${XLSCRAFT_CLANG_FORMAT_EXE} --dry-run --Werror
            ${XLSCRAFT_FORMAT_SOURCES}
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    COMMENT "Checking source formatting with clang-format")
  add_custom_target(format
    COMMAND ${XLSCRAFT_CLANG_FORMAT_EXE} -i ${XLSCRAFT_FORMAT_SOURCES}
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    COMMENT "Formatting sources with clang-format")
else()
  add_custom_target(format-check
    COMMAND ${CMAKE_COMMAND} -E echo
            "format-check: clang-format not found on PATH"
    COMMAND ${CMAKE_COMMAND} -E false
    COMMENT "Checking source formatting with clang-format")
endif()

include(FetchContent)
# miniz 3.0.2 declares cmake_minimum_required(VERSION 3.0), which CMake >= 4
# rejects (compatibility with < 3.5 removed). CMAKE_POLICY_VERSION_MINIMUM is
# the official CMake 4 opt-out; it must be set before any FetchContent runs.
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
FetchContent_Declare(
  miniz
  GIT_REPOSITORY https://github.com/richgel999/miniz.git
  GIT_TAG 3.0.2
)
FetchContent_Declare(
  pugixml
  GIT_REPOSITORY https://github.com/zeux/pugixml.git
  GIT_TAG v1.14
)
FetchContent_MakeAvailable(miniz pugixml)

add_subdirectory(src)
if(XLSCRAFT_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
