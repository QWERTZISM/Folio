# Folio Agent

A Cline-style coding agent built into Folio's native workbench. It reads the
workspace, proposes edits as diffs, runs shell commands, and finishes with a
summary, asking for your approval before anything changes.

![Approval card](screenshots/agent-approval.png)

## Open it

- **AI Agent** button at the top right of the header, the sparkles icon in
  the activity rail, or **View > AI Agent**.
- The panel docks on the right of the editor (stacked below on narrow
  windows) and is resizable.
- **View > Agent settings** or the gear in the panel opens provider settings.

## Providers

| API format | Base URL (default) | Endpoint called |
|---|---|---|
| OpenAI-compatible | `https://api.openai.com/v1` | `{base}/chat/completions` |
| Anthropic | `https://api.anthropic.com` | `{base}/v1/messages` |

Presets: OpenAI, Anthropic, OpenRouter, DeepSeek, Ollama (local). Any server
that speaks OpenAI chat completions with `tools` works (LM Studio, vLLM, Groq,
Together, llama.cpp server...). The model must support native tool calling.

The key is stored in `$XDG_CONFIG_HOME/folio/agent.json` (default
`~/.config/folio/agent.json`) with mode `0600`. Leave it empty to use
`OPENAI_API_KEY` or `ANTHROPIC_API_KEY` from the environment. Local servers
that need no key can take any placeholder.

## Tools

| Tool | Mode | Approval |
|---|---|---|
| `read_file`, `list_files`, `search_files` | Plan + Act | auto by default (toggle **Read**) |
| `write_to_file`, `replace_in_file` | Act | asks, with an inline diff (toggle **Edit**) |
| `execute_command` | Act | asks (toggle **Run**) |
| `ask_followup_question` | Plan + Act | your next message is the answer |
| `plan_mode_respond` | Plan | presents the plan |
| `attempt_completion` | Act | shows the result; reply to give feedback |

- **Plan / Act** switch in the panel header, like Cline. Plan mode only
  offers read-only tools.
- **Reject with feedback**: type in the message box, then press Reject (or
  just send while an approval is waiting). The agent gets your words and
  adapts; remaining tool calls in that turn are skipped.
- **Stop** (the composer's stop button) kills the request or command.

## Safety

- Every path is resolved against the workspace root and refused if it
  escapes, including through symlinks (`agent_resolve_path`).
- Edits to a file with unsaved changes in an open tab are refused; after a
  write, clean open tabs reload from disk.
- Commands run with `sh -c` in the workspace root, 120 s timeout, output
  capped; they run with your user's permissions, not in a sandbox.
- Writes are atomic (`atomic_save`), limited to Folio's 1 MiB document size.

## Architecture (lightweight by design)

- `agent.c` / `agent.h`: provider-neutral conversation history, request
  building and response parsing for both wire formats, tools, approval state
  machine. Part of `folio-core`, unit-tested without a GUI
  (`tests/test_agent.c`, runs under ASan/UBSan).
- `agent_ui.c`: the panel and the settings dialog, built from CUI's chat,
  tool-call, markdown and diff components.
- No new link-time dependency. Each model request is a short-lived `curl`
  child (`curl -q -K <cfg>`), polled from the frame loop like other Folio
  jobs. The key lives only in a 0600 config file inside a private 0700
  temp directory, never on a command line, and is deleted after the call.
- Nothing runs at idle: the frame loop only wakes while a request or command
  is in flight.

## Known limits

- Responses are not streamed yet; the panel shows a typing indicator.
- Models without native tool calling are not supported.
- The conversation is not persisted across restarts.
