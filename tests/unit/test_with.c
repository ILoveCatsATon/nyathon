/* The `with` protocol on a clan that is not a file: enter/leave looked up on the
 * value's clan, leave always called (reverse order), error rules. User
 * clans rely on this unchanged. Runs normal and gc_stress. */
#include "unit.h"

#include <stdio.h>
#include <string.h>

#include "builtins.h"
#include "errors.h"
#include "gc.h"
#include "interp.h"
#include "modules.h"
#include "object.h"
#include "table.h"
#include "types.h"

static ObjClan *res_clan;

static Value field(Interp *I, Value inst, const char *name) {
    Value *v = table_get_str(&AS_INSTANCE(inst)->fields, name, strlen(name),
                             str_hash_bytes(name, strlen(name)));
    return v ? *v : V_VOID;
}

static void log_line(Interp *I, const char *fmt, const char *name, const char *extra) {
    char buf[128];
    snprintf(buf, sizeof buf, fmt, name, extra);
    Value *l = table_get_str(&interp_main_module(I)->globals, "log", 3, str_hash_bytes("log", 3));
    ObjStr *s = str_new(I, buf, strlen(buf));
    list_push(I, AS_LIST(*l), V_OBJ(s));
}

static bool nat_mk(Interp *I, Value self, int argc, Value *argv, ObjDict *kw, Value *out) {
    ObjInstance *inst = instance_new(I, res_clan);
    ROOT(I, V_OBJ(inst));
    ObjStr *kn = str_intern(I, "name", 4), *kf = str_intern(I, "fail", 4);
    table_set(I, &inst->fields, V_OBJ(kn), argv[0]);
    table_set(I, &inst->fields, V_OBJ(kf), argv[1]);
    UNROOT(I, 1);
    *out = V_OBJ(inst);
    return true;
}

static bool nat_enter(Interp *I, Value self, int argc, Value *argv, ObjDict *kw, Value *out) {
    log_line(I, "enter %s%s", AS_STR(field(I, self, "name"))->chars, "");
    if (field(I, self, "fail").as.i == 2) return nya_raise(I, ERR_VALUE, "enter failed");
    *out = self;
    return true;
}

static bool nat_leave(Interp *I, Value self, int argc, Value *argv, ObjDict *kw, Value *out) {
    log_line(I, "leave %s %s", AS_STR(field(I, self, "name"))->chars, IS_VOID(argv[0]) ? "void" : "error");
    *out = V_VOID;
    if (field(I, self, "fail").as.i == 1) return nya_raise(I, ERR_VALUE, "leave failed");
    return true;
}

static void add_method(Interp *I, ObjClan *c, const char *name, NativeFn fn, int nargs) {
    ObjNative *n = native_new(I, name, fn, nargs, nargs);
    ROOT(I, V_OBJ(n));
    ObjStr *k = str_intern(I, name, strlen(name));
    table_set(I, &c->methods, V_OBJ(k), V_OBJ(n));
    UNROOT(I, 1);
}

static void setg(Interp *I, const char *name, Value v) {
    ROOT(I, v);
    ObjStr *k = str_intern(I, name, strlen(name));
    table_set(I, &interp_main_module(I)->globals, V_OBJ(k), v);
    UNROOT(I, 1);
}

/* Joins the log into one string "a|b|c". */
static void log_text(Interp *I, char *out, size_t n) {
    Value *l = table_get_str(&interp_main_module(I)->globals, "log", 3, str_hash_bytes("log", 3));
    out[0] = '\0';
    for (int i = 0; i < AS_LIST(*l)->count; i++) {
        if (i) strncat(out, "|", n - strlen(out) - 1);
        strncat(out, AS_STR(AS_LIST(*l)->items[i])->chars, n - strlen(out) - 1);
    }
}

static int run_src(Interp *I, const char *src) {
    Value *l = table_get_str(&interp_main_module(I)->globals, "log", 3, str_hash_bytes("log", 3));
    AS_LIST(*l)->count = 0;
    return interp_run_source(I, "t.nya", src, strlen(src));
}

static void run(bool stress) {
    Interp I;
    interp_init(&I);
    I.gc_stress = stress;
    types_init(&I);
    builtins_init(&I);
    res_clan = clan_new(&I, str_intern(&I, "Res", 3), NULL);
    setg(&I, "Res", V_OBJ(res_clan));
    add_method(&I, res_clan, "enter", nat_enter, 0);
    add_method(&I, res_clan, "leave", nat_leave, 1);
    setg(&I, "mk", V_OBJ(native_new(&I, "mk", nat_mk, 2, 2)));
    setg(&I, "log", V_OBJ(list_new(&I, 4)));
    char text[512];

    CHECK_INT(run_src(&I, "with mk(\"A\", 0) as x, mk(\"B\", 0) as y:\n    log.append(\"body\")\n"), 0);
    log_text(&I, text, sizeof text);
    CHECK_STR(text, "enter A|enter B|body|leave B void|leave A void");

    /* body error: leave sees the error, the body error stays pending even if leave fails */
    CHECK_INT(run_src(&I, "with mk(\"A\", 1) as x:\n    hiss ValueError(\"body\")\n"), 1);
    log_text(&I, text, sizeof text);
    CHECK_STR(text, "enter A|leave A error");
    CHECK(strstr(nya_error_message(&I), "body") != NULL);

    /* no pending error: an error from leave counts */
    CHECK_INT(run_src(&I, "with mk(\"A\", 1) as x:\n    nap\n"), 1);
    CHECK(strstr(nya_error_message(&I), "leave failed") != NULL);

    /* the second enter fails: the first item is left, in reverse order */
    CHECK_INT(run_src(&I, "with mk(\"A\", 0) as x, mk(\"B\", 2) as y, mk(\"C\", 0) as z:\n    log.append(\"body\")\n"), 1);
    log_text(&I, text, sizeof text);
    CHECK_STR(text, "enter A|enter B|leave A error");
    CHECK(strstr(nya_error_message(&I), "enter failed") != NULL);

    /* bring_back and scratch go through leave too */
    CHECK_INT(run_src(&I, "think f():\n    with mk(\"A\", 0) as x:\n        bring_back 5\n"
                          "purr(f())\nfor i in range(3):\n    with mk(\"L\", 0):\n        scratch\n"), 0);
    log_text(&I, text, sizeof text);
    CHECK_STR(text, "enter A|leave A void|enter L|leave L void");

    /* closing a generator paused in `with`: leave gets void; its error beats the close signal */
    CHECK_INT(run_src(&I, "think g():\n    with mk(\"A\", 1) as x:\n        drop 1\n"
                          "cat gg = g()\nnext(gg)\ninvestigate:\n    gg.close()\ncatch ValueError as e:\n"
                          "    log.append(e.message)\n"), 0);
    log_text(&I, text, sizeof text);
    CHECK_STR(text, "enter A|leave A void|leave failed");

    interp_free(&I);
}

static void run_tests(void) {
    run(false);
    run(true);
}

UNIT_MAIN()
