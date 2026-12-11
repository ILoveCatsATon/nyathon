/* Error raising: Error instances with position and traceback snapshots. */
#include "errors.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "buf.h"
#include "call.h"
#include "diag.h"
#include "gc.h"
#include "interp.h"
#include "object.h"
#include "table.h"

static const char *const KIND_NAMES[ERR_KIND_COUNT] = {
    "Error", "SyntaxError", "NameError", "TypeError", "ValueError", "IndexError",
    "KeyError", "AttributeError", "ZeroDivisionError", "OverflowError",
    "RecursionError", "ImportError", "FileError", "InsistError", "MatchError",
    "StopIteration", "JSONError", "RegexError", "StatisticsError", "CancelledError", "TimeoutError"
};

const char *error_kind_name(int kind) {
    return kind >= 0 && kind < ERR_KIND_COUNT ? KIND_NAMES[kind] : NULL;
}

void nya_free_tb(TbEntry *tb, int n) {
    for (int i = 1; i < n; i++) free((char *)tb[i].name);
    free(tb);
}

void nya_free_traceback(Interp *I) {
    nya_free_tb(I->err_tb, I->err_ntb);
    I->err_tb = NULL;
    I->err_ntb = 0;
}

static void snapshot_position(Interp *I) {
    nya_free_traceback(I);
    I->err_file = I->cur_file;
    I->err_src = I->cur_src;
    I->err_src_len = I->cur_src_len;
    I->err_line = I->cur_node ? I->cur_node->line : 0;
    I->err_col = I->cur_node ? I->cur_node->col : 0;
    I->err_span = I->cur_node ? I->cur_node->span : 1;
    int n = I->nframes + 1;
    TbEntry *tb = malloc(size_mul((size_t)n, sizeof(TbEntry)));
    if (!tb) buf_oom();
    /* Entry 0 is the top level; entry k+1 is frame k. Each context shows the
     * line it is currently on: the call site of the next frame, or the error. */
    tb[0].name = "<main>";
    tb[0].file = I->main_file ? I->main_file : I->cur_file;
    tb[0].line = I->nframes > 0 ? I->frames[0].line : I->err_line;
    for (int k = 0; k < I->nframes; k++) {
        char *nm = NULL;
        const char *fnm = I->frames[k].name ? I->frames[k].name : "";
        bool lam = fnm[0] == '<'; /* <kitten>: no "()" */
        size_t len = strlen(fnm) + 3;
        nm = malloc(len); /* "name()" kept for the life of the snapshot */
        if (!nm) buf_oom();
        snprintf(nm, len, lam ? "%s" : "%s()", fnm);
        tb[k + 1].name = nm;
        tb[k + 1].file = I->frames[k].file;
        tb[k + 1].line = k + 1 < I->nframes ? I->frames[k + 1].line : I->err_line;
    }
    I->err_tb = tb;
    I->err_ntb = n;
}

ObjInstance *error_instance_new(Interp *I, ObjClan *clan, ObjStr *msg) {
    ROOT(I, V_OBJ(msg));
    ObjInstance *inst = instance_new(I, clan);
    ROOT(I, V_OBJ(inst));
    ObjStr *k_msg = str_intern(I, "message", 7);
    ROOT(I, V_OBJ(k_msg));
    ObjStr *k_type = str_intern(I, "type", 4);
    ROOT(I, V_OBJ(k_type));
    table_set(I, &inst->fields, V_OBJ(k_msg), V_OBJ(msg));
    table_set(I, &inst->fields, V_OBJ(k_type), V_OBJ(clan->name));
    UNROOT(I, 4);
    return inst;
}

/* Native `born` of the Error clan: message = str(arg) (or ""). Every error clan, built-in or
 * user-defined, inherits it; `elder.born(msg)` from a user born calls it too. */
static bool error_born(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out) {
    if (!IS_INSTANCE(self) || !clan_is_error(I, AS_INSTANCE(self)->clan))
        return nya_raise(I, ERR_TYPE, "born() needs an Error instance to work on.");
    const char *nm = AS_INSTANCE(self)->clan->name->chars;
    if (kwargs) return nya_raise(I, ERR_TYPE, "%s() doesn't take keyword arguments.", nm);
    if (argc > 1)
        return nya_raise(I, ERR_TYPE, "%s() takes at most 1 argument but got %d.", nm, argc);
    ObjStr *msg;
    if (argc == 1) {
        Buf b;
        buf_init(&b);
        if (!value_str(I, argv[0], &b)) {
            buf_free(&b);
            return false;
        }
        msg = str_new(I, b.data ? b.data : "", b.len);
        buf_free(&b);
    } else {
        msg = str_intern(I, "", 0);
    }
    ROOT(I, V_OBJ(msg));
    ObjStr *key = str_intern(I, "message", 7);
    bool ok = table_set(I, &AS_INSTANCE(self)->fields, V_OBJ(key), V_OBJ(msg));
    UNROOT(I, 1);
    *out = V_VOID;
    return ok;
}

void error_methods_init(Interp *I) {
    ObjNative *nf = native_new(I, "born", error_born, 0, -1);
    ROOT(I, V_OBJ(nf));
    ObjStr *key = str_intern(I, "born", 4);
    table_set(I, &I->error_clans[ERR_ERROR]->methods, V_OBJ(key), V_OBJ(nf));
    UNROOT(I, 1);
}

bool clan_is_error(Interp *I, const ObjClan *clan) {
    for (; clan; clan = clan->parent)
        if (clan == I->error_clans[ERR_ERROR]) return true;
    return false;
}

static void debug_note(Interp *I, const char *cfile, int cline) {
    if (I->debug) fprintf(stderr, "[debug] error raised in %s:%d\n", cfile, cline);
}

bool nya_raise_at(Interp *I, const char *cfile, int cline, int kind, const char *fmt, ...) {
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap2);
    va_end(ap2);
    if (n < 0) n = 0;
    char *tmp = malloc(size_add((size_t)n, 1));
    if (!tmp) buf_oom();
    vsnprintf(tmp, (size_t)n + 1, fmt, ap);
    va_end(ap);

    debug_note(I, cfile, cline);
    snapshot_position(I);
    I->err_hint[0] = '\0';

    /* str_new may collect; any previous error stays valid until replaced. */
    ObjStr *msg = str_new(I, tmp, (size_t)n);
    free(tmp);
    Value result = V_OBJ(msg);
    ObjClan *clan = kind >= 0 && kind < 32 ? I->error_clans[kind] : NULL;
    if (clan) result = V_OBJ(error_instance_new(I, clan, msg));
    I->error = result;
    I->error_kind = kind;
    I->has_error = true;
    return false;
}

bool nya_throw_at(Interp *I, const char *cfile, int cline, Value err) {
    debug_note(I, cfile, cline);
    snapshot_position(I);
    I->err_hint[0] = '\0';
    int kind = ERR_ERROR;
    if (IS_INSTANCE(err)) { /* the nearest built-in error ancestor's kind */
        bool found = false;
        for (const ObjClan *c = AS_INSTANCE(err)->clan; c && !found; c = c->parent)
            for (int k = 0; k < ERR_KIND_COUNT; k++)
                if (I->error_clans[k] == c) {
                    kind = k;
                    found = true;
                    break;
                }
    }
    I->error = err;
    I->error_kind = kind;
    I->has_error = true;
    return false;
}

bool nya_rethrow(Interp *I, const ParkedError *pk) {
    nya_free_traceback(I);
    I->err_file = pk->file;
    I->err_line = pk->line;
    I->err_col = pk->col;
    I->err_span = pk->span;
    I->err_src = pk->src;
    I->err_src_len = pk->src_len;
    memcpy(I->err_hint, pk->hint, sizeof I->err_hint);
    if (pk->tb) {
        TbEntry *tb = malloc(size_mul((size_t)pk->ntb, sizeof(TbEntry)));
        if (!tb) buf_oom();
        for (int i = 0; i < pk->ntb; i++) {
            tb[i] = pk->tb[i];
            if (i > 0) {
                size_t len = strlen(pk->tb[i].name) + 1;
                char *nm = malloc(len);
                if (!nm) buf_oom();
                memcpy(nm, pk->tb[i].name, len);
                tb[i].name = nm;
            }
        }
        I->err_tb = tb;
        I->err_ntb = pk->ntb;
    }
    I->error = pk->error;
    I->error_kind = pk->kind;
    I->has_error = true;
    return false;
}

void nya_hint(Interp *I, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(I->err_hint, sizeof I->err_hint, fmt, ap);
    va_end(ap);
}

static Value *error_field(Interp *I, const char *name) {
    if (!IS_INSTANCE(I->error)) return NULL;
    size_t len = strlen(name);
    return table_get_str(&AS_INSTANCE(I->error)->fields, name, len,
                         str_hash_bytes(name, len));
}

const char *nya_error_message(Interp *I) {
    if (IS_STR(I->error)) return AS_STR(I->error)->chars;
    Value *m = error_field(I, "message");
    return m && IS_STR(*m) ? AS_STR(*m)->chars : "";
}

/* One traceback line; consecutive identical (file, line, name) frames are
 * folded into a run. */
typedef struct {
    int first, len;
} TbRun;

static bool tb_same(const TbEntry *a, const TbEntry *b) {
    return a->line == b->line && strcmp(a->name, b->name) == 0 &&
           (a->file == b->file || (a->file && b->file && strcmp(a->file, b->file) == 0));
}

static void tb_line(FILE *out, const TbEntry *e) {
    fprintf(out, "    %s:%d  in %s\n", e->file ? e->file : "?", e->line, e->name);
}

/* Runs of identical frames print 3 times then a repeat
 * note; more than 40 runs keep the first 10 and last 10. */
static void print_traceback(Interp *I, FILE *out) {
    int n = I->err_ntb;
    TbRun *runs = malloc(size_mul((size_t)n, sizeof(TbRun)));
    if (!runs) buf_oom();
    int nr = 0;
    for (int i = 0; i < n; i++) {
        if (nr > 0 && tb_same(&I->err_tb[runs[nr - 1].first], &I->err_tb[i])) runs[nr - 1].len++;
        else runs[nr++] = (TbRun){i, 1};
    }
    for (int r = 0; r < nr; r++) {
        if (nr > 40 && r == 10) {
            int skipped = 0;
            for (int k = 10; k < nr - 10; k++) skipped += runs[k].len;
            fprintf(out, "    ... %d more calls ...\n", skipped);
            r = nr - 11;
            continue;
        }
        const TbEntry *e = &I->err_tb[runs[r].first];
        int shown = runs[r].len < 3 ? runs[r].len : 3;
        for (int k = 0; k < shown; k++) tb_line(out, e);
        if (runs[r].len > 3)
            fprintf(out, "    ... (the line above repeats %d more times)\n", runs[r].len - 3);
    }
    free(runs);
}

void nya_print_uncaught(Interp *I, FILE *out) {
    if (I->has_error && (I->error_kind == ERR_INTERRUPT || I->error_kind == ERR_CANCEL))
        return; /* never printed: Ctrl+C (the REPL says Interrupted.) and the task cancel signal (ERR_CANCEL, only seen inside a task) */
    const char *kind = "Error";
    Value *t = error_field(I, "type");
    if (t && IS_STR(*t)) kind = AS_STR(*t)->chars;
    else if (error_kind_name(I->error_kind)) kind = error_kind_name(I->error_kind);
    Diag d;
    diag_set(&d, kind, I->err_file, I->err_line, I->err_col, I->err_span, "%s",
             nya_error_message(I));
    if (I->err_hint[0]) diag_hint(&d, "%s", I->err_hint);
    d.stage = DIAG_RUN;
    diag_print(&d, I->err_src, I->err_src_len, out, I->error_format);
    if (I->err_ntb > 0 && I->error_format == ERRFMT_HUMAN) {
        fputs("\n  Traceback (most recent call last):\n", out);
        print_traceback(I, out);
    }
}
