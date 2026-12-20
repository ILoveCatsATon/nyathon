/* Built-in functions registered in I->builtins . */
#ifndef NYA_BUILTINS_H
#define NYA_BUILTINS_H

#include "interp.h"

void builtins_init(Interp *I);
/* Is v the built-in next()? (The VM resumes frame generators for it in its own loop.) */
bool builtin_is_next(Value v);

#endif
