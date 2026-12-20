/* Collections support shared by the evaluator and the method files: iteration,
 * indexing, slicing, attribute access, collection literals and comprehensions.
 * All Values passed in must be rooted by the caller; results are unrooted. */
#ifndef NYA_COLLECTIONS_H
#define NYA_COLLECTIONS_H

#include "ast.h"
#include "interp.h"

/* How a binding statement treats a name (eval.c). */
typedef struct {
    bool decl;   /* cat/fixed: create or rebind, record fixed/type */
    bool create; /* walrus/for: assign, but create a missing global */
    bool fixed;
    Node *type;  /* declared type of a single-name decl, else NULL */
} BindCtx;

/* eval.c */
bool bind_target(Interp *I, Node *t, Value v, const BindCtx *c);
bool unpack_targets(Interp *I, NodeList *targets, Value v, const BindCtx *c);
/* Binds v (rooted by the caller) to the name node n like an assignment of the given kind. */
bool eval_bind_name(Interp *I, Node *n, Value v, const BindCtx *c);
/* The values `nt` targets with a *star target at `star` (-1: none) would get from v: the same
 * checks and errors as unpack_targets, items written to out[0..nt) (GC-marked by the caller). */
bool unpack_values(Interp *I, Value v, int nt, int star, Value *out);

/* Raises OverflowError "Result is too big." when n exceeds 2^30. */
bool check_size(Interp *I, size_t n);

/* ---- iteration (what a `for` loop can walk) ---- */
typedef struct Iter {
    Value src; /* must stay rooted while iterating */
    Node *at;  /* error position */
    Table *tab;
    int64_t i, len;
    size_t off;
    int live0;
    bool rooted; /* iter_begin rooted src (iter_end unroots it) */
    bool owned;  /* src is a temporary call result (f(), pipes): an early exit closes a paused generator */
} Iter;
bool is_iterable(Value v);
/* An instance loops over its `iterate` result (checked), or is its own iterator when it only has
 * `next`; other values come back as they are. *out is unrooted. false = error raised. */
bool iter_source(Interp *I, Value v, Value *out);
/* TypeError "Can't loop over <type>." (at `at`) if v is not iterable. */
/* Roots v (until iter_end) on success; roots nothing on failure. */
bool iter_begin(Interp *I, Value v, Node *at, Iter *it);
/* 1 = *out is the next item (unrooted), 0 = done, -1 = error raised (a dict or
 * set that changed size). */
int iter_next(Interp *I, Iter *it, Value *out);
/* EVERY successful iter_begin needs exactly one iter_end on every exit path (the root stack
 * must be at the height iter_begin left it). early = the loop stopped before iter_next
 * said done/error. Unroots src; if early and owned and src is a paused generator, closes it.
 * A pending error is parked around the close and wins over a close error. false = the close
 * raised an error and none was pending (it is now pending). */
bool iter_end(Interp *I, Iter *it, bool early);
/* Advances an iter() object: same results as iter_next. The iterator must be rooted. */
int iterobj_next(Interp *I, ObjIter *o, Value *out);
/* New list (unrooted) with every item of the iterable v. */
bool collect_items(Interp *I, Value v, Node *at, ObjList **out);
/* Generator-expression body (runs on the generator's own stack): drops elt per combination. */
bool genexp_run(Interp *I, Node *n, Value first);
/* generator, ObjIter, file or instance: map/filter/zip/enumerate over one of these stay lazy. */
bool is_lazy_source(Value v);

/* ---- sequences ---- */
int64_t seq_length(Value v); /* list/tuple/str/range length, else -1 */
bool seq_at(Interp *I, Value v, int64_t i, Value *out); /* 0 <= i < length */
void list_insert_at(Interp *I, ObjList *l, int i, Value v);
void list_remove_at(ObjList *l, int i);

/* ---- indexing, slicing, attributes ---- */
bool index_get(Interp *I, Value base, Value idx, Value *out);
bool index_set(Interp *I, Value base, Value idx, Value v);
bool index_delete(Interp *I, Value base, Value idx);
/* lo/hi/step are ints or void. Slicing a range gives a list. */
bool slice_get(Interp *I, Value base, Value lo, Value hi, Value step, Value *out);
bool slice_set(Interp *I, Value base, Value lo, Value hi, Value step, Value rhs);
bool slice_delete(Interp *I, Value base, Value lo, Value hi, Value step);
/* KeyError `Key "x" isn't in the dict.` (+ hint when a string key is close). */
bool key_error(Interp *I, Value dict, Value key);
bool attr_get(Interp *I, Value obj, const char *name, Value *out);
/* eval.c: binds a match capture (match.c). v rooted by the caller. */
bool bind_capture(Interp *I, const Node *at, const char *name, int depth, int slot, Value v);
/* A member `m` found by clan_find (in clan `where`) read through the receiver `self`: any user
 * function binds to it, a native only when it sits in a `methods` table; else `*m` as is.
 * Result unrooted. */
Value member_bind(Interp *I, Value self, const ObjClan *where, const char *name, Value *m);
/* Reads a clan member through an instance (property getters run). *out unrooted. */
bool member_read(Interp *I, Value self, const ObjClan *where, const char *name, Value *m,
                 Value *out);
bool attr_set(Interp *I, Value obj, const char *name, Value v);
bool attr_delete(Interp *I, Value obj, const char *name);

/* x[i] = v, x[a:b] = v, x.name = v with the target node t (evaluates the base). */
bool assign_postfix(Interp *I, Node *t, Value v);
/* shoo x[i] / x[a:b] / x.name */
bool shoo_postfix(Interp *I, Node *t);
/* Evaluates the lo/hi/step of slice node n and slices `base`. */
bool eval_slice(Interp *I, Node *n, Value base, Value *out);

/* `*v` inside a list or set literal (star = the N_STARRED node): every item of v added to dst. */
bool spread_into(Interp *I, Node *star, Value v, Value dst, bool to_set);
/* `**m` inside a dict literal (kn = the N_DOUBLESTARRED node): m's entries added to d. */
bool dict_merge_into(Interp *I, Node *kn, Value m, ObjDict *d);

/* List, tuple, set, dict literals and the three comprehensions. */
bool eval_collection(Interp *I, Node *n, Value *out);

#endif
