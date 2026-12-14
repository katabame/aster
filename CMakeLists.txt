cmake_minimum_required(VERSION 3.28)
set(ASTER_VERSION "0.1.0" CACHE STRING "Version of Aster (set from the release tag)")
project(aster VERSION ${ASTER_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

include(GNUInstallDirs)

option(ASTER_BUILD_FCITX "Build the Fcitx5 addon" ON)

option(ASTER_BUNDLED_LLAMA
  "Build llama.cpp from source and link it statically (for systems without a llama.cpp package)" OFF)

if(ASTER_BUNDLED_LLAMA)
  include(FetchContent)
  # Pinned llama.cpp release. Packagers can provide the extracted source with
  # -DFETCHCONTENT_SOURCE_DIR_LLAMA=<dir> to avoid network access.
  FetchContent_Declare(llama
    URL https://github.com/ggml-org/llama.cpp/archive/refs/tags/b9840.tar.gz
    URL_HASH SHA256=6a786175a32873ec25ef66be623fca5d74636cf5128574e1caf6f1e13f43780d
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    EXCLUDE_FROM_ALL)
  set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
  set(LLAMA_BUILD_COMMON OFF CACHE BOOL "" FORCE)
  set(LLAMA_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(LLAMA_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
  set(LLAMA_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(LLAMA_BUILD_SERVER OFF CACHE BOOL "" FORCE)
  set(LLAMA_CURL OFF CACHE BOOL "" FORCE)
  set(LLAMA_OPENSSL OFF CACHE BOOL "" FORCE)
  # Portable binaries: do not tune for the build machine's CPU, but target
  # x86-64 CPUs with AVX2 (Intel Haswell / AMD Excavator and newer) explicitly.
  # ggml would otherwise drop every SIMD extension when SOURCE_DATE_EPOCH is
  # set (as makepkg does), making conversion about 8 times slower.
  set(GGML_NATIVE OFF CACHE BOOL "" FORCE)
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    foreach(ext SSE42 AVX AVX2 FMA F16C BMI2)
      set(GGML_${ext} ON CACHE BOOL "" FORCE)
    endforeach()
  endif()
  FetchContent_MakeAvailable(llama)
  set(ASTER_LLAMA_TARGET llama)
else()
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(LLAMA REQUIRED IMPORTED_TARGET llama)
  set(ASTER_LLAMA_TARGET PkgConfig::LLAMA)
endif()

# Input logic (no model, no Fcitx): romaji, composition, the input session --
add_library(aster-input STATIC
  src/utf8.cpp
  src/romaji.cpp
  src/kana.cpp
  src/composer.cpp
  src/history.cpp
  src/session.cpp
)
target_include_directories(aster-input PUBLIC src)

# Converter core: zenz on llama.cpp ------------------------------------------
add_library(aster-core STATIC
  src/zenz.cpp
  src/worker.cpp
  src/dictionary.cpp
  src/localbackend.cpp
)
find_package(Threads REQUIRED)
target_link_libraries(aster-core PUBLIC aster-input ${ASTER_LLAMA_TARGET} Threads::Threads)
target_compile_options(aster-input PRIVATE -Wall -Wextra)
target_compile_options(aster-core PRIVATE -Wall -Wextra)

# Command line tool for testing conversion ---------------------------------
add_executable(aster-cli src/cli.cpp)
target_link_libraries(aster-cli PRIVATE aster-core)

# Unit tests -----------------------------------------------------------------
enable_testing()
add_executable(aster-test src/test.cpp)
target_link_libraries(aster-test PRIVATE aster-core)
add_test(NAME aster-test COMMAND aster-test)

# Fcitx5 addon ---------------------------------------------------------------
if(ASTER_BUILD_FCITX)
  find_package(Fcitx5Core REQUIRED)
  find_package(Fcitx5ModuleEmoji REQUIRED)

  add_library(aster MODULE src/engine.cpp)
  target_link_libraries(aster PRIVATE aster-core Fcitx5::Core Fcitx5::Module::Emoji)
  target_compile_options(aster PRIVATE -Wall -Wextra)
  set_target_properties(aster PROPERTIES PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/addon-lib)

  set(ASTER_ADDON_LIBDIR "${CMAKE_INSTALL_LIBDIR}/fcitx5")
  install(TARGETS aster DESTINATION "${ASTER_ADDON_LIBDIR}")

  configure_file(data/aster-addon.conf.in ${CMAKE_CURRENT_BINARY_DIR}/aster-addon.conf @ONLY)
  install(FILES ${CMAKE_CURRENT_BINARY_DIR}/aster-addon.conf
          DESTINATION ${CMAKE_INSTALL_DATADIR}/fcitx5/addon RENAME aster.conf)
  install(FILES data/aster.conf
          DESTINATION ${CMAKE_INSTALL_DATADIR}/fcitx5/inputmethod)
  install(FILES data/fcitx-aster.svg
          DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)

  # In-tree layout for the integration test.
  configure_file(data/aster-addon.conf.in ${CMAKE_CURRENT_BINARY_DIR}/test/addon/aster.conf @ONLY)
  configure_file(data/aster.conf ${CMAKE_CURRENT_BINARY_DIR}/test/inputmethod/aster.conf COPYONLY)

  find_package(Fcitx5ModuleTestFrontend QUIET)
  if(Fcitx5ModuleTestFrontend_FOUND)
    add_executable(aster-fcitx-test src/fcitxtest.cpp)
    target_link_libraries(aster-fcitx-test PRIVATE Fcitx5::Core Fcitx5::Module::TestFrontend)
    target_compile_definitions(aster-fcitx-test PRIVATE
      ASTER_TEST_BINARY_DIR="${CMAKE_CURRENT_BINARY_DIR}")
    add_dependencies(aster-fcitx-test aster)
    add_test(NAME aster-fcitx-test COMMAND aster-fcitx-test)
  endif()
endif()

install(TARGETS aster-cli DESTINATION ${CMAKE_INSTALL_BINDIR})
install(PROGRAMS scripts/download-model.sh
        DESTINATION ${CMAKE_INSTALL_BINDIR} RENAME aster-download-model)
install(FILES README.md LICENSE DESTINATION ${CMAKE_INSTALL_DOCDIR})

# Debian / Ubuntu package (cpack -G DEB) ------------------------------------
set(CPACK_PACKAGE_NAME "fcitx5-aster")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_CONTACT "katabame <https://github.com/katabame/aster>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Japanese input method for Fcitx5 powered by Zenzai")
set(CPACK_PACKAGE_DESCRIPTION
  "Aster converts kana to kanji with the zenz GPT-2 model (Zenzai) running on llama.cpp.\n
Run aster-download-model after installing to fetch the model.")
set(CPACK_DEBIAN_PACKAGE_SECTION "utils")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/katabame/aster")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_DEPENDS "fcitx5, curl")
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "fcitx5-modules")
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_STRIP_FILES ON)
include(CPack)
