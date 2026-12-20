/* Calling functions: argument binding, call frames, the recursion
 * limit, defer, function objects.
 *
 * GC: the callee, the new env, the caller's env and the return value are
 * rooted for the whole call; argv is rooted by the caller. CallFrame.name
 * always points at AST strings or literals, never at GC string bytes. */
#include "call.h"
#include "zoom.h"

#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "buf.h"
#include "breed.h"
#include "clan.h"
#include "coroutine.h"
#include "diag.h"
#include "errors.h"
#include "gc.h"
#include "handle.h"
#include "modules.h"
#include "object.h"
#include "types.h"
#include "vm.h"
#include "fuzz_sandbox.h"

/* ---- function objects ---- */

ObjFunction *function_new(Interp *I, Node *decl, ObjEnv *closure) {
    ObjStr *name = NULL;
    ROOT(I, closure ? V_OBJ(closure) : V_VOID);
    if (!decl->as.func.is_lambda && decl->as.func.name)
        name = str_intern(I, decl->as.func.name, strlen(decl->as.func.name)); /* strong table */
    ObjFunction *f = (ObjFunction *)gc_alloc_obj(I, sizeof(ObjFunction), OBJ_FUNCTION);
    UNROOT(I, 1);
    f->decl = decl;
    f->closure = closure;
    f->name = name;
    f->file = I->cur_file;
    f->src = I->cur_src;
    f->src_len = I->cur_src_len;
    f->owner = NULL;
    f->module = I->module;
    return f;
}

/* ---- defer ---- */

void call_frame_push(Interp *I, const char *name, const char *file, Node *site) {
    if (I->nframes == I->frames_cap) {
        int cap = I->frames_cap ? I->frames_cap * 2 : 64;
        CallFrame *nf = realloc(I->frames, size_mul((size_t)cap, sizeof(CallFrame)));
        if (!nf) buf_oom();
        I->frames = nf;
        I->frames_cap = cap;
    }
    I->frames[I->nframes++] = (CallFrame){name, file, site ? site->line : 0, site ? site->col : 0};
}

void defer_push(Interp *I, Node *expr) {
    if (I->ndefers == I->defers_cap) {
        int cap = I->defers_cap ? I->defers_cap * 2 : 8;
        DeferEntry *nd = realloc(I->defers, size_mul((size_t)cap, sizeof(DeferEntry)));
        if (!nd) buf_oom();
        I->defers = nd;
        I->defers_cap = cap;
    }
    I->defers[I->ndefers++] = (DeferEntry){expr, I->env, I->nframes, I->module, I->cur_file,
                                           I->cur_src, I->cur_src_len};
}

/* ---- parking a pending error ---- */

void error_park(Interp *I, ParkedError *p) {
    p->error = I->error;
    p->kind = I->error_kind;
    p->file = I->err_file;
    p->line = I->err_line;
    p->col = I->err_col;
    p->span = I->err_span;
    p->src = I->err_src;
    p->src_len = I->err_src_len;
    memcpy(p->hint, I->err_hint, sizeof p->hint);
    p->tb = I->err_tb;
    p->ntb = I->err_ntb;
    ROOT(I, p->error);
    p->next = I->parked;
    I->parked = p;
    I->parked_live++;
    I->err_tb = NULL;
    I->err_ntb = 0;
    I->has_error = false;
}

/* Removes p from the current stack's registry (no-op if it is not on it). */
static void parked_unlink(Interp *I, ParkedError *p) {
    for (ParkedError **l = &I->parked; *l; l = &(*l)->next) {
        if (*l == p) {
            *l = p->next;
            p->next = NULL;
            I->parked_live--;
            return;
        }
    }
}

void error_unpark(Interp *I, ParkedError *p) {
    nya_free_traceback(I); /* whatever the code that ran meanwhile left */
    I->error = p->error;
    I->error_kind = p->kind;
    I->err_file = p->file;
    I->err_line = p->line;
    I->err_col = p->col;
    I->err_span = p->span;
    I->err_src = p->src;
    I->err_src_len = p->src_len;
    memcpy(I->err_hint, p->hint, sizeof I->err_hint);
    I->err_tb = p->tb;
    I->err_ntb = p->ntb;
    I->has_error = true;
    parked_unlink(I, p);
    UNROOT(I, 1);
}

bool error_new_wins(Interp *I, const ParkedError *pk) {
    if (pk->kind == ERR_INTERRUPT) return false; /* the interrupt continues, whatever cleanup raised */
    if (I->error_kind == ERR_CANCEL && pk->kind == ERR_EXIT) return false; /* a cancel never beats an exit */
    if (I->error_kind == ERR_INTERRUPT) return pk->kind != ERR_EXIT; /* a fresh Ctrl+C beats an error; exit keeps going */
    return pk->kind == ERR_GEN_CLOSE || pk->kind == ERR_CANCEL || pk->kind == ERR_EXIT; /* a real error beats the signals */
}

void error_drop(Interp *I, ParkedError *p) {
    nya_free_tb(p->tb, p->ntb);
    p->tb = NULL;
    p->ntb = 0;
    parked_unlink(I, p);
    UNROOT(I, 1);
}

bool defers_run(Interp *I, int depth, bool failed) {
    ObjEnv *prev = I->env;
    ModuleSwap sw;
    ROOT(I, prev ? V_OBJ(prev) : V_VOID);
    while (I->ndefers > 0 && I->defers[I->ndefers - 1].frame >= depth) {
        DeferEntry e = I->defers[--I->ndefers];
        ROOT(I, e.env ? V_OBJ(e.env) : V_VOID);
        ParkedError pk; /* a pending error is kept: park it while the deferred code runs */
        if (failed) error_park(I, &pk);
        I->env = e.env;
        module_enter(I, e.module, &sw); /* the module that pushed it */
        if (e.module) {
            I->cur_file = e.file;
            I->cur_src = e.src;
            I->cur_src_len = e.src_len;
        }
        Value v;
        bool ok = eval_expr(I, e.expr, &v);
        module_leave(I, &sw);
        if (failed && !ok && error_new_wins(I, &pk)) error_drop(I, &pk); /* a real error beats the close signal; an interrupt drops it */
        else if (failed) error_unpark(I, &pk);
        else if (!ok) failed = true;
        UNROOT(I, 1);
    }
    I->env = prev;
    UNROOT(I, 1);
    return !failed;
}

/* ---- calls ---- */

bool recursion_error(Interp *I) {
    if (I->running_gen && I->nframes < I->max_depth) {
        nya_raise(I, ERR_RECURSION, "Too much recursion inside the generator '%s'.",
                  I->running_gen->name);
        nya_hint(I, "A generator runs on a small stack (%d MB). Move the deep recursion out of the generator, or make the recursive part a generator too and use 'drop from'.",
                 (int)(PLAT_CORO_RESERVE / ((size_t)1024 * 1024)));
        return false;
    }
    const char *task = zoom_task_name(I);
    if (task && I->nframes < I->max_depth) { /* a zoomies task also runs on a small stack */
        nya_raise(I, ERR_RECURSION, "Too much recursion inside the task '%s'.", task);
        size_t mb = zoom_task_reserve(I) / ((size_t)1024 * 1024);
        if (mb > (size_t)(PLAT_CORO_RESERVE / ((size_t)1024 * 1024))) /* the main task of zoomies.run has the big stack */
            nya_hint(I, "The stack of this task ran out (it holds %d MB). Use a loop instead of deep recursion, or check that the recursion stops.", (int)mb);
        else
            nya_hint(I, "A spawned task runs on a small stack (%d MB). Use a loop instead of deep recursion inside a zoom think.", (int)mb);
        return false;
    }
    int n = I->nframes < I->max_depth ? I->nframes : I->max_depth;
    nya_raise(I, ERR_RECURSION, "Too much recursion (more than %d calls deep).", n);
    nya_hint(I, "Check that your recursive function has a case where it stops.");
    return false;
}

static bool check_native_count(Interp *I, ObjNative *f, int argc) {
    if (argc < f->min_args)
        return nya_raise(I, ERR_TYPE, "%s() needs at least %d argument%s but got %d.", f->name,
                         f->min_args, f->min_args == 1 ? "" : "s", argc);
    if (f->max_args >= 0 && argc > f->max_args)
        return nya_raise(I, ERR_TYPE, "%s() takes %s%d argument%s but got %d.", f->name,
                         f->min_args == f->max_args ? "" : "at most ", f->max_args,
                         f->max_args == 1 ? "" : "s", argc);
    return true;
}

/* Raises the argument (pname != NULL) or return-value type error at `at`. */
static bool type_error(Interp *I, Node *t, Value v, const char *fname, const char *pname,
                       Node *at) {
    Buf tt, rr;
    buf_init(&tt);
    buf_init(&rr);
    type_text(t, &tt);
    if (IS_VOID(v) && !pname) buf_append(&rr, "void", 4);
    else if (!value_brief(I, v, &rr)) {
        buf_free(&tt);
        buf_free(&rr);
        return false;
    }
    I->cur_node = at;
    if (pname)
        nya_raise(I, ERR_TYPE, "%s() argument '%s' should be %s but got %s.", fname, pname,
                  tt.data ? tt.data : "?", rr.data ? rr.data : "");
    else
        nya_raise(I, ERR_TYPE, "%s() should bring back %s but brought back %s.", fname,
                  tt.data ? tt.data : "?", rr.data ? rr.data : "");
    buf_free(&tt);
    buf_free(&rr);
    return false;
}

static bool check_param(Interp *I, ObjFunction *f, Node *t, Value v, const char *fname,
                        const char *pname, Node *site) {
    bool match;
    ModuleSwap sw; /* the annotation is read in the function's module and file */
    module_enter(I, f->module, &sw);
    if (f->module) {
        I->cur_file = f->file;
        I->cur_src = f->src;
        I->cur_src_len = f->src_len;
    }
    bool tok = type_matches(I, t, v, &match);
    module_leave(I, &sw); /* a mismatch is reported at the call site */
    if (!tok) return false;
    if (match) return true;
    return type_error(I, t, v, fname, pname, site);
}

static bool check_annotations(Interp *I, ObjFunction *f, Value *slots, const char *fname,
                              Node *site);

/* The VM binds a register-mode call straight into its registers (slots is not I->env->slots).
 * Defaults and annotations are evaluated by the tree-walker against the env, so the env gets a
 * copy of the bound values first (and the registers get back what a default wrote). */
static void slots_sync(Interp *I, Value *from, Value *to, int n) {
    if (from != to) memcpy(to, from, (size_t)n * sizeof(Value));
}

bool bind_args(Interp *I, ObjFunction *f, Value *slots, const char *fname, int argc, Value *argv,
               ObjDict *kwargs, Node *site) {
    Node *d = f->decl;
    NodeList *ps = &d->as.func.params;
    if (!kwargs && argc == ps->count) { /* plain `f(a, b)` into `think f(x, y)`: every parameter is a
                                           plain one and gets its argument, so no default, no
                                           *rest and no **kw to look at. Anything else falls to
                                           the general path below, which re-binds from the start. */
        int k;
        for (k = 0; k < argc; k++) {
            Node *p = ps->items[k];
            if (p->as.param.kind != 0) break;
            slots[p->as.param.slot] = argv[k];
        }
        if (k == argc) {
            I->cur_node = site;
            return check_annotations(I, f, slots, fname, site);
        }
    }
    int npos = 0, required = 0;
    bool seen_star = false;
    Node *varp = NULL, *kwp = NULL;
    for (int i = 0; i < ps->count; i++) {
        Node *p = ps->items[i];
        switch (p->as.param.kind) {
        case 0:
            if (!seen_star) {
                npos++;
                if (!p->as.param.def) required++;
            }
            break;
        case 1: varp = p; seen_star = true; break;
        case 2: kwp = p; break;
        default: seen_star = true; break;
        }
    }
    I->cur_node = site;
    int bound = 0;
    for (int i = 0; i < ps->count && bound < argc; i++) {
        Node *p = ps->items[i];
        if (p->as.param.kind != 0) break;
        slots[p->as.param.slot] = argv[bound++];
    }
    if (bound < argc && !varp) {
        if (required == npos)
            return nya_raise(I, ERR_TYPE, "%s() takes %d argument%s but got %d.", fname, npos,
                             npos == 1 ? "" : "s", argc);
        return nya_raise(I, ERR_TYPE, "%s() takes %d to %d arguments but got %d.", fname,
                         required, npos, argc);
    }
    if (varp) {
        ObjTuple *t = tuple_new(I, argc - bound); /* items start void */
        slots[varp->as.param.slot] = V_OBJ(t);
        for (int i = bound; i < argc; i++) t->items[i - bound] = argv[i];
    }
    ObjDict *extra = NULL;
    if (kwp) {
        extra = dict_new(I);
        slots[kwp->as.param.slot] = V_OBJ(extra);
    }
    if (kwargs) {
        for (int j = 0; j < kwargs->t.count; j++) {
            struct Entry *e = &kwargs->t.entries[j];
            if (e->deleted) continue;
            const char *key = AS_STR(e->key)->chars;
            Node *hit = NULL;
            for (int i = 0; i < ps->count; i++) {
                Node *p = ps->items[i];
                if (p->as.param.kind == 0 && strcmp(p->as.param.name, key) == 0) {
                    hit = p;
                    break;
                }
            }
            if (hit) {
                if (!IS_UNDEF(slots[hit->as.param.slot]))
                    return nya_raise(I, ERR_TYPE, "%s() got multiple values for argument '%s'.",
                                     fname, key);
                slots[hit->as.param.slot] = e->value;
            } else if (extra) {
                if (!table_set(I, &extra->t, e->key, e->value)) return false;
            } else {
                const char **cands =
                    malloc(size_mul((size_t)(ps->count ? ps->count : 1), sizeof(char *)));
                if (!cands) buf_oom();
                int nc = 0;
                for (int i = 0; i < ps->count; i++)
                    if (ps->items[i]->as.param.kind == 0) cands[nc++] = ps->items[i]->as.param.name;
                const char *best = closest_name(key, cands, nc);
                free(cands);
                if (best)
                    return nya_raise(I, ERR_TYPE,
                                     "%s() got an unexpected argument '%s'. Did you mean '%s'?",
                                     fname, key, best);
                return nya_raise(I, ERR_TYPE, "%s() got an unexpected argument '%s'.", fname, key);
            }
        }
    }
    /* missing arguments: defaults are evaluated now, in this call's env */
    for (int i = 0; i < ps->count; i++) {
        Node *p = ps->items[i];
        if (p->as.param.kind != 0 || !IS_UNDEF(slots[p->as.param.slot])) continue;
        if (!p->as.param.def) {
            I->cur_node = site;
            return nya_raise(I, ERR_TYPE, "%s() is missing argument '%s'.", fname,
                             p->as.param.name);
        }
        Value v;
        ModuleSwap sw; /* a default runs in the function's own module and file */
        module_enter(I, f->module, &sw);
        if (f->module) {
            I->cur_file = f->file;
            I->cur_src = f->src;
            I->cur_src_len = f->src_len;
        }
        call_frame_push(I, fname, f->file, site); /* errors in a default show the callee frame */
        slots_sync(I, slots, I->env->slots, d->as.func.local_count);
        bool dok = vm_eval(I, p->as.param.def, &v);
        slots_sync(I, I->env->slots, slots, d->as.func.local_count);
        I->nframes--;
        module_leave(I, &sw);
        if (!dok) return false;
        slots[p->as.param.slot] = v;
    }
    return check_annotations(I, f, slots, fname, site);
}

static bool check_annotations(Interp *I, ObjFunction *f, Value *slots, const char *fname,
                              Node *site) {
    NodeList *ps = &f->decl->as.func.params;
    bool synced = false;
    for (int i = 0; i < ps->count; i++) {
        Node *p = ps->items[i];
        Node *t = p->as.param.type;
        if (!t || p->as.param.kind == 3) continue;
        if (!synced) { /* an annotation may read a parameter */
            slots_sync(I, slots, I->env->slots, f->decl->as.func.local_count);
            synced = true;
        }
        Value v = slots[p->as.param.slot];
        if (p->as.param.kind == 0) {
            if (!check_param(I, f, t, v, fname, p->as.param.name, site)) return false;
        } else if (p->as.param.kind == 1) {
            ObjTuple *tp = (ObjTuple *)v.as.obj;
            for (int k = 0; k < tp->count; k++)
                if (!check_param(I, f, t, tp->items[k], fname, p->as.param.name, site)) return false;
        } else {
            Table *tb = &((ObjDict *)v.as.obj)->t;
            for (int k = 0; k < tb->count; k++) {
                if (tb->entries[k].deleted) continue;
                if (!check_param(I, f, t, tb->entries[k].value, fname, p->as.param.name, site))
                    return false;
            }
        }
    }
    return true;
}

/* The two halves of a call around its body, shared by run_body and the VM's calls in its own loop
 * (vm.c): enter pushes the call frame named after f at `site` and switches to f's module and file
 * (saving the old ones in *sw); leave runs the frame's defers and the `-> T` check, switches back
 * and pops the frame. The function runs in the module (and file) it was defined in: module_enter
 * followed by the file/text override, with the module store skipped in the common case that the
 * callee lives in the module that is already running. leave roots *ret while it runs code and
 * sets it to void on an error. I->env must be the call's env for both. */
void call_body_enter(Interp *I, ObjFunction *f, Node *site, ModuleSwap *sw) {
    Node *d = f->decl;
    call_frame_push(I, d->as.func.is_lambda ? "<kitten>" : d->as.func.name, f->file, site);
    *sw = (ModuleSwap){I->module, I->cur_file, I->cur_src, I->cur_src_len};
    if (f->module && f->module != I->module) I->module = f->module;
    I->cur_file = f->file;
    I->cur_src = f->src;
    I->cur_src_len = f->src_len;
}

bool call_body_leave(Interp *I, ObjFunction *f, bool ok, Value *ret, const ModuleSwap *sw) {
    Node *d = f->decl;
    if (!ok) *ret = V_VOID;
    ROOT(I, *ret);
    if (I->ndefers > 0 && I->defers[I->ndefers - 1].frame >= I->nframes)
        ok = defers_run(I, I->nframes, !ok) && ok;
    if (ok && d->as.func.ret_type) {
        Node *t = d->as.func.ret_type;
        bool match;
        ok = type_matches(I, t, *ret, &match);
        if (ok && !match)
            ok = type_error(I, t, *ret, d->as.func.is_lambda ? "<kitten>" : d->as.func.name, NULL, t);
    }
    module_leave(I, sw);
    I->nframes--;
    UNROOT(I, 1);
    return ok;
}

/* Runs the body of `f` with its arguments already bound in `env`: call_body_enter, the body,
 * call_body_leave. The shared tail of call_function and of a zoom call's body (zoom.c). f and env
 * are rooted by the caller. Forced inline into call_function: every Nyathon call costs C stack,
 * and generator stacks are small (stack_margin). */
#if defined(__GNUC__)
__attribute__((always_inline))
#endif
static inline bool run_body(Interp *I, ObjFunction *f, ObjEnv *env, Node *site, Value *out) {
    Node *d = f->decl;
    ObjEnv *prev = I->env;
    ROOT(I, prev ? V_OBJ(prev) : V_VOID);
    I->env = env;
    ModuleSwap sw;
    call_body_enter(I, f, site, &sw);
    Value ret = V_VOID;
    bool ok;
    ObjCode *vc = vm_enabled(I) ? vm_code_for(I, f) : NULL;
    if (vc) {
        ok = vm_call(I, f, vc, env, NULL, site, &ret);
    } else if (vm_enabled(I)) {
        ok = false; /* vm_code_for raised the RecursionError */
    } else if (d->as.func.expr_body) {
        ok = eval_expr(I, d->as.func.body, &ret);
    } else {
        const char *label = NULL;
        ok = exec_stmt(I, d->as.func.body, &ret, &label) != EXEC_ERROR;
    }
    ok = call_body_leave(I, f, ok, &ret, &sw);
    UNROOT(I, 1);
    I->env = prev;
    if (ok) {
        I->cur_node = site;
        *out = ret;
    }
    return ok;
}

static bool call_function(Interp *I, Value callee, int argc, Value *argv, ObjDict *kwargs,
                          Value *out, Node *site, bool has_self, Value self) {
    if (!NYA_POLL_INTERRUPT(I)) return false; /* Ctrl+C: hooks, properties and born calls are safe points too */
    ObjFunction *f = AS_FUNCTION(callee);
    Node *d = f->decl;
    const char *fname = d->as.func.is_lambda ? "<kitten>" : d->as.func.name;
    if (d->as.func.is_method && !has_self) { /* read through its clan: the first argument is `myself` */
        const char *cn = f->owner ? f->owner->name->chars : "?";
        I->cur_node = site;
        if (argc < 1)
            return nya_raise(I, ERR_TYPE, "%s.%s() needs %s %s as its first argument.", cn, fname,
                             article(cn), cn);
        if (!f->owner || !value_is_instance(f->owner, argv[0])) {
            Buf rr;
            buf_init(&rr);
            if (!value_brief(I, argv[0], &rr)) {
                buf_free(&rr);
                return false;
            }
            nya_raise(I, ERR_TYPE, "%s.%s() needs %s %s as its first argument, got %s.", cn, fname,
                      article(cn), cn, rr.data ? rr.data : "");
            buf_free(&rr);
            return false;
        }
        self = argv[0];
        has_self = true;
        argv++;
        argc--;
    }
    if (I->nframes >= I->max_depth || stack_low(I)) return recursion_error(I);

    ObjEnv *prev = I->env;
    int nroot = 0;
    ROOT(I, callee);
    nroot++;
    ROOT(I, prev ? V_OBJ(prev) : V_VOID);
    nroot++;
    /* A function whose env never escapes (resolver: no nested think/kitten/clan, comprehension,
     * defer, outer, drop or zoom in its own scope) takes a recycled env and hands it back after a
     * normal return. On an error the env is simply dropped and left to the GC. */
    bool recycle = !d->as.func.env_escapes;
    NYA_ASSERT(!recycle || (!d->as.func.is_generator && !d->as.func.is_zoom));
    ObjEnv *env = recycle ? env_acquire(I, f->closure, d->as.func.local_count)
                          : env_new(I, f->closure, d->as.func.local_count);
    env->fn = d;
    ROOT(I, V_OBJ(env));
    nroot++;
    I->env = env;
    if (d->as.func.is_method) {
        env->slots[d->as.func.myself_slot] = self;
        env->owner = f->owner;
    }
    Value ret = V_VOID;
    bool ok = bind_args(I, f, env->slots, fname, argc, argv, kwargs, site);
    if (ok && d->as.func.is_generator) {
        ok = gen_new(I, f, env, &ret); /* nothing runs until the first next */
    } else if (ok && d->as.func.is_zoom) {
        ok = zoom_call_new(I, f, env, &ret); /* nothing runs until wait_for or zoomies.run */
    } else if (ok) {
        ok = run_body(I, f, env, site, &ret);
    }
    UNROOT(I, nroot);
    I->env = prev;
    if (ok) {
        if (recycle) env_release(I, env); /* the call is over and nothing else holds env */
        I->cur_node = site;
        *out = ret;
    }
    return ok;
}

bool call_function_body(Interp *I, ObjFunction *f, ObjEnv *env, Node *site, Value *out) {
    return run_body(I, f, env, site, out);
}

/* A method read from a type clan is called with the receiver as its first argument. */
static bool check_self(Interp *I, ObjNative *f, Value self) {
    if (value_type_id(self) == f->self_type) return true;
    return nya_raise(I, ERR_TYPE, "%s() needs %s %s but got %s.", f->name,
                     article(type_id_name(f->self_type)), type_id_name(f->self_type),
                     value_type_name(self));
}

bool call_value(Interp *I, Value callee, int argc, Value *argv, ObjDict *kwargs, Value *out) {
    FUZZ_STEP_BOOL(I);
    if (!NYA_POLL_INTERRUPT(I)) return false; /* Ctrl+C: the safe point of every call */
    Node *site = I->cur_node;
    if (IS_NATIVE(callee)) {
        ObjNative *f = AS_NATIVE(callee);
        Value self = V_VOID;
        if (f->is_method && f->self_type < 0) { /* handle method: the native checks its receiver */
            if (argc >= 1) {
                self = argv[0];
                argv++;
                argc--;
            }
        } else if (f->is_method) {
            if (argc < 1)
                return nya_raise(I, ERR_TYPE, "%s() needs %s %s to work on.", f->name,
                                 article(type_id_name(f->self_type)),
                                 type_id_name(f->self_type));
            self = argv[0];
            argv++;
            argc--;
            if (!check_self(I, f, self)) return false;
        }
        if (!check_native_count(I, f, argc)) return false;
        *out = V_VOID;
        bool ok = f->fn(I, self, argc, argv, kwargs, out);
        I->cur_node = site;
        return ok;
    }
    if (IS_FUNCTION(callee)) return call_function(I, callee, argc, argv, kwargs, out, site, false, V_VOID);
    if (IS_BOUND(callee)) {
        ObjBound *b = AS_BOUND(callee);
        if (IS_NATIVE(b->method)) {
            ObjNative *f = AS_NATIVE(b->method);
            if (!check_native_count(I, f, argc)) return false;
            *out = V_VOID;
            ROOT(I, callee);
            bool ok = f->fn(I, b->self, argc, argv, kwargs, out);
            UNROOT(I, 1);
            I->cur_node = site;
            return ok;
        }
        if (IS_FUNCTION(b->method) && AS_FUNCTION(b->method)->decl->as.func.is_method) {
            ROOT(I, callee);
            bool ok = call_function(I, b->method, argc, argv, kwargs, out, site, true, b->self);
            UNROOT(I, 1);
            return ok;
        }
        if (IS_FUNCTION(b->method)) { /* the receiver becomes the first argument */
            Value *nv = malloc(size_mul((size_t)argc + 1, sizeof(Value)));
            if (!nv) buf_oom();
            nv[0] = b->self;
            for (int i = 0; i < argc; i++) nv[i + 1] = argv[i];
            ROOT(I, callee);
            bool ok = call_function(I, b->method, argc + 1, nv, kwargs, out, site, false, V_VOID);
            UNROOT(I, 1);
            free(nv);
            return ok;
        }
    }
    if (IS_CLAN(callee)) {
        /* Error clans (built-in and user) and user clans share the clan protocol; the native
         * Error `born` does what the old special path did. */
        if (AS_CLAN(callee)->handle_type || AS_CLAN(callee)->is_record)
            return handle_clan_call(I, AS_CLAN(callee), argc, argv, kwargs, out);
        if (clan_is_error(I, AS_CLAN(callee)) || AS_CLAN(callee)->decl)
            return clan_instantiate(I, AS_CLAN(callee), argc, argv, kwargs, out);
        if (type_is_callable(AS_CLAN(callee))) return type_call(I, AS_CLAN(callee), argc, argv, kwargs, out);
        return nya_raise(I, ERR_ERROR, "'calling types' isn't implemented yet.");
    }
    if (IS_VARIANT(callee)) {
        ObjVariant *vr = AS_VARIANT(callee);
        if (vr->is_ctor) return variant_construct(I, vr, argc, argv, kwargs, out);
        Buf bn;
        buf_init(&bn);
        variant_qualified_name(vr, &bn);
        if (vr->nfields == 0) nya_raise(I, ERR_TYPE, "%s has no fields, so it can't be called.", bn.data);
        else nya_raise(I, ERR_TYPE, "%s is a value, not a constructor, so it can't be called.", bn.data);
        buf_free(&bn);
        return false;
    }
    Value hook;
    if (hook_lookup(callee, "call", &hook)) { /* calling an instance runs its `call` method */
        ROOT(I, callee);
        ROOT(I, hook);
        bool ok = call_method(I, callee, hook, argc, argv, kwargs, out);
        UNROOT(I, 2);
        return ok;
    }
    return nya_raise(I, ERR_TYPE, "Can't call a value of type %s.", value_type_name(callee));
}

/* Calls `method` with `self` as the receiver (a clan method gets it as `myself`,
 * any other callable as its first argument). The call site is I->cur_node. */
bool call_method(Interp *I, Value self, Value method, int argc, Value *argv, ObjDict *kwargs,
                 Value *out) {
    if (IS_FUNCTION(method) && AS_FUNCTION(method)->decl->as.func.is_method)
        return call_function(I, method, argc, argv, kwargs, out, I->cur_node, true, self);
    Value b;
    ROOT(I, self);
    ROOT(I, method);
    ObjBound *bd = (ObjBound *)gc_alloc_obj(I, sizeof(ObjBound), OBJ_BOUND);
    UNROOT(I, 2);
    bd->self = self;
    bd->method = method;
    b = V_OBJ(bd);
    ROOT(I, b);
    bool ok = call_value(I, b, argc, argv, kwargs, out);
    UNROOT(I, 1);
    return ok;
}
