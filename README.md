<div align="center">

<img src="packaging/folio-128.png" alt="Folio logo" width="96" height="96">

# Folio

**A native, lightweight code editor written in C99 on CUI and SDL2.**

[![GitHub release](https://img.shields.io/github/v/release/zeroexlive/Folio?label=release)](https://github.com/zeroexlive/Folio/releases)
[![Build and release](https://img.shields.io/github/actions/workflow/status/zeroexlive/Folio/release.yml?branch=main&label=Build%20and%20release)](https://github.com/zeroexlive/Folio/actions/workflows/release.yml)
[![License: Apache-2.0](https://img.shields.io/badge/license-Apache--2.0-blue)](LICENSE)
[![Language: C99](https://img.shields.io/badge/language-C99-555555)](CMakeLists.txt)
[![Platforms: Linux | macOS](https://img.shields.io/badge/platforms-Linux%20%7C%20macOS-informational)](#install)

[Install](#install) · [Build from source](#build-from-source) · [Folio Agent](docs/AGENT.md) · [Extensions](EXTENSIONS.md) · [Releases](https://github.com/zeroexlive/Folio/releases)

<br>

<img src="docs/screenshots/violet-editor.svg" alt="The Folio workbench with the Folio Violet design: labelled activity rail, Explorer, tabs, editor and the Ask Folio AI card" width="900">

</div>

---

Folio is a native desktop code editor built with plain C99 and CMake on top of
[CUI](https://github.com/yappologistic/CUI) and SDL2. It renders on the CPU by
default, has no resident helper processes at idle, and targets both modern and
low-end Linux machines, including ARM, as well as macOS on Apple Silicon.

## Table of contents

- [Highlights](#highlights)
- [Screenshots](#screenshots)
- [Install](#install)
- [Build from source](#build-from-source)
- [Usage](#usage)
- [Configuration](#configuration)
- [Folio Agent](#folio-agent)
- [Extensions](#extensions)
- [Performance](#performance)
- [Project structure](#project-structure)
- [Testing](#testing)
- [Project status](#project-status)
- [Contributing](#contributing)
- [Security](#security)
- [License](#license)
- [Acknowledgements](#acknowledgements)

## Highlights

- **Native and small.** A single C99 binary on CUI + SDL2, with json-c,
  SQLite, libarchive and POSIX threads. No Electron, no bundled browser, no
  Python or Node process at idle.
- **Low memory.** CPU rendering by default: about **18.3 MiB RSS** idle with
  the default SDL2 build and **12.7 MiB RSS** with the `lowmem-x11` preset,
  down from 63.4 MiB with SDL2 + OpenGL (smoke-test numbers, see
  [docs/MEMORY.md](docs/MEMORY.md)). GPU rendering is one setting away.
- **240 built-in languages.** A native, data-driven highlighter with a
  dedicated document highlighter for Markdown, AsciiDoc, Org, reStructuredText,
  Typst and others, plus user-defined JSON language definitions
  ([docs/SYNTAX-LANGUAGES.md](docs/SYNTAX-LANGUAGES.md)).
- **Folio Agent (optional).** A Cline-style coding agent for OpenAI-compatible
  and Anthropic APIs. It edits files and runs commands only after your
  explicit approval, and adds no build dependency
  ([docs/AGENT.md](docs/AGENT.md)).
- **Extensions from Open VSX.** Search, download (SHA-256 verified) and
  install extensions; apply their color themes and get highlighting for the
  languages they contribute ([EXTENSIONS.md](EXTENSIONS.md)).
- **Source Control.** Git status, diff, log, stage/unstage, commit, branches,
  fast-forward-only team pull/push, and a graphical commit history with
  commit details.
- **Integrated terminal.** An interactive PTY shell via optional libvterm,
  plus tasks, build/run of the current file and an output console.
- **Language servers.** Multi-document LSP with diagnostics, completion,
  hover, go to definition, references, limited rename and semantic tokens
  (verified against real `clangd`).
- **Everyday comforts.** Session and dirty-buffer recovery, workspace search,
  split editor, minimap, themes and file-icon themes, Markdown preview,
  saved-file diff, and read-only hex, SQLite, archive, JSON and image viewers.

## Screenshots

The default design is **Folio Violet** (navy/indigo surfaces, violet accent,
labelled activity rail). **Folio Slate**, the previous flat charcoal design,
is still a built-in theme. See [docs/UI-VIOLET-2.7.md](docs/UI-VIOLET-2.7.md).

<table>
  <tr>
    <td align="center" width="50%"><img src="docs/screenshots/violet-source-control.svg" alt="Source Control in Folio Violet"><br><sub>Source Control in Folio Violet</sub></td>
    <td align="center" width="50%"><img src="docs/screenshots/slate-editor.png" alt="The Folio Slate theme"><br><sub>Folio Slate as shipped in 2.6.1 (its colours remain a built-in theme)</sub></td>
  </tr>
</table>

<table>
  <tr>
    <td align="center" width="33%"><img src="docs/screenshots/settings-appearance.png" alt="Settings: Appearance"><br><sub>Settings and theme previews</sub></td>
    <td align="center" width="33%"><img src="docs/screenshots/extensions-marketplace.png" alt="Extensions marketplace"><br><sub>Extensions from Open VSX</sub></td>
    <td align="center" width="33%"><img src="docs/screenshots/markdown-highlighting.png" alt="Markdown highlighting"><br><sub>Document highlighting</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/screenshots/source-control.png" alt="Source Control"><br><sub>Source Control and commit graph</sub></td>
    <td align="center"><img src="docs/screenshots/agent-approval.png" alt="Folio Agent approval card"><br><sub>Folio Agent approval card</sub></td>
    <td align="center"><img src="docs/screenshots/extensions-theme.png" alt="Extension color theme"><br><sub>Themes from extensions</sub></td>
  </tr>
</table>

## Install

Prebuilt archives are published on the
**[Releases page](https://github.com/zeroexlive/Folio/releases)**, built and
tested by GitHub Actions. Each archive ships with a `.sha256` checksum.

| Platform | Archive | Status |
|---|---|---|
| Linux x86_64 | `folio-<version>-linux-x86_64.tar.gz` | Available |
| Linux arm64 | `folio-<version>-linux-arm64.tar.gz` | Available |
| macOS Apple Silicon (arm64) | `folio-<version>-macos-arm64.tar.gz` | Attached to a release when its CI job completes |
| macOS Intel | — | Not built (Homebrew lacks Intel bottles for several dependencies) |
| Windows | — | In progress (the terminal and task runner need a ConPTY port) |

### Linux

The Linux archives are built on Ubuntu 24.04 and use these **system
libraries** at runtime: SDL2, json-c, SQLite 3, libarchive, libvterm,
libwebsockets and libsodium. Folio Agent additionally needs `curl`.

```sh
sha256sum -c folio-2.6.1-linux-x86_64.tar.gz.sha256
tar -xzf folio-2.6.1-linux-x86_64.tar.gz
./folio-2.6.1-linux-x86_64/usr/bin/folio
```

The archive is a staged install with a `/usr` layout (`usr/bin`,
`usr/share/applications`, `usr/share/icons`, `usr/share/folio/extensions`).

### macOS (Apple Silicon)

The macOS archive bundles its libraries next to the binary and is ad-hoc
signed. On first launch, right-click the binary and choose **Open**.

```sh
shasum -a 256 -c folio-2.6.1-macos-arm64.tar.gz.sha256
tar -xzf folio-2.6.1-macos-arm64.tar.gz
./folio-2.6.1-macos-arm64/bin/folio
```

## Build from source

Folio needs CMake 3.16+, a C99 compiler and `pkg-config`. The first configure
downloads the pinned CUI v1.5.0 release unless you point `FOLIO_CUI_DIR` at a
local checkout; set `FOLIO_OFFLINE=ON` to fail instead of downloading.

### Quick start (Ubuntu / Debian)

```sh
./scripts/install-deps-ubuntu.sh
./scripts/build.sh          # configures, builds and runs the tests
./build/folio
```

<details>
<summary><strong>Ubuntu / Debian dependencies and manual CMake build</strong></summary>

<br>

Packages installed by [`scripts/install-deps-ubuntu.sh`](scripts/install-deps-ubuntu.sh):

```sh
sudo apt-get install -y --no-install-recommends \
  build-essential cmake pkg-config git \
  libsdl2-dev libgl1-mesa-dev libjson-c-dev clangd \
  libfontconfig1-dev libfreetype6-dev libsqlite3-dev \
  libarchive-dev libvterm-dev libwebsockets-dev libsodium-dev
```

Manual build:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
```

`libvterm-dev` is optional (it enables the interactive terminal);
`libwebsockets-dev` and `libsodium-dev` are only needed for the optional
collaboration helper and relay (`-DFOLIO_COLLAB_HOST=ON`, enabled by
`scripts/build.sh`).

</details>

<details>
<summary><strong>macOS (Homebrew)</strong></summary>

<br>

As in [`.github/workflows/release.yml`](.github/workflows/release.yml):

```sh
brew install pkgconf sdl2 json-c sqlite libarchive libvterm libwebsockets libsodium

prefix=$(brew --prefix)
export PKG_CONFIG_PATH="$prefix/opt/libarchive/lib/pkgconfig:$prefix/opt/sqlite/lib/pkgconfig:$prefix/opt/openssl@3/lib/pkgconfig:$PKG_CONFIG_PATH"

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0
cmake --build build -j"$(sysctl -n hw.ncpu)"
ctest --test-dir build --output-on-failure -E install_upgrade_remove
./build/folio
```

</details>

<details>
<summary><strong>CMake presets and build options</strong></summary>

<br>

| Preset | What it builds |
|---|---|
| `desktop` | Release SDL2 GUI in `build/` |
| `lowmem-x11` | Lowest-memory build on CUI's native X11 backend (needs X11 or XWayland) |
| `core-test` | Testable core without GUI or a CUI checkout |
| `core-sanitizers` | Core with AddressSanitizer + UndefinedBehaviorSanitizer |

```sh
cmake --preset lowmem-x11 && cmake --build --preset lowmem-x11
```

| Option | Default | Purpose |
|---|---|---|
| `FOLIO_CORE_ONLY` | `OFF` | Build the testable core without GUI |
| `FOLIO_COLLAB_HOST` | `OFF` | Build the collaboration helper and relay |
| `FOLIO_SANITIZERS` | `OFF` | ASan + UBSan for Folio targets |
| `FOLIO_FUZZERS` | `OFF` | libFuzzer targets (Clang only), see [docs/FUZZING.md](docs/FUZZING.md) |
| `FOLIO_REQUIRE_CLANGD` | `OFF` | Fail configuration if `clangd` is missing |
| `FOLIO_OFFLINE` | `OFF` | Fail instead of downloading dependencies |
| `FOLIO_CUI_DIR` | — | Use a local CUI v1.5.0 checkout |

</details>

<details>
<summary><strong>UltraLite profile (private static SDL2, CPU rendering)</strong></summary>

<br>

UltraLite builds a private static SDL2 (X11 only, no OpenGL/audio) and a
patched CUI in `.deps/`, without touching the system SDL installation. The
script runs CTest and rejects any shared SDL/OpenGL/Mesa/LLVM dependency.
Native Wayland is not included; use X11 or XWayland.

```sh
./scripts/install-deps-lite-ubuntu.sh
JOBS=2 ./scripts/build-ultralite.sh
./build-lite/folio
```

Details and measurements: [ULTRALITE.md](ULTRALITE.md). ARM cross-builds:
[docs/ARM.md](docs/ARM.md).

</details>

## Usage

```sh
folio
```

Open a file or folder from the welcome screen or the **File** menu. The
**Search** box in the header (or `Ctrl+P`) opens Quick Open; `Ctrl+Shift+P`
opens the command palette.

### Keyboard shortcuts

Default bindings. `Ctrl` is the primary modifier on Linux; on macOS it is
`Cmd`. All of them can be changed in **Settings > Keyboard**.

| Action | Shortcut |
|---|---|
| New document | `Ctrl+N` |
| Open file | `Ctrl+O` |
| Save | `Ctrl+S` |
| Close tab | `Ctrl+W` |
| Quick Open | `Ctrl+P` |
| Command palette | `Ctrl+Shift+P` |
| Toggle sidebar | `Ctrl+B` |
| Find and replace | `Ctrl+H` |
| Find in file | `Ctrl+F` |
| Word completion | `Ctrl+Space` |
| Hover information | `Ctrl+I` |
| Go to definition | `F12` |
| Next / previous tab | `Ctrl+Tab` / `Ctrl+Shift+Tab` |

Language servers are opt-in: start or configure one from
**Language > Start / configure server**. The interactive shell lives under
**Terminal > New interactive shell** (requires a build with libvterm).

## Configuration

Settings are edited in **Settings** (Appearance, Workbench, Editor, Languages,
Keyboard, AI Agent, Performance) and stored in your home directory:

| File | Contents |
|---|---|
| `~/.folio-settings` | Editor settings (format: [config/settings.example](config/settings.example)) |
| `~/.folio-keybindings` | Custom keyboard shortcuts |
| `~/.folio-theme.json` | Active color theme |
| `$XDG_CONFIG_HOME/folio/agent.json` | Folio Agent provider settings and key (mode `0600`) |
| `$XDG_CONFIG_HOME/folio/languages/` | Custom language definitions ([example](config/custom-language.example.json)) |

`$XDG_CONFIG_HOME` defaults to `~/.config`. Session and recovery data for
unsaved buffers live in `$XDG_DATA_HOME/folio/` (`session`, `recovery`). See
[config/README.md](config/README.md) for more.

Rendering: Folio uses CPU rendering by default. Enable GPU rendering in
**Settings > Appearance > GPU rendering** or with `FOLIO_GPU=1`, then restart.

## Folio Agent

Folio Agent reads your workspace, proposes edits as inline diffs, runs shell
commands and finishes with a summary, **asking for approval before anything
changes**. It works with OpenAI-compatible endpoints (OpenAI, OpenRouter,
DeepSeek, Ollama, LM Studio, vLLM, ...) and Anthropic, using models with
native tool calling.

- Plan / Act modes; Plan mode only offers read-only tools.
- Paths are confined to the workspace root, including through symlinks.
- No resident process: each request is a short-lived `curl` child.
- Commands run with your user's permissions, not in a sandbox.

Open it with the **AI Agent** button in the header or **View > AI Agent**.
Full documentation: [docs/AGENT.md](docs/AGENT.md).

## Extensions

Folio's optional extension manager (Python 3.9+, no process at idle) works
with [Open VSX](https://open-vsx.org): search, download with SHA-256
verification, install and remove from the **Extensions** page or the
command line.

```sh
python3 extensions/folio-ext.py search QUERY
python3 extensions/folio-ext.py list
```

Color themes and contributed languages are converted to Folio's formats.
Only a small CommonJS API subset is supported, and extension commands run in
Node.js with your privileges only after you turn on **Trust**. This is not a
full VS Code extension host. Details: [EXTENSIONS.md](EXTENSIONS.md).

## Performance

Measured idle on Debian 13 aarch64 under Xvfb, 1440x900 window, `main.c` open
(smoke tests, not controlled benchmarks):

| Build / mode | RSS | PSS |
|---|---|---|
| SDL2 + OpenGL (before) | 63.4 MiB | 59.4 MiB |
| Default (SDL2 + CPU renderer) | 18.3 MiB | 14.0 MiB |
| `lowmem-x11` preset (native X11 + CPU) | 12.7 MiB | 11.3 MiB |

What changed and how to reproduce: [docs/MEMORY.md](docs/MEMORY.md). Tools:
[`scripts/memory-report.sh`](scripts/memory-report.sh),
[`scripts/memory-maps.sh`](scripts/memory-maps.sh).

## Project structure

| Path | Purpose |
|---|---|
| [`main.c`](main.c) | Application, workbench UI and menus |
| [`core.c`](core.c), [`piece.c`](piece.c), [`editing.c`](editing.c) | Document core, piece table and editing |
| [`syntax.c`](syntax.c) | Data-driven syntax highlighter and language table |
| [`lsp.c`](lsp.c), [`lsp_edit.c`](lsp_edit.c), [`semantic.c`](semantic.c) | Language Server Protocol client |
| [`git_graph.c`](git_graph.c) | Commit graph layout |
| [`agent.c`](agent.c), [`agent_ui.c`](agent_ui.c) | Folio Agent core and panel |
| [`terminal_ui.c`](terminal_ui.c), [`pty_session.c`](pty_session.c) | Terminal and PTY sessions |
| [`session_store.c`](session_store.c) | Session and dirty-buffer recovery |
| [`collab_*.c`](collab_crdt.c) | Optional collaboration (CRDT, host, relay) |
| [`extensions/`](extensions) | Open VSX extension manager and Node host |
| [`themes/`](themes), [`config/`](config) | Example theme, file icons and settings |
| [`tests/`](tests), `test_*.c` | Unit, integration and fuzz tests |
| [`scripts/`](scripts) | Dependency, build, packaging and measurement scripts |
| [`packaging/`](packaging) | Icons, desktop file and systemd units |
| [`docs/`](docs) | Design notes, status, audits and release notes |

## Testing

```sh
ctest --test-dir build --output-on-failure      # full suite (GUI build)
python3 tests/test_folio_ext.py                 # extension manager tests only
```

Core-only and sanitizer builds, without a GUI or a CUI checkout:

```sh
cmake --preset core-sanitizers
cmake --build --preset core-sanitizers
ctest --preset core-sanitizers
```

Coverage-guided fuzzing (Clang/libFuzzer) and the `clangd` integration test
are described in [docs/FUZZING.md](docs/FUZZING.md). CI runs the suite on
Linux x86_64, Linux arm64 (under Xvfb) and macOS arm64 for every push and
pull request.

## Project status

Folio is under active development. Known gaps include Tree-sitter, full
docking, caret-anchored LSP popups, full workspace rename, editable hex,
remote workspaces, an updater and VS Code extension compatibility. Documents
are currently limited to 1 MiB. See
[docs/IMPLEMENTATION-STATUS.md](docs/IMPLEMENTATION-STATUS.md),
[docs/AUDIT.md](docs/AUDIT.md) and the
[release notes](docs/release-notes/v2.6.0.md).

## Contributing

Contributions are welcome. Until a dedicated guide exists:

1. Open an issue first for larger changes, so the approach can be agreed on.
2. Keep to C99 and the existing style; avoid new link-time dependencies.
3. Build and run `ctest` (ideally also the `core-sanitizers` preset) before
   opening a pull request.
4. Keep pull requests focused, and update the relevant docs with them.

## Security

Please report vulnerabilities privately via GitHub's private vulnerability
reporting, not public issues. See [SECURITY.md](SECURITY.md).

## License

Folio is licensed under the [Apache License, Version 2.0](LICENSE).
Copyright 2026 Lucas (zeroexlive). See [NOTICE](NOTICE). Third-party
components remain under their own licenses; see
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).

## Acknowledgements

Folio is built on these projects:

- [CUI](https://github.com/yappologistic/CUI) — the native UI toolkit
- [SDL2](https://www.libsdl.org/) — windowing and input
- [json-c](https://github.com/json-c/json-c) — JSON parsing
- [SQLite](https://www.sqlite.org/) — storage and the SQLite viewer
- [libarchive](https://www.libarchive.org/) — archive previews
- [libvterm](https://www.leonerd.org.uk/code/libvterm/) — terminal emulation
- [libwebsockets](https://libwebsockets.org/) and [libsodium](https://libsodium.org/) — optional collaboration transport and encryption
- [Open VSX](https://open-vsx.org/) — extension registry
- Git, `clangd` and other language servers, used as external tools
