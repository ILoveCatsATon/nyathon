/* dict methods. keys/values/items return lists (snapshots), so changing the
 * dict while walking one is fine. */
#include <string.h>

#include "collections.h"
#include "errors.h"
#include "gc.h"
#include "methods.h"
#include "object.h"
#include "types.h"

#define FN(name) \
    static bool name(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out)

enum { WANT_KEYS, WANT_VALUES, WANT_ITEMS };

static bool dict_list(Interp *I, Value self, Value *out, int want) {
    Table *t = &AS_DICT(self)->t;
    ObjList *l = list_new(I, t->live);
    ROOT(I, V_OBJ(l));
    for (int i = 0; i < t->count; i++) {
        struct Entry *e = &t->entries[i];
        if (e->deleted) continue;
        if (want == WANT_KEYS) list_push(I, l, e->key);
        else if (want == WANT_VALUES) list_push(I, l, e->value);
        else {
            ObjTuple *p = tuple_new(I, 2);
            p->items[0] = e->key;
            p->items[1] = e->value;
            list_push(I, l, V_OBJ(p));
        }
    }
    UNROOT(I, 1);
    *out = V_OBJ(l);
    return true;
}

FN(d_keys) { BIND0("keys"); return dict_list(I, self, out, WANT_KEYS); }
FN(d_values) { BIND0("values"); return dict_list(I, self, out, WANT_VALUES); }
FN(d_items) { BIND0("items"); return dict_list(I, self, out, WANT_ITEMS); }

FN(d_get) {
    BIND("get", 1, "key", "default");
    Value v;
    bool found;
    if (!table_get(I, &AS_DICT(self)->t, a[0], &v, &found)) return false;
    *out = found ? v : IS_UNDEF(a[1]) ? V_VOID : a[1];
    return true;
}

FN(d_pop) {
    BIND("pop", 1, "key", "default");
    Value v;
    bool found;
    if (!table_get(I, &AS_DICT(self)->t, a[0], &v, &found)) return false;
    if (!found) {
        if (IS_UNDEF(a[1])) return key_error(I, self, a[0]);
        *out = a[1];
        return true;
    }
    ROOT(I, v);
    bool ok = table_delete(I, &AS_DICT(self)->t, a[0], &found);
    UNROOT(I, 1);
    *out = v;
    return ok;
}

FN(d_update) {
    BIND("update", 1, "other");
    if (!IS_DICT(a[0]))
        return nya_raise(I, ERR_TYPE, "update() argument 'other' must be a dict, got %s.",
                         value_type_name(a[0]));
    Table *src = &AS_DICT(a[0])->t, *dst = &AS_DICT(self)->t;
    if (src == dst) return true;
    for (int i = 0; i < src->count; i++)
        if (!src->entries[i].deleted &&
            !table_set(I, dst, src->entries[i].key, src->entries[i].value))
            return false;
    return true;
}

FN(d_copy) {
    BIND0("copy");
    Table *src = &AS_DICT(self)->t;
    ObjDict *d = dict_new(I);
    ROOT(I, V_OBJ(d));
    bool ok = true;
    for (int i = 0; i < src->count && ok; i++)
        if (!src->entries[i].deleted)
            ok = table_set(I, &d->t, src->entries[i].key, src->entries[i].value);
    UNROOT(I, 1);
    if (ok) *out = V_OBJ(d);
    return ok;
}

FN(d_clear) {
    BIND0("clear");
    Table *t = &AS_DICT(self)->t;
    table_free(I, t);
    table_init(t);
    return true;
}

FN(d_setdefault) {
    BIND("setdefault", 1, "key", "default");
    Value v;
    bool found;
    if (!table_get(I, &AS_DICT(self)->t, a[0], &v, &found)) return false;
    if (!found) {
        v = IS_UNDEF(a[1]) ? V_VOID : a[1];
        if (!table_set(I, &AS_DICT(self)->t, a[0], v)) return false;
    }
    *out = v;
    return true;
}

void dict_methods_init(Interp *I) {
    static const struct { const char *name; NativeFn fn; } T[] = {
        {"keys", d_keys}, {"values", d_values}, {"items", d_items}, {"get", d_get},
        {"pop", d_pop}, {"update", d_update}, {"copy", d_copy}, {"clear", d_clear},
        {"setdefault", d_setdefault},
    };
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) method_add(I, TY_DICT, T[i].name, T[i].fn);
}
