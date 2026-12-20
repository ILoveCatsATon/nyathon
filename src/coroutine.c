/* Generators on coroutine stacks. The resumer (gen_next) does all the
 * bookkeeping around a switch: it saves its own CoroCtx into g->caller,
 * installs g->own, pushes one CallFrame, moves the body's defers back onto the
 * shared defer stack, switches, and undoes all of it when the body drops a
 * value or finishes. The body side (gen_entry / gen_drop) only runs code and
 * yields. */
#include "coroutine.h"

#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "buf.h"
#include "call.h"
#include "collections.h"
#include "common.h"
#include "errors.h"
#include "gc.h"
#include "methods.h"
#include "object.h"
#include "types.h"
#include "vm.h"

static Interp *g_resume_interp; /* the interpreter being resumed (single thread) */

void coro_ctx_save(Interp *I, CoroCtx *c) {
    c->roots = I->roots;
    c->nroots = I->nroots;
    c->roots_cap = I->roots_cap;
    c->env = I->env;
    c->handling = I->handling;
    c->handling_pk = I->handling_pk;
    c->parked = I->parked;
    c->stack_base = I->stack_base;
    c->stack_limit = I->stack_limit;
    c->cur_node = I->cur_node;
    c->cur_file = I->cur_file;
    c->cur_src = I->cur_src;
    c->cur_src_len = I->cur_src_len;
    c->module = I->module;
}

void coro_ctx_load(Interp *I, const CoroCtx *c) {
    I->roots = c->roots;
    I->nroots = c->nroots;
    I->roots_cap = c->roots_cap;
    I->env = c->env;
    I->handling = c->handling;
    I->handling_pk = c->handling_pk;
    I->parked = c->parked;
    I->stack_base = c->stack_base;
    I->stack_limit = c->stack_limit;
    I->cur_node = c->cur_node;
    I->cur_file = c->cur_file;
    I->cur_src = c->cur_src;
    I->cur_src_len = c->cur_src_len;
    I->module = c->module;
}

void coro_ctx_mark(Interp *I, const CoroCtx *c) {
    for (int i = 0; i < c->nroots; i++) gc_mark_value(I, c->roots[i]);
    gc_mark_obj(I, (Obj *)c->env);
    gc_mark_obj(I, (Obj *)c->module);
    gc_mark_value(I, c->handling);
}

bool gen_new(Interp *I, ObjFunction *fn, ObjEnv *env, Value *out) {
    ObjCode *code = vm_enabled(I) ? vm_code_for(I, fn) : NULL; /* compiling may collect: before g exists */
    if (vm_enabled(I) && !code) return false; /* the stack ran out while compiling: RecursionError raised */
    ObjGenerator *g = (ObjGenerator *)gc_alloc_obj(I, sizeof(ObjGenerator), OBJ_GENERATOR);
    g->state = GEN_NEW;
    if (code) {
        g->code = code;
        g->win = vm_window_new(code);
        g->ip = -1;
    }
    g->name = fn->decl->as.func.name;
    g->fn = fn;
    g->file = fn->file;
    g->env = env;
    g->first_iter = V_VOID;
    g->dropped = V_VOID;
    g->own.env = env;
    g->own.handling = V_VOID;
    g->own.cur_file = fn->file;
    g->own.cur_src = fn->src;
    g->own.cur_src_len = fn->src_len;
    g->own.cur_node = fn->decl;
    g->own.module = fn->module;
    *out = V_OBJ(g);
    return true;
}

bool genexp_new(Interp *I, Node *n, ObjCode *code, Value first_iter, Value *out) {
    /* a frame generator runs in its comprehension env from the start (genexp_run makes it on the
     * first resume): a child of the enclosing env */
    ObjEnv *env = code ? env_new(I, I->env, n->as.comp.local_count) : I->env;
    ROOT(I, V_OBJ(env));
    ObjGenerator *g = (ObjGenerator *)gc_alloc_obj(I, sizeof(ObjGenerator), OBJ_GENERATOR);
    UNROOT(I, 1);
    g->state = GEN_NEW;
    g->name = "<genexp>";
    g->file = I->cur_file;
    g->genexp = n;
    g->env = env; /* fiber: the enclosing env (kept alive by the env chain until g marks it) */
    g->first_iter = first_iter;
    if (code) {
        g->code = code;
        g->win = vm_window_new(code);
        g->win[0] = first_iter; /* the code's register 0 */
        g->ip = -1;
    }
    g->dropped = V_VOID;
    g->own.env = env;
    g->own.handling = V_VOID;
    g->own.cur_file = I->cur_file;
    g->own.cur_src = I->cur_src;
    g->own.cur_src_len = I->cur_src_len;
    g->own.cur_node = n;
    g->own.module = I->module;
    *out = V_OBJ(g);
    return true;
}

/* The body, on the generator's own stack. */
static void gen_entry(void *arg) {
    ObjGenerator *g = arg;
    Interp *I = g_resume_interp;
    bool guarded = plat_coro_stack_guard(g->coro, &I->stack_base, &I->stack_limit);
    NYA_ASSERT(guarded);
    (void)guarded;
    if (g->genexp) {
        bool gok = genexp_run(I, g->genexp, g->first_iter);
        g->status = gok ? 0 : -1;
        return;
    }
    Node *d = g->fn->decl;
    Value ret = V_VOID;
    const char *label = NULL;
    bool ok = exec_stmt(I, d->as.func.body, &ret, &label) != EXEC_ERROR; /* bare bring_back = finish */
    if (I->ndefers > 0 && I->defers[I->ndefers - 1].frame >= I->nframes)
        ok = defers_run(I, I->nframes, !ok) && ok;
    g->status = ok ? 0 : -1;
}

bool gen_drop(Interp *I, Value v) {
    ObjGenerator *g = I->running_gen;
    NYA_ASSERT(g && g->coro);
    if (g->closing) /* already unwinding from the close signal */
        return nya_raise(I, ERR_VALUE, "A generator can't drop a value while it's being closed.");
    if (!g->closing) {
        g->dropped = v;
        g->status = 1;
        plat_coro_yield(g->coro);
    }
    if (g->closing) { /* resumed only to unwind: the close signal (once) */
        nya_free_traceback(I);
        I->has_error = true;
        I->error = V_VOID;
        I->error_kind = ERR_GEN_CLOSE;
        return false;
    }
    return true;
}

int gen_resume_begin(Interp *I, ObjGenerator *g) {
    Node *site = I->cur_node;
    if (g->state == GEN_DONE) return 0;
    if (g->state == GEN_RUNNING) {
        nya_raise(I, ERR_VALUE, "The generator '%s' is already running.", g->name);
        return -1;
    }
    if (I->nframes >= I->max_depth || stack_low(I)) {
        recursion_error(I);
        return -1;
    }
    if (!g->code && !g->coro) {
        /* abandoned generators hold stacks until a collection frees them */
        if (I->gen_live >= (I->next_gen_gc > 128 ? I->next_gen_gc : 128)) {
            gc_collect(I);
            I->next_gen_gc = I->gen_live * 2 > 128 ? I->gen_live * 2 : 128;
        }
        g->coro = plat_coro_new(gen_entry, g, PLAT_CORO_RESERVE);
        if (!g->coro) { /* out of stacks: free the abandoned ones once and retry */
            gc_collect(I);
            g->coro = plat_coro_new(gen_entry, g, PLAT_CORO_RESERVE);
        }
        if (!g->coro) {
            nya_raise(I, ERR_ERROR,
                      "Couldn't make a stack for the generator '%s' (too many paused generators?).",
                      g->name);
            return -1;
        }
        I->gen_live++;
    }
    /* one frame per resume, at the resume site */
    if (I->nframes == I->frames_cap) {
        int cap = I->frames_cap ? I->frames_cap * 2 : 64;
        CallFrame *nf = realloc(I->frames, size_mul((size_t)cap, sizeof(CallFrame)));
        if (!nf) buf_oom();
        I->frames = nf;
        I->frames_cap = cap;
    }
    I->frames[I->nframes++] =
        (CallFrame){g->name, g->file, site ? site->line : 0, site ? site->col : 0};
    /* the body's defers go back on the shared stack under the new frame index */
    for (int i = 0; i < g->ndefers; i++) {
        if (I->ndefers == I->defers_cap) {
            int cap = I->defers_cap ? I->defers_cap * 2 : 8;
            DeferEntry *nd = realloc(I->defers, size_mul((size_t)cap, sizeof(DeferEntry)));
            if (!nd) buf_oom();
            I->defers = nd;
            I->defers_cap = cap;
        }
        I->defers[I->ndefers] = g->defers[i];
        I->defers[I->ndefers++].frame = I->nframes;
    }
    g->ndefers = 0;
    g->dropped = V_VOID;
    g->state = GEN_RUNNING;
    return 1;
}

int gen_resume_end(Interp *I, ObjGenerator *g, int status, Value *out) {
    g->status = status;
    bool finished = status != 1;
    if (!finished) { /* the entries above this generator's frame are its own defers */
        int base = I->ndefers;
        while (base > 0 && I->defers[base - 1].frame >= I->nframes) base--;
        int n = I->ndefers - base;
        if (n > 0) {
            DeferEntry *nd = realloc(g->defers, size_mul((size_t)n, sizeof(DeferEntry)));
            if (!nd) buf_oom();
            g->defers = nd;
            memcpy(g->defers, I->defers + base, (size_t)n * sizeof(DeferEntry));
            g->ndefers = n;
            I->ndefers = base;
        }
    }
    I->nframes--;
    if (finished) {
        free(g->own.roots);
        g->own = (CoroCtx){0};
        free(g->defers);
        g->defers = NULL;
        g->ndefers = 0;
        if (g->coro) {
            plat_coro_free(g->coro);
            g->coro = NULL;
            I->gen_live--;
        }
        free(g->win); /* every slot in it was closed on the way out */
        g->win = NULL;
        g->state = GEN_DONE;
        return status == 0 ? 0 : -1;
    }
    g->state = GEN_PAUSED;
    *out = g->dropped;
    return 1;
}

/* Switches to a fiber generator's stack until its body drops a value or ends: its outcome (as g->status). */
static int gen_fiber_run(Interp *I, ObjGenerator *g) {
    coro_ctx_save(I, &g->caller);
    coro_ctx_load(I, &g->own);
    g->caller_gen = I->running_gen;
    I->running_gen = g;
    g_resume_interp = I;
    plat_coro_resume(g->coro);

    /* back on the resumer's stack */
    bool finished = plat_coro_finished(g->coro);
    coro_ctx_save(I, &g->own);
    coro_ctx_load(I, &g->caller);
    I->running_gen = g->caller_gen;
    g->caller_gen = NULL;
    return finished ? g->status : 1;
}

int gen_next(Interp *I, ObjGenerator *g, Value *out) {
    int r = gen_resume_begin(I, g);
    if (r <= 0) return r;
    /* a frame generator runs right here, on the resumer's stack (VM code resumes it in its own loop) */
    return gen_resume_end(I, g, g->code ? vm_gen_resume(I, g) : gen_fiber_run(I, g), out);
}

void gen_mark(Interp *I, ObjGenerator *g) {
    gc_mark_obj(I, (Obj *)g->fn);
    gc_mark_obj(I, (Obj *)g->env);
    gc_mark_value(I, g->first_iter);
    gc_mark_value(I, g->dropped);
    gc_mark_obj(I, (Obj *)g->caller_gen);
    if (g->state == GEN_RUNNING) {
        coro_ctx_mark(I, &g->caller); /* the resumer's saved state; own is live in the interpreter */
    } else if (g->state != GEN_DONE) {
        coro_ctx_mark(I, &g->own);
    }
    for (int i = 0; i < g->ndefers; i++) gc_mark_obj(I, (Obj *)g->defers[i].env);
    gc_mark_obj(I, (Obj *)g->code);
    if (g->win && g->state != GEN_RUNNING) /* while running, its VM frame marks the window */
        for (int r = 0; r < g->code->nregs; r++) gc_mark_value(I, g->win[r]);
}

void gen_kill(Interp *I, ObjGenerator *g) {
    NYA_ASSERT(g->state != GEN_RUNNING);
    /* ParkedErrors live on the stack (or in the window) about to be freed: read them first */
    for (ParkedError *p = g->own.parked; p;) {
        ParkedError *next = p->next;
        nya_free_tb(p->tb, p->ntb);
        I->parked_live--;
        p = next;
    }
    g->own.parked = NULL;
    free(g->win);
    g->win = NULL;
    if (g->coro) {
        plat_coro_free(g->coro);
        g->coro = NULL;
        I->gen_live--;
    }
    free(g->own.roots);
    g->own = (CoroCtx){0};
    free(g->defers);
    g->defers = NULL;
    g->ndefers = 0;
}

bool gen_close(Interp *I, ObjGenerator *g) {
    if (g->state == GEN_DONE) return true;
    if (g->state == GEN_RUNNING)
        return nya_raise(I, ERR_VALUE, "The generator '%s' is already running.", g->name);
    if (g->state == GEN_NEW) { /* never started: nothing to run */
        g->state = GEN_DONE;
        return true;
    }
    g->closing = true;
    Value ignored;
    int r = gen_next(I, g, &ignored);
    if (r < 0 && g->state == GEN_PAUSED) g->closing = false; /* never resumed (depth/stack) */
    NYA_ASSERT(r != 1); /* a closing generator never yields */
    if (r < 0 && I->error_kind == ERR_GEN_CLOSE && I->has_error) { /* the signal ran its course */
        nya_free_traceback(I);
        I->has_error = false;
        I->error = V_VOID;
        I->error_kind = 0;
        return true;
    }
    return r >= 0;
}

static bool gen_m_close(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out) {
    if (!args_bind(I, "close", argc, argv, kwargs, 0, 0, NULL, NULL)) return false;
    if (!gen_close(I, AS_GENERATOR(self))) return false;
    *out = V_VOID;
    return true;
}

void gen_methods_init(Interp *I) { method_add(I, TY_GENERATOR, "close", gen_m_close); }
