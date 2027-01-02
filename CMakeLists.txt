cmake_minimum_required(VERSION 3.28)
# The version of these sources. Packages may pass -DASTER_VERSION=<version>.
# Not a cached default: a build directory would keep the version of its
# first configure, and the update check would then tell of a release that
# is already installed.
set(ASTER_SOURCE_VERSION "0.31.1")
get_property(aster_version_help CACHE ASTER_VERSION PROPERTY HELPSTRING)
if(aster_version_help STREQUAL "Version of Aster (set from the release tag)")
  unset(ASTER_VERSION CACHE) # the default an older CMakeLists.txt cached
endif()
if(NOT ASTER_VERSION)
  set(ASTER_VERSION "${ASTER_SOURCE_VERSION}")
endif()
project(aster VERSION ${ASTER_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF) # (there are none; Ninja would look in every file)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

include(GNUInstallDirs)

if(WIN32 OR EMSCRIPTEN)
  set(ASTER_FCITX_DEFAULT OFF)
else()
  set(ASTER_FCITX_DEFAULT ON)
endif()
option(ASTER_BUILD_FCITX "Build the Fcitx5 addon" ${ASTER_FCITX_DEFAULT})
option(ASTER_BUILD_WINDOWS "Build the Windows text service and conversion server" ${WIN32})
option(ASTER_BUILD_SETTINGS "Build the settings window for Linux (needs Qt 6)" OFF)
option(ASTER_TIP_ONLY
  "Build only the Windows text service DLL, without llama.cpp (for the 32-bit DLL)" OFF)

if(WIN32)
  add_compile_definitions(UNICODE _UNICODE NOMINMAX _CRT_SECURE_NO_WARNINGS)
  if(MSVC)
    add_compile_options(/utf-8 /EHsc /permissive-)
    # The DLL is loaded into every application: no Visual C++ runtime DLLs.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  else()
    add_link_options(-static -static-libgcc -static-libstdc++)
  endif()
endif()
if(EMSCRIPTEN)
  # The page to try Aster in (web/): one thread, since GitHub Pages cannot send the headers
  # that more of them need.
  add_compile_options(-msimd128 -fwasm-exceptions
    "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include cerrno -include stdlib.h>") # (llama.cpp needs them)
  add_link_options(-fwasm-exceptions)
endif()
if(MSVC)
  set(ASTER_WARNINGS /W3)
elseif(WIN32)
  # Win32 structures are routinely initialized as {sizeof(x)}, and
  # GetProcAddress results are cast to function types.
  set(ASTER_WARNINGS -Wall -Wextra -Wno-missing-field-initializers -Wno-cast-function-type)
else()
  set(ASTER_WARNINGS -Wall -Wextra)
endif()

# (Those of distributions may be several times slower: Fedora's is for any x86-64, without
# AVX. It has ROCm as well, which takes 100 MB even when the GPU is not used.)
option(ASTER_BUNDLED_LLAMA
  "Build llama.cpp from source, for Aster alone (OFF: use that of the system)" ON)

option(ASTER_VULKAN
  "With ASTER_BUNDLED_LLAMA: let llama.cpp run the model on a GPU, through Vulkan" OFF)

if(ASTER_TIP_ONLY)
  # No converter in this build.
elseif(ASTER_BUNDLED_LLAMA)
  include(FetchContent)
  # Pinned llama.cpp release. Packagers can provide the extracted source with
  # -DFETCHCONTENT_SOURCE_DIR_LLAMA=<dir> to avoid network access.
  FetchContent_Declare(llama
    URL https://github.com/ggml-org/llama.cpp/archive/refs/tags/b9840.tar.gz
    URL_HASH SHA256=6a786175a32873ec25ef66be623fca5d74636cf5128574e1caf6f1e13f43780d
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    EXCLUDE_FROM_ALL)
  if(WIN32 OR EMSCRIPTEN)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
  else()
    # Libraries of our own, for the addon and aster-cli: with its shaders the one for
    # Vulkan has 50 MB.
    set(BUILD_SHARED_LIBS ON CACHE BOOL "" FORCE)
  endif()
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
  if(WIN32 OR EMSCRIPTEN)
    # OpenMP would need vcomp140.dll / libgomp next to the server.
    set(GGML_OPENMP OFF CACHE BOOL "" FORCE)
  endif()
  set(LLAMA_WASM_MEM64 OFF CACHE BOOL "" FORCE) # (Safari does not have that)
  set(GGML_VULKAN ${ASTER_VULKAN} CACHE BOOL "" FORCE)
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    foreach(ext SSE42 AVX AVX2 FMA F16C BMI2)
      set(GGML_${ext} ON CACHE BOOL "" FORCE)
    endforeach()
    set(ASTER_NEEDS_AVX2 ON) # (Zenz::load looks whether the processor has it)
  elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
    # The same for ARM: the dot products of ARMv8.2 (2018 and newer; not the
    # Raspberry Pi 4). Without them conversion would be several times slower.
    set(GGML_CPU_ARM_ARCH armv8.2-a+dotprod CACHE STRING "" FORCE)
    set(ASTER_NEEDS_DOTPROD ON)
  endif()
  # llama.cpp is C++17 (its u8"" literals are char8_t in C++20).
  set(CMAKE_CXX_STANDARD 17)
  FetchContent_MakeAvailable(llama)
  set(CMAKE_CXX_STANDARD 20)
  if(NOT GGML_OPENMP)
    set(ASTER_THREADPOOL ON) # (Zenz keeps the threads)
  endif()
  set(ASTER_LLAMA_TARGET llama ggml-cpu)
  if(ASTER_VULKAN)
    list(APPEND ASTER_LLAMA_TARGET ggml-vulkan)
  endif()
  set(ASTER_LLAMA_LICENSE "${llama_SOURCE_DIR}/LICENSE")
  if(ASTER_NEEDS_DOTPROD AND NOT HAVE_DOTPROD) # (ggml looked)
    message(FATAL_ERROR "The compiler does not take -march=${GGML_CPU_ARM_ARCH}")
  endif()
else()
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(LLAMA REQUIRED IMPORTED_TARGET llama)
  set(ASTER_LLAMA_TARGET PkgConfig::LLAMA)
endif()

# Input logic (no model, no Fcitx): romaji, composition, the input session --
add_library(aster-input STATIC
  src/utf8.cpp
  src/romaji.cpp
  src/romajiedit.cpp
  src/chordedit.cpp
  src/diagnosis.cpp
  src/kanalayout.cpp
  src/kanachords.cpp
  src/kana.cpp
  src/composer.cpp
  src/conjugation.cpp
  src/history.cpp
  src/session.cpp
  src/aftercommit.cpp
  src/meant.cpp
  src/undo.cpp
  src/direct.cpp
  src/englishrun.cpp
  src/autocommit.cpp
  src/proofread.cpp
  src/sendcheck.cpp
  src/sessionsettings.cpp
  src/trial.cpp
  src/selection.cpp
  src/assist.cpp
  src/recentcommits.cpp
  src/retyping.cpp
  src/operations.cpp
  src/phrases.cpp
  src/paste.cpp
  src/pastetext.cpp
  src/reconvert.cpp
  src/dictionary.cpp
  src/protocol.cpp
  src/wordlist.cpp
  src/sharedfile.cpp
  src/blocklist.cpp
  src/forms.cpp
  src/emojiuse.cpp
  src/slips.cpp
  src/towns.cpp
  src/chordfit.cpp
  src/filecheck.cpp
  src/fill.cpp
  src/guide.cpp
  src/grammar.cpp
  src/misuses.cpp
  src/numberstyle.cpp
  src/latinnames.cpp
  src/longreading.cpp
  src/lsp.cpp
  src/ownnotation.cpp
  src/worldtime.cpp
  src/meanings.cpp
  src/shortcodes.cpp
  src/extras.cpp
  src/json.cpp
  src/http.cpp
  src/assistanttext.cpp
  src/assistant.cpp
  src/translation.cpp
  src/unigram.cpp
  src/update.cpp
  src/releasenotes.cpp
  src/usage.cpp
  src/kanjiparts.cpp src/kanjireadings.cpp
  src/lattice.cpp
  src/keyshift.cpp
  src/tokens.cpp
  src/chord.cpp
  src/typedkeys.cpp
  src/keymap.cpp
  src/settingfields.cpp
  src/latin.cpp
  src/discord.cpp
  src/userdictionary.cpp
  src/dictionaries.cpp
  src/backup.cpp
  src/autobackup.cpp
  src/inflection.cpp
  src/computed.cpp
  src/cpushare.cpp
  src/holidays.cpp
  src/symbols.cpp
  src/reading.cpp
  src/restyle.cpp
  src/sentences.cpp
  src/honorific.cpp
  src/apps.cpp
  src/typo.cpp
  src/mixed.cpp
  src/rephrase.cpp
  src/respell.cpp
  src/thumbshift.cpp
  src/notation.cpp
  src/segments.cpp
  src/hepburn.cpp
  src/furigana.cpp
  src/handwriting.cpp
  src/homophones.cpp
  src/learnedwords.cpp
  src/names.cpp
  src/textslips.cpp
  src/textwords.cpp
  src/documents.cpp
  src/contacts.cpp
  src/keypresets.cpp
  src/importwords.cpp
  src/writingstyles.cpp
  src/wordsuggest.cpp
  src/sync.cpp
  src/gpustate.cpp
  src/secret.cpp
  src/synckey.cpp
  third_party/monocypher/monocypher.c
  third_party/puff/puff.c
)
target_include_directories(aster-input PUBLIC src PRIVATE third_party/monocypher third_party/puff)
set_source_files_properties(src/update.cpp PROPERTIES
  COMPILE_DEFINITIONS "ASTER_VERSION_STRING=\"${ASTER_VERSION}\"")
if(WIN32)
  target_sources(aster-input PRIVATE windows/pdftext.cpp)
  target_link_libraries(aster-input PUBLIC winhttp bcrypt)
endif()

target_compile_options(aster-input PRIVATE ${ASTER_WARNINGS})
find_package(Threads REQUIRED)
target_link_libraries(aster-input PUBLIC Threads::Threads) # the Discord presence
enable_testing()

# What stands in for other servers in the tests.
add_library(aster-testserver STATIC EXCLUDE_FROM_ALL src/testserver.cpp)
target_include_directories(aster-testserver PUBLIC src)
target_link_libraries(aster-testserver PUBLIC Threads::Threads)
if(WIN32)
  target_link_libraries(aster-testserver PUBLIC ws2_32)
endif()

if(NOT ASTER_TIP_ONLY)
  # Converter core: zenz on llama.cpp ----------------------------------------
  add_library(aster-core STATIC
    src/zenz.cpp
    src/languagemodel.cpp
    src/translator.cpp
    src/worker.cpp
    src/localbackend.cpp
    src/evaluation.cpp
    src/learntext.cpp
    src/textlooker.cpp
  )
  target_link_libraries(aster-core PUBLIC aster-input ${ASTER_LLAMA_TARGET} Threads::Threads)
  if(ASTER_VULKAN)
    target_compile_definitions(aster-core PRIVATE ASTER_VULKAN)
    if(MSVC)
      # Loaded when it is first used: Windows without a GPU driver has none.
      target_link_libraries(aster-core INTERFACE delayimp)
      target_link_options(aster-core INTERFACE /DELAYLOAD:vulkan-1.dll)
    endif()
  endif()
  foreach(has ASTER_NEEDS_DOTPROD ASTER_NEEDS_AVX2 ASTER_THREADPOOL)
    if(${has})
      target_compile_definitions(aster-core PRIVATE ${has})
    endif()
  endforeach()
  target_compile_options(aster-core PRIVATE ${ASTER_WARNINGS})
endif()

# The page to try Aster in ----------------------------------------------------
if(EMSCRIPTEN)
  foreach(part input convert)
    add_executable(aster-${part}-web web/${part}.cpp)
    set_target_properties(aster-${part}-web PROPERTIES OUTPUT_NAME aster-${part})
    target_compile_options(aster-${part}-web PRIVATE ${ASTER_WARNINGS})
    target_link_options(aster-${part}-web PRIVATE -sMODULARIZE -sALLOW_MEMORY_GROWTH
      -sEXPORT_NAME=${part}Module -sFORCE_FILESYSTEM -sSTACK_SIZE=1MB
      -sEXPORTED_RUNTIME_METHODS=ccall,FS,HEAPU8,UTF8ToString
      -sEXPORTED_FUNCTIONS=_malloc,_free)
  endforeach()
  target_link_libraries(aster-input-web PRIVATE aster-input)
  target_link_options(aster-input-web PRIVATE -sENVIRONMENT=web,node)
  target_link_libraries(aster-convert-web PRIVATE aster-core)
  target_link_options(aster-convert-web PRIVATE -sENVIRONMENT=worker,node -sMAXIMUM_MEMORY=1GB)
  return()
endif()

if(NOT ASTER_TIP_ONLY)
  # Command line tool for testing conversion -------------------------------
  add_executable(aster-cli src/cli.cpp)
  target_link_libraries(aster-cli PRIVATE aster-core)
  target_compile_definitions(aster-cli PRIVATE ASTER_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

  # Unit tests ---------------------------------------------------------------
  add_executable(aster-test src/test.cpp src/testinput.cpp src/testsession.cpp
    src/testselection.cpp src/testdata.cpp src/testsecret.cpp src/testupdate.cpp
    src/testconvert.cpp src/testfiles.cpp)
  target_link_libraries(aster-test PRIVATE aster-core aster-testserver)
  target_compile_definitions(aster-test PRIVATE ASTER_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME aster-test COMMAND aster-test)
endif()

# Windows: TSF text service (DLL) and conversion server --------------------
if(ASTER_BUILD_WINDOWS)
  set(ASTER_ICON_PATH "${CMAKE_CURRENT_SOURCE_DIR}/windows/aster.ico")
  function(aster_version_resource target type description name)
    set(ASTER_RC_FILETYPE ${type})
    set(ASTER_RC_DESCRIPTION ${description})
    set(ASTER_RC_NAME ${name})
    set(ASTER_RC_EXTRA "${ARGN}")
    configure_file(windows/version.rc.in ${CMAKE_CURRENT_BINARY_DIR}/${target}.rc @ONLY)
    target_sources(${target} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/${target}.rc)
    target_include_directories(${target} PRIVATE windows/tip)
  endfunction()

  add_library(aster-win STATIC
    windows/common.cpp
    windows/keys.cpp
    windows/colors.cpp
    windows/pipe.cpp
    windows/pipebackend.cpp
    windows/sha256.cpp
  )
  target_include_directories(aster-win PUBLIC windows)
  target_link_libraries(aster-win PUBLIC aster-input Threads::Threads
    advapi32 ole32 oleaut32 shell32 user32)
  target_compile_options(aster-win PRIVATE ${ASTER_WARNINGS})

  add_library(aster-tip SHARED
    windows/tip/dllmain.cpp
    windows/tip/register.cpp
    windows/tip/textservice.cpp
    windows/tip/candidatewindow.cpp
    windows/tip/candidateaccess.cpp
    windows/tip/candidateelement.cpp
    windows/tip/textrenderer.cpp
    windows/tip/displayattr.cpp
    windows/tip/langbar.cpp
    windows/tip/aster.def
  )
  aster_version_resource(aster-tip VFT_DLL "Aster Japanese input method" aster.dll)
  target_link_libraries(aster-tip PRIVATE aster-win gdi32 imm32)
  target_compile_options(aster-tip PRIVATE ${ASTER_WARNINGS})
  set_target_properties(aster-tip PROPERTIES OUTPUT_NAME aster PREFIX "")
  include(windows/arm64x.cmake)

  # The text service in an imitation of TSF (needs nothing).
  add_executable(aster-tip-fake-test windows/tipfaketest.cpp)
  target_link_libraries(aster-tip-fake-test PRIVATE aster-win)
  target_compile_options(aster-tip-fake-test PRIVATE ${ASTER_WARNINGS})
  add_test(NAME aster-tip-fake-test
           COMMAND aster-tip-fake-test $<TARGET_FILE:aster-tip>)
  set_tests_properties(aster-tip-fake-test PROPERTIES TIMEOUT 300)

  # Types into a window through the registered text service (needs
  # regsvr32 aster.dll and an interactive desktop: run explicitly).
  if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    add_executable(aster-tip-test windows/tiptest.cpp)
    target_link_libraries(aster-tip-test PRIVATE aster-win imm32)
  endif()

  if(NOT ASTER_TIP_ONLY)
    add_executable(aster-server WIN32 windows/server.cpp)
    aster_version_resource(aster-server VFT_APP "Aster conversion server" aster-server.exe)
    target_link_libraries(aster-server PRIVATE aster-core aster-win)
    target_compile_options(aster-server PRIVATE ${ASTER_WARNINGS})

    # The settings window.
    add_executable(aster-settings WIN32 windows/settings/main.cpp
      windows/settings/modal.cpp windows/settings/romajiwindow.cpp
      windows/settings/chordwindow.cpp windows/settings/timingwindow.cpp
      windows/settings/handwritingwindow.cpp windows/settings/notationwindow.cpp
      windows/settings/passphrasewindow.cpp windows/settings/releasenotesview.cpp
      windows/settings/textwordswindow.cpp windows/settings/contactswindow.cpp
      windows/settings/keypresetwindow.cpp
      windows/settings/updater.cpp
      windows/settings/updatespage.cpp windows/settings/modelpage.cpp
      windows/settings/usagegraph.cpp windows/settings/trialfield.cpp
      windows/settings/guidewindow.cpp)
    aster_version_resource(aster-settings VFT_APP "Aster settings" aster-settings.exe
      "1 24 \"${CMAKE_CURRENT_SOURCE_DIR}/windows/settings/aster-settings.manifest\"")
    target_link_libraries(aster-settings PRIVATE aster-win comctl32 comdlg32 gdi32 imm32)
    target_compile_options(aster-settings PRIVATE ${ASTER_WARNINGS})
    if(MSVC)
      target_link_options(aster-settings PRIVATE /MANIFEST:NO) # it has its own
    endif()

    # Works the settings window (needs a desktop: run explicitly).
    add_executable(aster-settings-test windows/settingstest.cpp)
    target_link_libraries(aster-settings-test PRIVATE aster-win aster-testserver gdi32)
    target_compile_definitions(aster-settings-test PRIVATE
      ASTER_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    if(MINGW)
      target_link_options(aster-settings-test PRIVATE -municode) # wmain
    endif()

    # Talks to a running aster-server through the pipe.
    add_executable(aster-win-test windows/test.cpp)
    target_link_libraries(aster-win-test PRIVATE aster-win aster-testserver gdi32)
    add_test(NAME aster-win-test
             COMMAND aster-win-test $<TARGET_FILE:aster-server>)

    # Draws the candidate window in each color scheme, with an emoji, and
    # checks its colors (needs a desktop: run explicitly).
    add_executable(aster-candidate-test windows/candidatetest.cpp
                   windows/tip/candidatewindow.cpp windows/tip/candidateaccess.cpp
                   windows/tip/textrenderer.cpp)
    target_link_libraries(aster-candidate-test PRIVATE aster-win gdi32)
  endif()
endif()

# Fcitx5 addon ---------------------------------------------------------------
if(ASTER_BUILD_FCITX)
  find_package(Fcitx5Core REQUIRED)
  find_package(Fcitx5ModuleClipboard REQUIRED)
  find_package(Fcitx5ModuleEmoji REQUIRED)
  find_package(Fcitx5ModuleNotifications REQUIRED)

  add_library(aster MODULE src/engine.cpp)
  target_link_libraries(aster PRIVATE aster-core Fcitx5::Core Fcitx5::Module::Clipboard
                                      Fcitx5::Module::Emoji Fcitx5::Module::Notifications)
  target_compile_options(aster PRIVATE ${ASTER_WARNINGS})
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
    target_link_libraries(aster-fcitx-test PRIVATE Fcitx5::Core Fcitx5::Module::Clipboard
                          Fcitx5::Module::TestFrontend aster-input aster-testserver)
    target_compile_definitions(aster-fcitx-test PRIVATE
      ASTER_TEST_BINARY_DIR="${CMAKE_CURRENT_BINARY_DIR}")
    add_dependencies(aster-fcitx-test aster)
    add_test(NAME aster-fcitx-test COMMAND aster-fcitx-test)
  endif()
endif()

# The settings window for Linux ----------------------------------------------
if(ASTER_BUILD_SETTINGS)
  find_package(Qt6 REQUIRED COMPONENTS Widgets DBus)
  add_library(aster-settings-window STATIC linux/settings/conf.cpp
    linux/settings/common.cpp linux/settings/datapage.cpp linux/settings/fields.cpp
    linux/settings/keyspage.cpp linux/settings/passphrasedialog.cpp
    linux/settings/romajidialog.cpp linux/settings/chorddialog.cpp linux/settings/timingdialog.cpp
    linux/settings/handwritingwindow.cpp linux/settings/trialwidget.cpp
    linux/settings/guidedialog.cpp
    linux/settings/notationdialog.cpp
    linux/settings/diagnosispage.cpp
    linux/settings/contactsdialog.cpp
    linux/settings/textwordsdialog.cpp linux/settings/updatespage.cpp
    linux/settings/usagepage.cpp linux/settings/window.cpp)
  target_include_directories(aster-settings-window PUBLIC linux/settings)
  target_link_libraries(aster-settings-window PUBLIC aster-input Qt6::Widgets Qt6::DBus)
  target_compile_options(aster-settings-window PRIVATE ${ASTER_WARNINGS})
  add_executable(aster-settings linux/settings/main.cpp)
  target_link_libraries(aster-settings PRIVATE aster-settings-window)
  target_compile_options(aster-settings PRIVATE ${ASTER_WARNINGS})
  install(TARGETS aster-settings DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(FILES linux/settings/aster-settings.desktop
          DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)

  # Works the window (an argument: where to put pictures of the pages).
  add_executable(aster-settings-test linux/settings/test.cpp)
  target_link_libraries(aster-settings-test PRIVATE aster-settings-window aster-testserver)
  target_compile_definitions(aster-settings-test PRIVATE
    ASTER_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME aster-settings-test COMMAND aster-settings-test)
  set_tests_properties(aster-settings-test PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
endif()

if(NOT WIN32 AND NOT ASTER_TIP_ONLY)
  install(TARGETS aster-cli DESTINATION ${CMAKE_INSTALL_BINDIR})
  if(ASTER_LLAMA_LICENSE)
    # llama.cpp of our own, where nothing else looks for it.
    foreach(library llama ggml ggml-base ggml-cpu ggml-vulkan)
      if(TARGET ${library})
        set_target_properties(${library} PROPERTIES INSTALL_RPATH "$ORIGIN" PUBLIC_HEADER "")
        install(TARGETS ${library} LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}/aster NAMELINK_SKIP)
      endif()
    endforeach()
    file(RELATIVE_PATH from_bin "${CMAKE_INSTALL_FULL_BINDIR}" "${CMAKE_INSTALL_FULL_LIBDIR}/aster")
    set_target_properties(aster-cli PROPERTIES INSTALL_RPATH "$ORIGIN/${from_bin}")
    if(TARGET aster) # (in lib/fcitx5)
      set_target_properties(aster PROPERTIES INSTALL_RPATH "$ORIGIN/../aster")
    endif()
  endif()
  install(PROGRAMS scripts/download-model.sh
          DESTINATION ${CMAKE_INSTALL_BINDIR} RENAME aster-download-model)
  install(FILES README.md LICENSE DESTINATION ${CMAKE_INSTALL_DOCDIR})
  if(ASTER_LLAMA_LICENSE)
    install(FILES ${ASTER_LLAMA_LICENSE} DESTINATION ${CMAKE_INSTALL_DATADIR}/aster
      RENAME llama.cpp-LICENSE.txt)
  endif()
  install(FILES third_party/monocypher/LICENCE.md DESTINATION ${CMAKE_INSTALL_DATADIR}/aster
    RENAME monocypher-LICENSE.txt)
  install(FILES third_party/puff/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/aster
    RENAME zlib-LICENSE.txt)
  install(DIRECTORY docs DESTINATION ${CMAKE_INSTALL_DOCDIR})
  install(FILES data/emoji-shortcodes.tsv data/emoji-shortcodes-LICENSE.txt
                data/mozc-extras.tsv data/mozc-extras-LICENSE.txt
                data/notation.tsv data/latin-names.tsv data/english-names.tsv data/chords-standard.tsv
                data/usage-notes.tsv data/corrections.tsv
                data/postal-codes.tsv data/towns.tsv data/postal-codes-LICENSE.txt
                data/kanji-parts.tsv data/kanji-parts-LICENSE.txt
                data/strokes.tsv data/strokes-LICENSE.txt
                data/translations.tsv data/translations-LICENSE.txt
                data/synonyms.tsv data/synonyms-LICENSE.txt
                data/romaji-azik.tsv data/romaji-azik-LICENSE.txt
                data/wiktionary-meanings.tsv data/wiktionary-meanings-LICENSE.txt
          DESTINATION ${CMAKE_INSTALL_DATADIR}/aster)
endif()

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
if(ASTER_BUILD_SETTINGS) # until 0.18.0 a package of its own
  set(CPACK_DEBIAN_PACKAGE_PROVIDES "fcitx5-aster-settings (= ${PROJECT_VERSION})")
  set(CPACK_DEBIAN_PACKAGE_CONFLICTS "fcitx5-aster-settings")
  set(CPACK_DEBIAN_PACKAGE_REPLACES "fcitx5-aster-settings")
endif()
set(CPACK_STRIP_FILES ON)
include(CPack)
