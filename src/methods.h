/* Methods of the built-in types (str, list, tuple, dict, set) and the
 * helpers the method files share. Methods are natives stored in the type
 * clan's `methods` table: read from a value they become an ObjBound(self,
 * native); read from the clan they stay unbound and take the receiver as
 * their first argument (call.c). A method native always receives its receiver
 * as `self`. All of them validate their arguments with args_bind. */
#ifndef NYA_METHODS_H
#define NYA_METHODS_H

#include "interp.h"

void str_methods_init(Interp *I);
void list_methods_init(Interp *I); /* list and tuple */
void dict_methods_init(Interp *I);
void set_methods_init(Interp *I);

/* Registers `fn` as method `name` of type clan TY_* `type_id`. `name` must be
 * a static string. */
void method_add(Interp *I, int type_id, const char *name, NativeFn fn);

/* Maps positional + keyword arguments onto `nparams` named slots (unset =
 * V_UNDEF in out[]); the first `nreq` are required. Raises TypeError for too
 * many, unknown, repeated or missing arguments. */
bool args_bind(Interp *I, const char *fname, int argc, Value *argv, ObjDict *kwargs, int nreq,
               int nparams, const char *const *names, Value *out);

#define BIND(fname, nreq, ...)                                                                   \
    static const char *const nm_[] = {__VA_ARGS__};                                               \
    Value a[sizeof nm_ / sizeof nm_[0]];                                                          \
    if (!args_bind(I, fname, argc, argv, kwargs, nreq, (int)(sizeof nm_ / sizeof nm_[0]), nm_, a)) \
    return false
#define BIND0(fname)                                                                             \
    if (!args_bind(I, fname, argc, argv, kwargs, 0, 0, NULL, NULL)) return false

/* Argument type checks; raise TypeError `fname() argument 'pname' must be ..., got X.` */
bool arg_int(Interp *I, const char *fname, const char *pname, Value v, int64_t *out);
bool arg_str(Interp *I, const char *fname, const char *pname, Value v, ObjStr **out);
bool arg_bool(Interp *I, const char *fname, const char *pname, Value v, bool *out);
/* int or float (not bool) as a double; a list. */
bool arg_num(Interp *I, const char *fname, const char *pname, Value v, double *out);
bool arg_list(Interp *I, const char *fname, const char *pname, Value v, ObjList **out);
bool arg_func(Interp *I, const char *fname, const char *pname, Value v);

/* Stable sorted copy of a list (new unrooted list in *out); key may be void/undef. */
bool list_sorted_copy(Interp *I, ObjList *l, Value key, bool rev, ObjList **out);

/* Set operators on two sets: op is TOK_PIPE, TOK_AMP, TOK_MINUS or TOK_CARET. */
bool set_binop(Interp *I, int op, Value a, Value b, Value *out);
/* Subset comparison for TOK_LESS, TOK_LESS_EQUAL, TOK_GREATER, TOK_GREATER_EQUAL. */
bool set_compare(Interp *I, int op, Value a, Value b, bool *res);

#endif
