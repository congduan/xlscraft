# Tests land with the first milestone (see docs/DESIGN.md §7).
if(XLSCRAFT_BUILD_TESTS)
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

  add_executable(m1_globals_test m1_globals_test.cc)
  target_link_libraries(m1_globals_test PRIVATE xlscraft_xls GTest::gtest_main)
  include(GoogleTest)
  gtest_discover_tests(m1_globals_test)
endif()
