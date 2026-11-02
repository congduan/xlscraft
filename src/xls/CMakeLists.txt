# layer2 — BIFF8 record stream and workbook globals parser.
add_library(xlscraft_xls STATIC record.cc workbook_parser.cc)
target_link_libraries(xlscraft_xls PUBLIC xlscraft_base xlscraft_model)
target_include_directories(xlscraft_xls PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_compile_features(xlscraft_xls PUBLIC cxx_std_23)
