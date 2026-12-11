/* help(): table sanity (unique keys, 72 columns) and the coverage walk.
 * Every key the walk finds must have an entry. */
#include "unit.h"

#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "handle.h"
#include "gui_backend.h"
#include "help.h"
#include "interp.h"
#include "modules.h"
#include "platform.h"
#include "table.h"
#include "lexer.h"
#include "token.h"
#include "types.h"

static const HelpEntry *const TABLES[] = {help_core, help_methods, help_topics, help_mods1, help_mods2};
#define NTABLES ((int)(sizeof TABLES / sizeof TABLES[0]))

static int n_keys, n_missing;

/* One expected key of `group`: counted, and a missing entry fails. */
static void want(const char *group, const char *key) {
    n_keys++;
    if (!help_find(key)) {
        n_missing++;
        printf("  missing help entry [%s]: %s\n", group, key);
    }
    CHECK(help_find(key) != NULL);
}

/* gui on a build without a gui backend (Linux without X11): adopt gui fails, so it is left out. */
static bool mod_missing(const char *name) { return strcmp(name, "gui") == 0 && !gui_backend_available(); }

static const char *MODS1[] = {"math", "string", "random", "time", "os", "path"};

static const char *module_group(const char *mod) {
    for (size_t i = 0; i < sizeof MODS1 / sizeof MODS1[0]; i++)
        if (strcmp(MODS1[i], mod) == 0) return "mods1";
    return "mods2";
}

static void test_tables(void) {
    CHECK(help_find("len") != NULL);
    CHECK(help_find("int") != NULL);
    CHECK(help_find("help") != NULL);
    CHECK(help_find("topic:help") != NULL);
    CHECK(help_find("no.such.key") == NULL);
    int total = 0;
    for (int t = 0; t < NTABLES; t++) {
        for (const HelpEntry *e = TABLES[t]; e->key; e++) {
            total++;
            CHECK(e->text != NULL);
            /* unique across all five tables */
            int seen = 0;
            for (int u = 0; u < NTABLES; u++)
                for (const HelpEntry *f = TABLES[u]; f->key; f++)
                    if (strcmp(e->key, f->key) == 0) seen++;
            if (seen != 1) printf("  duplicate help key: %s\n", e->key);
            CHECK_INT(seen, 1);
            /* every line at most 72 columns (code points) */
            int col = 0;
            for (const char *p = e->text ? e->text : ""; ; p++) {
                if (*p == '\n' || *p == '\0') {
                    if (col > 72) printf("  line over 72 columns in %s\n", e->key);
                    CHECK(col <= 72);
                    col = 0;
                    if (*p == '\0') break;
                } else if (((unsigned char)*p & 0xC0) != 0x80) {
                    col++;
                }
            }
        }
    }
    printf("  tables: %d entries\n", total);
}

static const char *KEYWORD_EXTRA[] = {"match", "case", "by", "named", "operator"};
static const char *HABIT[] = {"def", "class", "import", "try", "except", "pass", "break", "continue",
                              "finally", "lambda", "print", "input", "True", "False", "None", "self",
                              "return", "raise", "del", "yield", "global", "nonlocal", "assert", "async", "await"};

static void test_keywords(void) {
    char key[96];
    for (int t = TOK_CAT; t <= TOK_VOID; t++) {
        char kw[48];
        const char *tn = token_type_name((TokenType)t);
        size_t i = 0;
        for (; tn[i] && i < sizeof kw - 1; i++) kw[i] = (char)((tn[i] >= 'A' && tn[i] <= 'Z') ? tn[i] + 32 : tn[i]);
        kw[i] = '\0';
        snprintf(key, sizeof key, "topic:%s", kw);
        want("topics", key);
    }
    for (size_t i = 0; i < sizeof KEYWORD_EXTRA / sizeof KEYWORD_EXTRA[0]; i++) {
        snprintf(key, sizeof key, "topic:%s", KEYWORD_EXTRA[i]);
        want("topics", key);
    }
    for (size_t i = 0; i < sizeof HABIT / sizeof HABIT[0]; i++) {
        snprintf(key, sizeof key, "topic:%s", HABIT[i]);
        want("topics", key);
    }
}

/* Names of a table's live string keys, to walk it. */
static void walk_methods(const char *prefix, const char *group, const Table *t) {
    char key[160];
    for (int i = 0; i < t->count; i++) {
        const struct Entry *e = &t->entries[i];
        if (e->deleted || !IS_STR(e->key)) continue;
        const char *nm = AS_STR(e->key)->chars;
        if (nm[0] == '_') continue;
        snprintf(key, sizeof key, "%s.%s", prefix, nm);
        want(group, key);
    }
}

static void test_coverage(void) {
    Interp I;
    interp_init(&I);
    /* adopt every built-in module so each one runs its init */
    Buf src;
    buf_init(&src);
    for (const BuiltinModule *b = module_builtin_list(); b->name; b++) {
        if (mod_missing(b->name)) continue;
        buf_append(&src, "adopt ", 6);
        buf_append(&src, b->name, strlen(b->name));
        buf_append(&src, "\n", 1);
    }
    CHECK_INT(interp_run_source(&I, "t.nya", src.data, src.len), 0);
    buf_free(&src);

    /* builtins: functions, types and error clans */
    for (int i = 0; i < I.builtins.count; i++) {
        const struct Entry *e = &I.builtins.entries[i];
        if (e->deleted || !IS_STR(e->key)) continue;
        want("core", AS_STR(e->key)->chars);
    }
    /* every built-in type (also those with no global name), and its methods */
    for (int t = 0; t < TY_COUNT; t++) {
        const char *tn = type_id_name(t);
        want("core", tn);
        walk_methods(tn, "methods", &I.type_clans[t]->methods);
    }
    /* modules: the module, its public names, its handle and record types */
    for (const BuiltinModule *b = module_builtin_list(); b->name; b++) {
        if (mod_missing(b->name)) continue;
        const char *grp = module_group(b->name);
        want(grp, b->name);
        ObjModule *m = NULL;
        for (int i = 0; i < I.modules.count; i++) {
            const struct Entry *e = &I.modules.entries[i];
            if (!e->deleted && IS_MODULE(e->value) && strcmp(AS_MODULE(e->value)->name->chars, b->name) == 0)
                m = AS_MODULE(e->value);
        }
        CHECK(m != NULL);
        if (m) walk_methods(b->name, grp, &m->globals);
    }
    for (int i = 0; i < I.native_clans.count; i++) {
        const struct Entry *e = &I.native_clans.entries[i];
        if (e->deleted || !IS_STR(e->key) || !IS_CLAN(e->value)) continue;
        const char *key = AS_STR(e->key)->chars; /* "time.Stopwatch" */
        char mod[48];
        const char *dot = strchr(key, '.');
        size_t ml = dot ? (size_t)(dot - key) : 0;
        if (ml == 0 || ml >= sizeof mod) continue;
        memcpy(mod, key, ml);
        mod[ml] = '\0';
        const char *grp = module_group(mod);
        want(grp, key);
        const ObjClan *c = AS_CLAN(e->value);
        if (c->handle_type && c->handle_type->attrs)
            for (const char *const *a = c->handle_type->attrs; *a; a++) {
                char k2[160];
                snprintf(k2, sizeof k2, "%s.%s", key, *a);
                want(grp, k2);
            }
        if (c->handle_type) walk_methods(key, grp, &c->methods);
        if (c->is_record) /* a record's fields (time.TimeParts.year, ...) */
            for (int f = 0; f < c->nfields; f++) {
                char k2[160];
                snprintf(k2, sizeof k2, "%s.%s", key, c->fields[f].name->chars);
                want(grp, k2);
            }
    }
    interp_free(&I);
    printf("  coverage: %d keys, %d missing\n", n_keys, n_missing);
}

/* The first sentence of every entry (cut at the first ". " like help.c's lists) must be whole: not
 * ending in " .", and with balanced double quotes and parentheses. */
static void test_first_sentences(void) {
    for (int t = 0; t < NTABLES; t++)
        for (const HelpEntry *e = TABLES[t]; e->key; e++) {
            if (!e->text || strncmp(e->text, "@see ", 5) == 0) continue;
            char s[600];
            size_t n = 0;
            for (const char *p = e->text; *p && n < sizeof s - 1; p++) {
                if (*p == '\n') {
                    if (p[1] == '\n' || p[1] == '\0' || strncmp(p + 1, "nya> ", 5) == 0) break;
                    s[n++] = ' ';
                    continue;
                }
                s[n++] = *p;
                if (*p == '.' && (p[1] == ' ' || p[1] == '\n' || p[1] == '\0')) break;
            }
            s[n] = '\0';
            int quotes = 0, parens = 0;
            for (size_t i = 0; i < n; i++) {
                if (s[i] == '"') quotes++;
                if (s[i] == '(') parens++;
                if (s[i] == ')') parens--;
            }
            bool bad = (n >= 2 && s[n - 1] == '.' && s[n - 2] == ' ') || quotes % 2 != 0 || parens != 0;
            if (bad) printf("  bad first sentence in %s: %s\n", e->key, s);
            CHECK(!bad);
        }
}

/* help(module) for every built-in module: the Contents list names each item once. */
static void test_contents_unique(void) {
    Interp I;
    interp_init(&I);
    for (const BuiltinModule *b = module_builtin_list(); b->name; b++) {
        if (mod_missing(b->name)) continue;
        Buf cap;
        buf_init(&cap);
        I.capture = &cap;
        char src[128];
        snprintf(src, sizeof src, "adopt %s\nhelp(%s)\n", b->name, b->name);
        CHECK_INT(interp_run_source(&I, "t.nya", src, strlen(src)), 0);
        I.capture = NULL;
        const char *p = cap.data ? strstr(cap.data, "\nContents:\n") : NULL;
        CHECK(p != NULL);
        char names[400][48];
        int nn = 0;
        if (p)
            for (p += 11; *p == ' ';) {
                const char *line = p + 2, *e = strchr(line, '\n');
                size_t len = e ? (size_t)(e - line) : strlen(line);
                size_t k = 0;
                while (k < len && line[k] != ' ' && line[k] != '(') k++;
                if (k >= 48 || nn >= 400) break;
                memcpy(names[nn], line, k);
                names[nn][k] = '\0';
                for (int j = 0; j < nn; j++)
                    if (strcmp(names[j], names[nn]) == 0) {
                        printf("  %s: Contents lists %s twice\n", b->name, names[nn]);
                        CHECK(false);
                    }
                nn++;
                if ((len >= 2 && line[len - 1] == '.' && line[len - 2] == ' ')) {
                    printf("  %s: a Contents line ends in ' .': %s\n", b->name, names[nn - 1]);
                    CHECK(false);
                }
                if (!e) break;
                p = e + 1;
            }
        buf_free(&cap);
    }
    interp_free(&I);
}

static void test_render(bool stress) {
    Interp I;
    interp_init(&I);
    I.gc_stress = stress;
    Buf cap;
    buf_init(&cap);
    I.capture = &cap;
    const char *src =
        "adopt math\nadopt time\nhelp()\nhelp(len)\nhelp(int)\nhelp(str)\nhelp(math)\nhelp(math.sqrt)\n"
        "help(time.stopwatch())\nhelp(\"keywords\")\nhelp(\"modules\")\nhelp(\"fro\")\n"
        "think f(a: int = 2) -> int:\n    \"\"\"Doubles a.\"\"\"\n    bring_back a * 2\nhelp(f)\n";
    CHECK_INT(interp_run_source(&I, "t.nya", src, strlen(src)), 0);
    CHECK(cap.data && strstr(cap.data, "Welcome to Nyathon's help!") != NULL);
    CHECK(cap.data && strstr(cap.data, "think f(a: int = 2) -> int\n\nDoubles a.") != NULL);
    buf_free(&cap);
    I.capture = NULL;
    interp_free(&I);
}

/* --help-json: shape and one "key" per table entry. */
static void test_help_json_shape(void) {
    FILE *f = tmpfile();
    CHECK(f != NULL);
    if (!f) return;
    help_export_json(f);
    long n = ftell(f);
    rewind(f);
    char *s = malloc((size_t)n + 1);
    CHECK(s != NULL);
    if (!s) { fclose(f); return; }
    size_t got = fread(s, 1, (size_t)n, f);
    s[got] = 0;
    fclose(f);
    CHECK(strncmp(s, "{\"keywords\":[\"", 14) == 0);
    CHECK(strstr(s, "\"modules\":[") != NULL);
    {   /* keywords = the lexer keywords + the soft ones, no Python-habit topics */
        const char *m = strstr(s, "\"modules\":[");
        size_t kl = m ? (size_t)(m - s) : 0;
        char *kw = malloc(kl + 1);
        CHECK(kw != NULL);
        if (kw) {
            memcpy(kw, s, kl);
            kw[kl] = 0;
            CHECK(strstr(kw, "\"think\"") && strstr(kw, "\"wait_for\"") && strstr(kw, "\"match\"") && strstr(kw, "\"operator\""));
            CHECK(!strstr(kw, "\"def\"") && !strstr(kw, "\"True\"") && !strstr(kw, "\"print\"") && !strstr(kw, "\"strings\"") && !strstr(kw, "\"comments\"") && !strstr(kw, "\"self\""));
            free(kw);
        }
    }
    CHECK(strstr(s, "\"key\":\"purr\"") != NULL);
    CHECK(got >= 3 && strcmp(s + got - 3, "]}\n") == 0);
    for (int t = 0; t < NTABLES; t++)
        for (const HelpEntry *e = TABLES[t]; e->key; e++) {
            char pat[300];
            snprintf(pat, sizeof pat, "\"key\":\"%s\"", e->key);
            const char *a = strstr(s, pat);
            CHECK(a != NULL);
            if (a) CHECK(strstr(a + 1, pat) == NULL);
        }
    free(s);
}


/* --help-markdown: the reference files. */
static char *md_join(const char *a, const char *b) {
    size_t n = strlen(a) + strlen(b) + 2;
    char *r = malloc(n);
    CHECK(r != NULL);
    snprintf(r, n, "%s/%s", a, b);
    return r;
}

static char *md_dup(const char *s) {
    char *r = malloc(strlen(s) + 1);
    CHECK(r != NULL);
    strcpy(r, s);
    return r;
}

static char *md_read(const char *dir, const char *rel) {
    char *p = md_join(dir, rel);
    size_t n = 0;
    char *s = plat_read_file(p, &n);
    free(p);
    return s;
}

/* The module of a mods-table key: "gui.Window.circle" -> "gui". */
static void md_mod(const char *key, char *out, size_t cap) {
    size_t n = strcspn(key, ".");
    if (n >= cap) n = cap - 1;
    memcpy(out, key, n);
    out[n] = 0;
}


static int md_count(const char *hay, const char *needle) {
    int n = 0;
    for (const char *p = strstr(hay, needle); p; p = strstr(p + 1, needle)) n++;
    return n;
}

static void test_markdown(void) {
    char *tmp = plat_temp_dir();
    CHECK(tmp != NULL);
    if (!tmp) return;
    char na[64], nb[64];
    snprintf(na, sizeof na, "nya_test_tmp_hmd_a_%d", plat_pid());
    snprintf(nb, sizeof nb, "nya_test_tmp_hmd_b_%d", plat_pid());
    char *da = md_join(tmp, na), *db = md_join(tmp, nb);
    CHECK(plat_mkdir(da) == 0 && plat_mkdir(db) == 0);
    char *missing = md_join(da, "no_such_folder");
    CHECK(help_write_markdown(missing) == 2); /* a missing folder is refused */
    free(missing);
    CHECK(help_write_markdown(da) == 0);
    CHECK(help_write_markdown(db) == 0);

    char *b = md_read(da, "builtins.md");
    CHECK(b != NULL);
    if (b) {
        CHECK(strncmp(b, "<!-- generated by nyathon --help-markdown; do not edit -->\n", 59) == 0);
        CHECK(strstr(b, "## `len`\n") != NULL);
        const char *r = strstr(b, "```nya-repl\n");
        CHECK(r != NULL);
        CHECK(strstr(b, "nya> len([4, 5, 6])") != NULL);
        CHECK(strchr(b, '\r') == NULL);
        free(b);
    }
    char *m = md_read(da, "modules/math.md");
    CHECK(m != NULL && strstr(m, "`math.sqrt`") != NULL);
    free(m);

    /* every file is byte-identical across two runs; no file mentions topic:; every non-topic key is in exactly one file */
    Buf all;
    buf_init(&all);
    char *files[200];
    int nf = 0;
    const char *fixed[] = {"index.md", "builtins.md", "types.md", "errors.md"};
    for (int i = 0; i < 4; i++) files[nf++] = md_dup(fixed[i]);
    const HelpEntry *const mt[] = {help_mods1, help_mods2};
    char seen[80][40];
    int nseen = 0;
    for (int t = 0; t < 2; t++)
        for (const HelpEntry *e = mt[t]; e->key; e++) {
            char mod[40];
            md_mod(e->key, mod, sizeof mod);
            bool dup = false;
            for (int i = 0; i < nseen; i++) dup |= strcmp(seen[i], mod) == 0;
            if (dup) continue;
            memcpy(seen[nseen++], mod, strlen(mod) + 1);
            char rel[80];
            snprintf(rel, sizeof rel, "modules/%s.md", mod);
            files[nf++] = md_dup(rel);
        }
    for (int i = 0; i < nf; i++) {
        char *x = md_read(da, files[i]), *y = md_read(db, files[i]);
        CHECK(x != NULL && y != NULL);
        if (x && y) {
            CHECK(strcmp(x, y) == 0);
            CHECK(strstr(x, "topic:") == NULL);
            CHECK(strchr(x, '\r') == NULL);
            if (i >= 1) buf_append(&all, x, strlen(x));
        }
        free(x);
        free(y);
    }
    buf_append(&all, "", 1);
    for (int t = 0; t < NTABLES; t++)
        for (const HelpEntry *e = TABLES[t]; e->key; e++) {
            if (strncmp(e->key, "topic:", 6) == 0) continue;
            char pat[300];
            snprintf(pat, sizeof pat, "# `%s`\n", e->key);
            if (md_count(all.data, pat) != 1) printf("  not exactly once: %s\n", e->key);
            CHECK(md_count(all.data, pat) == 1);
        }
    buf_free(&all);

    /* clean up: only the files this test wrote */
    const char *dirs[] = {da, db};
    for (int d = 0; d < 2; d++) {
        for (int i = 0; i < nf; i++) {
            char *p = md_join(dirs[d], files[i]);
            plat_remove_file(p);
            free(p);
        }
        char *mp = md_join(dirs[d], "modules");
        plat_rmdir(mp);
        free(mp);
        plat_rmdir(dirs[d]);
    }
    for (int i = 0; i < nf; i++) free(files[i]);
    free(da);
    free(db);
    free(tmp);
}

/* Markdown escaping of the prose. */
static void test_markdown_escape(void) {
    static const HelpEntry e = {
        "demo.f", "f(x)",
        "Makes <type type> and 5*4*3*2*1.\n"
        "Path \"\\\" on Windows, a_b_c and a ` tick.\n"
        "Code `a*b<c_d\\e` stays, so does `x`, but `lonely tick is escaped.\n"
        "\n"
        "  indented a*b <x> \\ block\n"
        "\n"
        "nya> \"a*b\" + \"<c_d>\\\\\"\n"
        "'a*b<c_d>\\\\'\n"};
    Buf o;
    buf_init(&o);
    help_md_entry(&o, &e, 2);
    buf_append(&o, "", 1);
    const char *s = o.data;
    CHECK(strstr(s, "Makes \\<type type\\> and 5\\*4\\*3\\*2\\*1.\n") != NULL);
    CHECK(strstr(s, "Path \"\\\\\" on Windows, a\\_b\\_c and a \\` tick.\n") != NULL);
    CHECK(strstr(s, "Code `a*b<c_d\\e` stays, so does `x`, but \\`lonely tick is escaped.\n") != NULL);
    CHECK(strstr(s, "```text\n  indented a*b <x> \\ block\n```\n") != NULL);
    CHECK(strstr(s, "```nya-repl\nnya> \"a*b\" + \"<c_d>\\\\\"\n'a*b<c_d>\\\\'\n```\n") != NULL);
    CHECK(strstr(s, "```text\nf(x)\n```\n") != NULL);
    /* prose comes before the examples */
    CHECK(strstr(s, "Makes") != NULL && strstr(s, "```nya-repl") != NULL && strstr(s, "Makes") < strstr(s, "```nya-repl"));
    buf_free(&o);
}

static void run_tests(void) {
    test_markdown_escape();
    test_help_json_shape();
    test_markdown();
    test_tables();
    test_keywords();
    test_coverage();
    test_first_sentences();
    test_contents_unique();
    test_render(false);
    test_render(true);
}

UNIT_MAIN()
