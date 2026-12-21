# Included after each project() (CMAKE_PROJECT_INCLUDE) by build.ps1 for ARM:
# CMake gives clang-cl the depfile options of clang (/clang:-MD /clang:-MF...),
# which ccache does not cache. Use /showIncludes, as for cl.
foreach(lang C CXX)
  if(CMAKE_${lang}_COMPILER_ID STREQUAL "Clang" AND CMAKE_${lang}_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    set(CMAKE_DEPFILE_FLAGS_${lang} "/showIncludes")
    set(CMAKE_${lang}_DEPFILE_FORMAT msvc)
  endif()
endforeach()
