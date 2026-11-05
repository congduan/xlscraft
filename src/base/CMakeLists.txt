add_library(xlscraft_base STATIC charset.cc crypto.cc)
target_include_directories(xlscraft_base PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_compile_features(xlscraft_base PUBLIC cxx_std_23)

# Compressed [MS-DOC] pieces are encoded in the document's ANSI code page.
#
# The decoder picks its backend at compile time (src/base/charset.cc): iconv
# where the platform has it, MultiByteToWideChar on Windows, the built-in
# CP1252 table where neither exists. iconv is part of libc on glibc and on
# Apple's libSystem, so the header is the capability test and the library is
# only linked when it exists as a separate one (GNU libiconv, busybox).
# The previous condition additionally required the library on APPLE, which
# silently disabled multibyte decoding on macOS when find_library() missed the
# SDK stub.
find_path(XLSCRAFT_ICONV_INCLUDE_DIR iconv.h)
find_library(XLSCRAFT_ICONV_LIBRARY NAMES iconv)
if(NOT WIN32 AND XLSCRAFT_ICONV_INCLUDE_DIR)
  target_compile_definitions(xlscraft_base PRIVATE XLSCRAFT_HAVE_ICONV)
  if(XLSCRAFT_ICONV_LIBRARY)
    target_link_libraries(xlscraft_base PRIVATE ${XLSCRAFT_ICONV_LIBRARY})
  endif()
  message(STATUS "charset: iconv decoding enabled")
elseif(WIN32)
  message(STATUS "charset: MultiByteToWideChar decoding enabled")
else()
  message(STATUS "charset: no platform decoder, CP1252 fallback only")
endif()
