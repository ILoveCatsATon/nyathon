/* Loops over dicts, sets and growing lists (no language syntax for these yet). */
#include "unit.h"

#include <string.h>

#include "builtins.h"
#include "errors.h"
#include "gc.h"
#include "interp.h"
#include "modules.h"
#include "object.h"
#include "table.h"
#include "types.h"

static bool nat_shrink(Interp *I, Value self, int argc, Value *argv, ObjDict *kw, Value *out) {
    bool found;
    Table *t = IS_DICT(argv[0]) ? &AS_DICT(argv[0])->t : &AS_SET(argv[0])->t;
    for (int i = 0; i < t->count; i++)
        if (!t->entries[i].deleted) return table_delete(I, t, t->entries[i].key, &found);
    *out = V_VOID;
    return true;
}

static bool nat_grow(Interp *I, Value self, int argc, Value *argv, ObjDict *kw, Value *out) {
    ObjList *l = AS_LIST(argv[0]);
    if (l->count < 4) list_push(I, l, V_INT(l->count + 1));
    *out = V_VOID;
    return true;
}

static void setg(Interp *I, const char *name, Value v) {
    ROOT(I, v);
    ObjStr *k = str_intern(I, name, strlen(name));
    table_set(I, &interp_main_module(I)->globals, V_OBJ(k), v);
    UNROOT(I, 1);
}

static int64_t getg(Interp *I, const char *name) {
    Value *v = table_get_str(&interp_main_module(I)->globals, name, strlen(name), str_hash_bytes(name, strlen(name)));
    return v && IS_INT(*v) ? v->as.i : -1;
}

static void run(bool stress) {
    Interp I;
    interp_init(&I);
    I.gc_stress = stress;
    types_init(&I);
    builtins_init(&I);
    ObjDict *d = dict_new(&I);
    setg(&I, "d", V_OBJ(d));
    ObjSet *s = set_new(&I);
    setg(&I, "s", V_OBJ(s));
    for (int i = 1; i <= 3; i++) {
        table_set(&I, &d->t, V_INT(i), V_INT(i * 10));
        table_set(&I, &s->t, V_INT(i), V_BOOL(true));
    }
    ObjList *l = list_new(&I, 4);
    setg(&I, "l", V_OBJ(l));
    list_push(&I, l, V_INT(1));
    setg(&I, "shrink", V_OBJ(native_new(&I, "drop", nat_shrink, 1, 1)));
    setg(&I, "grow", V_OBJ(native_new(&I, "grow", nat_grow, 1, 1)));

    const char *ok = "cat sk = 0\nfor k in d:\n    sk += k\ncat ss = 0\nfor k in s:\n    ss += k\n"
                     "cat sl = 0\nfor x in l:\n    sl += x\n    grow(l)\n";
    CHECK_INT(interp_run_source(&I, "t.nya", ok, strlen(ok)), 0);
    CHECK_INT(getg(&I, "sk"), 6);
    CHECK_INT(getg(&I, "ss"), 6);
    CHECK_INT(getg(&I, "sl"), 10);

    const char *bad = "for k in d:\n    shrink(d)\n";
    CHECK_INT(interp_run_source(&I, "t.nya", bad, strlen(bad)), 1);
    CHECK(strstr(nya_error_message(&I), "The dict changed size while looping over it.") != NULL);
    const char *bad2 = "for k in s:\n    shrink(s)\n";
    CHECK_INT(interp_run_source(&I, "t.nya", bad2, strlen(bad2)), 1);
    CHECK(strstr(nya_error_message(&I), "The set changed size while looping over it.") != NULL);
    interp_free(&I);
}

static void run_tests(void) {
    run(false);
    run(true);
}

UNIT_MAIN()
