# Tests land with the first milestone (see docs/DESIGN.md §7).
if(XLSCRAFT_BUILD_TESTS)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  include_directories(${CMAKE_SOURCE_DIR})
  include(FetchContent)
  FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.14.0
  )
  set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
  FetchContent_GetProperties(googletest)
  if(NOT googletest_POPULATED)
    FetchContent_Populate(googletest)
    add_subdirectory(${googletest_SOURCE_DIR} ${googletest_BINARY_DIR}
                     SYSTEM EXCLUDE_FROM_ALL)
  endif()

  include(GoogleTest)
  add_executable(m1_globals_test m1_globals_test.cc)
  target_link_libraries(m1_globals_test PRIVATE xlscraft_xls GTest::gtest_main)
  gtest_discover_tests(m1_globals_test)

  add_executable(m1_sst_test m1_sst_test.cc)
  target_link_libraries(m1_sst_test PRIVATE xlscraft_xls GTest::gtest_main)
  gtest_discover_tests(m1_sst_test)

  add_executable(m1_sheet_test m1_sheet_test.cc)
  target_link_libraries(m1_sheet_test PRIVATE xlscraft_xls GTest::gtest_main)
  gtest_discover_tests(m1_sheet_test)

  add_executable(m1_xlsx_test m1_xlsx_test.cc cfb_test_util.cc)
  target_link_libraries(m1_xlsx_test
                        PRIVATE xlscraft_cfb xlscraft_xls xlscraft_xlsx miniz
                                GTest::gtest_main)
  gtest_discover_tests(m1_xlsx_test)

  add_executable(m2_cell_test m2_cell_test.cc)
  target_link_libraries(m2_cell_test PRIVATE xlscraft_xls GTest::gtest_main)
  gtest_discover_tests(m2_cell_test)

  add_executable(m2_xlsx_test m2_xlsx_test.cc cfb_test_util.cc)
  target_link_libraries(m2_xlsx_test
                        PRIVATE xlscraft_cfb xlscraft_xls xlscraft_xlsx miniz
                                GTest::gtest_main)
  gtest_discover_tests(m2_xlsx_test)

  add_executable(m2_styles_test m2_styles_test.cc)
  target_link_libraries(m2_styles_test PRIVATE xlscraft_xls GTest::gtest_main)
  gtest_discover_tests(m2_styles_test)

  add_executable(m2_robustness_test m2_robustness_test.cc)
  target_link_libraries(m2_robustness_test PRIVATE xlscraft_xls GTest::gtest_main)
  gtest_discover_tests(m2_robustness_test)

  add_executable(m2_layout_test m2_layout_test.cc)
  target_link_libraries(m2_layout_test
                        PRIVATE xlscraft_xls xlscraft_xlsx miniz
                                GTest::gtest_main)
  gtest_discover_tests(m2_layout_test)

  add_executable(m2_merged_test m2_merged_test.cc)
  target_link_libraries(m2_merged_test
                        PRIVATE xlscraft_xls xlscraft_xlsx miniz
                                GTest::gtest_main)
  gtest_discover_tests(m2_merged_test)

  add_executable(m3_rpn_test m3_rpn_test.cc ../src/xls/formula.cc)
  target_link_libraries(m3_rpn_test PRIVATE xlscraft_xls GTest::gtest_main)
  gtest_discover_tests(m3_rpn_test)

  add_executable(m3_xlsx_test m3_xlsx_test.cc cfb_test_util.cc)
  target_link_libraries(m3_xlsx_test
                        PRIVATE xlscraft_cfb xlscraft_xls xlscraft_xlsx miniz
                                GTest::gtest_main)
  gtest_discover_tests(m3_xlsx_test)

  add_executable(m3_shared_test m3_shared_test.cc)
  target_link_libraries(m3_shared_test PRIVATE xlscraft_xls GTest::gtest_main)
  gtest_discover_tests(m3_shared_test)

  add_executable(m3_e2e_test m3_e2e_test.cc cfb_test_util.cc)
  target_link_libraries(m3_e2e_test
                        PRIVATE xlscraft_cfb xlscraft_xls xlscraft_xlsx miniz
                                GTest::gtest_main)
  gtest_discover_tests(m3_e2e_test)

  add_executable(m4_globals_test m4_globals_test.cc)
  target_link_libraries(m4_globals_test
                        PRIVATE xlscraft_xls xlscraft_xlsx miniz
                                GTest::gtest_main)
  gtest_discover_tests(m4_globals_test)

  add_executable(m4_sheet_test m4_sheet_test.cc)
  target_link_libraries(m4_sheet_test
                        PRIVATE xlscraft_xls xlscraft_xlsx miniz
                                GTest::gtest_main)
  gtest_discover_tests(m4_sheet_test)

  add_executable(m4_styles_test m4_styles_test.cc cfb_test_util.cc)
  target_link_libraries(m4_styles_test
                        PRIVATE xlscraft_cfb xlscraft_xls xlscraft_xlsx miniz
                                GTest::gtest_main)
  gtest_discover_tests(m4_styles_test)

  add_executable(m6_encryption_test m6_encryption_test.cc)
  target_link_libraries(m6_encryption_test
                        PRIVATE xlscraft_xls GTest::gtest_main)
  gtest_discover_tests(m6_encryption_test)

  add_executable(m6_crypto_test m6_crypto_test.cc)
  target_link_libraries(m6_crypto_test
                        PRIVATE xlscraft_base xlscraft_xls GTest::gtest_main)
  gtest_discover_tests(m6_crypto_test)

  # C API gate: every assertion goes through the extern "C" surface in
  # src/api/api.h; the test-only helpers build the CFB/BIFF8 inputs.
  add_executable(m7_api_test m7_api_test.cc cfb_test_util.cc)
  target_link_libraries(m7_api_test
                        PRIVATE xlscraft_api miniz GTest::gtest_main)
  gtest_discover_tests(m7_api_test)

  # CLI gate: runs the real binary as a subprocess and reads the package it
  # writes back through the zip helper.
  add_executable(m7_cli_test m7_cli_test.cc cfb_test_util.cc)
  target_link_libraries(m7_cli_test
                        PRIVATE xlscraft_model miniz GTest::gtest_main)
  target_compile_definitions(m7_cli_test
                             PRIVATE XLSCRAFT_CLI_BIN="$<TARGET_FILE:xlscraft>")
  add_dependencies(m7_cli_test xlscraft)
  gtest_discover_tests(m7_cli_test)

  # Real-world corpus gate: drives the library chain over Apache POI HSSF
  # .xls samples kept outside the repo (see REPORT.md). test-only driver; the
  # user-facing CLI arrives in M7.
  add_executable(corpus_convert corpus_convert.cc)
  target_link_libraries(corpus_convert
                        PRIVATE xlscraft_cfb xlscraft_xls xlscraft_xlsx miniz)
  add_test(NAME corpus_hssf_smoke COMMAND ${Python3_EXECUTABLE}
           ${CMAKE_SOURCE_DIR}/tests/corpus_smoke.py
           $<TARGET_FILE:corpus_convert>)
  set_tests_properties(corpus_hssf_smoke PROPERTIES
                       SKIP_RETURN_CODE 77
                       TIMEOUT 900)
endif()
