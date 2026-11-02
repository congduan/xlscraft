# layer4 — ECMA-376 SpreadsheetML writer (miniz + pugixml).
add_library(xlscraft_xlsx STATIC writer.cc)
target_link_libraries(xlscraft_xlsx PUBLIC xlscraft_model)
target_link_libraries(xlscraft_xlsx PRIVATE miniz pugixml)
target_include_directories(xlscraft_xlsx PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_compile_features(xlscraft_xlsx PUBLIC cxx_std_23)
