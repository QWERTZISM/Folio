#ifndef FOLIO_EXT_META_H
#define FOLIO_EXT_META_H
/* Small, UI-free helpers for the Extensions view (side bar + extension
 * editor): icon downscaling, install-count formatting and README cleanup.
 * Kept out of main.c so they can be unit tested (tests/test_ext_meta.c). */
#include <stddef.h>

/* Fit an RGBA8 image of sw x sh into a size x size square (aspect kept,
 * centred, transparent margins) with an alpha-weighted box filter.  dst
 * holds size*size*4 bytes.  Returns 0, or -1 for bad arguments. */
int ext_icon_scale(const unsigned char *src, int sw, int sh, unsigned char *dst, int size);

/* 534 -> "534", 53400 -> "53K", 1234567 -> "1.2M" (VS Code's short form). */
void ext_format_count(long n, char *out, size_t cap);

/* Make a marketplace README readable as plain Markdown in place: drop HTML
 * tags (keeping their text), image references and HTML comments, and
 * collapse the blank lines they leave.  Returns the new length. */
size_t ext_readme_clean(char *text);

/* Open VSX page for "publisher.name": https://open-vsx.org/extension/publisher/name.
 * Returns 0, or -1 when the id is malformed or out does not fit. */
int ext_open_vsx_url(const char *id, char *out, size_t cap);

/* Zero n bytes at p like memset.  On Linux the pages lying entirely inside
 * the range are handed back to the kernel with MADV_DONTNEED (private
 * anonymous memory, e.g. a static table, reads back as zeros), so a table
 * a closed view filled stops counting towards RSS.  Elsewhere: memset. */
void ext_release_zero(void *p, size_t n);
#endif
