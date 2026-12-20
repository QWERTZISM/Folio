# Folio 2.7 dev: Folio Violet workbench

The owner's violet mockup (deep navy/indigo surfaces, one violet accent,
icon rail, Ask Folio AI card) becomes the default design. Folio Slate
stays a built-in theme and can be picked in Settings > Appearance or
View > Color themes.

![Folio Violet](screenshots/violet-editor.svg)

| Source Control (1440x900) | Narrow window (960x700) |
| --- | --- |
| ![Source Control](screenshots/violet-source-control.svg) | ![Narrow](screenshots/violet-narrow.svg) |

The screenshots were captured under Xvfb as PNGs. Each is embedded unchanged
in an SVG wrapper so it could be committed as text; replace them with plain
PNGs whenever convenient.

## How it is built

- **Theme, not hard-coding.** New built-in **Folio Violet** (index 9,
  `FOLIO_THEME_DEFAULT_DARK`) in `theme.c`: editor `#1B1A2F`, sidebar
  `#201F37`, rail `#22223F`, header `#24234A`, selection `#433A78`,
  accent `#8B5CF6`, plus a violet syntax palette. Every text role passes
  WCAG AA 4.5:1 on BG/SIDE/RAISED (tests). Slate is index 8
  (`FOLIO_THEME_SLATE`).
- **Derived tints.** Themes keep their 13 slots, so `.ftheme`/JSON imports
  and extension themes are unchanged. New chrome colours are computed from
  the slots with `theme_mix()` / `theme_tint()` and the `FOLIO_TINT_*` /
  `FOLIO_ALPHA_*` amounts in `ui_tokens.h` (active tab 17%, command pill
  10%, AI card edge 40%, minimap viewport 18% alpha). Every theme gets the
  same chrome in its own accent.
- **Geometry tokens** (`ui_tokens.h`): 52 px icon rail with 48 px items and
  a 42 px selection tile (optional labelled rail 92 px / 70 px items),
  44 px tab strip with a 2 px underline, 340 px command pill (34 px high,
  10 px radius), 8 px tree-row pill radius, 30 px brand tile.

## What changed on screen

- **Header:** accent F tile + "Folio", six menus with icons (File, Edit,
  View, Run, Git, Terminal; Preview now sits in View, Language in Edit), a
  wide "Search or run command..." pill showing the real Quick Open shortcut,
  then notifications (opens Problems; tooltip shows the latest message),
  account (Settings) and a panel toggle for the AI agent panel (replaces the
  AI Agent button). Below 1180 px menus are icon-only and the pill becomes
  a search button.
- **Activity rail:** icons only, 52 px wide at every window width
  (Explorer, Search, Source Control, Extensions, Run; Settings below a
  divider). The active item is a rounded 42 px tile in the selection colour
  with a faint accent edge; hovering an icon shows its name as a tooltip and
  keyboard focus draws an accent ring. Text labels under the icons are off by
  default: turn on Settings > Workbench > Rail labels for the 92 px labelled
  rail (still icons only below 920 px). A settings file written before this
  change without the key gets the icons-only default. The AI agent toggle
  moved to the header.
- **Explorer:** "Explorer" title with new file / new folder / more (Open
  workspace and Refresh moved into more); the workspace root row is a
  normal-weight heading with a folder icon; the selected row is a rounded
  tinted pill.
- **Tabs:** file-type tag, name, close; the active tab is tinted with a
  violet underline; inactive tabs are transparent with thin dividers. The
  home / previous / next buttons left the strip (Ctrl+Tab, Ctrl+Shift+Tab,
  the All tabs menu and View > Workspace home remain).
- **Editor:** the caret line's number sits in an accent pill (always), and
  the caret line gets a faint accent wash while the editor is focused.
- **Minimap:** marks pick up the line's leading token colour; the visible
  range is a translucent accent band instead of a 3 px caret bar.
- **Ask Folio AI:** accent-edged card with a soft accent glow, sparkle,
  title and subtitle, expand/close, model chip, prompt, @ mention, violet
  send. There is no attach button because Folio has no attachment flow.
- **Status bar:** branch, sync, error/warning/info counts | UTF-8, LF,
  language, Ln/Col, Spaces, notifications (toggles task output), with thin
  dividers. The workspace name moved to the Explorer heading.

## CUI patch

The classic editor's gutter is drawn by CUI. `cmake/patch-cui-editor.cmake`
(run with the existing atlas patch from `cmake/patch-cui.cmake` as the
FetchContent patch step, and by `scripts/patch-cui-lite.py`, which
`scripts/build-ultralite.sh` runs) changes four
lines of the pinned CUI v1.5.0. It draws the caret-line pill, makes the band
an accent wash, and adds `first_line` / `visible_lines` to
`cui_code_editor_result` for the minimap viewport (guarded by
`CUI_CODE_EDITOR_VIEWPORT`, so an unpatched local CUI still builds).

## Budgets

- Idle RSS at 1440x900 with a C file open under Xvfb: 18.07 MiB against
  18.09 MiB for 2.6.1 (PSS 13.9 MiB for both). No new dependencies, no
  textures, no per-frame heap. The glow is one shadow quad.
- Idle CPU under Xvfb is not zero in either build (2.6.1: 42-47 ticks per
  5 s; this branch: 49-52), probably from a periodic redraw that 2.6.1 already
  has. Worth a follow-up.

## Keyboard and focus

The header icons, the command pill and the rail items are focusable canvases.
Tab reaches each one, and Enter or Space activates it. Each draws a 2 px accent
focus ring that is separate from its selected or hover state. Arrow-key roving
focus inside the header, rail and tab strip (WAI-ARIA APG toolbar and tabs
patterns) is the next step.

## Extensions view and dialogs

The Extensions activity now opens a VS Code-style side bar view with an
extension editor tab (details in [EXTENSIONS.md](../EXTENSIONS.md)).

| Extensions view | Extension editor |
| --- | --- |
| ![Extensions view](screenshots/extensions-sidebar.svg) | ![Extension editor](screenshots/extension-editor-details.svg) |

Dialogs whose content can be taller than the window (Agent settings, Color
Themes, rename, Language Intelligence, previews, saved-file diff) put their
fields in `FOLIO_DIALOG_BODY` from `ui_dialog.h`, a scrolling body, so the
title and the Cancel / Save row stay on screen at any window size.

| Agent settings, 1440x900 | Agent settings, 1024x640 |
| --- | --- |
| ![1440x900](screenshots/agent-settings-1440x900.svg) | ![1024x640](screenshots/agent-settings-1024x640.svg) |

## Not like the mockup (yet)

- No window glow, rounded outer frame, desktop gradient or lit header
  gradient. The window frame belongs to the OS, and a blur costs CPU.
- Explorer and tabs use Folio's coloured type tags ("C", "TS", "{}"), not the
  mockup's glyph icons.
- The commit graph keeps its own lane palette (blue/green).
- The CUI editor draws a 1 px accent focus border around the focused editor.
