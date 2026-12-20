#ifndef FOLIO_AGENT_H
#define FOLIO_AGENT_H

/* Folio coding agent: a Cline-style tool-using assistant.
 *
 * Design rules (see docs/AGENT.md):
 *  - Nothing runs at idle. A model request is one short-lived `curl`
 *    child process; a command is one short-lived `sh -c` child. No
 *    resident runtime, no new link-time dependency.
 *  - Two wire formats: any OpenAI-compatible /chat/completions endpoint
 *    (OpenAI, OpenRouter, DeepSeek, Groq, LM Studio, Ollama, vLLM...) and
 *    Anthropic's /v1/messages.
 *  - Every file the agent touches is confined to the workspace root.
 *  - File writes and shell commands need explicit user approval unless the
 *    user turned on the matching auto-approve switch. Plan mode exposes
 *    read-only tools only.
 *  - The API key never appears on a command line: it goes into a 0600 curl
 *    config file inside a 0700 private directory, removed after the call.
 */

#include <stdbool.h>
#include <stddef.h>
#include <json-c/json.h>
#include "core.h"

#define AGENT_PATH 4096

typedef enum {
    AGENT_PROVIDER_OPENAI = 0,     /* OpenAI-compatible chat/completions */
    AGENT_PROVIDER_ANTHROPIC = 1   /* Anthropic messages API */
} AgentProvider;

typedef struct {
    AgentProvider provider;
    char base_url[512];
    char model[128];
    char api_key[512];
    int max_tokens;
    bool auto_read;     /* read_file / list_files / search_files */
    bool auto_edit;     /* write_to_file / replace_in_file */
    bool auto_command;  /* execute_command */
    char custom_instructions[2048];
} AgentConfig;

typedef enum {
    AGENT_ENTRY_USER,
    AGENT_ENTRY_ASSISTANT,
    AGENT_ENTRY_TOOL,
    AGENT_ENTRY_RESULT,   /* attempt_completion */
    AGENT_ENTRY_QUESTION, /* ask_followup_question */
    AGENT_ENTRY_ERROR,
    AGENT_ENTRY_INFO
} AgentEntryKind;

typedef enum {
    AGENT_TOOL_PENDING,
    AGENT_TOOL_APPROVED,
    AGENT_TOOL_REJECTED,
    AGENT_TOOL_OK,
    AGENT_TOOL_FAILED
} AgentToolStatus;

typedef struct {
    AgentEntryKind kind;
    char *text;      /* message text, or one-line tool summary */
    char *detail;    /* tool output preview (may be NULL) */
    char tool[40];
    AgentToolStatus status;
} AgentEntry;

typedef enum {
    AGENT_IDLE,
    AGENT_WAITING_MODEL,
    AGENT_WAITING_APPROVAL,
    AGENT_RUNNING_COMMAND,
    AGENT_WAITING_USER,   /* a follow-up question or a finished task */
    AGENT_ERROR
} AgentState;

typedef struct {
    char id[96];
    char name[40];
    json_object *args;  /* owned */
} AgentToolCall;

#define AGENT_MAX_CALLS 16

typedef struct Agent Agent;

/* Host callbacks, so the agent can respect unsaved editor buffers. */
typedef struct {
    /* true when the canonical path is open with unsaved changes */
    bool (*path_dirty)(const char *path, void *user);
    /* called after the agent wrote a file inside the workspace */
    void (*file_written)(const char *path, void *user);
    void *user;
} AgentHost;

struct Agent {
    AgentConfig config;
    AgentHost host;
    char root[AGENT_PATH];
    char config_path[AGENT_PATH];
    char active_file[AGENT_PATH];
    bool plan_mode;

    AgentState state;
    char error[512];

    json_object *history;  /* provider-neutral messages, owned */

    AgentEntry *entries;
    int entry_count, entry_cap;

    /* tool calls from the last assistant turn, executed in order */
    AgentToolCall calls[AGENT_MAX_CALLS];
    int call_count, call_index;
    json_object *results;  /* array of {id,content} for this turn */
    bool skip_rest;        /* a rejection skips the remaining calls */
    char *pending_before;  /* approval preview: old file text */
    char *pending_after;   /* approval preview: new file text */
    char pending_path[AGENT_PATH];
    char pending_command[2048];
    int pending_entry;
    char *awaiting_tool_id; /* a question/completion waiting for the user */

    /* model request */
    Job http;
    char tmpdir[AGENT_PATH];
    unsigned long long request_started_ms;
    /* command */
    Job command;
    unsigned long long command_started_ms;
    int command_timeout_s;

    long tokens_in, tokens_out;
    unsigned long generation; /* bumps on every visible change */
};

/* ---- lifecycle ---- */
void agent_init(Agent *agent, const char *config_path);
void agent_free(Agent *agent);
void agent_config_defaults(AgentConfig *config, AgentProvider provider);
int agent_config_load(AgentConfig *config, const char *path);
int agent_config_save(const AgentConfig *config, const char *path);
/* Validate an edited configuration (Agent settings dialog) and make it the
 * agent's: surrounding whitespace is trimmed from the base URL, model and
 * key, the model and an http(s) base URL are required, and characters that
 * cannot go into the request are refused.  On success the config is copied
 * into agent->config and written to agent->config_path (when set).
 * Returns 0 when saved, 1 when it applies to this session but the file
 * could not be written, -1 when invalid (err says why; agent untouched). */
int agent_config_apply(Agent *agent, const AgentConfig *draft, char *err, size_t cap);
/* Effective key: the configured one, else OPENAI_API_KEY / ANTHROPIC_API_KEY. */
const char *agent_effective_key(const AgentConfig *config);

void agent_set_root(Agent *agent, const char *root);
/* Start a new task, or answer a question / give feedback when one waits. */
int agent_send(Agent *agent, const char *text);
void agent_approve(Agent *agent, bool approved, const char *feedback);
void agent_cancel(Agent *agent);
void agent_reset(Agent *agent);
/* Poll child processes. Returns true while something is in flight. */
bool agent_tick(Agent *agent);
const char *agent_state_label(const Agent *agent);

/* ---- pure helpers, exposed for tests ---- */
/* Builds the HTTP request body for the configured provider. Caller frees. */
char *agent_build_request(const Agent *agent);
/* Builds the request URL. */
int agent_request_url(const AgentConfig *config, char *out, size_t cap);
/* Parses a provider response into the history and pending tool calls.
 * Returns 0 on success, -1 with agent->error set. */
int agent_parse_response(Agent *agent, const char *body, int http_status);
/* Resolves a workspace-relative path; refuses anything outside root. */
int agent_resolve_path(const char *root, const char *relative, bool must_exist,
                       char *out, size_t cap);
/* Executes one read-only tool synchronously. Returns malloc'd result text. */
char *agent_tool_read_only(const Agent *agent, const char *name,
                           json_object *args, bool *ok);
/* Applies old->new exact replacement. Returns malloc'd new text or NULL with
 * a reason in err. */
char *agent_replace_text(const char *text, const char *old_text,
                         const char *new_text, bool replace_all,
                         char *err, size_t err_cap);
/* JSON schema of the tools offered in the given mode (owned by caller). */
json_object *agent_tool_specs(bool plan_mode, AgentProvider provider);
/* Runs the pending tool calls after agent_parse_response (test hook; the
 * GUI path does this inside agent_tick). */
void agent_test_process(Agent *agent);

#endif
