# layer5 — stable C API (buffer in/out). The implementation is C++, but the
# exported surface is pure C so consumers only need the C declarations; no
# C++ type or exception crosses the boundary.
add_library(xlscraft_api STATIC api.cc)
target_link_libraries(xlscraft_api PUBLIC xlscraft_cfb xlscraft_xls
                                       xlscraft_xlsx)
target_include_directories(xlscraft_api PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_compile_features(xlscraft_api PUBLIC cxx_std_23)
