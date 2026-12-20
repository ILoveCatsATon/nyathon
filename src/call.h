/* Calling: argument binding, call frames, defer, function objects. */
#ifndef NYA_CALL_H
#define NYA_CALL_H

#include "interp.h"
#include "modules.h"

/* Calls any callable. argv is rooted by the caller; kwargs may be NULL.
 * The call site (frame line/col, error position) is I->cur_node. false = error raised. */
bool call_value(Interp *I, Value callee, int argc, Value *argv, ObjDict *kwargs, Value *out);

/* Calls `method` with `self` as the receiver: a clan method gets it as `myself`, any
 * other callable as its first argument. Call site = I->cur_node. */
bool call_method(Interp *I, Value self, Value method, int argc, Value *argv, ObjDict *kwargs,
                 Value *out);

/* New function object for an N_FUNC/N_LAMBDA decl closing over `closure` (may be NULL). */
ObjFunction *function_new(Interp *I, Node *decl, ObjEnv *closure);

/* Runs the body of `f` with its arguments already bound in `env` (both rooted by the caller): pushes
 * one call frame named after f at `site`, runs the body in f's module and file, then the frame's defers
 * and the `-> T` check, pops the frame. *out is unrooted. Used by call_function and by zoom calls. */
bool call_function_body(Interp *I, ObjFunction *f, ObjEnv *env, Node *site, Value *out);

/* Binds the arguments of a call of f into `slots` (the call env's slots, or a VM register window
 * for a function whose env does not escape); I->env is already the call's env. Errors are raised at
 * `site`. */
bool bind_args(Interp *I, ObjFunction *f, Value *slots, const char *fname, int argc, Value *argv,
               ObjDict *kwargs, Node *site);

/* run_body's halves around the body (call.c describes them); the VM runs the body in between. */
void call_body_enter(Interp *I, ObjFunction *f, Node *site, ModuleSwap *sw);
bool call_body_leave(Interp *I, ObjFunction *f, bool ok, Value *ret, const ModuleSwap *sw);

/* Pushes a CallFrame (grows the array); the caller pops it by restoring I->nframes. `name` and
 * `file` must outlive the call. */
void call_frame_push(Interp *I, const char *name, const char *file, Node *site);

/* Pushes (expr, I->env) on the defer stack at the current frame depth. */
void defer_push(Interp *I, Node *expr);

/* Runs the deferred expressions registered at frame depth >= `depth` (LIFO).
 * `failed` = an error is pending; a deferred error then does not replace it.
 * Returns false if an error is pending afterwards. */
bool defers_run(Interp *I, int depth, bool failed);

/* A pending error set aside while other code (defers, `always`) runs. The
 * error value stays rooted (one ROOT slot) until unpark/drop. */
typedef struct ParkedError {
    Value error;
    int kind;
    const char *file;
    const char *src; size_t src_len; /* source the error position refers to */
    int line, col, span;
    char hint[256];
    TbEntry *tb;
    int ntb;
    struct ParkedError *next; /* registry of parked errors on one C stack (newest first) */
} ParkedError;
void error_park(Interp *I, ParkedError *p);   /* clears I->has_error */
void error_unpark(Interp *I, ParkedError *p); /* restores it; I->has_error = true */
/* After code that ran while `pk` was parked has failed with a NEW pending error: true = the new error
 * replaces pk (the caller error_drops pk), false = pk wins (the caller error_unparks it, which discards
 * the new one). The unwind rules of ERR_EXIT / ERR_GEN_CLOSE / ERR_INTERRUPT live here (errors.h). */
bool error_new_wins(Interp *I, const ParkedError *pk);
void error_drop(Interp *I, ParkedError *p);   /* forgets it (a newer outcome replaced it) */

/* C-stack guard: true when the current C stack is nearly used up. */
static inline bool stack_low(Interp *I) {
    if (!I->stack_limit) return false;
    char probe;
    uintptr_t cur = PLAT_STACK_HERE(probe);
    size_t used = I->stack_base > cur ? (size_t)(I->stack_base - cur) : 0;
    return used > I->stack_limit;
}
/* Raises the RecursionError for a depth/stack overflow (inside a generator: the
 * generator-specific message when the stack, not the depth, ran out). */
bool recursion_error(Interp *I);

#endif
