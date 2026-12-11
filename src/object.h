/* Object constructors and value identity/hash/equality semantics.
 * Every constructor may collect: pass already-rooted object arguments (the
 * env/clan/instance constructors also root theirs internally). A returned
 * object is unrooted: ROOT it before the next allocation. */
#ifndef NYA_OBJECT_H
#define NYA_OBJECT_H

#include "buf.h"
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
