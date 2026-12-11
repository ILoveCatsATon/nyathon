/* File objects: open(), the read/write/close methods, line iteration and the
 * enter/leave pair that `with` uses. Text is UTF-8 bytes; reading turns
 * "\r\n" into "\n", writing stores exactly what it is given. */
#ifndef NYA_FILE_H
#define NYA_FILE_H

#include "interp.h"

/* open(path, mode): mode is r, w or a. *out is unrooted. false = error raised. */
bool file_open(Interp *I, ObjStr *path, ObjStr *mode, Value *out);

/* Registers the file methods in the TY_FILE clan (called from types_init). */
void file_methods_init(Interp *I);

/* Next line without its newline: 1 = *out is a new str (unrooted), 0 = end of
 * file, -1 = error raised (closed file, not readable). */
int file_next_line(Interp *I, ObjFile *f, Value *out);

#endif
