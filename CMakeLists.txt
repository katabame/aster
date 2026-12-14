cmake_minimum_required(VERSION 3.16)
project(aster VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

include(GNUInstallDirs)

option(ASTER_BUILD_FCITX "Build the Fcitx5 addon" ON)

find_package(PkgConfig REQUIRED)
pkg_check_modules(LLAMA REQUIRED IMPORTED_TARGET llama)

# Converter core (no Fcitx dependency) -------------------------------------
add_library(aster-core STATIC
  src/utf8.cpp
  src/romaji.cpp
  src/kana.cpp
  src/zenz.cpp
  src/composer.cpp
  src/worker.cpp
  src/history.cpp
)
target_include_directories(aster-core PUBLIC src)
find_package(Threads REQUIRED)
target_link_libraries(aster-core PUBLIC PkgConfig::LLAMA Threads::Threads)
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
