add_library(xlscraft_cfb STATIC cfb_reader.cc cfb_writer.cc)
target_link_libraries(xlscraft_cfb PUBLIC xlscraft_base)
target_include_directories(xlscraft_cfb PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_compile_features(xlscraft_cfb PUBLIC cxx_std_23)
