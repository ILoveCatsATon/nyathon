/* Resolver: static pass over the AST (design section 7.1 and 8.1). */
#ifndef NYA_RESOLVER_H
#define NYA_RESOLVER_H

#include <stdbool.h>

#include "ast.h"
#include "diag.h"

/* Annotates `program` in place (name depth/slot, func/comp local_count,
   func.slot_types, param/catch/func slots, N_PROGRAM top_thinks) and reports
   the first static error. Returns false and fills *err on error. Scratch
   memory and the annotation arrays come from `a`. */
bool resolve_program(Node *program, const char *file, Diag *err, Arena *a);

/* As resolve_program, with `known` (nknown C strings that stay valid during the call) already declared
   as plain module-level names, so assigning to them is not a NameError. Used by the REPL for the
   globals earlier inputs created; `fixed` and typed names are still judged at run time. */
bool resolve_program_known(Node *program, const char *file, Diag *err, Arena *a,
                           const char *const *known, int nknown);

/* Collect mode: one error per failed statement (its first), every unknown habit word,
   every prescan/finish_scope error, sorted by position; returns true iff out->count == 0. */
bool resolve_program_all(Node *program, const char *file, Arena *a, DiagList *out);

#endif
