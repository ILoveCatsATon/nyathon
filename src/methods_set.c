/* set methods and the set operators | & - ^ and the subset comparisons
 * (<= < >= >). Sets keep insertion order; the entry value is void. */
#include <string.h>

#include "ast.h"
#include "collections.h"
#include "errors.h"
#include "gc.h"
#include "methods.h"
#include "object.h"
#include "token.h"
#include "types.h"

#define FN(name) \
    static bool name(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out)

static bool set_has(Interp *I, Table *t, Value k, bool *has) {
    return table_get(I, t, k, NULL, has);
}

static bool set_add(Interp *I, ObjSet *s, Value k) { return table_set(I, &s->t, k, V_VOID); }

/* a OP b for two sets into a new set. */
bool set_binop(Interp *I, int op, Value a, Value b, Value *out) {
    Table *ta = &AS_SET(a)->t, *tb = &AS_SET(b)->t;
    ObjSet *r = set_new(I);
    ROOT(I, V_OBJ(r));
    bool ok = true;
    for (int i = 0; i < ta->count && ok; i++) {
        if (ta->entries[i].deleted) continue;
        Value k = ta->entries[i].key;
        bool in_b = false;
        if (op != TOK_PIPE && !(ok = set_has(I, tb, k, &in_b))) break;
        if (op == TOK_PIPE || (op == TOK_AMP && in_b) || ((op == TOK_MINUS || op == TOK_CARET) && !in_b))
            ok = set_add(I, r, k);
    }
    if (op == TOK_PIPE || op == TOK_CARET) {
        for (int i = 0; i < tb->count && ok; i++) {
            if (tb->entries[i].deleted) continue;
            Value k = tb->entries[i].key;
            bool in_a = false;
            if (op == TOK_CARET && !(ok = set_has(I, ta, k, &in_a))) break;
            if (!in_a) ok = set_add(I, r, k);
        }
    }
    UNROOT(I, 1);
    if (ok) *out = V_OBJ(r);
    return ok;
}

static bool is_subset(Interp *I, Table *x, Table *y, bool *res) {
    *res = true;
    if (x->live > y->live) { *res = false; return true; }
    for (int i = 0; i < x->count; i++) {
        if (x->entries[i].deleted) continue;
        bool has;
        if (!set_has(I, y, x->entries[i].key, &has)) return false;
        if (!has) { *res = false; return true; }
    }
    return true;
}

bool set_compare(Interp *I, int op, Value a, Value b, bool *res) {
    Table *ta = &AS_SET(a)->t, *tb = &AS_SET(b)->t;
    bool sub;
    if (op == TOK_LESS || op == TOK_LESS_EQUAL) {
        if (!is_subset(I, ta, tb, &sub)) return false;
        *res = sub && (op == TOK_LESS_EQUAL || ta->live < tb->live);
    } else {
        if (!is_subset(I, tb, ta, &sub)) return false;
        *res = sub && (op == TOK_GREATER_EQUAL || tb->live < ta->live);
    }
    return true;
}

FN(s_add) {
    BIND("add", 1, "item");
    return set_add(I, AS_SET(self), a[0]);
}

FN(s_remove) {
    BIND("remove", 1, "item");
    bool found;
    if (!table_delete(I, &AS_SET(self)->t, a[0], &found)) return false;
    if (found) return true;
    Buf b;
    buf_init(&b);
    if (value_repr(I, a[0], &b)) nya_raise(I, ERR_KEY, "%s isn't in the set.", b.data ? b.data : "?");
    buf_free(&b);
    return false;
}

FN(s_discard) {
    BIND("discard", 1, "item");
    bool found;
    return table_delete(I, &AS_SET(self)->t, a[0], &found);
}

/* The other operand of union/intersection/difference: any iterable, as a set. */
static bool as_set(Interp *I, const char *fname, Value v, Value *out) {
    if (IS_SET(v)) {
        *out = v;
        return true;
    }
    ObjList *items;
    if (!collect_items(I, v, I->cur_node, &items)) return false;
    ROOT(I, V_OBJ(items));
    ObjSet *s = set_new(I);
    ROOT(I, V_OBJ(s));
    bool ok = true;
    for (int i = 0; i < items->count && ok; i++) ok = set_add(I, s, items->items[i]);
    UNROOT(I, 2);
    if (ok) *out = V_OBJ(s);
    return ok;
}

static bool combine(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out,
                    const char *fname, int op) {
    if (kwargs && kwargs->t.live)
        return nya_raise(I, ERR_TYPE, "%s() takes no keyword arguments.", fname);
    ObjSet *cur = set_new(I); /* start from a copy of self */
    ROOT(I, V_OBJ(cur));
    bool ok = true;
    Table *ts = &AS_SET(self)->t;
    for (int i = 0; i < ts->count && ok; i++)
        if (!ts->entries[i].deleted) ok = set_add(I, cur, ts->entries[i].key);
    for (int k = 0; k < argc && ok; k++) {
        Value other, next;
        if (!(ok = as_set(I, fname, argv[k], &other))) break;
        ROOT(I, other);
        ok = set_binop(I, op, V_OBJ(cur), other, &next);
        UNROOT(I, 1);
        if (ok) {
            UNROOT(I, 1);
            cur = AS_SET(next);
            ROOT(I, next);
        }
    }
    UNROOT(I, 1);
    if (ok) *out = V_OBJ(cur);
    return ok;
}

FN(s_union) { return combine(I, self, argc, argv, kwargs, out, "union", TOK_PIPE); }
FN(s_intersection) { return combine(I, self, argc, argv, kwargs, out, "intersection", TOK_AMP); }
FN(s_difference) { return combine(I, self, argc, argv, kwargs, out, "difference", TOK_MINUS); }

FN(s_copy) {
    BIND0("copy");
    return combine(I, self, 0, argv, kwargs, out, "copy", TOK_PIPE);
}

FN(s_clear) {
    BIND0("clear");
    table_free(I, &AS_SET(self)->t);
    return true;
}

void set_methods_init(Interp *I) {
    static const struct { const char *name; NativeFn fn; } T[] = {
        {"add", s_add}, {"remove", s_remove}, {"discard", s_discard}, {"union", s_union},
        {"intersection", s_intersection}, {"difference", s_difference}, {"copy", s_copy},
        {"clear", s_clear},
    };
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) method_add(I, TY_SET, T[i].name, T[i].fn);
}
