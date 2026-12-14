# Folio memory profile (2.5.4 dev, Slate)

Measured with `/proc/<pid>/smaps_rollup` after 5 s idle, 1440x900 window,
`main.c` open, Xvfb, Debian 13 aarch64. Smoke-test numbers, not controlled
benchmarks; real GPUs and desktops differ.

| Build / mode | RSS | PSS | Anonymous |
|---|---|---|---|
| Before (SDL2 + OpenGL via Mesa) | 63.4 MiB | 59.4 MiB | 55.0 MiB |
| Default now (SDL2 + CPU renderer) | 18.3 MiB | 14.0 MiB | 10.0 MiB |
| `lowmem-x11` preset (native X11 + CPU) | 12.7 MiB | 11.3 MiB | 9.5 MiB |

## What changed
- **CPU rendering by default.** The GL driver stack (Mesa/LLVM or a vendor
  driver) was most of Folio's memory. CUI's software renderer redraws only
  damaged regions, so idle CPU stays at zero. GPU rendering is one checkbox
  away: Settings > Appearance > GPU rendering (or `FOLIO_GPU=1`), restart.
  An explicit `CUI_RENDERER` / `SDL_RENDER_DRIVER` in the environment wins.
- **512 px minimum glyph atlas** in every build (was UltraLite only):
  `cmake/patch-cui-atlas.cmake` runs as the CUI FetchContent patch step.
- **Brand mark drawn as runs**: the F logo was ~10,000 one-cell rectangles
  per frame (2 MiB of draw list); it is now ~300 run rectangles.
- **One malloc arena** (`M_ARENA_MAX=1`) and `malloc_trim(0)` after closing a
  tab; advanced-editor models of closed tabs are freed immediately.
- Agent: no resident process; each request is a short-lived `curl` child.

## Lowest memory build
`cmake --preset lowmem-x11 && cmake --build --preset lowmem-x11` uses CUI's
native X11 backend (no SDL). It needs X11 or XWayland; the default SDL2
build keeps native Wayland support, which is why it stays the default.

The remaining ~5 MiB is the window's back buffer (width x height x 4 bytes),
which the incremental software renderer must keep.
