# layer2 — BIFF8 record stream (workbook globals parser follows).
add_library(xlscraft_xls STATIC record.cc)
target_link_libraries(xlscraft_xls PUBLIC xlscraft_base xlscraft_model)
target_include_directories(xlscraft_xls PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_compile_features(xlscraft_xls PUBLIC cxx_std_23)
