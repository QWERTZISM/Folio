# Folio 2.5.4 dev: Slate UI and Folio Agent

## Slate workbench (new default dark theme)
- New built-in **Folio Slate** theme (index 8, default for new installs):
  flat charcoal surfaces, one blue accent (#2D8CFF), One Dark style syntax
  colours for the advanced editor. All text roles pass WCAG AA 4.5:1.
- Header keeps the full menu bar and the command search; the F-06 mark sits
  on a black rounded-square badge; new **AI Agent** button on the right.
- Activity rail: labelled (Explorer, Search, Source Control, Extensions, Run,
  AI Agent, Settings) with a rounded selection tile and a blue edge bar;
  icon-only mode stays available in Settings.
- Explorer gets an "Explorer" title and keeps its existing toolbar (new file, new folder, open, refresh,
  more). Rows: chevron icons, open/closed folder glyphs, no indent guides,
  blue-tinted selection.
- Tab strip (40 px): home, previous/next tab, flat rounded tabs with coloured
  file-type tags, split and run buttons on the right.
- **Ask Folio AI** prompt floating over the editor's bottom-right corner
  (model chip, @ mention of the active file, send); it opens the agent panel.
- **Source Control workbench** rebuilt: commit box with "Commit to <branch>",
  branches (switch, current badge, new), staged / changed files with
  checkboxes (git add / restore --staged) and status letters, repository
  fetch / pull / push; commit graph with Graph/List views, ref pills and
  search; commit details with author, date, message, changed files with
  +/- counts and a coloured per-file patch. All from real git output.
- Status bar: branch, fetch button, error / warning / info counts with
  icons, encoding, language mode button, cursor and indent.
- Toned-down minimap.

## Memory
- Default RSS 63.4 MiB -> 18.3 MiB (PSS 59.4 -> 14.0 MiB); `lowmem-x11`
  preset 12.7 MiB. See `docs/MEMORY.md`.

## Folio Agent (new)
- Cline-style agent panel with Plan/Act modes, tool calls, inline diff
  approval, command approval, auto-approve toggles, follow-up questions and
  completion. OpenAI-compatible and Anthropic APIs. See `docs/AGENT.md`.

## Tests
- New `agent_core` test (request/response for both providers, path
  confinement incl. symlinks, exact replace, tools, approval flow).
- `ui_reference` updated for the Slate tab height and theme; the
  accessibility test now covers every built-in theme.
- Verified end to end against a local mock OpenAI-compatible server under
  Xvfb (screenshots in `docs/screenshots/`).
