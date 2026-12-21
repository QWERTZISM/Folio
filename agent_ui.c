#define _POSIX_C_SOURCE 200809L
#include "agent_ui.h"
#include "ui_tokens.h"
#include "ui_dialog.h"

#include <stdio.h>
#include <string.h>

/* The agent panel: transcript, approval card and composer. Immediate mode:
 * nothing here allocates per frame beyond CUI's own frame arena, and the
 * panel requests wakeups only while a request or command is in flight. */

static char agent_input[8192];
static bool scroll_to_end;
static unsigned long seen_generation;

static const char *tool_icon(const char *name)
{
    if (!strcmp(name, "read_file")) return CUI_ICON_FILE_TEXT;
    if (!strcmp(name, "list_files")) return CUI_ICON_FOLDER_OPEN;
    if (!strcmp(name, "search_files")) return CUI_ICON_SEARCH;
    if (!strcmp(name, "write_to_file")) return CUI_ICON_SAVE;
    if (!strcmp(name, "replace_in_file")) return CUI_ICON_PENCIL;
    if (!strcmp(name, "execute_command")) return CUI_ICON_TERMINAL;
    return CUI_ICON_ZAP;
}

static const char *tool_title(const char *name)
{
    if (!strcmp(name, "read_file")) return "Read file";
    if (!strcmp(name, "list_files")) return "List files";
    if (!strcmp(name, "search_files")) return "Search";
    if (!strcmp(name, "write_to_file")) return "Write file";
    if (!strcmp(name, "replace_in_file")) return "Edit file";
    if (!strcmp(name, "execute_command")) return "Command";
    return name;
}

static cui_task_status task_status(const Agent *a, int i)
{
    const AgentEntry *e = &a->entries[i];
    switch (e->status) {
    case AGENT_TOOL_PENDING:
        return CUI_TASK_PENDING;
    case AGENT_TOOL_APPROVED:
        return CUI_TASK_RUNNING;
    case AGENT_TOOL_REJECTED:
        return CUI_TASK_SKIPPED;
    case AGENT_TOOL_FAILED:
        return CUI_TASK_FAILED;
    case AGENT_TOOL_OK:
        break;
    }
    if (a->state == AGENT_RUNNING_COMMAND && i == a->pending_entry)
        return CUI_TASK_RUNNING;
    return CUI_TASK_DONE;
}

static const char *lang_for(const char *path)
{
    const char *e = strrchr(path, '.');
    if (!e) return "text";
    if (!strcmp(e, ".c") || !strcmp(e, ".h")) return "c";
    if (!strcmp(e, ".cpp") || !strcmp(e, ".hpp") || !strcmp(e, ".cc")) return "cpp";
    if (!strcmp(e, ".js") || !strcmp(e, ".jsx") || !strcmp(e, ".mjs")) return "js";
    if (!strcmp(e, ".ts") || !strcmp(e, ".tsx")) return "ts";
    if (!strcmp(e, ".py")) return "python";
    if (!strcmp(e, ".rs")) return "rust";
    if (!strcmp(e, ".go")) return "go";
    if (!strcmp(e, ".json")) return "json";
    if (!strcmp(e, ".sh")) return "shell";
    if (!strcmp(e, ".sql")) return "sql";
    return "text";
}

static const char *rel_path(const Agent *a, const char *path)
{
    size_t n = strlen(a->root);
    if (!strncmp(path, a->root, n) && path[n] == '/')
        return path + n + 1;
    return path;
}

static void approval_card(cui_ctx *ui, Agent *a)
{
    if (a->state != AGENT_WAITING_APPROVAL || a->call_index >= a->call_count)
        return;
    const AgentToolCall *c = &a->calls[a->call_index];
    bool edit = a->pending_after != NULL;
    bool command = a->pending_command[0] != 0;
    cui_column(ui, .width = CUI_FILL, .pad = 10, .gap = 8, .radius = FOLIO_UI_RADIUS_CONTROL,
               .border = 1, .border_color = CUI_COLOR_ACCENT, .bg = CUI_COLOR_SURFACE_RAISED) {
        cui_row(ui, .gap = 6) {
            cui_icon(ui, edit ? CUI_ICON_PENCIL : command ? CUI_ICON_TERMINAL : CUI_ICON_EYE, 15, CUI_COLOR_ACCENT);
            char title[AGENT_PATH + 64];
            if (edit)
                snprintf(title, sizeof title, "Folio Agent wants to %s %s",
                         a->pending_before && a->pending_before[0] ? "edit" : "create",
                         rel_path(a, a->pending_path));
            else if (command)
                snprintf(title, sizeof title, "Folio Agent wants to run a command");
            else
                snprintf(title, sizeof title, "Folio Agent wants to %s", tool_title(c->name));
            cui_text(ui, title, .font = CUI_FONT_MEDIUM, .size = 13, .width = CUI_FILL);
        }
        if (edit) {
            cui_diff_view(ui, "agent-diff", a->pending_before ? a->pending_before : "", a->pending_after,
                          .mode = CUI_DIFF_INLINE, .language = lang_for(a->pending_path),
                          .height = 260, .size = 12, .context = 3);
        } else if (command) {
            cui_code_block(ui, "agent-command", a->pending_command, .lang = "shell", .no_header = true, .size = 12);
            cui_text(ui, "Runs with sh -c in the workspace root, 120 s timeout, with your user's permissions.",
                     .size = FOLIO_TYPE_CAPTION, .color = CUI_COLOR_TEXT_MUTED);
        }
        cui_row(ui, .gap = 8) {
            if (cui_button(ui, "Approve", .icon = CUI_ICON_CHECK, .variant = CUI_BUTTON_PRIMARY, .size = CUI_SIZE_SM))
                agent_approve(a, true, NULL);
            if (cui_button(ui, "Reject", .icon = CUI_ICON_X, .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM,
                           .tooltip = "Type feedback in the message box first to tell the agent what to do instead")) {
                agent_approve(a, false, agent_input[0] ? agent_input : NULL);
                agent_input[0] = 0;
            }
        }
    }
}

static void empty_state(cui_ctx *ui, Agent *a)
{
    cui_column(ui, .width = CUI_FILL, .pad = 18, .gap = 10, .align = CUI_ALIGN_CENTER) {
        cui_gap(ui, 24);
        cui_icon(ui, CUI_ICON_SPARKLES, 30, CUI_COLOR_ACCENT);
        cui_text(ui, "What can I do for you?", .font = CUI_FONT_MEDIUM, .size = 16, .align = CUI_TEXT_CENTER);
        cui_text(ui, "Folio Agent reads your workspace, proposes edits as diffs and runs commands, "
                     "each one only after you approve it.",
                 .size = 12, .color = CUI_COLOR_TEXT_SECONDARY, .align = CUI_TEXT_CENTER);
        const char *ideas[] = {"Explain how this project is structured",
                               "Find and fix compiler warnings",
                               "Write unit tests for the active file"};
        for (int i = 0; i < 3; i++) {
            cui_push_id_int(ui, i);
            if (cui_button(ui, ideas[i], .variant = CUI_BUTTON_OUTLINE, .size = CUI_SIZE_SM, .width = CUI_FILL))
                snprintf(agent_input, sizeof agent_input, "%s", ideas[i]);
            cui_pop_id(ui);
        }
        if (!agent_effective_key(&a->config)[0])
            cui_text(ui, "Add an API key in Agent settings (gear icon) to start.",
                     .size = 12, .color = CUI_COLOR_ACCENT, .align = CUI_TEXT_CENTER);
    }
}

void agent_ui_panel(cui_ctx *ui, Agent *a, bool *open, bool *settings_open)
{
    bool busy = a->state == AGENT_WAITING_MODEL || a->state == AGENT_RUNNING_COMMAND;
    if (a->generation != seen_generation) {
        seen_generation = a->generation;
        scroll_to_end = true;
    }
    cui_column(ui, .width = CUI_FILL, .height = CUI_FILL, .gap = 0, .bg = CUI_COLOR_SURFACE_MUTED) {
        /* header */
        cui_row(ui, .width = CUI_FILL, .pad_x = 12, .pad_y = 8, .gap = 6) {
            cui_icon(ui, CUI_ICON_SPARKLES, 16, CUI_COLOR_ACCENT);
            cui_text(ui, "Agent", .font = CUI_FONT_MEDIUM, .size = FOLIO_TYPE_TITLE, .nowrap = true);
            cui_spacer(ui);
            static const char *modes[] = {"Plan", "Act"};
            int mode = a->plan_mode ? 0 : 1;
            if (cui_segmented(ui, "agent-mode", modes, 2, &mode, .size = CUI_SIZE_SM))
                a->plan_mode = mode == 0;
            if (cui_icon_button(ui, CUI_ICON_SQUARE_PEN, .tooltip = "New task", .size = CUI_SIZE_SM,
                                .variant = CUI_BUTTON_GHOST)) {
                agent_reset(a);
                agent_input[0] = 0;
            }
            if (cui_icon_button(ui, CUI_ICON_SETTINGS, .tooltip = "Agent settings", .size = CUI_SIZE_SM,
                                .variant = CUI_BUTTON_GHOST))
                *settings_open = true;
            if (cui_icon_button(ui, CUI_ICON_X, .tooltip = "Close agent", .size = CUI_SIZE_SM,
                                .variant = CUI_BUTTON_GHOST))
                *open = false;
        }
        cui_row(ui, .width = CUI_FILL, .pad_x = 12, .pad_bottom = 6, .gap = 8) {
            char line[256];
            snprintf(line, sizeof line, "%s  \u00b7  %s",
                     a->config.provider == AGENT_PROVIDER_ANTHROPIC ? "Anthropic" : "OpenAI-compatible",
                     a->config.model);
            cui_text(ui, line, .size = FOLIO_TYPE_CAPTION, .color = CUI_COLOR_TEXT_MUTED, .nowrap = true,
                     .width = CUI_FILL);
            if (a->tokens_in || a->tokens_out) {
                snprintf(line, sizeof line, "%ld in \u00b7 %ld out", a->tokens_in, a->tokens_out);
                cui_text(ui, line, .size = FOLIO_TYPE_CAPTION, .color = CUI_COLOR_TEXT_MUTED, .nowrap = true);
            }
        }
        cui_separator(ui);

        /* transcript */
        cui_scroll(ui, .id = "agent-transcript", .width = CUI_FILL, .height = CUI_FILL, .pad = 12, .gap = 10) {
            if (!a->entry_count)
                empty_state(ui, a);
            for (int i = 0; i < a->entry_count; i++) {
                AgentEntry *e = &a->entries[i];
                cui_push_id_int(ui, i);
                switch (e->kind) {
                case AGENT_ENTRY_USER:
                    cui_chat_message(ui, e->text, .mine = true);
                    break;
                case AGENT_ENTRY_ASSISTANT:
                    cui_markdown(ui, "md", e->text, .compact = true, .size = 13);
                    break;
                case AGENT_ENTRY_TOOL:
                    cui_tool_call(ui, "tool", tool_title(e->tool), .status = task_status(a, i),
                                  .icon = tool_icon(e->tool), .detail = e->text, .output = e->detail);
                    break;
                case AGENT_ENTRY_RESULT:
                case AGENT_ENTRY_QUESTION: {
                    bool result = e->kind == AGENT_ENTRY_RESULT;
                    cui_column(ui, .width = CUI_FILL, .pad = 10, .gap = 6, .radius = FOLIO_UI_RADIUS_CONTROL,
                               .border = 1, .border_color = result ? CUI_TOKEN_COLOR(CUI_TOKEN_SUCCESS) : CUI_COLOR_ACCENT) {
                        cui_row(ui, .gap = 6) {
                            cui_icon(ui, result ? CUI_ICON_CIRCLE_CHECK : CUI_ICON_CIRCLE_HELP, 15,
                                     result ? CUI_TOKEN_COLOR(CUI_TOKEN_SUCCESS) : CUI_COLOR_ACCENT);
                            cui_text(ui, result ? "Task completed" : "Question", .font = CUI_FONT_MEDIUM, .size = 13);
                        }
                        cui_markdown(ui, "md", e->text, .compact = true, .size = 13);
                    }
                    break;
                }
                case AGENT_ENTRY_ERROR:
                    cui_row(ui, .width = CUI_FILL, .gap = 6, .align = CUI_ALIGN_START) {
                        cui_icon(ui, CUI_ICON_CIRCLE_ALERT, 15, CUI_TOKEN_COLOR(CUI_TOKEN_DANGER));
                        cui_text(ui, e->text, .size = 12, .color = CUI_TOKEN_COLOR(CUI_TOKEN_DANGER), .width = CUI_FILL);
                    }
                    break;
                case AGENT_ENTRY_INFO:
                    cui_text(ui, e->text, .size = 12, .color = CUI_COLOR_TEXT_MUTED);
                    break;
                }
                cui_pop_id(ui);
            }
            if (a->state == AGENT_WAITING_MODEL)
                cui_typing_indicator(ui, "Folio Agent");
            approval_card(ui, a);
        }
        if (scroll_to_end) {
            cui_scroll_to(ui, "agent-transcript", 1e9f);
            scroll_to_end = false;
        }
        cui_separator(ui);

        /* auto-approve + composer */
        cui_column(ui, .width = CUI_FILL, .pad = 10, .gap = 6) {
            cui_row(ui, .gap = 6, .wrap = true) {
                cui_text(ui, "Auto-approve:", .size = FOLIO_TYPE_CAPTION, .color = CUI_COLOR_TEXT_MUTED, .nowrap = true);
                bool changed = false;
                changed |= cui_chip(ui, "Read", &a->config.auto_read, .icon = CUI_ICON_EYE);
                changed |= cui_chip(ui, "Edit", &a->config.auto_edit, .icon = CUI_ICON_PENCIL);
                changed |= cui_chip(ui, "Run", &a->config.auto_command, .icon = CUI_ICON_TERMINAL);
                if (changed && a->config_path[0])
                    agent_config_save(&a->config, a->config_path);
            }
            const char *placeholder = a->state == AGENT_WAITING_APPROVAL
                                          ? "Feedback for the agent (then Reject)..."
                                      : a->awaiting_tool_id ? "Reply to the agent..."
                                      : a->entry_count ? "Ask a follow-up or give new instructions..."
                                                       : "Describe a task. Enter sends, Shift+Enter adds a line";
            int r = cui_chat_composer(ui, "agent-composer", agent_input, sizeof agent_input,
                                      .placeholder = placeholder, .busy = busy, .max_lines = 8);
            if ((r & CUI_COMPOSER_STOP) || (busy && (r & CUI_COMPOSER_SEND)))
                agent_cancel(a);
            else if ((r & CUI_COMPOSER_SEND) && agent_input[0]) {
                if (a->state == AGENT_WAITING_APPROVAL)
                    agent_approve(a, false, agent_input);
                else
                    agent_send(a, agent_input);
                agent_input[0] = 0;
            }
            cui_text(ui, agent_state_label(a), .size = FOLIO_TYPE_CAPTION, .color = CUI_COLOR_TEXT_MUTED, .nowrap = true);
        }
    }
}

typedef struct {
    const char *label;
    AgentProvider provider;
    const char *base_url;
    const char *model;
} AgentPreset;

static const AgentPreset presets[] = {
    {"OpenAI", AGENT_PROVIDER_OPENAI, "https://api.openai.com/v1", "gpt-4.1"},
    {"Anthropic", AGENT_PROVIDER_ANTHROPIC, "https://api.anthropic.com", "claude-sonnet-4-5"},
    {"OpenRouter", AGENT_PROVIDER_OPENAI, "https://openrouter.ai/api/v1", "anthropic/claude-sonnet-4.5"},
    {"DeepSeek", AGENT_PROVIDER_OPENAI, "https://api.deepseek.com/v1", "deepseek-chat"},
    {"Ollama (local)", AGENT_PROVIDER_OPENAI, "http://localhost:11434/v1", "qwen2.5-coder:14b"},
};

void agent_ui_settings(cui_ctx *ui, Agent *a, bool *open)
{
    static AgentConfig draft;
    static bool was_open;
    static double max_tokens;
    static char status[200];
    if (*open && !was_open) {
        draft = a->config;
        max_tokens = draft.max_tokens;
        status[0] = 0;
    }
    was_open = *open;
    /* The form scrolls inside the dialog (FOLIO_DIALOG_BODY) and the footer
     * stays pinned below it, so Save is reachable at any window height.
     * Enter in a one-line field saves; Esc cancels (CUI closes the dialog;
     * the first Esc only leaves a focused field). */
    cui_dialog(ui, "Agent settings", open, .width = 560,
               .description = "Use any OpenAI-compatible endpoint or Anthropic. The key is stored in ~/.config/folio/agent.json (mode 0600); leave it empty to use OPENAI_API_KEY or ANTHROPIC_API_KEY.") {
        bool submit = false;
        FOLIO_DIALOG_BODY(ui, "agent-settings-body") {
            cui_text(ui, "Presets", .size = 12, .font = CUI_FONT_MEDIUM);
            cui_row(ui, .gap = 6, .wrap = true) {
                for (size_t i = 0; i < sizeof presets / sizeof *presets; i++) {
                    cui_push_id_int(ui, (int)i);
                    if (cui_button(ui, presets[i].label, .size = CUI_SIZE_SM, .variant = CUI_BUTTON_OUTLINE)) {
                        if (draft.provider != presets[i].provider)
                            draft.api_key[0] = 0;
                        draft.provider = presets[i].provider;
                        snprintf(draft.base_url, sizeof draft.base_url, "%s", presets[i].base_url);
                        snprintf(draft.model, sizeof draft.model, "%s", presets[i].model);
                    }
                    cui_pop_id(ui);
                }
            }
            static const char *providers[] = {"OpenAI-compatible", "Anthropic"};
            int provider = (int)draft.provider;
            if (cui_select(ui, "agent-provider", providers, 2, &provider, .label = "API format"))
                draft.provider = (AgentProvider)provider;
            submit |= (cui_input(ui, "agent-base", draft.base_url, sizeof draft.base_url, .label = "Base URL (endpoint)",
                                 .placeholder = draft.provider == AGENT_PROVIDER_ANTHROPIC ? "https://api.anthropic.com"
                                                                                          : "https://api.openai.com/v1",
                                 .hint = draft.provider == AGENT_PROVIDER_ANTHROPIC ? "Folio adds /v1/messages"
                                                                                   : "Folio adds /chat/completions") & CUI_SUBMITTED) != 0;
            submit |= (cui_input(ui, "agent-model", draft.model, sizeof draft.model, .label = "Model") & CUI_SUBMITTED) != 0;
            submit |= (cui_input(ui, "agent-key", draft.api_key, sizeof draft.api_key, .label = "API key", .password = true,
                                 .placeholder = draft.provider == AGENT_PROVIDER_ANTHROPIC ? "sk-ant-... (or ANTHROPIC_API_KEY)"
                                                                                          : "sk-... (or OPENAI_API_KEY; empty is fine for local servers)") &
                       CUI_SUBMITTED) != 0;
            cui_number(ui, "agent-max", &max_tokens, 256, 200000, .label = "Max output tokens", .step = 1024);
            cui_textarea(ui, "agent-instructions", draft.custom_instructions, sizeof draft.custom_instructions,
                         .label = "Custom instructions", .placeholder = "e.g. Use C99, keep functions small, run ctest after edits",
                         .height = 80);
        }
        if (status[0])
            cui_text(ui, status, .size = 12, .color = CUI_TOKEN_COLOR(CUI_TOKEN_DANGER));
        cui_dialog_footer(ui) {
            if (cui_button(ui, "Cancel", .icon = CUI_ICON_X, .tooltip = "Discard changes (Esc)"))
                *open = false;
            if (cui_button(ui, "Save", .icon = CUI_ICON_CHECK, .variant = CUI_BUTTON_PRIMARY, .tooltip = "Save (Enter)"))
                submit = true;
        }
        if (submit && *open) {
            draft.max_tokens = (int)max_tokens;
            int rc = agent_config_apply(a, &draft, status, sizeof status);
            if (rc == 0)
                *open = false;
            else if (rc > 0)
                draft = a->config; /* applied for this session; keep the message visible */
        }
    }
}
