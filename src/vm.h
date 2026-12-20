/* Public entry points of the bytecode VM. */
#ifndef NYA_VM_H
#define NYA_VM_H

#include "code.h"
#include "interp.h"

static inline bool vm_enabled(Interp *I) { return I->use_vm; }
ObjCode *vm_code_for(Interp *I, ObjFunction *f); /* compile once, cache in f->code */
/* Runs compiled function f whose arguments are bound in env (the frame env, I->env); with register
 * locals they are copied in from slots_in, or from env->slots when slots_in is NULL. */
bool vm_call(Interp *I, ObjFunction *f, ObjCode *c, ObjEnv *env, Value *slots_in, Node *site, Value *out);
/* Module/REPL top level: compiled and run on the VM. EXEC_ERROR on error. */
ExecStatus vm_run_module(Interp *I, Node *prog, Value *ret);
/* eval_expr(n) for clan/breed expressions, field defaults, parameter defaults and type names: on the VM the
 * expression runs as code compiled once per node (kept in the node), in I->env; else the tree-walker. */
bool vm_eval(Interp *I, Node *n, Value *out);
/* A frame generator's register window for code c (heap, registers cleared; freed with free()). */
Value *vm_window_new(const ObjCode *c);
/* Runs frame generator g (coroutine.h) from where it stopped, on this C stack, until it drops a value
 * (1, in g->dropped), finishes (0) or fails (-1, error pending). gen_next did the rest of a resume. */
int vm_gen_resume(Interp *I, ObjGenerator *g);
void vm_mark(Interp *I);                          /* called from gc.c mark_roots */
void vm_free(Interp *I);                          /* frees the frame and register stacks (interp_free) */
/* A task's own frame and register stacks (zoom.c): each zoomies task has its own, since tasks pause
 * in the middle of their calls and their windows must not lie under another task's. Zero = empty. */
typedef struct VMStack {
    struct VMFrame *frames;
    int nframes, frames_cap;
    struct VMChunk *chunk;
    Value *top;
    size_t first_cap;
    size_t call_scale; /* times VM_CALL_STACK a frame pushed in the loop is charged on this C stack (1: once) */
} VMStack;
/* Exchanges the running VM stacks with *s: the task resumes (*s then holds the resumer's) or pauses. */
void vm_stack_swap(Interp *I, VMStack *s);
void vm_stack_mark(Interp *I, const VMStack *s); /* GC: the frames of a stack that is not running */
void vm_stack_free(VMStack *s);                  /* a task is over: its (empty) stacks go */

#endif
