#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "../agent.h"
#include "../core.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Agent core: request building for both wire formats, response parsing,
 * workspace confinement, exact-replace editing, read-only tools and the
 * approval flow. No network: responses are fed to agent_parse_response. */

static json_object *parse(const char *s)
{
    json_object *j = json_tokener_parse(s);
    assert(j);
    return j;
}

static json_object *get(json_object *o, const char *k)
{
    json_object *v = NULL;
    assert(json_object_object_get_ex(o, k, &v));
    return v;
}

static bool dirty_none(const char *p, void *u) { (void)p; (void)u; return false; }
static int written_count;
static void on_written(const char *p, void *u) { (void)p; (void)u; written_count++; }

int main(void)
{
    char dir[] = "/tmp/folio-agent-test-XXXXXX";
    assert(mkdtemp(dir));
    char path[4096], out[4096];
    snprintf(path, sizeof path, "%s/src", dir);
    assert(!mkdir(path, 0755));
    snprintf(path, sizeof path, "%s/src/main.c", dir);
    assert(!atomic_save(path, "int main(void)\n{\n    return 1;\n}\n"));
    snprintf(path, sizeof path, "%s/README.md", dir);
    assert(!atomic_save(path, "# demo\nhello world\n"));

    char *canon = realpath(dir, NULL);
    assert(canon);

    /* ---- path confinement ---- */
    assert(!agent_resolve_path(canon, "src/main.c", true, out, sizeof out));
    assert(strstr(out, "/src/main.c"));
    assert(!agent_resolve_path(canon, "./src/../README.md", true, out, sizeof out));
    assert(agent_resolve_path(canon, "../etc/passwd", false, out, sizeof out) < 0);
    assert(agent_resolve_path(canon, "/etc/passwd", false, out, sizeof out) < 0);
    assert(agent_resolve_path(canon, "src/../../x", false, out, sizeof out) < 0);
    assert(!agent_resolve_path(canon, "new/dir/file.txt", false, out, sizeof out));
    assert(agent_resolve_path(canon, "missing.txt", true, out, sizeof out) < 0);
    snprintf(path, sizeof path, "%s/escape", canon);
    assert(!symlink("/etc", path));
    assert(agent_resolve_path(canon, "escape/passwd", false, out, sizeof out) < 0);
    assert(agent_resolve_path(canon, "escape", true, out, sizeof out) < 0);
    unlink(path);

    /* ---- exact replace ---- */
    char err[256];
    char *r = agent_replace_text("a b a", "a", "x", false, err, sizeof err);
    assert(!r && strstr(err, "2 places"));
    r = agent_replace_text("a b a", "a", "x", true, err, sizeof err);
    assert(r && !strcmp(r, "x b x"));
    free(r);
    r = agent_replace_text("hello", "zz", "x", false, err, sizeof err);
    assert(!r && strstr(err, "not found"));
    r = agent_replace_text("one two", "two", "2", false, err, sizeof err);
    assert(r && !strcmp(r, "one 2"));
    free(r);

    /* ---- config round trip ---- */
    AgentConfig c, d;
    agent_config_defaults(&c, AGENT_PROVIDER_ANTHROPIC);
    snprintf(c.api_key, sizeof c.api_key, "sk-test");
    c.auto_edit = true;
    snprintf(path, sizeof path, "%s/cfg/agent.json", canon);
    assert(!agent_config_save(&c, path));
    struct stat st;
    assert(!stat(path, &st) && (st.st_mode & 0777) == 0600);
    assert(!agent_config_load(&d, path));
    assert(d.provider == AGENT_PROVIDER_ANTHROPIC && d.auto_edit && !d.auto_command);
    assert(!strcmp(d.api_key, "sk-test") && !strcmp(d.model, c.model));

    /* ---- URLs ---- */
    assert(!agent_request_url(&c, out, sizeof out));
    assert(!strcmp(out, "https://api.anthropic.com/v1/messages"));
    agent_config_defaults(&d, AGENT_PROVIDER_OPENAI);
    snprintf(d.base_url, sizeof d.base_url, "http://localhost:11434/v1/");
    assert(!agent_request_url(&d, out, sizeof out));
    assert(!strcmp(out, "http://localhost:11434/v1/chat/completions"));
    snprintf(d.base_url, sizeof d.base_url, "file:///etc");
    assert(agent_request_url(&d, out, sizeof out) < 0);

    /* ---- custom endpoint from the Agent settings dialog ---- */
    {
        Agent s;
        char cfg[4096 + 32], err[256];
        snprintf(cfg, sizeof cfg, "%s/cfg/custom.json", canon);
        agent_init(&s, cfg);
        AgentConfig draft = s.config;
        draft.provider = AGENT_PROVIDER_OPENAI;
        snprintf(draft.base_url, sizeof draft.base_url, "  https://llm.example.internal:8443/openai/v1/ ");
        snprintf(draft.model, sizeof draft.model, " my-model ");
        snprintf(draft.api_key, sizeof draft.api_key, "sk-custom\n");
        draft.max_tokens = 4096;
        /* invalid drafts leave the agent untouched */
        AgentConfig bad = draft;
        bad.model[0] = 0;
        assert(agent_config_apply(&s, &bad, err, sizeof err) < 0 && strstr(err, "Model"));
        bad = draft;
        snprintf(bad.base_url, sizeof bad.base_url, "llm.example.internal/v1");
        assert(agent_config_apply(&s, &bad, err, sizeof err) < 0 && strstr(err, "https://"));
        bad = draft;
        snprintf(bad.model, sizeof bad.model, "a\"b");
        assert(agent_config_apply(&s, &bad, err, sizeof err) < 0);
        assert(strcmp(s.config.model, "my-model"));
        /* a valid one is trimmed, saved and used for the request URL */
        assert(agent_config_apply(&s, &draft, err, sizeof err) == 0);
        assert(!strcmp(s.config.base_url, "https://llm.example.internal:8443/openai/v1/"));
        assert(!strcmp(s.config.model, "my-model") && !strcmp(s.config.api_key, "sk-custom"));
        AgentConfig back;
        assert(!agent_config_load(&back, cfg));
        assert(back.provider == AGENT_PROVIDER_OPENAI && back.max_tokens == 4096);
        assert(!strcmp(back.base_url, "https://llm.example.internal:8443/openai/v1/"));
        assert(!strcmp(back.model, "my-model") && !strcmp(back.api_key, "sk-custom"));
        assert(!agent_request_url(&s.config, out, sizeof out));
        assert(!strcmp(out, "https://llm.example.internal:8443/openai/v1/chat/completions"));
        /* the next request really goes there: curl's config names this URL */
        agent_set_root(&s, dir);
        assert(!agent_send(&s, "hello"));
        char curl_cfg[4096 + 64], text[4096];
        snprintf(curl_cfg, sizeof curl_cfg, "%s/curl.cfg", s.tmpdir);
        FILE *cf = fopen(curl_cfg, "r");
        assert(cf);
        size_t got = fread(text, 1, sizeof text - 1, cf);
        text[got] = 0;
        fclose(cf);
        assert(strstr(text, "url = \"https://llm.example.internal:8443/openai/v1/chat/completions\""));
        assert(strstr(text, "Authorization: Bearer sk-custom"));
        agent_cancel(&s);
        /* a fresh agent picks the saved endpoint up from the file */
        Agent t;
        agent_init(&t, cfg);
        assert(!strcmp(t.config.base_url, back.base_url) && !strcmp(t.config.model, "my-model"));
        agent_free(&t);
        agent_free(&s);
    }

    /* ---- OpenAI-compatible flow ---- */
    Agent a;
    agent_init(&a, NULL);
    agent_set_root(&a, dir);
    a.host = (AgentHost){dirty_none, on_written, NULL};
    a.config.provider = AGENT_PROVIDER_OPENAI;
    json_object *h = json_object_new_object();
    json_object_object_add(h, "role", json_object_new_string("user"));
    json_object_object_add(h, "text", json_object_new_string("fix main"));
    json_object_array_add(a.history, h);
    char *body = agent_build_request(&a);
    json_object *req = parse(body);
    free(body);
    json_object *msgs = get(req, "messages");
    assert(json_object_array_length(msgs) == 2);
    assert(!strcmp(json_object_get_string(get(json_object_array_get_idx(msgs, 0), "role")), "system"));
    json_object *tools = get(req, "tools");
    assert(json_object_array_length(tools) == 8); /* act mode */
    json_object_put(req);

    const char *openai_reply =
        "{\"choices\":[{\"message\":{\"role\":\"assistant\",\"content\":\"Looking.\","
        "\"tool_calls\":[{\"id\":\"c1\",\"type\":\"function\",\"function\":{\"name\":\"read_file\","
        "\"arguments\":\"{\\\"path\\\":\\\"src/main.c\\\"}\"}},"
        "{\"id\":\"c2\",\"type\":\"function\",\"function\":{\"name\":\"replace_in_file\","
        "\"arguments\":\"{\\\"path\\\":\\\"src/main.c\\\",\\\"old_string\\\":\\\"return 1;\\\",\\\"new_string\\\":\\\"return 0;\\\"}\"}}]}}],"
        "\"usage\":{\"prompt_tokens\":10,\"completion_tokens\":5}}";
    assert(!agent_parse_response(&a, openai_reply, 200));
    assert(a.call_count == 2 && !strcmp(a.calls[1].name, "replace_in_file"));
    assert(a.tokens_in == 10 && a.tokens_out == 5);

    /* Build the request again: the assistant turn must carry tool_calls. */
    body = agent_build_request(&a);
    req = parse(body);
    free(body);
    msgs = get(req, "messages");
    json_object *asst = json_object_array_get_idx(msgs, 2);
    assert(json_object_array_length(get(asst, "tool_calls")) == 2);
    json_object_put(req);

    /* Read-only tool runs directly. */
    bool ok;
    char *res = agent_tool_read_only(&a, "read_file", a.calls[0].args, &ok);
    assert(ok && strstr(res, "return 1;"));
    free(res);
    json_object *la = parse("{\"path\":\".\",\"recursive\":true}");
    res = agent_tool_read_only(&a, "list_files", la, &ok);
    assert(ok && strstr(res, "src/main.c") && strstr(res, "src/"));
    free(res);
    json_object_put(la);
    json_object *sa = parse("{\"path\":\".\",\"regex\":\"hel+o\",\"file_pattern\":\"*.md\"}");
    res = agent_tool_read_only(&a, "search_files", sa, &ok);
    assert(ok && strstr(res, "README.md:2:"));
    free(res);
    json_object_put(sa);
    json_object *bad = parse("{\"path\":\"../../etc/passwd\"}");
    res = agent_tool_read_only(&a, "read_file", bad, &ok);
    assert(!ok && strstr(res, "outside"));
    free(res);
    json_object_put(bad);

    agent_free(&a);

    /* ---- approval flow without network: feed calls, approve the edit ---- */
    agent_init(&a, NULL);
    agent_set_root(&a, dir);
    a.host = (AgentHost){dirty_none, on_written, NULL};
    snprintf(a.config.api_key, sizeof a.config.api_key, "%s", ""); /* no key */
    h = json_object_new_object();
    json_object_object_add(h, "role", json_object_new_string("user"));
    json_object_object_add(h, "text", json_object_new_string("fix main"));
    json_object_array_add(a.history, h);
    assert(!agent_parse_response(&a, openai_reply, 200));
    /* drive the private loop through agent_tick's entry point: emulate a
     * finished request by calling approve after processing */
    agent_test_process(&a);
    assert(a.state == AGENT_WAITING_APPROVAL);
    assert(a.pending_before && strstr(a.pending_before, "return 1;"));
    assert(a.pending_after && strstr(a.pending_after, "return 0;"));
    written_count = 0;
    unsetenv("OPENAI_API_KEY");
    agent_approve(&a, true, NULL);
    assert(written_count == 1);
    snprintf(path, sizeof path, "%s/src/main.c", canon);
    char buf[256];
    assert(!read_text(path, buf, sizeof buf) && strstr(buf, "return 0;"));
    /* No key: the follow-up request fails cleanly instead of running curl. */
    assert(a.state == AGENT_ERROR);
    /* Every tool call got a result in the last user message. */
    size_t hn = json_object_array_length(a.history);
    json_object *last = json_object_array_get_idx(a.history, hn - 1);
    assert(json_object_array_length(get(last, "tool_results")) == 2);
    agent_free(&a);

    /* ---- Anthropic format + plan mode ---- */
    agent_init(&a, NULL);
    agent_set_root(&a, dir);
    a.config.provider = AGENT_PROVIDER_ANTHROPIC;
    a.plan_mode = true;
    h = json_object_new_object();
    json_object_object_add(h, "role", json_object_new_string("user"));
    json_object_object_add(h, "text", json_object_new_string("plan it"));
    json_object_array_add(a.history, h);
    const char *anth_reply =
        "{\"id\":\"m\",\"type\":\"message\",\"role\":\"assistant\",\"content\":["
        "{\"type\":\"text\",\"text\":\"I'll look.\"},"
        "{\"type\":\"tool_use\",\"id\":\"tu1\",\"name\":\"list_files\",\"input\":{\"path\":\".\"}}],"
        "\"stop_reason\":\"tool_use\",\"usage\":{\"input_tokens\":7,\"output_tokens\":3}}";
    assert(!agent_parse_response(&a, anth_reply, 200));
    assert(a.call_count == 1 && !strcmp(a.calls[0].id, "tu1"));
    json_object *results = json_object_new_object();
    json_object_object_add(results, "role", json_object_new_string("user"));
    json_object_object_add(results, "text", json_object_new_string(""));
    json_object *tr = json_object_new_array(), *one = json_object_new_object();
    json_object_object_add(one, "id", json_object_new_string("tu1"));
    json_object_object_add(one, "content", json_object_new_string("src/"));
    json_object_array_add(tr, one);
    json_object_object_add(results, "tool_results", tr);
    json_object_array_add(a.history, results);
    body = agent_build_request(&a);
    req = parse(body);
    free(body);
    assert(json_object_get_string(get(req, "system"))[0]);
    msgs = get(req, "messages");
    assert(json_object_array_length(msgs) == 3);
    json_object *blocks = get(json_object_array_get_idx(msgs, 1), "content");
    assert(!strcmp(json_object_get_string(get(json_object_array_get_idx(blocks, 1), "type")), "tool_use"));
    blocks = get(json_object_array_get_idx(msgs, 2), "content");
    assert(json_object_array_length(blocks) == 1);
    assert(!strcmp(json_object_get_string(get(json_object_array_get_idx(blocks, 0), "type")), "tool_result"));
    tools = get(req, "tools");
    assert(json_object_array_length(tools) == 5); /* plan mode: read-only + ask + respond */
    for (size_t i = 0; i < json_object_array_length(tools); i++) {
        const char *n = json_object_get_string(get(json_object_array_get_idx(tools, i), "name"));
        assert(strcmp(n, "write_to_file") && strcmp(n, "execute_command"));
    }
    json_object_put(req);
    /* Provider error surfaces the message. */
    assert(agent_parse_response(&a, "{\"type\":\"error\",\"error\":{\"type\":\"authentication_error\",\"message\":\"invalid x-api-key\"}}", 401) < 0);
    assert(strstr(a.error, "invalid x-api-key"));
    agent_free(&a);

    /* cleanup */
    char cmd[4200];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", canon);
    assert(system(cmd) == 0);
    free(canon);
    puts("Agent request/response, confinement, replace, tools and approval passed");
    return 0;
}
