/* Breeds: enums with optional values and payloads.
 *
 * ObjBreed / ObjVariant / BreedVariant live in value.h. A unit variant is a singleton
 * (BreedVariant.unit_or_ctor, nfields 0); a payload variant keeps its constructor there
 * (is_ctor) and every call builds a new ObjVariant holding the field values. */
#ifndef NYA_BREED_H
#define NYA_BREED_H

#include "ast.h"
#include "buf.h"
#include "interp.h"

/* Runs an N_BREED statement in I->env: evaluates the variant values once, in order.
 * *out is the breed, UNROOTED. false = error raised. */
bool breed_define(Interp *I, Node *n, Value *out);

/* `Shape.Circle(2)` / `Shape.Rect(w=1, h=2)`: a new payload value. Call site = I->cur_node.
 * *out unrooted. argv and kwargs must be rooted by the caller. */
bool variant_construct(Interp *I, ObjVariant *ctor, int argc, Value *argv, ObjDict *kwargs, Value *out);

/* Attribute reads. *out unrooted; false = AttributeError raised. */
bool breed_attr_get(Interp *I, ObjBreed *b, const char *name, Value *out);
bool variant_attr_get(Interp *I, ObjVariant *v, const char *name, Value *out);

/* Setting an attribute on a breed or a variant: always AttributeError `Breed values can't be changed.` */
bool breed_attr_set(Interp *I);

/* The unit variants in order as a tuple (for loops); TypeError when a variant carries values.
 * *out unrooted. */
bool breed_units(Interp *I, ObjBreed *b, Value *out);

/* True when v is a (non-constructor) value of breed b. */
bool breed_matches(const ObjBreed *b, Value v);

/* Appends the variant's qualified name, like Mood.HAPPY or Shape.Circle. */
void variant_qualified_name(const ObjVariant *v, Buf *out);

#endif
