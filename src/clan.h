/* User clans: definition, instances, declared fields, attribute rules.
 *
 * ClanField, ObjClan and ObjInstance live in value.h. Attribute reads and
 * writes on instances/clans go through collections.c (attr_get/attr_set),
 * which call the helpers below. */
#ifndef NYA_CLAN_H
#define NYA_CLAN_H

#include "ast.h"
#include "buf.h"
#include "interp.h"

/* Runs an N_CLAN statement in I->env: creates the clan, evaluates attributes,
 * creates the methods. *out is the clan, UNROOTED. false = error raised. */
bool clan_define(Interp *I, Node *n, Value *out);

/* Decorated definitions: evaluates the decorator expressions (top to bottom), builds the
 * value with `make` (a function or clan), applies the decorators bottom-up. *out unrooted. */
typedef bool (*DecoMake)(Interp *I, void *arg, Value *out);
bool decorate(Interp *I, NodeList *ds, DecoMake make, void *arg, Value *out);

/* `Cat(...)`: new instance, field defaults, then `born` (or the data-clan
 * auto-constructor). Call site = I->cur_node. *out unrooted. */
bool clan_instantiate(Interp *I, ObjClan *c, int argc, Value *argv, ObjDict *kwargs, Value *out);

/* Method, then attribute, `name` of c or its parents (first match wins level by level).
 * *where (may be NULL) = the clan that holds it. NULL when absent. The pointer
 * dies on the next table change: copy the value before running any code. */
Value *clan_find(const ObjClan *c, const char *name, ObjClan **where);
/* Like clan_find but methods only. */
Value *clan_find_method(const ObjClan *c, const char *name);
/* Declared field `name` of c (inherited included), or NULL. */
const ClanField *clan_field(const ObjClan *c, const char *name);
/* Is `name` a fixed attribute of c or a parent? */
bool clan_is_fixed(const ObjClan *c, const char *name);

/* Instance write: fixed attributes refuse, declared fields are type-checked
 * (`'x' is declared float but got str "a".`), anything else is stored freely. */
bool clan_instance_set(Interp *I, ObjInstance *inst, const char *name, Value v);
/* Clan write (`Cat.x = v`): fixed attributes refuse; an existing method name is replaced. */
bool clan_attr_set(Interp *I, ObjClan *c, const char *name, Value v);

/* ---- hooks ----
 * Methods an instance's clan chain may define: to_string, length, contains, call, hash, iterate,
 * next. Each hook_* returns 1 = handled, 0 = no such hook, -1 = error raised. Running a hook runs
 * Nyathon code: the caller's other values must be rooted (v and the arguments are rooted here). */
bool hook_lookup(Value v, const char *name, Value *method); /* instance whose chain has a method `name` */
int hook_to_string(Interp *I, Value v, Buf *out);          /* appends the str `to_string` brought back */
int hook_length(Interp *I, Value v, int64_t *n);
int hook_contains(Interp *I, Value container, Value item, bool *res);
int hook_hash(Interp *I, Value v, uint64_t *h);
int hook_equal(Interp *I, Value a, Value b, bool *eq);     /* `operator ==`: left value first, then right; 1 handled */
int hook_iterate(Interp *I, Value v, Value *iterable);     /* result unrooted */
int hook_next(Interp *I, Value v, Value *out);             /* 1 item, 0 StopIteration swallowed, -1 error */

/* ---- operator overloading ----
 * Methods named "operator +" (also - * / // % ** == < [] []= and "operator unary -"). All return
 * 1 = handled (out or res set), 0 = no such operator on the left value, -1 = error raised. Only
 * the left value is consulted (except ==: left, then right). `!=`, `>`, `<=`, `>=` are derived. */
const char *op_method_name(int op); /* TokenType -> "operator +"; NULL if not overloadable */
int op_binary(Interp *I, int op, Value a, Value b, Value *out);
int op_compare(Interp *I, int op, Value a, Value b, bool *res); /* < > <= >= (== and != go through hook_equal) */
int op_unary_minus(Interp *I, Value a, Value *out);
int op_index_get(Interp *I, Value obj, Value key, Value *out);
int op_index_set(Interp *I, Value obj, Value key, Value v);

#endif
