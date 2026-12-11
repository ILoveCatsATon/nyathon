/* Built-in type clans (int, float, str, ...) and the Error clan hierarchy. */
#ifndef NYA_TYPES_H
#define NYA_TYPES_H

#include "interp.h"

/* ObjClan.builtin_type values; also the index into Interp.type_clans. */
enum TypeId {
    TY_INT, TY_FLOAT, TY_STR, TY_BOOL, TY_VOID, TY_LIST, TY_TUPLE, TY_DICT,
    TY_SET, TY_RANGE, TY_FUNCTION, TY_FILE, TY_ITER, TY_GENERATOR, TY_TYPE, TY_BREED, TY_MODULE, TY_ZOOM, TY_COUNT
};

/* Creates the type clans and the Error clans (Error is the root of the other
 * error kinds) and registers every one in I->builtins by name. */
void types_init(Interp *I);

/* TY_* of a value, or -1 for instances (and internal objects). Natives and
 * bound methods count as TY_FUNCTION. */
int value_type_id(Value v);

/* "int", "str", ... for a TY_* id. */
const char *type_id_name(int id);

/* Is v an instance of clan c (a built-in type, or a user/error clan or one of its children)? Exact: an int is not a float. */
bool value_is_instance(const ObjClan *c, Value v);

/* Can this type clan be called as a conversion (int, float, str, bool, list, tuple, set, dict, range)? */
bool type_is_callable(const ObjClan *c);
bool type_call(Interp *I, ObjClan *c, int argc, Value *argv, ObjDict *kwargs, Value *out);

#endif
