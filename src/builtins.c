/* Built-in functions. Natives follow NativeFn: argv is rooted by the caller,
 * kwargs is NULL when no keyword arguments were given. */
#include "builtins.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "buf.h"
#include "call.h"
#include "breed.h"
#include "clan.h"
#include "collections.h"
#include "coroutine.h"
#include "errors.h"
#include "file.h"
#include "gc.h"
#include "handle.h"
#include "methods.h"
#include "object.h"
#include "platform.h"
#include "types.h"
#include "ustr.h"
#include "help.h"
#include "fuzz_sandbox.h"

/* Looks up keyword `name` in kwargs (NULL if absent). */
static Value *kwarg_get(ObjDict *kwargs, const char *name) {
    if (!kwargs) return NULL;
    return table_get_str(&kwargs->t, name, strlen(name), str_hash_bytes(name, strlen(name)));
}

/* purr(*values, sep=" ", end="\n") */
static bool native_purr(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs,
                        Value *out) {
    const char *sep = " ", *end = "\n";
    size_t sep_len = 1, end_len = 1;
    if (kwargs) {
        for (int i = 0; i < kwargs->t.count; i++) {
            struct Entry *e = &kwargs->t.entries[i];
            if (e->deleted) continue;
            const char *k = AS_STR(e->key)->chars;
            if (strcmp(k, "sep") != 0 && strcmp(k, "end") != 0)
                return nya_raise(I, ERR_TYPE, "purr() got an unexpected argument '%s'.", k);
        }
        Value *s = kwarg_get(kwargs, "sep");
        if (s) {
            if (!IS_STR(*s))
                return nya_raise(I, ERR_TYPE, "purr() argument 'sep' must be a str, got %s.",
                                 value_type_name(*s));
            sep = AS_STR(*s)->chars;
            sep_len = AS_STR(*s)->len;
        }
        Value *en = kwarg_get(kwargs, "end");
        if (en) {
            if (!IS_STR(*en))
                return nya_raise(I, ERR_TYPE, "purr() argument 'end' must be a str, got %s.",
                                 value_type_name(*en));
            end = AS_STR(*en)->chars;
            end_len = AS_STR(*en)->len;
        }
    }
    Buf b;
    buf_init(&b);
    for (int i = 0; i < argc; i++) {
        if (i > 0) buf_append(&b, sep, sep_len);
        if (!value_str(I, argv[i], &b)) {
            buf_free(&b);
            return false;
        }
    }
    buf_append(&b, end, end_len);
    interp_write(I, b.data, b.len);
    buf_free(&b);
    *out = V_VOID;
    return true;
}


/* ---- helpers ---- */

#define FN(name) \
    static bool name(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out)

/* New list (rooted by the caller after return) -- see collect_items. */
static bool items_of(Interp *I, Value v, ObjList **out) { return collect_items(I, v, NULL, out); }

/* ---- meow, len, type ---- */

FN(b_meow) {
    FUZZ_REFUSE(I, "meow()");
    BIND("meow", 0, "prompt");
    if (!IS_UNDEF(a[0])) {
        Buf b;
        buf_init(&b);
        if (!value_str(I, a[0], &b)) {
            buf_free(&b);
            return false;
        }
        fwrite(b.data, 1, b.len, stdout);
        buf_free(&b);
    }
    fflush(stdout);
    size_t len = 0;
    bool eof = false;
    bool interrupted = false;
    char *line = plat_read_line_ex(&len, &eof, &interrupted);
    if (interrupted) return interp_interrupt_raise(I); /* Ctrl+C at meow: stops the code (REPL only) */
    if (!line) {
        *out = V_VOID;
        return true;
    }
    *out = V_OBJ(str_new(I, line, len));
    free(line);
    return true;
}

FN(b_len) {
    BIND("len", 1, "value");
    Value v = a[0];
    int64_t n = seq_length(v);
    if (n < 0) {
        if (IS_DICT(v)) n = AS_DICT(v)->t.live;
        else if (IS_SET(v)) n = AS_SET(v)->t.live;
        else if (IS_BREED(v)) {
            const ObjBreed *b = AS_BREED(v);
            for (int i = 0; i < b->count; i++)
                if (b->variants[i].nfields > 0)
                    return nya_raise(I, ERR_TYPE, "Only breeds without payloads have a length.");
            n = b->count;
        }
        else if (IS_INSTANCE(v) && hook_lookup(v, "length", NULL)) {
            if (hook_length(I, v, &n) < 0) return false;
        } else
            return nya_raise(I, ERR_TYPE, "len() needs a str, list, tuple, dict, set or range, got %s.",
                             value_type_name(v));
    }
    *out = V_INT(n);
    return true;
}

FN(b_type) {
    BIND("type", 1, "value");
    Value v = a[0];
    if (IS_INSTANCE(v)) {
        *out = V_OBJ(AS_INSTANCE(v)->clan);
        return true;
    }
    if (IS_HANDLE(v)) {
        *out = V_OBJ(AS_HANDLE(v)->clan);
        return true;
    }
    if (IS_VARIANT(v) && !AS_VARIANT(v)->is_ctor) {
        *out = V_OBJ(AS_VARIANT(v)->breed);
        return true;
    }
    int id = value_type_id(v);
    if (id < 0 || !I->type_clans[id])
        return nya_raise(I, ERR_TYPE, "type() can't tell what %s %s is.", article(value_type_name(v)), value_type_name(v));
    *out = V_OBJ(I->type_clans[id]);
    return true;
}

static bool is_type_spec(Value t) {
    if (IS_CLAN(t) || IS_BREED(t)) return true;
    if (!IS_TUPLE(t)) return false;
    for (int i = 0; i < AS_TUPLE(t)->count; i++)
        if (!is_type_spec(AS_TUPLE(t)->items[i])) return false;
    return true;
}

static bool matches_spec(Value t, Value v) {
    if (IS_BREED(t)) return breed_matches(AS_BREED(t), v);
    if (IS_CLAN(t)) return value_is_instance(AS_CLAN(t), v);
    for (int i = 0; i < AS_TUPLE(t)->count; i++)
        if (matches_spec(AS_TUPLE(t)->items[i], v)) return true;
    return false;
}

FN(b_isinstance) {
    BIND("isinstance", 2, "value", "type");
    if (!is_type_spec(a[1]))
        return nya_raise(I, ERR_TYPE,
                         "isinstance() needs a type (or a tuple of types) as its second argument.");
    *out = V_BOOL(matches_spec(a[1], a[0]));
    return true;
}

/* ---- numbers ---- */

FN(b_abs) {
    BIND("abs", 1, "x");
    if (IS_INT(a[0])) {
        if (a[0].as.i == INT64_MIN) return nya_raise(I, ERR_OVERFLOW, "Integer overflow in abs.");
        *out = V_INT(a[0].as.i < 0 ? -a[0].as.i : a[0].as.i);
    } else if (IS_FLOAT(a[0])) {
        *out = V_FLOAT(fabs(a[0].as.f));
    } else {
        return nya_raise(I, ERR_TYPE, "abs() needs a number, got %s.", value_type_name(a[0]));
    }
    return true;
}

/* Rounds |x| to `nd` decimal places (negative = tens, hundreds...) from the exact binary value,
 * ties to even. Sign restored. */
static bool round_float(double x, int64_t nd, double *out) {
    if (!isfinite(x) || x == 0.0 || nd > 330) {
        *out = x;
        return true;
    }
    if (nd < -330) {
        *out = x < 0 ? -0.0 : 0.0;
        return true;
    }
    enum { FRAC = 1100, PAD = 2 };
    char *txt = malloc(FRAC + 340);
    if (!txt) buf_oom();
    snprintf(txt, FRAC + 340, "%.*f", (int)FRAC, fabs(x)); /* exact: a double has <= 1074 fraction digits */
    char *dot = strchr(txt, '.');
    int dp = (int)(dot - txt);
    int n = PAD + dp + FRAC;
    char *dg = malloc((size_t)n + 2);
    if (!dg) buf_oom();
    memset(dg, '0', PAD);
    memcpy(dg + PAD, txt, (size_t)dp);
    memcpy(dg + PAD + dp, dot + 1, FRAC);
    int keep = PAD + dp + (int)nd;
    double r;
    if (keep <= 0) {
        r = 0.0;
    } else if (keep >= n) {
        r = fabs(x);
    } else {
        int d = dg[keep] - '0';
        bool rest = false;
        for (int i = keep + 1; i < n; i++)
            if (dg[i] != '0') rest = true;
        bool up = d > 5 || (d == 5 && (rest || ((dg[keep - 1] - '0') & 1)));
        for (int i = keep; i < n; i++) dg[i] = '0';
        if (up) {
            int i = keep - 1;
            while (dg[i] == '9') dg[i--] = '0';
            dg[i]++;
        }
        memmove(dg + PAD + dp + 1, dg + PAD + dp, FRAC); /* make room for the point */
        dg[PAD + dp] = '.';
        dg[n + 1] = '\0';
        r = strtod(dg, NULL);
    }
    free(dg);
    free(txt);
    *out = x < 0 ? -r : r;
    return true;
}

static bool round_int(Interp *I, int64_t x, int64_t nd, Value *out) {
    if (nd >= 0) {
        *out = V_INT(x);
        return true;
    }
    if (nd < -19) {
        *out = V_INT(0);
        return true;
    }
    uint64_t p = 1;
    for (int64_t i = 0; i < -nd; i++) p *= 10;
    uint64_t m = x < 0 ? (uint64_t)0 - (uint64_t)x : (uint64_t)x;
    uint64_t q = m / p, r = m % p;
    if (r > p - r || (r == p - r && (q & 1))) q++;
    if (q > UINT64_MAX / p) return nya_raise(I, ERR_OVERFLOW, "Integer overflow in round.");
    uint64_t res = q * p;
    if (x < 0 ? res > (uint64_t)INT64_MAX + 1 : res > (uint64_t)INT64_MAX)
        return nya_raise(I, ERR_OVERFLOW, "Integer overflow in round.");
    *out = V_INT(x < 0 ? (int64_t)((uint64_t)0 - res) : (int64_t)res);
    return true;
}

FN(b_round) {
    BIND("round", 1, "x", "digits");
    Value x = a[0];
    int64_t nd = 0;
    bool has_digits = !IS_UNDEF(a[1]) && !IS_VOID(a[1]);
    if (has_digits && !arg_int(I, "round", "digits", a[1], &nd)) return false;
    if (IS_INT(x)) return round_int(I, x.as.i, nd, out);
    if (!IS_FLOAT(x))
        return nya_raise(I, ERR_TYPE, "round() needs a number, got %s.", value_type_name(x));
    double r;
    round_float(x.as.f, nd, &r);
    if (has_digits) {
        *out = V_FLOAT(r);
        return true;
    }
    if (isnan(r)) return nya_raise(I, ERR_VALUE, "Can't round nan.");
    if (isinf(r) || r >= 9223372036854775808.0 || r < -9223372036854775808.0)
        return nya_raise(I, ERR_OVERFLOW, "That number is too big to round to an int.");
    *out = V_INT((int64_t)r);
    return true;
}

static bool radix_text(Interp *I, const char *fname, Value v, int bits, const char *prefix, Value *out) {
    if (!IS_INT(v))
        return nya_raise(I, ERR_TYPE, "%s() needs a whole number, got %s.", fname, value_type_name(v));
    uint64_t m = v.as.i < 0 ? (uint64_t)0 - (uint64_t)v.as.i : (uint64_t)v.as.i;
    char digits[72];
    int n = 0;
    do {
        digits[n++] = "0123456789abcdef"[m & ((1u << bits) - 1)];
        m >>= bits;
    } while (m);
    Buf b;
    buf_init(&b);
    if (v.as.i < 0) buf_append(&b, "-", 1);
    buf_append(&b, prefix, 2);
    while (n > 0) buf_append(&b, &digits[--n], 1);
    *out = V_OBJ(str_new(I, b.data, b.len));
    buf_free(&b);
    return true;
}

FN(b_hex) {
    BIND("hex", 1, "x");
    return radix_text(I, "hex", a[0], 4, "0x", out);
}

FN(b_bin) {
    BIND("bin", 1, "x");
    return radix_text(I, "bin", a[0], 1, "0b", out);
}

FN(b_chr) {
    BIND("chr", 1, "code");
    int64_t cp;
    if (!arg_int(I, "chr", "code", a[0], &cp)) return false;
    char enc[4];
    int n = cp >= 0 && cp <= 0x10FFFF ? utf8_encode((uint32_t)cp, enc) : 0;
    if (n == 0)
        return nya_raise(I, ERR_VALUE, "chr() needs a number from 0 to 1114111 that isn't a surrogate.");
    *out = V_OBJ(str_new(I, enc, (size_t)n));
    return true;
}

FN(b_ord) {
    BIND("ord", 1, "text");
    ObjStr *s;
    if (!arg_str(I, "ord", "text", a[0], &s)) return false;
    if (s->ncp != 1)
        return nya_raise(I, ERR_TYPE, "ord() needs a str with exactly one character, got %lld characters.",
                         (long long)s->ncp);
    const unsigned char *p = (const unsigned char *)s->chars;
    uint32_t cp = p[0];
    if (s->len == 2) cp = ((p[0] & 0x1Fu) << 6) | (p[1] & 0x3Fu);
    else if (s->len == 3) cp = ((p[0] & 0x0Fu) << 12) | ((p[1] & 0x3Fu) << 6) | (p[2] & 0x3Fu);
    else if (s->len == 4)
        cp = ((p[0] & 0x07u) << 18) | ((p[1] & 0x3Fu) << 12) | ((p[2] & 0x3Fu) << 6) | (p[3] & 0x3Fu);
    *out = V_INT(cp);
    return true;
}

/* ---- sequences and functional helpers ---- */

/* ---- lazy map/filter/zip/enumerate: used when a data argument is a lazy source ---- */

/* Builds a lazy iterator of `kind` over argv[0..argc): lazy sources are used as they are, anything
 * else is wrapped like iter() would. argv is rooted by the caller. */
static bool lazy_make(Interp *I, int kind, Value fn, int64_t start, int argc, Value *argv, Value *out) {
    ObjList *srcs = list_new(I, argc);
    ROOT(I, V_OBJ(srcs));
    for (int i = 0; i < argc; i++) {
        Value v = argv[i];
        if (IS_INSTANCE(v) && !iter_source(I, v, &v)) { /* its iterate() result, or itself */
            UNROOT(I, 1);
            return false;
        }
        if (IS_BREED(v) && !breed_units(I, AS_BREED(v), &v)) {
            UNROOT(I, 1);
            return false;
        }
        ROOT(I, v); /* a fresh iterate() result is only held here */
        if (!IS_GENERATOR(v) && !IS_OBJ_TYPE(v, OBJ_ITER) && !IS_FILE(v) && !IS_INSTANCE(v)) {
            if (!is_iterable(v)) {
                UNROOT(I, 2);
                return nya_raise(I, ERR_TYPE, "Can't loop over %s.", value_type_name(v));
            }
            ObjIter *w = (ObjIter *)gc_alloc_obj(I, sizeof(ObjIter), OBJ_ITER);
            w->source = v;
            v = V_OBJ(w);
        }
        list_push(I, srcs, v);
        UNROOT(I, 1);
    }
    ObjIter *it = (ObjIter *)gc_alloc_obj(I, sizeof(ObjIter), OBJ_ITER);
    it->kind = kind;
    it->source = V_VOID;
    it->fn = fn;
    it->srcs = srcs;
    it->count = start;
    UNROOT(I, 1);
    *out = V_OBJ(it);
    return true;
}

FN(b_enumerate) {
    BIND("enumerate", 1, "items", "start");
    int64_t start = 0;
    if (!IS_UNDEF(a[1]) && !arg_int(I, "enumerate", "start", a[1], &start)) return false;
    if (is_lazy_source(a[0])) return lazy_make(I, ITER_ENUMERATE, V_VOID, start, 1, &a[0], out);
    ObjList *src;
    if (!items_of(I, a[0], &src)) return false;
    ROOT(I, V_OBJ(src));
    ObjList *res = list_new(I, src->count);
    ROOT(I, V_OBJ(res));
    for (int i = 0; i < src->count; i++) {
        ObjTuple *t = tuple_new(I, 2);
        t->items[0] = V_INT(start + i);
        t->items[1] = src->items[i];
        list_push(I, res, V_OBJ(t));
    }
    UNROOT(I, 2);
    *out = V_OBJ(res);
    return true;
}

FN(b_zip) {
    if (kwargs && kwargs->t.live > 0) return nya_raise(I, ERR_TYPE, "zip() doesn't take keyword arguments.");
    for (int i = 0; i < argc; i++)
        if (is_lazy_source(argv[i])) return lazy_make(I, ITER_ZIP, V_VOID, 0, argc, argv, out);
    ObjList *lists = list_new(I, argc);
    ROOT(I, V_OBJ(lists));
    int64_t shortest = -1;
    for (int i = 0; i < argc; i++) {
        ObjList *l;
        if (!items_of(I, argv[i], &l)) {
            UNROOT(I, 1);
            return false;
        }
        list_push(I, lists, V_OBJ(l));
        if (shortest < 0 || l->count < shortest) shortest = l->count;
    }
    if (shortest < 0) shortest = 0;
    ObjList *res = list_new(I, (int)shortest);
    ROOT(I, V_OBJ(res));
    for (int64_t k = 0; k < shortest; k++) {
        ObjTuple *t = tuple_new(I, argc);
        for (int i = 0; i < argc; i++) t->items[i] = AS_LIST(lists->items[i])->items[k];
        list_push(I, res, V_OBJ(t));
    }
    UNROOT(I, 2);
    *out = V_OBJ(res);
    return true;
}

FN(b_map) {
    BIND("map", 2, "fn", "items");
    if (!arg_func(I, "map", "fn", a[0])) return false;
    if (is_lazy_source(a[1])) return lazy_make(I, ITER_MAP, a[0], 0, 1, &a[1], out);
    ObjList *src;
    if (!items_of(I, a[1], &src)) return false;
    ROOT(I, V_OBJ(src));
    ObjList *res = list_new(I, src->count);
    ROOT(I, V_OBJ(res));
    bool ok = true;
    for (int i = 0; i < src->count && ok; i++) {
        Value r;
        ok = call_value(I, a[0], 1, &src->items[i], NULL, &r);
        if (ok) list_push(I, res, r);
    }
    UNROOT(I, 2);
    if (ok) *out = V_OBJ(res);
    return ok;
}

FN(b_filter) {
    BIND("filter", 2, "fn", "items");
    if (!IS_VOID(a[0]) && !arg_func(I, "filter", "fn", a[0])) return false;
    if (is_lazy_source(a[1])) return lazy_make(I, ITER_FILTER, a[0], 0, 1, &a[1], out);
    ObjList *src;
    if (!items_of(I, a[1], &src)) return false;
    ROOT(I, V_OBJ(src));
    ObjList *res = list_new(I, 0);
    ROOT(I, V_OBJ(res));
    bool ok = true;
    for (int i = 0; i < src->count && ok; i++) {
        Value r = src->items[i];
        if (!IS_VOID(a[0])) ok = call_value(I, a[0], 1, &src->items[i], NULL, &r);
        if (ok && value_truthy(r)) list_push(I, res, src->items[i]);
    }
    UNROOT(I, 2);
    if (ok) *out = V_OBJ(res);
    return ok;
}

FN(b_reduce) {
    BIND("reduce", 2, "fn", "items", "initial");
    if (!arg_func(I, "reduce", "fn", a[0])) return false;
    ObjList *src;
    if (!items_of(I, a[1], &src)) return false;
    ROOT(I, V_OBJ(src));
    ObjList *box = list_new(I, 1); /* the accumulator, rooted */
    ROOT(I, V_OBJ(box));
    box->count = 1;
    int start = 0;
    if (!IS_UNDEF(a[2])) {
        box->items[0] = a[2];
    } else if (src->count == 0) {
        UNROOT(I, 2);
        return nya_raise(I, ERR_VALUE, "reduce() of an empty sequence needs an initial value.");
    } else {
        box->items[0] = src->items[0];
        start = 1;
    }
    bool ok = true;
    for (int i = start; i < src->count && ok; i++) {
        Value args[2] = {box->items[0], src->items[i]}, r;
        ok = call_value(I, a[0], 2, args, NULL, &r);
        if (ok) box->items[0] = r;
    }
    if (ok) *out = box->items[0];
    UNROOT(I, 2);
    return ok;
}

FN(b_sum) {
    BIND("sum", 1, "items", "start");
    ObjList *src;
    if (!items_of(I, a[0], &src)) return false;
    ROOT(I, V_OBJ(src));
    ObjList *box = list_new(I, 1);
    ROOT(I, V_OBJ(box));
    box->count = 1;
    box->items[0] = IS_UNDEF(a[1]) ? V_INT(0) : a[1];
    bool ok = true;
    for (int i = 0; i < src->count && ok; i++) {
        Value r;
        ok = arith_values(I, TOK_PLUS, box->items[0], src->items[i], &r);
        if (ok) box->items[0] = r;
    }
    if (ok) *out = box->items[0];
    UNROOT(I, 2);
    return ok;
}

static bool minmax(Interp *I, const char *fname, bool want_max, int argc, Value *argv, ObjDict *kwargs,
                   Value *out) {
    Value key = V_VOID;
    if (kwargs) {
        for (int i = 0; i < kwargs->t.count; i++) {
            struct Entry *e = &kwargs->t.entries[i];
            if (e->deleted) continue;
            if (strcmp(AS_STR(e->key)->chars, "key") != 0)
                return nya_raise(I, ERR_TYPE, "%s() got an unexpected argument '%s'.", fname,
                                 AS_STR(e->key)->chars);
            key = e->value;
        }
    }
    if (!IS_VOID(key) && !arg_func(I, fname, "key", key)) return false;
    if (argc == 0) return nya_raise(I, ERR_TYPE, "%s() needs at least 1 argument but got 0.", fname);
    ObjList *items;
    if (argc == 1) {
        if (!items_of(I, argv[0], &items)) return false;
    } else {
        items = list_new(I, argc);
        for (int i = 0; i < argc; i++) items->items[i] = argv[i];
        items->count = argc;
    }
    ROOT(I, V_OBJ(items));
    if (items->count == 0) {
        UNROOT(I, 1);
        return nya_raise(I, ERR_VALUE, "%s() of an empty sequence.", fname);
    }
    ObjList *best = list_new(I, 2); /* [best item, best key], rooted */
    ROOT(I, V_OBJ(best));
    best->count = 2;
    best->items[0] = items->items[0];
    best->items[1] = V_VOID;
    bool ok = true;
    for (int i = 0; i < items->count && ok; i++) {
        Value k = items->items[i];
        if (!IS_VOID(key)) ok = call_value(I, key, 1, &items->items[i], NULL, &k);
        if (!ok) break;
        if (i == 0) {
            best->items[1] = k;
            continue;
        }
        bool better;
        ROOT(I, k); /* a key result is held nowhere else while a user `<` may run */
        ok = want_max ? value_less(I, best->items[1], k, &better) : value_less(I, k, best->items[1], &better);
        UNROOT(I, 1);
        if (ok && better) {
            best->items[0] = items->items[i];
            best->items[1] = k;
        }
    }
    if (ok) *out = best->items[0];
    UNROOT(I, 2);
    return ok;
}

FN(b_min) { return minmax(I, "min", false, argc, argv, kwargs, out); }
FN(b_max) { return minmax(I, "max", true, argc, argv, kwargs, out); }

FN(b_sorted) {
    BIND("sorted", 1, "items", "key", "reverse");
    Value key = IS_UNDEF(a[1]) ? V_VOID : a[1];
    bool rev = false;
    if (!IS_VOID(key) && !arg_func(I, "sorted", "key", key)) return false;
    if (!IS_UNDEF(a[2]) && !arg_bool(I, "sorted", "reverse", a[2], &rev)) return false;
    ObjList *src, *res;
    if (!items_of(I, a[0], &src)) return false;
    ROOT(I, V_OBJ(src));
    bool ok = list_sorted_copy(I, src, key, rev, &res);
    UNROOT(I, 1);
    if (ok) *out = V_OBJ(res);
    return ok;
}

FN(b_reversed) {
    BIND("reversed", 1, "items");
    ObjList *l;
    if (!items_of(I, a[0], &l)) return false;
    for (int i = 0, j = l->count - 1; i < j; i++, j--) {
        Value t = l->items[i];
        l->items[i] = l->items[j];
        l->items[j] = t;
    }
    *out = V_OBJ(l);
    return true;
}

static bool any_all(Interp *I, const char *fname, bool want_any, int argc, Value *argv, ObjDict *kwargs,
                    Value *out) {
    BIND(fname, 1, "items");
    Iter it;
    if (!iter_begin(I, a[0], NULL, &it)) return false;
    bool found = false;
    Value item;
    int r;
    while ((r = iter_next(I, &it, &item)) == 1) {
        if (value_truthy(item) == want_any) {
            found = true;
            break;
        }
    }
    if (!iter_end(I, &it, found) || r < 0) return false;
    *out = V_BOOL(want_any ? found : !found);
    return true;
}

FN(b_any) { return any_all(I, "any", true, argc, argv, kwargs, out); }
FN(b_all) { return any_all(I, "all", false, argc, argv, kwargs, out); }

/* ---- iterators ---- */

FN(b_iter) {
    BIND("iter", 1, "items");
    Value v = a[0];
    if (IS_FILE(v) || IS_OBJ_TYPE(v, OBJ_ITER) || IS_GENERATOR(v)) {
        *out = v;
        return true;
    }
    if (!is_iterable(v)) return nya_raise(I, ERR_TYPE, "Can't loop over %s.", value_type_name(v));
    if (IS_INSTANCE(v)) { /* iterate()'s result, or the instance itself when it only has next */
        if (!iter_source(I, v, &v)) return false;
        if (IS_INSTANCE(v) || IS_GENERATOR(v) || IS_FILE(v) || IS_OBJ_TYPE(v, OBJ_ITER)) {
            *out = v;
            return true;
        }
    }
    if (IS_BREED(v) && !breed_units(I, AS_BREED(v), &v)) return false;
    ROOT(I, v); /* a fresh iterate() result is only held here */
    ObjIter *it = (ObjIter *)gc_alloc_obj(I, sizeof(ObjIter), OBJ_ITER);
    UNROOT(I, 1);
    it->source = v;
    it->pos = 0;
    *out = V_OBJ(it);
    return true;
}

FN(b_next) {
    BIND("next", 1, "iterator", "default");
    Value v = a[0];
    int r;
    if (IS_OBJ_TYPE(v, OBJ_ITER)) r = iterobj_next(I, (ObjIter *)v.as.obj, out);
    else if (IS_FILE(v)) r = file_next_line(I, AS_FILE(v), out);
    else if (IS_GENERATOR(v)) r = gen_next(I, AS_GENERATOR(v), out);
    else if (IS_INSTANCE(v) && hook_lookup(v, "next", NULL)) r = hook_next(I, v, out);
    else
        return nya_raise(I, ERR_TYPE, "next() needs an iterator made by iter(), got %s.",
                         value_type_name(v));
    if (r < 0) return false;
    if (r == 0) {
        if (!IS_UNDEF(a[1])) {
            *out = a[1];
            return true;
        }
        return nya_raise(I, ERR_STOP_ITERATION, "The iterator has no more items.");
    }
    return true;
}

/* ---- attributes ---- */

/* Forgets the AttributeError just raised. */
static void clear_error(Interp *I) {
    ParkedError pk;
    error_park(I, &pk);
    error_drop(I, &pk);
}

FN(b_hasattr) {
    BIND("hasattr", 2, "value", "name");
    ObjStr *name;
    if (!arg_str(I, "hasattr", "name", a[1], &name)) return false;
    Value v;
    if (attr_get(I, a[0], name->chars, &v)) {
        *out = V_BOOL(true);
        return true;
    }
    if (I->error_kind != ERR_ATTRIBUTE) return false;
    clear_error(I);
    *out = V_BOOL(false);
    return true;
}

FN(b_getattr) {
    BIND("getattr", 2, "value", "name", "default");
    ObjStr *name;
    if (!arg_str(I, "getattr", "name", a[1], &name)) return false;
    if (attr_get(I, a[0], name->chars, out)) return true;
    if (IS_UNDEF(a[2]) || I->error_kind != ERR_ATTRIBUTE) return false;
    clear_error(I);
    *out = a[2];
    return true;
}

FN(b_setattr) {
    BIND("setattr", 3, "value", "name", "item");
    ObjStr *name;
    if (!arg_str(I, "setattr", "name", a[1], &name)) return false;
    if (!attr_set(I, a[0], name->chars, a[2])) return false;
    *out = V_VOID;
    return true;
}

static int cmp_name(const void *x, const void *y) {
    return strcmp((*(ObjStr *const *)x)->chars, (*(ObjStr *const *)y)->chars);
}

static void add_names(const Table *t, ObjStr ***names, int *n, int *cap) {
    for (int i = 0; i < t->count; i++) {
        if (t->entries[i].deleted || !IS_STR(t->entries[i].key)) continue;
        if (*n == *cap) {
            *cap = *cap ? *cap * 2 : 16;
            *names = realloc(*names, size_mul((size_t)*cap, sizeof(ObjStr *)));
            if (!*names) buf_oom();
        }
        (*names)[(*n)++] = AS_STR(t->entries[i].key);
    }
}

FN(b_help) { return help_native(I, argc, argv, kwargs, out); }

FN(b_dir) {
    BIND("dir", 1, "value");
    Value v = a[0];
    ObjStr **names = NULL;
    int n = 0, cap = 0;
    if (IS_INSTANCE(v)) {
        add_names(&AS_INSTANCE(v)->fields, &names, &n, &cap);
        for (const ObjClan *c = AS_INSTANCE(v)->clan; c; c = c->parent) {
            add_names(&c->methods, &names, &n, &cap);
            add_names(&c->attrs, &names, &n, &cap);
        }
    } else if (IS_CLAN(v)) {
        for (const ObjClan *c = AS_CLAN(v); c; c = c->parent) {
            add_names(&c->methods, &names, &n, &cap);
            add_names(&c->attrs, &names, &n, &cap);
        }
    } else if (IS_HANDLE(v)) {
        add_names(&AS_HANDLE(v)->clan->methods, &names, &n, &cap);
        const char *const *at = AS_HANDLE(v)->type->attrs;
        for (; at && *at; at++) {
            if (n == cap) {
                cap = cap ? cap * 2 : 16;
                names = realloc(names, size_mul((size_t)cap, sizeof(ObjStr *)));
                if (!names) buf_oom();
            }
            names[n++] = str_intern(I, *at, strlen(*at));
        }
    } else if (IS_MODULE(v)) {
        add_names(&AS_MODULE(v)->globals, &names, &n, &cap);
    } else {
        int id = value_type_id(v);
        if (id >= 0 && I->type_clans[id]) add_names(&I->type_clans[id]->methods, &names, &n, &cap);
    }
    if (n > 1) qsort(names, (size_t)n, sizeof(ObjStr *), cmp_name);
    ObjList *res = list_new(I, n);
    ROOT(I, V_OBJ(res));
    for (int i = 0; i < n; i++)
        if (i == 0 || strcmp(names[i]->chars, names[i - 1]->chars) != 0)
            list_push(I, res, V_OBJ(names[i])); /* the names stay alive in their tables */
    UNROOT(I, 1);
    free(names);
    *out = V_OBJ(res);
    return true;
}

/* ---- identity, hash, repr ---- */

FN(b_id) {
    BIND("id", 1, "value");
    Value v = a[0];
    if (IS_OBJ(v)) *out = V_INT((int64_t)((uintptr_t)v.as.obj >> 3));
    else if (IS_INT(v)) *out = V_INT(v.as.i);
    else if (IS_BOOL(v)) *out = V_INT(v.as.b ? 1 : 0);
    else if (IS_FLOAT(v)) {
        int64_t bits;
        memcpy(&bits, &v.as.f, sizeof bits);
        *out = V_INT(bits);
    } else *out = V_INT(0);
    return true;
}

FN(b_hash) {
    BIND("hash", 1, "value");
    uint64_t h;
    if (!value_hash(I, a[0], &h)) return false;
    *out = V_INT((int64_t)h);
    return true;
}

FN(b_repr) {
    BIND("repr", 1, "value");
    Buf b;
    buf_init(&b);
    if (!value_repr(I, a[0], &b)) {
        buf_free(&b);
        return false;
    }
    *out = V_OBJ(str_new(I, b.data ? b.data : "", b.len));
    buf_free(&b);
    return true;
}

FN(b_open) {
    FUZZ_REFUSE(I, "open()");
    BIND("open", 1, "path", "mode");
    ObjStr *path, *mode;
    if (!arg_str(I, "open", "path", a[0], &path)) return false;
    if (IS_UNDEF(a[1])) mode = str_intern(I, "r", 1);
    else if (!arg_str(I, "open", "mode", a[1], &mode)) return false;
    return file_open(I, path, mode, out);
}

static void add_native(Interp *I, const char *name, NativeFn fn, int min_args, int max_args) {
    ObjNative *n = native_new(I, name, fn, min_args, max_args);
    ROOT(I, V_OBJ(n));
    ObjStr *key = str_intern(I, name, strlen(name));
    table_set(I, &I->builtins, V_OBJ(key), V_OBJ(n));
    UNROOT(I, 1);
}

bool builtin_is_next(Value v) { return IS_NATIVE(v) && AS_NATIVE(v)->fn == b_next; }

void builtins_init(Interp *I) {
    add_native(I, "purr", native_purr, 0, -1);
    /* these validate their own arguments (args_bind), so the native only checks nothing */
    static const struct {
        const char *name;
        NativeFn fn;
    } fns[] = {
        {"meow", b_meow}, {"len", b_len}, {"type", b_type}, {"isinstance", b_isinstance},
        {"abs", b_abs}, {"round", b_round}, {"hex", b_hex}, {"bin", b_bin}, {"chr", b_chr},
        {"ord", b_ord}, {"enumerate", b_enumerate}, {"zip", b_zip}, {"map", b_map},
        {"filter", b_filter}, {"reduce", b_reduce}, {"sum", b_sum}, {"min", b_min}, {"max", b_max},
        {"sorted", b_sorted}, {"reversed", b_reversed}, {"any", b_any}, {"all", b_all},
        {"iter", b_iter}, {"next", b_next}, {"hasattr", b_hasattr}, {"getattr", b_getattr},
        {"setattr", b_setattr}, {"dir", b_dir}, {"id", b_id}, {"hash", b_hash}, {"repr", b_repr},
        {"open", b_open}, {"help", b_help}};
    for (size_t i = 0; i < sizeof fns / sizeof fns[0]; i++) add_native(I, fns[i].name, fns[i].fn, 0, -1);
}
