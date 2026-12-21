#ifndef FOLIO_UI_DIALOG_H
#define FOLIO_UI_DIALOG_H
#include <cui/cui.h>
/* Body of a modal dialog whose content can be taller than the window.
 *
 * CUI caps a dialog at the window height minus 48 px but lays its children
 * out in one plain column, so a long form pushed the footer (Cancel / Save)
 * below the bottom edge where it could not be reached.  Wrap everything
 * except the footer in FOLIO_DIALOG_BODY: it is a scroll area that keeps
 * its natural height while it fits and shrinks (scrolling) when it does
 * not, so the title and the footer stay visible at any window size.
 *
 *     cui_dialog(ui, "Title", &open, .width = 520) {
 *         FOLIO_DIALOG_BODY(ui, "my-dialog-body") { ...fields... }
 *         cui_dialog_footer(ui) { ...Cancel / Confirm... }
 *     }
 *
 * The 2 px inset keeps focus rings of full-width fields inside the clip. */
#define FOLIO_DIALOG_BODY(ui, id_) \
    cui_column((ui), .id = (id_), .scroll_y = true, .width = CUI_FILL, .gap = 16, .pad = 2)
#endif
