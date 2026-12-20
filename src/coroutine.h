/* Generators (`drop`), resumed by gen_next. Two kinds, fixed when the generator is made:
 *
 * Frame generators (code != NULL, the VM): the body is a code object run by the VM. While paused
 * it is a register window on the heap (win: never moves, so pointers into it such as
 * I->handling_pk stay valid) plus the saved ip, and `own` keeps the per-stack state the body left
 * behind (the roots of its open loops and parked errors, its parked errors, env, handled error,
 * file and module). No fiber is used: VM code resumes it in its own dispatch loop, and gen_next
 * from C runs it on the resumer's C stack (vm_gen_resume).
 *
 * Fiber generators (the tree-walker, or a body the VM cannot compile): each body runs on its own
 * C stack (a platform coroutine).
 *
 * Invariant: `drop` only happens directly in the generator's own body, so while
 * a generator is paused its C stack holds no malloc'd memory except
 * ParkedErrors (registered on CoroCtx.parked), and a frame generator's frame is the
 * top VM frame when it drops. Keep it that way. */
#ifndef NYA_COROUTINE_H
#define NYA_COROUTINE_H

#include "call.h"
#include "interp.h"
#include "platform.h"

/* Interpreter state that belongs to one C stack; swapped on every switch. */
typedef struct CoroCtx {
    Value *roots; int nroots, roots_cap; /* the GC root stack of that C stack */
    ObjEnv *env;
    Value handling; struct ParkedError *handling_pk;
    struct ParkedError *parked;          /* ParkedErrors alive on this stack (newest first) */
    uintptr_t stack_base; size_t stack_limit;
    Node *cur_node; const char *cur_file, *cur_src; size_t cur_src_len;
    ObjModule *module;
} CoroCtx;

/* Saves the interpreter state of the current C stack into *c / installs *c as the current state.
 * Used by gen_next and by zoomies tasks (zoom.c). coro_ctx_mark marks
 * everything *c holds (root array, env, module, handling). */
void coro_ctx_save(Interp *I, CoroCtx *c);
void coro_ctx_load(Interp *I, const CoroCtx *c);
void coro_ctx_mark(Interp *I, const CoroCtx *c);

typedef enum { GEN_NEW, GEN_PAUSED, GEN_RUNNING, GEN_DONE } GenState;

struct ObjGenerator {
    Obj obj;
    GenState state;
    bool closing;                    /* gen_close is unwinding it: every drop fails with the close signal */
    const char *name;                /* AST name; "<genexp>" for generator expressions */
    const char *file;                /* frame file (function file, or where the genexp was written) */
    ObjFunction *fn;                 /* NULL for generator expressions */
    Node *genexp; Value first_iter;  /* N_GENEXP node and its eagerly evaluated first iterable */
    ObjEnv *env;                     /* call env with bound arguments (genexp: the enclosing env) */
    PlatCoro *coro;                  /* NULL until the first resume and after finishing */
    struct ObjCode *code;            /* frame generator: its code (NULL = fiber generator) */
    Value *win;                      /* frame generator: its register window (NULL once finished) */
    int ip, live;                    /* frame generator: the DROP it is paused at (-1: not started), its open slots */
    CoroCtx own, caller;             /* own: saved while paused; caller: resumer's state while running
                                        (frame generator: own.roots is a plain saved copy, caller has no roots) */
    struct ObjGenerator *caller_gen; /* generator that resumed this one (NULL = main stack) */
    DeferEntry *defers; int ndefers; /* this body's pending defers while paused (frame field unused) */
    Value dropped;                   /* the value just given by `drop` */
    int status;                      /* body outcome: 1 = dropped a value, 0 = finished, -1 = error */
};

/* New generator for a call of `fn` whose arguments are already bound into
 * `env` (both rooted by the caller): a frame generator when the VM runs fn. *out is unrooted. */
bool gen_new(Interp *I, ObjFunction *fn, ObjEnv *env, Value *out);
/* New generator for the expression `n` (N_GENEXP) in the current env; first_iter (rooted by the
 * caller, already checked iterable) is its first iterable. *out is unrooted. With code (the
 * expression compiled), a frame generator. */
bool genexp_new(Interp *I, Node *n, struct ObjCode *code, Value first_iter, Value *out);
/* Resumes g until its next `drop`. 1 = *out is the dropped value (unrooted),
 * 0 = finished, -1 = error raised. g must be rooted by the caller. */
int gen_next(Interp *I, ObjGenerator *g, Value *out);
/* gen_next in two halves around running the body, for the VM's resumes in its own loop.
 * begin: 1 = ready to run (RUNNING, its CallFrame pushed at I->cur_node, its defers back on the
 * shared stack), 0 = finished already, -1 = error raised (nothing changed). end: the body's outcome
 * `status` (1 dropped g->dropped, 0 finished, -1 failed) is applied (defers saved, CallFrame
 * popped, a finished g freed to DONE); returns status, *out = the dropped value when 1. */
int gen_resume_begin(Interp *I, ObjGenerator *g);
int gen_resume_end(Interp *I, ObjGenerator *g, int status, Value *out);
/* `drop v`: runs on the generator's own stack. false = unwind (error). */
bool gen_drop(Interp *I, Value v);
void gen_mark(Interp *I, ObjGenerator *g);
/* Sweep: frees the stack or window, root array, defers and parked tracebacks; runs no code. */
void gen_kill(Interp *I, ObjGenerator *g);
/* Closes a generator: a paused one unwinds through its always/defer/with
 * cleanup. true = closed; false = the cleanup raised an error (now pending). */
bool gen_close(Interp *I, ObjGenerator *g);
void gen_methods_init(Interp *I); /* the `close` method */

#endif
