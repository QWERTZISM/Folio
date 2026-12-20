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

# Not editor chrome, but kept in this file so scripts/patch-cui-lite.py
# (which runs it) applies it too: cui_trim_frame_buffers() lets Folio ask
# for CUI's per-frame buffer trim (draw list, nodes, frame arena) at the
# start of the next frame instead of after 600 more frames. Folio calls it
# when a large view such as Extensions closes, since an idle editor draws
# no further frames and the buffers would stay sized for the closed view.
_folio_open(src/cui_core.c "cui_trim_frame_buffers")
if(_done EQUAL -1)
  _folio_rep([=[    ui->peak_since = ui->frame;
}
]=] [=[    ui->peak_since = ui->frame;
}
/* Trim at the start of the next frame, sized by that frame alone. */
void cui_trim_frame_buffers(cui_ctx *ui);
void cui_trim_frame_buffers(cui_ctx *ui) {
    if (!ui) return;
    ui->peak_vtx = ui->peak_idx = ui->peak_cmd = ui->peak_nodes = 0;
    ui->peak_arena = 0;
    ui->peak_since = ui->frame - CUI__TRIM_FRAMES; /* unsigned: frame - since == 600 */
}
]=])
  file(WRITE "${_path}" "${_text}")
endif()

# The glyph atlas grows for a view with many text sizes (Extensions) and
# CUI shrinks it every 300 frames; an idle editor draws none. With the trim
# above asked for, the frame after next moves the glyphs the next frame drew
# into the smallest atlas that holds them and drops the rest (they are
# drawn again when they come back). Folio draws those two frames.
_folio_open(src/cui_text.c "cui__atlas_trim_soon")
if(_done EQUAL -1)
  _folio_rep([=[static void cui__atlas_compact(cui_ctx *ui) {
    uint32_t now = (uint32_t)ui->frame;]=] [=[static void cui__atlas_compact_keep(cui_ctx *ui, uint32_t keep);
static void cui__atlas_compact(cui_ctx *ui) { cui__atlas_compact_keep(ui, CUI__ATLAS_KEEP); }
static cui_ctx *cui__atlas_trim_ui;
static uint32_t cui__atlas_trim_from;
static int cui__atlas_trim_state;
void cui__atlas_trim_soon(cui_ctx *ui);
void cui__atlas_trim_soon(cui_ctx *ui) { cui__atlas_trim_ui = ui; cui__atlas_trim_state = 1; }
static void cui__atlas_compact_keep(cui_ctx *ui, uint32_t keep) {
    uint32_t now = (uint32_t)ui->frame;]=])
  _folio_rep([=[if (now - g->stamp > CUI__ATLAS_KEEP) continue;]=]
             [=[if (now - g->stamp > keep) continue;]=])
  _folio_rep([=[if (now - ui->glyphs[i].stamp <= CUI__ATLAS_KEEP) ord[n++]]=]
             [=[if (now - ui->glyphs[i].stamp <= keep) ord[n++]]=])
  _folio_rep([=[void cui__fonts_begin_frame(cui_ctx *ui) {
]=] [=[void cui__fonts_begin_frame(cui_ctx *ui) {
    if (cui__atlas_trim_state && cui__atlas_trim_ui == ui) {
        if (cui__atlas_trim_state == 1) { cui__atlas_trim_from = (uint32_t)ui->frame; cui__atlas_trim_state = 2; }
        else {
            cui__atlas_trim_state = 0; cui__atlas_trim_ui = NULL;
            if (!ui->atlas_reset_pending && ui->atlas_w > CUI_ATLAS_MIN) {
                ui->atlas_check_frame = ui->frame;
                cui__atlas_compact_keep(ui, (uint32_t)ui->frame - cui__atlas_trim_from);
            }
        }
    }
]=])
  file(WRITE "${_path}" "${_text}")
endif()
_folio_open(src/cui_core.c "cui__atlas_trim_soon")
if(_done EQUAL -1)
  _folio_rep([=[void cui_trim_frame_buffers(cui_ctx *ui);
void cui_trim_frame_buffers(cui_ctx *ui) {
    if (!ui) return;]=] [=[void cui_trim_frame_buffers(cui_ctx *ui);
void cui__atlas_trim_soon(cui_ctx *ui);
void cui_trim_frame_buffers(cui_ctx *ui) {
    if (!ui) return;
    cui__atlas_trim_soon(ui);]=])
  file(WRITE "${_path}" "${_text}")
endif()

# An asked-for trim sizes the per-frame buffers the way a fresh start would
# (the power-of-two capacity CUI grows them to for the next frame) instead
# of keeping twice the need with a 4x margin: closing Extensions then gives
# the same buffer sizes as never having opened it.
_folio_open(src/cui_core.c "cui__trim_tight")
if(_done EQUAL -1)
  _folio_rep([=[static void *cui__trim(cui_ctx *ui, void *p, int *cap, int peak, size_t elem) {
    int want = CUI_MAX(peak * 2, (int)(16384 / elem));
    if (*cap <= want * 2 || (size_t)*cap * elem < 65536) return p;]=]
  [=[static cui_ctx *cui__trim_tight;   /* folio: set by cui_trim_frame_buffers() */
static void *cui__trim(cui_ctx *ui, void *p, int *cap, int peak, size_t elem) {
    int want = CUI_MAX(peak * 2, (int)(16384 / elem));
    if (cui__trim_tight == ui) {
        want = 64;
        while (want < peak) want *= 2;
        if (*cap <= want || (size_t)*cap * elem < 65536) return p;
    } else if (*cap <= want * 2 || (size_t)*cap * elem < 65536) return p;]=])
  _folio_rep([=[    if (ui->arena_cap > 65536 && ui->peak_arena <= (ui->arena_cap - 1) / 4 && !ui->arena_overflow) {
        size_t cap = 1 << 16;
        while (cap < ui->peak_arena * 2) cap *= 2;]=]
  [=[    size_t arena_x = cui__trim_tight == ui ? 1 : 2;
    if (ui->arena_cap > 65536 && ui->peak_arena <= (ui->arena_cap - 1) / (2 * arena_x) && !ui->arena_overflow) {
        size_t cap = 1 << 16;
        while (cap < ui->peak_arena * arena_x) cap *= 2;]=])
  _folio_rep([=[    ui->peak_since = ui->frame;
}
/* Trim at the start of the next frame]=] [=[    ui->peak_since = ui->frame;
    cui__trim_tight = NULL;
}
/* Trim at the start of the next frame]=])
  _folio_rep([=[    cui__atlas_trim_soon(ui);
]=] [=[    cui__atlas_trim_soon(ui);
    cui__trim_tight = ui;
]=])
  file(WRITE "${_path}" "${_text}")
endif()
