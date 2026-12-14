/* Object constructors and value identity/hash/equality semantics.
 * Every constructor may collect: pass already-rooted object arguments (the
 * env/clan/instance constructors also root theirs internally). A returned
 * object is unrooted: ROOT it before the next allocation. */
#ifndef NYA_OBJECT_H
#define NYA_OBJECT_H

#include "buf.h"
#include "common.h"
#include "gc.h"
#include "interp.h"
#include "value.h"

ObjStr *str_new(Interp *I, const char *s, size_t len); /* copies; FNV-1a 64 hash */
ObjStr *str_intern(Interp *I, const char *s, size_t len); /* strong table */
uint64_t str_hash_bytes(const char *s, size_t len);

ObjList *list_new(Interp *I, int cap);
void list_push(Interp *I, ObjList *l, Value v); /* roots l and v itself */
ObjTuple *tuple_new(Interp *I, int count);      /* items start as void */
ObjDict *dict_new(Interp *I);
ObjSet *set_new(Interp *I);
ObjRange *range_new(Interp *I, int64_t start, int64_t end, int64_t step, bool exclusive);
ObjEnv *env_new(Interp *I, ObjEnv *parent, int count); /* slots start undef */

/* Recycled call envs, used by call_function only for functions whose env never escapes
 * (func.env_escapes false, set by the resolver). env_acquire gives an env exactly like
 * env_new(I, parent, count) would (slots V_UNDEF, fn/owner NULL, unmarked), taken from the free
 * list of that slot count when it has one: no allocation then, so no collection. env_release
 * hands back an env no one can reach any more (called once, after a call that returned normally);
 * it clears it (slots V_UNDEF, parent/fn/owner NULL, so it keeps nothing alive) and lists it, or,
 * past the limits (interp.h ENV_POOL_*), leaves it to the GC. Listed envs are GC roots (gc.c). */
static inline ObjEnv *env_acquire(Interp *I, ObjEnv *parent, int count) {
    if (count <= ENV_POOL_MAX_SLOTS && I->env_pool_n[count] > 0) {
        if (I->gc_stress && !I->in_gc) gc_collect(I); /* as a fresh allocation would (env_new) */
        ObjEnv *e = I->env_pool[count][--I->env_pool_n[count]];
        NYA_ASSERT(e->obj.type == OBJ_ENV && !e->obj.marked && e->count == count && !e->fn);
        e->parent = parent;
        return e;
    }
    return env_new(I, parent, count);
}

static inline void env_release(Interp *I, ObjEnv *e) {
    NYA_ASSERT(e->fn); /* in use (call_function set it); a listed env has fn NULL: no double release */
    int c = e->count;
    if (c > ENV_POOL_MAX_SLOTS || I->env_pool_n[c] >= ENV_POOL_PER_COUNT) return; /* the GC frees it */
    for (int i = 0; i < c; i++) e->slots[i] = V_UNDEF;
    e->parent = NULL;
    e->fn = NULL;
    e->owner = NULL;
    I->env_pool[c][I->env_pool_n[c]++] = e;
}
/* `name` must outlive the object (static string). */
ObjNative *native_new(Interp *I, const char *name, NativeFn fn, int min_args, int max_args);
ObjClan *clan_new(Interp *I, ObjStr *name, ObjClan *parent);
ObjInstance *instance_new(Interp *I, ObjClan *clan);
/* name and getter are rooted here; the result is unrooted. setter starts void. */
ObjProperty *property_new(Interp *I, ObjStr *name, Value getter);

/* list/dict/set -> TypeError "unhashable type: 'list'". Equal values hash
 * equally (1 and 1.0). */
bool value_hash(Interp *I, Value v, uint64_t *out);
/* Structural for str/list/tuple/dict/set/range, numeric across int/float,
 * identity otherwise. bool is distinct from int. false = error raised. */
bool value_equal(Interp *I, Value a, Value b, bool *eq);
bool value_truthy(Value v);
/* Display. Write into `out`; never allocate GC objects. repr quotes strings
 * with escapes, str leaves them raw. false = error raised (nesting > 200). */
bool value_repr(Interp *I, Value v, Buf *out);
bool value_str(Interp *I, Value v, Buf *out);
/* For a handle's `repr` callback: like value_repr but continues the walk that called it (shared
 * cycle and depth guard), so a handle that holds itself prints `Stack(...)` on re-entry. */
bool value_repr_nested(Interp *I, Value v, Buf *out);
const char *value_type_name(Value v);
/* "an" before a word that starts with a vowel letter, else "a" ("an iterator", "a list"). */
const char *article(const char *word);

/* range_len/range_at assume a range built by range_make (length fits int64). */
int64_t range_len(const ObjRange *r);
int64_t range_at(const ObjRange *r, int64_t i);
/* Bounds and step must be ints (void step = default). The result is
 * unrooted. false = error raised. */
bool range_make(Interp *I, Value start, Value end, Value step_or_void, bool exclusive, Value *out);

#endif
