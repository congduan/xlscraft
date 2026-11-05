# CLI front end: file IO and diagnostics around the library chain. The C API
# stays buffer-only; this target is the user-facing binary (DESIGN §6.7).
add_executable(xlscraft main.cc)
target_link_libraries(xlscraft PRIVATE xlscraft_cfb xlscraft_xls
                                       xlscraft_xlsx)
target_include_directories(xlscraft PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_features(xlscraft PRIVATE cxx_std_23)
