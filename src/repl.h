/* The REPL (plain `nyathon`): input assembly and running one input in the main module.
 * Session state lives in repl.c (see repl_session_end). */
#ifndef NYA_REPL_H
#define NYA_REPL_H

#include <stdbool.h>
#include <stddef.h>

#include "interp.h"

/* REPL_INTERRUPTED: Ctrl+C stopped the input (ERR_INTERRUPT reached the top; "Interrupted." was printed). */
typedef enum { REPL_OK, REPL_FAILED, REPL_EXIT, REPL_INTERRUPTED } ReplStatus;

/* Runs the interactive loop until end of input or os.exit. Returns the exit code.
 * interactive = stdin is a console: banner and prompts go to stdout; otherwise (piped input)
 * nothing but results is printed. Calls repl_session_end before returning. */
int repl_main(Interp *I, bool interactive);

/* Runs one complete input as `<input N>` (N counts inputs that reached the run step, from 1) in
 * the main module: a lone expression statement prints its repr (unless void), anything else just
 * runs; top-level defers run at its end. An error is printed like a file's and the interpreter is
 * reset to a clean top level (REPL_FAILED); a Ctrl+C that stops it prints `Interrupted.` on stderr instead
 * (REPL_INTERRUPTED); os.exit gives REPL_EXIT with *exit_code set. `src` is
 * copied; the copy, its AST arena and its name are kept until repl_session_end because functions
 * defined by the input point into them. */
ReplStatus repl_eval(Interp *I, const char *src, size_t len, int *exit_code);

/* Frees everything the session kept (sources, arenas, names). The session storage is a static
 * struct set up lazily by the first repl_eval; call this before interp_free (repl_main does). */
void repl_session_end(void);

#endif
