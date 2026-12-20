#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#include "agent.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <regex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define AGENT_READ_CAP (256u * 1024u)       /* bytes returned by read_file */
#define AGENT_RESPONSE_CAP (4u * 1024u * 1024u)
#define AGENT_FILE_CAP (1024u * 1024u)       /* Folio's document limit */
#define AGENT_LIST_MAX 400
#define AGENT_SEARCH_MAX 150
#define AGENT_COMMAND_TAIL 16000
#define AGENT_PREVIEW 1200

static const char *agent_system_prompt =
"You are Folio Agent, a highly skilled software engineer working inside the "
"Folio code editor on the user's machine. You accomplish the user's task step "
"by step using the provided tools, one or a few tool calls at a time, and you "
"wait for each result before deciding the next step.\n\n"
"RULES\n"
"- All paths are relative to the workspace root shown in <environment>. You "
"cannot leave the workspace.\n"
"- Read a file before you edit it. Prefer replace_in_file for small, targeted "
"changes; old_string must match the file exactly (including whitespace) and "
"be unique unless replace_all is true. Use write_to_file for new files or full "
"rewrites, always with the complete file content, never placeholders.\n"
"- The user may approve or deny every edit and command. If denied, adapt to "
"their feedback instead of retrying the same thing.\n"
"- execute_command runs a non-interactive `sh -c` command in the workspace "
"root with a timeout. Avoid long-running servers and interactive programs.\n"
"- Be concise. Do not repeat file contents back to the user.\n"
"- When the task is complete, call attempt_completion with a short summary of "
"what you did. Do not end with a question; use ask_followup_question only "
"when you truly need information from the user.\n\n"
"MODES\n"
"- ACT MODE: you have every tool and should complete the task.\n"
"- PLAN MODE: you may only read and search. Explore, then present a concrete "
"plan with plan_mode_respond. The user switches to Act mode to execute it.\n";

static unsigned long long agent_now_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts))
        return 0;
    return (unsigned long long)ts.tv_sec * 1000u +
           (unsigned long long)ts.tv_nsec / 1000000u;
}

static char *agent_strdup(const char *s)
{
    if (!s)
        s = "";
    size_t n = strlen(s);
    char *copy = malloc(n + 1);
    if (copy)
        memcpy(copy, s, n + 1);
    return copy;
}

/* ---- growable string ---- */
typedef struct {
    char *p;
    size_t n, cap;
    bool failed;
} Sb;

static void sb_add(Sb *b, const char *s, size_t n)
{
    if (b->failed)
        return;
    if (b->n + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 256;
        while (cap < b->n + n + 1)
            cap *= 2;
        char *p = realloc(b->p, cap);
        if (!p) {
            b->failed = true;
            return;
        }
        b->p = p;
        b->cap = cap;
    }
    memcpy(b->p + b->n, s, n);
    b->n += n;
    b->p[b->n] = 0;
}

static void sb_puts(Sb *b, const char *s) { sb_add(b, s, strlen(s)); }

static void sb_printf(Sb *b, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
#include <stdarg.h>
static void sb_printf(Sb *b, const char *fmt, ...)
{
    char small[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(small, sizeof small, fmt, ap);
    va_end(ap);
    if (n < 0)
        return;
    if ((size_t)n < sizeof small) {
        sb_add(b, small, (size_t)n);
        return;
    }
    char *big = malloc((size_t)n + 1);
    if (!big) {
        b->failed = true;
        return;
    }
    va_start(ap, fmt);
    vsnprintf(big, (size_t)n + 1, fmt, ap);
    va_end(ap);
    sb_add(b, big, (size_t)n);
    free(big);
}

static char *sb_take(Sb *b)
{
    if (b->failed) {
        free(b->p);
        return NULL;
    }
    if (!b->p)
        return agent_strdup("");
    return b->p;
}

/* ---- json helpers ---- */
static json_object *jget(json_object *o, const char *key)
{
    json_object *v = NULL;
    if (o && json_object_is_type(o, json_type_object) &&
        json_object_object_get_ex(o, key, &v))
        return v;
    return NULL;
}

static const char *jstr(json_object *o, const char *key)
{
    json_object *v = jget(o, key);
    return v && json_object_is_type(v, json_type_string)
               ? json_object_get_string(v)
               : NULL;
}

static bool jbool(json_object *o, const char *key)
{
    json_object *v = jget(o, key);
    return v && json_object_get_boolean(v);
}

/* ---- config ---- */
void agent_config_defaults(AgentConfig *c, AgentProvider provider)
{
    memset(c, 0, sizeof *c);
    c->provider = provider;
    if (provider == AGENT_PROVIDER_ANTHROPIC) {
        snprintf(c->base_url, sizeof c->base_url, "https://api.anthropic.com");
        snprintf(c->model, sizeof c->model, "claude-sonnet-4-5");
    } else {
        snprintf(c->base_url, sizeof c->base_url, "https://api.openai.com/v1");
        snprintf(c->model, sizeof c->model, "gpt-4.1");
    }
    c->max_tokens = 8192;
    c->auto_read = true;
}

int agent_config_load(AgentConfig *c, const char *path)
{
    char buf[16384];
    if (!path || read_text(path, buf, sizeof buf))
        return -1;
    json_object *j = json_tokener_parse(buf);
    if (!j || !json_object_is_type(j, json_type_object)) {
        if (j)
            json_object_put(j);
        return -1;
    }
    const char *provider = jstr(j, "provider");
    AgentConfig tmp;
    agent_config_defaults(&tmp, provider && !strcmp(provider, "anthropic")
                                    ? AGENT_PROVIDER_ANTHROPIC
                                    : AGENT_PROVIDER_OPENAI);
    const char *s;
    if ((s = jstr(j, "base_url")) && *s)
        snprintf(tmp.base_url, sizeof tmp.base_url, "%s", s);
    if ((s = jstr(j, "model")) && *s)
        snprintf(tmp.model, sizeof tmp.model, "%s", s);
    if ((s = jstr(j, "api_key")))
        snprintf(tmp.api_key, sizeof tmp.api_key, "%s", s);
    if ((s = jstr(j, "custom_instructions")))
        snprintf(tmp.custom_instructions, sizeof tmp.custom_instructions, "%s", s);
    json_object *v = jget(j, "max_tokens");
    if (v) {
        int n = json_object_get_int(v);
        if (n >= 256 && n <= 200000)
            tmp.max_tokens = n;
    }
    if (jget(j, "auto_read"))
        tmp.auto_read = jbool(j, "auto_read");
    tmp.auto_edit = jbool(j, "auto_edit");
    tmp.auto_command = jbool(j, "auto_command");
    json_object_put(j);
    *c = tmp;
    return 0;
}

int agent_config_save(const AgentConfig *c, const char *path)
{
    if (!path || !path[0])
        return -1;
    /* make sure the parent directory exists (e.g. ~/.config/folio) */
    char dir[AGENT_PATH];
    snprintf(dir, sizeof dir, "%s", path);
    for (char *p = dir + 1; *p; p++) {
        if (*p != '/')
            continue;
        *p = 0;
        if (mkdir(dir, 0700) && errno != EEXIST)
            return -1;
        *p = '/';
    }
    json_object *j = json_object_new_object();
    json_object_object_add(j, "provider", json_object_new_string(
        c->provider == AGENT_PROVIDER_ANTHROPIC ? "anthropic" : "openai"));
    json_object_object_add(j, "base_url", json_object_new_string(c->base_url));
    json_object_object_add(j, "model", json_object_new_string(c->model));
    json_object_object_add(j, "api_key", json_object_new_string(c->api_key));
    json_object_object_add(j, "max_tokens", json_object_new_int(c->max_tokens));
    json_object_object_add(j, "auto_read", json_object_new_boolean(c->auto_read));
    json_object_object_add(j, "auto_edit", json_object_new_boolean(c->auto_edit));
    json_object_object_add(j, "auto_command", json_object_new_boolean(c->auto_command));
    json_object_object_add(j, "custom_instructions",
                           json_object_new_string(c->custom_instructions));
    int rc = atomic_save_mode(path, json_object_to_json_string_ext(
                                  j, JSON_C_TO_STRING_PRETTY), 0600, NULL);
    json_object_put(j);
    return rc;
}

const char *agent_effective_key(const AgentConfig *c)
{
    if (c->api_key[0])
        return c->api_key;
    const char *env = getenv(c->provider == AGENT_PROVIDER_ANTHROPIC
                                 ? "ANTHROPIC_API_KEY"
                                 : "OPENAI_API_KEY");
    return env ? env : "";
}

/* ---- entries (the visible transcript) ---- */
static int entry_add(Agent *a, AgentEntryKind kind, const char *tool,
                     const char *text, const char *detail)
{
    if (a->entry_count == a->entry_cap) {
        int cap = a->entry_cap ? a->entry_cap * 2 : 32;
        AgentEntry *p = realloc(a->entries, (size_t)cap * sizeof *p);
        if (!p)
            return -1;
        a->entries = p;
        a->entry_cap = cap;
    }
    AgentEntry *e = &a->entries[a->entry_count];
    memset(e, 0, sizeof *e);
    e->kind = kind;
    snprintf(e->tool, sizeof e->tool, "%s", tool ? tool : "");
    e->text = agent_strdup(text);
    e->detail = detail ? agent_strdup(detail) : NULL;
    e->status = AGENT_TOOL_OK;
    a->generation++;
    return a->entry_count++;
}

static void entry_set_detail(Agent *a, int index, const char *detail,
                             AgentToolStatus status)
{
    if (index < 0 || index >= a->entry_count)
        return;
    AgentEntry *e = &a->entries[index];
    free(e->detail);
    e->detail = NULL;
    if (detail) {
        size_t n = strlen(detail);
        if (n > AGENT_PREVIEW) {
            Sb b = {0};
            sb_add(&b, detail, AGENT_PREVIEW);
            sb_printf(&b, "\n... (%zu more bytes)", n - AGENT_PREVIEW);
            e->detail = sb_take(&b);
        } else
            e->detail = agent_strdup(detail);
    }
    e->status = status;
    a->generation++;
}

static void entries_clear(Agent *a)
{
    for (int i = 0; i < a->entry_count; i++) {
        free(a->entries[i].text);
        free(a->entries[i].detail);
    }
    a->entry_count = 0;
    a->generation++;
}

static void calls_clear(Agent *a)
{
    for (int i = 0; i < a->call_count; i++)
        if (a->calls[i].args)
            json_object_put(a->calls[i].args);
    memset(a->calls, 0, sizeof a->calls);
    a->call_count = a->call_index = 0;
    a->skip_rest = false;
}

static void pending_clear(Agent *a)
{
    free(a->pending_before);
    free(a->pending_after);
    a->pending_before = a->pending_after = NULL;
    a->pending_path[0] = 0;
    a->pending_command[0] = 0;
    a->pending_entry = -1;
}

static void set_error(Agent *a, const char *msg)
{
    snprintf(a->error, sizeof a->error, "%s", msg);
    a->state = AGENT_ERROR;
    entry_add(a, AGENT_ENTRY_ERROR, NULL, msg, NULL);
}

/* ---- lifecycle ---- */
void agent_init(Agent *a, const char *config_path)
{
    memset(a, 0, sizeof *a);
    agent_config_defaults(&a->config, AGENT_PROVIDER_OPENAI);
    if (config_path) {
        snprintf(a->config_path, sizeof a->config_path, "%s", config_path);
        agent_config_load(&a->config, config_path);
    }
    a->history = json_object_new_array();
    a->results = json_object_new_array();
    a->pending_entry = -1;
    a->command_timeout_s = 120;
    a->state = AGENT_IDLE;
}

static void tmp_cleanup(Agent *a)
{
    if (!a->tmpdir[0])
        return;
    const char *names[] = {"body.json", "curl.cfg", "response.json"};
    char p[AGENT_PATH + 32];
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        snprintf(p, sizeof p, "%s/%s", a->tmpdir, names[i]);
        unlink(p);
    }
}

void agent_free(Agent *a)
{
    job_stop(&a->http);
    job_stop(&a->command);
    tmp_cleanup(a);
    if (a->tmpdir[0])
        rmdir(a->tmpdir);
    entries_clear(a);
    free(a->entries);
    calls_clear(a);
    pending_clear(a);
    free(a->awaiting_tool_id);
    if (a->history)
        json_object_put(a->history);
    if (a->results)
        json_object_put(a->results);
    memset(a, 0, sizeof *a);
}

void agent_reset(Agent *a)
{
    job_stop(&a->http);
    job_stop(&a->command);
    tmp_cleanup(a);
    entries_clear(a);
    calls_clear(a);
    pending_clear(a);
    free(a->awaiting_tool_id);
    a->awaiting_tool_id = NULL;
    json_object_put(a->history);
    json_object_put(a->results);
    a->history = json_object_new_array();
    a->results = json_object_new_array();
    a->tokens_in = a->tokens_out = 0;
    a->error[0] = 0;
    a->state = AGENT_IDLE;
    a->generation++;
}

void agent_set_root(Agent *a, const char *root)
{
    char *canonical = realpath(root, NULL);
    snprintf(a->root, sizeof a->root, "%s", canonical ? canonical : root);
    free(canonical);
}

const char *agent_state_label(const Agent *a)
{
    switch (a->state) {
    case AGENT_IDLE: return "Ready";
    case AGENT_WAITING_MODEL: return "Thinking...";
    case AGENT_WAITING_APPROVAL: return "Waiting for approval";
    case AGENT_RUNNING_COMMAND: return "Running command...";
    case AGENT_WAITING_USER: return "Waiting for you";
    case AGENT_ERROR: return "Error";
    }
    return "";
}

/* ---- paths ---- */
static int normalize_lexical(const char *in, char *out, size_t cap)
{
    /* in is absolute. Collapse //, /./ and /../ without touching disk. */
    size_t n = 0;
    const char *p = in;
    if (cap < 2)
        return -1;
    out[n++] = '/';
    out[n] = 0;
    while (*p) {
        while (*p == '/')
            p++;
        if (!*p)
            break;
        const char *seg = p;
        while (*p && *p != '/')
            p++;
        size_t len = (size_t)(p - seg);
        if (len == 1 && seg[0] == '.')
            continue;
        if (len == 2 && seg[0] == '.' && seg[1] == '.') {
            if (n > 1) {
                n--;
                while (n > 1 && out[n - 1] != '/')
                    n--;
                if (n > 1)
                    n--;
                if (n == 0)
                    n = 1;
                out[n] = 0;
            }
            continue;
        }
        if (n > 1) {
            if (n + 1 >= cap)
                return -1;
            out[n++] = '/';
        }
        if (n + len >= cap)
            return -1;
        memcpy(out + n, seg, len);
        n += len;
        out[n] = 0;
    }
    return 0;
}

static bool inside_root(const char *root, const char *path)
{
    size_t n = strlen(root);
    if (n == 1 && root[0] == '/')
        return true;
    return !strncmp(root, path, n) && (path[n] == 0 || path[n] == '/');
}

int agent_resolve_path(const char *root, const char *rel, bool must_exist,
                       char *out, size_t cap)
{
    char joined[AGENT_PATH * 2], norm[AGENT_PATH];
    if (!root || !root[0] || !rel)
        return -1;
    while (rel[0] == '.' && rel[1] == '/')
        rel += 2;
    if (!rel[0] || !strcmp(rel, "."))
        rel = "";
    if (rel[0] == '/')
        snprintf(joined, sizeof joined, "%s", rel);
    else
        snprintf(joined, sizeof joined, "%s/%s", root, rel);
    if (normalize_lexical(joined, norm, sizeof norm))
        return -1;
    if (!inside_root(root, norm))
        return -1;
    /* resolve symlinks on the deepest existing ancestor */
    char probe[AGENT_PATH];
    snprintf(probe, sizeof probe, "%s", norm);
    struct stat st;
    while (lstat(probe, &st) != 0) {
        if (must_exist)
            return -1;
        char *slash = strrchr(probe, '/');
        if (!slash || slash == probe)
            return -1;
        *slash = 0;
    }
    char *real = realpath(probe, NULL);
    if (!real)
        return -1;
    bool ok = inside_root(root, real);
    char resolved[AGENT_PATH * 2];
    snprintf(resolved, sizeof resolved, "%s%s", real, norm + strlen(probe));
    free(real);
    if (!ok || strlen(resolved) >= cap)
        return -1;
    snprintf(out, cap, "%s", resolved);
    return 0;
}

static const char *rel_of(const Agent *a, const char *path)
{
    size_t n = strlen(a->root);
    if (!strncmp(path, a->root, n) && path[n] == '/')
        return path + n + 1;
    if (!strcmp(path, a->root))
        return ".";
    return path;
}

/* ---- file helpers ---- */
static char *read_file_alloc(const char *path, size_t cap, bool *truncated,
                             bool *binary)
{
    int fd = open(path, O_RDONLY | O_NONBLOCK);
    if (fd < 0)
        return NULL;
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode)) {
        close(fd);
        errno = EISDIR;
        return NULL;
    }
    size_t want = (size_t)st.st_size < cap ? (size_t)st.st_size : cap;
    char *buf = malloc(want + 1);
    if (!buf) {
        close(fd);
        return NULL;
    }
    size_t n = 0;
    while (n < want) {
        ssize_t r = read(fd, buf + n, want - n);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            break;
        n += (size_t)r;
    }
    close(fd);
    buf[n] = 0;
    if (truncated)
        *truncated = (size_t)st.st_size > cap;
    if (binary)
        *binary = memchr(buf, 0, n) != NULL;
    return buf;
}

static bool skip_dir(const char *name)
{
    return !strcmp(name, ".git") || !strcmp(name, "node_modules") ||
           !strcmp(name, "build") || !strcmp(name, "build-lite") ||
           !strcmp(name, "_deps") || !strcmp(name, ".cache") ||
           !strcmp(name, "__pycache__") || !strcmp(name, "target") ||
           !strcmp(name, "dist") || !strcmp(name, ".venv");
}

static void list_walk(const Agent *a, const char *dir, bool recursive,
                      int depth, Sb *out, int *count)
{
    if (*count >= AGENT_LIST_MAX || depth > 12)
        return;
    DIR *d = opendir(dir);
    if (!d)
        return;
    /* collect then sort for stable output */
    char **names = NULL;
    int n = 0, capn = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        if (n == capn) {
            capn = capn ? capn * 2 : 64;
            char **p = realloc(names, (size_t)capn * sizeof *p);
            if (!p)
                break;
            names = p;
        }
        names[n] = agent_strdup(e->d_name);
        if (names[n])
            n++;
    }
    closedir(d);
    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < n; j++)
            if (strcmp(names[j], names[i]) < 0) {
                char *t = names[i];
                names[i] = names[j];
                names[j] = t;
            }
    for (int i = 0; i < n; i++) {
        char path[AGENT_PATH];
        int w = snprintf(path, sizeof path, "%s/%s", dir, names[i]);
        if (w < 0 || (size_t)w >= sizeof path || *count >= AGENT_LIST_MAX)
            continue;
        struct stat st;
        if (lstat(path, &st))
            continue;
        bool folder = S_ISDIR(st.st_mode);
        sb_printf(out, "%s%s\n", rel_of(a, path), folder ? "/" : "");
        (*count)++;
        if (folder && recursive && !skip_dir(names[i]))
            list_walk(a, path, recursive, depth + 1, out, count);
    }
    for (int i = 0; i < n; i++)
        free(names[i]);
    free(names);
}

static bool glob_match(const char *pattern, const char *name)
{
    /* minimal glob: '*' and '?' */
    if (!pattern || !*pattern)
        return true;
    const char *p = pattern, *s = name, *star = NULL, *mark = NULL;
    while (*s) {
        if (*p == '?' || *p == *s) {
            p++;
            s++;
        } else if (*p == '*') {
            star = p++;
            mark = s;
        } else if (star) {
            p = star + 1;
            s = ++mark;
        } else
            return false;
    }
    while (*p == '*')
        p++;
    return !*p;
}

static void search_walk(const Agent *a, const char *dir, regex_t *re,
                        const char *pattern, int depth, Sb *out, int *count)
{
    if (*count >= AGENT_SEARCH_MAX || depth > 12)
        return;
    DIR *d = opendir(dir);
    if (!d)
        return;
    struct dirent *e;
    while ((e = readdir(d)) && *count < AGENT_SEARCH_MAX) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        char path[AGENT_PATH];
        int w = snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        if (w < 0 || (size_t)w >= sizeof path)
            continue;
        struct stat st;
        if (lstat(path, &st))
            continue;
        if (S_ISDIR(st.st_mode)) {
            if (!skip_dir(e->d_name))
                search_walk(a, path, re, pattern, depth + 1, out, count);
            continue;
        }
        if (!S_ISREG(st.st_mode) || st.st_size > (off_t)AGENT_FILE_CAP ||
            !glob_match(pattern, e->d_name))
            continue;
        bool binary = false;
        char *text = read_file_alloc(path, AGENT_FILE_CAP, NULL, &binary);
        if (!text)
            continue;
        if (!binary) {
            int line = 1;
            char *p = text;
            while (*p && *count < AGENT_SEARCH_MAX) {
                char *nl = strchr(p, '\n');
                if (nl)
                    *nl = 0;
                if (!regexec(re, p, 0, NULL, 0)) {
                    sb_printf(out, "%s:%d: %.200s\n", rel_of(a, path), line, p);
                    (*count)++;
                }
                if (!nl)
                    break;
                p = nl + 1;
                line++;
            }
        }
        free(text);
    }
    closedir(d);
}

char *agent_tool_read_only(const Agent *a, const char *name, json_object *args,
                           bool *ok)
{
    char path[AGENT_PATH];
    Sb out = {0};
    *ok = false;
    const char *rel = jstr(args, "path");
    if (!strcmp(name, "read_file")) {
        if (!rel)
            return agent_strdup("Error: missing required parameter 'path'.");
        if (agent_resolve_path(a->root, rel, true, path, sizeof path))
            return agent_strdup("Error: path not found or outside the workspace.");
        bool truncated = false, binary = false;
        char *text = read_file_alloc(path, AGENT_READ_CAP, &truncated, &binary);
        if (!text)
            return agent_strdup("Error: could not read the file (is it a directory?).");
        if (binary) {
            free(text);
            return agent_strdup("Error: the file looks binary and was not read.");
        }
        *ok = true;
        if (!truncated)
            return text;
        sb_puts(&out, text);
        sb_printf(&out, "\n\n[Truncated: only the first %u KiB were returned.]",
                  AGENT_READ_CAP / 1024);
        free(text);
        return sb_take(&out);
    }
    if (!strcmp(name, "list_files")) {
        if (agent_resolve_path(a->root, rel ? rel : ".", true, path, sizeof path))
            return agent_strdup("Error: directory not found or outside the workspace.");
        int count = 0;
        list_walk(a, path, jbool(args, "recursive"), 0, &out, &count);
        if (count >= AGENT_LIST_MAX)
            sb_printf(&out, "[Listing truncated at %d entries.]\n", AGENT_LIST_MAX);
        if (!count)
            sb_puts(&out, "(empty directory)\n");
        *ok = true;
        return sb_take(&out);
    }
    if (!strcmp(name, "search_files")) {
        const char *regex = jstr(args, "regex");
        if (!regex || !*regex)
            return agent_strdup("Error: missing required parameter 'regex'.");
        if (agent_resolve_path(a->root, rel ? rel : ".", true, path, sizeof path))
            return agent_strdup("Error: directory not found or outside the workspace.");
        regex_t re;
        if (regcomp(&re, regex, REG_EXTENDED | REG_NOSUB))
            return agent_strdup("Error: invalid POSIX extended regular expression.");
        int count = 0;
        search_walk(a, path, &re, jstr(args, "file_pattern"), 0, &out, &count);
        regfree(&re);
        if (count >= AGENT_SEARCH_MAX)
            sb_printf(&out, "[Results truncated at %d matches.]\n", AGENT_SEARCH_MAX);
        if (!count)
            sb_puts(&out, "No matches found.\n");
        *ok = true;
        return sb_take(&out);
    }
    return agent_strdup("Error: unknown tool.");
}

char *agent_replace_text(const char *text, const char *old_text,
                         const char *new_text, bool replace_all, char *err,
                         size_t err_cap)
{
    size_t on = old_text ? strlen(old_text) : 0;
    if (!on) {
        snprintf(err, err_cap, "old_string must not be empty.");
        return NULL;
    }
    int hits = 0;
    for (const char *p = text; (p = strstr(p, old_text)); p += on)
        hits++;
    if (!hits) {
        snprintf(err, err_cap,
                 "old_string was not found in the file. Read the file again "
                 "and copy the exact text, including whitespace.");
        return NULL;
    }
    if (hits > 1 && !replace_all) {
        snprintf(err, err_cap,
                 "old_string matches %d places. Add surrounding lines to make "
                 "it unique, or set replace_all to true.", hits);
        return NULL;
    }
    Sb out = {0};
    const char *p = text, *q;
    while ((q = strstr(p, old_text))) {
        sb_add(&out, p, (size_t)(q - p));
        sb_puts(&out, new_text ? new_text : "");
        p = q + on;
        if (!replace_all)
            break;
    }
    sb_puts(&out, p);
    char *r = sb_take(&out);
    if (!r)
        snprintf(err, err_cap, "out of memory");
    return r;
}

/* ---- tool specs ---- */
static json_object *prop(const char *type, const char *desc)
{
    json_object *p = json_object_new_object();
    json_object_object_add(p, "type", json_object_new_string(type));
    json_object_object_add(p, "description", json_object_new_string(desc));
    return p;
}

static json_object *schema(int n, const char *const *names,
                           json_object **props, int required)
{
    json_object *s = json_object_new_object(), *pp = json_object_new_object(),
                *req = json_object_new_array();
    json_object_object_add(s, "type", json_object_new_string("object"));
    for (int i = 0; i < n; i++) {
        json_object_object_add(pp, names[i], props[i]);
        if (i < required)
            json_object_array_add(req, json_object_new_string(names[i]));
    }
    json_object_object_add(s, "properties", pp);
    json_object_object_add(s, "required", req);
    return s;
}

static void spec_add(json_object *arr, AgentProvider provider, const char *name,
                     const char *desc, json_object *params)
{
    json_object *t = json_object_new_object();
    if (provider == AGENT_PROVIDER_ANTHROPIC) {
        json_object_object_add(t, "name", json_object_new_string(name));
        json_object_object_add(t, "description", json_object_new_string(desc));
        json_object_object_add(t, "input_schema", params);
    } else {
        json_object *f = json_object_new_object();
        json_object_object_add(f, "name", json_object_new_string(name));
        json_object_object_add(f, "description", json_object_new_string(desc));
        json_object_object_add(f, "parameters", params);
        json_object_object_add(t, "type", json_object_new_string("function"));
        json_object_object_add(t, "function", f);
    }
    json_object_array_add(arr, t);
}

json_object *agent_tool_specs(bool plan_mode, AgentProvider pv)
{
    json_object *arr = json_object_new_array();
    {
        const char *n[] = {"path"};
        json_object *p[] = {prop("string", "File path relative to the workspace root.")};
        spec_add(arr, pv, "read_file", "Read the full text of a file in the workspace.",
                 schema(1, n, p, 1));
    }
    {
        const char *n[] = {"path", "recursive"};
        json_object *p[] = {prop("string", "Directory relative to the workspace root ('.' for the root)."),
                            prop("boolean", "List subdirectories recursively (build/vendor folders are skipped).")};
        spec_add(arr, pv, "list_files", "List files and folders in a directory. Folders end with '/'.",
                 schema(2, n, p, 1));
    }
    {
        const char *n[] = {"path", "regex", "file_pattern"};
        json_object *p[] = {prop("string", "Directory to search, relative to the workspace root."),
                            prop("string", "POSIX extended regular expression matched per line."),
                            prop("string", "Optional file name glob such as '*.c'.")};
        spec_add(arr, pv, "search_files", "Search file contents line by line; returns path:line: text.",
                 schema(3, n, p, 2));
    }
    if (!plan_mode) {
        {
            const char *n[] = {"path", "content"};
            json_object *p[] = {prop("string", "File path relative to the workspace root."),
                                prop("string", "The complete new file content.")};
            spec_add(arr, pv, "write_to_file",
                     "Create a file or overwrite it completely. Parent folders are created. Needs user approval.",
                     schema(2, n, p, 2));
        }
        {
            const char *n[] = {"path", "old_string", "new_string", "replace_all"};
            json_object *p[] = {prop("string", "File path relative to the workspace root."),
                                prop("string", "Exact existing text to replace (must be unique unless replace_all)."),
                                prop("string", "Replacement text."),
                                prop("boolean", "Replace every occurrence.")};
            spec_add(arr, pv, "replace_in_file",
                     "Replace exact text in an existing file. Needs user approval.",
                     schema(4, n, p, 3));
        }
        {
            const char *n[] = {"command"};
            json_object *p[] = {prop("string", "Shell command, run with sh -c in the workspace root.")};
            spec_add(arr, pv, "execute_command",
                     "Run a non-interactive shell command and return its output and exit code. Needs user approval.",
                     schema(1, n, p, 1));
        }
    }
    {
        const char *n[] = {"question"};
        json_object *p[] = {prop("string", "A clear, specific question.")};
        spec_add(arr, pv, "ask_followup_question",
                 "Ask the user a question when you cannot continue without their input.",
                 schema(1, n, p, 1));
    }
    if (plan_mode) {
        const char *n[] = {"response"};
        json_object *p[] = {prop("string", "Your plan or answer, in Markdown.")};
        spec_add(arr, pv, "plan_mode_respond",
                 "Present your plan or answer to the user while in Plan mode.",
                 schema(1, n, p, 1));
    } else {
        const char *n[] = {"result"};
        json_object *p[] = {prop("string", "A short summary of what was done.")};
        spec_add(arr, pv, "attempt_completion",
                 "Finish the task and present the result to the user.",
                 schema(1, n, p, 1));
    }
    return arr;
}

/* ---- request building ---- */
int agent_request_url(const AgentConfig *c, char *out, size_t cap)
{
    char base[sizeof c->base_url];
    snprintf(base, sizeof base, "%s", c->base_url);
    size_t n = strlen(base);
    while (n && base[n - 1] == '/')
        base[--n] = 0;
    if (strncmp(base, "https://", 8) && strncmp(base, "http://", 7))
        return -1;
    int w;
    if (c->provider == AGENT_PROVIDER_ANTHROPIC) {
        if (n >= 3 && !strcmp(base + n - 3, "/v1"))
            w = snprintf(out, cap, "%s/messages", base);
        else
            w = snprintf(out, cap, "%s/v1/messages", base);
    } else
        w = snprintf(out, cap, "%s/chat/completions", base);
    return w < 0 || (size_t)w >= cap ? -1 : 0;
}

static void trim_field(char *s)
{
    size_t n = strlen(s), start = 0;
    while (start < n && isspace((unsigned char)s[start]))
        start++;
    while (n > start && isspace((unsigned char)s[n - 1]))
        n--;
    memmove(s, s + start, n - start);
    s[n - start] = 0;
}

static bool curl_safe(const char *s);

int agent_config_apply(Agent *a, const AgentConfig *draft, char *err, size_t cap)
{
    AgentConfig c = *draft;
    char url[700];
    trim_field(c.base_url);
    trim_field(c.model);
    trim_field(c.api_key);
    if (!c.base_url[0]) {
        snprintf(err, cap, "Base URL is required.");
        return -1;
    }
    if (!c.model[0]) {
        snprintf(err, cap, "Model is required.");
        return -1;
    }
    if (agent_request_url(&c, url, sizeof url)) {
        snprintf(err, cap, "Base URL must start with https:// or http://.");
        return -1;
    }
    if (!curl_safe(url) || !curl_safe(c.model) || !curl_safe(c.api_key) || strchr(c.base_url, ' ')) {
        snprintf(err, cap, "The URL, model or key contains characters that are not allowed (quotes, backslashes, spaces in the URL).");
        return -1;
    }
    if (c.max_tokens < 256 || c.max_tokens > 200000)
        c.max_tokens = a->config.max_tokens >= 256 ? a->config.max_tokens : 8192;
    a->config = c;
    if (a->config_path[0] && agent_config_save(&a->config, a->config_path)) {
        snprintf(err, cap, "Saved for this session, but could not write %s.", a->config_path);
        return 1;
    }
    if (cap)
        err[0] = 0;
    return 0;
}

static char *system_text(const Agent *a)
{
    Sb b = {0};
    sb_puts(&b, agent_system_prompt);
    if (a->config.custom_instructions[0]) {
        sb_puts(&b, "\nUSER'S CUSTOM INSTRUCTIONS\n");
        sb_puts(&b, a->config.custom_instructions);
        sb_puts(&b, "\n");
    }
    return sb_take(&b);
}

char *agent_build_request(const Agent *a)
{
    bool anthropic = a->config.provider == AGENT_PROVIDER_ANTHROPIC;
    json_object *req = json_object_new_object();
    json_object *msgs = json_object_new_array();
    char *sys = system_text(a);
    json_object_object_add(req, "model", json_object_new_string(a->config.model));
    json_object_object_add(req, "max_tokens", json_object_new_int(a->config.max_tokens));
    if (anthropic)
        json_object_object_add(req, "system", json_object_new_string(sys ? sys : ""));
    else {
        json_object *m = json_object_new_object();
        json_object_object_add(m, "role", json_object_new_string("system"));
        json_object_object_add(m, "content", json_object_new_string(sys ? sys : ""));
        json_object_array_add(msgs, m);
    }
    free(sys);
    size_t count = json_object_array_length(a->history);
    for (size_t i = 0; i < count; i++) {
        json_object *h = json_object_array_get_idx(a->history, i);
        const char *role = jstr(h, "role");
        const char *text = jstr(h, "text");
        json_object *calls = jget(h, "tool_calls");
        json_object *results = jget(h, "tool_results");
        if (!role)
            continue;
        if (!strcmp(role, "user")) {
            if (anthropic) {
                json_object *content = json_object_new_array();
                size_t rn = results ? json_object_array_length(results) : 0;
                for (size_t k = 0; k < rn; k++) {
                    json_object *r = json_object_array_get_idx(results, k);
                    json_object *blk = json_object_new_object();
                    json_object_object_add(blk, "type", json_object_new_string("tool_result"));
                    json_object_object_add(blk, "tool_use_id", json_object_new_string(jstr(r, "id") ? jstr(r, "id") : ""));
                    json_object_object_add(blk, "content", json_object_new_string(jstr(r, "content") ? jstr(r, "content") : ""));
                    if (jbool(r, "is_error"))
                        json_object_object_add(blk, "is_error", json_object_new_boolean(1));
                    json_object_array_add(content, blk);
                }
                if (text && *text) {
                    json_object *blk = json_object_new_object();
                    json_object_object_add(blk, "type", json_object_new_string("text"));
                    json_object_object_add(blk, "text", json_object_new_string(text));
                    json_object_array_add(content, blk);
                }
                if (!json_object_array_length(content)) {
                    json_object_put(content);
                    continue;
                }
                json_object *m = json_object_new_object();
                json_object_object_add(m, "role", json_object_new_string("user"));
                json_object_object_add(m, "content", content);
                json_object_array_add(msgs, m);
            } else {
                size_t rn = results ? json_object_array_length(results) : 0;
                for (size_t k = 0; k < rn; k++) {
                    json_object *r = json_object_array_get_idx(results, k);
                    json_object *m = json_object_new_object();
                    json_object_object_add(m, "role", json_object_new_string("tool"));
                    json_object_object_add(m, "tool_call_id", json_object_new_string(jstr(r, "id") ? jstr(r, "id") : ""));
                    json_object_object_add(m, "content", json_object_new_string(jstr(r, "content") ? jstr(r, "content") : ""));
                    json_object_array_add(msgs, m);
                }
                if (text && *text) {
                    json_object *m = json_object_new_object();
                    json_object_object_add(m, "role", json_object_new_string("user"));
                    json_object_object_add(m, "content", json_object_new_string(text));
                    json_object_array_add(msgs, m);
                }
            }
        } else if (!strcmp(role, "assistant")) {
            size_t cn = calls ? json_object_array_length(calls) : 0;
            json_object *m = json_object_new_object();
            json_object_object_add(m, "role", json_object_new_string("assistant"));
            if (anthropic) {
                json_object *content = json_object_new_array();
                if (text && *text) {
                    json_object *blk = json_object_new_object();
                    json_object_object_add(blk, "type", json_object_new_string("text"));
                    json_object_object_add(blk, "text", json_object_new_string(text));
                    json_object_array_add(content, blk);
                }
                for (size_t k = 0; k < cn; k++) {
                    json_object *c = json_object_array_get_idx(calls, k);
                    json_object *blk = json_object_new_object();
                    json_object_object_add(blk, "type", json_object_new_string("tool_use"));
                    json_object_object_add(blk, "id", json_object_new_string(jstr(c, "id") ? jstr(c, "id") : ""));
                    json_object_object_add(blk, "name", json_object_new_string(jstr(c, "name") ? jstr(c, "name") : ""));
                    json_object *args = jget(c, "args");
                    json_object_object_add(blk, "input", args ? json_object_get(args) : json_object_new_object());
                    json_object_array_add(content, blk);
                }
                if (!json_object_array_length(content)) {
                    json_object *blk = json_object_new_object();
                    json_object_object_add(blk, "type", json_object_new_string("text"));
                    json_object_object_add(blk, "text", json_object_new_string("(no response)"));
                    json_object_array_add(content, blk);
                }
                json_object_object_add(m, "content", content);
            } else {
                json_object_object_add(m, "content", text && *text ? json_object_new_string(text) : NULL);
                if (cn) {
                    json_object *tc = json_object_new_array();
                    for (size_t k = 0; k < cn; k++) {
                        json_object *c = json_object_array_get_idx(calls, k);
                        json_object *call = json_object_new_object(), *f = json_object_new_object();
                        json_object *args = jget(c, "args");
                        json_object_object_add(call, "id", json_object_new_string(jstr(c, "id") ? jstr(c, "id") : ""));
                        json_object_object_add(call, "type", json_object_new_string("function"));
                        json_object_object_add(f, "name", json_object_new_string(jstr(c, "name") ? jstr(c, "name") : ""));
                        json_object_object_add(f, "arguments", json_object_new_string(args ? json_object_to_json_string_ext(args, JSON_C_TO_STRING_PLAIN) : "{}"));
                        json_object_object_add(call, "function", f);
                        json_object_array_add(tc, call);
                    }
                    json_object_object_add(m, "tool_calls", tc);
                }
            }
            json_object_array_add(msgs, m);
        }
    }
    json_object_object_add(req, "messages", msgs);
    json_object_object_add(req, "tools", agent_tool_specs(a->plan_mode, a->config.provider));
    char *body = agent_strdup(json_object_to_json_string_ext(req, JSON_C_TO_STRING_PLAIN | JSON_C_TO_STRING_NOSLASHESCAPE));
    json_object_put(req);
    return body;
}

/* ---- response parsing ---- */
static void add_call(Agent *a, const char *id, const char *name, json_object *args)
{
    if (a->call_count >= AGENT_MAX_CALLS) {
        if (args)
            json_object_put(args);
        return;
    }
    AgentToolCall *c = &a->calls[a->call_count];
    if (id && *id)
        snprintf(c->id, sizeof c->id, "%s", id);
    else
        snprintf(c->id, sizeof c->id, "call_%lu_%d", a->generation, a->call_count);
    snprintf(c->name, sizeof c->name, "%s", name ? name : "");
    c->args = args ? args : json_object_new_object();
    a->call_count++;
}

int agent_parse_response(Agent *a, const char *body, int http_status)
{
    json_object *j = body && *body ? json_tokener_parse(body) : NULL;
    if (!j || !json_object_is_type(j, json_type_object)) {
        char msg[400];
        snprintf(msg, sizeof msg, "The provider returned HTTP %d with an unreadable body%s%.200s",
                 http_status, body && *body ? ": " : ".", body ? body : "");
        if (j)
            json_object_put(j);
        snprintf(a->error, sizeof a->error, "%s", msg);
        return -1;
    }
    json_object *err = jget(j, "error");
    if (err || http_status >= 400) {
        const char *m = err ? (json_object_is_type(err, json_type_string) ? json_object_get_string(err) : jstr(err, "message")) : NULL;
        snprintf(a->error, sizeof a->error, "Provider error (HTTP %d): %.400s",
                 http_status, m ? m : "request failed");
        json_object_put(j);
        return -1;
    }
    calls_clear(a);
    Sb text = {0};
    json_object *assistant = json_object_new_object();
    json_object *calls = json_object_new_array();
    json_object_object_add(assistant, "role", json_object_new_string("assistant"));
    if (a->config.provider == AGENT_PROVIDER_ANTHROPIC) {
        json_object *content = jget(j, "content");
        size_t n = content && json_object_is_type(content, json_type_array) ? json_object_array_length(content) : 0;
        for (size_t i = 0; i < n; i++) {
            json_object *blk = json_object_array_get_idx(content, i);
            const char *type = jstr(blk, "type");
            if (!type)
                continue;
            if (!strcmp(type, "text") && jstr(blk, "text")) {
                if (text.n)
                    sb_puts(&text, "\n\n");
                sb_puts(&text, jstr(blk, "text"));
            } else if (!strcmp(type, "tool_use")) {
                json_object *input = jget(blk, "input");
                add_call(a, jstr(blk, "id"), jstr(blk, "name"), input ? json_object_get(input) : NULL);
            }
        }
        json_object *usage = jget(j, "usage");
        if (usage) {
            a->tokens_in += json_object_get_int64(jget(usage, "input_tokens"));
            a->tokens_out += json_object_get_int64(jget(usage, "output_tokens"));
        }
    } else {
        json_object *choices = jget(j, "choices");
        json_object *choice = choices && json_object_is_type(choices, json_type_array) && json_object_array_length(choices)
                                  ? json_object_array_get_idx(choices, 0) : NULL;
        json_object *msg = jget(choice, "message");
        if (!msg) {
            snprintf(a->error, sizeof a->error, "The provider response had no message (HTTP %d).", http_status);
            json_object_put(assistant);
            json_object_put(calls);
            free(text.p);
            json_object_put(j);
            return -1;
        }
        const char *content = jstr(msg, "content");
        if (content)
            sb_puts(&text, content);
        json_object *tc = jget(msg, "tool_calls");
        size_t n = tc && json_object_is_type(tc, json_type_array) ? json_object_array_length(tc) : 0;
        for (size_t i = 0; i < n; i++) {
            json_object *c = json_object_array_get_idx(tc, i);
            json_object *f = jget(c, "function");
            const char *raw = jstr(f, "arguments");
            json_object *args = NULL;
            json_object *obj_args = jget(f, "arguments");
            if (raw) {
                args = json_tokener_parse(raw);
                if (!args || !json_object_is_type(args, json_type_object)) {
                    if (args)
                        json_object_put(args);
                    args = json_object_new_object();
                    json_object_object_add(args, "_invalid_json", json_object_new_string(raw));
                }
            } else if (obj_args && json_object_is_type(obj_args, json_type_object))
                args = json_object_get(obj_args); /* some local servers send objects */
            add_call(a, jstr(c, "id"), jstr(f, "name"), args);
        }
        json_object *usage = jget(j, "usage");
        if (usage) {
            a->tokens_in += json_object_get_int64(jget(usage, "prompt_tokens"));
            a->tokens_out += json_object_get_int64(jget(usage, "completion_tokens"));
        }
    }
    char *t = sb_take(&text);
    json_object_object_add(assistant, "text", json_object_new_string(t ? t : ""));
    for (int i = 0; i < a->call_count; i++) {
        json_object *c = json_object_new_object();
        json_object_object_add(c, "id", json_object_new_string(a->calls[i].id));
        json_object_object_add(c, "name", json_object_new_string(a->calls[i].name));
        json_object_object_add(c, "args", json_object_get(a->calls[i].args));
        json_object_array_add(calls, c);
    }
    if (a->call_count)
        json_object_object_add(assistant, "tool_calls", calls);
    else
        json_object_put(calls);
    json_object_array_add(a->history, assistant);
    if (t && *t)
        entry_add(a, AGENT_ENTRY_ASSISTANT, NULL, t, NULL);
    free(t);
    json_object_put(j);
    return 0;
}

/* ---- HTTP through a short-lived curl child ---- */
static int ensure_tmpdir(Agent *a)
{
    if (a->tmpdir[0])
        return 0;
    const char *base = getenv("XDG_RUNTIME_DIR");
    struct stat st;
    if (!base || stat(base, &st) || !S_ISDIR(st.st_mode))
        base = "/tmp";
    snprintf(a->tmpdir, sizeof a->tmpdir, "%s/folio-agent-XXXXXX", base);
    if (!mkdtemp(a->tmpdir)) {
        a->tmpdir[0] = 0;
        return -1;
    }
    chmod(a->tmpdir, 0700);
    return 0;
}

static bool curl_safe(const char *s)
{
    for (; *s; s++)
        if (*s == '"' || *s == '\\' || *s == '\n' || *s == '\r')
            return false;
    return true;
}

static void start_request(Agent *a)
{
    char url[700], body_path[AGENT_PATH + 32], cfg_path[AGENT_PATH + 32],
        resp_path[AGENT_PATH + 32];
    const char *key = agent_effective_key(&a->config);
    if (!key[0]) {
        set_error(a, "No API key. Open Agent settings and add a key, or set "
                     "OPENAI_API_KEY / ANTHROPIC_API_KEY.");
        return;
    }
    if (agent_request_url(&a->config, url, sizeof url)) {
        set_error(a, "Invalid base URL. It must start with https:// or http://.");
        return;
    }
    if (!curl_safe(key) || !curl_safe(url) || !curl_safe(a->config.model)) {
        set_error(a, "The API key, model or URL contains characters that are not allowed.");
        return;
    }
    if (ensure_tmpdir(a)) {
        set_error(a, "Cannot create a private temporary directory for the request.");
        return;
    }
    char *body = agent_build_request(a);
    if (!body) {
        set_error(a, "Out of memory while building the request.");
        return;
    }
    snprintf(body_path, sizeof body_path, "%s/body.json", a->tmpdir);
    snprintf(cfg_path, sizeof cfg_path, "%s/curl.cfg", a->tmpdir);
    snprintf(resp_path, sizeof resp_path, "%s/response.json", a->tmpdir);
    unlink(resp_path);
    int rc = atomic_save_mode(body_path, body, 0600, NULL);
    free(body);
    Sb cfg = {0};
    sb_printf(&cfg, "url = \"%s\"\n", url);
    sb_puts(&cfg, "request = \"POST\"\n");
    sb_puts(&cfg, "header = \"Content-Type: application/json\"\n");
    if (a->config.provider == AGENT_PROVIDER_ANTHROPIC) {
        sb_printf(&cfg, "header = \"x-api-key: %s\"\n", key);
        sb_puts(&cfg, "header = \"anthropic-version: 2023-06-01\"\n");
    } else
        sb_printf(&cfg, "header = \"Authorization: Bearer %s\"\n", key);
    sb_printf(&cfg, "data-binary = \"@%s\"\n", body_path);
    sb_printf(&cfg, "output = \"%s\"\n", resp_path);
    sb_puts(&cfg, "write-out = \"\\nHTTP_STATUS:%{http_code}\\n\"\n");
    sb_puts(&cfg, "silent\nshow-error\nmax-time = 600\nconnect-timeout = 20\n");
    char *cfg_text = sb_take(&cfg);
    if (rc || !cfg_text || atomic_save_mode(cfg_path, cfg_text, 0600, NULL)) {
        free(cfg_text);
        tmp_cleanup(a);
        set_error(a, "Cannot write the request files.");
        return;
    }
    free(cfg_text);
    char *argv[] = {"curl", "-q", "-K", cfg_path, NULL};
    if (job_start(&a->http, a->root[0] ? a->root : "/", argv)) {
        tmp_cleanup(a);
        set_error(a, "Cannot start curl. Install curl to use the agent.");
        return;
    }
    a->request_started_ms = agent_now_ms();
    a->state = AGENT_WAITING_MODEL;
    a->generation++;
}

static void flush_results_and_continue(Agent *a, const char *user_text)
{
    json_object *m = json_object_new_object();
    json_object_object_add(m, "role", json_object_new_string("user"));
    Sb t = {0};
    if (user_text && *user_text)
        sb_puts(&t, user_text);
    if (!user_text || !strstr(user_text, "<environment>"))
        sb_printf(&t, "%s<environment>Mode: %s</environment>",
                  t.n ? "\n\n" : "", a->plan_mode ? "PLAN MODE" : "ACT MODE");
    char *text = sb_take(&t);
    json_object_object_add(m, "text", json_object_new_string(text ? text : ""));
    free(text);
    if (json_object_array_length(a->results)) {
        json_object_object_add(m, "tool_results", a->results);
        a->results = json_object_new_array();
    }
    json_object_array_add(a->history, m);
    calls_clear(a);
    start_request(a);
}

static void add_result(Agent *a, const char *id, const char *content, bool is_error)
{
    json_object *r = json_object_new_object();
    json_object_object_add(r, "id", json_object_new_string(id));
    json_object_object_add(r, "content", json_object_new_string(content ? content : ""));
    if (is_error)
        json_object_object_add(r, "is_error", json_object_new_boolean(1));
    json_object_array_add(a->results, r);
}

static bool is_read_tool(const char *n)
{
    return !strcmp(n, "read_file") || !strcmp(n, "list_files") || !strcmp(n, "search_files");
}

static void tool_summary(const AgentToolCall *c, char *out, size_t cap)
{
    /* The UI shows the tool's title beside this, so keep only the target. */
    const char *path = jstr(c->args, "path");
    if (!strcmp(c->name, "list_files"))
        snprintf(out, cap, "%s%s", path && *path ? path : ".", jbool(c->args, "recursive") ? " (recursive)" : "");
    else if (!strcmp(c->name, "search_files"))
        snprintf(out, cap, "/%.80s/ in %s", jstr(c->args, "regex") ? jstr(c->args, "regex") : "", path && *path ? path : ".");
    else if (!strcmp(c->name, "execute_command"))
        snprintf(out, cap, "%.300s", jstr(c->args, "command") ? jstr(c->args, "command") : "");
    else if (path)
        snprintf(out, cap, "%s", path);
    else
        snprintf(out, cap, "%s", c->name);
}

static bool make_parents(const char *root, const char *path)
{
    char dir[AGENT_PATH];
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '/');
    if (!slash)
        return false;
    *slash = 0;
    size_t rn = strlen(root);
    for (char *p = dir + rn + 1; p <= dir + strlen(dir); p++) {
        if (*p != '/' && *p != 0)
            continue;
        char saved = *p;
        *p = 0;
        if (mkdir(dir, 0755) && errno != EEXIST)
            return false;
        *p = saved;
        if (!saved)
            break;
    }
    return true;
}

/* Prepare the new text for an edit tool. Returns 0 or -1 with err. */
static int prepare_edit(Agent *a, const AgentToolCall *c, char *path, size_t cap,
                        char **before, char **after, char *err, size_t err_cap)
{
    const char *rel = jstr(c->args, "path");
    *before = *after = NULL;
    if (!rel || !*rel) {
        snprintf(err, err_cap, "Error: missing required parameter 'path'.");
        return -1;
    }
    bool replace = !strcmp(c->name, "replace_in_file");
    if (agent_resolve_path(a->root, rel, replace, path, cap)) {
        snprintf(err, err_cap, "Error: path %s outside the workspace.",
                 replace ? "not found or" : "is");
        return -1;
    }
    if (a->host.path_dirty && a->host.path_dirty(path, a->host.user)) {
        snprintf(err, err_cap, "Error: %s has unsaved changes in the editor. Ask the user to save or discard them first.", rel);
        return -1;
    }
    struct stat st;
    bool exists = stat(path, &st) == 0;
    if (exists && !S_ISREG(st.st_mode)) {
        snprintf(err, err_cap, "Error: %s is not a regular file.", rel);
        return -1;
    }
    bool binary = false;
    *before = exists ? read_file_alloc(path, AGENT_FILE_CAP, NULL, &binary) : agent_strdup("");
    if (!*before || binary) {
        snprintf(err, err_cap, "Error: cannot read %s as text.", rel);
        free(*before);
        *before = NULL;
        return -1;
    }
    if (replace) {
        char why[300];
        *after = agent_replace_text(*before, jstr(c->args, "old_string"),
                                    jstr(c->args, "new_string"),
                                    jbool(c->args, "replace_all"), why, sizeof why);
        if (!*after) {
            snprintf(err, err_cap, "Error: %s", why);
            return -1;
        }
    } else {
        const char *content = jstr(c->args, "content");
        if (!content) {
            snprintf(err, err_cap, "Error: missing required parameter 'content'.");
            return -1;
        }
        *after = agent_strdup(content);
    }
    if (strlen(*after) >= AGENT_FILE_CAP) {
        snprintf(err, err_cap, "Error: the result exceeds Folio's 1 MiB document limit.");
        return -1;
    }
    return 0;
}

static void apply_edit(Agent *a, const AgentToolCall *c, int entry)
{
    struct stat st;
    bool exists = stat(a->pending_path, &st) == 0;
    int rc;
    if (!exists && !make_parents(a->root, a->pending_path))
        rc = -1;
    else
        rc = exists ? atomic_save(a->pending_path, a->pending_after)
                    : atomic_save_mode(a->pending_path, a->pending_after, 0644, NULL);
    char msg[AGENT_PATH + 128];
    if (rc) {
        snprintf(msg, sizeof msg, "Error: could not write %s: %s", rel_of(a, a->pending_path), strerror(errno));
        add_result(a, c->id, msg, true);
        entry_set_detail(a, entry, msg, AGENT_TOOL_FAILED);
        return;
    }
    snprintf(msg, sizeof msg, "%s %s successfully.", rel_of(a, a->pending_path),
             exists ? "updated" : "created");
    add_result(a, c->id, msg, false);
    entry_set_detail(a, entry, NULL, AGENT_TOOL_OK);
    if (a->host.file_written)
        a->host.file_written(a->pending_path, a->host.user);
}

static void start_command(Agent *a, const AgentToolCall *c, int entry)
{
    char *argv[] = {"sh", "-c", a->pending_command, NULL};
    if (job_start(&a->command, a->root, argv)) {
        add_result(a, c->id, "Error: could not start the command.", true);
        entry_set_detail(a, entry, "Could not start the command.", AGENT_TOOL_FAILED);
        return;
    }
    a->command_started_ms = agent_now_ms();
    a->pending_entry = entry;
    a->state = AGENT_RUNNING_COMMAND;
    a->generation++;
}

static void process_calls(Agent *a)
{
    while (a->call_index < a->call_count) {
        AgentToolCall *c = &a->calls[a->call_index];
        char summary[400];
        tool_summary(c, summary, sizeof summary);
        if (jget(c->args, "_invalid_json")) {
            add_result(a, c->id, "Error: the tool arguments were not valid JSON.", true);
            entry_add(a, AGENT_ENTRY_ERROR, c->name, "Tool call had invalid JSON arguments", NULL);
            a->call_index++;
            continue;
        }
        if (a->skip_rest) {
            add_result(a, c->id, "Skipped: the user denied an earlier tool call in this turn.", true);
            a->call_index++;
            continue;
        }
        if (is_read_tool(c->name)) {
            int e = entry_add(a, AGENT_ENTRY_TOOL, c->name, summary, NULL);
            if (!a->config.auto_read && a->state != AGENT_WAITING_APPROVAL) {
                pending_clear(a);
                a->pending_entry = e;
                a->entries[e].status = AGENT_TOOL_PENDING;
                a->state = AGENT_WAITING_APPROVAL;
                return;
            }
            bool ok;
            char *r = agent_tool_read_only(a, c->name, c->args, &ok);
            add_result(a, c->id, r, !ok);
            entry_set_detail(a, e, ok && !strcmp(c->name, "read_file") ? NULL : r,
                             ok ? AGENT_TOOL_OK : AGENT_TOOL_FAILED);
            free(r);
            a->call_index++;
            continue;
        }
        if (!strcmp(c->name, "write_to_file") || !strcmp(c->name, "replace_in_file")) {
            int e = entry_add(a, AGENT_ENTRY_TOOL, c->name, summary, NULL);
            if (a->plan_mode) {
                add_result(a, c->id, "Error: edits are not available in PLAN MODE. Present a plan with plan_mode_respond.", true);
                entry_set_detail(a, e, "Not available in Plan mode", AGENT_TOOL_FAILED);
                a->call_index++;
                continue;
            }
            char err[600];
            pending_clear(a);
            if (prepare_edit(a, c, a->pending_path, sizeof a->pending_path,
                             &a->pending_before, &a->pending_after, err, sizeof err)) {
                add_result(a, c->id, err, true);
                entry_set_detail(a, e, err, AGENT_TOOL_FAILED);
                pending_clear(a);
                a->call_index++;
                continue;
            }
            if (!a->config.auto_edit) {
                a->pending_entry = e;
                a->entries[e].status = AGENT_TOOL_PENDING;
                a->state = AGENT_WAITING_APPROVAL;
                a->generation++;
                return;
            }
            apply_edit(a, c, e);
            pending_clear(a);
            a->call_index++;
            continue;
        }
        if (!strcmp(c->name, "execute_command")) {
            int e = entry_add(a, AGENT_ENTRY_TOOL, c->name, summary, NULL);
            const char *cmd = jstr(c->args, "command");
            if (a->plan_mode || !cmd || !*cmd || strlen(cmd) >= sizeof a->pending_command) {
                const char *why = a->plan_mode ? "Error: commands are not available in PLAN MODE."
                                               : "Error: missing or too long 'command'.";
                add_result(a, c->id, why, true);
                entry_set_detail(a, e, why, AGENT_TOOL_FAILED);
                a->call_index++;
                continue;
            }
            pending_clear(a);
            snprintf(a->pending_command, sizeof a->pending_command, "%s", cmd);
            a->pending_entry = e;
            if (!a->config.auto_command) {
                a->entries[e].status = AGENT_TOOL_PENDING;
                a->state = AGENT_WAITING_APPROVAL;
                a->generation++;
                return;
            }
            start_command(a, c, e);
            if (a->state == AGENT_RUNNING_COMMAND)
                return;
            a->call_index++;
            continue;
        }
        if (!strcmp(c->name, "ask_followup_question") || !strcmp(c->name, "attempt_completion") ||
            !strcmp(c->name, "plan_mode_respond")) {
            const char *key = !strcmp(c->name, "ask_followup_question") ? "question"
                              : !strcmp(c->name, "attempt_completion") ? "result" : "response";
            const char *text = jstr(c->args, key);
            entry_add(a, !strcmp(c->name, "ask_followup_question") ? AGENT_ENTRY_QUESTION
                         : !strcmp(c->name, "attempt_completion") ? AGENT_ENTRY_RESULT
                                                                  : AGENT_ENTRY_ASSISTANT,
                      c->name, text ? text : "", NULL);
            free(a->awaiting_tool_id);
            a->awaiting_tool_id = agent_strdup(c->id);
            /* Any calls after this one are answered as skipped now, so the
             * next user message can carry every tool result. */
            for (int k = a->call_index + 1; k < a->call_count; k++)
                add_result(a, a->calls[k].id, "Skipped: waiting for the user's response.", true);
            a->call_index = a->call_count;
            a->state = AGENT_WAITING_USER;
            a->generation++;
            return;
        }
        char msg[160];
        snprintf(msg, sizeof msg, "Error: unknown tool '%.60s'.", c->name);
        add_result(a, c->id, msg, true);
        entry_add(a, AGENT_ENTRY_ERROR, c->name, msg, NULL);
        a->call_index++;
    }
    if (a->call_count == 0) {
        /* plain chat reply, no tool call: hand the turn to the user */
        a->state = AGENT_WAITING_USER;
        a->generation++;
        return;
    }
    flush_results_and_continue(a, NULL);
}

int agent_send(Agent *a, const char *text)
{
    if (!text || !*text)
        return -1;
    if (a->state == AGENT_WAITING_MODEL || a->state == AGENT_RUNNING_COMMAND)
        return -1;
    if (a->state == AGENT_WAITING_APPROVAL) {
        /* typing while an approval waits counts as "deny, with feedback" */
        agent_approve(a, false, text);
        return 0;
    }
    entry_add(a, AGENT_ENTRY_USER, NULL, text, NULL);
    a->error[0] = 0;
    if (a->awaiting_tool_id) {
        const char *tool = "";
        size_t hn = json_object_array_length(a->history);
        json_object *last = hn ? json_object_array_get_idx(a->history, hn - 1) : NULL;
        json_object *calls = jget(last, "tool_calls");
        for (size_t i = 0; calls && i < json_object_array_length(calls); i++) {
            json_object *c = json_object_array_get_idx(calls, i);
            if (jstr(c, "id") && !strcmp(jstr(c, "id"), a->awaiting_tool_id))
                tool = jstr(c, "name") ? jstr(c, "name") : "";
        }
        Sb r = {0};
        if (!strcmp(tool, "attempt_completion"))
            sb_printf(&r, "The user has feedback on the result. Address it and call attempt_completion again when done.\n<feedback>\n%s\n</feedback>", text);
        else
            sb_printf(&r, "<answer>\n%s\n</answer>", text);
        char *content = sb_take(&r);
        add_result(a, a->awaiting_tool_id, content, false);
        free(content);
        free(a->awaiting_tool_id);
        a->awaiting_tool_id = NULL;
        flush_results_and_continue(a, NULL);
        return 0;
    }
    if (json_object_array_length(a->results)) {
        flush_results_and_continue(a, text);
        return 0;
    }
    Sb t = {0};
    bool first = json_object_array_length(a->history) == 0;
    if (first) {
        sb_printf(&t, "<task>\n%s\n</task>\n\n<environment>\nWorkspace root: %s\n", text, a->root);
        if (a->active_file[0])
            sb_printf(&t, "Active editor file: %s\n", rel_of(a, a->active_file));
        sb_printf(&t, "Operating system: Linux\nMode: %s\n</environment>",
                  a->plan_mode ? "PLAN MODE" : "ACT MODE");
    } else
        sb_puts(&t, text);
    char *msg = sb_take(&t);
    flush_results_and_continue(a, msg);
    free(msg);
    return 0;
}

void agent_approve(Agent *a, bool approved, const char *feedback)
{
    if (a->state != AGENT_WAITING_APPROVAL || a->call_index >= a->call_count)
        return;
    AgentToolCall *c = &a->calls[a->call_index];
    int e = a->pending_entry;
    a->state = AGENT_IDLE;
    if (!approved) {
        Sb r = {0};
        sb_puts(&r, "The user denied this operation.");
        if (feedback && *feedback)
            sb_printf(&r, "\n<feedback>\n%s\n</feedback>", feedback);
        char *msg = sb_take(&r);
        add_result(a, c->id, msg, true);
        free(msg);
        entry_set_detail(a, e, feedback && *feedback ? feedback : "Denied", AGENT_TOOL_REJECTED);
        if (feedback && *feedback)
            entry_add(a, AGENT_ENTRY_USER, NULL, feedback, NULL);
        a->skip_rest = true;
        pending_clear(a);
        a->call_index++;
        process_calls(a);
        return;
    }
    if (is_read_tool(c->name)) {
        bool ok;
        char *r = agent_tool_read_only(a, c->name, c->args, &ok);
        add_result(a, c->id, r, !ok);
        entry_set_detail(a, e, ok && !strcmp(c->name, "read_file") ? NULL : r,
                         ok ? AGENT_TOOL_OK : AGENT_TOOL_FAILED);
        free(r);
    } else if (!strcmp(c->name, "execute_command")) {
        start_command(a, c, e);
        if (a->state == AGENT_RUNNING_COMMAND)
            return;
    } else {
        apply_edit(a, c, e);
    }
    pending_clear(a);
    a->call_index++;
    process_calls(a);
}

void agent_cancel(Agent *a)
{
    bool was_busy = a->http.pid || a->command.pid || a->state == AGENT_WAITING_APPROVAL;
    job_stop(&a->http);
    job_stop(&a->command);
    tmp_cleanup(a);
    /* Answer every outstanding call so the history stays valid. */
    for (int i = a->call_index; i < a->call_count; i++)
        add_result(a, a->calls[i].id, "Cancelled by the user.", true);
    calls_clear(a);
    pending_clear(a);
    if (was_busy)
        entry_add(a, AGENT_ENTRY_INFO, NULL, "Cancelled.", NULL);
    a->state = AGENT_IDLE;
    a->generation++;
}

static int parse_status(const char *out)
{
    const char *p = strstr(out, "HTTP_STATUS:");
    const char *last = NULL;
    while (p) {
        last = p;
        p = strstr(p + 1, "HTTP_STATUS:");
    }
    return last ? atoi(last + 12) : 0;
}

bool agent_tick(Agent *a)
{
    if (a->http.pid) {
        job_poll(&a->http);
        if (a->http.pid)
            return true;
        int status = parse_status(a->http.output);
        char resp_path[AGENT_PATH + 32];
        snprintf(resp_path, sizeof resp_path, "%s/response.json", a->tmpdir);
        char *body = read_file_alloc(resp_path, AGENT_RESPONSE_CAP, NULL, NULL);
        tmp_cleanup(a);
        if (a->http.exit_code != 0 || !status) {
            char msg[400];
            const char *o = a->http.output;
            const char *nl = strstr(o, "\nHTTP_STATUS:");
            int len = nl ? (int)(nl - o) : (int)strlen(o);
            snprintf(msg, sizeof msg, "Network request failed (curl exit %d): %.*s",
                     a->http.exit_code, len > 300 ? 300 : len, o);
            free(body);
            set_error(a, msg);
            return false;
        }
        int rc = agent_parse_response(a, body, status);
        free(body);
        if (rc) {
            char msg[sizeof a->error];
            snprintf(msg, sizeof msg, "%s", a->error);
            set_error(a, msg);
            return false;
        }
        a->state = AGENT_IDLE;
        process_calls(a);
        return a->http.pid || a->command.pid;
    }
    if (a->command.pid) {
        job_poll(&a->command);
        bool timed_out = false;
        if (a->command.pid && agent_now_ms() - a->command_started_ms >
                                  (unsigned long long)a->command_timeout_s * 1000u) {
            job_stop(&a->command);
            timed_out = true;
        }
        if (a->command.pid)
            return true;
        AgentToolCall *c = &a->calls[a->call_index];
        const char *out = a->command.output;
        size_t n = a->command.len;
        Sb r = {0};
        if (n > AGENT_COMMAND_TAIL) {
            sb_printf(&r, "[Output truncated; last %d bytes]\n", AGENT_COMMAND_TAIL);
            out += n - AGENT_COMMAND_TAIL;
        }
        sb_puts(&r, out);
        if (timed_out)
            sb_printf(&r, "\n[Command killed after %d s timeout]", a->command_timeout_s);
        else
            sb_printf(&r, "\n[Exit code: %d]", a->command.exit_code);
        char *result = sb_take(&r);
        bool ok = !timed_out && a->command.exit_code == 0;
        add_result(a, c->id, result, !ok);
        entry_set_detail(a, a->pending_entry, result, ok ? AGENT_TOOL_OK : AGENT_TOOL_FAILED);
        free(result);
        pending_clear(a);
        a->state = AGENT_IDLE;
        a->call_index++;
        process_calls(a);
        return a->http.pid || a->command.pid;
    }
    return false;
}

void agent_test_process(Agent *a) { process_calls(a); }
