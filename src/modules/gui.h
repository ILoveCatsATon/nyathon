/* Shared C helpers of the gui module, for gui.c and the later widget code. */
#ifndef NYA_MODULES_GUI_H
#define NYA_MODULES_GUI_H

#include <stdbool.h>
#include <stdint.h>

#include "interp.h"
#include "value.h"

/* A colour argument: a name (case-insensitive, Did-you-mean on a typo), "#rgb"/"#rrggbb" or a
 * tuple of three ints 0-255. false = ValueError/TypeError raised; fname is only for later wording. */
bool gui_color_arg(Interp *I, const char *fname, Value v, uint32_t *out);

#endif
