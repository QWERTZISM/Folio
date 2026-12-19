# Folio Violet editor chrome for CUI v1.5.0's code editor (cui_editor.c):
#  - the caret line's number sits in an accent pill, text in the foreground
#    colour (was secondary text, focus only);
#  - the caret-line band is an accent wash instead of a white wash;
#  - cui_code_editor_result gains first_line / visible_lines so Folio can
#    draw the minimap viewport (CUI_CODE_EDITOR_VIEWPORT marks the patch).
# Colours still come from CUI's theme tokens (ACCENT, FOREGROUND), which
# Folio fills from its own theme, so every theme gets the matching look.
# Idempotent. Usage: cmake -DCUI_SRC=<cui source dir> -P patch-cui-editor.cmake
# Named parameters keep their full value; code text contains ';', which
# would split an ARGN list, so each replacement is its own call.
macro(_folio_open file marker)
  set(_path "${CUI_SRC}/${file}")
  if(NOT EXISTS "${_path}")
    message(FATAL_ERROR "patch-cui-editor: ${_path} not found")
  endif()
  file(READ "${_path}" _text)
  string(FIND "${_text}" "${marker}" _done)
endmacro()
function(_folio_rep old new)
  string(FIND "${_text}" "${old}" _found)
  if(_found EQUAL -1)
    message(FATAL_ERROR "patch-cui-editor: unexpected ${_path}; expected CUI v1.5.0")
  endif()
  string(REPLACE "${old}" "${new}" _out "${_text}")
  set(_text "${_out}" PARENT_SCOPE)
endfunction()

_folio_open(include/cui/cui.h "CUI_CODE_EDITOR_VIEWPORT")
if(_done EQUAL -1)
_folio_rep(
  [=[    int find_matches, find_index; /* with the find bar open: matches, and which one is selected (1 based, 0 none) */
} cui_code_editor_result;]=]
  [=[    int find_matches, find_index; /* with the find bar open: matches, and which one is selected (1 based, 0 none) */
    int first_line, visible_lines; /* folio: first line in view (1 based) and how many fit */
} cui_code_editor_result;
#define CUI_CODE_EDITOR_VIEWPORT 1]=])
file(WRITE "${_path}" "${_text}")
endif()

_folio_open(src/cui_editor.c "folio: caret line pill")
if(_done EQUAL -1)
_folio_rep(
  [=[cui_color num, num_on, band,]=]
  [=[cui_color num, num_on, num_pill, band,]=])
_folio_rep(
  [=[            bool on = p->show_line && line == p->caret_line;
]=]
  [=[            bool on = line == p->caret_line;   /* folio: caret line pill */
            if (on) cui_draw_rect(ui, (cui_rect){ r.x + 6, y + 1, CUI_MAX(0.0f, p->gutter - 12), p->lh - 2 }, CUI_CORNERS(6), p->num_pill);
]=])
_folio_rep(
  [=[    p->num_on = CUI_C(ui, TEXT_SECONDARY);
    p->band = cui_alpha(fg, dark ? 0.05f : 0.04f);]=]
  [=[    p->num_on = CUI_C(ui, FOREGROUND);
    p->num_pill = cui_alpha(acc, dark ? 0.40f : 0.24f);
    p->band = cui_alpha(acc, dark ? 0.08f : 0.06f);]=])
_folio_rep(
  [=[    res.length = E.len;
    return res;]=]
  [=[    res.length = E.len;
    res.first_line = f.lh > 0 ? (int)(E.st->sy / f.lh) + 1 : 1;
    res.visible_lines = f.lh > 0 ? (int)(f.view_h / f.lh) : 0;
    return res;]=])
file(WRITE "${_path}" "${_text}")
endif()
