# All of Folio's narrow, idempotent patches to the pinned CUI v1.5.0
# checkout. Usage: cmake -DCUI_SRC=<cui source dir> -P patch-cui.cmake
include(${CMAKE_CURRENT_LIST_DIR}/patch-cui-atlas.cmake)
include(${CMAKE_CURRENT_LIST_DIR}/patch-cui-editor.cmake)
