/* Error kinds, raising, and uncaught-error printing.
 *
 * nya_raise builds an Error instance (clan error_clans[kind], fields `message`
 * and `type`) and stores it in I->error, plus the source position of
 * I->cur_node and a traceback snapshot (I->err_*). When the clans don't exist
 * yet (a bare interp_init without types_init) I->error is just the message str;
 * use nya_error_message to read either form. */
#ifndef NYA_ERRORS_H
#define NYA_ERRORS_H

#include <stdio.h>

#include "value.h"

enum ErrorKind {
    ERR_ERROR, ERR_SYNTAX, ERR_NAME, ERR_TYPE, ERR_VALUE, ERR_INDEX, ERR_KEY,
    ERR_ATTRIBUTE, ERR_ZERO_DIV, ERR_OVERFLOW, ERR_RECURSION, ERR_IMPORT,
    ERR_FILE, ERR_INSIST, ERR_MATCH, ERR_STOP_ITERATION,
    ERR_JSON, ERR_REGEX, ERR_STATISTICS, /* clans below ValueError */
    ERR_CANCELLED, /* a clan below Error: a task was cancelled (see zoom.c) */
    ERR_TIMEOUT, /* a clan below Error: zoomies.timeout ran out of time (see zoom.c) */
    ERR_KIND_COUNT
};

/* The generator close signal (error_kind with I->error = void): unwinds a paused
 * generator body, never matched by catch, never shown to the user. */
#define ERR_GEN_CLOSE (-2)

/* os.exit(code): error_kind with I->error = V_INT(code). Unwinds everything (always blocks and
 * defers run), never matched by catch, never printed; interp_run_source returns the code. A real
 * error raised while it unwinds replaces it. */
#define ERR_EXIT (-3)

/* Ctrl+C in the REPL: error_kind with I->error = void, raised by interp_interrupt_raise at
 * a safe point (loop iterations, call entries, meow, time.sleep, gui pumps). Unwinds everything
 * like ERR_EXIT (always blocks, defers, with exits and generator cleanup run) but:
 *  - never matched by catch, not even a bare one;
 *  - the opposite of ERR_EXIT's rule: while it unwinds, a NEW error raised by always/defer/leave/
 *    generator cleanup is dropped and the interrupt continues (an always that tries bring_back,
 *    scratch or leap is ignored too). An interrupt arriving while a real error or the generator
 *    close signal unwinds replaces it; os.exit keeps priority over it (call.c error_new_wins);
 *  - never printed by nya_print_uncaught; repl_eval prints `Interrupted.` and reports REPL_INTERRUPTED. */
#define ERR_INTERRUPT (-4)

/* The task cancel signal (see zoom.c): error_kind with I->error = void, no message and no
 * traceback, raised inside a paused zoomies task when it wakes with a pending cancel. Behaves like
 * ERR_GEN_CLOSE: never matched by catch (not even a bare one), always/defer/with exits run, and a
 * real error raised by that cleanup replaces it (call.c error_new_wins). Never printed. */
#define ERR_CANCEL (-5)

/* The signals that always pass through code which captures errors (testing.c). */
#define ERR_IS_SIGNAL(k) \
    ((k) == ERR_EXIT || (k) == ERR_GEN_CLOSE || (k) == ERR_INTERRUPT || (k) == ERR_CANCEL)

/* "Error", "NameError", ... (NULL for an unknown kind). */
const char *error_kind_name(int kind);

/* Sets I->has_error, I->error_kind and I->error; clears the hint. Always
 * returns false so callers can `return nya_raise(...)`. With --debug it also
 * prints `[debug] error raised in <C file>:<line>` (via the macro below). */
#if defined(__GNUC__)
__attribute__((format(printf, 5, 6)))
#endif
bool nya_raise_at(Interp *I, const char *cfile, int cline, int kind, const char *fmt, ...);
#define nya_raise(I, kind, ...) nya_raise_at((I), __FILE__, __LINE__, (kind), __VA_ARGS__)

/* New Error instance of `clan` (fields message, type). Unrooted result. */
ObjInstance *error_instance_new(Interp *I, ObjClan *clan, ObjStr *msg);

/* True if `clan` is Error or inherits from it. */
bool clan_is_error(Interp *I, const ObjClan *clan);
/* Registers the native `born` on the Error clan (called by types_init). */
void error_methods_init(Interp *I);

/* Raises an existing error value (an Error instance): position and traceback
 * are those of I->cur_node. Returns false. */
bool nya_throw_at(Interp *I, const char *cfile, int cline, Value err);
#define nya_throw(I, err) nya_throw_at((I), __FILE__, __LINE__, (err))

/* Frees the traceback snapshot (interp_free). */
void nya_free_traceback(Interp *I);

/* Re-raises a parked error with its original position and traceback (bare hiss). */
struct ParkedError;
bool nya_rethrow(Interp *I, const struct ParkedError *pk);

/* Sets the hint line of the error just raised (shown under the message). */
#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
void nya_hint(Interp *I, const char *fmt, ...);

/* Message text of I->error (valid until the next allocation if I->error is
 * an instance whose message string could be collected: copy it if you need it). */
const char *nya_error_message(Interp *I);

/* The error format: HISS! line, hint, File/Line/Column, source line and
 * carets (from I->err_src, the source of the file the error was raised in), then the traceback. */
void nya_print_uncaught(Interp *I, FILE *out);

#endif
