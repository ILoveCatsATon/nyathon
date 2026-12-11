/* Collections support: iteration, indexing, slicing, attribute access,
 * collection literals (with * and ** spreading) and comprehensions.
 *
 * GC rule as everywhere: a Value held in a C local across a call that can
 * allocate is ROOTed. Arguments are rooted by the caller; results are not. */
#include "collections.h"
#include "coroutine.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "buf.h"
#include "breed.h"
#include "clan.h"
#include "file.h"
#include "diag.h"
#include "errors.h"
#include "gc.h"
#include "handle.h"
#include "modules.h"
#include "object.h"
#include "types.h"
#include "ustr.h"

#ifdef NYA_FUZZ /* the fuzz build caps one result at 4M items/bytes: a single allocation cannot be stopped by the byte budget */
#define MAX_RESULT_SIZE ((size_t)1 << 22)
#else
#define MAX_RESULT_SIZE ((size_t)1 << 30)
#endif

bool check_size(Interp *I, size_t n) {
    if (n > MAX_RESULT_SIZE) return nya_raise(I, ERR_OVERFLOW, "Result is too big.");
    return true;
}

/* ---- sequences ---- */

static Value str_char_at(Interp *I, ObjStr *s, int64_t i) {
    size_t a = utf8_offset(s->chars, s->len, s->ascii, (size_t)i);
    size_t b = utf8_offset(s->chars, s->len, s->ascii, (size_t)i + 1);
    /* s is rooted by the caller, so its bytes stay valid across str_new */
    return V_OBJ(str_new(I, s->chars + a, b - a));
}

int64_t seq_length(Value v) {
    if (IS_LIST(v)) return AS_LIST(v)->count;
    if (IS_TUPLE(v)) return AS_TUPLE(v)->count;
    if (IS_STR(v)) return (int64_t)AS_STR(v)->ncp;
    if (IS_RANGE(v)) return range_len(AS_RANGE(v));
    return -1;
}

bool seq_at(Interp *I, Value v, int64_t i, Value *out) {
    if (IS_LIST(v)) *out = AS_LIST(v)->items[i];
    else if (IS_TUPLE(v)) *out = AS_TUPLE(v)->items[i];
    else if (IS_RANGE(v)) *out = V_INT(range_at(AS_RANGE(v), i));
    else *out = str_char_at(I, AS_STR(v), i);
    return true;
}

void list_insert_at(Interp *I, ObjList *l, int i, Value v) {
    list_push(I, l, v);
    memmove(l->items + i + 1, l->items + i, (size_t)(l->count - 1 - i) * sizeof(Value));
    l->items[i] = v;
}

void list_remove_at(ObjList *l, int i) {
    memmove(l->items + i, l->items + i + 1, (size_t)(l->count - 1 - i) * sizeof(Value));
    l->count--;
}

/* Makes room for `need` items without changing the count. */
static void list_reserve(Interp *I, ObjList *l, int need) {
    if (need <= l->cap) return;
    ROOT(I, V_OBJ(l));
    Value *items = gc_realloc(I, l->items, (size_t)l->cap * sizeof(Value),
                              size_mul((size_t)need, sizeof(Value)));
    UNROOT(I, 1);
    l->items = items;
    l->cap = need;
}

/* ---- iteration ---- */

bool is_iterable(Value v) {
    return IS_LIST(v) || IS_TUPLE(v) || IS_STR(v) || IS_RANGE(v) || IS_DICT(v) || IS_SET(v) || IS_BREED(v) ||
           IS_FILE(v) || IS_OBJ_TYPE(v, OBJ_ITER) || IS_GENERATOR(v) ||
           (IS_INSTANCE(v) && (hook_lookup(v, "iterate", NULL) || hook_lookup(v, "next", NULL)));
}

/* iter(g) hands back g itself: a loop over it must not close the named generator. */
static bool is_builtin_iter_call(Interp *I, Node *call) {
    Node *c = call->as.call.callee;
    if (c->kind != N_NAME || c->as.name.depth >= 0 || strcmp(c->as.name.name, "iter") != 0) return false;
    return !(I->module && table_get_str(&I->module->globals, "iter", 4, str_hash_bytes("iter", 4))); /* not shadowed */
}

/* What an instance loops over: the result of its `iterate` hook (checked by the hook), else the
 * instance itself when it has `next` (it is its own iterator). Anything else is returned as is.
 * *out is unrooted. false = error raised (or not iterable at all). */
bool iter_source(Interp *I, Value v, Value *out) {
    *out = v;
    if (!IS_INSTANCE(v)) return true;
    int h = hook_iterate(I, v, out);
    if (h < 0) return false;
    if (h == 0) {
        if (hook_lookup(v, "next", NULL)) return true;
        return nya_raise(I, ERR_TYPE, "Can't loop over %s.", value_type_name(v));
    }
    return true;
}

bool iter_begin(Interp *I, Value v, Node *at, Iter *it) {
    if (!is_iterable(v)) {
        if (at) I->cur_node = at;
        return nya_raise(I, ERR_TYPE, "Can't loop over %s.", value_type_name(v));
    }
    bool fresh = false; /* the source is the generator a generator-function iterate() made: this loop owns it */
    if (IS_INSTANCE(v)) { /* run `iterate` first: its result replaces the instance */
        ROOT(I, v);
        Value src, m;
        bool ok = iter_source(I, v, &src);
        if (ok && (src.type != v.type || src.as.obj != v.as.obj) && hook_lookup(v, "iterate", &m)) {
            if (IS_BOUND(m)) m = ((ObjBound *)m.as.obj)->method;
            fresh = IS_FUNCTION(m) && AS_FUNCTION(m)->decl->as.func.is_generator;
        }
        if (ok && IS_BREED(src)) { /* iterate() brought back a breed: its units, as a fresh tuple */
            ROOT(I, src);
            if (at) I->cur_node = at;
            ok = breed_units(I, AS_BREED(src), &src);
            UNROOT(I, 1);
            fresh = false;
        }
        UNROOT(I, 1);
        if (!ok) return false;
        v = src;
    } else if (IS_BREED(v)) { /* its unit variants, as a fresh tuple */
        if (at) I->cur_node = at;
        if (!breed_units(I, AS_BREED(v), &v)) return false;
    }
    it->src = v;
    it->at = at;
    it->tab = IS_DICT(v) ? &AS_DICT(v)->t : IS_SET(v) ? &AS_SET(v)->t : NULL;
    it->i = 0;
    it->off = 0;
    it->len = IS_RANGE(v) ? range_len(AS_RANGE(v)) : 0;
    it->live0 = it->tab ? it->tab->live : 0;
    it->owned = fresh || (at && (at->kind == N_GENEXP || (at->kind == N_CALL && !is_builtin_iter_call(I, at))));
    ROOT(I, v);
    it->rooted = true;
    return true;
}

bool iter_end(Interp *I, Iter *it, bool early) {
    bool ok = true;
    if (early && it->owned && IS_GENERATOR(it->src) && AS_GENERATOR(it->src)->state == GEN_PAUSED) {
        ParkedError pk;
        bool pending = I->has_error;
        if (pending) error_park(I, &pk);
        ok = gen_close(I, AS_GENERATOR(it->src));
        if (pending) {
            if (!ok && error_new_wins(I, &pk)) {
                error_drop(I, &pk); /* a real error beats the signal (like defers, with, always) */
                ok = false;
            } else {
                if (!ok) { /* otherwise the earlier error wins */
                    nya_free_traceback(I);
                    I->has_error = false;
                }
                error_unpark(I, &pk);
                ok = true;
            }
        }
    }
    if (it->rooted) UNROOT(I, 1);
    it->rooted = false;
    return ok;
}

/* ---- lazy iterators (map/filter/zip/enumerate over a lazy source) ---- */

bool is_lazy_source(Value v) {
    return IS_GENERATOR(v) || IS_OBJ_TYPE(v, OBJ_ITER) || IS_FILE(v) || IS_INSTANCE(v);
}

/* Next item of one lazy source (a generator, file or ObjIter): 1 / 0 / -1. */
static int lazy_src_next(Interp *I, Value s, Value *out) {
    if (IS_FILE(s)) return file_next_line(I, AS_FILE(s), out);
    if (IS_INSTANCE(s)) return hook_next(I, s, out);
    if (IS_GENERATOR(s)) return gen_next(I, AS_GENERATOR(s), out);
    return iterobj_next(I, (ObjIter *)s.as.obj, out);
}

static int lazy_next(Interp *I, ObjIter *o, Value *out) {
    ObjList *srcs = o->srcs;
    Value item;
    int r;
    switch (o->kind) {
    case ITER_MAP:
        if ((r = lazy_src_next(I, srcs->items[0], &item)) <= 0) return r;
        ROOT(I, item);
        r = call_value(I, o->fn, 1, &item, NULL, out) ? 1 : -1;
        UNROOT(I, 1);
        return r;
    case ITER_FILTER:
        while ((r = lazy_src_next(I, srcs->items[0], &item)) == 1) {
            ROOT(I, item);
            Value keep = item;
            bool ok = IS_VOID(o->fn) || call_value(I, o->fn, 1, &item, NULL, &keep);
            UNROOT(I, 1);
            if (!ok) return -1;
            if (value_truthy(keep)) {
                *out = item;
                return 1;
            }
        }
        return r;
    case ITER_ZIP: {
        if (srcs->count == 0) return 0;
        ObjTuple *t = tuple_new(I, srcs->count);
        ROOT(I, V_OBJ(t));
        for (int i = 0; i < srcs->count; i++) {
            if ((r = lazy_src_next(I, srcs->items[i], &item)) <= 0) {
                UNROOT(I, 1);
                return r;
            }
            t->items[i] = item;
        }
        UNROOT(I, 1);
        *out = V_OBJ(t);
        return 1;
    }
    default: { /* ITER_ENUMERATE */
        if ((r = lazy_src_next(I, srcs->items[0], &item)) <= 0) return r;
        ROOT(I, item);
        ObjTuple *t = tuple_new(I, 2);
        t->items[0] = V_INT(o->count++);
        t->items[1] = item;
        UNROOT(I, 1);
        *out = V_OBJ(t);
        return 1;
    }
    }
}

int iterobj_next(Interp *I, ObjIter *o, Value *out) {
    if (o->kind != ITER_PLAIN) return lazy_next(I, o, out);
    Value v = o->source;
    if (IS_FILE(v)) return file_next_line(I, AS_FILE(v), out);
    if (IS_STR(v)) {
        ObjStr *s = AS_STR(v);
        if ((size_t)o->pos >= s->len) return 0;
        size_t off = (size_t)o->pos;
        size_t w = s->ascii ? 1 : utf8_offset(s->chars + off, s->len - off, false, 1);
        *out = V_OBJ(str_new(I, s->chars + off, w)); /* the iterator (and so s) is rooted by the caller */
        o->pos += (int64_t)w;
        return 1;
    }
    if (IS_DICT(v) || IS_SET(v)) {
        Table *tab = IS_DICT(v) ? &AS_DICT(v)->t : &AS_SET(v)->t;
        while (o->pos < tab->count && tab->entries[o->pos].deleted) o->pos++;
        if (o->pos >= tab->count) return 0;
        *out = tab->entries[o->pos++].key;
        return 1;
    }
    int64_t n = seq_length(v);
    if (n < 0 || o->pos >= n) return 0;
    seq_at(I, v, o->pos++, out);
    return 1;
}

int iter_next(Interp *I, Iter *it, Value *out) {
    Value v = it->src;
    if (IS_INSTANCE(v)) { /* its own iterator: `next` */
        if (it->at) I->cur_node = it->at;
        return hook_next(I, v, out);
    }
    if (IS_FILE(v)) return file_next_line(I, AS_FILE(v), out);
    if (IS_OBJ_TYPE(v, OBJ_ITER)) return iterobj_next(I, (ObjIter *)v.as.obj, out);
    if (IS_GENERATOR(v)) {
        if (it->at) I->cur_node = it->at; /* the resume site shown in tracebacks */
        return gen_next(I, AS_GENERATOR(v), out);
    }
    if (IS_LIST(v)) {
        if (it->i >= AS_LIST(v)->count) return 0;
        *out = AS_LIST(v)->items[it->i++];
    } else if (IS_TUPLE(v)) {
        if (it->i >= AS_TUPLE(v)->count) return 0;
        *out = AS_TUPLE(v)->items[it->i++];
    } else if (IS_RANGE(v)) {
        if (it->i >= it->len) return 0;
        *out = V_INT(range_at(AS_RANGE(v), it->i++));
    } else if (IS_STR(v)) {
        ObjStr *s = AS_STR(v);
        if (it->off >= s->len) return 0;
        size_t w = s->ascii ? 1 : utf8_offset(s->chars + it->off, s->len - it->off, false, 1);
        *out = V_OBJ(str_new(I, s->chars + it->off, w)); /* v is rooted by the caller */
        it->off += w;
    } else {
        Table *tab = it->tab;
        if (tab->live != it->live0) {
            if (it->at) I->cur_node = it->at;
            nya_raise(I, ERR_VALUE, "The %s changed size while looping over it.",
                      IS_DICT(v) ? "dict" : "set");
            return -1;
        }
        while (it->i < tab->count && tab->entries[it->i].deleted) it->i++;
        if (it->i >= tab->count) return 0;
        *out = tab->entries[it->i++].key;
    }
    return 1;
}

bool collect_items(Interp *I, Value v, Node *at, ObjList **out) {
    int64_t n = seq_length(v);
    if (n < 0) n = 0;
    if (!check_size(I, (size_t)n)) return false;
    Iter it;
    if (!iter_begin(I, v, at, &it)) return false;
    ObjList *l = list_new(I, (int)n);
    ROOT(I, V_OBJ(l));
    Value item;
    int r;
    while ((r = iter_next(I, &it, &item)) == 1) list_push(I, l, item);
    UNROOT(I, 1);
    if (!iter_end(I, &it, false) || r < 0) return false;
    *out = l;
    return true;
}

/* ---- errors ---- */

bool key_error(Interp *I, Value dict, Value key) {
    Buf b;
    buf_init(&b);
    if (!value_repr(I, key, &b)) {
        buf_free(&b);
        return false;
    }
    const char *best = NULL;
    char *best_copy = NULL;
    if (IS_STR(key) && IS_DICT(dict)) {
        Table *t = &AS_DICT(dict)->t;
        const char **cands = malloc(size_mul((size_t)(t->count ? t->count : 1), sizeof(char *)));
        if (!cands) buf_oom();
        int nc = 0;
        for (int i = 0; i < t->count; i++)
            if (!t->entries[i].deleted && IS_STR(t->entries[i].key))
                cands[nc++] = AS_STR(t->entries[i].key)->chars;
        best = closest_name(AS_STR(key)->chars, cands, nc);
        if (best) {
            best_copy = malloc(strlen(best) + 1);
            if (!best_copy) buf_oom();
            strcpy(best_copy, best);
        }
        free(cands);
    }
    nya_raise(I, ERR_KEY, "Key %s isn't in the dict.", b.data ? b.data : "?");
    if (best_copy) nya_hint(I, "Did you mean \"%s\"?", best_copy);
    free(best_copy);
    buf_free(&b);
    return false;
}

static bool index_range_error(Interp *I, Value base, int64_t i, int64_t len) {
    return nya_raise(I, ERR_INDEX, "Index %lld is out of range for %s %s of length %lld.",
                     (long long)i, article(value_type_name(base)), value_type_name(base), (long long)len);
}

/* ---- indexing ---- */

bool index_get(Interp *I, Value base, Value idx, Value *out) {
    if (IS_INSTANCE(base)) {
        int h = op_index_get(I, base, idx, out);
        if (h) return h > 0;
    }
    if (IS_DICT(base)) {
        bool found;
        Value v;
        if (!table_get(I, &AS_DICT(base)->t, idx, &v, &found)) return false;
        if (!found) return key_error(I, base, idx);
        *out = v;
        return true;
    }
    int64_t len = seq_length(base);
    if (len < 0)
        return nya_raise(I, ERR_TYPE, "Can't index into a value of type %s.",
                         value_type_name(base));
    if (!IS_INT(idx))
        return nya_raise(I, ERR_TYPE, "An index must be a whole number, got %s.",
                         value_type_name(idx));
    int64_t i = idx.as.i;
    int64_t j = i < 0 ? i + len : i;
    if (j < 0 || j >= len) return index_range_error(I, base, i, len);
    return seq_at(I, base, j, out);
}

bool index_set(Interp *I, Value base, Value idx, Value v) {
    if (IS_INSTANCE(base)) {
        int h = op_index_set(I, base, idx, v);
        if (h) return h > 0;
    }
    if (IS_DICT(base)) return table_set(I, &AS_DICT(base)->t, idx, v);
    if (!IS_LIST(base))
        return nya_raise(I, ERR_TYPE, "Can't change an item of %s %s.", article(value_type_name(base)), value_type_name(base));
    if (!IS_INT(idx))
        return nya_raise(I, ERR_TYPE, "An index must be a whole number, got %s.",
                         value_type_name(idx));
    ObjList *l = AS_LIST(base);
    int64_t i = idx.as.i, j = i < 0 ? i + l->count : i;
    if (j < 0 || j >= l->count) return index_range_error(I, base, i, l->count);
    l->items[j] = v;
    return true;
}

bool index_delete(Interp *I, Value base, Value idx) {
    if (IS_DICT(base)) {
        bool found;
        if (!table_delete(I, &AS_DICT(base)->t, idx, &found)) return false;
        return found ? true : key_error(I, base, idx);
    }
    if (!IS_LIST(base))
        return nya_raise(I, ERR_TYPE, "Can't remove an item from %s %s.", article(value_type_name(base)), value_type_name(base));
    if (!IS_INT(idx))
        return nya_raise(I, ERR_TYPE, "An index must be a whole number, got %s.",
                         value_type_name(idx));
    ObjList *l = AS_LIST(base);
    int64_t i = idx.as.i, j = i < 0 ? i + l->count : i;
    if (j < 0 || j >= l->count) return index_range_error(I, base, i, l->count);
    list_remove_at(l, (int)j);
    return true;
}

/* ---- slicing ---- */

typedef struct {
    int64_t start, step, count;
} SliceSpec;

static bool slice_bound(Interp *I, Value v, const char *what, bool *given, int64_t *out) {
    *given = !IS_VOID(v);
    if (!*given) return true;
    if (!IS_INT(v))
        return nya_raise(I, ERR_TYPE, "A slice %s must be a whole number, got %s.", what,
                         value_type_name(v));
    *out = v.as.i;
    return true;
}

/* Python's clamping rules, including negative steps. */
static bool slice_spec(Interp *I, int64_t len, Value lo, Value hi, Value st, SliceSpec *s) {
    bool has_lo, has_hi, has_st;
    int64_t a = 0, b = 0, step = 1;
    if (!slice_bound(I, lo, "start", &has_lo, &a) || !slice_bound(I, hi, "end", &has_hi, &b) ||
        !slice_bound(I, st, "step", &has_st, &step))
        return false;
    if (has_st && step == 0) return nya_raise(I, ERR_VALUE, "Slice step can't be 0.");
    if (step < -INT64_MAX) step = -INT64_MAX;
    int64_t start, stop;
    if (!has_lo) start = step < 0 ? len - 1 : 0;
    else {
        start = a < 0 ? a + len : a;
        if (start < 0) start = step < 0 ? -1 : 0;
        else if (start >= len) start = step < 0 ? len - 1 : len;
    }
    if (!has_hi) stop = step < 0 ? -1 : len;
    else {
        stop = b < 0 ? b + len : b;
        if (stop < 0) stop = step < 0 ? -1 : 0;
        else if (stop >= len) stop = step < 0 ? len - 1 : len;
    }
    int64_t count = 0;
    if (step > 0) {
        if (start < stop) count = (stop - start - 1) / step + 1;
    } else if (stop < start) {
        count = (start - stop - 1) / (-step) + 1;
    }
    s->start = start;
    s->step = step;
    s->count = count;
    return true;
}

bool slice_get(Interp *I, Value base, Value lo, Value hi, Value st, Value *out) {
    int64_t len = seq_length(base);
    if (len < 0)
        return nya_raise(I, ERR_TYPE, "Can't slice a value of type %s.", value_type_name(base));
    SliceSpec s;
    if (!slice_spec(I, len, lo, hi, st, &s)) return false;
    if (IS_STR(base)) {
        ObjStr *str = AS_STR(base);
        Buf b;
        buf_init(&b);
        if (str->ascii) {
            for (int64_t k = 0; k < s.count; k++) buf_append(&b, str->chars + s.start + k * s.step, 1);
        } else {
            size_t *offs = malloc(size_mul(str->ncp + 1, sizeof(size_t)));
            if (!offs) buf_oom();
            size_t off = 0;
            for (size_t i = 0; i < str->ncp; i++) {
                offs[i] = off;
                off += utf8_offset(str->chars + off, str->len - off, false, 1);
            }
            offs[str->ncp] = str->len;
            for (int64_t k = 0; k < s.count; k++) {
                size_t ci = (size_t)(s.start + k * s.step);
                buf_append(&b, str->chars + offs[ci], offs[ci + 1] - offs[ci]);
            }
            free(offs);
        }
        *out = V_OBJ(str_new(I, b.data ? b.data : "", b.len)); /* base is rooted */
        buf_free(&b);
        return true;
    }
    if (IS_TUPLE(base)) {
        ObjTuple *t = tuple_new(I, (int)s.count);
        ObjTuple *src = AS_TUPLE(base);
        for (int64_t k = 0; k < s.count; k++) t->items[k] = src->items[s.start + k * s.step];
        *out = V_OBJ(t);
        return true;
    }
    ObjList *l = list_new(I, (int)s.count);
    if (s.count) ROOT(I, V_OBJ(l));
    for (int64_t k = 0; k < s.count; k++) {
        Value v;
        seq_at(I, base, s.start + k * s.step, &v);
        l->items[l->count++] = v; /* capacity was reserved */
    }
    if (s.count) UNROOT(I, 1);
    *out = V_OBJ(l);
    return true;
}

bool slice_set(Interp *I, Value base, Value lo, Value hi, Value st, Value rhs) {
    if (!IS_LIST(base))
        return nya_raise(I, ERR_TYPE, "Can't assign to a slice of %s %s.", article(value_type_name(base)), value_type_name(base));
    ObjList *l = AS_LIST(base);
    SliceSpec s;
    if (!slice_spec(I, l->count, lo, hi, st, &s)) return false;
    ObjList *src;
    if (!collect_items(I, rhs, NULL, &src)) return false; /* a copy: xs[:] = xs is safe */
    ROOT(I, V_OBJ(src));
    bool ok = true;
    int k = src->count;
    if (s.step == 1) {
        int64_t start = s.start, stop = s.start + s.count;
        int64_t n = l->count;
        int64_t newn = n - (stop - start) + k;
        ok = check_size(I, (size_t)newn);
        if (ok) {
            list_reserve(I, l, (int)newn);
            if (n > stop)
                memmove(l->items + start + k, l->items + stop, (size_t)(n - stop) * sizeof(Value));
            if (k) memcpy(l->items + start, src->items, (size_t)k * sizeof(Value));
            l->count = (int)newn;
        }
    } else if (k != s.count) {
        ok = nya_raise(I, ERR_VALUE, "Can't assign %d value%s to an extended slice of %lld item%s.",
                       k, k == 1 ? "" : "s", (long long)s.count, s.count == 1 ? "" : "s");
    } else {
        for (int i = 0; i < k; i++) l->items[s.start + (int64_t)i * s.step] = src->items[i];
    }
    UNROOT(I, 1);
    return ok;
}

bool slice_delete(Interp *I, Value base, Value lo, Value hi, Value st) {
    if (!IS_LIST(base))
        return nya_raise(I, ERR_TYPE, "Can't remove a slice from %s %s.", article(value_type_name(base)), value_type_name(base));
    ObjList *l = AS_LIST(base);
    SliceSpec s;
    if (!slice_spec(I, l->count, lo, hi, st, &s)) return false;
    if (s.count == 0) return true;
    if (s.step == 1) {
        int64_t stop = s.start + s.count;
        if (l->count > stop)
            memmove(l->items + s.start, l->items + stop, (size_t)(l->count - stop) * sizeof(Value));
        l->count -= (int)s.count;
        return true;
    }
    char *del = calloc((size_t)l->count, 1);
    if (!del) buf_oom();
    for (int64_t k = 0; k < s.count; k++) del[s.start + k * s.step] = 1;
    int w = 0;
    for (int i = 0; i < l->count; i++)
        if (!del[i]) l->items[w++] = l->items[i];
    l->count = w;
    free(del);
    return true;
}

/* Evaluates the lo/hi/step of a slice node into v[0..2] (void when absent),
 * rooting each; *nr = roots pushed. */
static bool slice_parts(Interp *I, Node *n, Value v[3], int *nr) {
    Node *parts[3] = {n->as.slice.lo, n->as.slice.hi, n->as.slice.step};
    *nr = 0;
    for (int k = 0; k < 3; k++) {
        v[k] = V_VOID;
        if (!parts[k]) continue;
        if (!eval_expr(I, parts[k], &v[k])) return false;
        ROOT(I, v[k]);
        (*nr)++;
    }
    return true;
}

bool eval_slice(Interp *I, Node *n, Value base, Value *out) {
    Value v[3];
    int nr;
    bool ok = slice_parts(I, n, v, &nr);
    if (ok) {
        I->cur_node = n;
        ok = slice_get(I, base, v[0], v[1], v[2], out);
    }
    UNROOT(I, nr);
    return ok;
}

/* ---- attributes ---- */

static Value *find_in(Table *t, const char *name) {
    size_t len = strlen(name);
    return table_get_str(t, name, len, str_hash_bytes(name, len));
}

static Value make_bound(Interp *I, Value self, Value method) {
    ROOT(I, self);
    ROOT(I, method);
    ObjBound *b = (ObjBound *)gc_alloc_obj(I, sizeof(ObjBound), OBJ_BOUND);
    UNROOT(I, 2);
    b->self = self;
    b->method = method;
    return V_OBJ(b);
}

typedef struct Cands {
    const char **v;
    int n, cap;
} Cands;

static void cands_table(Cands *c, const Table *t) {
    for (int i = 0; i < t->count; i++) {
        if (t->entries[i].deleted || !IS_STR(t->entries[i].key)) continue;
        if (c->n == c->cap) {
            c->cap = c->cap ? c->cap * 2 : 16;
            c->v = realloc(c->v, size_mul((size_t)c->cap, sizeof(char *)));
            if (!c->v) buf_oom();
        }
        c->v[c->n++] = AS_STR(t->entries[i].key)->chars;
    }
}

static void cands_clan(Cands *c, const ObjClan *k) {
    for (; k; k = k->parent) {
        cands_table(c, &k->methods);
        cands_table(c, &k->attrs);
        for (int i = 0; i < k->nfields; i++) {
            if (c->n == c->cap) {
                c->cap = c->cap ? c->cap * 2 : 16;
                c->v = realloc(c->v, size_mul((size_t)c->cap, sizeof(char *)));
                if (!c->v) buf_oom();
            }
            c->v[c->n++] = k->fields[i].name->chars;
        }
    }
}

static bool no_attribute(Interp *I, Value obj, const char *name) {
    /* candidates: instance fields and the names of the clan chain, or the type's methods */
    Cands cs = {0};
    if (IS_INSTANCE(obj)) {
        cands_table(&cs, &AS_INSTANCE(obj)->fields);
        cands_clan(&cs, AS_INSTANCE(obj)->clan);
    } else if (IS_HANDLE(obj)) {
        cands_table(&cs, &AS_HANDLE(obj)->clan->methods);
    } else if (IS_CLAN(obj)) {
        cands_clan(&cs, AS_CLAN(obj));
    } else {
        int id = value_type_id(obj);
        if (id >= 0 && I->type_clans[id]) cands_table(&cs, &I->type_clans[id]->methods);
    }
    const char *best = cs.n ? closest_name(name, cs.v, cs.n) : NULL;
    char tn[96];
    if (IS_CLAN(obj)) snprintf(tn, sizeof tn, "type %s", AS_CLAN(obj)->name->chars);
    else snprintf(tn, sizeof tn, "%s", value_type_name(obj));
    if (best)
        nya_raise(I, ERR_ATTRIBUTE, "%s has no attribute '%s'. Did you mean '%s'?", tn, name, best);
    else nya_raise(I, ERR_ATTRIBUTE, "%s has no attribute '%s'.", tn, name);
    free(cs.v);
    return false;
}

Value member_bind(Interp *I, Value self, const ObjClan *where, const char *name, Value *m) {
    Value v = *m;
    bool in_methods = m == find_in((Table *)&where->methods, name);
    if (IS_FUNCTION(v) && AS_FUNCTION(v)->decl->as.func.is_static) return v; /* @static: no receiver */
    if (IS_FUNCTION(v) || (in_methods && IS_NATIVE(v))) return make_bound(I, self, v);
    return v;
}

/* Reads clan member *m through the instance `self`: a property runs its getter, anything
 * else goes through member_bind. *out unrooted. */
bool member_read(Interp *I, Value self, const ObjClan *where, const char *name, Value *m,
                 Value *out) {
    if (!IS_PROPERTY(*m)) {
        *out = member_bind(I, self, where, name, m);
        return true;
    }
    Value getter = AS_PROPERTY(*m)->getter;
    ROOT(I, self);
    ROOT(I, getter);
    bool ok = call_method(I, self, getter, 0, NULL, NULL, out);
    UNROOT(I, 2);
    return ok;
}

bool attr_get(Interp *I, Value obj, const char *name, Value *out) {
    Value *m;
    if (IS_MODULE(obj)) {
        return module_attr_get_c(I, AS_MODULE(obj), name, out);
    }
    if (IS_BREED(obj)) return breed_attr_get(I, AS_BREED(obj), name, out);
    if (IS_VARIANT(obj)) return variant_attr_get(I, AS_VARIANT(obj), name, out);
    if (IS_HANDLE(obj)) { /* the type's own attributes, then the clan's methods bound to it */
        ObjHandle *h = AS_HANDLE(obj);
        if (h->type->get) {
            ROOT(I, obj);
            ObjStr *key = str_intern(I, name, strlen(name));
            int r = h->type->get(I, obj, key, out);
            UNROOT(I, 1);
            if (r != 0) return r > 0;
        }
        if ((m = find_in(&h->clan->methods, name))) {
            *out = make_bound(I, obj, *m);
            return true;
        }
        return no_attribute(I, obj, name);
    }
    if (IS_INSTANCE(obj)) {
        ObjInstance *inst = AS_INSTANCE(obj);
        if ((m = find_in(&inst->fields, name))) {
            *out = *m;
            return true;
        }
        if (clan_field(inst->clan, name))
            return nya_raise(I, ERR_ATTRIBUTE, "'%s' is declared in %s but has no value yet.", name,
                             inst->clan->name->chars);
        ObjClan *where;
        if ((m = clan_find(inst->clan, name, &where))) {
            return member_read(I, obj, where, name, m, out);
        }
    } else if (IS_CLAN(obj)) {
        if ((m = clan_find(AS_CLAN(obj), name, NULL))) {
            *out = *m; /* unbound: called with the receiver as its first argument */
            return true;
        }
        if (clan_field(AS_CLAN(obj), name))
            return nya_raise(I, ERR_ATTRIBUTE,
                             "'%s' is an instance field of %s; read it from an instance.", name,
                             AS_CLAN(obj)->name->chars);
    } else {
        int id = value_type_id(obj);
        if (id >= 0 && I->type_clans[id] && (m = find_in(&I->type_clans[id]->methods, name))) {
            *out = make_bound(I, obj, *m);
            return true;
        }
    }
    return no_attribute(I, obj, name);
}

bool attr_set(Interp *I, Value obj, const char *name, Value v) {
    if (IS_MODULE(obj)) return module_attr_set(I, AS_MODULE(obj), name);
    if (IS_BREED(obj) || IS_VARIANT(obj)) return breed_attr_set(I);
    if (IS_HANDLE(obj)) {
        ObjHandle *h = AS_HANDLE(obj);
        if (h->type->set) {
            ROOT(I, obj);
            ROOT(I, v);
            ObjStr *key = str_intern(I, name, strlen(name));
            int r = h->type->set(I, obj, key, v);
            UNROOT(I, 2);
            if (r != 0) return r > 0;
        }
        return nya_raise(I, ERR_ATTRIBUTE, "%s attributes can't be changed.", h->clan->name->chars);
    }
    if (IS_INSTANCE(obj) && AS_INSTANCE(obj)->clan->is_record)
        return nya_raise(I, ERR_ATTRIBUTE, "%s records can't be changed.",
                         AS_INSTANCE(obj)->clan->name->chars);
    if (IS_INSTANCE(obj)) return clan_instance_set(I, AS_INSTANCE(obj), name, v);
    if (IS_CLAN(obj) && AS_CLAN(obj)->decl) return clan_attr_set(I, AS_CLAN(obj), name, v);
    return nya_raise(I, ERR_TYPE, "Can't set an attribute on a value of type %s.",
                     value_type_name(obj));
}

bool attr_delete(Interp *I, Value obj, const char *name) {
    if (IS_MODULE(obj)) return module_attr_set(I, AS_MODULE(obj), name);
    if (IS_BREED(obj) || IS_VARIANT(obj)) return breed_attr_set(I);
    if (IS_HANDLE(obj))
        return nya_raise(I, ERR_ATTRIBUTE, "%s attributes can't be changed.",
                         AS_HANDLE(obj)->clan->name->chars);
    if (IS_INSTANCE(obj) && AS_INSTANCE(obj)->clan->is_record)
        return nya_raise(I, ERR_ATTRIBUTE, "%s records can't be changed.",
                         AS_INSTANCE(obj)->clan->name->chars);
    if (!IS_INSTANCE(obj))
        return nya_raise(I, ERR_TYPE, "Can't remove an attribute from a value of type %s.",
                         value_type_name(obj));
    ObjStr *key = str_intern(I, name, strlen(name));
    bool found;
    if (!table_delete(I, &AS_INSTANCE(obj)->fields, V_OBJ(key), &found)) return false;
    if (!found) return no_attribute(I, obj, name);
    return true;
}

/* ---- assignment and shoo through postfix targets ---- */

/* Evaluates the object of a postfix target into *obj, rooted (*nr roots). */
static bool target_object(Interp *I, Node *t, Value *obj, int *nr) {
    Node *on = t->kind == N_INDEX ? t->as.index.obj
             : t->kind == N_SLICE ? t->as.slice.obj : t->as.attr.obj;
    *nr = 0;
    if (!eval_expr(I, on, obj)) return false;
    ROOT(I, *obj);
    *nr = 1;
    return true;
}

bool assign_postfix(Interp *I, Node *t, Value v) {
    Value obj, idx, parts[3];
    int nr, nr2 = 0;
    if (!target_object(I, t, &obj, &nr)) return false;
    bool ok = true;
    switch (t->kind) {
    case N_INDEX:
        ok = eval_expr(I, t->as.index.index, &idx);
        if (ok) {
            ROOT(I, idx);
            nr2 = 1;
            I->cur_node = t;
            ok = index_set(I, obj, idx, v);
        }
        break;
    case N_SLICE:
        ok = slice_parts(I, t, parts, &nr2);
        if (ok) {
            I->cur_node = t;
            ok = slice_set(I, obj, parts[0], parts[1], parts[2], v);
        }
        break;
    default:
        I->cur_node = t;
        ok = attr_set(I, obj, t->as.attr.attr, v);
        break;
    }
    UNROOT(I, nr + nr2);
    return ok;
}

bool shoo_postfix(Interp *I, Node *t) {
    Value obj, idx, parts[3];
    int nr, nr2 = 0;
    if (!target_object(I, t, &obj, &nr)) return false;
    bool ok = true;
    switch (t->kind) {
    case N_INDEX:
        ok = eval_expr(I, t->as.index.index, &idx);
        if (ok) {
            ROOT(I, idx);
            nr2 = 1;
            I->cur_node = t;
            ok = index_delete(I, obj, idx);
        }
        break;
    case N_SLICE:
        ok = slice_parts(I, t, parts, &nr2);
        if (ok) {
            I->cur_node = t;
            ok = slice_delete(I, obj, parts[0], parts[1], parts[2]);
        }
        break;
    default:
        I->cur_node = t;
        ok = attr_delete(I, obj, t->as.attr.attr);
        break;
    }
    UNROOT(I, nr + nr2);
    return ok;
}

/* ---- literals ---- */

typedef bool (*Sink)(Interp *I, Value dst, Value v);

static bool sink_list(Interp *I, Value dst, Value v) {
    list_push(I, AS_LIST(dst), v);
    return true;
}

static bool sink_set(Interp *I, Value dst, Value v) {
    return table_set(I, &AS_SET(dst)->t, v, V_VOID);
}

/* Evaluates the operand of a `*x` item and checks it can be walked. */
static bool spread_source(Interp *I, Node *star, Value *sq) {
    if (!eval_expr(I, star->as.bin.a, sq)) return false;
    if (!is_iterable(*sq)) {
        I->cur_node = star;
        return nya_raise(I, ERR_TYPE, "Can't spread a value of type %s with '*'.",
                         value_type_name(*sq));
    }
    return true;
}

/* Adds every item of a list/tuple/set literal (with *spreads) to dst. dst is
 * rooted by the caller. */
static bool fill_items(Interp *I, NodeList *items, Value dst, Sink sink) {
    for (int i = 0; i < items->count; i++) {
        Node *it = items->items[i];
        Value v;
        if (it->kind == N_STARRED) {
            if (!spread_source(I, it, &v)) return false;
            Iter iter;
            if (!iter_begin(I, v, it, &iter)) return false;
            bool ok = true;
            Value item;
            int r = 0;
            while (ok && (r = iter_next(I, &iter, &item)) == 1) {
                I->cur_node = it;
                ok = sink(I, dst, item);
            }
            bool early = !(ok && r <= 0);
            if (ok && r < 0) ok = false;
            if (!iter_end(I, &iter, early)) ok = false;
            if (!ok) return false;
        } else {
            if (!eval_expr(I, it, &v)) return false;
            I->cur_node = it;
            if (!sink(I, dst, v)) return false;
        }
    }
    return true;
}

static bool eval_dict_literal(Interp *I, Node *n, Value *out) {
    NodeList *items = &n->as.list.items;
    ObjDict *d = dict_new(I);
    ROOT(I, V_OBJ(d));
    bool ok = true;
    for (int i = 0; i < items->count && ok; i += 2) {
        Node *kn = items->items[i], *vn = items->items[i + 1];
        if (!vn) { /* **mapping */
            Value m;
            if (!(ok = eval_expr(I, kn->as.bin.a, &m))) break;
            if (!IS_DICT(m)) {
                I->cur_node = kn;
                ok = nya_raise(I, ERR_TYPE, "'**' needs a dict, got %s.", value_type_name(m));
                break;
            }
            ROOT(I, m);
            Table *t = &AS_DICT(m)->t;
            for (int j = 0; j < t->count && ok; j++)
                if (!t->entries[j].deleted)
                    ok = table_set(I, &d->t, t->entries[j].key, t->entries[j].value);
            UNROOT(I, 1);
        } else {
            Value k, v;
            if (!(ok = eval_expr(I, kn, &k))) break;
            ROOT(I, k);
            ok = eval_expr(I, vn, &v);
            if (ok) {
                I->cur_node = kn;
                ok = table_set(I, &d->t, k, v);
            }
            UNROOT(I, 1);
        }
    }
    UNROOT(I, 1);
    if (ok) *out = V_OBJ(d);
    return ok;
}

/* ---- comprehensions ---- */

/* Runs for-clause `level` of comprehension n, adding results to `result`.
 * `first` is the already-evaluated iterable of clause 0. I->env is the
 * comprehension's env. */
static bool comp_run(Interp *I, Node *n, int level, Value result, Value first) {
    NodeList *fors = &n->as.comp.fors;
    Node *cf = fors->items[level];
    Value src = first;
    if (level > 0 && !eval_expr(I, cf->as.compfor.iter, &src)) return false;
    Iter it;
    if (!iter_begin(I, src, cf->as.compfor.iter, &it)) return false;
    bool ok = true;
    BindCtx c = {.create = true};
    NodeList *targets = &cf->as.compfor.targets;
    Value item;
    int r = 0;
    while (ok && (r = iter_next(I, &it, &item)) == 1) {
        if (!NYA_POLL_INTERRUPT(I)) { /* Ctrl+C: the safe point of every comprehension iteration */
            ok = false;
            break;
        }
        ROOT(I, item);
        ok = targets->count == 1 ? bind_target(I, targets->items[0], item, &c)
                                 : unpack_targets(I, targets, item, &c);
        UNROOT(I, 1);
        for (int k = 0; ok && k < cf->as.compfor.conds.count; k++) {
            Value cv;
            ok = eval_expr(I, cf->as.compfor.conds.items[k], &cv);
            if (ok && !value_truthy(cv)) goto next_item;
        }
        if (!ok) break;
        if (level + 1 < fors->count) {
            ok = comp_run(I, n, level + 1, result, V_VOID);
        } else if (n->kind == N_DICTCOMP) {
            Value k, v;
            ok = eval_expr(I, n->as.comp.elt, &k);
            if (ok) {
                ROOT(I, k);
                ok = eval_expr(I, n->as.comp.val, &v);
                if (ok) {
                    I->cur_node = n;
                    ok = table_set(I, &AS_DICT(result)->t, k, v);
                }
                UNROOT(I, 1);
            }
        } else if (n->kind == N_GENEXP) {
            Value v;
            ok = eval_expr(I, n->as.comp.elt, &v);
            if (ok) ok = gen_drop(I, v); /* v is held by the generator while paused */
        } else {
            Value v;
            ok = eval_expr(I, n->as.comp.elt, &v);
            if (ok) {
                I->cur_node = n;
                ok = n->kind == N_LISTCOMP ? sink_list(I, result, v) : sink_set(I, result, v);
            }
        }
    next_item:;
    }
    bool early = !(ok && r <= 0);
    if (ok && r < 0) ok = false;
    if (!iter_end(I, &it, early)) ok = false;
    return ok;
}

/* Body of a generator expression, on the generator's own stack: one comprehension env
 * whose parent is the enclosing env (I->env), dropping `elt` per combination. */
bool genexp_run(Interp *I, Node *n, Value first) {
    ObjEnv *env = env_new(I, I->env, n->as.comp.local_count);
    ROOT(I, V_OBJ(env));
    I->env = env;
    bool ok = comp_run(I, n, 0, V_VOID, first);
    UNROOT(I, 1);
    return ok;
}

static bool eval_comp(Interp *I, Node *n, Value *out) {
    Value first;
    Node *iter_node = n->as.comp.fors.items[0]->as.compfor.iter;
    if (!eval_expr(I, iter_node, &first)) return false;
    if (n->kind == N_GENEXP) { /* the first iterable is checked now, like Python */
        if (!is_iterable(first)) {
            I->cur_node = iter_node;
            return nya_raise(I, ERR_TYPE, "Can't loop over %s.", value_type_name(first));
        }
        ROOT(I, first);
        bool ok = genexp_new(I, n, first, out);
        UNROOT(I, 1);
        return ok;
    }
    ROOT(I, first);
    Value result = n->kind == N_LISTCOMP ? V_OBJ(list_new(I, 0))
                 : n->kind == N_SETCOMP ? V_OBJ(set_new(I)) : V_OBJ(dict_new(I));
    ROOT(I, result);
    ObjEnv *env = env_new(I, I->env, n->as.comp.local_count);
    ROOT(I, V_OBJ(env));
    ObjEnv *saved = I->env;
    I->env = env;
    bool ok = comp_run(I, n, 0, result, first);
    I->env = saved;
    UNROOT(I, 3);
    if (ok) *out = result;
    return ok;
}

bool eval_collection(Interp *I, Node *n, Value *out) {
    NodeList *items = &n->as.list.items;
    switch (n->kind) {
    case N_LIST: {
        ObjList *l = list_new(I, items->count);
        ROOT(I, V_OBJ(l));
        bool ok = fill_items(I, items, V_OBJ(l), sink_list);
        UNROOT(I, 1);
        if (ok) *out = V_OBJ(l);
        return ok;
    }
    case N_SET: {
        ObjSet *s = set_new(I);
        ROOT(I, V_OBJ(s));
        bool ok = fill_items(I, items, V_OBJ(s), sink_set);
        UNROOT(I, 1);
        if (ok) *out = V_OBJ(s);
        return ok;
    }
    case N_TUPLE: {
        bool spread = false;
        for (int i = 0; i < items->count; i++)
            if (items->items[i]->kind == N_STARRED) spread = true;
        if (spread) {
            ObjList *l = list_new(I, items->count);
            ROOT(I, V_OBJ(l));
            bool ok = fill_items(I, items, V_OBJ(l), sink_list);
            if (ok) {
                ObjTuple *t = tuple_new(I, l->count);
                for (int i = 0; i < l->count; i++) t->items[i] = l->items[i];
                *out = V_OBJ(t);
            }
            UNROOT(I, 1);
            return ok;
        }
        ObjTuple *t = tuple_new(I, items->count); /* items start void: safe to mark */
        ROOT(I, V_OBJ(t));
        for (int i = 0; i < items->count; i++) {
            Value v;
            if (!eval_expr(I, items->items[i], &v)) {
                UNROOT(I, 1);
                return false;
            }
            t->items[i] = v;
        }
        UNROOT(I, 1);
        *out = V_OBJ(t);
        return true;
    }
    case N_DICT: return eval_dict_literal(I, n, out);
    default: return eval_comp(I, n, out);
    }
}

/* ---- helpers shared by the method files (declared in methods.h) ---- */

#include "methods.h"

void method_add(Interp *I, int type_id, const char *name, NativeFn fn) {
    ObjNative *nat = native_new(I, name, fn, 0, -1); /* args_bind validates */
    nat->is_method = true;
    nat->self_type = type_id;
    ROOT(I, V_OBJ(nat));
    ObjStr *key = str_intern(I, name, strlen(name));
    table_set(I, &I->type_clans[type_id]->methods, V_OBJ(key), V_OBJ(nat));
    UNROOT(I, 1);
}

bool args_bind(Interp *I, const char *fname, int argc, Value *argv, ObjDict *kwargs, int nreq,
               int nparams, const char *const *names, Value *out) {
    if (argc > nparams)
        return nya_raise(I, ERR_TYPE, "%s() takes %s%d argument%s but got %d.", fname,
                         nreq == nparams ? "" : "at most ", nparams, nparams == 1 ? "" : "s", argc);
    for (int i = 0; i < nparams; i++) out[i] = i < argc ? argv[i] : V_UNDEF;
    if (kwargs) {
        for (int j = 0; j < kwargs->t.count; j++) {
            struct Entry *e = &kwargs->t.entries[j];
            if (e->deleted) continue;
            const char *key = AS_STR(e->key)->chars;
            int hit = -1;
            for (int i = 0; i < nparams; i++)
                if (strcmp(names[i], key) == 0) hit = i;
            if (hit < 0)
                return nya_raise(I, ERR_TYPE, "%s() got an unexpected argument '%s'.", fname, key);
            if (!IS_UNDEF(out[hit]))
                return nya_raise(I, ERR_TYPE, "%s() got multiple values for argument '%s'.", fname,
                                 key);
            out[hit] = e->value;
        }
    }
    for (int i = 0; i < nreq; i++)
        if (IS_UNDEF(out[i]))
            return nya_raise(I, ERR_TYPE, "%s() is missing argument '%s'.", fname, names[i]);
    return true;
}

bool arg_int(Interp *I, const char *fname, const char *pname, Value v, int64_t *out) {
    if (!IS_INT(v))
        return nya_raise(I, ERR_TYPE, "%s() argument '%s' must be a whole number, got %s.", fname,
                         pname, value_type_name(v));
    *out = v.as.i;
    return true;
}

bool arg_str(Interp *I, const char *fname, const char *pname, Value v, ObjStr **out) {
    if (!IS_STR(v))
        return nya_raise(I, ERR_TYPE, "%s() argument '%s' must be a str, got %s.", fname, pname,
                         value_type_name(v));
    *out = AS_STR(v);
    return true;
}

bool arg_bool(Interp *I, const char *fname, const char *pname, Value v, bool *out) {
    if (!IS_BOOL(v))
        return nya_raise(I, ERR_TYPE, "%s() argument '%s' must be awake or asleep, got %s.", fname,
                         pname, value_type_name(v));
    *out = v.as.b;
    return true;
}

bool arg_func(Interp *I, const char *fname, const char *pname, Value v) {
    if (IS_FUNCTION(v) || IS_NATIVE(v) || IS_BOUND(v) || IS_CLAN(v) ||
        (IS_VARIANT(v) && AS_VARIANT(v)->is_ctor))
        return true;
    return nya_raise(I, ERR_TYPE, "%s() argument '%s' must be a function, got %s.", fname, pname,
                     value_type_name(v));
}

bool arg_num(Interp *I, const char *fname, const char *pname, Value v, double *out) {
    if (IS_INT(v)) *out = (double)v.as.i;
    else if (IS_FLOAT(v)) *out = v.as.f;
    else
        return nya_raise(I, ERR_TYPE, "%s() argument '%s' must be a number, got %s.", fname, pname,
                         value_type_name(v));
    return true;
}

bool arg_list(Interp *I, const char *fname, const char *pname, Value v, ObjList **out) {
    if (!IS_LIST(v))
        return nya_raise(I, ERR_TYPE, "%s() argument '%s' must be a list, got %s.", fname, pname,
                         value_type_name(v));
    *out = AS_LIST(v);
    return true;
}
