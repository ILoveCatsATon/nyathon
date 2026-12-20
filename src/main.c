/* Nyathon command line entry point. */
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#if NYA_WINDOWS
#include <fcntl.h>
#include <io.h>
#endif
#include "buf.h"
#include "common.h"
#include "diag.h"
#include "errors.h"
#include "interp.h"
#include "lexer.h"
#include "modules.h"
#include "object.h"
#include "parser.h"
#include "platform.h"
#include "help.h"
#include "repl.h"
#include "resolver.h"

static const char *const HELP_TEXT =
    "Usage: nyathon [options] [file.nya] [args...]\n"
    "\n"
    "  nyathon                       start the interactive prompt (REPL)\n"
    "  nyathon program.nya [args...] run a program (args become os.args)\n"
    "  nyathon --version | --help\n"
    "  nyathon --pause-on-exit prog.nya  wait for Enter at the end if the window would close\n"
    "  nyathon --debug program.nya   GC stats and run time on stderr\n"
    "  nyathon --tokens program.nya  dump tokens\n"
    "  nyathon --ast program.nya     dump AST\n"
    "  nyathon --check program.nya   syntax + static checks, no run (lists every problem)\n"
    "  nyathon --check - [--stdin-name NAME]  check code read from stdin\n"
    "  nyathon --test file_or_dir    run `testing` tests\n"
    "  nyathon -c \"purr(1 + 2)\"      run a snippet\n"
    "  dev flags: --gc-stress  --max-depth N  --tree  --error-format=machine|json  --help-json  --repl-check FILE  --help-markdown DIR\n";

typedef struct {
    const char *file;
    const char *src;
    size_t len;
    bool gc_stress;
    bool debug;
    int machine; /* ErrFormat */
    int script_argc;
    char **script_argv;
    int max_depth;
    bool repl;        /* no file: run the interactive prompt */
    bool interactive; /* repl: stdin is a console */
    bool help_examples; /* --help-examples: run the help text examples, no program */
    bool repl_check;    /* --repl-check FILE: file = display name, src/len = the normalised text */
    bool use_vm;        /* false: --tree */
} RunJob;

/* Runs on the big-stack thread: the whole interpreter lives here. */
static int run_job(void *p) {
    RunJob *job = p;
    if (job->help_examples) return help_run_examples_ex(stdout, job->gc_stress, job->use_vm) ? 1 : 0;
    if (job->repl_check) {
        int total = 0;
        int failed = help_check_repl_text(stdout, job->file, job->src, job->gc_stress, job->use_vm, &total);
        printf("%d examples, %d failed\n", total, failed);
        fflush(stdout);
        return failed ? 1 : 0;
    }
    Interp I;
    interp_init(&I);
    I.gc_stress = job->gc_stress;
    I.use_vm = job->use_vm;
    I.debug = job->debug;
    I.error_format = job->machine;
    I.max_depth = job->max_depth;
    char stack_marker;
    I.stack_base = PLAT_STACK_HERE(stack_marker); /* leave 8 MB of the 64 MB stack as margin */
    I.stack_limit = (size_t)56 * 1024 * 1024;
    I.script_argc = job->script_argc;
    I.script_argv = job->script_argv;
    double t0 = plat_monotonic();
    int code = job->repl ? repl_main(&I, job->interactive)
                         : interp_run_source(&I, job->file, job->src, job->len);
    double ms = (plat_monotonic() - t0) * 1000.0;
    interp_free(&I);
    if (job->debug) {
        fprintf(stderr, "[gc] allocs=%zu frees=%zu live=%zu collections=%zu\n", I.total_allocs,
                I.total_frees, I.total_allocs - I.total_frees, I.collections);
        fprintf(stderr, "[debug] ran in %.0f ms\n", ms);
    }
    return code;
}

/* ---- nyathon --test ---- */

#define TEST_MAX_DEPTH 64 /* folder nesting; also stops link loops */

typedef struct {
    char **items;
    int count, cap;
} PathList;

static void paths_add(PathList *l, char *p) {
    if (l->count == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 16;
        l->items = realloc(l->items, size_mul((size_t)l->cap, sizeof(char *)));
        if (!l->items) buf_oom();
    }
    l->items[l->count++] = p;
}

static char *path_join(const char *dir, const char *name) {
    size_t dl = strlen(dir);
    bool sep = dl > 0 && (dir[dl - 1] == '/' || dir[dl - 1] == '\\');
    char *r = malloc(size_add(size_add(dl, strlen(name)), 2));
    if (!r) buf_oom();
    sprintf(r, "%s%s%s", dir, sep ? "" : "/", name);
    return r;
}

static bool is_test_file_name(const char *n) {
    size_t l = strlen(n);
    return l > 9 && strncmp(n, "test_", 5) == 0 && strcmp(n + l - 4, ".nya") == 0;
}

/* Every test_*.nya below `dir` (read-only: it lists folders, never writes). */
static void walk_tests(const char *dir, int depth, PathList *out) {
    char **names;
    int n;
    if (depth > TEST_MAX_DEPTH || !plat_list_dir(dir, &names, &n)) return;
    for (int i = 0; i < n; i++) {
        if (names[i][0] != '.') {
            char *p = path_join(dir, names[i]);
            int kind = plat_path_kind(p);
            if (kind == 2) walk_tests(p, depth + 1, out);
            else if (kind == 1 && is_test_file_name(names[i])) {
                paths_add(out, p);
                p = NULL;
            }
            free(p);
        }
        free(names[i]);
    }
    free(names);
}

static int path_cmp(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

typedef struct {
    PathList files;
    bool gc_stress;
    int machine;
    int max_depth;
    bool use_vm;
} TestJob;

static const char *plural(int n, const char *one, const char *many) { return n == 1 ? one : many; }

/* Runs on the big-stack thread. Each file gets a fresh Interp, freed right after it. Returns the
 * process exit code. */
static int test_job(void *p) {
    TestJob *job = p;
    int files = 0, tests = 0, passed = 0, failed = 0;
    /* The file list is relative to the folder the run started in: a test file that calls
     * filesystem.chdir must not move the next file (or its own printed path) away. */
    char *start_cwd = plat_cwd();
    for (int fi = 0; fi < job->files.count; fi++) {
        const char *file = job->files.items[fi];
        if (start_cwd) plat_chdir(start_cwd);
        files++;
        printf("== %s\n", file);
        fflush(stdout);
        size_t len;
        char *buf = plat_read_file(file, &len);
        if (!buf) {
            fprintf(stderr, "HISS! Can't open file '%s'.\n", file);
            printf("ERROR FileError: Can't open '%s'.\n", file);
            tests++;
            failed++;
            continue;
        }
        const char *src = buf;
        if (len >= 3 && memcmp(src, "\xEF\xBB\xBF", 3) == 0) { src += 3; len -= 3; }
        /* Static errors first, so they count as one failed test with their text. */
        TokenList toks;
        Diag err;
        bool static_ok = lex_source(src, len, file, &toks, &err);
        err.stage = DIAG_LEX;
        if (static_ok) {
            Arena *arena = arena_new();
            Node *prog = parse_program(&toks, src, len, file, arena, &err);
            tokens_free(&toks);
            if (prog) { static_ok = resolve_program(prog, file, &err, arena); err.stage = DIAG_RESOLVE; }
            else { static_ok = false; err.stage = DIAG_PARSE; }
            arena_free(arena);
        }
        if (!static_ok) {
            diag_print(&err, src, len, stderr, job->machine);
            printf("ERROR %s: %s\n", err.kind, err.message);
            tests++;
            failed++;
            free(buf);
            continue;
        }
        Interp I;
        interp_init(&I);
        I.gc_stress = job->gc_stress;
        I.use_vm = job->use_vm;
        I.error_format = job->machine;
        I.max_depth = job->max_depth;
        I.test_mode = true;
        char stack_marker;
        I.stack_base = PLAT_STACK_HERE(stack_marker);
        I.stack_limit = (size_t)56 * 1024 * 1024;
        char *argv1[1] = {(char *)file};
        I.script_argc = 1;
        I.script_argv = argv1;
        int rc = interp_run_source(&I, file, src, len);
        int stop = -1; /* >= 0: the whole run ends with this exit code (os.exit) */
        if (I.has_error && I.error_kind == ERR_EXIT) stop = I.exit_code;
        else if (rc != 0) {
            Buf b;
            buf_init(&b);
            if (!I.has_error || !value_str(&I, I.error, &b)) {
                b.len = 0;
                buf_appendf(&b, "Error: the file stopped with an error");
            }
            printf("ERROR %.*s\n", (int)b.len, b.data ? b.data : "");
            buf_free(&b);
            tests++;
            failed++;
        } else {
            int fp, ff;
            if (!testing_run_pending(&I, &fp, &ff)) {
                if (I.has_error && I.error_kind == ERR_EXIT) stop = I.exit_code;
                else { /* some other signal escaped: count the file as failed */
                    printf("ERROR Error: the tests stopped unexpectedly\n");
                    tests++;
                    failed++;
                }
            } else {
                tests += fp + ff;
                passed += fp;
                failed += ff;
            }
        }
        fflush(stdout);
        interp_free(&I);
        free(buf);
        if (stop >= 0) {
            free(start_cwd);
            return stop; /* no Total line: the program asked to exit */
        }
    }
    if (start_cwd) plat_chdir(start_cwd);
    free(start_cwd);
    printf("Total: %d %s, %d %s: %d passed, %d failed\n", files, plural(files, "file", "files"),
           tests, plural(tests, "test", "tests"), passed, failed);
    return failed ? 1 : 0;
}

static int run_tests_cli(const char *path, bool gc_stress, int machine, int max_depth, bool use_vm) {
    TestJob job = {{NULL, 0, 0}, gc_stress, machine, max_depth, use_vm};
    int kind = plat_path_kind(path);
    if (kind == 0) {
        fprintf(stderr, "HISS! Can't open file '%s'.\n", path);
        return 64;
    }
    if (kind == 1) {
        char *copy = malloc(strlen(path) + 1);
        if (!copy) buf_oom();
        strcpy(copy, path);
        paths_add(&job.files, copy);
    } else {
        char *norm = malloc(strlen(path) + 1);
        if (!norm) buf_oom();
        strcpy(norm, path);
        for (char *c = norm; *c; c++)
            if (*c == '\\') *c = '/';
        walk_tests(norm, 0, &job.files);
        free(norm);
        if (job.files.count > 1) /* items is NULL when nothing was found: qsort needs a real array */
            qsort(job.files.items, (size_t)job.files.count, sizeof(char *), path_cmp);
    }
    if (job.files.count == 0) {
        fprintf(stderr, "HISS! No test files (test_*.nya) found in '%s'.\n", path);
        return 64;
    }
    int rc = plat_run_big_stack(test_job, &job, (size_t)64 * 1024 * 1024);
    for (int i = 0; i < job.files.count; i++) free(job.files.items[i]);
    free(job.files.items);
    if (rc == PLAT_STACK_FAILED) {
        fputs("HISS! Internal error: couldn't create the interpreter thread.\n", stderr);
        return 1;
    }
    return rc;
}

static bool g_pause_on_exit = false;

/* All of stdin, in binary mode, NUL-terminated. */
static char *read_stdin_all(size_t *len) {
#if NYA_WINDOWS
    _setmode(_fileno(stdin), _O_BINARY);
#endif
    Buf b;
    buf_init(&b);
    char chunk[4096];
    size_t n;
    while ((n = fread(chunk, 1, sizeof chunk, stdin)) > 0) buf_append(&b, chunk, n);
    *len = b.len;
    char *r = malloc(b.len + 1);
    if (!r) buf_oom();
    if (b.len) memcpy(r, b.data, b.len);
    r[b.len] = 0;
    buf_free(&b);
    return r;
}

static int cli_main(int argc_in, char **argv_in) {
    plat_init_console();
    int argc;
    char **argv = plat_utf8_argv(argc_in, argv_in, &argc);
    const char *file = NULL;
    const char *snippet = NULL;
    bool dump_tokens = false, dump_ast = false, check = false, gc_stress = false, debug = false;
    bool help_examples = false, use_vm = true;
    const char *repl_check_path = NULL;
    int machine = ERRFMT_HUMAN;
    const char *test_path = NULL;
    const char *stdin_name = "<stdin>";
    int max_depth = 3000;
    char **script_argv = NULL;
    int script_argc = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--version") == 0) {
            printf("Nyathon %s\n", NYA_VERSION);
            return 0;
        }
        if (strcmp(a, "--help") == 0) {
            fputs(HELP_TEXT, stdout);
            return 0;
        }
        if (strcmp(a, "--help-json") == 0) {
            help_export_json(stdout);
            return 0;
        }
        if (strcmp(a, "--stdin-name") == 0) {
            if (i + 1 >= argc) {
                fputs("HISS! --stdin-name needs a name. Try 'nyathon --help'.\n", stderr);
                return 64;
            }
            stdin_name = argv[++i];
            continue;
        }
        if (strcmp(a, "--gc-stress") == 0) { gc_stress = true; continue; }
        if (strcmp(a, "--tree") == 0) { use_vm = false; continue; }
        if (strcmp(a, "--vm") == 0) continue; /* the default engine: kept so old scripts work */
        if (strcmp(a, "--help-examples") == 0) { help_examples = true; continue; }
        if (strcmp(a, "--repl-check") == 0) {
            if (i + 1 >= argc) {
                fputs("HISS! --repl-check needs a file. Try 'nyathon --help'.\n", stderr);
                return 64;
            }
            repl_check_path = argv[++i];
            continue;
        }
        if (strcmp(a, "--help-markdown") == 0) {
            if (i + 1 >= argc) {
                fputs("HISS! --help-markdown needs a folder. Try 'nyathon --help'.\n", stderr);
                return 64;
            }
            return help_write_markdown(argv[i + 1]);
        }
        if (strcmp(a, "--pause-on-exit") == 0) { g_pause_on_exit = true; continue; }
        if (strcmp(a, "--debug") == 0) { debug = true; continue; }
        if (strcmp(a, "--error-format=machine") == 0) { machine = ERRFMT_MACHINE; continue; }
        if (strcmp(a, "--error-format=json") == 0) { machine = ERRFMT_JSON; continue; }
        if (strcmp(a, "-c") == 0) {
            if (i + 1 >= argc) {
                fputs("HISS! -c needs some code to run. Try 'nyathon --help'.\n", stderr);
                return 64;
            }
            snippet = argv[i + 1];
            script_argv = argv + i + 1; /* args after the snippet, like after a file */
            script_argc = argc - i - 1;
            break;
        }
        if (strcmp(a, "--max-depth") == 0) {
            char *end = NULL;
            long v = i + 1 < argc ? strtol(argv[i + 1], &end, 10) : 0;
            if (i + 1 >= argc || !end || *end != 0 || argv[i + 1][0] == 0 || v < 1 || v > 1000000) {
                fputs("HISS! --max-depth needs a number from 1 to 1000000.\n", stderr);
                return 64;
            }
            max_depth = (int)v;
            i++;
            continue;
        }
        if (strcmp(a, "--test") == 0) {
            if (i + 1 >= argc) {
                fputs("HISS! '--test' needs a file or folder.\n", stderr);
                return 64;
            }
            test_path = argv[++i];
            continue;
        }
        if (strcmp(a, "--tokens") == 0) { dump_tokens = true; continue; }
        if (strcmp(a, "--ast") == 0) { dump_ast = true; continue; }
        if (strcmp(a, "--check") == 0) { check = true; continue; }
        if (a[0] == '-' && a[1] != '\0') {
            fprintf(stderr, "HISS! Unknown option '%s'. Try 'nyathon --help'.\n", a);
            return 64;
        }
        if (check && strcmp(a, "-") == 0) { file = a; continue; } /* --check -: more options may follow */
        file = a; /* everything after the script path is a script argument */
        script_argv = argv + i;
        script_argc = argc - i;
        break;
    }
    /* The dev flags win over everything else on the line, like --help-markdown (which returns as soon as it is
       parsed): first --help-examples, then --repl-check, only then --test and a file. */
    if (help_examples) { /* dev flag: check every example in the help texts (runs on the big stack) */
        RunJob job = {NULL, NULL, 0, gc_stress, false, false, 0, NULL, max_depth, false, false, true, false, use_vm};
        int rc = plat_run_big_stack(run_job, &job, (size_t)64 * 1024 * 1024);
        if (rc == PLAT_STACK_FAILED) {
            fputs("HISS! Internal error: couldn't create the interpreter thread.\n", stderr);
            return 1;
        }
        return rc;
    }
    if (repl_check_path) { /* dev flag: check the `nya> ` examples of a text file (runs on the big stack) */
        size_t rlen;
        char *rbuf = plat_read_file(repl_check_path, &rlen);
        if (!rbuf) {
            fprintf(stderr, "HISS! Can't open file '%s'.\n", repl_check_path);
            return 2;
        }
        char *rsrc = rbuf;
        if (rlen >= 3 && memcmp(rsrc, "\xEF\xBB\xBF", 3) == 0) { rsrc += 3; rlen -= 3; }
        size_t w = 0; /* CRLF -> LF, in place */
        for (size_t r = 0; r < rlen; r++)
            if (!(rsrc[r] == '\r' && r + 1 < rlen && rsrc[r + 1] == '\n')) rsrc[w++] = rsrc[r];
        rsrc[w] = 0;
        RunJob job = {repl_check_path, rsrc, w, gc_stress, false, false, 0, NULL, max_depth, false, false, false, true, use_vm};
        int rc = plat_run_big_stack(run_job, &job, (size_t)64 * 1024 * 1024);
        free(rbuf);
        if (rc == PLAT_STACK_FAILED) {
            fputs("HISS! Internal error: couldn't create the interpreter thread.\n", stderr);
            return 1;
        }
        return rc;
    }
    if (test_path && (file || snippet)) { /* --test takes exactly one path */
        fprintf(stderr, "HISS! '--test' takes one file or folder, but got another argument '%s'.\n",
                file ? file : "-c");
        return 64;
    }
    if (test_path) return run_tests_cli(test_path, gc_stress, machine, max_depth, use_vm);
    if (!file && !snippet) {
        if (dump_tokens || dump_ast || check) {
            fprintf(stderr, "HISS! %s needs a file. Try 'nyathon --help'.\n",
                    check ? "--check" : dump_ast ? "--ast" : "--tokens");
            return 64;
        }
        RunJob job = {NULL, NULL, 0, gc_stress, debug, machine, 0, NULL, max_depth, true,
                      plat_stdin_interactive(), false, false, use_vm};
        int rc = plat_run_big_stack(run_job, &job, (size_t)64 * 1024 * 1024);
        if (rc == PLAT_STACK_FAILED) {
            fputs("HISS! Internal error: couldn't create the interpreter thread.\n", stderr);
            return 1;
        }
        return rc;
    }
    char *buf = NULL;
    size_t len;
    const char *src;
    if (snippet) {
        file = "<string>";
        src = snippet;
        len = strlen(snippet);
    } else if (check && !dump_tokens && !dump_ast && strcmp(file, "-") == 0) {
        buf = read_stdin_all(&len); /* --check -: the source comes from stdin */
        file = stdin_name;
        src = buf;
    } else {
        buf = plat_read_file(file, &len);
        if (!buf) {
            fprintf(stderr, "HISS! Can't open file '%s'.\n", file);
            return 64;
        }
        src = buf;
    }
    if (len >= 3 && memcmp(src, "\xEF\xBB\xBF", 3) == 0) { src += 3; len -= 3; } /* BOM, once */
    if (!dump_tokens && !dump_ast && !check) {
        RunJob job = {file, src, len, gc_stress, debug, machine, script_argc, script_argv, max_depth, false, false, false, false, use_vm};
        int rc = plat_run_big_stack(run_job, &job, (size_t)64 * 1024 * 1024);
        free(buf);
        if (rc == PLAT_STACK_FAILED) {
            fputs("HISS! Internal error: couldn't create the interpreter thread.\n", stderr);
            return 1;
        }
        return rc;
    }
    TokenList toks;
    Diag err;
    int code = 0;
    if (!lex_source(src, len, file, &toks, &err)) {
        err.stage = DIAG_LEX;
        diag_print(&err, src, len, stderr, machine);
        code = 2;
    } else if (dump_tokens) {
        tokens_dump(&toks, stdout); /* --tokens only lexes */
        tokens_free(&toks);
    } else {
        Arena *arena = arena_new();
        DiagList list;
        diaglist_init(&list);
        bool collect = check && !dump_ast; /* --check lists every error */
        Node *prog = collect ? parse_program_all(&toks, src, len, file, arena, &list)
                             : parse_program(&toks, src, len, file, arena, &err);
        tokens_free(&toks);
        if (collect && list.count > 0) {
            diaglist_print(&list, src, len, stderr, machine);
            code = 2;
        } else if (!prog) {
            err.stage = DIAG_PARSE;
            diag_print(&err, src, len, stderr, machine);
            code = 2;
        } else if (dump_ast) {
            ast_dump(prog, stdout);
        } else if (collect) {
            if (!resolve_program_all(prog, file, arena, &list)) {
                diaglist_print(&list, src, len, stderr, machine);
                code = 2;
            } else {
                printf("OK: %s\n", file);
            }
        } else if (!resolve_program(prog, file, &err, arena)) {
            err.stage = DIAG_RESOLVE;
            diag_print(&err, src, len, stderr, machine);
            code = 2;
        } else if (check) {
            printf("OK: %s\n", file);
        }
        diaglist_free(&list);
        arena_free(arena);
    }
    free(buf);
    return code;
}

int main(int argc, char **argv) {
    int code = cli_main(argc, argv);
    if (g_pause_on_exit && plat_owns_console()) {
        fputs("Press Enter to close...", stdout);
        fflush(stdout);
        size_t n;
        bool eof;
        free(plat_read_line(&n, &eof));
    }
    return code;
}
