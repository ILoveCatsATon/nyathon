/* Object constructors, hashing, equality and truthiness. */
#include "object.h"

#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "call.h"
#include "breed.h"
#include "clan.h"
#include "common.h"
#include "coroutine.h"
#include "errors.h"
#include "gc.h"
#include "handle.h"
#include "table.h"
#include "ustr.h"
#include "zoom.h"

#define EQ_MAX_DEPTH 200

/* ---- strings ---- */

uint64_t str_hash_bytes(const char *s, size_t len) {
    uint64_t h = 14695981039346656037ULL; /* FNV-1a 64 */
    for (size_t i = 0; i < len; i++) {
        h ^= (unsigned char)s[i];
        h *= 1099511628211ULL;
    }
    return h;
}

ObjStr *str_new(Interp *I, const char *s, size_t len) {
    ObjStr *o = (ObjStr *)gc_alloc_obj(I, size_add(size_add(sizeof(ObjStr), len), 1), OBJ_STR);
    /* One pass: copy + FNV-1a (same function as str_hash_bytes) + OR of the bytes. All-ASCII,
     * the common case, needs no utf8_count; anything else still takes the old utf8_count path. */
    uint64_t h = 14695981039346656037ULL;
    unsigned char hi = 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        o->chars[i] = (char)c;
        hi |= c;
        h ^= c;
        h *= 1099511628211ULL;
    }
    o->chars[len] = '\0';
    o->len = len;
    o->hash = h;
    if (hi < 0x80) {
        o->ncp = len;
        o->ascii = true;
    } else {
        o->ncp = utf8_count(s, len, &o->ascii);
    }
    return o;
}

ObjStr *str_intern(Interp *I, const char *s, size_t len) {
    uint64_t h = str_hash_bytes(s, len);
    Value *found = table_get_str(&I->interned, s, len, h);
    if (found) return AS_STR(*found);
    ObjStr *o = str_new(I, s, len);
    Value v = V_OBJ(o);
    table_set(I, &I->interned, v, v); /* roots the key itself; str keys can't fail */
    return o;
}

/* ---- containers ---- */

ObjList *list_new(Interp *I, int cap) {
    ObjList *l = (ObjList *)gc_alloc_obj(I, sizeof(ObjList), OBJ_LIST);
    if (cap > 0) {
        ROOT(I, V_OBJ(l));
        l->items = gc_realloc(I, NULL, 0, size_mul((size_t)cap, sizeof(Value)));
        l->cap = cap;
        UNROOT(I, 1);
    }
    return l;
}

void list_push(Interp *I, ObjList *l, Value v) {
    if (l->count == l->cap) {
        if (l->cap > INT_MAX / 2) buf_oom();
        int ncap = l->cap < 8 ? 8 : l->cap * 2;
        ROOT(I, V_OBJ(l));
        ROOT(I, v);
        Value *items = gc_realloc(I, l->items, (size_t)l->cap * sizeof(Value),
                                  size_mul((size_t)ncap, sizeof(Value)));
        UNROOT(I, 2);
        l->items = items;
        l->cap = ncap;
    }
    l->items[l->count++] = v;
}

ObjTuple *tuple_new(Interp *I, int count) {
    NYA_ASSERT(count >= 0);
    size_t size = size_add(sizeof(ObjTuple), size_mul((size_t)count, sizeof(Value)));
    ObjTuple *t = (ObjTuple *)gc_alloc_obj(I, size, OBJ_TUPLE);
    t->count = count;
    for (int i = 0; i < count; i++) t->items[i] = V_VOID;
    return t;
}

ObjDict *dict_new(Interp *I) {
    ObjDict *d = (ObjDict *)gc_alloc_obj(I, sizeof(ObjDict), OBJ_DICT);
    table_init(&d->t);
    return d;
}

ObjSet *set_new(Interp *I) {
    ObjSet *s = (ObjSet *)gc_alloc_obj(I, sizeof(ObjSet), OBJ_SET);
    table_init(&s->t);
    return s;
}

ObjRange *range_new(Interp *I, int64_t start, int64_t end, int64_t step, bool exclusive) {
    ObjRange *r = (ObjRange *)gc_alloc_obj(I, sizeof(ObjRange), OBJ_RANGE);
    r->start = start;
    r->end = end;
    r->step = step;
    r->exclusive = exclusive;
    return r;
}

ObjEnv *env_new(Interp *I, ObjEnv *parent, int count) {
    NYA_ASSERT(count >= 0);
    size_t size = size_add(sizeof(ObjEnv), size_mul((size_t)count, sizeof(Value)));
    ROOT(I, parent ? V_OBJ(parent) : V_VOID);
    ObjEnv *e = (ObjEnv *)gc_alloc_obj(I, size, OBJ_ENV);
    UNROOT(I, 1);
    e->parent = parent;
    e->count = count;
    for (int i = 0; i < count; i++) e->slots[i] = V_UNDEF;
    return e;
}

ObjNative *native_new(Interp *I, const char *name, NativeFn fn, int min_args, int max_args) {
    ObjNative *n = (ObjNative *)gc_alloc_obj(I, sizeof(ObjNative), OBJ_NATIVE);
    n->name = name;
    n->fn = fn;
    n->min_args = min_args;
    n->max_args = max_args;
    return n;
}

ObjClan *clan_new(Interp *I, ObjStr *name, ObjClan *parent) {
    ROOT(I, name ? V_OBJ(name) : V_VOID);
    ROOT(I, parent ? V_OBJ(parent) : V_VOID);
    ObjClan *c = (ObjClan *)gc_alloc_obj(I, sizeof(ObjClan), OBJ_CLAN);
    UNROOT(I, 2);
    c->name = name;
    c->parent = parent;
    table_init(&c->methods);
    table_init(&c->attrs);
    table_init(&c->fixed);
    c->builtin_type = -1;
    c->module = I->module;
    return c;
}

ObjInstance *instance_new(Interp *I, ObjClan *clan) {
    ROOT(I, clan ? V_OBJ(clan) : V_VOID);
    ObjInstance *n = (ObjInstance *)gc_alloc_obj(I, sizeof(ObjInstance), OBJ_INSTANCE);
    UNROOT(I, 1);
    n->clan = clan;
    table_init(&n->fields);
    return n;
}

ObjProperty *property_new(Interp *I, ObjStr *name, Value getter) {
    ROOT(I, V_OBJ(name));
    ROOT(I, getter);
    ObjProperty *p = (ObjProperty *)gc_alloc_obj(I, sizeof(ObjProperty), OBJ_PROPERTY);
    UNROOT(I, 2);
    p->name = name;
    p->getter = getter;
    p->setter = V_VOID;
    return p;
}

/* ---- hashing ---- */

static uint64_t mix64(uint64_t x) { /* splitmix64 finalizer */
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

static uint64_t combine(uint64_t h, uint64_t x) {
    return mix64(h ^ (x + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2)));
}

static const char *type_name(Value v) {
    if (!IS_OBJ(v)) return "value";
    switch (v.as.obj->type) {
    case OBJ_LIST: return "list";
    case OBJ_DICT: return "dict";
    case OBJ_SET: return "set";
    default: return "object";
    }
}

/* A float that holds an exact int64 value; used so 1 == 1.0 hash alike. */
static bool float_is_int64(double f, int64_t *out) {
    if (!(f >= -9223372036854775808.0 && f < 9223372036854775808.0)) return false;
    if (f != floor(f)) return false;
    *out = (int64_t)f;
    return true;
}

static uint64_t hash_int(int64_t i) { return mix64((uint64_t)i); }

static uint64_t hash_ptr(const void *p) { return mix64((uint64_t)(uintptr_t)p); }

static bool hash_rec(Interp *I, Value v, uint64_t *out, int depth) {
    if (depth > 0 && stack_low(I)) return recursion_error(I); /* nested only: error raising hashes/compares at depth 0 */
    switch (v.type) {
    case VAL_UNDEF: *out = mix64(0x1001); return true;
    case VAL_VOID: *out = mix64(0x1002); return true;
    case VAL_BOOL: *out = mix64(v.as.b ? 0x1004 : 0x1003); return true;
    case VAL_INT: *out = hash_int(v.as.i); return true;
    case VAL_FLOAT: {
        int64_t i;
        if (float_is_int64(v.as.f, &i)) {
            *out = hash_int(i);
        } else {
            uint64_t bits;
            memcpy(&bits, &v.as.f, sizeof bits);
            *out = mix64(bits ^ 0x7ff0000000000000ULL);
        }
        return true;
    }
    case VAL_OBJ: break;
    }
    Obj *o = v.as.obj;
    switch (o->type) {
    case OBJ_STR: *out = ((ObjStr *)o)->hash; return true;
    case OBJ_TUPLE: {
        if (depth > EQ_MAX_DEPTH)
            return nya_raise(I, ERR_RECURSION, "maximum recursion depth exceeded in hash");
        ObjTuple *t = (ObjTuple *)o;
        uint64_t h = mix64(0x2001 + (uint64_t)t->count);
        for (int i = 0; i < t->count; i++) {
            uint64_t ih;
            if (!hash_rec(I, t->items[i], &ih, depth + 1)) return false;
            h = combine(h, ih);
        }
        *out = h;
        return true;
    }
    case OBJ_RANGE: {
        ObjRange *r = (ObjRange *)o;
        uint64_t h = mix64(0x2002);
        h = combine(h, hash_int(r->start));
        h = combine(h, hash_int(r->end));
        h = combine(h, hash_int(r->step));
        *out = combine(h, r->exclusive ? 1 : 0);
        return true;
    }
    case OBJ_BOUND: {
        ObjBound *b = (ObjBound *)o;
        uint64_t hs = IS_OBJ(b->self) ? hash_ptr(b->self.as.obj) : 0;
        uint64_t hm = IS_OBJ(b->method) ? hash_ptr(b->method.as.obj) : 0;
        *out = combine(combine(mix64(0x2003), hs), hm);
        return true;
    }
    case OBJ_INSTANCE: {
        ObjInstance *inst = (ObjInstance *)o;
        int hk = hook_hash(I, v, out); /* a user `hash` wins (it can run code: v is rooted by the entry point) */
        if (hk) return hk > 0;
        if (!I->hooks_off && hook_lookup(v, "operator ==", NULL))
            return nya_raise(I, ERR_TYPE, "%s defines 'operator ==' but no 'hash' method, so it can't be a dict key or set item.",
                             inst->clan->name->chars);
        if (!inst->clan->is_data) {
            *out = hash_ptr(o);
            return true;
        }
        if (depth > EQ_MAX_DEPTH)
            return nya_raise(I, ERR_RECURSION, "maximum recursion depth exceeded in hash");
        uint64_t h = combine(mix64(0x2004), hash_ptr(inst->clan));
        for (int i = 0; i < inst->clan->nfields; i++) {
            const ClanField *fd = &inst->clan->fields[i];
            Value *fv = table_get_str(&inst->fields, fd->name->chars, fd->name->len, fd->name->hash);
            uint64_t ih = mix64(0x1001);
            if (fv) { /* copy and root: a field's own hash hook may change this instance */
                Value fval = *fv;
                ROOT(I, fval);
                bool ok = hash_rec(I, fval, &ih, depth + 1);
                UNROOT(I, 1);
                if (!ok) return false;
            }
            h = combine(h, ih);
        }
        *out = h;
        return true;
    }
    case OBJ_VARIANT: { /* a payload value: breed, variant and fields; units and constructors are singletons */
        ObjVariant *vr = (ObjVariant *)o;
        if (vr->is_ctor || vr->nfields == 0) {
            *out = hash_ptr(o);
            return true;
        }
        if (depth > EQ_MAX_DEPTH)
            return nya_raise(I, ERR_RECURSION, "maximum recursion depth exceeded in hash");
        uint64_t h = combine(combine(mix64(0x2005), hash_ptr(vr->breed)), hash_int(vr->index));
        for (int i = 0; i < vr->nfields; i++) { /* immutable, and rooted through vr */
            uint64_t ih;
            if (!hash_rec(I, vr->fields[i], &ih, depth + 1)) return false;
            h = combine(h, ih);
        }
        *out = h;
        return true;
    }
    case OBJ_LIST:
    case OBJ_DICT:
    case OBJ_SET:
        return nya_raise(I, ERR_TYPE, "unhashable type: '%s'", type_name(v));
    default:
        *out = hash_ptr(o);
        return true;
    }
}

/* Hash and equality can run user code (hash hooks): the arguments are rooted here, and every
 * container walk below re-reads the container each step and roots the item it works on. */
bool value_hash(Interp *I, Value v, uint64_t *out) {
    if (!IS_OBJ(v) || IS_STR(v)) return hash_rec(I, v, out, 0);
    ROOT(I, v);
    bool ok = hash_rec(I, v, out, 0);
    UNROOT(I, 1);
    return ok;
}

/* ---- equality ---- */

static bool int_float_eq(int64_t i, double f) {
    int64_t fi;
    return float_is_int64(f, &fi) && fi == i;
}

static bool same_value(Value a, Value b) { /* raw identity */
    if (a.type != b.type) return false;
    switch (a.type) {
    case VAL_UNDEF:
    case VAL_VOID: return true;
    case VAL_BOOL: return a.as.b == b.as.b;
    case VAL_INT: return a.as.i == b.as.i;
    case VAL_FLOAT: return a.as.f == b.as.f;
    case VAL_OBJ: return a.as.obj == b.as.obj;
    }
    return false;
}

static bool equal_rec(Interp *I, Value a, Value b, bool *eq, int depth);

static void seq_parts(Obj *o, Value **items, int *n) {
    if (o->type == OBJ_LIST) {
        *items = ((ObjList *)o)->items;
        *n = ((ObjList *)o)->count;
    } else {
        *items = ((ObjTuple *)o)->items;
        *n = ((ObjTuple *)o)->count;
    }
}

/* Item-wise equality of two lists or two tuples of the same length. User code run by an item
 * comparison may change a list: re-read it every step and root the pair being compared. */
static bool equal_items(Interp *I, Obj *x, Obj *y, bool *eq, int depth) {
    for (int i = 0;; i++) {
        Value *xi, *yi;
        int xn, yn;
        seq_parts(x, &xi, &xn);
        seq_parts(y, &yi, &yn);
        if (i >= xn || i >= yn) {
            *eq = xn == yn;
            return true;
        }
        Value p = xi[i], q = yi[i];
        ROOT(I, p);
        ROOT(I, q);
        bool e;
        bool ok = equal_rec(I, p, q, &e, depth + 1);
        UNROOT(I, 2);
        if (!ok) return false;
        if (!e) {
            *eq = false;
            return true;
        }
    }
}

static bool equal_rec(Interp *I, Value a, Value b, bool *eq, int depth) {
    if (depth > 0 && stack_low(I)) return recursion_error(I); /* nested only: error raising hashes/compares at depth 0 */
    if (IS_OBJ(a) && IS_OBJ(b) && a.as.obj == b.as.obj) { /* identity first */
        *eq = true;
        return true;
    }
    if (depth > EQ_MAX_DEPTH)
        return nya_raise(I, ERR_RECURSION, "maximum recursion depth exceeded in comparison");
    if (IS_INSTANCE(a) || IS_INSTANCE(b)) { /* a user `operator ==` (left first, then right) */
        int h = hook_equal(I, a, b, eq);
        if (h) return h > 0;
    }

    if (IS_INT(a) && IS_INT(b)) { *eq = a.as.i == b.as.i; return true; }
    if (IS_FLOAT(a) && IS_FLOAT(b)) { *eq = a.as.f == b.as.f; return true; }
    if (IS_INT(a) && IS_FLOAT(b)) { *eq = int_float_eq(a.as.i, b.as.f); return true; }
    if (IS_FLOAT(a) && IS_INT(b)) { *eq = int_float_eq(b.as.i, a.as.f); return true; }
    if (!IS_OBJ(a) || !IS_OBJ(b)) {
        *eq = same_value(a, b);
        return true;
    }

    Obj *x = a.as.obj, *y = b.as.obj;
    if (x->type != y->type) { *eq = false; return true; }
    switch (x->type) {
    case OBJ_STR: {
        ObjStr *s = (ObjStr *)x, *t = (ObjStr *)y;
        *eq = s->len == t->len && s->hash == t->hash &&
              memcmp(s->chars, t->chars, s->len) == 0;
        return true;
    }
    case OBJ_LIST: {
        ObjList *s = (ObjList *)x, *t = (ObjList *)y;
        if (s->count != t->count) { *eq = false; return true; }
        return equal_items(I, x, y, eq, depth);
    }
    case OBJ_TUPLE: {
        ObjTuple *s = (ObjTuple *)x, *t = (ObjTuple *)y;
        if (s->count != t->count) { *eq = false; return true; }
        return equal_items(I, x, y, eq, depth);
    }
    case OBJ_RANGE: {
        ObjRange *s = (ObjRange *)x, *t = (ObjRange *)y;
        *eq = s->start == t->start && s->end == t->end && s->step == t->step &&
              s->exclusive == t->exclusive;
        return true;
    }
    case OBJ_BOUND: {
        ObjBound *s = (ObjBound *)x, *t = (ObjBound *)y;
        *eq = same_value(s->self, t->self) && same_value(s->method, t->method);
        return true;
    }
    case OBJ_INSTANCE: {
        ObjInstance *s = (ObjInstance *)x, *t = (ObjInstance *)y;
        if (s->clan != t->clan || !s->clan->is_data) { *eq = false; return true; }
        for (int i = 0; i < s->clan->nfields; i++) {
            const ClanField *fd = &s->clan->fields[i];
            Value *a1 = table_get_str(&s->fields, fd->name->chars, fd->name->len, fd->name->hash);
            Value *b1 = table_get_str(&t->fields, fd->name->chars, fd->name->len, fd->name->hash);
            if (!a1 || !b1) {
                if (a1 != b1) { *eq = false; return true; }
                continue;
            }
            bool e;
            Value av = *a1, bv = *b1; /* copies: a field's own hook may change these instances */
            ROOT(I, av);
            ROOT(I, bv);
            bool ok = equal_rec(I, av, bv, &e, depth + 1);
            UNROOT(I, 2);
            if (!ok) return false;
            if (!e) { *eq = false; return true; }
        }
        *eq = true;
        return true;
    }
    case OBJ_VARIANT: { /* identity was handled above, so units and constructors differ */
        ObjVariant *s = (ObjVariant *)x, *t = (ObjVariant *)y;
        if (s->is_ctor || t->is_ctor || s->breed != t->breed || s->index != t->index ||
            s->nfields != t->nfields || s->nfields == 0) {
            *eq = false;
            return true;
        }
        for (int i = 0; i < s->nfields; i++) { /* fields never change: rooted through s and t */
            bool e;
            if (!equal_rec(I, s->fields[i], t->fields[i], &e, depth + 1)) return false;
            if (!e) {
                *eq = false;
                return true;
            }
        }
        *eq = true;
        return true;
    }
    case OBJ_DICT:
    case OBJ_SET: {
        bool is_dict = x->type == OBJ_DICT;
        Table *s = is_dict ? &((ObjDict *)x)->t : &((ObjSet *)x)->t;
        Table *t = is_dict ? &((ObjDict *)y)->t : &((ObjSet *)y)->t;
        if (s->live != t->live) { *eq = false; return true; }
        /* a hash hook run by table_get may change either table: copy the entry, root it, and
         * re-read count/entries every step (x and y are rooted by the entry point) */
        for (int i = 0; i < s->count; i++) {
            if (s->entries[i].deleted) continue;
            Value key = s->entries[i].key, val = s->entries[i].value, other;
            bool found;
            ROOT(I, key);
            ROOT(I, val);
            bool ok = table_get(I, t, key, &other, &found);
            if (ok && found && is_dict) {
                bool e;
                ROOT(I, other);
                ok = equal_rec(I, val, other, &e, depth + 1);
                UNROOT(I, 1);
                if (ok && !e) found = false;
            }
            UNROOT(I, 2);
            if (!ok) return false;
            if (!found) { *eq = false; return true; }
        }
        *eq = true;
        return true;
    }
    default:
        *eq = false; /* identity already handled above */
        return true;
    }
}

bool value_equal(Interp *I, Value a, Value b, bool *eq) {
    if (!IS_OBJ(a) && !IS_OBJ(b)) return equal_rec(I, a, b, eq, 0);
    ROOT(I, a);
    ROOT(I, b);
    bool ok = equal_rec(I, a, b, eq, 0);
    UNROOT(I, 2);
    return ok;
}

/* ---- truthiness ---- */

bool value_truthy(Value v) {
    switch (v.type) {
    case VAL_UNDEF:
    case VAL_VOID: return false;
    case VAL_BOOL: return v.as.b;
    case VAL_INT: return v.as.i != 0;
    case VAL_FLOAT: return v.as.f != 0.0;
    case VAL_OBJ: break;
    }
    Obj *o = v.as.obj;
    switch (o->type) {
    case OBJ_STR: return ((ObjStr *)o)->len > 0;
    case OBJ_LIST: return ((ObjList *)o)->count > 0;
    case OBJ_TUPLE: return ((ObjTuple *)o)->count > 0;
    case OBJ_DICT: return ((ObjDict *)o)->t.live > 0;
    case OBJ_SET: return ((ObjSet *)o)->t.live > 0;
    case OBJ_RANGE: {
        ObjRange *r = (ObjRange *)o;
        if (r->step > 0) return r->exclusive ? r->start < r->end : r->start <= r->end;
        if (r->step < 0) return r->exclusive ? r->start > r->end : r->start >= r->end;
        return false;
    }
    default: return true;
    }
}

/* ---- display ---- */

#define REPR_MAX_DEPTH 200

const char *article(const char *word) {
    return word && word[0] && strchr("aeiouAEIOU", word[0]) ? "an" : "a";
}

const char *value_type_name(Value v) {
    switch (v.type) {
    case VAL_UNDEF: return "undefined";
    case VAL_VOID: return "void";
    case VAL_BOOL: return "bool";
    case VAL_INT: return "int";
    case VAL_FLOAT: return "float";
    case VAL_OBJ: break;
    }
    switch (v.as.obj->type) {
    case OBJ_STR: return "str";
    case OBJ_LIST: return "list";
    case OBJ_TUPLE: return "tuple";
    case OBJ_DICT: return "dict";
    case OBJ_SET: return "set";
    case OBJ_RANGE: return "range";
    case OBJ_FUNCTION: return "function";
    case OBJ_NATIVE: return "function";
    case OBJ_BOUND: return "method";
    case OBJ_PROPERTY: return "property";
    case OBJ_BREED: return "breed";
    case OBJ_MODULE: return "module";
    case OBJ_HANDLE: return ((ObjHandle *)v.as.obj)->clan->name->chars;
    case OBJ_ZOOM: return "zoom";
    case OBJ_VARIANT: return ((ObjVariant *)v.as.obj)->is_ctor ? "variant" : ((ObjVariant *)v.as.obj)->breed->name->chars;
    case OBJ_CLAN: return "type";
    case OBJ_INSTANCE: return ((ObjInstance *)v.as.obj)->clan->name->chars;
    case OBJ_FILE: return "file";
    case OBJ_ITER: return "iterator";
    case OBJ_GENERATOR: return "generator";
    case OBJ_ENV:
    case OBJ_CODE: return "internal";
    }
    return "object";
}

static void repr_str(const ObjStr *s, Buf *out) {
    buf_append(out, "\"", 1);
    for (size_t i = 0; i < s->len; i++) {
        unsigned char c = (unsigned char)s->chars[i];
        switch (c) {
        case '\n': buf_append(out, "\\n", 2); break;
        case '\t': buf_append(out, "\\t", 2); break;
        case '\r': buf_append(out, "\\r", 2); break;
        case '\\': buf_append(out, "\\\\", 2); break;
        case '"': buf_append(out, "\\\"", 2); break;
        default:
            if (c < 0x20 || c == 0x7f) buf_appendf(out, "\\x%02X", c);
            else buf_append(out, (const char *)&c, 1);
        }
    }
    buf_append(out, "\"", 1);
}

typedef struct {
    Obj *stack[REPR_MAX_DEPTH];
    int depth;
} ReprCtx;

static bool repr_rec(Interp *I, Value v, Buf *out, ReprCtx *c);

static const char *callable_name(Value f) {
    if (IS_FUNCTION(f)) {
        ObjFunction *fn = AS_FUNCTION(f);
        return fn->name ? fn->name->chars : NULL;
    }
    if (IS_NATIVE(f)) return AS_NATIVE(f)->name;
    return NULL;
}

/* Item reprs. A user `to_string` run by an item may change the container: the container is
 * rooted by repr_container, and its count/items are re-read on every step. */
static bool repr_items(Interp *I, Obj *o, Buf *out, ReprCtx *c) {
    for (int i = 0;; i++) {
        Value *items;
        int n;
        if (o->type == OBJ_LIST) {
            items = ((ObjList *)o)->items;
            n = ((ObjList *)o)->count;
        } else {
            items = ((ObjTuple *)o)->items;
            n = ((ObjTuple *)o)->count;
        }
        if (i >= n) return true;
        if (i) buf_append(out, ", ", 2);
        Value v = items[i];
        ROOT(I, v);
        bool ok = repr_rec(I, v, out, c);
        UNROOT(I, 1);
        if (!ok) return false;
    }
}

static bool repr_table(Interp *I, Obj *o, Buf *out, ReprCtx *c) {
    bool dict = o->type == OBJ_DICT;
    Table *t = dict ? &((ObjDict *)o)->t : &((ObjSet *)o)->t;
    if (!dict && t->live == 0) {
        buf_append(out, "set()", 5);
        return true;
    }
    buf_append(out, "{", 1);
    bool first = true, ok = true;
    for (int i = 0; ok && i < t->count; i++) {
        if (t->entries[i].deleted) continue;
        Value k = t->entries[i].key, v = t->entries[i].value;
        if (!first) buf_append(out, ", ", 2);
        first = false;
        ROOT(I, k);
        ROOT(I, v);
        ok = repr_rec(I, k, out, c);
        if (ok && dict) {
            buf_append(out, ": ", 2);
            ok = repr_rec(I, v, out, c);
        }
        UNROOT(I, 2);
    }
    buf_append(out, "}", 1);
    return ok;
}

static bool repr_data_fields(Interp *I, ObjInstance *inst, Buf *out, ReprCtx *c) {
    ObjClan *k = inst->clan;
    buf_appendf(out, "%s(", k->name->chars);
    bool first = true, ok = true;
    for (int i = 0; ok && i < k->nfields; i++) {
        const ClanField *fd = &k->fields[i];
        Value *vp = table_get_str(&inst->fields, fd->name->chars, fd->name->len, fd->name->hash);
        if (!vp) continue; /* declared but never given a value */
        Value v = *vp;
        if (!first) buf_append(out, ", ", 2);
        first = false;
        buf_appendf(out, "%s=", fd->name->chars);
        ROOT(I, v);
        ok = repr_rec(I, v, out, c);
        UNROOT(I, 1);
    }
    buf_append(out, ")", 1);
    return ok;
}

static bool repr_variant_fields(Interp *I, ObjVariant *vr, Buf *out, ReprCtx *c) {
    const BreedVariant *bv = &vr->breed->variants[vr->index];
    buf_appendf(out, "%s.%s(", vr->breed->name->chars, bv->name->chars);
    bool ok = true;
    for (int i = 0; ok && i < vr->nfields; i++) {
        if (i) buf_append(out, ", ", 2);
        buf_appendf(out, "%s=", bv->field_names[i]->chars);
        ok = repr_rec(I, vr->fields[i], out, c);
    }
    buf_append(out, ")", 1);
    return ok;
}

static bool repr_container(Interp *I, Obj *o, Buf *out, ReprCtx *c) {
    if (c->depth > 0 && stack_low(I)) return recursion_error(I); /* nested only: error raising hashes/compares at depth 0 */
    const char *cyc = o->type == OBJ_LIST ? "[...]" : o->type == OBJ_TUPLE ? "(...)" : "{...}";
    for (int i = 0; i < c->depth; i++)
        if (c->stack[i] == o) {
            if (o->type == OBJ_INSTANCE) buf_appendf(out, "%s(...)", ((ObjInstance *)o)->clan->name->chars);
            else if (o->type == OBJ_VARIANT) {
                ObjVariant *vr = (ObjVariant *)o;
                buf_appendf(out, "%s.%s(...)", vr->breed->name->chars, vr->breed->variants[vr->index].name->chars);
            }
            else buf_append(out, cyc, 5);
            return true;
        }
    if (c->depth >= REPR_MAX_DEPTH)
        return nya_raise(I, ERR_RECURSION, "Too much nesting while printing a value.");
    c->stack[c->depth++] = o;
    ROOT(I, V_OBJ(o)); /* items may run user code that drops the last other reference */
    bool ok;
    if (o->type == OBJ_VARIANT) {
        ok = repr_variant_fields(I, (ObjVariant *)o, out, c);
    } else if (o->type == OBJ_INSTANCE) {
        ok = repr_data_fields(I, (ObjInstance *)o, out, c);
    } else if (o->type == OBJ_LIST) {
        buf_append(out, "[", 1);
        ok = repr_items(I, o, out, c);
        buf_append(out, "]", 1);
    } else if (o->type == OBJ_TUPLE) {
        ObjTuple *t = (ObjTuple *)o;
        buf_append(out, "(", 1);
        ok = repr_items(I, o, out, c);
        if (t->count == 1) buf_append(out, ",", 1);
        buf_append(out, ")", 1);
    } else {
        ok = repr_table(I, o, out, c);
    }
    UNROOT(I, 1);
    c->depth--;
    return ok;
}

static bool repr_rec(Interp *I, Value v, Buf *out, ReprCtx *c) {
    switch (v.type) {
    case VAL_UNDEF: buf_append(out, "<undefined>", 11); return true;
    case VAL_VOID: buf_append(out, "void", 4); return true;
    case VAL_BOOL:
        if (v.as.b) buf_append(out, "awake", 5);
        else buf_append(out, "asleep", 6);
        return true;
    case VAL_INT: buf_appendf(out, "%lld", (long long)v.as.i); return true;
    case VAL_FLOAT: {
        char tmp[32];
        format_float_repr(v.as.f, tmp, sizeof tmp);
        buf_append(out, tmp, strlen(tmp));
        return true;
    }
    case VAL_OBJ: break;
    }
    Obj *o = v.as.obj;
    switch (o->type) {
    case OBJ_STR: repr_str((ObjStr *)o, out); return true;
    case OBJ_RANGE: {
        ObjRange *r = (ObjRange *)o;
        buf_appendf(out, "%lld%s%lld", (long long)r->start, r->exclusive ? "..<" : "..",
                    (long long)r->end);
        int64_t def = r->start <= r->end ? 1 : -1;
        if (r->step != def) buf_appendf(out, " by %lld", (long long)r->step);
        return true;
    }
    case OBJ_LIST:
    case OBJ_TUPLE:
    case OBJ_DICT:
    case OBJ_SET: return repr_container(I, o, out, c);
    case OBJ_FUNCTION: {
        ObjFunction *fn = (ObjFunction *)o;
        if (fn->name) buf_appendf(out, "<think %s>", fn->name->chars);
        else buf_append(out, "<kitten>", 8);
        return true;
    }
    case OBJ_NATIVE: buf_appendf(out, "<built-in %s>", ((ObjNative *)o)->name); return true;
    case OBJ_BOUND: {
        const char *n = callable_name(((ObjBound *)o)->method);
        buf_appendf(out, "<bound method %s>", n ? n : "?");
        return true;
    }
    case OBJ_CLAN: buf_appendf(out, "<type %s>", ((ObjClan *)o)->name->chars); return true;
    case OBJ_PROPERTY:
        buf_appendf(out, "<property %s>", ((ObjProperty *)o)->name->chars);
        return true;
    case OBJ_INSTANCE: {
        ObjInstance *inst = (ObjInstance *)o;
        int hk = hook_to_string(I, v, out); /* a user to_string wins over every default form */
        if (hk) return hk > 0;
        if (I->error_clans[0] && clan_is_error(I, inst->clan)) { /* "ValueError: bad" */
            Value *m = table_get_str(&inst->fields, "message", 7, str_hash_bytes("message", 7));
            buf_appendf(out, "%s: %s", inst->clan->name->chars,
                        m && IS_STR(*m) ? AS_STR(*m)->chars : "");
            return true;
        }
        if (inst->clan->is_data) return repr_container(I, o, out, c);
        buf_appendf(out, "<%s instance>", inst->clan->name->chars);
        return true;
    }
    case OBJ_BREED: buf_appendf(out, "<breed %s>", ((ObjBreed *)o)->name->chars); return true;
    case OBJ_MODULE: buf_appendf(out, "<module %s>", ((ObjModule *)o)->name->chars); return true;
    case OBJ_HANDLE: {
        /* Every handle goes through the same cycle/depth guard as the containers. */
        if (c->depth > 0 && stack_low(I)) return recursion_error(I);
        for (int i = 0; i < c->depth; i++)
            if (c->stack[i] == o) {
                buf_appendf(out, "%s(...)", ((ObjHandle *)o)->clan->name->chars);
                return true;
            }
        if (c->depth >= REPR_MAX_DEPTH)
            return nya_raise(I, ERR_RECURSION, "Too much nesting while printing a value.");
        c->stack[c->depth++] = o;
        ROOT(I, V_OBJ(o));
        void *saved = I->repr_cur;
        I->repr_cur = c;
        bool ok = handle_repr(I, (ObjHandle *)o, out);
        I->repr_cur = saved;
        UNROOT(I, 1);
        c->depth--;
        return ok;
    }
    case OBJ_VARIANT: {
        ObjVariant *vr = (ObjVariant *)o;
        if (vr->is_ctor || vr->nfields == 0) {
            buf_append(out, vr->is_ctor ? "<variant " : "", vr->is_ctor ? 9 : 0);
            variant_qualified_name(vr, out);
            if (vr->is_ctor) buf_append(out, ">", 1);
            return true;
        }
        return repr_container(I, o, out, c);
    }
    case OBJ_FILE: buf_appendf(out, "<file '%s'>", ((ObjFile *)o)->path->chars); return true;
    case OBJ_ZOOM:
        buf_appendf(out, "<zoom %s>", ((ObjZoom *)o)->fn->decl->as.func.name);
        return true;
    case OBJ_GENERATOR:
        buf_appendf(out, "<generator %s>", ((ObjGenerator *)o)->name);
        return true;
    case OBJ_ENV:
    case OBJ_CODE:
    case OBJ_ITER: buf_append(out, "<iterator>", 10); return true;
    }
    return true;
}

bool value_repr(Interp *I, Value v, Buf *out) {
    ReprCtx *c = malloc(sizeof *c);
    if (!c) buf_oom();
    c->depth = 0;
    ROOT(I, v); /* a to_string hook may run any code */
    bool ok = repr_rec(I, v, out, c);
    UNROOT(I, 1);
    free(c);
    return ok;
}

bool value_repr_nested(Interp *I, Value v, Buf *out) {
    if (!I->repr_cur) return value_repr(I, v, out);
    return repr_rec(I, v, out, (ReprCtx *)I->repr_cur);
}

bool value_str(Interp *I, Value v, Buf *out) {
    if (IS_STR(v)) {
        buf_append(out, AS_STR(v)->chars, AS_STR(v)->len);
        return true;
    }
    return value_repr(I, v, out);
}

/* ---- ranges ---- */

/* False if the range is empty; else *q = element count - 1 (unsigned, so
 * extreme bounds cannot overflow). */
static bool range_span(int64_t start, int64_t end, int64_t step, bool excl, uint64_t *q) {
    uint64_t d, mag;
    if (step > 0) {
        if (start > end || (excl && start == end)) return false;
        d = (uint64_t)end - (uint64_t)start;
        mag = (uint64_t)step;
    } else {
        if (start < end || (excl && start == end)) return false;
        d = (uint64_t)start - (uint64_t)end;
        mag = (uint64_t)0 - (uint64_t)step;
    }
    if (excl) d -= 1; /* d >= 1 here */
    *q = d / mag;
    return true;
}

int64_t range_len(const ObjRange *r) {
    uint64_t q;
    if (!range_span(r->start, r->end, r->step, r->exclusive, &q)) return 0;
    if (q >= (uint64_t)INT64_MAX) return INT64_MAX;
    return (int64_t)q + 1;
}

int64_t range_at(const ObjRange *r, int64_t i) {
    return (int64_t)((uint64_t)r->start + (uint64_t)i * (uint64_t)r->step);
}

bool range_make(Interp *I, Value start, Value end, Value step_or_void, bool exclusive, Value *out) {
    if (!IS_INT(start) || !IS_INT(end) || (!IS_VOID(step_or_void) && !IS_INT(step_or_void))) {
        Value bad = !IS_INT(start) ? start : !IS_INT(end) ? end : step_or_void;
        return nya_raise(I, ERR_TYPE, "Range bounds must be whole numbers, got %s.",
                         value_type_name(bad));
    }
    int64_t s = start.as.i, e = end.as.i;
    int64_t step = IS_VOID(step_or_void) ? (s <= e ? 1 : -1) : step_or_void.as.i;
    if (step == 0) return nya_raise(I, ERR_VALUE, "A range step can't be 0.");
    uint64_t q;
    if (range_span(s, e, step, exclusive, &q) && q >= (uint64_t)INT64_MAX)
        return nya_raise(I, ERR_OVERFLOW, "Range is too big.");
    ObjRange *r = range_new(I, s, e, step, exclusive);
    *out = V_OBJ(r);
    return true;
}
