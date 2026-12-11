/* list and tuple methods. Mutators return void. Methods that call back into
 * the program (map, filter, reduce, find, sort's key) root everything they
 * hold across the calls and re-read the list each step, so a callback that
 * changes the list can't corrupt the loop. */
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "call.h"
#include "collections.h"
#include "errors.h"
#include "gc.h"
#include "methods.h"
#include "object.h"
#include "types.h"

#define FN(name) \
    static bool name(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out)

static bool not_in_list(Interp *I, Value v, const char *what) {
    Buf b;
    buf_init(&b);
    if (!value_repr(I, v, &b)) {
        buf_free(&b);
        return false;
    }
    nya_raise(I, ERR_VALUE, "%s isn't in the %s.", b.data ? b.data : "?", what);
    buf_free(&b);
    return false;
}

FN(l_append) {
    BIND("append", 1, "item");
    list_push(I, AS_LIST(self), a[0]);
    return true;
}

FN(l_extend) {
    BIND("extend", 1, "items");
    ObjList *src;
    if (!collect_items(I, a[0], I->cur_node, &src)) return false; /* a copy: xs.extend(xs) is fine */
    ROOT(I, V_OBJ(src));
    for (int i = 0; i < src->count; i++) list_push(I, AS_LIST(self), src->items[i]);
    UNROOT(I, 1);
    return true;
}

FN(l_insert) {
    BIND("insert", 2, "index", "item");
    int64_t i;
    if (!arg_int(I, "insert", "index", a[0], &i)) return false;
    ObjList *l = AS_LIST(self);
    if (i < 0) i += l->count;
    if (i < 0) i = 0;
    if (i > l->count) i = l->count;
    list_insert_at(I, l, (int)i, a[1]);
    return true;
}

FN(l_pop) {
    BIND("pop", 0, "index");
    ObjList *l = AS_LIST(self);
    int64_t i = -1;
    if (!IS_UNDEF(a[0]) && !arg_int(I, "pop", "index", a[0], &i)) return false;
    if (l->count == 0) return nya_raise(I, ERR_INDEX, "Can't pop from an empty list.");
    int64_t j = i < 0 ? i + l->count : i;
    if (j < 0 || j >= l->count)
        return nya_raise(I, ERR_INDEX, "Index %lld is out of range for a list of length %d.",
                         (long long)i, l->count);
    *out = l->items[j];
    list_remove_at(l, (int)j);
    return true;
}

static bool same_item(Value a, Value b) {
    if (a.type != b.type) return false;
    switch (a.type) {
    case VAL_BOOL: return a.as.b == b.as.b;
    case VAL_INT: return a.as.i == b.as.i;
    case VAL_FLOAT: return memcmp(&a.as.f, &b.as.f, sizeof a.as.f) == 0;
    case VAL_OBJ: return a.as.obj == b.as.obj;
    default: return true;
    }
}

/* Position of the first item equal to v, -1 if none, -2 on error. The comparison can run user
 * code: if it changed the list under the item being compared, that is a ValueError. */
static int find_value(Interp *I, ObjList *l, Value v) {
    for (int i = 0; i < l->count; i++) {
        bool eq;
        Value item = l->items[i];
        if (!value_equal(I, item, v, &eq)) return -2;
        if (i >= l->count || !same_item(l->items[i], item)) {
            nya_raise(I, ERR_VALUE, "The list changed while an item was being compared.");
            return -2;
        }
        if (eq) return i;
    }
    return -1;
}

FN(l_remove) {
    BIND("remove", 1, "item");
    ObjList *l = AS_LIST(self);
    int i = find_value(I, l, a[0]);
    if (i == -2) return false;
    if (i < 0) return not_in_list(I, a[0], "list");
    list_remove_at(l, i);
    return true;
}

FN(l_index) {
    BIND("index", 1, "item");
    int i = find_value(I, AS_LIST(self), a[0]);
    if (i == -2) return false;
    if (i < 0) return not_in_list(I, a[0], "list");
    *out = V_INT(i);
    return true;
}

FN(l_count) {
    BIND("count", 1, "item");
    ObjList *l = AS_LIST(self);
    int64_t n = 0;
    for (int i = 0; i < l->count; i++) {
        bool eq;
        if (!value_equal(I, l->items[i], a[0], &eq)) return false;
        if (eq) n++;
    }
    *out = V_INT(n);
    return true;
}

/* ---- sorting: stable merge sort, `<` semantics ---- */

/* Should the right item y come strictly before the left item x? */
static bool goes_before(Interp *I, ObjList *keys, int x, int y, bool rev, bool *res) {
    return rev ? value_less(I, keys->items[x], keys->items[y], res)
               : value_less(I, keys->items[y], keys->items[x], res);
}

/* Sorts a copy of `l`'s items into a new list (*out, unrooted). Nothing is
 * changed in `l`; an error from a key function or a comparison just
 * propagates. */
bool list_sorted_copy(Interp *I, ObjList *l, Value key, bool rev, ObjList **out) {
    int n = l->count;
    ObjList *snap = list_new(I, n);
    ROOT(I, V_OBJ(snap));
    if (n) memcpy(snap->items, l->items, (size_t)n * sizeof(Value));
    snap->count = n;
    ObjList *keys = snap;
    int nroot = 1;
    bool ok = true;
    if (!IS_VOID(key) && !IS_UNDEF(key)) {
        keys = list_new(I, n);
        ROOT(I, V_OBJ(keys));
        nroot++;
        for (int i = 0; i < n && ok; i++) {
            Value kv;
            ok = call_value(I, key, 1, &snap->items[i], NULL, &kv);
            if (ok) list_push(I, keys, kv);
        }
    }
    int *idx = NULL, *tmp = NULL;
    if (ok) {
        idx = malloc(size_mul((size_t)(n ? n : 1), sizeof(int)));
        tmp = malloc(size_mul((size_t)(n ? n : 1), sizeof(int)));
        if (!idx || !tmp) buf_oom();
        for (int i = 0; i < n; i++) idx[i] = i;
        for (int w = 1; w < n && ok; w *= 2) {
            for (int lo = 0; lo < n && ok; lo += 2 * w) {
                int mid = lo + w < n ? lo + w : n, hi = lo + 2 * w < n ? lo + 2 * w : n;
                int i = lo, j = mid, k = lo;
                while (i < mid && j < hi) {
                    bool take_right;
                    if (!(ok = goes_before(I, keys, idx[i], idx[j], rev, &take_right))) break;
                    tmp[k++] = take_right ? idx[j++] : idx[i++];
                }
                if (!ok) break;
                while (i < mid) tmp[k++] = idx[i++];
                while (j < hi) tmp[k++] = idx[j++];
                memcpy(idx + lo, tmp + lo, (size_t)(hi - lo) * sizeof(int));
            }
        }
    }
    if (ok) {
        ObjList *res = list_new(I, n);
        for (int i = 0; i < n; i++) res->items[i] = snap->items[idx[i]];
        res->count = n;
        *out = res;
    }
    free(idx);
    free(tmp);
    UNROOT(I, nroot);
    return ok;
}

static bool sort_args(Interp *I, const char *fname, int argc, Value *argv, ObjDict *kwargs,
                      Value *key, bool *rev) {
    BIND(fname, 0, "key", "reverse");
    *key = IS_UNDEF(a[0]) ? V_VOID : a[0];
    *rev = false;
    if (!IS_VOID(*key) && !arg_func(I, fname, "key", *key)) return false;
    if (!IS_UNDEF(a[1]) && !arg_bool(I, fname, "reverse", a[1], rev)) return false;
    return true;
}

FN(l_sorted) {
    Value key;
    bool rev;
    if (!sort_args(I, "sorted", argc, argv, kwargs, &key, &rev)) return false;
    ObjList *res;
    if (!list_sorted_copy(I, AS_LIST(self), key, rev, &res)) return false;
    *out = V_OBJ(res);
    return true;
}

FN(l_sort) {
    Value key;
    bool rev;
    if (!sort_args(I, "sort", argc, argv, kwargs, &key, &rev)) return false;
    ObjList *l = AS_LIST(self), *res;
    int n0 = l->count;
    if (!list_sorted_copy(I, l, key, rev, &res)) return false;
    if (l->count != n0) return nya_raise(I, ERR_VALUE, "The list changed while it was being sorted.");
    ROOT(I, V_OBJ(res));
    l->count = 0; /* copy back only now that the sort succeeded */
    for (int i = 0; i < res->count; i++) list_push(I, l, res->items[i]);
    UNROOT(I, 1);
    return true;
}

FN(l_reverse) {
    BIND0("reverse");
    ObjList *l = AS_LIST(self);
    for (int i = 0, j = l->count - 1; i < j; i++, j--) {
        Value t = l->items[i];
        l->items[i] = l->items[j];
        l->items[j] = t;
    }
    return true;
}

FN(l_copy) {
    BIND0("copy");
    ObjList *l = AS_LIST(self);
    ObjList *c = list_new(I, l->count);
    if (l->count) memcpy(c->items, l->items, (size_t)l->count * sizeof(Value));
    c->count = l->count;
    *out = V_OBJ(c);
    return true;
}

FN(l_clear) {
    BIND0("clear");
    AS_LIST(self)->count = 0;
    return true;
}

/* ---- methods that take functions ---- */

FN(l_map) {
    BIND("map", 1, "fn");
    if (!arg_func(I, "map", "fn", a[0])) return false;
    ObjList *l = AS_LIST(self);
    int n = l->count;
    ObjList *res = list_new(I, l->count);
    ROOT(I, V_OBJ(res));
    bool ok = true;
    for (int i = 0; i < n && i < l->count && ok; i++) {
        Value item = l->items[i], r;
        ROOT(I, item);
        ok = call_value(I, a[0], 1, &item, NULL, &r);
        UNROOT(I, 1);
        if (ok) list_push(I, res, r);
    }
    UNROOT(I, 1);
    if (ok) *out = V_OBJ(res);
    return ok;
}

FN(l_filter) {
    BIND("filter", 1, "fn");
    if (!arg_func(I, "filter", "fn", a[0])) return false;
    ObjList *l = AS_LIST(self);
    int n = l->count;
    ObjList *res = list_new(I, 0);
    ROOT(I, V_OBJ(res));
    bool ok = true;
    for (int i = 0; i < n && i < l->count && ok; i++) {
        Value item = l->items[i], r;
        ROOT(I, item);
        ok = call_value(I, a[0], 1, &item, NULL, &r);
        if (ok && value_truthy(r)) list_push(I, res, item);
        UNROOT(I, 1);
    }
    UNROOT(I, 1);
    if (ok) *out = V_OBJ(res);
    return ok;
}

FN(l_find) {
    BIND("find", 1, "fn");
    if (!arg_func(I, "find", "fn", a[0])) return false;
    ObjList *l = AS_LIST(self);
    int n = l->count;
    for (int i = 0; i < n && i < l->count; i++) {
        Value item = l->items[i], r;
        ROOT(I, item);
        bool ok = call_value(I, a[0], 1, &item, NULL, &r);
        UNROOT(I, 1);
        if (!ok) return false;
        if (value_truthy(r)) {
            *out = item;
            return true;
        }
    }
    *out = V_VOID;
    return true;
}

FN(l_reduce) {
    BIND("reduce", 1, "fn", "initial");
    if (!arg_func(I, "reduce", "fn", a[0])) return false;
    ObjList *l = AS_LIST(self);
    int start = 0;
    ObjList *box = list_new(I, 1); /* holds the accumulator, rooted */
    ROOT(I, V_OBJ(box));
    box->count = 1;
    if (!IS_UNDEF(a[1])) {
        box->items[0] = a[1];
    } else if (l->count == 0) {
        UNROOT(I, 1);
        return nya_raise(I, ERR_VALUE, "reduce() of an empty list needs an initial value.");
    } else {
        box->items[0] = l->items[0];
        start = 1;
    }
    int n = l->count;
    bool ok = true;
    for (int i = start; i < n && i < l->count && ok; i++) {
        Value args[2] = {box->items[0], l->items[i]}, r;
        ROOT(I, args[1]);
        ok = call_value(I, a[0], 2, args, NULL, &r);
        UNROOT(I, 1);
        if (ok) box->items[0] = r;
    }
    if (ok) *out = box->items[0];
    UNROOT(I, 1);
    return ok;
}

FN(l_join) {
    BIND("join", 1, "sep");
    ObjStr *sep;
    if (!arg_str(I, "join", "sep", a[0], &sep)) return false;
    ObjList *l = AS_LIST(self);
    Buf b;
    buf_init(&b);
    for (int i = 0; i < l->count; i++) {
        if (i) buf_append(&b, sep->chars, sep->len);
        if (!value_str(I, l->items[i], &b)) {
            buf_free(&b);
            return false;
        }
    }
    *out = V_OBJ(str_new(I, b.data ? b.data : "", b.len));
    buf_free(&b);
    return true;
}

/* ---- tuple ---- */

FN(t_count) {
    BIND("count", 1, "item");
    ObjTuple *t = AS_TUPLE(self);
    int64_t n = 0;
    for (int i = 0; i < t->count; i++) {
        bool eq;
        if (!value_equal(I, t->items[i], a[0], &eq)) return false;
        if (eq) n++;
    }
    *out = V_INT(n);
    return true;
}

FN(t_index) {
    BIND("index", 1, "item");
    ObjTuple *t = AS_TUPLE(self);
    for (int i = 0; i < t->count; i++) {
        bool eq;
        if (!value_equal(I, t->items[i], a[0], &eq)) return false;
        if (eq) {
            *out = V_INT(i);
            return true;
        }
    }
    return not_in_list(I, a[0], "tuple");
}

void list_methods_init(Interp *I) {
    static const struct { const char *name; NativeFn fn; } L[] = {
        {"append", l_append}, {"extend", l_extend}, {"insert", l_insert}, {"pop", l_pop},
        {"remove", l_remove}, {"index", l_index}, {"count", l_count}, {"sort", l_sort},
        {"sorted", l_sorted}, {"reverse", l_reverse}, {"copy", l_copy}, {"clear", l_clear},
        {"map", l_map}, {"filter", l_filter}, {"reduce", l_reduce}, {"find", l_find},
        {"join", l_join},
    };
    for (size_t i = 0; i < sizeof L / sizeof L[0]; i++) method_add(I, TY_LIST, L[i].name, L[i].fn);
    method_add(I, TY_TUPLE, "count", t_count);
    method_add(I, TY_TUPLE, "index", t_index);
}
