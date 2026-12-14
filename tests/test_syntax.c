#define _POSIX_C_SOURCE 200809L

#include "../syntax.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int kind_of(int mode, const char *line, const char *needle) {
    SynToken tokens[128];
    size_t count = 0, i;
    const char *at = strstr(line, needle);
    assert(at != NULL);
    syntax_line(mode, line, strlen(line), 0, tokens, 128, &count);
    for (i = 0; i < count; i++) {
        if (tokens[i].start <= (size_t)(at - line) &&
            tokens[i].end >= (size_t)(at - line) + strlen(needle))
            return tokens[i].kind;
    }
    return SYN_TEXT;
}

static void write_file(const char *path, const char *text) {
    FILE *file = fopen(path, "wb");
    assert(file != NULL);
    assert(fwrite(text, 1, strlen(text), file) == strlen(text));
    assert(fclose(file) == 0);
}

static int mode_of(const char *id) {
    int i;
    for (i = 0; i < syntax_language_count(); i++) {
        int m = syntax_language_mode_at(i);
        if (!strcmp(syntax_language_id(m), id)) return m;
    }
    return -1;
}

static void test_language_coverage(void) {
    static const struct { const char *file, *id; } cases[] = {
        {"main.gleam", "gleam"}, {"app.mojo", "mojo"}, {"lib.ha", "hare"},
        {"x.janet", "janet"}, {"init.fnl", "fennel"}, {"main.rkt", "racket"},
        {"a.raku", "raku"}, {"w.vala", "vala"}, {"s.bal", "ballerina"},
        {"main.roc", "roc"}, {"q.qs", "qsharp"}, {"x.kql", "kusto"},
        {"s.ahk", "autohotkey"}, {"login.feature", "gherkin"},
        {"api.thrift", "thrift"}, {"m.capnp", "capnp"}, {"s.fbs", "flatbuffers"},
        {"site.pp", "puppet"}, {"justfile", "just"}, {"build.ninja", "ninja"},
        {"board.dts", "devicetree"}, {"link.ld", "linkerscript"}, {"x.ll", "llvm"},
        {"m.wat", "wat"}, {"c.pkl", "pkl"}, {"c.kdl", "kdl"}, {"x.hjson", "hjson"},
        {"x.ron", "ron"}, {"x.dhall", "dhall"}, {"paper.typ", "typst"},
        {"guide.adoc", "asciidoc"}, {"todo.org", "org"}, {"a.textile", "textile"},
        {"ls.1", "roff"}, {"refs.bib", "bibtex"}, {"flow.mmd", "mermaid"},
        {"seq.puml", "plantuml"}, {"g.dot", "dot"}, {"api.http", "http"},
        {"page.pug", "pug"}, {"v.haml", "haml"}, {"t.liquid", "liquid"},
        {"t.njk", "nunjucks"}, {"welcome.blade.php", "blade"}, {"v.ejs", "ejs"},
        {"x.templ", "templ"}, {"config.nu", "nushell"}, {"x.luau", "luau"},
        {"player.gd", "gdscript"}, {"water.gdshader", "gdshader"},
        {"c.vy", "vyper"}, {"proof.dfy", "dafny"}, {"spec.tla", "tla"},
        {"q.smt2", "smtlib"}, {"part.scad", "openscad"}, {"cut.gcode", "gcode"},
        {"Caddyfile", "caddyfile"}, {"requirements.txt", "pip-requirements"},
        {"CODEOWNERS", "ignore"}, {"Procfile", "procfile"}, {"view.xaml", "xml"},
        {"events.jsonl", "json"}, {"report.qmd", "quarto"}, {"a.Rmd", "rmarkdown"},
        {".clang-format", "yaml"}, {"Snakefile", "python"}, {"Fastfile", "ruby"},
        {"README.md", "markdown"}, {"notes.rst", "restructuredtext"}
    };
    size_t i;
    assert(syntax_language_count() > 230);
    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        int got = syntax_detect_language(cases[i].file, NULL), want = mode_of(cases[i].id);
        if (want < 0 || got != want) {
            fprintf(stderr, "detect %s: got %s, want %s\n", cases[i].file,
                    syntax_language_id(got), cases[i].id);
            assert(0);
        }
    }
    {
        char buf[8192];
        size_t n = syntax_builtin_extensions(buf, sizeof buf);
        assert(n > 1000 && strstr(buf, " gleam") && strstr(buf, "cmakelists.txt"));
    }
}

static void test_documents(void) {
    int md = mode_of("markdown"), adoc = mode_of("asciidoc"), org = mode_of("org");
    int rst = mode_of("restructuredtext"), typ = mode_of("typst");
    SynToken t[64];
    size_t n;
    uint8_t st;
    assert(kind_of(md, "## Install", "Install") == SYN_KEYWORD);
    assert(kind_of(md, "- item with **bold** text", "-") == SYN_OPERATOR);
    assert(kind_of(md, "- item with **bold** text", "**bold**") == SYN_KEYWORD);
    assert(kind_of(md, "use *emphasis* here", "*emphasis*") == SYN_TYPE);
    assert(kind_of(md, "run `make` now", "`make`") == SYN_STRING);
    assert(kind_of(md, "see [docs](https://x.y) ok", "[docs]") == SYN_FUNCTION);
    assert(kind_of(md, "see [docs](https://x.y) ok", "(https://x.y)") == SYN_STRING);
    assert(kind_of(md, "1. first", "1.") == SYN_OPERATOR);
    assert(kind_of(md, "- [x] done", "[x]") == SYN_NUMBER);
    assert(kind_of(md, "> quoted", "> quoted") == SYN_COMMENT);
    assert(kind_of(md, "snake_case_name stays", "snake_case_name") == SYN_TEXT);
    /* Inside a fence, "# comment" is code, not a heading. */
    st = syntax_line(md, "```python", 9, 0, t, 64, &n);
    assert(st != 0);
    st = syntax_line(md, "# not a heading", 15, st, t, 64, &n);
    assert(st != 0 && n == 0);
    st = syntax_line(md, "```", 3, st, t, 64, &n);
    assert(st == 0);
    assert(kind_of(adoc, "== Section", "Section") == SYN_KEYWORD);
    assert(kind_of(adoc, ":toc: left", ":toc:") == SYN_PREPROCESSOR);
    assert(kind_of(adoc, "// note", "// note") == SYN_COMMENT);
    assert(kind_of(org, "* TODO Headline", "TODO") == SYN_KEYWORD);
    assert(kind_of(org, "#+TITLE: Plan", "#+TITLE:") == SYN_PREPROCESSOR);
    assert(kind_of(org, "use =code= here", "=code=") == SYN_STRING);
    assert(kind_of(rst, ".. note:: careful", ".. note::") == SYN_PREPROCESSOR);
    assert(kind_of(rst, "call ``run()`` now", "``run()``") == SYN_STRING);
    assert(kind_of(typ, "= Title", "Title") == SYN_KEYWORD);
    assert(kind_of(typ, "#set text(size: 11pt)", "#set") == SYN_PREPROCESSOR);
    assert(kind_of(typ, "area $pi r^2$ here", "$pi r^2$") == SYN_NUMBER);
}

int main(void) {
    test_language_coverage();
    test_documents();
    int c = syntax_detect_language("main.c", NULL);
    int python = syntax_detect_language("tool.py", NULL);
    int html = syntax_detect_language("index.html", NULL);
    int css = syntax_detect_language("site.css", NULL);
    int json = syntax_detect_language("data.json", NULL);
    int yaml = syntax_detect_language("config.yaml", NULL);
    int sql = syntax_detect_language("query.sql", NULL);
    int rust = syntax_detect_language("main.rs", NULL);
    int go = syntax_detect_language("main.go", NULL);
    SynToken tokens[128];
    size_t count = 0;
    uint8_t state;
    char dir_template[512];
    const char *tmp = getenv("TMPDIR");
    if (!tmp || !*tmp) tmp = getenv("TEMP");
    if (!tmp || !*tmp) tmp = "/tmp";
    snprintf(dir_template, sizeof dir_template, "%s/folio-syntax-test-XXXXXX", tmp);
    char *dir;
    char path[512], bad_path[512], error[160];
    int invalid = 0, custom;

    assert(syntax_language_count() > 130);
    assert(c == 1 && python == 3 && html == 10 && css == 11);
    assert(!strcmp(syntax_language_name(c), "C"));
    assert(!strcmp(syntax_language_id(python), "python"));
    assert(syntax_detect_language("Dockerfile", NULL) ==
           syntax_detect_language("app.dockerfile", NULL));
    assert(syntax_detect_language("CMakeLists.txt", NULL) !=
           syntax_detect_language("notes.txt", NULL));
    assert(syntax_detect_language("script", "#!/usr/bin/env python3.12\n") == python);
    assert(syntax_detect_language("script", "#!/bin/sh\n") ==
           syntax_detect_language("run.sh", NULL));
    assert(syntax_detect_language("unknown.zzz", NULL) ==
           syntax_detect_language("unknown.qqq", NULL));
    assert(syntax_language_is_plain(syntax_detect_language("notes.txt", NULL)));
    assert(syntax_classic_language(c) != NULL);
    assert(syntax_classic_language(html) == NULL);

    assert(kind_of(c, "#include <stdio.h>", "#include") == SYN_PREPROCESSOR);
    assert(kind_of(c, "int main(void) { return 0; }", "int") == SYN_TYPE);
    assert(kind_of(c, "int main(void) { return 0; }", "main") == SYN_FUNCTION);
    assert(kind_of(c, "const char *s = \"hi\"; // note", "\"hi\"") == SYN_STRING);
    assert(kind_of(c, "const char *s = \"hi\"; // note", "// note") == SYN_COMMENT);
    assert(kind_of(python, "def run(): return True", "def") == SYN_KEYWORD);
    assert(kind_of(html, "<a href=\"x\">Home</a>", "a") == SYN_KEYWORD);
    assert(kind_of(html, "<a href=\"x\">Home</a>", "href") == SYN_TYPE);
    assert(kind_of(html, "<a href=\"x\">Home</a>", "\"x\"") == SYN_STRING);
    assert(kind_of(css, ".card { color: #fff; margin: 1px; }", "color") ==
           SYN_FUNCTION);
    assert(kind_of(json, "{\"name\": true}", "\"name\"") == SYN_FUNCTION);
    assert(kind_of(yaml, "name: Folio", "name") == SYN_FUNCTION);
    assert(kind_of(sql, "SELECT * FROM users WHERE id = 1", "SELECT") ==
           SYN_KEYWORD);
    assert(kind_of(rust, "let x: &'static str = \"hi\";", "'static") == SYN_TEXT);
    assert(kind_of(rust, "let c = 'x';", "'x'") == SYN_STRING);
    assert(kind_of(syntax_detect_language("README.md", NULL), "# Title", "# Title") ==
           SYN_KEYWORD);
    assert(kind_of(syntax_detect_language("change.diff", NULL), "+added", "+added") ==
           SYN_STRING);

    state = syntax_line(python, "s = \"\"\"one", 11, 0, tokens, 128, &count);
    assert(state != 0);
    state = syntax_line(python, "two\"\"\"", 6, state, tokens, 128, &count);
    assert(state == 0);
    state = syntax_line(go, "s := `one", 9, 0, tokens, 128, &count);
    assert(state != 0);
    state = syntax_line(go, "two`", 4, state, tokens, 128, &count);
    assert(state == 0);

    dir = mkdtemp(dir_template);
    assert(dir != NULL);
    snprintf(path, sizeof path, "%s/nova.json", dir);
    write_file(path,
               "{\n"
               "  \"name\": \"NovaLang\",\n"
               "  \"id\": \"novalang\",\n"
               "  \"extensions\": [\"nova\", \"py\"],\n"
               "  \"filenames\": [\"Novafile\"],\n"
               "  \"keywords\": [\"orbit\", \"launch\"],\n"
               "  \"types\": [\"Rocket\"],\n"
               "  \"constants\": [\"ready\"],\n"
               "  \"lineComments\": [\"--\"],\n"
               "  \"blockComments\": [[\"{-\" , \"-}\"]],\n"
               "  \"strings\": [[\"\\\"\", \"\\\"\"], [\"'\", \"'\"]],\n"
               "  \"annotations\": true\n"
               "}\n");
    snprintf(bad_path, sizeof bad_path, "%s/broken.json", dir);
    write_file(bad_path, "{\"name\": 42}\n");

    assert(syntax_validate_custom_language(path, error, sizeof error) == 0);
    assert(syntax_validate_custom_language(bad_path, error, sizeof error) != 0);
    assert(error[0] != 0);
    assert(syntax_load_custom_languages(dir, &invalid) == 1);
    assert(invalid == 1);
    assert(syntax_custom_language_count() == 1);
    custom = syntax_detect_language("main.nova", NULL);
    assert(syntax_language_is_custom(custom));
    assert(!strcmp(syntax_language_name(custom), "NovaLang"));
    assert(syntax_detect_language("Novafile", NULL) == custom);
    /* Custom definitions override built-in extension detection. */
    assert(syntax_detect_language("tool.py", NULL) == custom);
    assert(kind_of(custom, "orbit Rocket ready -- go", "orbit") == SYN_KEYWORD);
    assert(kind_of(custom, "orbit Rocket ready -- go", "Rocket") == SYN_TYPE);
    assert(kind_of(custom, "orbit Rocket ready -- go", "-- go") == SYN_COMMENT);
    assert(kind_of(custom, "launch \"now\"", "\"now\"") == SYN_STRING);

    assert(syntax_load_custom_languages("/tmp/folio-syntax-no-such-dir", &invalid) == 0);
    assert(invalid == 0);
    assert(syntax_custom_language_count() == 0);
    assert(syntax_detect_language("tool.py", NULL) == python);

    unlink(path);
    unlink(bad_path);
    rmdir(dir);
    return 0;
}
