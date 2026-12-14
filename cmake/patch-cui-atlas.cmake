# Lower CUI's minimum glyph atlas from 1024 to 512 (saves ~768 KiB of
# resident memory per atlas). Idempotent; the atlas still grows on demand.
# Usage: cmake -DCUI_SRC=<cui source dir> -P patch-cui-atlas.cmake
set(_file "${CUI_SRC}/src/cui_text.c")
if(NOT EXISTS "${_file}")
  message(FATAL_ERROR "patch-cui-atlas: ${_file} not found")
endif()
file(READ "${_file}" _text)
string(FIND "${_text}" "#define CUI_ATLAS_MIN 512\n" _done)
if(_done GREATER -1)
  return()
endif()
string(FIND "${_text}" "#define CUI_ATLAS_MIN 1024\n" _found)
if(_found EQUAL -1)
  message(FATAL_ERROR "patch-cui-atlas: unexpected CUI atlas definition")
endif()
string(REPLACE "#define CUI_ATLAS_MIN 1024\n" "#define CUI_ATLAS_MIN 512\n" _text "${_text}")
file(WRITE "${_file}" "${_text}")
