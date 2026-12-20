# Folio 2.5 preview: extension foundation
Optional Python 3.9+ helper; no Python or Node process at idle. Node is only invoked explicitly. This is not a full VS Code implementation. VSIX extraction does not execute extension code. Use only trusted extensions: Node commands run with your own privileges, not in a sandbox.

From source: `python3 extensions/folio-ext.py list`. Installed package: `python3 /usr/share/folio/extensions/folio-ext.py list`. Other subcommands: `search QUERY`, `download publisher.name`, `install /path/file.vsix`, `remove publisher.name`, `theme publisher.name 0 /tmp/theme.json` (then import in Color Themes), `run publisher.name command.id --trust`. Only a few CommonJS APIs (command registration/dispatch, messages, default configuration) are supported. No live document API, webviews, grammar engine, icon mapping or activation event scheduling yet. Theme conversion reads JSONC and `include` chains and maps workbench colors plus TextMate token colors to Folio's syntax colors. `languages publisher.name DIR --known "exts"` writes Folio custom-language definitions for contributed languages whose extensions are not built in (comments/strings from the language configuration, keywords from simple grammar word lists). Downloads follow Open VSX's redirect to openvsx.eclipsecontent.org and are verified against the published SHA-256. The GUI uses machine-readable subcommands (`ls`, `records-search`, `records-popular`, `details`, `market-details publisher.name`) that print one tab-separated record per line. `records-search` understands VS Code's `@category:"Themes"` prefix (also `"Programming Languages"`, `"Snippets"`, ...). Marketplace icons and README/changelog text are cached in `$XDG_CACHE_HOME/folio/extensions` (default `~/.cache/folio/extensions`, mode 0700), capped at 400 files with the oldest pruned first.

Team workflow: shared Git remote, fetch, fast-forward-only pull and push; no live simultaneous co-editing, shared cursors or relay. Configure remote and credentials with Git before use. Save work before pulling. No automatic merge.

## Extensions view (2.7 dev)

The Extensions activity opens a VS Code-style side bar view instead of the old full-page screen.

![Extensions view](docs/screenshots/extensions-sidebar.svg)

- **Title bar:** Filter (Show Installed / Popular; Category Themes / Programming Languages / Snippets, which search with `@category:`), Refresh, Clear search results (while a query is set) and `...` (Install from VSIX..., Show Installed Extensions, Show Popular Extensions, Refresh, Clear Extensions Search Results).
- **Search box** "Search Extensions in Open VSX": searches as you type (debounced); Enter searches at once. `@installed` and `@popular` filter locally.
- **Sections:** INSTALLED, POPULAR (Open VSX's most downloaded, shown when the box is empty) and MARKETPLACE (search results); each collapses and shows a count badge.
- **Rows:** 42 px icon, name, version (installed) or downloads and rating (marketplace), description, publisher, then the row's action: **Install** for marketplace items; **Set Theme** (Set Color Theme) and a gear menu (Open, Set Color Theme, Copy Extension ID, Uninstall) for installed ones. Installing downloads the VSIX, checks its SHA-256 and unpacks it; nothing runs.

![Search results for "theme"](docs/screenshots/extensions-search-theme.svg)

Clicking a row opens an **extension editor tab** ("Extension: Name"): icon, name, version, publisher, installs, rating and description; Install or Set Color Theme (a menu when the extension has several themes), Uninstall and an Installed badge; Details (the README), Features (contributed color themes, each with Apply, plus languages and commands) and Changelog tabs; and an info column (identifier, version, last updated, publisher, license, runtime, categories, Open VSX and repository links).

| Details | Features |
| --- | --- |
| ![Details](docs/screenshots/extension-editor-details.svg) | ![Features](docs/screenshots/extension-editor-features.svg) |

| Set Color Theme | `...` menu |
| --- | --- |
| ![Set Color Theme](docs/screenshots/extension-set-color-theme.svg) | ![More actions](docs/screenshots/extensions-more-menu.svg) |

Memory: icon textures are created only for rows on screen (three new decodes per frame) and freed when they scroll away; closing the view frees them and trims the heap.

Not like VS Code (yet): no Recommended / Outdated / Disabled sections or `@recommended`, `@updates`, `@enabled` filters; no enable/disable, auto-update, sync or pre-release toggles; no Extension Pack / Dependencies / Runtime Status tabs; no sort menu; Features lists color themes, languages and commands only (no keybindings, settings, views or snippets); ratings and installs come from Open VSX rather than the Visual Studio Marketplace.
