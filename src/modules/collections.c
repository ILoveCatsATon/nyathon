/* Built-in module `collections`. Every function takes the collection
 * FIRST and accepts any iterable; results are new lists (or dicts / tuples). Callbacks run user
 * code, so every function walks a private copy made by collect_items (rooted for the whole
 * call) and roots each callback result before the next call. `Stack` and `Queue` are handles
 * (src/handle.h) that own an ObjList marked by their `mark`. */
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "collections.h"
#include "common.h"
#include "errors.h"
#include "gc.h"
#include "handle.h"
#include "methods.h"
#include "modules.h"
#include "object.h"
#include "table.h"
#include "call.h"

#define FN(name) \
    static bool name(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out)

/* The private copy of an iterable (unrooted result). */
static bool items_of(Interp *I, Value xs, ObjList **out) {
    return collect_items(I, xs, I->cur_node, out);
}

/* ---- sort reverse count counter ---- */

FN(c_sort) {
    BIND("collections.sort", 1, "xs", "key", "reverse");
    Value key = IS_UNDEF(a[1]) ? V_VOID : a[1];
    if (!IS_VOID(key) && !arg_func(I, "collections.sort", "key", key)) return false;
    bool rev = false;
    if (!IS_UNDEF(a[2]) && !arg_bool(I, "collections.sort", "reverse", a[2], &rev)) return false;
    ObjList *items, *res;
    if (!items_of(I, a[0], &items)) return false;
    ROOT(I, V_OBJ(items));
    bool ok = list_sorted_copy(I, items, key, rev, &res);
    UNROOT(I, 1);
    if (ok) *out = V_OBJ(res);
    return ok;
}

FN(c_reverse) {
    BIND("collections.reverse", 1, "xs");
    ObjList *items;
    if (!items_of(I, a[0], &items)) return false;
    ROOT(I, V_OBJ(items));
    int n = items->count;
    ObjList *res = list_new(I, n);
    for (int i = 0; i < n; i++) res->items[i] = items->items[n - 1 - i];
    res->count = n;
    UNROOT(I, 1);
    *out = V_OBJ(res);
    return true;
}

FN(c_count) {
    BIND("collections.count", 2, "xs", "value");
    ObjList *items;
    if (!items_of(I, a[0], &items)) return false;
    ROOT(I, V_OBJ(items));
    int64_t n = 0;
    bool ok = true;
    for (int i = 0; i < items->count && ok; i++) {
        bool eq;
        if (!(ok = value_equal(I, items->items[i], a[1], &eq))) break;
        if (eq) n++;
    }
    UNROOT(I, 1);
    if (ok) *out = V_INT(n);
    return ok;
}

FN(c_counter) {
    BIND("collections.counter", 1, "xs");
    ObjList *items;
    if (!items_of(I, a[0], &items)) return false;
    ROOT(I, V_OBJ(items));
    ObjDict *d = dict_new(I);
    ROOT(I, V_OBJ(d));
    bool ok = true;
    for (int i = 0; i < items->count && ok; i++) {
        Value item = items->items[i], cur;
        bool found;
        if (!(ok = table_get(I, &d->t, item, &cur, &found))) break;
        ok = table_set(I, &d->t, item, V_INT(found ? cur.as.i + 1 : 1));
    }
    UNROOT(I, 2);
    if (ok) *out = V_OBJ(d);
    return ok;
}

/* ---- map filter reduce find index_of ---- */

FN(c_map) {
    BIND("collections.map", 2, "xs", "fn");
    if (!arg_func(I, "collections.map", "fn", a[1])) return false;
    ObjList *items;
    if (!items_of(I, a[0], &items)) return false;
    ROOT(I, V_OBJ(items));
    ObjList *res = list_new(I, items->count);
    ROOT(I, V_OBJ(res));
    bool ok = true;
    for (int i = 0; i < items->count && ok; i++) {
        Value item = items->items[i], r;
        if (!(ok = call_value(I, a[1], 1, &item, NULL, &r))) break;
        list_push(I, res, r);
    }
    UNROOT(I, 2);
    if (ok) *out = V_OBJ(res);
    return ok;
}

FN(c_filter) {
    BIND("collections.filter", 2, "xs", "fn");
    if (!arg_func(I, "collections.filter", "fn", a[1])) return false;
    ObjList *items;
    if (!items_of(I, a[0], &items)) return false;
    ROOT(I, V_OBJ(items));
    ObjList *res = list_new(I, 0);
    ROOT(I, V_OBJ(res));
    bool ok = true;
    for (int i = 0; i < items->count && ok; i++) {
        Value item = items->items[i], r;
        if (!(ok = call_value(I, a[1], 1, &item, NULL, &r))) break;
        if (value_truthy(r)) list_push(I, res, item);
    }
    UNROOT(I, 2);
    if (ok) *out = V_OBJ(res);
    return ok;
}

FN(c_reduce) {
    BIND("collections.reduce", 2, "xs", "fn", "start");
    if (!arg_func(I, "collections.reduce", "fn", a[1])) return false;
    bool has_start = !IS_UNDEF(a[2]); /* an explicit start=void IS a start value */
    ObjList *items;
    if (!items_of(I, a[0], &items)) return false;
    if (items->count == 0 && !has_start)
        return nya_raise(I, ERR_VALUE, "collections.reduce() of an empty collection needs a start value.");
    ROOT(I, V_OBJ(items));
    ObjList *box = list_new(I, 1); /* holds the accumulator, rooted */
    ROOT(I, V_OBJ(box));
    box->count = 1;
    int first = 0;
    if (has_start) {
        box->items[0] = a[2];
    } else {
        box->items[0] = items->items[0];
        first = 1;
    }
    bool ok = true;
    for (int i = first; i < items->count && ok; i++) {
        Value args[2] = {box->items[0], items->items[i]}, r;
        if (!(ok = call_value(I, a[1], 2, args, NULL, &r))) break;
        box->items[0] = r;
    }
    if (ok) *out = box->items[0];
    UNROOT(I, 2);
    return ok;
}

FN(c_find) {
    BIND("collections.find", 2, "xs", "fn");
    if (!arg_func(I, "collections.find", "fn", a[1])) return false;
    ObjList *items;
    if (!items_of(I, a[0], &items)) return false;
    ROOT(I, V_OBJ(items));
    Value found = V_VOID;
    bool ok = true;
    for (int i = 0; i < items->count && ok; i++) {
        Value item = items->items[i], r;
        if (!(ok = call_value(I, a[1], 1, &item, NULL, &r))) break;
        if (value_truthy(r)) {
            found = item;
            break;
        }
    }
    UNROOT(I, 1);
    if (ok) *out = found;
    return ok;
}

FN(c_index_of) {
    BIND("collections.index_of", 2, "xs", "value");
    ObjList *items;
    if (!items_of(I, a[0], &items)) return false;
    ROOT(I, V_OBJ(items));
    int64_t at = -1;
    bool ok = true;
    for (int i = 0; i < items->count && ok; i++) {
        bool eq;
        if (!(ok = value_equal(I, items->items[i], a[1], &eq))) break;
        if (eq) {
            at = i;
            break;
        }
    }
    UNROOT(I, 1);
    if (ok) *out = V_INT(at);
    return ok;
}

/* ---- unique flatten chunk ---- */

FN(c_unique) {
    BIND("collections.unique", 1, "xs");
    ObjList *items;
    if (!items_of(I, a[0], &items)) return false;
    ROOT(I, V_OBJ(items));
    ObjSet *seen = set_new(I);
    ROOT(I, V_OBJ(seen));
    ObjList *res = list_new(I, 0);
    ROOT(I, V_OBJ(res));
    bool ok = true;
    for (int i = 0; i < items->count && ok; i++) {
        Value item = items->items[i];
        bool found;
        if (!(ok = table_get(I, &seen->t, item, NULL, &found))) break;
        if (found) continue;
        if (!(ok = table_set(I, &seen->t, item, V_VOID))) break;
        list_push(I, res, item);
    }
    UNROOT(I, 3);
    if (ok) *out = V_OBJ(res);
    return ok;
}

FN(c_flatten) {
    BIND("collections.flatten", 1, "xs");
    ObjList *items;
    if (!items_of(I, a[0], &items)) return false;
    ROOT(I, V_OBJ(items));
    ObjList *res = list_new(I, 0);
    ROOT(I, V_OBJ(res));
    bool ok = true;
    for (int i = 0; i < items->count && ok; i++) {
        Value item = items->items[i];
        if (is_iterable(item) && !IS_STR(item)) { /* a str stays whole */
            ObjList *sub;
            if (!(ok = items_of(I, item, &sub))) break;
            ROOT(I, V_OBJ(sub));
            for (int j = 0; j < sub->count; j++) list_push(I, res, sub->items[j]);
            UNROOT(I, 1);
        } else {
            list_push(I, res, item);
        }
    }
    UNROOT(I, 2);
    if (ok) *out = V_OBJ(res);
    return ok;
}

FN(c_chunk) {
    BIND("collections.chunk", 2, "xs", "size");
    int64_t size;
    if (!arg_int(I, "collections.chunk", "size", a[1], &size)) return false;
    if (size < 1)
        return nya_raise(I, ERR_VALUE, "collections.chunk() needs size >= 1, got %lld.", (long long)size);
    ObjList *items;
    if (!items_of(I, a[0], &items)) return false;
    ROOT(I, V_OBJ(items));
    ObjList *res = list_new(I, 0);
    ROOT(I, V_OBJ(res));
    int n = items->count;
    for (int i = 0; i < n; i += (int)(size > n ? n : size)) {
        int64_t end = (int64_t)i + size;
        if (end > n) end = n;
        ObjList *piece = list_new(I, (int)(end - i));
        ROOT(I, V_OBJ(piece));
        for (int j = i; j < end; j++) piece->items[j - i] = items->items[j];
        piece->count = (int)(end - i);
        list_push(I, res, V_OBJ(piece));
        UNROOT(I, 1);
    }
    UNROOT(I, 2);
    *out = V_OBJ(res);
    return true;
}

/* ---- group_by partition ---- */

FN(c_group_by) {
    BIND("collections.group_by", 2, "xs", "key");
    if (!arg_func(I, "collections.group_by", "key", a[1])) return false;
    ObjList *items;
    if (!items_of(I, a[0], &items)) return false;
    ROOT(I, V_OBJ(items));
    ObjDict *d = dict_new(I);
    ROOT(I, V_OBJ(d));
    bool ok = true;
    for (int i = 0; i < items->count && ok; i++) {
        Value item = items->items[i], k, grp;
        if (!(ok = call_value(I, a[1], 1, &item, NULL, &k))) break;
        ROOT(I, k);
        bool found;
        ok = table_get(I, &d->t, k, &grp, &found);
        if (ok && !found) {
            ObjList *l = list_new(I, 0);
            grp = V_OBJ(l);
            ROOT(I, grp);
            ok = table_set(I, &d->t, k, grp);
            UNROOT(I, 1);
        }
        if (ok) list_push(I, AS_LIST(grp), item);
        UNROOT(I, 1);
    }
    UNROOT(I, 2);
    if (ok) *out = V_OBJ(d);
    return ok;
}

FN(c_partition) {
    BIND("collections.partition", 2, "xs", "fn");
    if (!arg_func(I, "collections.partition", "fn", a[1])) return false;
    ObjList *items;
    if (!items_of(I, a[0], &items)) return false;
    ROOT(I, V_OBJ(items));
    ObjList *yes = list_new(I, 0);
    ROOT(I, V_OBJ(yes));
    ObjList *no = list_new(I, 0);
    ROOT(I, V_OBJ(no));
    bool ok = true;
    for (int i = 0; i < items->count && ok; i++) {
        Value item = items->items[i], r;
        if (!(ok = call_value(I, a[1], 1, &item, NULL, &r))) break;
        list_push(I, value_truthy(r) ? yes : no, item);
    }
    if (ok) {
        ObjTuple *t = tuple_new(I, 2);
        t->items[0] = V_OBJ(yes);
        t->items[1] = V_OBJ(no);
        *out = V_OBJ(t);
    }
    UNROOT(I, 3);
    return ok;
}

/* ---- take skip min_by max_by ---- */

static bool take_skip(Interp *I, const char *fq, int argc, Value *argv, ObjDict *kwargs, bool take,
                      Value *out) {
    BIND(fq, 2, "xs", "n");
    int64_t n;
    if (!arg_int(I, fq, "n", a[1], &n)) return false;
    if (n < 0) return nya_raise(I, ERR_VALUE, "%s() needs n >= 0, got %lld.", fq, (long long)n);
    ObjList *items;
    if (!items_of(I, a[0], &items)) return false;
    ROOT(I, V_OBJ(items));
    int64_t cnt = items->count, from = take ? 0 : (n < cnt ? n : cnt),
            to = take ? (n < cnt ? n : cnt) : cnt;
    ObjList *res = list_new(I, (int)(to - from));
    for (int64_t i = from; i < to; i++) res->items[i - from] = items->items[i];
    res->count = (int)(to - from);
    UNROOT(I, 1);
    *out = V_OBJ(res);
    return true;
}

FN(c_take) { return take_skip(I, "collections.take", argc, argv, kwargs, true, out); }
FN(c_skip) { return take_skip(I, "collections.skip", argc, argv, kwargs, false, out); }

/* The item with the smallest (or, `want_max`, largest) key; the first one wins ties. */
static bool extreme_by(Interp *I, const char *fq, int argc, Value *argv, ObjDict *kwargs,
                       bool want_max, Value *out) {
    BIND(fq, 2, "xs", "key");
    if (!arg_func(I, fq, "key", a[1])) return false;
    ObjList *items;
    if (!items_of(I, a[0], &items)) return false;
    if (items->count == 0) return nya_raise(I, ERR_VALUE, "%s() of an empty collection.", fq);
    ROOT(I, V_OBJ(items));
    ObjList *best = list_new(I, 2); /* best item, best key: rooted */
    ROOT(I, V_OBJ(best));
    best->count = 2;
    best->items[0] = items->items[0];
    best->items[1] = V_VOID;
    bool ok = true;
    for (int i = 0; i < items->count && ok; i++) {
        Value item = items->items[i], k;
        if (!(ok = call_value(I, a[1], 1, &item, NULL, &k))) break;
        if (i == 0) {
            best->items[1] = k;
            continue;
        }
        ROOT(I, k);
        bool better;
        ok = want_max ? value_less(I, best->items[1], k, &better)
                      : value_less(I, k, best->items[1], &better);
        UNROOT(I, 1);
        if (ok && better) {
            best->items[0] = item;
            best->items[1] = k;
        }
    }
    if (ok) *out = best->items[0];
    UNROOT(I, 2);
    return ok;
}

FN(c_min_by) { return extreme_by(I, "collections.min_by", argc, argv, kwargs, false, out); }
FN(c_max_by) { return extreme_by(I, "collections.max_by", argc, argv, kwargs, true, out); }

/* ---- Stack and Queue (handles) ---- */

typedef struct Seq {
    ObjList *items; /* Stack: top = last; Queue: front = first */
} Seq;

static void seq_free(void *data) { free(data); }
static void seq_mark(Interp *I, void *data) { gc_mark_obj(I, (Obj *)((Seq *)data)->items); }

static bool seq_construct(Interp *I, ObjClan *c, const char *fname, int argc, Value *argv,
                          ObjDict *kwargs, Value *out) {
    BIND(fname, 0, "items");
    ObjList *items;
    if (IS_UNDEF(a[0]) || IS_VOID(a[0])) items = list_new(I, 0);
    else if (!items_of(I, a[0], &items)) return false;
    ROOT(I, V_OBJ(items));
    Seq *s = malloc(sizeof *s);
    if (!s) buf_oom();
    s->items = items;
    bool ok = handle_new(I, c, s, out);
    if (!ok) free(s); /* never leak the Seq if handle_new fails */
    UNROOT(I, 1);
    return ok;
}

static bool seq_repr(Interp *I, const char *name, Value self, Buf *out) {
    Seq *s = (Seq *)AS_HANDLE(self)->data;
    ObjList *l = s->items;
    ROOT(I, V_OBJ(l));
    buf_appendf(out, "%s(", name);
    bool ok = value_repr_nested(I, V_OBJ(l), out);
    UNROOT(I, 1);
    if (ok) buf_append(out, ")", 1);
    return ok;
}

static const HandleType STACK_TYPE, QUEUE_TYPE;

#define SEQ_SELF(type, fname)                                              \
    Seq *s_;                                                               \
    do {                                                                   \
        void *d_;                                                          \
        if (!handle_self(I, self, &(type), fname, &d_)) return false;      \
        s_ = (Seq *)d_;                                                    \
    } while (0)

static bool stack_construct(Interp *I, ObjClan *c, int argc, Value *argv, ObjDict *kwargs, Value *out) {
    return seq_construct(I, c, "Stack", argc, argv, kwargs, out);
}
static bool queue_construct(Interp *I, ObjClan *c, int argc, Value *argv, ObjDict *kwargs, Value *out) {
    return seq_construct(I, c, "Queue", argc, argv, kwargs, out);
}
static bool stack_repr(Interp *I, Value self, Buf *out) { return seq_repr(I, "Stack", self, out); }
static bool queue_repr(Interp *I, Value self, Buf *out) { return seq_repr(I, "Queue", self, out); }

FN(stack_push) {
    SEQ_SELF(STACK_TYPE, "Stack.push");
    BIND("Stack.push", 1, "value");
    list_push(I, s_->items, a[0]);
    *out = V_VOID;
    return true;
}
FN(stack_pop) {
    SEQ_SELF(STACK_TYPE, "Stack.pop");
    BIND0("Stack.pop");
    if (s_->items->count == 0) return nya_raise(I, ERR_INDEX, "Can't pop from an empty Stack.");
    *out = s_->items->items[--s_->items->count];
    return true;
}
FN(stack_peek) {
    SEQ_SELF(STACK_TYPE, "Stack.peek");
    BIND0("Stack.peek");
    if (s_->items->count == 0) return nya_raise(I, ERR_INDEX, "Can't peek at an empty Stack.");
    *out = s_->items->items[s_->items->count - 1];
    return true;
}
FN(stack_is_empty) {
    SEQ_SELF(STACK_TYPE, "Stack.is_empty");
    BIND0("Stack.is_empty");
    *out = V_BOOL(s_->items->count == 0);
    return true;
}
FN(stack_size) {
    SEQ_SELF(STACK_TYPE, "Stack.size");
    BIND0("Stack.size");
    *out = V_INT(s_->items->count);
    return true;
}

FN(queue_enqueue) {
    SEQ_SELF(QUEUE_TYPE, "Queue.enqueue");
    BIND("Queue.enqueue", 1, "value");
    list_push(I, s_->items, a[0]);
    *out = V_VOID;
    return true;
}
FN(queue_dequeue) {
    SEQ_SELF(QUEUE_TYPE, "Queue.dequeue");
    BIND0("Queue.dequeue");
    if (s_->items->count == 0) return nya_raise(I, ERR_INDEX, "Can't dequeue from an empty Queue.");
    *out = s_->items->items[0];
    list_remove_at(s_->items, 0);
    return true;
}
FN(queue_peek) {
    SEQ_SELF(QUEUE_TYPE, "Queue.peek");
    BIND0("Queue.peek");
    if (s_->items->count == 0) return nya_raise(I, ERR_INDEX, "Can't peek at an empty Queue.");
    *out = s_->items->items[0];
    return true;
}
FN(queue_is_empty) {
    SEQ_SELF(QUEUE_TYPE, "Queue.is_empty");
    BIND0("Queue.is_empty");
    *out = V_BOOL(s_->items->count == 0);
    return true;
}
FN(queue_size) {
    SEQ_SELF(QUEUE_TYPE, "Queue.size");
    BIND0("Queue.size");
    *out = V_INT(s_->items->count);
    return true;
}

static const HandleType STACK_TYPE = {
    "Stack", "collections.Stack()", stack_construct, seq_free, seq_mark, NULL, NULL, stack_repr, NULL,
};
static const HandleType QUEUE_TYPE = {
    "Queue", "collections.Queue()", queue_construct, seq_free, seq_mark, NULL, NULL, queue_repr, NULL,
};

bool mod_collections_init(Interp *I, ObjModule *m) {
    ObjClan *st = handle_clan_new(I, &STACK_TYPE);
    if (!native_clan_set(I, "collections.Stack", st)) return false;
    handle_method_add(I, st, "push", stack_push);
    handle_method_add(I, st, "pop", stack_pop);
    handle_method_add(I, st, "peek", stack_peek);
    handle_method_add(I, st, "is_empty", stack_is_empty);
    handle_method_add(I, st, "size", stack_size);
    ObjClan *qu = handle_clan_new(I, &QUEUE_TYPE);
    if (!native_clan_set(I, "collections.Queue", qu)) return false;
    handle_method_add(I, qu, "enqueue", queue_enqueue);
    handle_method_add(I, qu, "dequeue", queue_dequeue);
    handle_method_add(I, qu, "peek", queue_peek);
    handle_method_add(I, qu, "is_empty", queue_is_empty);
    handle_method_add(I, qu, "size", queue_size);
    if (!module_add_value(I, m, "Stack", V_OBJ(st))) return false;
    if (!module_add_value(I, m, "Queue", V_OBJ(qu))) return false;
    static const struct {
        const char *name, *qual;
        NativeFn fn;
    } fns[] = {
        {"sort", "collections.sort", c_sort}, {"reverse", "collections.reverse", c_reverse},
        {"count", "collections.count", c_count}, {"counter", "collections.counter", c_counter},
        {"filter", "collections.filter", c_filter}, {"map", "collections.map", c_map},
        {"reduce", "collections.reduce", c_reduce}, {"find", "collections.find", c_find},
        {"index_of", "collections.index_of", c_index_of}, {"unique", "collections.unique", c_unique},
        {"flatten", "collections.flatten", c_flatten}, {"chunk", "collections.chunk", c_chunk},
        {"group_by", "collections.group_by", c_group_by},
        {"partition", "collections.partition", c_partition}, {"take", "collections.take", c_take},
        {"skip", "collections.skip", c_skip}, {"min_by", "collections.min_by", c_min_by},
        {"max_by", "collections.max_by", c_max_by},
    };
    for (size_t i = 0; i < sizeof fns / sizeof fns[0]; i++)
        if (!module_add_fn(I, m, fns[i].name, fns[i].qual, fns[i].fn)) return false;
    return true;
}
