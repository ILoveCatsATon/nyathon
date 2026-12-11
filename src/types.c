/* Built-in type clans and the Error clan hierarchy. */
#include "types.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "collections.h"
#include "coroutine.h"
#include "errors.h"
#include "file.h"
#include "gc.h"
#include "handle.h"
#include "methods.h"
#include "object.h"
#include "ustr.h"

static const char *const TYPE_NAMES[TY_COUNT] = {
    "int", "float", "str", "bool", "void", "list", "tuple", "dict", "set",
    "range", "function", "file", "iterator", "generator", "type", "breed", "module", "zoom"
};

static void register_builtin(Interp *I, ObjStr *name, ObjClan *clan) {
    table_set(I, &I->builtins, V_OBJ(name), V_OBJ(clan));
}

void types_init(Interp *I) {
    for (int t = 0; t < TY_COUNT; t++) {
        ObjStr *name = str_intern(I, TYPE_NAMES[t], strlen(TYPE_NAMES[t])); /* strong: stays alive */
        ObjClan *c = clan_new(I, name, NULL);
        c->builtin_type = t;
        I->type_clans[t] = c; /* a GC root from here on */
        if (t <= TY_FUNCTION) register_builtin(I, name, c); /* file/iterator/generator have no global name */
    }
    str_methods_init(I);
    list_methods_init(I);
    dict_methods_init(I);
    set_methods_init(I);
    file_methods_init(I);
    gen_methods_init(I);
    for (int k = 0; k < ERR_KIND_COUNT; k++) {
        const char *nm = error_kind_name(k);
        ObjStr *name = str_intern(I, nm, strlen(nm));
        ObjClan *parent = k == ERR_ERROR ? NULL
                          : (k >= ERR_JSON && k < ERR_CANCELLED ? I->error_clans[ERR_VALUE] : I->error_clans[ERR_ERROR]);
        ObjClan *c = clan_new(I, name, parent);
        I->error_clans[k] = c;
        register_builtin(I, name, c);
    }
    error_methods_init(I);
}

int value_type_id(Value v) {
    switch (v.type) {
    case VAL_VOID: return TY_VOID;
    case VAL_BOOL: return TY_BOOL;
    case VAL_INT: return TY_INT;
    case VAL_FLOAT: return TY_FLOAT;
    case VAL_UNDEF: return -1;
    case VAL_OBJ: break;
    }
    switch (v.as.obj->type) {
    case OBJ_STR: return TY_STR;
    case OBJ_LIST: return TY_LIST;
    case OBJ_TUPLE: return TY_TUPLE;
    case OBJ_DICT: return TY_DICT;
    case OBJ_SET: return TY_SET;
    case OBJ_RANGE: return TY_RANGE;
    case OBJ_FILE: return TY_FILE;
    case OBJ_ITER: return TY_ITER;
    case OBJ_GENERATOR: return TY_GENERATOR;
    case OBJ_CLAN: return TY_TYPE;
    case OBJ_BREED: return TY_BREED;
    case OBJ_MODULE: return TY_MODULE;
    case OBJ_ZOOM: return TY_ZOOM;
    case OBJ_FUNCTION:
    case OBJ_NATIVE:
    case OBJ_BOUND: return TY_FUNCTION;
    default: return -1;
    }
}

const char *type_id_name(int id) {
    return id >= 0 && id < TY_COUNT ? TYPE_NAMES[id] : "value";
}

bool value_is_instance(const ObjClan *c, Value v) {
    if (c->builtin_type >= 0) return value_type_id(v) == c->builtin_type;
    if (IS_HANDLE(v)) return AS_HANDLE(v)->clan == c;
    if (!IS_INSTANCE(v)) return false;
    for (const ObjClan *k = AS_INSTANCE(v)->clan; k; k = k->parent)
        if (k == c) return true;
    return false;
}

/* ---- calling a type clan: int(x) float(x) str(x) bool(x) list(x) ... ---- */

#define CONV(name) \
    static bool name(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out)

enum { PARSE_OK, PARSE_BAD, PARSE_BIG };

static int digit_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'z') return c - 'a' + 10;
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    return 99;
}

static bool is_space_char(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

/* Parses optional spaces, a sign, an optional 0x/0b/0o prefix matching the base, digits. */
static int parse_int_text(const char *s, size_t len, int base, int64_t *out) {
    size_t i = 0;
    while (i < len && is_space_char(s[i])) i++;
    while (len > i && is_space_char(s[len - 1])) len--;
    bool neg = false;
    if (i < len && (s[i] == '+' || s[i] == '-')) neg = s[i++] == '-';
    if (i + 1 < len && s[i] == '0') {
        char p = (char)(s[i + 1] | 0x20);
        if ((p == 'x' && base == 16) || (p == 'b' && base == 2) || (p == 'o' && base == 8)) i += 2;
    }
    if (i >= len) return PARSE_BAD;
    uint64_t limit = neg ? (uint64_t)INT64_MAX + 1 : (uint64_t)INT64_MAX, acc = 0;
    bool big = false;
    for (; i < len; i++) {
        int d = digit_value(s[i]);
        if (d >= base) return PARSE_BAD;
        if (!big && acc > (limit - (uint64_t)d) / (uint64_t)base) big = true;
        if (!big) acc = acc * (uint64_t)base + (uint64_t)d;
    }
    if (big) return PARSE_BIG;
    *out = neg ? (int64_t)(0 - acc) : (int64_t)acc;
    return PARSE_OK;
}

static bool turn_error(Interp *I, Value v, const char *into) {
    Buf b;
    buf_init(&b);
    if (!value_repr(I, v, &b)) {
        buf_free(&b);
        return false;
    }
    nya_raise(I, ERR_VALUE, "Can't turn %.*s into %s.", (int)b.len, b.data ? b.data : "", into);
    buf_free(&b);
    return false;
}

CONV(conv_int) {
    BIND("int", 0, "value", "base");
    Value v = a[0];
    if (IS_UNDEF(v)) {
        *out = V_INT(0);
        return true;
    }
    int64_t base = 10;
    if (!IS_UNDEF(a[1])) {
        if (!arg_int(I, "int", "base", a[1], &base)) return false;
        if (!IS_STR(v))
            return nya_raise(I, ERR_TYPE, "int() can only use a base with a str, got %s.",
                             value_type_name(v));
        if (base < 2 || base > 36) return nya_raise(I, ERR_VALUE, "int() base must be between 2 and 36.");
    }
    if (IS_INT(v)) *out = v;
    else if (IS_BOOL(v)) *out = V_INT(v.as.b ? 1 : 0);
    else if (IS_FLOAT(v)) {
        double d = v.as.f;
        if (isnan(d)) return turn_error(I, v, "an int");
        if (d >= 9223372036854775808.0 || d < -9223372036854775808.0)
            return nya_raise(I, ERR_OVERFLOW, "That number is too big to be an int.");
        *out = V_INT((int64_t)d);
    } else if (IS_STR(v)) {
        int64_t r = 0;
        int st = parse_int_text(AS_STR(v)->chars, AS_STR(v)->len, (int)base, &r);
        if (st == PARSE_BAD) return turn_error(I, v, "an int");
        if (st == PARSE_BIG) return nya_raise(I, ERR_OVERFLOW, "That number is too big to be an int.");
        *out = V_INT(r);
    } else {
        return nya_raise(I, ERR_TYPE, "Can't turn %s %s into an int.", article(value_type_name(v)), value_type_name(v));
    }
    return true;
}

CONV(conv_float) {
    BIND("float", 0, "value");
    Value v = a[0];
    if (IS_UNDEF(v)) *out = V_FLOAT(0.0);
    else if (IS_FLOAT(v)) *out = v;
    else if (IS_INT(v)) *out = V_FLOAT((double)v.as.i);
    else if (IS_BOOL(v)) *out = V_FLOAT(v.as.b ? 1.0 : 0.0);
    else if (IS_STR(v)) {
        const char *s = AS_STR(v)->chars;
        size_t len = AS_STR(v)->len;
        while (len > 0 && is_space_char(*s)) s++, len--;
        while (len > 0 && is_space_char(s[len - 1])) len--;
        bool ok = len > 0 && len < 400;
        char tmp[400];
        for (size_t i = 0; ok && i < len; i++) {
            char c = (char)(s[i] | 0x20);
            ok = (s[i] >= '0' && s[i] <= '9') || s[i] == '+' || s[i] == '-' || s[i] == '.' ||
                 c == 'e' || c == 'i' || c == 'n' || c == 'f' || c == 'a' || c == 't' || c == 'y';
        }
        double d = 0;
        if (ok) {
            memcpy(tmp, s, len);
            tmp[len] = '\0';
            char *end;
            d = strtod(tmp, &end);
            ok = end == tmp + len;
        }
        if (!ok) return turn_error(I, v, "a float");
        *out = V_FLOAT(d);
    } else {
        return nya_raise(I, ERR_TYPE, "Can't turn %s %s into a float.", article(value_type_name(v)), value_type_name(v));
    }
    return true;
}

CONV(conv_str) {
    BIND("str", 0, "value");
    if (IS_UNDEF(a[0])) {
        *out = V_OBJ(str_intern(I, "", 0));
        return true;
    }
    if (IS_STR(a[0])) {
        *out = a[0];
        return true;
    }
    Buf b;
    buf_init(&b);
    if (!value_str(I, a[0], &b)) {
        buf_free(&b);
        return false;
    }
    *out = V_OBJ(str_new(I, b.data ? b.data : "", b.len));
    buf_free(&b);
    return true;
}

CONV(conv_bool) {
    BIND("bool", 0, "value");
    *out = V_BOOL(!IS_UNDEF(a[0]) && value_truthy(a[0]));
    return true;
}

CONV(conv_list) {
    BIND("list", 0, "items");
    if (IS_UNDEF(a[0])) {
        *out = V_OBJ(list_new(I, 0));
        return true;
    }
    ObjList *l;
    if (!collect_items(I, a[0], NULL, &l)) return false;
    *out = V_OBJ(l);
    return true;
}

CONV(conv_tuple) {
    BIND("tuple", 0, "items");
    if (IS_UNDEF(a[0])) {
        *out = V_OBJ(tuple_new(I, 0));
        return true;
    }
    ObjList *l;
    if (!collect_items(I, a[0], NULL, &l)) return false;
    ROOT(I, V_OBJ(l));
    ObjTuple *t = tuple_new(I, l->count);
    for (int i = 0; i < l->count; i++) t->items[i] = l->items[i];
    UNROOT(I, 1);
    *out = V_OBJ(t);
    return true;
}

CONV(conv_set) {
    BIND("set", 0, "items");
    ObjSet *s = set_new(I);
    if (IS_UNDEF(a[0])) {
        *out = V_OBJ(s);
        return true;
    }
    ROOT(I, V_OBJ(s));
    ObjList *l;
    bool ok = collect_items(I, a[0], NULL, &l);
    if (ok) {
        ROOT(I, V_OBJ(l));
        for (int i = 0; i < l->count && ok; i++) ok = table_set(I, &s->t, l->items[i], V_VOID);
        UNROOT(I, 1);
    }
    UNROOT(I, 1);
    if (ok) *out = V_OBJ(s);
    return ok;
}

CONV(conv_dict) {
    if (argc > 1) return nya_raise(I, ERR_TYPE, "dict() takes at most 1 argument but got %d.", argc);
    ObjDict *d = dict_new(I);
    ROOT(I, V_OBJ(d));
    bool ok = true;
    if (argc == 1) {
        Value src = argv[0];
        if (IS_DICT(src)) {
            Table *t = &AS_DICT(src)->t;
            for (int i = 0; i < t->count && ok; i++)
                if (!t->entries[i].deleted)
                    ok = table_set(I, &d->t, t->entries[i].key, t->entries[i].value);
        } else {
            ObjList *l;
            ok = collect_items(I, src, NULL, &l);
            if (ok) {
                ROOT(I, V_OBJ(l));
                for (int i = 0; i < l->count && ok; i++) {
                    Value p = l->items[i];
                    Value *kv = IS_LIST(p) ? AS_LIST(p)->items : IS_TUPLE(p) ? AS_TUPLE(p)->items : NULL;
                    int n = IS_LIST(p) ? AS_LIST(p)->count : IS_TUPLE(p) ? AS_TUPLE(p)->count : -1;
                    if (n < 0)
                        ok = nya_raise(I, ERR_TYPE, "dict() needs pairs like [key, value], got %s.",
                                       value_type_name(p));
                    else if (n != 2)
                        ok = nya_raise(I, ERR_VALUE, "dict() needs pairs with exactly 2 items, got %d.", n);
                    else ok = table_set(I, &d->t, kv[0], kv[1]);
                }
                UNROOT(I, 1);
            }
        }
    }
    if (ok && kwargs) {
        for (int i = 0; i < kwargs->t.count && ok; i++)
            if (!kwargs->t.entries[i].deleted)
                ok = table_set(I, &d->t, kwargs->t.entries[i].key, kwargs->t.entries[i].value);
    }
    UNROOT(I, 1);
    if (ok) *out = V_OBJ(d);
    return ok;
}

CONV(conv_range) {
    if (kwargs && kwargs->t.live > 0)
        return nya_raise(I, ERR_TYPE, "range() doesn't take keyword arguments.");
    if (argc < 1 || argc > 3)
        return nya_raise(I, ERR_TYPE, "range() takes 1 to 3 arguments but got %d.", argc);
    if (argc == 1) return range_make(I, V_INT(0), argv[0], V_VOID, true, out);
    return range_make(I, argv[0], argv[1], argc == 3 ? argv[2] : V_VOID, true, out);
}

bool type_is_callable(const ObjClan *c) {
    switch (c->builtin_type) {
    case TY_INT: case TY_FLOAT: case TY_STR: case TY_BOOL: case TY_LIST: case TY_TUPLE:
    case TY_DICT: case TY_SET: case TY_RANGE: return true;
    default: return false;
    }
}

bool type_call(Interp *I, ObjClan *c, int argc, Value *argv, ObjDict *kwargs, Value *out) {
    static const NativeFn fns[TY_COUNT] = {
        [TY_INT] = conv_int, [TY_FLOAT] = conv_float, [TY_STR] = conv_str, [TY_BOOL] = conv_bool,
        [TY_LIST] = conv_list, [TY_TUPLE] = conv_tuple, [TY_DICT] = conv_dict, [TY_SET] = conv_set,
        [TY_RANGE] = conv_range};
    return fns[c->builtin_type](I, V_VOID, argc, argv, kwargs, out);
}
