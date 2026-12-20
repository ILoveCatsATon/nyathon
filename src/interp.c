/* Interpreter lifetime and the top-level driver (lex, parse, resolve, run). */
#include "interp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "builtins.h"
#include "call.h"
#include "diag.h"
#include "errors.h"
#include "gc.h"
#include "lexer.h"
#include "modules.h"
#include "object.h"
#include "platform.h"
#include "parser.h"
#include "resolver.h"
#include "types.h"
#include "vm.h"


void interp_init(Interp *I) {
    memset(I, 0, sizeof *I);
    I->use_vm = true;
    I->vm_call_scale = 1;
    I->next_gc = GC_MIN_THRESHOLD;
    I->error = V_VOID;
    I->handling = V_VOID;
    I->handling_pk = NULL;
    I->max_depth = 3000;
    table_init(&I->modules);
    table_init(&I->native_clans);
    table_init(&I->builtins);
    table_init(&I->interned);
}

void interp_free(Interp *I) {
    gc_free_all(I);
    vm_free(I);
    nya_free_traceback(I);
    free(I->roots);
    free(I->gray);
    free(I->frames);
    free(I->defers);
    I->roots = NULL;
    I->gray = NULL;
    I->frames = NULL;
    I->defers = NULL;
    I->nroots = I->roots_cap = 0;
    I->nframes = I->frames_cap = 0;
    I->ndefers = I->defers_cap = 0;
    I->gray_cap = I->ngray = 0;
}

void interp_ensure_init(Interp *I) {
    if (I->type_clans[TY_INT]) return;
    types_init(I);
    builtins_init(I);
}

/* Name, path and display of the main module from the file it runs: stem without directory
 * and extension, absolute path ("" for a -c snippet). */
static void main_module_describe(Interp *I, ObjModule *m, const char *file) {
    const char *base = file;
    for (const char *c = file; *c; c++)
        if (*c == '/' || *c == '\\') base = c + 1;
    size_t n = strlen(base);
    bool snippet = strcmp(file, "<string>") == 0;
    if (!snippet) {
        const char *dot = strrchr(base, '.');
        if (dot && dot > base) n = (size_t)(dot - base);
    }
    m->name = str_intern(I, base, n);
    char *abs = snippet ? NULL : plat_abs_path(file);
    m->path = str_intern(I, abs ? abs : (snippet ? "" : file), abs ? strlen(abs) : (snippet ? 0 : strlen(file)));
    free(abs);
    free(m->display);
    m->display = malloc(strlen(file) + 1);
    free(m->frame_name);
    m->frame_name = malloc(m->name->len + 11);
    if (!m->display || !m->frame_name) buf_oom();
    strcpy(m->display, file);
    snprintf(m->frame_name, m->name->len + 11, "<module %s>", m->name->chars);
}

/* After the first error of a run: count the rest the way --check would and say so. */
static void more_problems_hint(const char *file, const char *src, size_t len) {
    TokenList toks;
    Diag err;
    if (!lex_source(src, len, file, &toks, &err)) return; /* a lexer error is one error */
    Arena *arena = arena_new();
    DiagList list;
    diaglist_init(&list);
    Node *prog = parse_program_all(&toks, src, len, file, arena, &list);
    tokens_free(&toks);
    if (list.count == 0 && prog) resolve_program_all(prog, file, arena, &list);
    int n = list.count - 1 + list.dropped;
    if (n >= 1) {
        const char *what = n == 1 ? "problem" : "problems";
        if (strcmp(file, "<string>") == 0)
            fprintf(stderr, "  (and %d more %s: nyathon --check shows them all)\n", n, what);
        else
            fprintf(stderr, "  (and %d more %s: nyathon --check %s shows them all)\n", n, what, file);
    }
    diaglist_free(&list);
    arena_free(arena);
}

int interp_run_source(Interp *I, const char *file, const char *src, size_t len) {
    I->main_file = file;

    TokenList toks;
    Diag err;
    if (!lex_source(src, len, file, &toks, &err)) {
        err.stage = DIAG_LEX;
        diag_print(&err, src, len, stderr, I->error_format);
        return 2;
    }
    Arena *arena = arena_new();
    Node *prog = parse_program(&toks, src, len, file, arena, &err);
    tokens_free(&toks);
    if (!prog || !resolve_program(prog, file, &err, arena)) {
        if (prog) err.stage = DIAG_RESOLVE; else err.stage = DIAG_PARSE;
        diag_print(&err, src, len, stderr, I->error_format);
        arena_free(arena);
        if (I->error_format == ERRFMT_HUMAN) more_problems_hint(file, src, len);
        return 2;
    }

    interp_ensure_init(I);
    ObjModule *m = interp_main_module(I); /* reused when a test put natives into it */
    main_module_describe(I, m, file);
    m->is_main = !I->test_mode; /* --test: the file is not the program */
    m->code = src;
    m->code_len = len;
    I->main_file = m->display;
    I->cur_file = m->display;
    I->cur_src = src;
    I->cur_src_len = len;
    I->module = m;
    m->program = prog;
    I->program = prog;
    module_main_begin(I, m); /* entry 0 of the import stack, cached by its path */
    int code = 0;
    Value ret = V_VOID;
    const char *label = NULL;
    bool ran_ok = (vm_enabled(I) ? vm_run_module(I, prog, &ret)
                                 : exec_stmt(I, prog, &ret, &label)) != EXEC_ERROR;
    if (I->ndefers > 0) ran_ok = defers_run(I, 0, !ran_ok) && ran_ok; /* top-level defers */
    if (!ran_ok) code = (I->has_error && I->error_kind == ERR_EXIT) ? I->exit_code : 1;
    module_main_end(I, m);
    m->state = MOD_READY;
    fflush(stdout);
    if (!ran_ok && !(I->has_error && I->error_kind == ERR_EXIT)) {
        nya_print_uncaught(I, stderr);
        fflush(stderr);
    }
    if (I->test_mode && !m->arena) {
        /* --test runs the registered tests AFTER the top level: their function objects point into
         * this AST, so the module keeps the arena (module_free releases it) and cur_node points
         * at its program node, which is a valid call site for them. */
        m->arena = arena;
        m->program = prog;
        I->program = prog;
        I->cur_node = prog;
        return code;
    }
    I->program = NULL;
    m->program = NULL;
    I->cur_node = NULL; /* its arena is about to go */
    arena_free(arena);
    return code;
}

/* Back to a clean top level after an input failed (REPL): no error, no frames, no defers, no roots,
 * no env, no running generator, the main module running. Frees only error bookkeeping (parked
 * errors' tracebacks and the traceback snapshot), never a value a global can reach. */
void interp_reset_top(Interp *I) {
    nya_free_traceback(I);
    for (struct ParkedError *p = I->parked; p;) {
        struct ParkedError *next = p->next;
        nya_free_tb(p->tb, p->ntb);
        p->tb = NULL;
        p->ntb = 0;
        p->next = NULL;
        I->parked_live--;
        p = next;
    }
    I->parked = NULL;
    I->has_error = false;
    I->error = V_VOID;
    I->error_kind = 0;
    I->err_hint[0] = '\0';
    I->handling = V_VOID;
    I->handling_pk = NULL;
    I->nframes = 0;
    I->ndefers = 0;
    I->nroots = 0;
    I->nimport = 0;
    I->env = NULL;
    I->running_gen = NULL;
    I->module = I->main_module;
}

bool interp_interrupt_raise(Interp *I) {
    g_nya_interrupt = 0;
    nya_free_traceback(I);
    I->err_hint[0] = '\0';
    I->has_error = true;
    I->error = V_VOID;
    I->error_kind = ERR_INTERRUPT;
    return false;
}

void interp_write(Interp *I, const char *s, size_t n) {
    if (I->capture) buf_append(I->capture, s, n);
    else fwrite(s, 1, n, stdout);
}
