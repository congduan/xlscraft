# model layer — the format-neutral IR is header-only.
add_library(xlscraft_model INTERFACE)
target_include_directories(xlscraft_model INTERFACE ${CMAKE_SOURCE_DIR}/src)
target_compile_features(xlscraft_model INTERFACE cxx_std_23)
