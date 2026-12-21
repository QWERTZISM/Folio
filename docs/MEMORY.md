# Folio memory profile

## 2.7 (Folio Violet): measurements

RSS (PSS) in MiB from `/proc/<pid>/smaps_rollup` 5 s after the last input,
1440x900 Xvfb window, the same workspace with `main.c` open, Debian 13
aarch64, Dec 2026. "After Extensions" opens the Extensions view, waits 4 s
for its lists and icons, then returns to Explorer. "Branch" is PR #44
before this work (32a0d8b). Binary size is the `folio` executable (main and
branch unstripped, 2.7 stripped). Smoke-test numbers: repeat runs agree to
within a few KiB, but real desktops and GPUs differ.

| Build | main idle | main after Extensions | main binary | branch idle | branch after Extensions | branch binary | 2.7 idle | 2.7 after Extensions | 2.7 binary |
|---|---|---|---|---|---|---|---|---|---|
| SDL2 default, plain `cmake -S . -B build` | 16.62 (14.15) | 16.66 (14.19) | 2.38 MiB | — | — | — | 15.90 (13.43) | 16.05 (13.57) | 1.01 MiB |
| SDL2 `-DCMAKE_BUILD_TYPE=Release` | 16.19 (13.71) | 16.23 (13.75) | 1.40 MiB | 16.20 (13.72) | 16.55 (14.08) | 1.47 MiB | 15.90 (13.43) | 16.05 (13.57) | 1.01 MiB |
| `lowmem-x11` preset | 10.84 (10.83) | 10.89 (10.89) | 1.40 MiB | 10.82 (10.82) | 11.18 (11.18) | 1.47 MiB | 10.57 (10.57) | 10.70 (10.70) | 1.01 MiB |
| UltraLite (`scripts/build-ultralite.sh`) | 16.73 (14.26) | 16.77 (14.30) | 3.07 MiB | — | — | — | 16.37 (13.89) | 16.48 (14.00) | 2.53 MiB |

On main a plain configure had no build type, so the default build was not
optimised at all; in 2.7 it is Release. Every 2.7 build is at or below main
both idle and after Extensions. UltraLite is larger on disk because SDL is
linked in statically.

### Build flags (Release and MinSizeRel; `CMakeLists.txt`)
- **Release by default.** `cmake -S . -B build` now configures Release.
  Pick another type with `-DCMAKE_BUILD_TYPE=Debug` (or MinSizeRel,
  RelWithDebInfo); Debug and RelWithDebInfo get none of the flags below.
- **`-Os` instead of CMake's `-O3`** (`FOLIO_OPT_LEVEL`, default `s`; `2`
  and `3` are accepted). Resident code pages count towards idle RSS: at
  1440x900, `-Os` measured 16.3 MiB idle and a 1.0 MiB binary, `-O2`
  16.4 MiB / 1.2 MiB, `-O3` 16.7 MiB / 1.5 MiB. `-Os` costs ~8% CPU while
  scrolling continuously and nothing at idle.
- **Section GC** (`FOLIO_SIZE_OPT`, default ON): `-ffunction-sections
  -fdata-sections` with `--gc-sections` (ELF) or `-dead_strip` (macOS) drop
  unreferenced code and data; `-s` strips the symbol table (ELF, MinGW).
- **LTO** (`FOLIO_LTO`, default ON) where CMake's `CheckIPOSupported`
  confirms the toolchain supports it. Off with sanitizers, fuzzers and on
  Windows for now.
- The flags are set before CUI is added, so the bundled CUI is built the
  same way.

### Extensions view memory
Closing the Extensions view (and its extension editor tab) releases what it
held: result/popular tables, extension details, helper output and decoded
icons go back to the OS (`ext_release_view()`, `ext_release_zero()` uses
`madvise(MADV_DONTNEED)` for page-sized ranges on Linux). CUI's per-frame
buffers (draw list, layout nodes, frame arena) and its glyph atlas grow for
the view and CUI only shrinks them every few hundred frames, which an idle
editor never draws. `cmake/patch-cui-editor.cmake` therefore adds
`cui_trim_frame_buffers()`: Folio calls it when the view closes and draws
two more frames, in which the buffers are resized to what a fresh start
would allocate for the visible frame and the atlas is compacted to the
glyphs still in view; then the heap is trimmed. The lists are read again
from `folio-ext.py` when the view reopens.

## 2.5.4 dev (Slate)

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
