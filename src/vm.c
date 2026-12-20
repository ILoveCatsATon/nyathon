/* The bytecode VM: the frame stack, the register stack and the dispatch loop (code.h describes
 * the instruction format).
 *
 * Frames: every running code object has a VMFrame on I->vm_frames (a GC root: vm_mark marks its
 * code, function, env and registers). A frame's register window lives in a chunk of the register
 * stack and never moves while the frame lives, so a pointer into it stays valid across calls that
 * push more frames (C code re-entering the VM through call_value). The frame records are only
 * reached by index, as that array may grow.
 *
 * Calls: a call from VM code to a compiled function pushes the callee's frame and carries on in
 * the same dispatch loop (vm_enter / vm_leave: no C recursion). The callee's arguments are bound
 * straight into its register window (or its env, when the env escapes) by bind_args, with the
 * caller's argument registers as argv: windows never move, so argv stays valid while the stack
 * grows for the callee (and for anything a default argument runs). Everything else (natives, bound
 * methods, clans, generator and zoom functions, functions that do not compile) goes through
 * call_value; when that reaches a compiled function, run_body (call.c) enters the VM again through
 * vm_call, a nested dispatch loop whose entry frame returns to C.
 *
 * Errors: every instruction that can fail sets I->cur_node to its node first and goes to `error`.
 * There the frame's handler table (code.h) is searched for the innermost region around the
 * instruction (or the call it waits for). The scope slots opened inside the region close first,
 * innermost first (an open for loop's iterator ends early, a catch/always slot forgets its parked
 * error), then the loop goes on at the handler: a catch dispatcher (CATCHENTER ...), or the always
 * block run for an error (PARK ... ALWAYSEND). With no region the frame is left as a failed call
 * (its defers run, the CallFrame pops) and the search repeats in the caller, until the loop's entry
 * frame returns false with the error pending. A parked error lives in a slot of the register
 * window, so it survives calls and never moves; every way out of its handler closes it.
 *
 * Recursion: a call counts I->nframes against --max-depth exactly like call_function, and the same
 * recursion_error is raised at the same depth. Frames pushed in the loop use no C stack, so each
 * charges VM_CALL_STACK bytes against the C stack budget instead (it moves I->stack_base, which is
 * saved per C stack with the rest of a CoroCtx): a run bounded by the stack rather than the depth
 * (a generator or task stack, or a --max-depth above what the stack holds) still stops with the
 * stack's RecursionError, a little deeper than the tree-walker (whose calls cost at least ~1.7 KB).
 *
 * Generators: a frame generator's register window is its own heap block (coroutine.h). Its frame
 * goes over that window, and DROP is only ever in the generator's own body, so it always runs with
 * that frame on top: it saves the ip and the open slots in the frame and goes back to the resumer.
 * VM code resumes a generator in its own loop (FORNEXT, CFORNEXT and next() push the frame: gpush;
 * DROP delivers the value; gend handles the end), and an unwinding loop over a paused one closes it
 * the same way (gclose), so chains of generators never recurse in C. Any other resume (gen_next from
 * C) is vm_gen_resume, a nested loop whose entry frame is the generator's. What the body left on
 * the shared per-stack state (the roots of open loops and parked errors, parked errors, the handled
 * error, env, file and module) is moved into the generator until the next resume puts it back, so
 * the resumer finds that state as it left it. Closing resumes at the DROP with the close signal
 * raised there. A generator frame never charges VM_CALL_STACK: in the loop it uses no C stack (as
 * the tree-walker's own-stack generators cost their resumer none), and vm_gen_resume is a C call,
 * checked by stack_low like any other.
 *
 * Dispatch: computed goto on gcc/clang, a switch with NYA_VM_SWITCH (or another compiler). */
#include "vm.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "arith.h"
#include "ast.h"
#include "buf.h"
#include "builtins.h"
#include "call.h"
#include "collections.h"
#include "common.h"
#include "coroutine.h"
#include "errors.h"
#include "fuzz_sandbox.h"
#include "gc.h"
#include "match.h"
#include "modules.h"
#include "object.h"
#include "ustr.h"
#include "zoom.h"

#if !defined(NYA_VM_SWITCH) && !defined(__GNUC__)
#define NYA_VM_SWITCH 1
#endif

typedef struct VMChunk {
    struct VMChunk *prev, *next;
    size_t cap;
    Value v[];
} VMChunk;

typedef struct VMFrame {
    ObjCode *code;
    ObjFunction *fn; /* NULL for module code */
    ObjEnv *env;
    Value *base;     /* the register window: code->nregs Values, then code->nslots Slots */
    VMChunk *saved_chunk; /* the register stack top before this frame */
    Value *saved_top;
    /* while this frame waits for a callee pushed in the same loop: */
    const uint32_t *ip; /* its CALL/CALLX instruction */
    int live;           /* its open scope slots */
    /* a callee pushed in the loop (vm_enter): what vm_leave restores */
    ObjEnv *prev_env;
    Node *site;
    ModuleSwap sw;
    bool recycle; /* the env came from env_acquire: hand it back after a normal return */
    ParkedError *close_pk; /* waiting for gclose: the pending error, parked while the generator closes */
    ObjGenerator *gen; /* a frame generator's frame; its ip/live: the DROP to resume at */
    int rbase;         /* gen: the root depth at its resume (what lies above is its own) */
} VMFrame;

/* The C stack a frame pushed in the loop is charged: about what a tree-walker call uses (1.5 KB), so
 * the stack limit falls at a similar depth in both engines. */
#define VM_CALL_STACK ((uintptr_t)1536)

#define VM_CHUNK_VALUES ((size_t)16384)
/* A scope slot: an open for loop (its Iter) or a catch/always handler being run (its parked error). */
typedef struct Slot {
    bool is_park;
    bool handling;          /* park: I->handling / handling_pk were set by this catch (HANDLING) */
    Value saved_handling;   /* ... and are put back by park_close */
    ParkedError *saved_pk;
    union {
        Iter it;
        ParkedError pk;
    } u;
} Slot;
#define SLOT_VALUES ((sizeof(Slot) + sizeof(Value) - 1) / sizeof(Value))

ObjCode *vm_code_for(Interp *I, ObjFunction *f) {
    if (f->code) return f->code;
    Node *d = f->decl;
    ObjCode *c = d->as.func.vmcode; /* one code object per decl, whatever the closure */
    if (!c) {
        c = compile_function(I, d);
        if (!c) { /* the stack ran out while compiling */
            recursion_error(I);
            return NULL;
        }
        if (I->vm_ncodes == I->vm_codes_cap) {
            I->vm_codes_cap = I->vm_codes_cap ? I->vm_codes_cap * 2 : 64;
            I->vm_codes = realloc(I->vm_codes, size_mul((size_t)I->vm_codes_cap, sizeof *I->vm_codes));
            if (!I->vm_codes) buf_oom();
        }
        I->vm_codes[I->vm_ncodes++] = c;
        d->as.func.vmcode = c;
    }
    f->code = c;
    return c;
}

/* ---- frames and register windows ---- */

static VMChunk *chunk_new(VMChunk *prev, size_t cap) {
    VMChunk *c = malloc(sizeof(VMChunk) + cap * sizeof(Value));
    if (!c) buf_oom();
    c->prev = prev;
    c->next = NULL;
    c->cap = cap;
    return c;
}

static void frames_reserve(Interp *I) {
    if (I->vm_nframes == I->vm_frames_cap) {
        int cap = I->vm_frames_cap ? I->vm_frames_cap * 2 : 64;
        VMFrame *nf = realloc(I->vm_frames, size_mul((size_t)cap, sizeof(VMFrame)));
        if (!nf) buf_oom();
        I->vm_frames = nf;
        I->vm_frames_cap = cap;
    }
}

/* Pushes a frame for c with a cleared register window; returns its index. */
static int frame_push(Interp *I, ObjCode *c, ObjFunction *fn, ObjEnv *env) {
    if (!I->vm_chunk) {
        size_t first = I->vm_first_cap ? I->vm_first_cap : VM_CHUNK_VALUES;
        size_t want = (size_t)c->nregs + (size_t)c->nslots * SLOT_VALUES;
        I->vm_chunk = chunk_new(NULL, want > first ? want : first);
        I->vm_top = I->vm_chunk->v;
    }
    frames_reserve(I);
    size_t need = (size_t)c->nregs + (size_t)c->nslots * SLOT_VALUES;
    VMFrame *f = &I->vm_frames[I->vm_nframes];
    f->saved_chunk = I->vm_chunk;
    f->saved_top = I->vm_top;
    if ((size_t)(I->vm_chunk->v + I->vm_chunk->cap - I->vm_top) < need) { /* the next chunk */
        VMChunk *nx = I->vm_chunk->next;
        if (nx && nx->cap < need) { /* unused (above every live window): replace it with a bigger one */
            for (VMChunk *d = nx; d;) {
                VMChunk *dn = d->next;
                free(d);
                d = dn;
            }
            I->vm_chunk->next = nx = NULL;
        }
        if (!nx) {
            nx = chunk_new(I->vm_chunk, need > VM_CHUNK_VALUES ? need : VM_CHUNK_VALUES);
            I->vm_chunk->next = nx;
        }
        I->vm_chunk = nx;
        I->vm_top = nx->v;
    }
    f->base = I->vm_top;
    I->vm_top += need;
    for (int i = 0; i < c->nregs; i++) f->base[i] = V_VOID;
    f->code = c;
    f->fn = fn;
    f->env = env;
    f->prev_env = NULL;
    f->gen = NULL;
    f->close_pk = NULL;
    return I->vm_nframes++;
}

static void frame_pop(Interp *I) {
    VMFrame *f = &I->vm_frames[--I->vm_nframes];
    I->vm_chunk = f->saved_chunk;
    I->vm_top = f->saved_top;
}

static void frames_mark(Interp *I, VMFrame *frames, int n) {
    for (int i = 0; i < n; i++) {
        VMFrame *f = &frames[i];
        gc_mark_obj(I, (Obj *)f->code);
        gc_mark_obj(I, (Obj *)f->fn);
        gc_mark_obj(I, (Obj *)f->env);
        gc_mark_obj(I, (Obj *)f->prev_env);
        for (int r = 0; r < f->code->nregs; r++) gc_mark_value(I, f->base[r]);
    }
}

void vm_mark(Interp *I) {
    for (int i = 0; i < I->vm_ncodes; i++) gc_mark_obj(I, (Obj *)I->vm_codes[i]);
    frames_mark(I, I->vm_frames, I->vm_nframes);
}

void vm_stack_mark(Interp *I, const VMStack *s) { frames_mark(I, s->frames, s->nframes); }

void vm_stack_swap(Interp *I, VMStack *s) {
    VMStack t = {I->vm_frames, I->vm_nframes, I->vm_frames_cap, I->vm_chunk, I->vm_top, I->vm_first_cap, I->vm_call_scale};
    I->vm_frames = s->frames;
    I->vm_nframes = s->nframes;
    I->vm_frames_cap = s->frames_cap;
    I->vm_chunk = s->chunk;
    I->vm_top = s->top;
    I->vm_first_cap = s->first_cap;
    I->vm_call_scale = s->call_scale;
    *s = t;
}

static void chunks_free(VMChunk *c) {
    while (c && c->prev) c = c->prev;
    while (c) {
        VMChunk *n = c->next;
        free(c);
        c = n;
    }
}

void vm_stack_free(VMStack *s) {
    NYA_ASSERT(s->nframes == 0);
    chunks_free(s->chunk);
    free(s->frames);
    *s = (VMStack){0};
}

static bool vm_run(Interp *I, int fi, Value *ret);

static bool vm_run(Interp *I, int fi, Value *ret);

bool vm_eval(Interp *I, Node *n, Value *out) {
    if (!vm_enabled(I)) return eval_expr(I, n, out);
    if (stack_low(I)) return recursion_error(I); /* as eval_expr does */
    if (!n->vmexpr) { /* compiled once, kept in the node (it dies with its arena) */
        ObjCode *c = compile_expr(I, n);
        if (!c) return recursion_error(I); /* the stack ran out while compiling */
        if (I->vm_ncodes == I->vm_codes_cap) {
            I->vm_codes_cap = I->vm_codes_cap ? I->vm_codes_cap * 2 : 64;
            I->vm_codes = realloc(I->vm_codes, size_mul((size_t)I->vm_codes_cap, sizeof *I->vm_codes));
            if (!I->vm_codes) buf_oom();
        }
        I->vm_codes[I->vm_ncodes++] = c;
        n->vmexpr = c;
    }
    int fi = frame_push(I, n->vmexpr, NULL, I->env);
    bool ok = vm_run(I, fi, out);
    frame_pop(I);
    return ok;
}

void vm_free(Interp *I) {
    VMChunk *c = I->vm_chunk;
    while (c && c->prev) c = c->prev;
    while (c) {
        VMChunk *n = c->next;
        free(c);
        c = n;
    }
    free(I->vm_codes);
    I->vm_codes = NULL;
    I->vm_ncodes = I->vm_codes_cap = 0;
    free(I->vm_frames);
    I->vm_frames = NULL;
    I->vm_nframes = I->vm_frames_cap = 0;
    I->vm_chunk = NULL;
    I->vm_top = NULL;
}

/* ---- slow paths ---- */

static ObjEnv *env_up(ObjEnv *e, uint32_t depth) {
    for (uint32_t d = 0; d < depth; d++) e = e->parent;
    return e;
}

static BindCtx bind_ctx(uint32_t mode, Value *K, uint32_t kt) {
    BindCtx c = {.decl = (mode & BIND_DECL) != 0, .create = (mode & BIND_CREATE) != 0,
                 .fixed = (mode & BIND_FIXED) != 0};
    if (kt != VM_NONE) c.type = (Node *)(intptr_t)K[kt].as.i;
    return c;
}

/* Looks the global up in the running module, then the builtins, and caches a hit. */
static Value *global_find(Interp *I, GlobalCache *g) {
    Table *gt = &I->module->globals;
    Value *s = table_get_str(gt, g->name, g->len, g->hash);
    bool inb = false;
    if (!s) {
        s = table_get_str(&I->builtins, g->name, g->len, g->hash);
        inb = true;
    }
    if (s) {
        g->gtab = gt;
        g->gver = gt->version;
        g->bver = I->builtins.version;
        g->slotp = s;
        g->in_builtins = inb;
    }
    return s;
}

static bool global_read_slow(Interp *I, GlobalCache *g, Node *n, Value *out) {
    Value *s = global_find(I, g);
    if (s && !IS_UNDEF(*s)) {
        *out = *s;
        return true;
    }
    I->cur_node = n;
    return eval_read_name(I, n, out); /* is_main, or the error */
}

static bool global_write_slow(Interp *I, GlobalCache *g, Node *n, Value v, const BindCtx *c) {
    if (!eval_bind_name(I, n, v, c)) return false; /* positions its own errors, as for the tree-walker */
    Table *gt = &I->module->globals; /* the name exists now: cache its slot */
    Value *s = table_get_str(gt, g->name, g->len, g->hash);
    if (s) {
        g->gtab = gt;
        g->gver = gt->version;
        g->bver = I->builtins.version;
        g->slotp = s;
        g->in_builtins = false;
    }
    return true;
}

static bool to_text(Interp *I, Node *p, Value v, Value *out) {
    Node *spec = p->as.bin.b;
    /* A plain {x} of an immutable value is left as it is: concat() writes it, so no string is made
     * for it and a later part cannot change what it prints. */
    if (!spec && p->as.bin.op == OP_FORMAT && (IS_STR(v) || IS_INT(v) || IS_FLOAT(v) || IS_BOOL(v) || IS_VOID(v))) {
        *out = v;
        return true;
    }
    Buf b;
    buf_init(&b);
    I->cur_node = p;
    bool ok = spec ? format_spec(I, v, spec->as.str.s, spec->as.str.len, &b)
            : p->as.bin.op == OP_FORMAT_DEBUG ? value_repr(I, v, &b) : value_str(I, v, &b);
    if (ok) *out = V_OBJ(str_new(I, b.data ? b.data : "", b.len));
    buf_free(&b);
    return ok;
}

static Value concat(Interp *I, Value *parts, int n) {
    Buf b;
    buf_init(&b);
    for (int i = 0; i < n; i++) {
        Value v = parts[i];
        if (IS_STR(v)) {
            buf_append(&b, AS_STR(v)->chars, AS_STR(v)->len);
        } else if (IS_INT(v)) { /* what value_str prints, without its format machinery */
            char tmp[24];
            char *e = tmp + sizeof tmp, *q = e;
            int64_t x = v.as.i;
            uint64_t u = x < 0 ? (uint64_t)0 - (uint64_t)x : (uint64_t)x;
            do *--q = (char)('0' + u % 10); while ((u /= 10) != 0);
            if (x < 0) *--q = '-';
            buf_append(&b, q, (size_t)(e - q));
        } else {
            value_str(I, v, &b); /* float, bool, void: cannot fail */
        }
    }
    Value r = V_OBJ(str_new(I, b.data ? b.data : "", b.len));
    buf_free(&b);
    return r;
}

static bool arg_spread(Interp *I, Node *a, Value sq, ObjList *args) {
    if (!call_spread_check(I, a, sq)) return false;
    ObjList *items;
    if (!collect_items(I, sq, a, &items)) return false;
    ROOT(I, V_OBJ(items));
    for (int j = 0; j < items->count; j++) list_push(I, args, items->items[j]);
    UNROOT(I, 1);
    return true;
}

/* ---- scope slots (for iterators, parked errors) ---- */

/* Closes a catch/always slot: puts back what its HANDLING replaced, then restores the parked error
 * (unpark: the pending one is discarded) or forgets it (drop: the pending one stays). */
static void park_close(Interp *I, Slot *s, bool unpark) {
    if (s->handling) {
        I->handling = s->saved_handling;
        I->handling_pk = s->saved_pk;
        s->handling = false;
    }
    if (unpark) error_unpark(I, &s->u.pk);
    else error_drop(I, &s->u.pk);
}

/* An error is unwinding: closes the slots [depth, *live), innermost first. The pending error wins
 * over any error closing an iterator raises. Stops at a for loop that owns a paused frame
 * generator, and returns that generator: the loop closes it itself (gclose), so closing a chain
 * of generators does not recurse in C. NULL when every slot is closed. */
static ObjGenerator *slots_unwind(Interp *I, Slot *SL, int *live, int depth) {
    while (*live > depth) {
        Slot *s = &SL[*live - 1];
        if (!s->is_park && s->u.it.owned && IS_GENERATOR(s->u.it.src)) {
            ObjGenerator *g = AS_GENERATOR(s->u.it.src);
            if (g->code && g->state == GEN_PAUSED) return g; /* what iter_end would close */
        }
        --*live;
        if (s->is_park) park_close(I, s, false);
        else (void)iter_end(I, &s->u.it, true);
    }
    return NULL;
}

/* ---- calls in the loop ---- */

/* call_value + call_function for a compiled function, up to the body: pushes the callee's frame
 * with its arguments bound and its CallFrame pushed. 1 = pushed (the new top frame), 0 = not a call
 * the loop runs itself (use call_value; nothing happened yet), -1 = error raised (nothing pushed).
 * argv points into a caller's register window or a list held in one; site is I->cur_node. */
static int vm_enter(Interp *I, ObjFunction *f, int argc, Value *argv, ObjDict *kwargs, Node *site,
                    bool has_self, Value self) {
    Node *d = f->decl;
    if (d->as.func.is_method != has_self || d->as.func.is_generator || d->as.func.is_zoom) return 0;
#ifdef NYA_FUZZ
    if (!fuzz_step(I)) return -1;
#endif
    if (!NYA_POLL_INTERRUPT(I)) return -1; /* Ctrl+C: the safe point of every call */
    if (I->nframes >= I->max_depth || stack_low(I)) {
        recursion_error(I);
        return -1;
    }
    ObjCode *c = vm_code_for(I, f); /* after the stack check: a first compile at the limit raises it too */
    if (!c) return -1;
    bool recycle = !d->as.func.env_escapes;
    ObjEnv *env = recycle ? env_acquire(I, f->closure, d->as.func.local_count)
                          : env_new(I, f->closure, d->as.func.local_count);
    env->fn = d;
    if (has_self) env->owner = f->owner; /* what `elder` reads */
    ObjEnv *prev = I->env;
    int fi = frame_push(I, c, f, env); /* no collection from here until the frame is in place */
    VMFrame *F = &I->vm_frames[fi];
    F->prev_env = prev;
    F->site = site;
    F->recycle = recycle;
    Value *slots = c->nlocals ? F->base : env->slots;
    for (int i = 0; i < c->nlocals; i++) slots[i] = V_UNDEF;
    if (has_self) slots[d->as.func.myself_slot] = self;
    I->env = env;
    if (!bind_args(I, f, slots, d->as.func.is_lambda ? "<kitten>" : d->as.func.name, argc, argv,
                   kwargs, site)) {
        I->env = prev; /* the env is left to the GC, as call_function does */
        frame_pop(I);
        return -1;
    }
    call_body_enter(I, f, site, &I->vm_frames[fi].sw);
    I->stack_base += VM_CALL_STACK * I->vm_call_scale;
    return 1;
}

/* Leaves the top frame, a callee vm_enter pushed: as call_body_leave and the end of
 * call_function (ok = it returned *v normally). Returns false with the error pending. */
static bool vm_leave(Interp *I, bool ok, Value *v) {
    VMFrame *F = &I->vm_frames[I->vm_nframes - 1];
    ObjFunction *f = F->fn;
    if (ok && f->decl->as.func.ret_type && F->code->nlocals) /* the `-> T` check reads the env */
        memcpy(F->env->slots, F->base, (size_t)F->code->nlocals * sizeof(Value));
    I->stack_base -= VM_CALL_STACK * I->vm_call_scale;
    ModuleSwap sw = F->sw;
    ok = call_body_leave(I, f, ok, v, &sw); /* the frame stays marked while defers run */
    F = &I->vm_frames[I->vm_nframes - 1];
    ObjEnv *env = F->env;
    I->env = F->prev_env;
    Node *site = F->site;
    bool recycle = F->recycle;
    frame_pop(I);
    if (ok) {
        if (recycle) env_release(I, env); /* the call is over and nothing else holds env */
        I->cur_node = site;
    }
    return ok;
}

static bool vm_run(Interp *I, int fi, Value *ret);

/* Runs comprehension code cc on `first` (the first iterable) in a new env under the running one. */
static bool vm_comp(Interp *I, ObjCode *cc, Value first, Value *out) {
    ObjEnv *env = env_new(I, I->env, cc->decl->as.comp.local_count);
    ROOT(I, V_OBJ(env));
    ObjEnv *saved = I->env;
    I->env = env;
    int fi = frame_push(I, cc, NULL, env);
    I->vm_frames[fi].base[0] = first;
    bool ok = vm_run(I, fi, out);
    frame_pop(I);
    I->env = saved;
    UNROOT(I, 1);
    return ok;
}

/* ---- frame generators ---- */

/* A frame generator's own window: its registers and loop slots, which never move.
 * shortcut: one malloc per generator, not counted by the GC's allocation pacing; pool them if
 * short-lived generators show up in profiles. */
Value *vm_window_new(const ObjCode *c) {
    size_t n = (size_t)c->nregs + (size_t)c->nslots * SLOT_VALUES;
    Value *w = malloc(size_mul(n ? n : 1, sizeof(Value)));
    if (!w) buf_oom();
    for (int i = 0; i < c->nregs; i++) w[i] = V_VOID;
    return w;
}

/* Puts the per-stack state the body left (as `own` holds it) back on the interpreter, keeping the
 * resumer's in g->caller (marked through g while the body runs). Returns the root depth to move back. */
static int gen_state_enter(Interp *I, ObjGenerator *g) {
    CoroCtx *own = &g->own;
    g->caller = (CoroCtx){.env = I->env, .handling = I->handling, .handling_pk = I->handling_pk,
                          .parked = I->parked, .cur_node = I->cur_node, .cur_file = I->cur_file,
                          .cur_src = I->cur_src, .cur_src_len = I->cur_src_len, .module = I->module};
    int rbase = I->nroots;
    for (int i = 0; i < own->nroots; i++) ROOT(I, own->roots[i]);
    own->nroots = 0;
    if (own->parked) { /* its parked errors go back on top of the resumer's, newest first */
        ParkedError *t = own->parked;
        while (t->next) t = t->next;
        t->next = I->parked;
        I->parked = own->parked;
        own->parked = NULL;
    }
    I->env = own->env;
    I->handling = own->handling;
    I->handling_pk = own->handling_pk;
    I->cur_node = own->cur_node;
    I->cur_file = own->cur_file;
    I->cur_src = own->cur_src;
    I->cur_src_len = own->cur_src_len;
    I->module = own->module;
    return rbase;
}

/* The body paused: what it left above rbase and above the resumer's parked errors moves into `own`. */
static void gen_state_save(Interp *I, ObjGenerator *g, int rbase) {
    CoroCtx *own = &g->own;
    int n = I->nroots - rbase; /* the roots of its open loops and parked errors */
    if (n > own->roots_cap) {
        Value *r = realloc(own->roots, size_mul((size_t)n, sizeof(Value)));
        if (!r) buf_oom();
        own->roots = r;
        own->roots_cap = n;
    }
    if (n > 0) memcpy(own->roots, I->roots + rbase, (size_t)n * sizeof(Value));
    own->nroots = n;
    I->nroots = rbase;
    if (I->parked != g->caller.parked) {
        ParkedError *t = I->parked;
        while (t->next != g->caller.parked) t = t->next;
        t->next = NULL;
        own->parked = I->parked;
        I->parked = g->caller.parked;
    }
    own->env = I->env;
    own->handling = I->handling;
    own->handling_pk = I->handling_pk; /* points into the window, which never moves */
    own->cur_node = I->cur_node;
    own->cur_file = I->cur_file;
    own->cur_src = I->cur_src;
    own->cur_src_len = I->cur_src_len;
    own->module = I->module;
}

static void gen_state_leave(Interp *I, ObjGenerator *g) {
    CoroCtx *c = &g->caller;
    I->env = c->env;
    I->handling = c->handling;
    I->handling_pk = c->handling_pk;
    I->cur_node = c->cur_node;
    I->cur_file = c->cur_file;
    I->cur_src = c->cur_src;
    I->cur_src_len = c->cur_src_len;
    I->module = c->module;
    *c = (CoroCtx){0};
    c->handling = V_VOID;
}

/* Pushes generator g's frame over its window, with the state its body left put back (g is RUNNING:
 * gen_resume_begin ran). Returns the frame's index. */
static int gen_frame_push(Interp *I, ObjGenerator *g) {
    int rbase = gen_state_enter(I, g);
    frames_reserve(I);
    int fi = I->vm_nframes++;
    I->vm_frames[fi] = (VMFrame){.code = g->code, .fn = g->fn, .env = g->own.env, .base = g->win,
                                 .saved_chunk = I->vm_chunk, .saved_top = I->vm_top, .gen = g,
                                 .ip = g->ip >= 0 ? g->code->ins + g->ip : NULL, .live = g->live,
                                 .rbase = rbase};
    return fi;
}

/* Pops generator frame fi (the top one): paused at its DROP (frame ip/live), or ended (ok = it
 * finished normally, else an error is pending). An ended body's defers run here, on its own state,
 * as at the end of a call. The resumer's state is back afterwards. Returns ok after the defers. */
static bool gen_frame_pop(Interp *I, ObjGenerator *g, int fi, bool paused, bool ok) {
    int rbase = I->vm_frames[fi].rbase;
    if (paused) {
        g->ip = (int)(I->vm_frames[fi].ip - g->code->ins);
        g->live = I->vm_frames[fi].live;
    }
    frame_pop(I);
    if (paused) {
        gen_state_save(I, g, rbase);
    } else { /* nothing reads the window any more (it is no longer marked; gen_resume_end frees it) */
        if (I->ndefers > 0 && I->defers[I->ndefers - 1].frame >= I->nframes)
            ok = defers_run(I, I->nframes, !ok) && ok;
        NYA_ASSERT(I->nroots == rbase && I->parked == g->caller.parked);
    }
    gen_state_leave(I, g);
    return ok;
}

int vm_gen_resume(Interp *I, ObjGenerator *g) {
    int fi = gen_frame_push(I, g);
    if (g->closing && g->ip >= 0) { /* the close signal, raised by the drop it is paused at */
        nya_free_traceback(I);
        I->has_error = true;
        I->error = V_VOID;
        I->error_kind = ERR_GEN_CLOSE;
    }
    g->status = 0;
    Value ret;
    bool ok = vm_run(I, fi, &ret);
    bool paused = ok && g->status == 1;
    ok = gen_frame_pop(I, g, fi, paused, ok);
    return paused ? 1 : ok ? 0 : -1;
}

/* ---- the dispatch loop ---- */

#ifndef NYA_VM_SWITCH
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic" /* labels as values (computed goto) */
#endif

/* Runs frame fi from its first instruction to its RET, and every frame its calls push on the way.
 * false = error raised. Frames are reached by index (the array may move); windows never move. */
static bool vm_run(Interp *I, int fi, Value *ret) {
    int cur = fi; /* the running frame */
    ObjCode *code;
    ObjEnv *env;
    Value *R, *K;
    Slot *SL;
    Node **nodes;
    const uint32_t *ins0, *ip;
    uint32_t ins;
    int live = 0; /* for slots [0, live) hold an open iterator */
    Value rv;     /* the value a returning frame brings back (or a generator frame drops) */
    ObjGenerator *pg = NULL; /* a frame generator to resume in this loop (gpush) */
    bool gok = false; /* a generator frame ended normally (gend) */

#define LOAD_FRAME()                                                                               \
    do {                                                                                           \
        VMFrame *F_ = &I->vm_frames[cur];                                                          \
        code = F_->code;                                                                           \
        env = F_->env;                                                                             \
        R = F_->base;                                                                              \
        K = code->k;                                                                               \
        SL = (Slot *)(void *)(R + code->nregs);                                                    \
        nodes = code->nodes;                                                                       \
        ins0 = code->ins;                                                                          \
    } while (0)
    LOAD_FRAME();
    ip = ins0;
    if (I->vm_frames[fi].gen) { /* a frame generator: from its start, or from the DROP it paused at */
        live = I->vm_frames[fi].live;
        if (I->vm_frames[fi].ip) {
            ip = I->vm_frames[fi].ip;
            if (I->vm_frames[fi].gen->closing) goto error; /* vm_gen_resume raised the close signal there */
            ip += code_op_words[*ip & 0xff];
        }
    }
#ifdef NYA_FUZZ
    if (!fuzz_step(I)) goto error; /* every entry into a dispatch loop costs a step, like a tree-walker call */
#endif

#define A (ins >> 8)
#define RK(word) (((word) & VM_KBIT) ? K[(word) & ~VM_KBIT] : R[(word)])
#define NODE (nodes[ip - ins0])
#define POS() (I->cur_node = NODE)
#define TARGET(word) (ins0 + (word))

#ifdef NYA_VM_SWITCH
#define CASE(n) case OP_##n:
#define NEXT(n)                                                                                    \
    {                                                                                              \
        ip += (n);                                                                                 \
        continue;                                                                                  \
    }
#define JUMP(p)                                                                                    \
    {                                                                                              \
        ip = (p);                                                                                  \
        continue;                                                                                  \
    }
    for (;;) {
    resume:
        ins = *ip;
        switch (ins & 0xff) {
#else
    static void *const labels[OP_COUNT] = {
#define X(n, wds) &&L_##n,
        NYA_OPCODES(X)
#undef X
    };
#define CASE(n) L_##n:
#define DISPATCH()                                                                                 \
    do {                                                                                           \
        ins = *ip;                                                                                 \
        goto *labels[ins & 0xff];                                                                  \
    } while (0)
#define NEXT(n)                                                                                    \
    {                                                                                              \
        ip += (n);                                                                                 \
        DISPATCH();                                                                                \
    }
#define JUMP(p)                                                                                    \
    {                                                                                              \
        ip = (p);                                                                                  \
        DISPATCH();                                                                                \
    }
    DISPATCH();
    {
        {
#endif

/* int OP int through int_arith (the tree-walker's integer rules and errors), else arith_values */
#define ARITH(name, tok)                                                                           \
    CASE(name) {                                                                                   \
        Value b = RK(ip[1]), c = RK(ip[2]), r;                                                     \
        POS();                                                                                     \
        if (IS_INT(b) && IS_INT(c)) {                                                              \
            if (!int_arith(I, tok, b.as.i, c.as.i, &r)) goto error;                                \
        } else if (!arith_values(I, tok, b, c, &r)) {                                              \
            goto error;                                                                            \
        }                                                                                          \
        R[A] = r;                                                                                  \
        NEXT(3);                                                                                   \
    }
/* int OP int compares inline (they cannot fail), anything else through compare_values */
#define COMPARE(name, tok, cop)                                                                    \
    CASE(name) {                                                                                   \
        Value b = RK(ip[1]), c = RK(ip[2]);                                                        \
        bool res;                                                                                  \
        if (IS_INT(b) && IS_INT(c)) {                                                              \
            res = b.as.i cop c.as.i;                                                               \
        } else {                                                                                   \
            POS();                                                                                 \
            if (!compare_values(I, tok, b, c, &res)) goto error;                                   \
        }                                                                                          \
        R[A] = V_BOOL(res);                                                                        \
        NEXT(3);                                                                                   \
    }

            CASE(HALT) goto error; /* never emitted */
            CASE(MOVE) {
                R[A] = R[ip[1]];
                NEXT(2);
            }
            CASE(LOADK) {
                R[A] = K[ip[1]];
                NEXT(2);
            }
            CASE(CHKDEF) {
                if (IS_UNDEF(R[A])) {
                    name_no_value(I, NODE);
                    goto error;
                }
                NEXT(1);
            }
            CASE(GETENV) {
                Value v = env_up(env, ip[1])->slots[ip[2]];
                if (IS_UNDEF(v)) {
                    name_no_value(I, NODE);
                    goto error;
                }
                R[A] = v;
                NEXT(3);
            }
            CASE(SETENV) {
                env_up(env, ip[2])->slots[ip[3]] = RK(ip[1]);
                NEXT(4);
            }
            CASE(BINDNAME) { /* eval_bind_name positions its own errors and else leaves I->cur_node */
                BindCtx c = bind_ctx(ip[2], K, ip[3]);
                if (!eval_bind_name(I, NODE, RK(ip[1]), &c)) goto error;
                NEXT(4);
            }
            CASE(TYPECHK) { /* a typed register local; the type is read with the locals in the env */
                Value v = RK(ip[1]);
                if (!IS_UNDEF(v)) {
                    if (A) memcpy(env->slots, R, (size_t)code->nlocals * sizeof(Value));
                    Node *nm = NODE;
                    if (!check_declared(I, (Node *)(intptr_t)K[ip[2]].as.i, v, nm->as.name.name, nm))
                        goto error;
                }
                NEXT(3);
            }
            CASE(GETGLOBAL) {
                GlobalCache *g = &code->gcache[ip[1]];
                Table *gt = &I->module->globals;
                if (g->gtab == gt && g->gver == gt->version &&
                    (!g->in_builtins || g->bver == I->builtins.version) && !IS_UNDEF(*g->slotp)) {
                    R[A] = *g->slotp;
                    NEXT(2);
                }
                Value v;
                if (!global_read_slow(I, g, NODE, &v)) goto error;
                R[A] = v;
                NEXT(2);
            }
            CASE(SETGLOBAL) {
                GlobalCache *g = &code->gcache[ip[2]];
                ObjModule *m = I->module;
                Value v = RK(ip[1]);
                /* the plain case: an existing global, no fixed or typed globals, no fixed/typed `cat` */
                if (g->gtab == &m->globals && g->gver == m->globals.version && !g->in_builtins &&
                    !m->nfixed && !m->ntyped && !(ip[3] & BIND_FIXED) && ip[4] == VM_NONE) {
                    *g->slotp = v;
                    NEXT(5);
                }
                BindCtx c = bind_ctx(ip[3], K, ip[4]);
                if (!global_write_slow(I, g, NODE, v, &c)) goto error;
                NEXT(5);
            }
            ARITH(ADD, TOK_PLUS)
            ARITH(SUB, TOK_MINUS)
            ARITH(MUL, TOK_STAR)
            ARITH(IDIV, TOK_SLASH_SLASH)
            ARITH(MOD, TOK_PERCENT)
            CASE(BINOP) {
                Value r;
                POS();
                if (!arith_values(I, (int)ip[3], RK(ip[1]), RK(ip[2]), &r)) goto error;
                R[A] = r;
                NEXT(4);
            }
            CASE(NEG) {
                Value a = RK(ip[1]), r;
                if (IS_INT(a) && a.as.i != INT64_MIN) {
                    r = V_INT(-a.as.i);
                } else {
                    POS();
                    if (!unary_value(I, TOK_MINUS, a, &r)) goto error;
                }
                R[A] = r;
                NEXT(2);
            }
            CASE(UNOP) {
                Value r;
                POS();
                if (!unary_value(I, (int)ip[2], RK(ip[1]), &r)) goto error;
                R[A] = r;
                NEXT(3);
            }
            CASE(NOT) {
                R[A] = V_BOOL(!value_truthy(RK(ip[1])));
                NEXT(2);
            }
            COMPARE(LT, TOK_LESS, <)
            COMPARE(LE, TOK_LESS_EQUAL, <=)
            COMPARE(GT, TOK_GREATER, >)
            COMPARE(GE, TOK_GREATER_EQUAL, >=)
            COMPARE(EQ, TOK_EQUAL_EQUAL, ==)
            COMPARE(NE, TOK_BANG_EQUAL, !=)
            CASE(CMP) {
                bool res;
                POS();
                if (!compare_values(I, (int)ip[3], RK(ip[1]), RK(ip[2]), &res)) goto error;
                R[A] = V_BOOL(res);
                NEXT(4);
            }
            CASE(JMP) JUMP(TARGET(ip[1]))
            CASE(JMPF) {
                if (!value_truthy(R[A])) JUMP(TARGET(ip[1]))
                NEXT(2);
            }
            CASE(JMPT) {
                if (value_truthy(R[A])) JUMP(TARGET(ip[1]))
                NEXT(2);
            }
            CASE(JMPV) {
                if (IS_VOID(R[A])) JUMP(TARGET(ip[1]))
                NEXT(2);
            }
            CASE(JMPNV) {
                if (!IS_VOID(R[A])) JUMP(TARGET(ip[1]))
                NEXT(2);
            }
            CASE(TOSTR) {
                Value r;
                if (!to_text(I, NODE, RK(ip[1]), &r)) goto error;
                R[A] = r;
                NEXT(2);
            }
            CASE(CONCAT) {
                Value r = concat(I, &R[ip[1]], (int)ip[2]);
                R[A] = r;
                NEXT(3);
            }
            CASE(RANGE) {
                Value r;
                POS();
                if (!range_make(I, RK(ip[1]), RK(ip[2]), RK(ip[3]), ip[4] != 0, &r)) goto error;
                R[A] = r;
                NEXT(5);
            }
            CASE(CALL) {
                Value r;
                POS();
                if (IS_FUNCTION(R[ip[1]])) {
                    int e = vm_enter(I, AS_FUNCTION(R[ip[1]]), (int)ip[2], &R[ip[1] + 1], NULL, NODE, false, V_VOID);
                    if (e > 0) goto pushed;
                    if (e < 0) goto error;
                } else if (IS_BOUND(R[ip[1]]) && IS_FUNCTION(AS_BOUND(R[ip[1]])->method)) {
                    ObjBound *b = AS_BOUND(R[ip[1]]);
                    int e = vm_enter(I, AS_FUNCTION(b->method), (int)ip[2], &R[ip[1] + 1], NULL, NODE, true, b->self);
                    if (e > 0) goto pushed;
                    if (e < 0) goto error;
                } else if ((ip[2] == 1 || ip[2] == 2) && IS_GENERATOR(R[ip[1] + 1]) &&
                           AS_GENERATOR(R[ip[1] + 1])->code && builtin_is_next(R[ip[1]])) {
                    /* next(g[, default]) of a frame generator: resumed in this loop (see gpush) */
#ifdef NYA_FUZZ
                    if (!fuzz_step(I)) goto error;
#endif
                    if (!NYA_POLL_INTERRUPT(I)) goto error; /* as call_value */
                    pg = AS_GENERATOR(R[ip[1] + 1]);
                    int e = gen_resume_begin(I, pg);
                    if (e > 0) goto gpush;
                    if (e < 0) goto error;
                    goto gnone; /* finished already */
                }
                if (!call_value(I, R[ip[1]], (int)ip[2], &R[ip[1] + 1], NULL, &r)) goto error;
                R[A] = r;
                NEXT(3);
            }
            CASE(CALLX) {
                ObjList *l = ip[2] == VM_NONE ? NULL : AS_LIST(R[ip[2]]);
                ObjDict *kw = ip[3] == VM_NONE ? NULL : AS_DICT(R[ip[3]]);
                Value r;
                POS();
                if (IS_FUNCTION(R[ip[1]])) {
                    int e = vm_enter(I, AS_FUNCTION(R[ip[1]]), l ? l->count : 0, l ? l->items : &R[ip[1]], kw, NODE,
                                     false, V_VOID);
                    if (e > 0) goto pushed;
                    if (e < 0) goto error;
                } else if (IS_BOUND(R[ip[1]]) && IS_FUNCTION(AS_BOUND(R[ip[1]])->method)) {
                    ObjBound *b = AS_BOUND(R[ip[1]]);
                    int e = vm_enter(I, AS_FUNCTION(b->method), l ? l->count : 0, l ? l->items : &R[ip[1]], kw, NODE,
                                     true, b->self);
                    if (e > 0) goto pushed;
                    if (e < 0) goto error;
                }
                if (!call_value(I, R[ip[1]], l ? l->count : 0, l ? l->items : &R[ip[1]], kw, &r)) goto error;
                R[A] = r;
                NEXT(4);
            }
            CASE(LISTNEW) {
                R[A] = V_OBJ(list_new(I, (int)ip[1]));
                NEXT(2);
            }
            CASE(LISTADD) { /* cannot fail */
                list_push(I, AS_LIST(R[A]), RK(ip[1]));
                NEXT(2);
            }
            CASE(SPREAD) {
                I->cur_node = NODE->as.bin.a; /* where the tree-walker leaves it after the operand: the iterate hook is called from here */
                if (!spread_into(I, NODE, RK(ip[1]), R[A], ip[2] != 0)) goto error;
                NEXT(3);
            }
            CASE(ARGSPREAD) {
                I->cur_node = NODE->as.bin.a; /* as SPREAD */
                if (!arg_spread(I, NODE, RK(ip[1]), AS_LIST(R[A]))) goto error;
                NEXT(2);
            }
            CASE(TOTUPLE) {
                ObjTuple *t = tuple_new(I, AS_LIST(R[ip[1]])->count);
                ObjList *l = AS_LIST(R[ip[1]]);
                for (int i = 0; i < l->count; i++) t->items[i] = l->items[i];
                R[A] = V_OBJ(t);
                NEXT(2);
            }
            CASE(TUPLE) {
                ObjTuple *t = tuple_new(I, (int)ip[2]);
                for (uint32_t i = 0; i < ip[2]; i++) t->items[i] = R[ip[1] + i];
                R[A] = V_OBJ(t);
                NEXT(3);
            }
            CASE(SETNEW) {
                R[A] = V_OBJ(set_new(I));
                NEXT(1);
            }
            CASE(SETADD) {
                POS();
                if (!table_set(I, &AS_SET(R[A])->t, RK(ip[1]), V_VOID)) goto error;
                NEXT(2);
            }
            CASE(DICTNEW) {
                R[A] = V_OBJ(dict_new(I));
                NEXT(1);
            }
            CASE(DICTSET) {
                POS();
                if (!table_set(I, &AS_DICT(R[A])->t, RK(ip[1]), RK(ip[2]))) goto error;
                NEXT(3);
            }
            CASE(DICTMERGE) {
                if (!dict_merge_into(I, NODE, RK(ip[1]), AS_DICT(R[A]))) goto error;
                NEXT(2);
            }
            CASE(KWADD) {
                if (!call_kw_add(I, AS_DICT(R[A]), AS_STR(K[ip[1]]), RK(ip[2]), NODE)) goto error;
                NEXT(3);
            }
            CASE(KWMERGE) {
                if (!call_kw_merge(I, NODE, RK(ip[1]), AS_DICT(R[A]))) goto error;
                NEXT(2);
            }
            CASE(INDEX) {
                Value r;
                POS();
                if (!index_get(I, RK(ip[1]), RK(ip[2]), &r)) goto error;
                R[A] = r;
                NEXT(3);
            }
            CASE(SETINDEX) {
                POS();
                if (!index_set(I, RK(ip[1]), RK(ip[2]), RK(ip[3]))) goto error;
                NEXT(4);
            }
            CASE(SLICE) {
                Value r;
                POS();
                if (!slice_get(I, RK(ip[1]), RK(ip[2]), RK(ip[3]), RK(ip[4]), &r)) goto error;
                R[A] = r;
                NEXT(5);
            }
            CASE(SETSLICE) {
                POS();
                if (!slice_set(I, RK(ip[1]), RK(ip[2]), RK(ip[3]), RK(ip[4]), RK(ip[5]))) goto error;
                NEXT(6);
            }
            CASE(GETATTR) {
                Value r;
                if (ip[2] != VM_NONE) I->cur_node = (Node *)(intptr_t)K[ip[2]].as.i;
                if (!attr_get(I, RK(ip[1]), NODE->as.attr.attr, &r)) goto error;
                R[A] = r;
                NEXT(3);
            }
            CASE(GETATTRQ) {
                Value r;
                if (!aug_attr_current(I, NODE, RK(ip[1]), ip[2] != 0, &r)) goto error;
                R[A] = r;
                NEXT(3);
            }
            CASE(SETATTR) {
                POS();
                if (!attr_set(I, RK(ip[1]), NODE->as.attr.attr, RK(ip[2]))) goto error;
                NEXT(3);
            }
            CASE(MKFUNC) {
                R[A] = V_OBJ(function_new(I, NODE, env));
                NEXT(1);
            }
            CASE(DEFGLOBAL) {
                Node *fn = NODE;
                if (!bind_global_name(I, fn, fn->as.func.name, RK(ip[1]))) goto error;
                NEXT(2);
            }
            CASE(FORPREP) {
                POS();
                if (!iter_begin(I, R[A], NODE, &SL[ip[1]].u.it)) goto error;
                SL[ip[1]].is_park = false;
                live = (int)ip[1] + 1;
                NEXT(2);
            }
            CASE(FORNEXT) {
                Value item;
                POS(); /* the iterable, as exec_for sets it before each iter_next */
                Iter *it = &SL[ip[1]].u.it;
                int r;
                if (IS_GENERATOR(it->src) && AS_GENERATOR(it->src)->code) { /* resumed in this loop (gpush) */
                    if (it->at) I->cur_node = it->at; /* the resume site, as iter_next sets it */
                    pg = AS_GENERATOR(it->src);
                    if ((r = gen_resume_begin(I, pg)) > 0) goto gpush;
                } else {
                    r = iter_next(I, it, &item);
                }
                if (r == 1) {
                    R[A] = item;
                    NEXT(3);
                }
                live = (int)ip[1];
                iter_end(I, &SL[ip[1]].u.it, false); /* not early: nothing to close, it only unroots */
                if (r < 0) goto error;
                JUMP(TARGET(ip[2]))
            }
            CASE(ITEREND) {
                if (NODE) I->cur_node = NODE;
                live = (int)ip[1];
                if (!iter_end(I, &SL[ip[1]].u.it, true)) goto error;
                NEXT(2);
            }
            CASE(POLL) {
                if (!NYA_POLL_INTERRUPT(I)) goto error; /* Ctrl+C: the safe point of every loop pass */
#ifdef NYA_FUZZ
                if (!fuzz_step(I)) goto error;
#endif
                NEXT(1);
            }
            CASE(REPPREP) {
                if (NODE) I->cur_node = NODE;
                if (!repeat_count_check(I, R[A])) goto error;
                NEXT(1);
            }
            CASE(POS) {
                POS();
                NEXT(1);
            }
            CASE(REPNEXT) {
                Value *ctr = &R[ip[1]];
                if (ctr->as.i >= R[A].as.i) JUMP(TARGET(ip[2]))
                ctr->as.i++;
                NEXT(3);
            }
            CASE(RET) {
                NYA_ASSERT(live == 0);
                rv = RK(ip[1]);
                goto returned;
            }
            CASE(RETV) {
                NYA_ASSERT(live == 0);
                rv = V_VOID;
                goto returned;
            }
            CASE(ADOPT) {
                POS();
                if (!module_adopt(I, NODE)) goto error;
                NEXT(1);
            }
            CASE(EXPRSTMT) {
                expr_stmt_done(R[A]);
                NEXT(1);
            }
            CASE(UNPACK) {
                if (NODE) I->cur_node = NODE;
                int star = ip[4] == VM_NONE ? -1 : (int)ip[4];
                if (!unpack_values(I, RK(ip[1]), (int)ip[3], star, &R[ip[2]])) goto error;
                NEXT(5);
            }
            CASE(SHOO) {
                if (!(ip[1] == VM_NONE ? shoo_name(I, NODE) : shoo_slot(I, NODE, &R[ip[1]]))) goto error;
                NEXT(2);
            }
            CASE(DELINDEX) {
                POS();
                if (!index_delete(I, RK(ip[1]), RK(ip[2]))) goto error;
                NEXT(3);
            }
            CASE(DELSLICE) {
                POS();
                if (!slice_delete(I, RK(ip[1]), RK(ip[2]), RK(ip[3]), RK(ip[4]))) goto error;
                NEXT(5);
            }
            CASE(DELATTR) {
                POS();
                if (!attr_delete(I, RK(ip[1]), NODE->as.attr.attr)) goto error;
                NEXT(2);
            }
            CASE(DEFER) {
                defer_push(I, NODE->as.ret.value);
                NEXT(1);
            }
            CASE(HISS) { /* both raise */
                if (ip[1] == VM_NONE) (void)hiss_bare(I, NODE);
                else (void)hiss_value(I, NODE, RK(ip[1]));
                goto error;
            }
            CASE(INSIST) {
                Value m = ip[1] == VM_NONE ? V_VOID : RK(ip[1]);
                (void)insist_fail(I, NODE, ip[1] == VM_NONE ? NULL : &m);
                goto error;
            }
            CASE(CATCHENTER) {
                if (ERR_IS_SIGNAL(I->error_kind)) JUMP(TARGET(ip[1])) /* no catch takes it: on to always */
                error_park(I, &SL[A].u.pk);
                SL[A].is_park = true;
                SL[A].handling = false;
                live = (int)A + 1;
                NEXT(2);
            }
            CASE(CATCHTEST) {
                bool m;
                if (A) memcpy(env->slots, R, (size_t)code->nlocals * sizeof(Value));
                if (!catch_matches(I, (Node *)(intptr_t)K[ip[2]].as.i, SL[ip[1]].u.pk.error, &m)) goto error;
                if (!m) JUMP(TARGET(ip[3]))
                NEXT(4);
            }
            CASE(CATCHERR) {
                R[A] = SL[ip[1]].u.pk.error;
                NEXT(2);
            }
            CASE(HANDLING) {
                Slot *s = &SL[A];
                s->saved_handling = I->handling;
                s->saved_pk = I->handling_pk;
                s->handling = true;
                I->handling = s->u.pk.error;
                I->handling_pk = &s->u.pk;
                NEXT(1);
            }
            CASE(PARKEND) {
                live = (int)A;
                park_close(I, &SL[A], false);
                NEXT(1);
            }
            CASE(CATCHNOMATCH) { /* A is parked unless the error was a signal */
                if (live > (int)A) {
                    live = (int)A;
                    park_close(I, &SL[A], true);
                }
                goto error;
            }
            CASE(PARK) {
                error_park(I, &SL[A].u.pk);
                SL[A].is_park = true;
                SL[A].handling = false;
                live = (int)A + 1;
                NEXT(1);
            }
            CASE(ALWAYSEND) {
                live = (int)A;
                park_close(I, &SL[A], true);
                goto error;
            }
            CASE(ALWAYSFAIL) { /* as run_always: the new error replaces the parked one, with these exceptions */
                const ParkedError *pk = &SL[A].u.pk;
                bool keep = pk->kind == ERR_INTERRUPT ||
                            (pk->kind == ERR_EXIT && (I->error_kind == ERR_INTERRUPT || I->error_kind == ERR_CANCEL));
                live = (int)A;
                park_close(I, &SL[A], keep);
                goto error;
            }
            CASE(PARKEXIT) {
                bool keep = SL[A].u.pk.kind == ERR_INTERRUPT; /* the interrupt continues: no jump or bring_back stops it */
                live = (int)A;
                park_close(I, &SL[A], keep);
                if (keep) goto error;
                NEXT(1);
            }
            CASE(MATCH) { /* match_pattern reads names and binds captures through I->env */
                bool m = false;
                if (ip[2] & 1) memcpy(env->slots, R, (size_t)code->nlocals * sizeof(Value));
                bool ok = match_pattern(I, NODE, RK(ip[1]), &m);
                if (m && (ip[2] & 2)) memcpy(R, env->slots, (size_t)code->nlocals * sizeof(Value));
                if (!ok) goto error;
                R[A] = V_BOOL(m);
                NEXT(3);
            }
            CASE(MATCHFAIL) {
                (void)match_no_case(I, NODE, RK(ip[1]));
                goto error;
            }
            CASE(DECORATED) {
                POS();
                if (!exec_decorated(I, NODE)) goto error;
                NEXT(1);
            }
            CASE(CLAN) {
                POS();
                if (!exec_clan(I, NODE)) goto error;
                NEXT(1);
            }
            CASE(BREED) {
                POS();
                if (!exec_breed(I, NODE)) goto error;
                NEXT(1);
            }
            CASE(ELDER) {
                Value r;
                POS();
                if (!elder_get(I, NODE, env_up(env, ip[2])->owner, RK(ip[1]), &r)) goto error;
                R[A] = r;
                NEXT(3);
            }
            CASE(COMP) { /* the comprehension code runs in a nested loop, like a call from C */
                Value r;
                if (stack_low(I)) {
                    (void)recursion_error(I);
                    goto error;
                }
                if (!vm_comp(I, (ObjCode *)K[ip[2]].as.obj, R[ip[1]], &r)) goto error;
                R[A] = r;
                NEXT(3);
            }
            CASE(CFORNEXT) {
                Value item;
                Iter *it = &SL[ip[1]].u.it;
                int r;
                if (IS_GENERATOR(it->src) && AS_GENERATOR(it->src)->code) { /* as FORNEXT */
                    if (it->at) I->cur_node = it->at;
                    pg = AS_GENERATOR(it->src);
                    if ((r = gen_resume_begin(I, pg)) > 0) goto gpush;
                } else {
                    r = iter_next(I, it, &item);
                }
                if (r == 1) {
                    R[A] = item;
                    NEXT(3);
                }
                live = (int)ip[1];
                iter_end(I, &SL[ip[1]].u.it, false);
                if (r < 0) goto error;
                JUMP(TARGET(ip[2]))
            }
            CASE(DKEY) {
                Value d = RK(ip[1]), item;
                bool found;
                if (!IS_DICT(d)) {
                    (void)nya_raise(I, ERR_TYPE, "Can't unpack a value of type %s by key.", value_type_name(d));
                    goto error;
                }
                I->cur_node = NODE;
                if (!table_get(I, &AS_DICT(d)->t, K[ip[2]], &item, &found)) goto error;
                if (!found) {
                    (void)key_error(I, d, K[ip[2]]);
                    goto error;
                }
                R[A] = item;
                NEXT(3);
            }
            CASE(DROP) { /* only in generator code: the top frame is the generator's (see gpush) */
                ObjGenerator *g = I->vm_frames[cur].gen;
                NYA_ASSERT(g && cur == I->vm_nframes - 1);
                if (NODE) I->cur_node = NODE;
                if (g->closing) {
                    (void)nya_raise(I, ERR_VALUE, "A generator can't drop a value while it's being closed.");
                    goto error;
                }
                g->dropped = RK(ip[1]);
                I->vm_frames[cur].ip = ip;
                I->vm_frames[cur].live = live;
                if (cur == fi) { /* resumed from C (vm_gen_resume) */
                    g->status = 1;
                    return true;
                }
                (void)gen_frame_pop(I, g, cur, true, true);
                (void)gen_resume_end(I, g, 1, &rv);
                cur--;
                LOAD_FRAME();
                ip = I->vm_frames[cur].ip;
                live = I->vm_frames[cur].live;
                ins = *ip;
                if (NODE) POS(); /* back at the resume site (call_value restores it the same way) */
                R[A] = rv; /* the item or result of the resumer's FORNEXT, CFORNEXT or CALL (3 words each) */
                NEXT(3);
            }
            CASE(GENEXP) {
                Value first = R[ip[1]], r;
                if (!is_iterable(first)) { /* checked now, like Python; the rest runs on the first next */
                    I->cur_node = NODE;
                    (void)nya_raise(I, ERR_TYPE, "Can't loop over %s.", value_type_name(first));
                    goto error;
                }
                ObjCode *gcode = (ObjCode *)K[ip[2]].as.obj;
                if (!genexp_new(I, gcode->decl, gcode, first, &r)) goto error;
                R[A] = r;
                NEXT(3);
            }
            CASE(WITHENTER) { /* eval.c with_item up to the body; enter and leave stay rooted in registers */
                Value v = R[A];
                if (NODE) I->cur_node = NODE;
                if (!eval_with_method(I, v, "enter", &R[ip[2]])) goto error;
                if (!eval_with_method(I, v, "leave", &R[ip[1]])) goto error;
                I->cur_node = (Node *)(intptr_t)K[ip[3]].as.i;
                Value entered;
                if (!call_value(I, R[ip[2]], 0, NULL, NULL, &entered)) goto error;
                R[ip[2]] = entered;
                NEXT(4);
            }
            CASE(WITHLEAVE) {
                Value arg = V_VOID, r;
                POS();
                if (!call_value(I, R[A], 1, &arg, NULL, &r)) goto error;
                NEXT(1);
            }
            CASE(WITHFAIL) { /* the error is parked on this C stack while leave() runs (a task may pause in it) */
                ParkedError pk;
                error_park(I, &pk);
                Value arg = ERR_IS_SIGNAL(pk.kind) ? V_VOID : pk.error, r;
                POS();
                bool lok = call_value(I, R[A], 1, &arg, NULL, &r);
                if (!lok && error_new_wins(I, &pk)) error_drop(I, &pk); /* a real error beats the close/exit signal */
                else error_unpark(I, &pk);                              /* the pending error wins over leave()'s */
                goto error;
            }
            CASE(WAITFOR) {
                Value r;
                POS();
                if (!zoom_wait(I, RK(ip[1]), &r)) goto error;
                R[A] = r;
                NEXT(2);
            }
#ifdef NYA_VM_SWITCH
        default: goto error;
        }
    }
#else
        }
    }
#endif

pushed: /* vm_enter pushed a callee: the caller waits at this instruction */
    I->vm_frames[cur].ip = ip;
    I->vm_frames[cur].live = live;
    cur = I->vm_nframes - 1;
    LOAD_FRAME();
    ip = ins0;
    live = 0;
#ifdef NYA_VM_SWITCH
    goto resume;
#else
    DISPATCH();
#endif

/* Frame generator pg is RUNNING (gen_resume_begin): its frame goes on top and runs in this loop, so
 * generators resuming generators never recurse in C. The resumer waits at its FORNEXT, CFORNEXT or
 * CALL of next until the generator drops (DROP delivers the value) or ends (gend). */
gpush:
    I->vm_frames[cur].ip = ip;
    I->vm_frames[cur].live = live;
    cur = gen_frame_push(I, pg);
    LOAD_FRAME();
    live = I->vm_frames[cur].live;
    ip = I->vm_frames[cur].ip ? I->vm_frames[cur].ip + code_op_words[OP_DROP] : ins0;
#ifdef NYA_VM_SWITCH
    goto resume;
#else
    DISPATCH();
#endif

/* Generator frame cur (pushed by gpush) ended: gok = it finished, else an error is pending. As
 * gen_next's caller sees it: a loop is over (its iterator only unroots, as for a finished iter_next),
 * next() gives its default or raises StopIteration as b_next does. */
gend:
    {
        ObjGenerator *g = I->vm_frames[cur].gen;
        gok = gen_frame_pop(I, g, cur, false, gok);
        Value none;
        (void)gen_resume_end(I, g, gok ? 0 : -1, &none);
        cur--;
        LOAD_FRAME();
        ip = I->vm_frames[cur].ip;
        live = I->vm_frames[cur].live;
        ins = *ip;
    }
    if (I->vm_frames[cur].close_pk) goto gclosed;
    if (gok && NODE) POS();
    if ((ins & 0xff) != OP_CALL) {
        live = (int)ip[1];
        iter_end(I, &SL[ip[1]].u.it, false);
        if (!gok) goto error;
        ip = TARGET(ip[2]);
#ifdef NYA_VM_SWITCH
        goto resume;
#else
        DISPATCH();
#endif
    }
    if (!gok) goto error;
gnone: /* next(g[, default]) of a generator that has no more items */
    if (ip[2] == 2) {
        R[A] = R[ip[1] + 2];
        ip += 3;
#ifdef NYA_VM_SWITCH
        goto resume;
#else
        DISPATCH();
#endif
    }
    (void)nya_raise(I, ERR_STOP_ITERATION, "The iterator has no more items.");
    goto error;

/* An error unwinding frame cur reached slot live - 1, whose loop owns paused frame generator pg:
 * iter_end's close (gen_close) runs in this loop. The pending error is parked meanwhile (malloc'd:
 * its address must not move), the generator resumes at its DROP with the close signal, and when its
 * frame ends (gend) gclosed settles the two errors as iter_end does and the unwinding goes on. */
gclose:
    {
        ParkedError *pk = malloc(sizeof *pk);
        if (!pk) buf_oom();
        error_park(I, pk);
        I->vm_frames[cur].ip = ip;
        I->vm_frames[cur].live = live;
        I->vm_frames[cur].close_pk = pk;
        pg->closing = true;
        if (gen_resume_begin(I, pg) < 0) { /* never resumed (depth): as gen_close */
            pg->closing = false;
            gok = false;
            goto gclosed;
        }
        cur = gen_frame_push(I, pg);
        LOAD_FRAME();
        live = I->vm_frames[cur].live;
        ip = I->vm_frames[cur].ip; /* its DROP: the close signal is raised there */
        nya_free_traceback(I);
        I->has_error = true;
        I->error = V_VOID;
        I->error_kind = ERR_GEN_CLOSE;
        goto error;
    }

gclosed: /* frame cur's slot live - 1 was closed (gok: the generator ended without an error) */
    {
        VMFrame *F = &I->vm_frames[cur];
        ParkedError *pk = F->close_pk;
        F->close_pk = NULL;
        ip = F->ip;
        live = F->live;
        bool ok = gok;
        if (!ok && I->has_error && I->error_kind == ERR_GEN_CLOSE) { /* the signal ran its course (gen_close) */
            nya_free_traceback(I);
            I->has_error = false;
            I->error = V_VOID;
            I->error_kind = 0;
            ok = true;
        }
        if (!ok && error_new_wins(I, pk)) { /* a real error beats a signal (iter_end) */
            error_drop(I, pk);
        } else {
            if (!ok) {
                nya_free_traceback(I);
                I->has_error = false;
            }
            error_unpark(I, pk);
        }
        free(pk);
        live--;
        (void)iter_end(I, &SL[live].u.it, false); /* closed: it only unroots now */
        goto error;
    }

returned:
    if (cur == fi) {
        *ret = rv;
        return true;
    }
    if (I->vm_frames[cur].gen) {
        gok = true;
        goto gend;
    }
    {
        bool ok = vm_leave(I, true, &rv);
        cur--;
        LOAD_FRAME();
        ip = I->vm_frames[cur].ip;
        live = I->vm_frames[cur].live;
        if (!ok) goto error; /* the `-> T` check or a deferred call failed: in the caller now */
        ins = *ip;
        R[A] = rv;
        ip += code_op_words[ins & 0xff];
    }
#ifdef NYA_VM_SWITCH
    goto resume;
#else
    DISPATCH();
#endif

error:
    for (;;) {
        const HandlerEntry *h = NULL; /* the innermost region around the instruction (or the call it waits for) */
        int at = (int)(ip - ins0);
        for (int i = 0; i < code->nhandlers && !h; i++)
            if (at >= code->handlers[i].start && at < code->handlers[i].end) h = &code->handlers[i];
        pg = slots_unwind(I, SL, &live, h ? h->depth : 0); /* open loops end early, innermost first */
        if (pg) goto gclose;
        if (h) {
            ip = ins0 + h->target;
#ifdef NYA_VM_SWITCH
            goto resume;
#else
            DISPATCH();
#endif
        }
        if (cur == fi) return false;
        if (I->vm_frames[cur].gen) {
            gok = false;
            goto gend;
        }
        Value none = V_VOID;
        (void)vm_leave(I, false, &none); /* a failed call: its defers run, its frame pops */
        cur--;
        LOAD_FRAME();
        ip = I->vm_frames[cur].ip;
        live = I->vm_frames[cur].live;
    }

#undef LOAD_FRAME
#undef A
#undef RK
#undef NODE
#undef POS
#undef TARGET
#undef CASE
#undef NEXT
#undef JUMP
#undef ARITH
#undef COMPARE
}

#ifndef NYA_VM_SWITCH
#pragma GCC diagnostic pop
#endif

/* ---- entry points ---- */

bool vm_call(Interp *I, ObjFunction *f, ObjCode *c, ObjEnv *env, Value *slots_in, Node *site, Value *out) {
    (void)site; /* run_body already pushed the CallFrame at the site */
    int fi = frame_push(I, c, f, env);
    if (c->nlocals) /* register locals: the bound arguments (and undef for the rest) */
        memcpy(I->vm_frames[fi].base, slots_in ? slots_in : env->slots, (size_t)c->nlocals * sizeof(Value));
    bool ok = vm_run(I, fi, out);
    if (ok && f->decl->as.func.ret_type && c->nlocals) /* run_body's `-> T` check reads the env */
        memcpy(env->slots, I->vm_frames[fi].base, (size_t)c->nlocals * sizeof(Value));
    frame_pop(I);
    return ok;
}

ExecStatus vm_run_module(Interp *I, Node *prog, Value *ret) {
    ObjCode *c = compile_module(I, prog);
    if (!c) { /* the stack ran out while compiling (an adopt deep in a recursion) */
        recursion_error(I);
        return EXEC_ERROR;
    }
    ROOT(I, V_OBJ(c));
    int fi = frame_push(I, c, NULL, I->env);
    bool ok = vm_run(I, fi, ret);
    frame_pop(I);
    UNROOT(I, 1);
    return ok ? EXEC_OK : EXEC_ERROR;
}
