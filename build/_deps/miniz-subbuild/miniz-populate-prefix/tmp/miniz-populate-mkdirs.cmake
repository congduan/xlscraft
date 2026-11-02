# Distributed under the OSI-approved BSD 3-Clause License.  See accompanying
# file Copyright.txt or https://cmake.org/licensing for details.

cmake_minimum_required(VERSION 3.5)

file(MAKE_DIRECTORY
  "/home/ubuntu/xlscraft/build/_deps/miniz-src"
  "/home/ubuntu/xlscraft/build/_deps/miniz-build"
  "/home/ubuntu/xlscraft/build/_deps/miniz-subbuild/miniz-populate-prefix"
  "/home/ubuntu/xlscraft/build/_deps/miniz-subbuild/miniz-populate-prefix/tmp"
  "/home/ubuntu/xlscraft/build/_deps/miniz-subbuild/miniz-populate-prefix/src/miniz-populate-stamp"
  "/home/ubuntu/xlscraft/build/_deps/miniz-subbuild/miniz-populate-prefix/src"
  "/home/ubuntu/xlscraft/build/_deps/miniz-subbuild/miniz-populate-prefix/src/miniz-populate-stamp"
)

set(configSubDirs )
foreach(subDir IN LISTS configSubDirs)
    file(MAKE_DIRECTORY "/home/ubuntu/xlscraft/build/_deps/miniz-subbuild/miniz-populate-prefix/src/miniz-populate-stamp/${subDir}")
endforeach()
if(cfgdir)
  file(MAKE_DIRECTORY "/home/ubuntu/xlscraft/build/_deps/miniz-subbuild/miniz-populate-prefix/src/miniz-populate-stamp${cfgdir}") # cfgdir has leading slash
endif()
