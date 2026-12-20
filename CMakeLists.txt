cmake_minimum_required(VERSION 3.16)
project(folio VERSION 2.6.1 LANGUAGES C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)

# Folio ships as an optimised build: a plain `cmake -S . -B build` used to
# configure with no build type, i.e. no optimisation at all. Debug and the
# other build types are still chosen with -DCMAKE_BUILD_TYPE=...
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING
      "Build type (Release, MinSizeRel, RelWithDebInfo, Debug)" FORCE)
  set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS
               Release MinSizeRel RelWithDebInfo Debug)
endif()

option(FOLIO_CORE_ONLY "Build the testable core without GUI" OFF)
option(FOLIO_ULTRALITE "Private SDL2 CPU-only profile" OFF)
option(FOLIO_ULTRALITE_PRIVATE_SDL
       "Confirm that SDL2_DIR points to the private UltraLite SDL build" OFF)
option(FOLIO_SANITIZERS "Build Folio targets with ASan and UBSan" OFF)
option(FOLIO_WARNINGS "Enable compiler warnings for Folio-owned targets" ON)
option(FOLIO_REQUIRE_CLANGD "Fail configuration when clangd is unavailable" OFF)
option(FOLIO_FUZZERS "Build libFuzzer coverage-guided parser fuzz targets (Clang only)" OFF)
option(FOLIO_OFFLINE "Fail instead of downloading dependencies" OFF)
option(FOLIO_COLLAB_HOST
       "Build optional collaboration helper and self-hostable relay" OFF)
option(BUILD_TESTING "Build Folio tests" ON)
option(FOLIO_LTO "Link-time optimisation in Release/MinSizeRel builds" ON)
option(FOLIO_SIZE_OPT
       "Release/MinSizeRel: drop unused sections and strip the binary" ON)
set(FOLIO_OPT_LEVEL "s" CACHE STRING
    "Release optimisation level: s (smallest RSS, default), 2 or 3 (CMake's default)")
set_property(CACHE FOLIO_OPT_LEVEL PROPERTY STRINGS s 2 3)

set(FOLIO_CUI_DIR "" CACHE PATH "Local checkout of CUI v1.5.0")
set(CUI_PLATFORM "sdl2" CACHE STRING "CUI window backend")

if(FOLIO_ULTRALITE AND NOT FOLIO_ULTRALITE_PRIVATE_SDL)
  message(FATAL_ERROR
    "FOLIO_ULTRALITE requires the private static SDL build. "
    "Use scripts/build-ultralite.sh, which sets "
    "FOLIO_ULTRALITE_PRIVATE_SDL=ON and SDL2_DIR.")
endif()

if(APPLE)
  # BSD and Darwin extensions (strcasecmp, forkpty, ...) next to POSIX.
  add_compile_definitions(_DARWIN_C_SOURCE)
endif()

if(WIN32)
  # MinGW-w64 (MSYS2 UCRT64): POSIX shims force-included into every file.
  # Applied to Folio's own targets in folio_target_defaults().
  set(FOLIO_WIN_COMPAT ${CMAKE_CURRENT_SOURCE_DIR}/compat/win)
endif()

# Release builds (memory profile in docs/MEMORY.md). Applied with directory
# scope before CUI is added, so the bundled CUI gets the same flags.
#  - -Os instead of CMake's -O3 (FOLIO_OPT_LEVEL): resident code pages are
#    part of idle RSS. Measured at 1440x900: -Os 16.3 MiB idle RSS and a
#    1.0 MiB binary, -O2 16.4 MiB / 1.2 MiB, -O3 16.7 MiB / 1.5 MiB; -Os
#    costs ~8% more CPU while scrolling continuously, nothing at idle.
#  - -ffunction-sections/-fdata-sections + --gc-sections (ELF) or
#    -dead_strip (macOS) drop unreferenced code and data.
#  - -s strips the symbol table from the shipped binary (ELF/PE).
#  - LTO where CheckIPOSupported confirms it; not with sanitizers or
#    fuzzers, and not yet on Windows (MinGW).
# Debug and RelWithDebInfo are left untouched.
set(FOLIO_OPT_CONFIGS "$<OR:$<CONFIG:Release>,$<CONFIG:MinSizeRel>>")
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang" AND FOLIO_OPT_LEVEL MATCHES "^[s23]$")
  string(REGEX REPLACE "-O[0-3s]" "-O${FOLIO_OPT_LEVEL}"
         CMAKE_C_FLAGS_RELEASE "${CMAKE_C_FLAGS_RELEASE}")
endif()
if(FOLIO_SIZE_OPT AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options("$<${FOLIO_OPT_CONFIGS}:-ffunction-sections;-fdata-sections>")
  if(APPLE)
    add_link_options("$<${FOLIO_OPT_CONFIGS}:LINKER:-dead_strip>")
  elseif(WIN32)
    # MinGW: strip only; section GC and LTO stay off until Windows CI covers them.
    add_link_options("$<${FOLIO_OPT_CONFIGS}:-s>")
  else()
    add_link_options("$<${FOLIO_OPT_CONFIGS}:LINKER:--gc-sections;-s>")
  endif()
endif()
if(FOLIO_LTO AND NOT WIN32 AND NOT FOLIO_SANITIZERS AND NOT FOLIO_FUZZERS)
  include(CheckIPOSupported)
  check_ipo_supported(RESULT FOLIO_IPO_SUPPORTED OUTPUT FOLIO_IPO_ERROR LANGUAGES C)
  if(FOLIO_IPO_SUPPORTED)
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_MINSIZEREL ON)
  else()
    message(STATUS "Folio: LTO not supported by this toolchain (${FOLIO_IPO_ERROR})")
  endif()
endif()

find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(JSONC REQUIRED IMPORTED_TARGET json-c)
pkg_check_modules(SQLITE REQUIRED IMPORTED_TARGET sqlite3)
pkg_check_modules(ARCHIVE REQUIRED IMPORTED_TARGET libarchive)
pkg_check_modules(VTERM QUIET IMPORTED_TARGET vterm)
find_library(UTIL_LIBRARY util)

function(folio_target_defaults target)
  if(WIN32)
    target_include_directories(${target} BEFORE PRIVATE ${FOLIO_WIN_COMPAT})
    target_compile_options(${target} PRIVATE -include ${FOLIO_WIN_COMPAT}/folio_win.h)
    target_compile_definitions(${target} PRIVATE _WIN32_WINNT=0x0A00 WIN32_LEAN_AND_MEAN)
  endif()
  if(FOLIO_WARNINGS AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(${target} PRIVATE -Wall -Wextra)
  endif()
  if(FOLIO_SANITIZERS)
    if(NOT CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
      message(FATAL_ERROR "FOLIO_SANITIZERS requires GCC or Clang")
    endif()
    target_compile_options(${target} PRIVATE
      -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(${target} PRIVATE -fsanitize=address,undefined)
  endif()
endfunction()

set(FOLIO_CORE_SOURCES
  core.c
  editing.c
  theme.c
  lsp.c
  workspace.c
  tools_extra.c
  preview_worker.c
  piece.c
  lsp_edit.c
  pty_session.c
  advanced.c
  syntax.c
  icon_theme.c
  semantic.c
  git_graph.c
  explorer_fs.c
  session_store.c
  result_tag.c
  helper_protocol.c
  collab_crdt.c
  collab_wire.c
  collab_client.c
  agent.c
  ext_meta.c
)
if(WIN32)
  list(REMOVE_ITEM FOLIO_CORE_SOURCES explorer_fs.c)
  list(APPEND FOLIO_CORE_SOURCES explorer_fs_win.c win_compat.c)
endif()
add_library(folio-core STATIC ${FOLIO_CORE_SOURCES})
folio_target_defaults(folio-core)
target_link_libraries(folio-core PUBLIC
  PkgConfig::JSONC
  Threads::Threads
  PkgConfig::SQLITE
  PkgConfig::ARCHIVE
)
if(UTIL_LIBRARY)
  target_link_libraries(folio-core PUBLIC ${UTIL_LIBRARY})
endif()
if(WIN32)
  # POSIX regex for the agent's search tool comes from libsystre (TRE).
  find_library(SYSTRE_LIBRARY systre REQUIRED)
  target_link_libraries(folio-core PUBLIC ${SYSTRE_LIBRARY} psapi)
endif()

if(FOLIO_FUZZERS)
  if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR
      "FOLIO_FUZZERS requires Clang with libFuzzer "
      "(configure with -DCMAKE_C_COMPILER=clang)")
  endif()
  # Instrument a separate copy of the core so normal targets in the same
  # build tree are not coverage-instrumented.
  add_library(folio-core-fuzz STATIC ${FOLIO_CORE_SOURCES})
  target_compile_options(folio-core-fuzz PRIVATE
    -Wall -Wextra
    -fsanitize=fuzzer-no-link,address,undefined
    -fno-omit-frame-pointer)
  target_link_libraries(folio-core-fuzz PUBLIC
    PkgConfig::JSONC
    Threads::Threads
    PkgConfig::SQLITE
    PkgConfig::ARCHIVE
  )
  if(UTIL_LIBRARY)
    target_link_libraries(folio-core-fuzz PUBLIC ${UTIL_LIBRARY})
  endif()
  function(folio_add_fuzzer target selector)
    add_executable(${target} tests/fuzz/fuzz_parsers.c)
    target_compile_definitions(${target} PRIVATE
      FOLIO_FUZZ_TARGET=${selector})
    target_compile_options(${target} PRIVATE
      -Wall -Wextra
      -fsanitize=fuzzer-no-link,address,undefined
      -fno-omit-frame-pointer)
    target_link_options(${target} PRIVATE
      -fsanitize=fuzzer,address,undefined)
    target_link_libraries(${target} PRIVATE folio-core-fuzz)
  endfunction()
  folio_add_fuzzer(folio-fuzz-helper 1)
  folio_add_fuzzer(folio-fuzz-collab-batch 2)
  folio_add_fuzzer(folio-fuzz-collab-presence 3)
  folio_add_fuzzer(folio-fuzz-crdt-sequence 4)
endif()

if(FOLIO_COLLAB_HOST)
  pkg_check_modules(LIBWEBSOCKETS REQUIRED IMPORTED_TARGET libwebsockets)
  pkg_check_modules(LIBSODIUM REQUIRED IMPORTED_TARGET libsodium)
  add_executable(folio-collab-host
    collab_host.c
    collab_crdt.c
    collab_wire.c
    helper_protocol.c
    core.c
  )
  folio_target_defaults(folio-collab-host)
  target_link_libraries(folio-collab-host PRIVATE
    PkgConfig::JSONC
    PkgConfig::LIBWEBSOCKETS
    PkgConfig::LIBSODIUM
    Threads::Threads
  )
  add_executable(folio-collab-relay
    collab_relay.c
    collab_crdt.c
    collab_wire.c
  )
  folio_target_defaults(folio-collab-relay)
  target_link_libraries(folio-collab-relay PRIVATE
    PkgConfig::JSONC
    PkgConfig::LIBWEBSOCKETS
    PkgConfig::LIBSODIUM
    PkgConfig::SQLITE
    Threads::Threads
  )
  include(GNUInstallDirs)
  install(TARGETS folio-collab-host
          RUNTIME DESTINATION ${CMAKE_INSTALL_LIBEXECDIR}/folio
          COMPONENT relay)
  install(TARGETS folio-collab-relay
          RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
          COMPONENT relay)
  install(FILES packaging/folio-collab-relay.service
          DESTINATION ${CMAKE_INSTALL_LIBDIR}/systemd/system
          COMPONENT relay)
  install(FILES packaging/folio-collab.sysusers
          DESTINATION ${CMAKE_INSTALL_LIBDIR}/sysusers.d
          RENAME folio-collab.conf
          COMPONENT relay)
  install(FILES docs/RELAY.md
          DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/folio
          COMPONENT relay)
endif()

include(GNUInstallDirs)
install(FILES LICENSE NOTICE THIRD-PARTY-NOTICES.md
        DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/folio)

if(NOT FOLIO_CORE_ONLY)
  if(FOLIO_CUI_DIR)
    add_subdirectory("${FOLIO_CUI_DIR}" "${CMAKE_BINARY_DIR}/cui")
  elseif(FOLIO_OFFLINE)
    message(FATAL_ERROR
      "FOLIO_OFFLINE=ON and FOLIO_CUI_DIR is not set; "
      "provide a local CUI v1.5.0 checkout instead of downloading it.")
  else()
    include(FetchContent)
    FetchContent_Declare(cui
      GIT_REPOSITORY https://github.com/yappologistic/CUI.git
      # v1.5.0, pinned to the exact commit verified for Folio 2.5.3+.
      GIT_TAG f9597a30d3bba4f7ef3e0f918e31c28bdcd4d2a3
      GIT_SHALLOW TRUE
      # Low-memory default: 512 px minimum glyph atlas (see ULTRALITE.md),
      # plus the Folio Violet editor gutter / viewport patch
      # (cmake/patch-cui-editor.cmake, docs/UI-VIOLET-2.7.md).
      # FOLIO_CUI_PATCH_REV changes the command when a patch is added, so
      # existing build trees re-run the (idempotent) patch step.
      PATCH_COMMAND ${CMAKE_COMMAND} -DCUI_SRC=<SOURCE_DIR>
                    -DFOLIO_CUI_PATCH_REV=4
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/patch-cui.cmake
    )
    FetchContent_MakeAvailable(cui)
  endif()

  add_executable(folio main.c terminal_ui.c advanced_ui.c agent_ui.c)
  folio_target_defaults(folio)
  if(FOLIO_ULTRALITE)
    target_compile_definitions(folio PRIVATE FOLIO_ULTRALITE=1)
  endif()
  if(VTERM_FOUND)
    target_compile_definitions(folio PRIVATE FOLIO_HAVE_VTERM=1)
    target_link_libraries(folio PRIVATE PkgConfig::VTERM)
  else()
    message(WARNING
      "libvterm not found: interactive PTY tab disabled; "
      "task console remains available")
  endif()

  add_executable(folio-probe probe.c)
  folio_target_defaults(folio-probe)
  target_link_libraries(folio-probe PRIVATE cui::cui)
  cui_app_target(folio-probe)

  target_link_libraries(folio PRIVATE cui::cui folio-core)
  cui_app_target(folio)

  include(GNUInstallDirs)
  install(TARGETS folio RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(FILES folio.desktop
          DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  install(FILES extensions/folio-ext.py extensions/ext_host.cjs
          DESTINATION ${CMAKE_INSTALL_DATADIR}/folio/extensions)
  foreach(size 32 48 64 128 256 512)
    install(FILES packaging/folio-${size}.png
            DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${size}x${size}/apps
            RENAME folio.png)
  endforeach()
endif()

if(BUILD_TESTING)
  enable_testing()

  function(folio_add_test target source test_name)
    add_executable(${target} ${source})
    folio_target_defaults(${target})
    target_link_libraries(${target} PRIVATE folio-core)
    # Keep assertions active in Release tests.
    if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
      target_compile_options(${target} PRIVATE -UNDEBUG)
    endif()
    add_test(NAME ${test_name} COMMAND ${target})
    set_tests_properties(${test_name} PROPERTIES TIMEOUT 30)
  endfunction()

  if(WIN32)
    # Portable subset; the rest exercise POSIX processes, symlinks and ptys.
    folio_add_test(folio-edit-test test_editing.c editing)
    folio_add_test(folio-syntax-test tests/test_syntax.c syntax_languages)
    folio_add_test(folio-semantic-test test_semantic.c semantic_tokens)
    folio_add_test(folio-graph-test test_graph.c git_graph)
    folio_add_test(folio-result-tag-test tests/test_result_tag.c result_tag)
    folio_add_test(folio-ext-meta-test tests/test_ext_meta.c extension_view_helpers)
    return()
  endif()
  folio_add_test(folio-core-test test_core.c core)
  folio_add_test(folio-edit-test test_editing.c editing)
  folio_add_test(folio-language-test test_theme_lsp.c theme_and_protocol)
  folio_add_test(folio-workspace-test test_workspace.c workspace)
  folio_add_test(folio-extra-test test_extra.c piece_and_preview)
  folio_add_test(folio-pty-test test_pty.c pty_shell)
  set_tests_properties(pty_shell PROPERTIES TIMEOUT 10)
  folio_add_test(folio-advanced-test test_advanced.c advanced_editing)
  folio_add_test(folio-new-test test_new.c icon_json_disk)
  folio_add_test(folio-semantic-test test_semantic.c semantic_tokens)
  folio_add_test(folio-syntax-test tests/test_syntax.c syntax_languages)
  folio_add_test(folio-graph-test test_graph.c git_graph)
  folio_add_test(folio-explorer-fs-test tests/test_explorer_fs.c explorer_filesystem)
  folio_add_test(folio-session-test tests/test_session_store.c session_recovery)
  folio_add_test(folio-result-tag-test tests/test_result_tag.c result_tag)
  folio_add_test(folio-helper-protocol-test tests/test_helper_protocol.c
                 helper_protocol)
  folio_add_test(folio-collab-test tests/test_collab.c collaboration)
  folio_add_test(folio-agent-test tests/test_agent.c agent_core)
  folio_add_test(folio-ext-meta-test tests/test_ext_meta.c extension_view_helpers)
  folio_add_test(folio-fuzz-smoke-test tests/test_fuzz_smoke.c fuzz_smoke)
  folio_add_test(folio-accessibility-test tests/test_accessibility.c
                 accessibility_contrast)
  if(UNIX)
    target_link_libraries(folio-accessibility-test PRIVATE m)
  endif()
  folio_add_test(folio-ui-reference-test tests/test_ui_reference.c
                 ui_reference)
  if(UNIX)
    target_link_libraries(folio-ui-reference-test PRIVATE m)
  endif()
  if(VTERM_FOUND)
    folio_add_test(folio-vterm-test tests/test_vterm.c vterm_integration)
    target_link_libraries(folio-vterm-test PRIVATE PkgConfig::VTERM)
  endif()
  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(Python3_Interpreter_FOUND)
    add_test(NAME extension_manager
      COMMAND ${Python3_EXECUTABLE}
              ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_folio_ext.py)
    set_tests_properties(extension_manager PROPERTIES TIMEOUT 30)
    add_test(NAME phase5_protocol
      COMMAND ${Python3_EXECUTABLE}
              ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_phase5_protocol.py)
    set_tests_properties(phase5_protocol PROPERTIES TIMEOUT 30)
    if(FOLIO_COLLAB_HOST)
      add_test(NAME collaboration_host
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_collab_host.py
                $<TARGET_FILE:folio-collab-host>
                $<TARGET_FILE:folio-collab-relay>)
      set_tests_properties(collaboration_host PROPERTIES TIMEOUT 60)
      add_test(NAME collaboration_relay_hardening
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_collab_relay_hardening.py
                $<TARGET_FILE:folio-collab-host>
                $<TARGET_FILE:folio-collab-relay>)
      set_tests_properties(collaboration_relay_hardening
                           PROPERTIES TIMEOUT 120)
      add_test(NAME relay_install_remove
        COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test-relay-install.sh
                ${CMAKE_BINARY_DIR})
      set_tests_properties(relay_install_remove PROPERTIES TIMEOUT 120)
    endif()
    add_test(NAME install_upgrade_remove
      COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test-install-remove.sh
              ${CMAKE_BINARY_DIR})
    set_tests_properties(install_upgrade_remove PROPERTIES TIMEOUT 120)
  endif()

  find_program(FOLIO_CLANGD clangd)
  if(FOLIO_CLANGD)
    add_test(NAME clangd_integration
             COMMAND folio-language-test "${FOLIO_CLANGD}")
    set_tests_properties(clangd_integration PROPERTIES TIMEOUT 30)
  elseif(FOLIO_REQUIRE_CLANGD)
    message(FATAL_ERROR
      "FOLIO_REQUIRE_CLANGD=ON but clangd was not found in PATH")
  endif()
endif()
