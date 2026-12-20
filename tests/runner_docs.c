/* Docs mode of the test runner: runner <exe> --docs <docs_dir> [<reference_dir>]
 * Runs every code block of every Markdown file under docs_dir (see check_file for the block rules)
 * and, when reference_dir is given, checks that `exe --help-markdown` still writes exactly the
 * committed library reference. Every run happens in a fresh temp folder that this runner creates
 * and removes again. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "runner_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BLOCK_TIMEOUT_SECONDS 10

typedef enum { B_NYA, B_ERROR, B_REPL, B_OUTPUT, B_INPUT, B_OTHER, B_BADTAG } Kind;

typedef struct {
    Kind kind;
    char tag[96];
    int line;         /* 1-based line of the opening fence */
    int blank_before; /* only blank lines between the previous block's closing fence and this one */
    int used;         /* taken as the input/output block of a program */
    int open_at_eof;  /* the closing fence is missing */
    char *text;       /* body, every line ends with \n */
} Block;

static int passed = 0, failed = 0, skipped = 0;
static char exe_abs[2048];
static int no_gui = 0;

static void *xrealloc(void *p, size_t n) {
    void *q = realloc(p, n);
    if (!q) { fprintf(stderr, "runner: out of memory\n"); exit(2); }
    return q;
}

static char *xstrdup(const char *s) {
    char *c = xrealloc(NULL, strlen(s) + 1);
    memcpy(c, s, strlen(s) + 1);
    return c;
}

/* Trims trailing newlines in place. */
static void trim_nl(char *s) {
    size_t n = strlen(s);
    while (n > 0 && s[n - 1] == '\n') s[--n] = '\0';
}

static int is_blank(const char *b, const char *e) {
    for (; b < e; b++) if (*b != ' ' && *b != '\t' && *b != '\r') return 0;
    return 1;
}

/* Fence tags that are not Nyathon blocks and are not run (the empty tag is a plain fence). */
static const char *const IGNORED_TAGS[] = { "", "text", "sh", "bash", "powershell", "console", "json", "toml", "ini", "ebnf" };

static Kind classify(const char *tag) {
    if (strcmp(tag, "nya") == 0) return B_NYA;
    if (strcmp(tag, "nya-error") == 0) return B_ERROR;
    if (strcmp(tag, "nya-repl") == 0) return B_REPL;
    if (strcmp(tag, "output") == 0) return B_OUTPUT;
    if (strcmp(tag, "input") == 0) return B_INPUT;
    for (size_t i = 0; i < sizeof IGNORED_TAGS / sizeof IGNORED_TAGS[0]; i++)
        if (strcmp(tag, IGNORED_TAGS[i]) == 0) return B_OTHER;
    return B_BADTAG; /* any other tag is a typo until it is added to the allowlist */
}

/* A fence line: up to 3 spaces of indent, then 3 or more backticks or tildes (CommonMark). On success
 * returns 1 and sets *ch, *len (fence characters), *indent, *rest (what follows the fence characters). */
static int fence_at(const char *p, const char *end, char *ch, int *len, int *indent, const char **rest) {
    int ind = 0;
    while (p + ind < end && p[ind] == ' ' && ind < 3) ind++;
    const char *q = p + ind;
    if (q >= end || (*q != '`' && *q != '~')) return 0;
    char c = *q;
    int n = 0;
    while (q + n < end && q[n] == c) n++;
    if (n < 3) return 0;
    *ch = c;
    *len = n;
    *indent = ind;
    *rest = q + n;
    return 1;
}

/* Splits normalised (LF) text into fenced blocks. Returns the count; *out is malloc'd. A block closes
 * with a fence of the same character, at least as long, and nothing after it. */
static int parse_blocks(const char *text, Block **out) {
    Block *blocks = NULL;
    int n = 0, cap = 0, line_no = 0, in_block = 0, blank_run = 1;
    char open_ch = 0;
    int open_len = 0, open_indent = 0;
    size_t body_len = 0, body_cap = 0;
    const char *p = text;
    while (*p) {
        const char *eol = strchr(p, '\n');
        const char *end = eol ? eol : p + strlen(p);
        line_no++;
        char fch;
        int flen, find;
        const char *rest;
        if (fence_at(p, end, &fch, &flen, &find, &rest)) {
            const char *tb = rest, *te = end;
            while (tb < te && (*tb == ' ' || *tb == '\t')) tb++;
            while (te > tb && (te[-1] == ' ' || te[-1] == '\t' || te[-1] == '\r')) te--;
            if (in_block) {
                if (te == tb && fch == open_ch && flen >= open_len) {
                    in_block = 0;
                    blank_run = 1;
                    blocks[n - 1].open_at_eof = 0;
                    goto next;
                }
            } else if (!(fch == '`' && memchr(tb, '`', (size_t)(te - tb)))) { /* a backtick fence's tag has no backtick */
                if (n == cap) { cap = cap ? cap * 2 : 16; blocks = xrealloc(blocks, (size_t)cap * sizeof *blocks); }
                Block *b = &blocks[n++];
                memset(b, 0, sizeof *b);
                size_t tl = (size_t)(te - tb);
                if (tl >= sizeof b->tag) tl = sizeof b->tag - 1;
                memcpy(b->tag, tb, tl);
                b->tag[tl] = '\0';
                b->kind = classify(b->tag);
                b->line = line_no;
                b->blank_before = blank_run;
                b->open_at_eof = 1;
                b->text = xrealloc(NULL, 1);
                b->text[0] = '\0';
                body_len = 0;
                body_cap = 1;
                open_ch = fch;
                open_len = flen;
                open_indent = find;
                in_block = 1;
                goto next;
            }
        }
        if (in_block) {
            Block *b = &blocks[n - 1];
            const char *lp = p;
            for (int k = 0; k < open_indent && lp < end && *lp == ' '; k++) lp++; /* drop the fence's indent */
            size_t ll = (size_t)(end - lp);
            if (ll && lp[ll - 1] == '\r') ll--;
            if (body_len + ll + 2 > body_cap) {
                body_cap = (body_len + ll + 2) * 2;
                b->text = xrealloc(b->text, body_cap);
            }
            memcpy(b->text + body_len, lp, ll);
            body_len += ll;
            b->text[body_len++] = '\n';
            b->text[body_len] = '\0';
        } else if (!is_blank(p, end)) {
            blank_run = 0;
        }
    next:
        if (!eol) break;
        p = eol + 1;
    }
    *out = blocks;
    return n;
}

static void free_blocks(Block *b, int n) {
    for (int i = 0; i < n; i++) free(b[i].text);
    free(b);
}

static void fail_block(const char *path, const Block *b, const char *why) {
    printf("FAIL %s:%d %s\n", path, b->line, b->tag);
    if (why) printf("    %s\n", why);
    failed++;
}

typedef struct {
    char work[1100], io[1100];
    char in_path[1200], out_path[1200], err_path[1200];
} Sandbox;

static void sandbox_destroy(Sandbox *s) {
    if (s->work[0]) remove_tree(s->work);
    if (s->io[0]) remove_tree(s->io);
    s->work[0] = s->io[0] = '\0';
}

/* A fresh working folder (the program's cwd) and a second one for the redirected stdin/stdout/stderr. */
static int sandbox_create(Sandbox *s) {
    memset(s, 0, sizeof *s);
    if (!make_temp_dir(s->work, sizeof s->work)) { s->work[0] = '\0'; return 0; }
    if (!make_temp_dir(s->io, sizeof s->io)) { s->io[0] = '\0'; sandbox_destroy(s); return 0; }
    snprintf(s->in_path, sizeof s->in_path, "%s/stdin.txt", s->io);
    snprintf(s->out_path, sizeof s->out_path, "%s/stdout.txt", s->io);
    snprintf(s->err_path, sizeof s->err_path, "%s/stderr.txt", s->io);
    return 1;
}

static int write_text(const char *dir, const char *name, const char *text) {
    char p[1300];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    return write_file(p, text, strlen(text));
}

/* Runs `exe args...` in the sandbox; *out / *err get the normalised text. When the input file cannot be
 * written the program is not started (started = 0). */
static RunResult run_in(Sandbox *s, const char *const *args, const char *input, char **out, char **err) {
    RunResult code = {0, 0, 0};
    if (write_file(s->in_path, input, strlen(input)))
        code = run_process(exe_abs, args, s->work, s->in_path, s->out_path, s->err_path, BLOCK_TIMEOUT_SECONDS);
    *out = read_file(s->out_path);
    *err = read_file(s->err_path);
    if (!*out) *out = xstrdup("");
    if (!*err) *err = xstrdup("");
    normalize(*out);
    normalize(*err);
    return code;
}

/* A nya / nya-error block with its optional input and expected output. */
static void run_program_block(const char *path, const Block *b, const char *input, const char *expect) {
    int is_error = b->kind == B_ERROR;
    char *want = xstrdup(expect);
    trim_nl(want);
    for (int vm = 0; vm < 2; vm++) {
    if (!(runner_engines & (vm ? ENGINE_VM : ENGINE_TREE))) continue;
    int ok = 1;
    for (int stress = 0; stress < 2 && ok; stress++) {
        /* every run gets its own fresh working folder */
        Sandbox sb;
        if (!sandbox_create(&sb)) { fail_block(path, b, "cannot create a temp folder"); ok = 0; break; }
        if (!write_text(sb.work, "example.nya", b->text)) {
            fail_block(path, b, "cannot write example.nya");
            sandbox_destroy(&sb);
            ok = 0;
            break;
        }
        const char *av[5];
        int na = 0;
        if (!vm) av[na++] = "--tree";
        if (stress) av[na++] = "--gc-stress";
        av[na++] = "example.nya";
        av[na] = NULL;
        char *out, *err;
        RunResult rr = run_in(&sb, av, input, &out, &err);
        int code = rr.exit_code;
        sandbox_destroy(&sb);
        char why[2200] = "";
        if (!rr.started) snprintf(why, sizeof why, "cannot start %s (or write its input)", exe_abs);
        else if (rr.timed_out) snprintf(why, sizeof why, "timed out after %d seconds", BLOCK_TIMEOUT_SECONDS);
        else if (!is_error && code != 0) snprintf(why, sizeof why, "exit code %d (expected 0)", code);
        else if (is_error && code == 0) snprintf(why, sizeof why, "exit code 0 (a nya-error block must fail)");
        char *got = xstrdup(is_error ? err : out);
        trim_nl(got);
        if (!why[0] && strcmp(want, got) != 0) {
            ok = 0;
            fail_block(path, b, stress ? (vm ? "(vm, under --gc-stress)" : "(under --gc-stress)") : (vm ? "(vm)" : NULL));
            diff_hint(is_error ? "stderr" : "stdout", want, got);
        } else if (why[0]) {
            ok = 0;
            fail_block(path, b, why);
            if (rr.started && !rr.timed_out && !is_error && err[0]) printf("    stderr: %.200s\n", err);
        }
        free(got);
        free(out);
        free(err);
    }
    if (ok) passed++;
    }
    free(want);
}

/* A nya block with no output block: `--check` only. */
static void run_check_block(const char *path, const Block *b) {
    Sandbox sb;
    if (!sandbox_create(&sb)) { fail_block(path, b, "cannot create a temp folder"); return; }
    if (!write_text(sb.work, "example.nya", b->text)) {
        fail_block(path, b, "cannot write example.nya");
        sandbox_destroy(&sb);
        return;
    }
    const char *args[] = { "--check", "example.nya", NULL };
    char *out, *err;
    RunResult rr = run_in(&sb, args, "", &out, &err);
    if (rr.started && !rr.timed_out && rr.exit_code == 0) passed++;
    else if (!rr.started) fail_block(path, b, "cannot start the program for --check");
    else if (rr.timed_out) fail_block(path, b, "--check timed out");
    else {
        fail_block(path, b, "--check failed");
        printf("    %.300s\n", err[0] ? err : out);
    }
    free(out);
    free(err);
    sandbox_destroy(&sb);
}

static void run_repl_block(const char *path, const Block *b) {
    for (int vm = 0; vm < 2; vm++) {
    if (!(runner_engines & (vm ? ENGINE_VM : ENGINE_TREE))) continue;
    int ok = 1;
    for (int stress = 0; stress < 2 && ok; stress++) {
        Sandbox sb;
        if (!sandbox_create(&sb)) { fail_block(path, b, "cannot create a temp folder"); ok = 0; break; }
        if (!write_text(sb.work, "example.repl", b->text)) {
            fail_block(path, b, "cannot write example.repl");
            sandbox_destroy(&sb);
            ok = 0;
            break;
        }
        const char *av[6];
        int na = 0;
        if (!vm) av[na++] = "--tree";
        if (stress) av[na++] = "--gc-stress";
        av[na++] = "--repl-check";
        av[na++] = "example.repl";
        av[na] = NULL;
        char *out, *err;
        RunResult rr = run_in(&sb, av, "", &out, &err);
        sandbox_destroy(&sb);
        if (!rr.started || rr.timed_out || rr.exit_code != 0) {
            ok = 0;
            if (!rr.started) fail_block(path, b, "cannot start the program for --repl-check");
            else if (rr.timed_out) fail_block(path, b, "--repl-check timed out");
            else fail_block(path, b, stress ? "--repl-check failed (under --gc-stress)" : "--repl-check failed");
            if (rr.started && !rr.timed_out) printf("%s%s", out, err);
        }
        free(out);
        free(err);
    }
    if (ok) passed++;
    }
}

static int adjacent_kind(Block *bl, int n, int i, Kind k) {
    return i < n && bl[i].blank_before && bl[i].kind == k && !bl[i].used;
}

static void check_file(const char *path) {
    char *text = read_file(path);
    if (!text) { printf("FAIL %s:1 cannot read the file\n", path); failed++; return; }
    normalize(text);
    Block *bl = NULL;
    int n = parse_blocks(text, &bl);
    free(text);
    for (int i = 0; i < n; i++) {
        Block *b = &bl[i];
        if (b->used) continue;
        if (b->open_at_eof) { fail_block(path, b, "block is never closed"); continue; }
        switch (b->kind) {
        case B_OTHER: break;
        case B_BADTAG: fail_block(path, b, "unknown block tag"); break;
        case B_OUTPUT: fail_block(path, b, "output block with no program before it"); break;
        case B_INPUT: fail_block(path, b, "input block with no program before it"); break;
        case B_REPL:
            if (no_gui && source_adopts_gui(b->text)) { skipped++; break; }
            run_repl_block(path, b);
            break;
        case B_NYA:
        case B_ERROR: {
            const Block *in = NULL, *outb = NULL;
            int j = i + 1;
            if (adjacent_kind(bl, n, j, B_INPUT) && !bl[j].open_at_eof) { in = &bl[j]; bl[j].used = 1; j++; }
            if (adjacent_kind(bl, n, j, B_OUTPUT) && !bl[j].open_at_eof) { outb = &bl[j]; bl[j].used = 1; }
            if (b->kind == B_ERROR && !outb) { fail_block(path, b, "nya-error block needs an output block after it"); break; }
            if (in && !outb) { fail_block(path, b, "input block without an output block"); break; }
            if (!outb) { run_check_block(path, b); break; }
            if (no_gui && source_adopts_gui(b->text)) { skipped++; break; }
            run_program_block(path, b, in ? in->text : "", outb->text);
            break;
        }
        }
    }
    free_blocks(bl, n);
}

static void walk_docs(const char *root, const char *rel) {
    char dir[2048];
    if (rel[0]) snprintf(dir, sizeof dir, "%s/%s", root, rel);
    else snprintf(dir, sizeof dir, "%s", root);
    StrList names = {0};
    if (!list_dir(dir, &names)) { printf("FAIL %s: cannot read the folder\n", dir); failed++; return; }
    for (int i = 0; i < names.count; i++) {
        const char *name = names.items[i];
        char child_rel[1024], child[2300];
        if (rel[0]) snprintf(child_rel, sizeof child_rel, "%s/%s", rel, name);
        else snprintf(child_rel, sizeof child_rel, "%s", name);
        snprintf(child, sizeof child, "%s/%s", root, child_rel);
        if (is_dir(child)) {
            if (strcmp(name, "superpowers") == 0) continue; /* local planning notes, never published */
            if (strcmp(child_rel, "reference/library") == 0) continue;
            if (strcmp(child_rel, "design") == 0) continue; /* local design notes, not a doc to run */
            walk_docs(root, child_rel);
        } else if (has_suffix(name, ".md")) {
            if (!rel[0] && strcmp(name, "CHECKPOINT.md") == 0) continue; /* local planning notes */
            check_file(child);
        }
    }
    list_free(&names);
}

/* Every file under dir (relative paths with /) appended to out. */
static void collect_files(const char *root, const char *rel, StrList *out) {
    char dir[2048];
    if (rel[0]) snprintf(dir, sizeof dir, "%s/%s", root, rel);
    else snprintf(dir, sizeof dir, "%s", root);
    StrList names = {0};
    if (!list_dir(dir, &names)) return;
    for (int i = 0; i < names.count; i++) {
        char child_rel[1024], child[2300];
        if (rel[0]) snprintf(child_rel, sizeof child_rel, "%s/%s", rel, names.items[i]);
        else snprintf(child_rel, sizeof child_rel, "%s", names.items[i]);
        snprintf(child, sizeof child, "%s/%s", root, child_rel);
        if (is_dir(child)) collect_files(root, child_rel, out);
        else list_push(out, child_rel);
    }
    list_free(&names);
}

/* 1 if the generated reference equals the committed one. */
static int check_reference(const char *ref_dir) {
    int fresh = 1;
    Sandbox sb;
    if (!sandbox_create(&sb)) { printf("FAIL reference: cannot create a temp folder\n"); return 0; }
    const char *args[] = { "--help-markdown", sb.work, NULL };
    char *out, *err;
    RunResult rr = run_in(&sb, args, "", &out, &err);
    if (!rr.started || rr.timed_out || rr.exit_code != 0) {
        printf("FAIL reference: --help-markdown %s\n    %.300s\n",
               !rr.started ? "could not start" : rr.timed_out ? "timed out" : "failed", err[0] ? err : out);
        fresh = 0;
    } else {
        StrList have = {0}, gen = {0};
        collect_files(ref_dir, "", &have);
        collect_files(sb.work, "", &gen);
        int a = 0, b = 0;
        while (a < have.count || b < gen.count) {
            int c = a >= have.count ? 1 : b >= gen.count ? -1 : strcmp(have.items[a], gen.items[b]);
            if (c < 0) {
                printf("FAIL reference %s: not generated any more (delete it)\n", have.items[a++]);
                fresh = 0;
            } else if (c > 0) {
                printf("FAIL reference %s: generated but not committed\n", gen.items[b++]);
                fresh = 0;
            } else {
                char pa[2300], pb[2300];
                snprintf(pa, sizeof pa, "%s/%s", ref_dir, have.items[a]);
                snprintf(pb, sizeof pb, "%s/%s", sb.work, gen.items[b]);
                char *ta = read_file(pa), *tb = read_file(pb);
                if (ta && tb) { normalize(ta); normalize(tb); }
                if (!ta || !tb || strcmp(ta, tb) != 0) {
                    printf("FAIL reference %s: differs from what --help-markdown writes\n", have.items[a]);
                    if (ta && tb) diff_hint("file", ta, tb);
                    fresh = 0;
                }
                free(ta);
                free(tb);
                a++;
                b++;
            }
        }
        list_free(&have);
        list_free(&gen);
    }
    free(out);
    free(err);
    sandbox_destroy(&sb);
    return fresh;
}

int docs_main(const char *exe, const char *docs_dir, const char *reference_dir) {
    if (!is_dir(docs_dir)) {
        fprintf(stderr, "runner: cannot read '%s'\n", docs_dir);
        return 2;
    }
    if (reference_dir && !is_dir(reference_dir)) {
        fprintf(stderr, "runner: cannot read '%s'\n", reference_dir);
        return 2;
    }
    abs_path(exe, exe_abs, sizeof exe_abs);
    const char *ng = getenv("NYA_TEST_NO_GUI");
    no_gui = ng && strcmp(ng, "1") == 0;
    walk_docs(docs_dir, "");
    printf("docs: %d passed, %d failed, %d skipped\n", passed, failed, skipped);
    int fresh = 1;
    if (reference_dir) {
        fresh = check_reference(reference_dir);
        if (fresh) printf("reference: fresh\n");
        else printf("reference: STALE (run nyathon --help-markdown docs/reference/library)\n");
    }
    return failed == 0 && fresh ? 0 : 1;
}
