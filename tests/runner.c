/* Golden-test runner: runner <exe> <cases_dir> [filter | --shard K/N]
 * See the golden test convention in the plan; each .nya case runs twice
 * (normal, then with --gc-stress).
 *
 * --shard K/N (K from 0, N >= 1) runs only the areas that belong to shard K of N. The split is a
 * stable rule on the area folders (see shard_of_areas), so N runners started together cover every
 * case exactly once; tools/test_parallel.ps1 does that and merges the results. The areas that
 * write files (SHARD_PINNED) all go to shard 0, so no two shards ever write the same path, and
 * each shard keeps its own capture files under its own names. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include "runner_util.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <sys/wait.h>
#endif

#define TMP_PREFIX "nya_test_tmp"

/* The runner's own capture files. A plain run uses nya_test_tmp_* (swept by cleanup_tmp as before);
 * a shard uses nya_shard<K>_* instead, which no other shard's sweep can touch. */
static char TMP_OUT[64] = "nya_test_tmp_out.txt";
static char TMP_ERR[64] = "nya_test_tmp_err.txt";
static char TMP_IN[64] = "nya_test_tmp_in.txt";
static int sharded = 0, shard_k = 0, shard_n = 1;

/* Areas whose cases write files (nya_test_tmp* in the repo folder, or in the system temp folder).
 * They stay together in shard 0, and only shard 0 sweeps nya_test_tmp*.
 * RULE: a golden case that writes files (repo folder or temp folder) must live in one of these areas;
 * if you add such a case elsewhere, add its area here first, or parallel shards can collide. */
static const char *const SHARD_PINNED[] = {"files", "lib_fs", "lib_json", NULL};

static int is_pinned(const char *area) {
    for (int i = 0; SHARD_PINNED[i]; i++)
        if (strcmp(area, SHARD_PINNED[i]) == 0) return 1;
    return 0;
}

static int count_cases(const char *dir, const char *area) {
    char area_dir[1024];
    snprintf(area_dir, sizeof area_dir, "%s/%s", dir, area);
    StrList files = {0};
    int n = 0;
    if (list_dir(area_dir, &files))
        for (int i = 0; i < files.count; i++)
            if (has_suffix(files.items[i], ".nya")) n++;
    list_free(&files);
    return n;
}

/* Fills owner[a] with the shard of areas->items[a]: the pinned areas go to shard 0; the others,
 * biggest first (ties keep the sorted name order), each to the shard with the fewest cases so far. */
static void shard_of_areas(const char *dir, const StrList *areas, int n, int *owner) {
    int *cnt = calloc((size_t)(areas->count ? areas->count : 1), sizeof *cnt);
    long *load = calloc((size_t)n, sizeof *load);
    if (!cnt || !load) { fprintf(stderr, "runner: out of memory\n"); exit(2); }
    for (int a = 0; a < areas->count; a++) {
        cnt[a] = count_cases(dir, areas->items[a]);
        owner[a] = -1;
        if (is_pinned(areas->items[a])) { owner[a] = 0; load[0] += cnt[a]; }
    }
    for (;;) {
        int best = -1;
        for (int a = 0; a < areas->count; a++)
            if (owner[a] < 0 && (best < 0 || cnt[a] > cnt[best])) best = a;
        if (best < 0) break;
        int k = 0;
        for (int i = 1; i < n; i++) if (load[i] < load[k]) k = i;
        owner[best] = k;
        load[k] += cnt[best];
    }
    free(cnt);
    free(load);
}

#define quiet runner_quiet /* suppress detail output for pending cases */
#define say(...) do { if (!quiet) printf(__VA_ARGS__); } while (0)

#ifdef _WIN32
/* Removes every nya_test_tmp* entry of the working folder, folders recursively (wide API, so
 * non-ASCII names go too). */
static void cleanup_tmp(void) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(L"nya_test_tmp*", &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (wcsncmp(fd.cFileName, L"nya_test_tmp", 12) != 0) continue; /* a short-name match */
        bool dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        bool link = (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
        if (dir && link) RemoveDirectoryW(fd.cFileName);
        else if (dir) remove_tree_w(fd.cFileName);
        else {
            SetFileAttributesW(fd.cFileName, FILE_ATTRIBUTE_NORMAL);
            DeleteFileW(fd.cFileName);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}
#else
static void cleanup_tmp(void) {
    StrList l = {0};
    if (list_dir(".", &l)) {
        for (int i = 0; i < l.count; i++)
            if (strncmp(l.items[i], TMP_PREFIX, strlen(TMP_PREFIX)) == 0) remove_tree_p(l.items[i]);
    }
    list_free(&l);
}
#endif

/* Runs one program; returns its exit code (or -1 on launch failure). */
static int run_program(const char *exe, int vm, int stress, const char *args, int add_file,
                       const char *nya_path, int has_in, const char *in_path) {
    if (!has_in) {
        FILE *f = fopen(TMP_IN, "wb");
        if (f) fclose(f);
        in_path = TMP_IN;
    }
    char cmd[4096];
    int n = snprintf(cmd, sizeof cmd, "\"%s\"%s%s%s%s%s%s%s < \"%s\" > \"%s\" 2> \"%s\"",
                     exe, vm ? "" : " --tree", stress ? " --gc-stress" : "", args[0] ? " " : "", args,
                     add_file ? " \"" : "", add_file ? nya_path : "", add_file ? "\"" : "", in_path,
                     TMP_OUT, TMP_ERR);
    if (n < 0 || (size_t)n >= sizeof cmd) return -1;
#ifdef _WIN32
    /* cmd.exe /c strips the outer quotes when a command starts with one. */
    char wrapped[4200];
    snprintf(wrapped, sizeof wrapped, "\"%s\"", cmd);
    int rc = system(wrapped);
    return rc;
#else
    int rc = system(cmd);
    if (rc == -1) return -1;
    if (WIFEXITED(rc)) return WEXITSTATUS(rc);
    return 128;
#endif
}

static int passed = 0, failed = 0, pending = 0, skipped = 0;

/* The expected NAME.ext, or NAME.ext.vm / NAME.ext.tree for the engine that ran when the case has
 * one: per-engine expectations exist only for programs that hit a recursion limit inside a
 * generator, which the two engines report differently. NULL if there is none. */
static char *read_expected(const char *base, const char *ext, int vm) {
    char path[2200];
    snprintf(path, sizeof path, "%s.%s.%s", base, ext, vm ? "vm" : "tree");
    char *s = read_file(path);
    if (s) return s;
    snprintf(path, sizeof path, "%s.%s", base, ext);
    return read_file(path);
}

/* 1 if every line of a and b is the same, or differs only where both lines carry the RecursionError text. */
static int differ_only_in_recursion(char *a, char *b) {
    normalize(a);
    normalize(b);
    for (;;) {
        char *na = strchr(a, '\n'), *nb = strchr(b, '\n');
        size_t la = na ? (size_t)(na - a) : strlen(a), lb = nb ? (size_t)(nb - b) : strlen(b);
        if (la != lb || strncmp(a, b, la) != 0) {
            char sa = a[la], sb = b[lb];
            a[la] = b[lb] = '\0';
            int ok = strstr(a, "Too much recursion") && strstr(b, "Too much recursion");
            a[la] = sa;
            b[lb] = sb;
            if (!ok) return 0;
        }
        if (!na || !nb) return !na && !nb;
        a = na + 1;
        b = nb + 1;
    }
}

/* Per-engine expected files may only pin how a recursion limit is reported (see read_expected):
 * each of out/err/code has both NAME.ext.vm and NAME.ext.tree or neither, an err variant names a
 * RecursionError, the code variants are equal, and the out/err variants differ only on lines that
 * carry the "Too much recursion" text. NULL if the case is fine (or has none), else what is wrong. */
static const char *per_engine_problem(const char *base) {
    static const char *const exts[] = {"out", "err", "code"};
    int any = 0, recursion = 0;
    const char *bad = NULL;
    for (int i = 0; i < 3 && !bad; i++) {
        char path[2200];
        snprintf(path, sizeof path, "%s.%s.vm", base, exts[i]);
        char *v = read_file(path);
        snprintf(path, sizeof path, "%s.%s.tree", base, exts[i]);
        char *t = read_file(path);
        if (v || t) any = 1;
        snprintf(path, sizeof path, "%s.%s", base, exts[i]);
        if (!v != !t) bad = "a per-engine file without its other engine's variant";
        else if (v && file_exists(path)) bad = "both a shared and per-engine expected file";
        else if (v && i == 2 && atoi(v) != atoi(t)) bad = "the per-engine exit codes differ";
        else if (v && i < 2 && !differ_only_in_recursion(v, t)) bad = "the per-engine files differ on a line that is not about recursion";
        if (v && i == 1 && (strstr(v, "RecursionError") || strstr(t, "RecursionError"))) recursion = 1;
        free(v);
        free(t);
    }
    if (!bad && any && !recursion) bad = "per-engine files, but no RecursionError in an err variant";
    return bad;
}

/* Returns 1 if the run passed. */
static int check_run(const char *name, const char *exe, int vm, int stress, const char *base,
                     const char *nya_path) {
    char path[2200];
    const char *problem = per_engine_problem(base);
    if (problem) {
        say("FAIL %s [%s%s]\n    %s\n", name, vm ? "vm" : "tree", stress ? " --gc-stress" : "", problem);
        return 0;
    }
    snprintf(path, sizeof path, "%s.args", base);
    char *args = read_file(path);
    int add_file = 1;
    char *args_text = args ? args : strdup("");
    if (!args_text) { fprintf(stderr, "runner: out of memory\n"); exit(2); }
    {
        char *nl = strchr(args_text, '\n');
        if (nl) *nl = '\0';
        rtrim(args_text);
        if (args_text[0] == '!') {
            add_file = 0;
            memmove(args_text, args_text + 1, strlen(args_text));
        }
    }

    snprintf(path, sizeof path, "%s.in", base);
    int has_in = file_exists(path);
    char in_path[2200];
    snprintf(in_path, sizeof in_path, "%s", path);

    int code = run_program(exe, vm, stress, args_text, add_file, nya_path, has_in, in_path);
    free(args_text);

    char *got_out = read_file(TMP_OUT);
    char *got_err = read_file(TMP_ERR);
    if (!got_out) got_out = strdup("");
    if (!got_err) got_err = strdup("");
    normalize(got_out);
    normalize(got_err);

    char *exp_out = read_expected(base, "out", vm);
    if (!exp_out) exp_out = strdup("");
    normalize(exp_out);

    char *code_text = read_expected(base, "code", vm);
    int exp_code = code_text ? atoi(code_text) : 0;
    free(code_text);

    char *exp_err = read_expected(base, "err", vm);

    char tag[40];
    snprintf(tag, sizeof tag, " [%s%s%s]", vm ? "vm" : "tree", stress ? " " : "", stress ? "--gc-stress" : "");

    int ok = 1;

    if (code != exp_code) {
        ok = 0;
        say("FAIL %s%s\n    exit code: expected %d, got %d\n", name, tag,
               exp_code, code);
    }
    if (strcmp(exp_out, got_out) != 0) {
        if (ok) say("FAIL %s%s\n", name, tag);
        ok = 0;
        diff_hint("stdout", exp_out, got_out);
    }
    if (exp_err) {
        normalize(exp_err);
        char *line = exp_err;
        while (*line) {
            char *nl = strchr(line, '\n');
            if (nl) *nl = '\0';
            if (line[0] != '\0' && strstr(got_err, line) == NULL) {
                if (ok) say("FAIL %s%s\n", name, tag);
                ok = 0;
                say("    stderr is missing: %s\n    stderr was: %s\n", line,
                       got_err[0] ? got_err : "(empty)");
            }
            if (!nl) break;
            line = nl + 1;
        }
    }
    if (ok) say("PASS %s%s\n", name, tag);

    free(got_out);
    free(got_err);
    free(exp_out);
    free(exp_err);
    if (!sharded || shard_k == 0) cleanup_tmp(); /* only shard 0 runs cases that leave files behind */
    return ok;
}

/* 1 if the case needs the gui module: NAME.needs holds the word "gui" (spaces, \r, \n ignored), or
 * (only when nya_path is given, i.e. NYA_TEST_NO_GUI=1) a line of its source starts with "adopt gui";
 * -1 if NAME.needs holds anything else; else 0. */
static int needs_gui(const char *base, const char *nya_path) {
    char path[2200];
    snprintf(path, sizeof path, "%s.needs", base);
    char *nd = read_file(path);
    if (nd) {
        char *w = nd;
        while (*w == ' ' || *w == '\t' || *w == '\r' || *w == '\n') w++;
        char *e = w + strlen(w);
        while (e > w && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) e--;
        *e = '\0';
        int ok = strcmp(w, "gui") == 0;
        free(nd);
        return ok ? 1 : -1;
    }
    if (!nya_path) return 0;
    char *src = read_file(nya_path);
    if (!src) return 0;
    int found = source_adopts_gui(src);
    free(src);
    return found;
}

int main(int argc, char **argv) {
    /* --engines tree|vm|both (default both) may stand anywhere after the exe; take it out of argv. */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--engines") != 0) continue;
        const char *w = i + 1 < argc ? argv[i + 1] : "";
        if (strcmp(w, "tree") == 0) runner_engines = ENGINE_TREE;
        else if (strcmp(w, "vm") == 0) runner_engines = ENGINE_VM;
        else if (strcmp(w, "both") == 0) runner_engines = ENGINE_TREE | ENGINE_VM;
        else { fprintf(stderr, "runner: --engines needs tree, vm or both\n"); return 2; }
        for (int j = i; j + 2 < argc + 1; j++) argv[j] = argv[j + 2];
        argc -= 2;
        break;
    }
    if (argc < 3) {
        fprintf(stderr, "usage: runner <exe> <cases_dir> [filter | --shard K/N] [--engines tree|vm|both]\n");
        return 2;
    }
    if (strcmp(argv[2], "--docs") == 0) {
        if (argc < 4 || argc > 5) {
            fprintf(stderr, "usage: runner <exe> --docs <docs_dir> [<reference_dir>] [--engines tree|vm|both]\n");
            return 2;
        }
        return docs_main(argv[1], argv[3], argc > 4 ? argv[4] : NULL);
    }
    const char *exe = argv[1], *dir = argv[2], *filter = argc > 3 ? argv[3] : NULL;
    if (filter && strcmp(filter, "--shard") == 0) {
        char extra;
        if (argc != 5 || sscanf(argv[4], "%d/%d%c", &shard_k, &shard_n, &extra) != 2 || shard_n < 1 ||
            shard_k < 0 || shard_k >= shard_n) {
            fprintf(stderr, "usage: runner <exe> <cases_dir> --shard K/N   (0 <= K < N)\n");
            return 2;
        }
        sharded = 1;
        filter = NULL;
        snprintf(TMP_OUT, sizeof TMP_OUT, "nya_shard%d_out.txt", shard_k);
        snprintf(TMP_ERR, sizeof TMP_ERR, "nya_shard%d_err.txt", shard_k);
        snprintf(TMP_IN, sizeof TMP_IN, "nya_shard%d_in.txt", shard_k);
    }
    const char *ng = getenv("NYA_TEST_NO_GUI");
    int no_gui = ng && strcmp(ng, "1") == 0;

    StrList areas = {0};
    if (!list_dir(dir, &areas)) {
        fprintf(stderr, "runner: cannot read '%s'\n", dir);
        return 2;
    }
    int *owner = calloc((size_t)(areas.count ? areas.count : 1), sizeof *owner);
    if (!owner) { fprintf(stderr, "runner: out of memory\n"); return 2; }
    if (sharded) shard_of_areas(dir, &areas, shard_n, owner);
    for (int a = 0; a < areas.count; a++) {
        if (sharded && owner[a] != shard_k) continue;
        char area_dir[1024];
        snprintf(area_dir, sizeof area_dir, "%s/%s", dir, areas.items[a]);
        StrList files = {0};
        if (!list_dir(area_dir, &files)) continue; /* a stray file, not an area */
        for (int i = 0; i < files.count; i++) {
            const char *fn = files.items[i];
            if (!has_suffix(fn, ".nya")) continue;
            char stem[256];
            snprintf(stem, sizeof stem, "%.*s", (int)(strlen(fn) - 4), fn);
            char name[600], base[2048], nya_path[2100];
            snprintf(name, sizeof name, "%s/%s", areas.items[a], stem);
            if (filter && strstr(name, filter) == NULL) continue;
            snprintf(base, sizeof base, "%s/%s", area_dir, stem);
            snprintf(nya_path, sizeof nya_path, "%s.nya", base);

            /* NAME.only: one word, "windows" or "posix"; other platforms skip the case. */
            char only_path[2100];
            snprintf(only_path, sizeof only_path, "%s.only", base);
            char *only = read_file(only_path);
            if (only) {
                char *w = only;
                while (*w == ' ' || *w == '\t' || *w == '\r' || *w == '\n') w++;
                char *e = w + strlen(w);
                while (e > w && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) e--;
                *e = '\0';
#ifdef _WIN32
                const char *here = "windows", *other = "posix";
#else
                const char *here = "posix", *other = "windows";
#endif
                int verdict = 0; /* 0 run, 1 skip, 2 bad */
                if (strcmp(w, other) == 0) verdict = 1;
                else if (strcmp(w, here) != 0) verdict = 2;
                if (verdict == 1) {
                    printf("SKIPPED %s (%s only)\n", name, w);
                    skipped++;
                } else if (verdict == 2) {
                    printf("BAD-ONLY %s: '%s'\n", name, w);
                    failed++;
                }
                free(only);
                if (verdict) continue;
            }

            /* Cases that need the gui module: the source adopts gui, or NAME.needs holds "gui". When
             * NYA_TEST_NO_GUI=1 (make test on a build without X11) they are skipped. */
            int needs = needs_gui(base, no_gui ? nya_path : NULL);
            if (needs < 0) {
                printf("BAD-NEEDS %s\n", name);
                failed++;
                continue;
            }
            if (needs && no_gui) {
                printf("SKIPPED %s (needs gui)\n", name);
                skipped++;
                continue;
            }

            char pend[2100];
            snprintf(pend, sizeof pend, "%s.pending", base);
            if (file_exists(pend)) {
                quiet = 1;
                int now_passes = check_run(name, exe, (runner_engines & ENGINE_TREE) == 0, 0, base, nya_path);
                quiet = 0;
                if (now_passes) {
                    printf("PENDING-NOW-PASSES %s\n", name);
                } else {
                    printf("PENDING %s\n", name);
                }
                pending++;
                continue;
            }
            for (int vm = 0; vm < 2; vm++) {
                if (!(runner_engines & (vm ? ENGINE_VM : ENGINE_TREE))) continue;
                for (int stress = 0; stress < 2; stress++) {
                    if (check_run(name, exe, vm, stress, base, nya_path)) passed++;
                    else failed++;
                }
            }
        }
        list_free(&files);
    }
    list_free(&areas);
    free(owner);
    if (sharded) {
        remove(TMP_OUT);
        remove(TMP_ERR);
        remove(TMP_IN);
    }
    if (!sharded || shard_k == 0) cleanup_tmp();
    printf("%d passed, %d failed, %d pending, %d skipped\n", passed, failed, pending, skipped);
    return failed ? 1 : 0;
}
