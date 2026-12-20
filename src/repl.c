/* The REPL: assembles inputs from lines, runs each as its own program in the main module. */
#include "repl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "buf.h"
#include "call.h"
#include "common.h"
#include "diag.h"
#include "errors.h"
#include "gc.h"
#include "lexer.h"
#include "modules.h"
#include "object.h"
#include "parser.h"
#include "platform.h"
#include "resolver.h"
#include "vm.h"

/* One kept input: its text, AST arena and `<input N>` name (functions, defers and error snapshots
 * point into all three, so they live until the session ends). */
typedef struct {
    char *src;
    size_t len;
    Arena *arena;
    char *name;
} ReplInput;

static struct {
    ReplInput *items;
    int count, cap;
    int ninputs; /* inputs that reached the run step */
    bool main_ready;
} S;

static char *dup_n(const char *s, size_t n) {
    char *p = malloc(size_add(n, 1));
    if (!p) buf_oom();
    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

/* Must run before interp_free of the Interp that evaluated these ASTs (cached string objects). */
void repl_session_end(void) {
    for (int i = 0; i < S.count; i++) {
        free(S.items[i].src);
        free(S.items[i].name);
        if (S.items[i].arena) arena_free(S.items[i].arena);
    }
    free(S.items);
    memset(&S, 0, sizeof S);
}

/* First input of a session: the main module is `main`, awake, displayed as `<repl>` (never
 * changed again; per-input names live in the session storage). */
static void main_setup(Interp *I) {
    interp_ensure_init(I);
    ObjModule *m = interp_main_module(I);
    free(m->display);
    m->display = dup_n("<repl>", 6);
    m->is_main = true;
    S.main_ready = true;
}

static void keep(char *src, size_t len, Arena *arena, char *name) {
    if (S.count == S.cap) {
        S.cap = S.cap ? S.cap * 2 : 16;
        S.items = realloc(S.items, size_mul((size_t)S.cap, sizeof(ReplInput)));
        if (!S.items) buf_oom();
    }
    S.items[S.count++] = (ReplInput){src, len, arena, name};
}

/* The shared tail of a failed unit: exit request, Ctrl+C, or an uncaught error. */
static ReplStatus finish_failure(Interp *I, int *exit_code) {
    if (I->has_error && I->error_kind == ERR_EXIT) {
        *exit_code = I->exit_code;
        return REPL_EXIT;
    }
    if (I->has_error && I->error_kind == ERR_INTERRUPT) { /* Ctrl+C: not an error, nothing but this line */
        fputs("Interrupted.\n", stderr);
        fflush(stderr);
        interp_reset_top(I);
        return REPL_INTERRUPTED;
    }
    nya_print_uncaught(I, stderr);
    fflush(stderr);
    interp_reset_top(I);
    return REPL_FAILED;
}

/* Runs one unit: a typed input (`file` false) or a `:load` file (name = the path as typed). `src` and
 * `name` are malloc'd and owned from here on (freed on a static error, else kept for the session). */
static ReplStatus run_unit(Interp *I, char *src, size_t tlen, char *name, bool file, int *exit_code) {

    /* Static phases first: a failed input never runs and does not use up an input number. */
    TokenList toks;
    Diag err;
    Arena *arena = NULL;
    Node *prog = NULL;
    bool static_ok = lex_source(src, tlen, name, &toks, &err);
    err.stage = DIAG_LEX;
    if (static_ok) {
        arena = arena_new();
        prog = parse_program_ex(&toks, src, tlen, name, arena, &err, file);
        tokens_free(&toks);
        err.stage = DIAG_PARSE;
        ObjModule *mm = interp_main_module(I);
        int nk = 0;
        const char **known = malloc(size_mul((size_t)mm->globals.count + 1, sizeof(char *)));
        if (!known) buf_oom();
        for (int i = 0; i < mm->globals.count; i++) /* names earlier inputs made are plain globals here */
            if (!mm->globals.entries[i].deleted && IS_STR(mm->globals.entries[i].key))
                known[nk++] = AS_STR(mm->globals.entries[i].key)->chars;
        static_ok = prog && resolve_program_known(prog, name, &err, arena, known, nk);
        if (prog) err.stage = DIAG_RESOLVE;
        free(known);
    }
    if (!static_ok) {
        fflush(stdout);
        diag_print(&err, src, tlen, stderr, I->error_format);
        fflush(stderr);
        if (arena) arena_free(arena);
        free(src);
        free(name);
        return REPL_FAILED;
    }
    if (!file) S.ninputs++;
    keep(src, tlen, arena, name);

    ObjModule *m = interp_main_module(I);
    char *abs = NULL;
    if (file) { /* adopt searches this file's folder while it runs; m->display and m->path never change */
        abs = plat_abs_path(name);
        I->load_real = abs ? abs : name;
        I->load_shown = name;
    }
    m->code = src;
    m->code_len = tlen;
    m->program = prog;
    I->program = prog;
    I->module = m;
    I->main_file = name; /* the traceback's top-level line names this input */
    I->cur_file = name;
    I->cur_src = src;
    I->cur_src_len = tlen;
    module_main_begin(I, m);

    bool ok;
    Value ret = V_VOID;
    const char *label = NULL;
    NodeList *stmts = &prog->as.block.stmts;
    if (!file && stmts->count == 1 && stmts->items[0]->kind == N_EXPR_STMT) {
        Node *st = stmts->items[0];
        Value v;
        I->cur_node = st;
        ok = eval_expr(I, st->as.ret.value, &v);
        if (ok && !IS_VOID(v)) {
            ROOT(I, v);
            Buf b;
            buf_init(&b);
            ok = value_repr(I, v, &b);
            if (ok) {
                buf_append(&b, "\n", 1);
                interp_write(I, b.data, b.len);
            }
            buf_free(&b);
            UNROOT(I, 1);
        }
    } else {
        ok = (vm_enabled(I) ? vm_run_module(I, prog, &ret) : exec_stmt(I, prog, &ret, &label)) != EXEC_ERROR;
    }
    if (I->ndefers > 0) ok = defers_run(I, 0, !ok) && ok; /* this input's top-level defers */
    module_main_end(I, m);
    I->load_real = NULL;
    I->load_shown = NULL;
    free(abs);
    m->state = MOD_READY;
    fflush(stdout);
    if (ok) return REPL_OK;
    return finish_failure(I, exit_code);
}

ReplStatus repl_eval(Interp *I, const char *text, size_t tlen, int *exit_code) {
    if (!S.main_ready) main_setup(I);
    char namebuf[48];
    snprintf(namebuf, sizeof namebuf, "<input %d>", S.ninputs + 1);
    return run_unit(I, dup_n(text, tlen), tlen, dup_n(namebuf, strlen(namebuf)), false, exit_code);
}

/* ---- commands ---- */

static const char *COMMANDS[] = {"help", "vars", "load", "clear", "quit"};

static void cmd_help(void) {
    fputs("Commands:\n"
          "  :help          show this list\n"
          "  :vars          list your variables\n"
          "  :load FILE     run a .nya file here, keeping its names\n"
          "  :clear         forget all your variables\n"
          "  :quit          leave (or Ctrl+Z then Enter on Windows, Ctrl+D on Linux)\n"
          "Type help() to learn about Nyathon, or help(something) to learn about one thing.\n",
          stdout);
}

static int name_cmp(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

/* `repr` cut to its first 60 code points, plus `...` when longer. */
static void append_cut(Buf *out, const char *s, size_t n) {
    size_t i = 0;
    int cps = 0;
    while (i < n && cps < 60) {
        i++;
        while (i < n && ((unsigned char)s[i] & 0xC0) == 0x80) i++;
        cps++;
    }
    buf_append(out, s, i);
    if (i < n) buf_append(out, "...", 3);
}

static ReplStatus cmd_vars(Interp *I, int *exit_code) {
    if (!S.main_ready) main_setup(I);
    ObjModule *m = interp_main_module(I);
    Table *g = &m->globals;
    int cap = g->count > 0 ? g->count : 1;
    char **names = malloc(size_mul((size_t)cap, sizeof(char *)));
    if (!names) buf_oom();
    int n = 0;
    for (int i = 0; i < g->count; i++) {
        if (g->entries[i].deleted || !IS_STR(g->entries[i].key)) continue;
        ObjStr *k = AS_STR(g->entries[i].key);
        if (IS_UNDEF(g->entries[i].value)) continue; /* declared later, not bound yet */
        names[n++] = dup_n(k->chars, k->len);
    }
    if (n == 0) {
        puts("(no variables yet)");
        free(names);
        return REPL_OK;
    }
    qsort(names, (size_t)n, sizeof(char *), name_cmp);
    for (int i = 0; i < n; i++) {
        size_t nl = strlen(names[i]);
        Value *slot = table_get_str(g, names[i], nl, str_hash_bytes(names[i], nl));
        Buf line;
        buf_init(&line);
        if (slot && !IS_UNDEF(*slot)) {
            Value v = *slot;
            ROOT(I, v);
            const char *tn = value_type_name(v);
            if (IS_MODULE(v)) {
                buf_append(&line, names[i], nl);
                buf_append(&line, "  (module)", 10);
            } else {
                Buf r;
                buf_init(&r);
                if (!value_repr(I, v, &r)) {
                    UNROOT(I, 1);
                    buf_free(&r);
                    buf_free(&line);
                    fflush(stdout);
                    ReplStatus st = finish_failure(I, exit_code);
                    for (int j = 0; j < n; j++) free(names[j]);
                    free(names);
                    return st;
                }
                buf_append(&line, names[i], nl);
                buf_append(&line, " = ", 3);
                append_cut(&line, r.data, r.len);
                buf_append(&line, "  (", 3);
                buf_append(&line, tn, strlen(tn));
                buf_append(&line, ")", 1);
                buf_free(&r);
            }
            UNROOT(I, 1);
            buf_append(&line, "\n", 1);
            fwrite(line.data, 1, line.len, stdout);
        }
        buf_free(&line);
    }
    for (int i = 0; i < n; i++) free(names[i]);
    free(names);
    return REPL_OK;
}

static void cmd_clear(Interp *I) {
    if (!S.main_ready) main_setup(I);
    ObjModule *m = interp_main_module(I);
    table_free(I, &m->globals);
    table_free(I, &m->global_fixed);
    table_free(I, &m->global_types);
    m->nfixed = m->ntyped = 0;
    puts("Cleared."); /* modules stay cached in I->modules; kept arenas are not freed */
}

static ReplStatus cmd_load(Interp *I, const char *path, int *exit_code) {
    if (!path[0]) {
        fputs("HISS! :load needs a file, like :load game.nya\n", stderr);
        return REPL_FAILED;
    }
    size_t len = 0;
    char *buf = plat_read_file(path, &len);
    if (!buf) {
        fprintf(stderr, "HISS! Can't open file '%s'.\n", path);
        return REPL_FAILED;
    }
    const char *text = buf;
    if (len >= 3 && memcmp(text, "\xEF\xBB\xBF", 3) == 0) {
        text += 3;
        len -= 3;
    }
    char *src = dup_n(text, len);
    free(buf);
    if (!S.main_ready) main_setup(I);
    return run_unit(I, src, len, dup_n(path, strlen(path)), true, exit_code);
}

/* One `:` line at the prompt. Returns true when the session should end. */
static bool repl_command(Interp *I, const char *line, int *exit_code) {
    while (*line == ' ' || *line == '\t') line++;
    const char *w = line + 1; /* after the colon */
    size_t wl = 0;
    while (w[wl] && w[wl] != ' ' && w[wl] != '\t') wl++;
    const char *arg = w + wl;
    while (*arg == ' ' || *arg == '\t') arg++;
    size_t al = strlen(arg);
    while (al > 0 && (arg[al - 1] == ' ' || arg[al - 1] == '\t')) al--;
    char *argc = dup_n(arg, al);
    char word[32];
    snprintf(word, sizeof word, "%.*s", (int)(wl < 31 ? wl : 31), w);
    bool leave = false;
    if (strcmp(word, "help") == 0 && wl == 4) cmd_help();
    else if (strcmp(word, "vars") == 0 && wl == 4) {
        if (cmd_vars(I, exit_code) == REPL_EXIT) leave = true;
    }
    else if (strcmp(word, "clear") == 0 && wl == 5) cmd_clear(I);
    else if (strcmp(word, "quit") == 0 && wl == 4) {
        *exit_code = 0;
        leave = true;
    } else if (strcmp(word, "load") == 0 && wl == 4) {
        if (cmd_load(I, argc, exit_code) == REPL_EXIT) leave = true;
    } else {
        char *full = dup_n(w, wl);
        const char *sug = wl < 32 ? closest_name(word, COMMANDS, 5) : NULL;
        if (sug) fprintf(stderr, "Unknown command ':%s'. Did you mean ':%s'? Try :help.\n", full, sug);
        else fprintf(stderr, "Unknown command ':%s'. Try :help.\n", full);
        free(full);
        fflush(stderr);
    }
    free(argc);
    fflush(stdout);
    return leave;
}

static bool blank_line(const char *s, size_t n) {
    for (size_t i = 0; i < n; i++)
        if (s[i] != ' ' && s[i] != '\t' && s[i] != '\r') return false;
    return true;
}

static void banner(void) {
    printf(" /\\_/\\\n( o.o )  Nyathon %s\n > ^ <\n"
           "Ready to purr.   (:help for help, :quit to leave)\n", NYA_VERSION);
}

int repl_main(Interp *I, bool interactive) {
    Buf pending;
    buf_init(&pending);
    bool block_open = false;
    bool first_line = true;
    int rc = 0;
    plat_interrupt_install(); /* Ctrl+C: only here, so file runs keep the default */
    if (interactive) {
        banner();
        fflush(stdout);
    }
    for (;;) {
        const char *prompt = pending.len ? "... " : "nya> ";
        size_t n = 0;
        bool eof = false;
        bool interrupted = false;
        char *line;
#if NYA_POSIX
        if (interactive) { /* the line editor prints the prompt itself */
            line = plat_edit_line(prompt, &n, &eof, &interrupted);
        } else {
            line = plat_read_line_ex(&n, &eof, &interrupted);
        }
#else
        if (interactive) {
            fputs(prompt, stdout);
            fflush(stdout);
        }
        line = plat_read_line_ex(&n, &eof, &interrupted);
#endif
        if (interrupted) { /* Ctrl+C at the prompt: forget the half-typed input, start over */
            pending.len = 0;
            block_open = false;
            if (interactive) fputc('\n', stdout);
            continue;
        }
        g_nya_interrupt = 0; /* a Ctrl+C that landed while idle is not for the next input */
        if (!line) { /* end of input: run what is pending, then leave */
            if (interactive) fputc('\n', stdout);
            if (pending.len > 0) {
                int code = 0;
                if (repl_eval(I, pending.data, pending.len, &code) == REPL_EXIT) rc = code;
            }
            break;
        }
        if (first_line && !interactive && n >= 3 && memcmp(line, "\xEF\xBB\xBF", 3) == 0) {
            memmove(line, line + 3, n - 3 + 1); /* piped input may start with a UTF-8 BOM */
            n -= 3;
        }
        first_line = false;
        while (n > 0 && line[n - 1] == '\r') n--;
        bool blank = blank_line(line, n);
        if (pending.len == 0 && blank) { /* blank lines at the prompt are ignored */
            free(line);
            continue;
        }
        if (pending.len == 0) {
            const char *p = line;
            while (*p == ' ' || *p == '\t') p++;
            if (*p == ':') { /* a command: only on a fresh prompt, never in a continuation */
                int code = 0;
#if NYA_POSIX
                if (interactive) plat_history_add(p, n - (size_t)(p - line));
#endif
                bool leave = repl_command(I, p, &code);
                free(line);
                if (leave) {
                    rc = code;
                    break;
                }
                continue;
            }
        }
        buf_append(&pending, line, n);
        buf_append(&pending, "\n", 1);
        free(line);
        LexInput li = lex_input_check(pending.data, pending.len);
        if (li.last_line_colon || li.needs_block) block_open = true;
        if (li.incomplete) continue;
        if (block_open && !blank) continue;
#if NYA_POSIX
        if (interactive) plat_history_add(pending.data, pending.len); /* one entry per whole input */
#endif
        int code = 0;
        ReplStatus st = repl_eval(I, pending.data, pending.len, &code);
        pending.len = 0;
        block_open = false;
        if (st == REPL_EXIT) {
            rc = code;
            break;
        }
    }
    buf_free(&pending);
    plat_interrupt_remove();
    repl_session_end();
    return rc;
}
