/* Built-in module `testing` and the runner behind `nyathon --test`.
 * `test()` appends `[name, fn, ran]` lists to the module global `_tests` (reachable from the
 * module cache, so rooted); `ran` is 0 = not run yet, 1 = passed (or running), 2 = failed.
 * A failing expect* raises InsistError and remembers that error instance in the module global
 * `_expect_error` (not a field, so dir() shows nothing odd), so the runner prints just its
 * message. A nested run() adds its counts to `_inner_passed` / `_inner_failed` while an outer
 * run is going (`_depth`), and the outer run adds them to its own summary. run() calls
 * every test that has not run, each inside its own error capture (park + drop); the exit and generator-close signals are
 * never swallowed. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "buf.h"
#include "call.h"
#include "collections.h"
#include "common.h"
#include "errors.h"
#include "gc.h"
#include "methods.h"
#include "modules.h"
#include "object.h"
#include "table.h"
#include "types.h"
#include "ustr.h"

#define FN(name) \
    static bool name(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out)

/* ---- the registry ---- */

static ObjModule *testing_module(Interp *I) {
    static const char key[] = "builtin:testing";
    Value *v = table_get_str(&I->modules, key, sizeof key - 1, str_hash_bytes(key, sizeof key - 1));
    return v && IS_MODULE(*v) ? AS_MODULE(*v) : NULL;
}

/* The `_tests` list (unrooted; the module roots it), or NULL when the module was never adopted. */
static ObjList *registry(Interp *I) {
    ObjModule *m = testing_module(I);
    if (!m) return NULL;
    Value *v = table_get_str(&m->globals, "_tests", 6, str_hash_bytes("_tests", 6));
    return v && IS_LIST(*v) ? AS_LIST(*v) : NULL;
}

/* The int module global `name` (a slot made at init), or NULL when the module is not loaded. */
static int64_t *counter(Interp *I, const char *name) {
    ObjModule *m = testing_module(I);
    if (!m) return NULL;
    size_t n = strlen(name);
    Value *v = table_get_str(&m->globals, name, n, str_hash_bytes(name, n));
    return v && IS_INT(*v) ? &v->as.i : NULL;
}

static ObjStr *callable_name(Interp *I, Value f) {
    if (IS_BOUND(f)) f = AS_BOUND(f)->method;
    if (IS_FUNCTION(f) && AS_FUNCTION(f)->name) return AS_FUNCTION(f)->name;
    if (IS_NATIVE(f)) return str_new(I, AS_NATIVE(f)->name, strlen(AS_NATIVE(f)->name));
    if (IS_CLAN(f)) return AS_CLAN(f)->name;
    return str_new(I, "<test>", 6);
}

FN(t_test) {
    BIND("testing.test", 1, "name_or_fn", "fn");
    bool has_fn = !IS_UNDEF(a[1]) && !IS_VOID(a[1]);
    Value name, func;
    if (IS_STR(a[0])) {
        if (!has_fn)
            return nya_raise(I, ERR_TYPE, "testing.test() needs a function to go with the name.");
        if (!arg_func(I, "testing.test", "fn", a[1])) return false;
        name = a[0];
        func = a[1];
    } else {
        if (has_fn || !(IS_FUNCTION(a[0]) || IS_NATIVE(a[0]) || IS_BOUND(a[0])))
            return nya_raise(I, ERR_TYPE,
                             "testing.test() argument 'name_or_fn' must be a str or a function, got %s.",
                             value_type_name(a[0]));
        func = a[0];
        name = V_OBJ(callable_name(I, func));
    }
    ObjList *reg = registry(I);
    if (!reg) return nya_raise(I, ERR_ERROR, "The testing module isn't loaded.");
    ROOT(I, name);
    ROOT(I, func);
    ObjList *entry = list_new(I, 3);
    entry->items[0] = name;
    entry->items[1] = func;
    entry->items[2] = V_INT(0);
    entry->count = 3;
    ROOT(I, V_OBJ(entry));
    list_push(I, reg, V_OBJ(entry));
    UNROOT(I, 3);
    *out = IS_STR(a[0]) ? V_VOID : func;
    return true;
}

/* ---- failures ---- */

/* Raises InsistError with `msg` and tags it as coming from an expect*. */
static bool expect_fail(Interp *I, const Buf *msg) {
    nya_raise(I, ERR_INSIST, "%.*s", (int)msg->len, msg->data ? msg->data : "");
    ObjModule *m = testing_module(I);
    if (m && I->has_error && IS_INSTANCE(I->error)) {
        Value *slot = table_get_str(&m->globals, "_expect_error", 13,
                                    str_hash_bytes("_expect_error", 13));
        if (slot) *slot = I->error; /* the module roots it */
    }
    return false;
}

FN(t_expect) {
    BIND("testing.expect", 1, "cond", "msg");
    if (value_truthy(a[0])) {
        *out = V_VOID;
        return true;
    }
    Buf b;
    buf_init(&b);
    buf_appendf(&b, "expect failed");
    if (!IS_UNDEF(a[1]) && !IS_VOID(a[1])) {
        buf_appendf(&b, ": ");
        if (!value_str(I, a[1], &b)) {
            buf_free(&b);
            return false;
        }
    } else buf_appendf(&b, ".");
    bool r = expect_fail(I, &b);
    buf_free(&b);
    return r;
}

/* Shared by expect_equal and expect_not_equal. */
static bool compare_pair(Interp *I, const char *fname, Value x, Value y, bool want_equal,
                         Value *out) {
    bool eq;
    if (!value_equal(I, x, y, &eq)) return false;
    if (eq == want_equal) {
        *out = V_VOID;
        return true;
    }
    Buf b;
    buf_init(&b);
    bool ok;
    if (want_equal) {
        buf_appendf(&b, "%s failed: got ", fname);
        ok = value_repr(I, x, &b);
        if (ok) {
            buf_appendf(&b, ", want ");
            ok = value_repr(I, y, &b);
        }
        if (ok) buf_appendf(&b, ".");
    } else {
        buf_appendf(&b, "%s failed: both are ", fname);
        ok = value_repr(I, x, &b);
        if (ok) buf_appendf(&b, ".");
    }
    bool r = ok ? expect_fail(I, &b) : false;
    buf_free(&b);
    return r;
}

FN(t_expect_equal) {
    BIND("testing.expect_equal", 2, "got", "want");
    return compare_pair(I, "expect_equal", a[0], a[1], true, out);
}

FN(t_expect_not_equal) {
    BIND("testing.expect_not_equal", 2, "got", "other");
    return compare_pair(I, "expect_not_equal", a[0], a[1], false, out);
}

FN(t_expect_close) {
    BIND("testing.expect_close", 2, "got", "want", "tol");
    double g, w, tol = 1e-9;
    if (!arg_num(I, "testing.expect_close", "got", a[0], &g)) return false;
    if (!arg_num(I, "testing.expect_close", "want", a[1], &w)) return false;
    if (!IS_UNDEF(a[2]) && !arg_num(I, "testing.expect_close", "tol", a[2], &tol)) return false;
    if (tol < 0) {
        Buf tb;
        buf_init(&tb);
        if (!value_repr(I, a[2], &tb)) {
            buf_free(&tb);
            return false;
        }
        nya_raise(I, ERR_VALUE, "expect_close() tol must be 0 or more, got %s.", tb.data);
        buf_free(&tb);
        return false;
    }
    double diff = fabs(g - w);
    if (g == w || diff <= tol) {
        *out = V_VOID;
        return true;
    }
    Buf b;
    buf_init(&b);
    buf_appendf(&b, "expect_close failed: ");
    bool ok = value_repr(I, a[0], &b);
    if (ok) {
        buf_appendf(&b, " and ");
        ok = value_repr(I, a[1], &b);
    }
    if (ok) {
        char d[40], t[40];
        format_float_repr(diff, d, sizeof d);
        format_float_repr(tol, t, sizeof t);
        buf_appendf(&b, " differ by %s (more than %s).", d, t);
    }
    bool r = ok ? expect_fail(I, &b) : false;
    buf_free(&b);
    return r;
}

FN(t_expect_hiss) {
    BIND("testing.expect_hiss", 2, "error_type", "fn");
    if (!IS_CLAN(a[0]))
        return nya_raise(I, ERR_TYPE,
                         "testing.expect_hiss() needs an error type, like ValueError, got %s.",
                         value_type_name(a[0]));
    if (!arg_func(I, "testing.expect_hiss", "fn", a[1])) return false;
    ROOT(I, a[0]);
    ROOT(I, a[1]);
    Value res;
    bool ok = call_value(I, a[1], 0, NULL, NULL, &res);
    if (ok) {
        Buf b;
        buf_init(&b);
        buf_appendf(&b, "expect_hiss failed: %s was not raised.", AS_CLAN(a[0])->name->chars);
        UNROOT(I, 2);
        bool r = expect_fail(I, &b);
        buf_free(&b);
        return r;
    }
    if (ERR_IS_SIGNAL(I->error_kind)) {
        UNROOT(I, 2);
        return false; /* the signals always pass through */
    }
    ParkedError pk;
    error_park(I, &pk);
    bool match = value_is_instance(AS_CLAN(a[0]), pk.error);
    if (match) {
        Value err = pk.error;
        error_drop(I, &pk);
        UNROOT(I, 2);
        *out = err;
        return true;
    }
    error_unpark(I, &pk); /* another error propagates */
    UNROOT(I, 2);
    return false;
}

/* ---- running ---- */

static void print_indented(const char *s, size_t n) {
    fputs("    ", stdout);
    for (size_t i = 0; i < n; i++) {
        putchar(s[i]);
        if (s[i] == '\n') fputs("    ", stdout);
    }
    putchar('\n');
}

/* Prints FAIL, the message and `file:line` of the pending error and clears it. false = showing
 * the error raised the exit or close signal (a `to_string` calling os.exit): the test's error is
 * dropped and the signal stays pending, printing nothing. */
static bool report_failure(Interp *I, ObjStr *name) {
    ParkedError pk;
    error_park(I, &pk);
    Buf msg;
    buf_init(&msg);
    bool expect = false;
    ObjModule *tm = testing_module(I);
    Value *tag = tm ? table_get_str(&tm->globals, "_expect_error", 13,
                                    str_hash_bytes("_expect_error", 13))
                    : NULL;
    if (IS_INSTANCE(pk.error) && tag && IS_INSTANCE(*tag) && AS_INSTANCE(*tag) == AS_INSTANCE(pk.error)) {
        Table *f = &AS_INSTANCE(pk.error)->fields;
        Value *m = table_get_str(f, "message", 7, str_hash_bytes("message", 7));
        if (m && IS_STR(*m)) {
            buf_append(&msg, AS_STR(*m)->chars, AS_STR(*m)->len);
            expect = true;
        }
    }
    if (tag) *tag = V_VOID;
    if (!expect && !value_str(I, pk.error, &msg)) { /* a failing to_string: say so plainly */
        if (ERR_IS_SIGNAL(I->error_kind)) {
            buf_free(&msg);
            error_drop(I, &pk);
            return false;
        }
        ParkedError pk2;
        error_park(I, &pk2);
        error_drop(I, &pk2);
        msg.len = 0;
        buf_appendf(&msg, "Error: (the error couldn't be shown)");
    }
    printf("FAIL %s\n", name->chars);
    print_indented(msg.data ? msg.data : "", msg.len);
    printf("    %s:%d\n", pk.file ? pk.file : "?", pk.line);
    buf_free(&msg);
    error_drop(I, &pk);
    return true;
}

static void print_summary(int passed, int failed) {
    int n = passed + failed;
    printf("%d test%s: %d passed, %d failed\n", n, n == 1 ? "" : "s", passed, failed);
}

/* Runs every registered test that has not run, printing PASS / FAIL blocks. false = the exit or
 * close signal is pending (not a test failure). */
static bool run_registered(Interp *I, int *passed, int *failed) {
    *passed = *failed = 0;
    ObjList *reg = registry(I);
    if (!reg) return true;
    ROOT(I, V_OBJ(reg));
    for (int i = 0; i < reg->count; i++) {
        Value ev = reg->items[i];
        if (!IS_LIST(ev)) continue;
        ObjList *e = AS_LIST(ev);
        if (e->count < 3 || !IS_STR(e->items[0]) || !IS_INT(e->items[2]) ||
            e->items[2].as.i != 0)
            continue;
        e->items[2] = V_INT(1); /* before the call: a test that calls run() does not run itself */
        Value name = e->items[0], fn = e->items[1];
        ROOT(I, ev);
        ROOT(I, name);
        ROOT(I, fn);
        Value res;
        int64_t *depth = counter(I, "_depth");
        if (depth) (*depth)++;
        bool ok = call_value(I, fn, 0, NULL, NULL, &res);
        depth = counter(I, "_depth");
        if (depth) (*depth)--;
        int64_t *ip = counter(I, "_inner_passed"), *ifl = counter(I, "_inner_failed");
        if (ip && ifl) { /* tests a nested run() ran inside this one count into this summary */
            *passed += (int)*ip;
            *failed += (int)*ifl;
            *ip = *ifl = 0;
        }
        if (ok) {
            printf("PASS %s\n", AS_STR(name)->chars);
            (*passed)++;
        } else {
            if (ERR_IS_SIGNAL(I->error_kind)) {
                UNROOT(I, 4);
                return false;
            }
            (*failed)++;
            if (e->count >= 3) e->items[2] = V_INT(2);
            if (!report_failure(I, AS_STR(name))) {
                UNROOT(I, 4);
                return false; /* os.exit while showing the error stops the run like any exit */
            }
        }
        UNROOT(I, 3);
    }
    UNROOT(I, 1);
    return true;
}

FN(t_run) {
    BIND0("testing.run");
    int p, f;
    if (!run_registered(I, &p, &f)) return false;
    print_summary(p, f);
    int64_t *depth = counter(I, "_depth");
    int64_t *ip = counter(I, "_inner_passed"), *ifl = counter(I, "_inner_failed");
    if (depth && *depth > 0 && ip && ifl) { /* nested: the outer run adds these to its summary */
        *ip += p;
        *ifl += f;
    }
    *out = V_BOOL(f == 0);
    return true;
}

bool testing_run_pending(Interp *I, int *passed, int *failed) {
    *passed = *failed = 0;
    int p, f;
    if (!run_registered(I, &p, &f)) return false;
    if (p + f > 0) print_summary(p, f);
    fflush(stdout);
    ObjList *reg = registry(I);
    if (reg) { /* the file's totals: what it ran itself and what ran just now */
        for (int i = 0; i < reg->count; i++) {
            Value ev = reg->items[i];
            if (!IS_LIST(ev) || AS_LIST(ev)->count < 3 || !IS_INT(AS_LIST(ev)->items[2])) continue;
            int64_t r = AS_LIST(ev)->items[2].as.i;
            if (r == 1) (*passed)++;
            else if (r == 2) (*failed)++;
        }
    }
    return true;
}

bool mod_testing_init(Interp *I, ObjModule *m) {
    ObjList *tests = list_new(I, 8);
    if (!module_add_value(I, m, "_tests", V_OBJ(tests))) return false;
    if (!module_add_value(I, m, "_expect_error", V_VOID) || !module_add_value(I, m, "_depth", V_INT(0)) ||
        !module_add_value(I, m, "_inner_passed", V_INT(0)) ||
        !module_add_value(I, m, "_inner_failed", V_INT(0)))
        return false;
    static const struct {
        const char *name, *qual;
        NativeFn fn;
    } fns[] = {
        {"test", "testing.test", t_test},
        {"expect", "testing.expect", t_expect},
        {"expect_equal", "testing.expect_equal", t_expect_equal},
        {"expect_not_equal", "testing.expect_not_equal", t_expect_not_equal},
        {"expect_close", "testing.expect_close", t_expect_close},
        {"expect_hiss", "testing.expect_hiss", t_expect_hiss},
        {"run", "testing.run", t_run},
    };
    for (size_t i = 0; i < sizeof fns / sizeof fns[0]; i++)
        if (!module_add_fn(I, m, fns[i].name, fns[i].qual, fns[i].fn)) return false;
    return true;
}
