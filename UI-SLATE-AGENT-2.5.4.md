# Folio 2.5.4 dev: Slate UI and Folio Agent

## Slate workbench (new default dark theme)
- New built-in **Folio Slate** theme (index 8, default for new installs):
  flat charcoal surfaces, one blue accent (#2D8CFF), One Dark style syntax
  colours for the advanced editor. All text roles pass WCAG AA 4.5:1.
- Header keeps the full menu bar and the command search; the F-06 mark now
  sits on a round accent badge; new **AI Agent** button on the right.
- Activity rail: icons only, active item marked by a blue edge bar instead
  of a tile; hover wash clears on leave.
- Explorer keeps its existing toolbar (new file, new folder, open, refresh,
  more). Rows: chevron icons, open/closed folder glyphs, no indent guides,
  blue-tinted selection.
- Tab strip (40 px): home, previous/next tab, flat rounded tabs without the
  underline, split and run buttons on the right.
- Status bar: error / warning / info counts with icons, coloured when non-zero.
- Toned-down minimap.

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
