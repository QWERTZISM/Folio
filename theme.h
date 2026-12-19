#ifndef FOLIO_THEME_H
#define FOLIO_THEME_H
#include <stdint.h>
#include <stdbool.h>
#include "syntax.h"
enum { TH_BG,TH_FG,TH_SIDE,TH_RAIL,TH_STATUS,TH_RAISED,TH_SECONDARY,TH_MUTED,TH_BORDER,TH_ACCENT,TH_ACTIVE,TH_HOVER,TH_HEADER,TH_COUNT };
/* Built-in theme count. Keep in sync with builtins[] in theme.c and with
 * the theme loops in main.c (Settings / Color Themes dialog). */
#define FOLIO_THEME_BUILTIN_COUNT 10
/* Default dark theme for new installs (Folio Violet, 2.7). Folio Slate
 * (index 8) stays selectable. */
#define FOLIO_THEME_DEFAULT_DARK 9
#define FOLIO_THEME_SLATE 8
typedef struct {char name[64]; bool dark; uint32_t c[TH_COUNT];uint32_t syntax[SYN_COUNT];} Theme;
void theme_builtin(Theme *t,int index);
int theme_load(Theme *t,const char *path);
int theme_save(const Theme *t,const char *path);
/* Derived chrome colours. Themes keep their 13 slots; tints such as the
 * active tab wash or the AI card border are computed from them so every
 * theme (built-in, imported or extension) gets matching chrome without new
 * JSON keys. theme_mix returns a*(1-t)+b*t per channel, t in 0..1. */
uint32_t theme_mix(uint32_t a,uint32_t b,float t);
/* An accent wash over one of the theme's surfaces: mix(surface, accent, t). */
uint32_t theme_tint(const Theme *t,int surface,float amount);
#endif
