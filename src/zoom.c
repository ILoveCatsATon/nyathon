/* Zoom calls, the zoomies loop, tasks and waiters.
 *
 * Tasks are stackful, like generators (coroutine.c): each one runs a zoom call on its own C stack. The
 * loop (zoomies.run) runs on the caller's stack and resumes one task at a time. Like gen_next, the
 * resumer does the bookkeeping around a switch: it hands the task's frames and defers back, swaps the
 * CoroCtx (coro_ctx_save / coro_ctx_load) and sets running_gen to NULL; after the switch it undoes
 * all of it (frames and defers of a paused task go back into the task). The task side only runs code
 * and, in zoom_wait on a waiter, parks itself and yields.
 *
 * A paused task's C stack may hold malloc'd memory, so a task is never freed while paused: the
 * loop owns every unfinished task, and `run` never returns before all of them were woken with a cancel
 * signal and unwound. */
#include "zoom.h"

#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "buf.h"
#include "call.h"
#include "common.h"
#include "coroutine.h"
#include "errors.h"
#include "fuzz_sandbox.h"
#include "gc.h"
#include "handle.h"
#include "methods.h"
#include "modules.h"
#include "object.h"
#include "platform.h"
#include "vm.h"

void (*zoom_test_hook)(Interp *I, ZoomEvent ev, const ZoomTask *t);

/* ---- zoom call objects ---- */

bool zoom_call_new(Interp *I, ObjFunction *fn, ObjEnv *env, Value *out) {
    ObjZoom *z = (ObjZoom *)gc_alloc_obj(I, sizeof(ObjZoom), OBJ_ZOOM);
    z->fn = fn;
    z->env = env;
    z->state = ZOOM_NEW;
    *out = V_OBJ(z);
    return true;
}

void zoom_mark(Interp *I, ObjZoom *z) {
    gc_mark_obj(I, (Obj *)z->fn);
    gc_mark_obj(I, (Obj *)z->env);
}

static const char *zoom_name(const ObjZoom *z) { return z->fn->decl->as.func.name; }

/* ---- tasks and the loop ---- */

/* NEW = never ran (queued), READY = woken and queued, RUNNING = on the CPU, PAUSED = waiting (in the
 * sleep list or for another task), DONE. */
typedef enum { TASK_NEW, TASK_READY, TASK_RUNNING, TASK_PAUSED, TASK_DONE } TaskState;

/* What wakes a task that waits for several tasks: ONE = any target finishing; ALL_OR_FAIL = a gather: the
 * first failed target, or all of them; ALL = every target (a gather or timeout draining cancelled tasks). */
typedef enum { WAIT_ONE, WAIT_ALL_OR_FAIL, WAIT_ALL } WaitMode;

/* How a task ended. A task handle keeps a copy after the loop (and its ZoomTask records) is gone. */
typedef struct TaskOutcome {
    bool ok;                        /* the body brought a value (result) */
    Value result;
    bool has_err;                   /* the body failed: err is the error, detached (not on any registry) */
    ParkedError err;
} TaskOutcome;

struct ZoomTask {
    TaskState state;
    ObjZoom *zoom;                  /* the call it runs (GC-marked) */
    Node *site;                     /* where it was started: the call frame's call site */
    PlatCoro *coro;                 /* created on the first run, freed when it finishes */
    CoroCtx own, caller;            /* own: saved while not running; caller: the loop's state while running */
    ObjGenerator *saved_gen;        /* the loop's running_gen while this task runs (NULL inside the task) */
    CallFrame *frames;              /* its call frames while paused (plain malloc) */
    int nframes, frames_cap;
    DeferEntry *defers;             /* its pending defers while paused; `frame` is relative to frame_base */
    int ndefers, defers_cap;
    int frame_base, defer_base;     /* where its frames/defers start on the shared lists while it runs */
    VMStack vm;                     /* paused: its own VM frame and register stacks; running: the loop's (vm_stack_swap) */
    int cancel_kind;                /* 0, ERR_CANCEL, ERR_INTERRUPT or ERR_EXIT; sticky once set */
    int cancel_code;                /* the exit code for ERR_EXIT */
    TaskOutcome oc;                 /* DONE: how it ended */
    ObjHandle *handle;              /* its task handle, weak (the handle's free clears it); NULL = none */
    ZoomTask **wait_set;            /* PAUSED waiting for these tasks (this task is in each one's waiters list) */
    int nwait, wait_cap;
    int wait_mode;                  /* WaitMode: when a finishing target wakes this task */
    bool wait_soft;                 /* the wait ends by itself (a deadline, or targets that are being cancelled): not part of cycles */
    int wait_pending;               /* targets not finished yet (gather) */
    ZoomTask *wait_failed;          /* the first target that failed while this task gathered */
    unsigned long stamp;            /* scratch mark of the cycle search / duplicate check */
    double deadline;                /* PAUSED in the sleep list */
    unsigned long seq;
    bool in_sleep;
    ZoomTask *next;                 /* ready queue / sleep list link */
    ZoomTask **waiters;             /* tasks waiting for this one (woken when it finishes) */
    int nwaiters, waiters_cap;
};

/* What a task handle (the object `zoomies.spawn` gives) holds. */
struct TaskHandle {
    ZoomTask *t;     /* the live record; NULL once its loop is over (the records go with the loop) */
    char *name;      /* the zoom function's name (copied: the record may be gone) */
    TaskOutcome oc;  /* the outcome, copied by loop_free; used when t == NULL */
};
typedef struct TaskHandle TaskHandle;
typedef struct ZoomLoop ZoomLoop;
struct ZoomLoop {
    ZoomTask **tasks;              /* every task of this run, in start order */
    int ntasks, tasks_cap;
    int nlive;                      /* tasks not DONE */
    ZoomTask *ready_head, *ready_tail;
    ZoomTask *sleep_head;           /* sorted by (deadline, seq) */
    unsigned long seq;
    unsigned long epoch;            /* for ZoomTask.stamp */
    ZoomTask *current;              /* the task on the CPU, NULL at loop level */
    ZoomTask *main;
    bool draining;                  /* main finished: everything else is being cancelled */
    int stop_kind, stop_code;       /* the strongest signal given to every task so far; new tasks start with it */
    int late_kind, late_code;       /* a signal that came after main was DONE: it leaves run */
};

static Interp *g_task_interp; /* the interpreter being resumed (single thread, like g_resume_interp) */

static int signal_rank(int kind) {
    return kind == ERR_EXIT ? 3 : kind == ERR_INTERRUPT ? 2 : kind == ERR_CANCEL ? 1 : 0;
}

/* Raises the signal `kind` (void error, no traceback; ERR_EXIT carries its code). Always false. */
static bool raise_signal(Interp *I, int kind, int code) {
    nya_free_traceback(I);
    I->err_hint[0] = '\0';
    I->has_error = true;
    I->error = kind == ERR_EXIT ? V_INT(code) : V_VOID;
    I->error_kind = kind;
    if (kind == ERR_EXIT) I->exit_code = code;
    return false;
}

/* Moves the pending error out of the interpreter into *p (not on the parked registry, no root slot:
 * the loop marks it while the task is alive). */
static void err_detach(Interp *I, ParkedError *p) {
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
    p->next = NULL;
    I->err_tb = NULL;
    I->err_ntb = 0;
    I->has_error = false;
    I->error = V_VOID;
}

/* Makes *p the pending error again (what `run` does for the main task's failure). */
static void err_restore(Interp *I, ParkedError *p) {
    nya_free_traceback(I);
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
    p->tb = NULL;
    p->ntb = 0;
    I->has_error = true;
    if (p->kind == ERR_EXIT) I->exit_code = (int)p->error.as.i;
}

static void ready_push(ZoomLoop *L, ZoomTask *t) {
    t->next = NULL;
    if (L->ready_tail) L->ready_tail->next = t;
    else L->ready_head = t;
    L->ready_tail = t;
}

static ZoomTask *ready_pop(ZoomLoop *L) {
    ZoomTask *t = L->ready_head;
    if (!t) return NULL;
    L->ready_head = t->next;
    if (!L->ready_head) L->ready_tail = NULL;
    t->next = NULL;
    return t;
}

static void waiter_unlink(ZoomTask *t);

/* Sleep list: ordered by deadline, ties in the order they started sleeping. */
static void sleep_insert(ZoomLoop *L, ZoomTask *t) {
    t->seq = ++L->seq;
    t->in_sleep = true;
    ZoomTask **at = &L->sleep_head;
    while (*at && (*at)->deadline <= t->deadline) at = &(*at)->next;
    t->next = *at;
    *at = t;
}

static void sleep_remove(ZoomLoop *L, ZoomTask *t) {
    for (ZoomTask **at = &L->sleep_head; *at; at = &(*at)->next)
        if (*at == t) {
            *at = t->next;
            t->next = NULL;
            t->in_sleep = false;
            return;
        }
}

static void wake_expired(ZoomLoop *L, double now) {
    while (L->sleep_head && L->sleep_head->deadline <= now) {
        ZoomTask *t = L->sleep_head;
        L->sleep_head = t->next;
        t->next = NULL;
        t->in_sleep = false;
        if (t->nwait) waiter_unlink(t); /* a timeout: it stops waiting for its target */
        t->state = TASK_READY;
        ready_push(L, t);
    }
}

static ZoomTask *task_new(Interp *I, ZoomLoop *L, ObjZoom *z, Node *site) {
    ZoomTask *t = calloc(1, sizeof *t);
    if (!t) buf_oom();
    t->state = TASK_NEW;
    t->zoom = z;
    t->site = site;
    t->oc.result = V_VOID;
    ObjFunction *fn = z->fn;
    t->own.env = z->env;
    t->own.handling = V_VOID;
    t->vm.first_cap = 2048; /* a small first chunk of registers: most tasks are shallow */
    t->own.cur_file = fn->file;
    t->own.cur_src = fn->src;
    t->own.cur_src_len = fn->src_len;
    t->own.cur_node = site;
    t->own.module = fn->module;
    if (L->ntasks == L->tasks_cap) {
        int cap = L->tasks_cap ? L->tasks_cap * 2 : 8;
        ZoomTask **nt = realloc(L->tasks, size_mul((size_t)cap, sizeof *nt));
        if (!nt) buf_oom();
        L->tasks = nt;
        L->tasks_cap = cap;
    }
    L->tasks[L->ntasks++] = t;
    L->nlive++;
    if (L->stop_kind) { /* born while the loop is stopping: it never runs */
        t->cancel_kind = L->stop_kind;
        t->cancel_code = L->stop_code;
    }
    ready_push(L, t);
    return t;
}

/* t stops waiting for every task it waits for (it was woken or cancelled). */
static void waiter_unlink(ZoomTask *t) {
    for (int k = 0; k < t->nwait; k++) {
        ZoomTask *w = t->wait_set[k];
        for (int i = 0; i < w->nwaiters; i++)
            if (w->waiters[i] == t) {
                memmove(&w->waiters[i], &w->waiters[i + 1], (size_t)(w->nwaiters - i - 1) * sizeof w->waiters[0]);
                w->nwaiters--;
                break;
            }
    }
    t->nwait = 0;
}

/* `w` starts waiting for `target` as well (w's wait_set was empty or holds other, distinct targets). */
static void waiter_add(ZoomTask *target, ZoomTask *w) {
    if (target->nwaiters == target->waiters_cap) {
        int cap = target->waiters_cap ? target->waiters_cap * 2 : 4;
        ZoomTask **nw = realloc(target->waiters, size_mul((size_t)cap, sizeof *nw));
        if (!nw) buf_oom();
        target->waiters = nw;
        target->waiters_cap = cap;
    }
    target->waiters[target->nwaiters++] = w;
    if (w->nwait == w->wait_cap) {
        int cap = w->wait_cap ? w->wait_cap * 2 : 4;
        ZoomTask **ns = realloc(w->wait_set, size_mul((size_t)cap, sizeof *ns));
        if (!ns) buf_oom();
        w->wait_set = ns;
        w->wait_cap = cap;
    }
    w->wait_set[w->nwait++] = target;
}

/* Asks task t to stop with `kind` (delivered when it next wakes from a waiter). A stronger kind
 * replaces a weaker one; a paused task is woken so it can see it. */
static void task_cancel(ZoomLoop *L, ZoomTask *t, int kind, int code) {
    if (t->state == TASK_DONE) return;
    if (signal_rank(kind) > signal_rank(t->cancel_kind)) {
        t->cancel_kind = kind;
        t->cancel_code = code;
    }
    if (t->state == TASK_PAUSED) {
        if (t->in_sleep) sleep_remove(L, t);
        waiter_unlink(t);
        t->state = TASK_READY;
        ready_push(L, t);
    }
}

/* Every task gets the signal once per strength: a task created or started after this pass copies stop_kind (task_new),
 * so a signal that is not stronger than stop_kind adds nothing and must not rescan (each cancelled task finishing
 * with the signal calls here again: a rescan each time made cancelling N tasks quadratic). */
static void loop_cancel_all(ZoomLoop *L, int kind, int code) {
    if (signal_rank(kind) <= signal_rank(L->stop_kind)) return;
    L->stop_kind = kind;
    L->stop_code = code;
    for (int i = 0; i < L->ntasks; i++) task_cancel(L, L->tasks[i], kind, code);
}

/* Ctrl+C or os.exit: every task is cancelled with the signal. One that comes after main finished
 * is remembered: it leaves run, whatever main brought. */
static void loop_signal(ZoomLoop *L, int kind, int code) {
    if (L->main->state == TASK_DONE && signal_rank(kind) > signal_rank(L->late_kind)) {
        L->late_kind = kind;
        L->late_code = code;
    }
    loop_cancel_all(L, kind, code);
}

/* ---- handing frames and defers over ---- */

/* The task pauses: its frames [frame_base, nframes) and its defers [defer_base, ndefers) leave the
 * shared lists (defer frame indexes stored relative to frame_base). */
static void frames_stash(Interp *I, ZoomTask *t) {
    int nf = I->nframes - t->frame_base;
    int nd = I->ndefers - t->defer_base;
    NYA_ASSERT(nf >= 0 && nd >= 0);
    if (nf > t->frames_cap) {
        CallFrame *nfr = realloc(t->frames, size_mul((size_t)nf, sizeof(CallFrame)));
        if (!nfr) buf_oom();
        t->frames = nfr;
        t->frames_cap = nf;
    }
    if (nf > 0) memcpy(t->frames, I->frames + t->frame_base, (size_t)nf * sizeof(CallFrame));
    t->nframes = nf;
    if (nd > t->defers_cap) {
        DeferEntry *nde = realloc(t->defers, size_mul((size_t)nd, sizeof(DeferEntry)));
        if (!nde) buf_oom();
        t->defers = nde;
        t->defers_cap = nd;
    }
    for (int i = 0; i < nd; i++) {
        t->defers[i] = I->defers[t->defer_base + i];
        t->defers[i].frame -= t->frame_base;
    }
    t->ndefers = nd;
    I->nframes = t->frame_base;
    I->ndefers = t->defer_base;
}

/* The task resumes: its frames and defers go back on top of the loop's (rebased to the current top). */
static void frames_restore(Interp *I, ZoomTask *t) {
    t->frame_base = I->nframes;
    t->defer_base = I->ndefers;
    if (I->nframes + t->nframes > I->frames_cap) {
        int cap = I->frames_cap ? I->frames_cap : 64;
        while (cap < I->nframes + t->nframes) cap *= 2;
        CallFrame *nf = realloc(I->frames, size_mul((size_t)cap, sizeof(CallFrame)));
        if (!nf) buf_oom();
        I->frames = nf;
        I->frames_cap = cap;
    }
    if (t->nframes > 0) memcpy(I->frames + I->nframes, t->frames, (size_t)t->nframes * sizeof(CallFrame));
    I->nframes += t->nframes;
    if (I->ndefers + t->ndefers > I->defers_cap) {
        int cap = I->defers_cap ? I->defers_cap : 8;
        while (cap < I->ndefers + t->ndefers) cap *= 2;
        DeferEntry *nd = realloc(I->defers, size_mul((size_t)cap, sizeof(DeferEntry)));
        if (!nd) buf_oom();
        I->defers = nd;
        I->defers_cap = cap;
    }
    for (int i = 0; i < t->ndefers; i++) {
        I->defers[I->ndefers + i] = t->defers[i];
        I->defers[I->ndefers + i].frame += t->frame_base;
    }
    I->ndefers += t->ndefers;
    t->nframes = 0;
    t->ndefers = 0;
}

/* ---- running a task ---- */

/* The body of a task, on its own stack. */
static void task_entry(void *arg) {
    ZoomTask *t = arg;
    Interp *I = g_task_interp;
    bool guarded = plat_coro_stack_guard(t->coro, &I->stack_base, &I->stack_limit);
    NYA_ASSERT(guarded);
    (void)guarded;
    t->oc.ok = false;
    if (I->nframes >= I->max_depth || stack_low(I)) recursion_error(I);
    else t->oc.ok = call_function_body(I, t->zoom->fn, t->zoom->env, t->site, &t->oc.result);
    if (!t->oc.ok) t->oc.result = V_VOID;
}

/* The main task of a run gets a big stack, spawned tasks a small one like generators. */
#define MAIN_TASK_RESERVE ((size_t)16 * 1024 * 1024)

static size_t task_reserve(const ZoomLoop *L, const ZoomTask *t) {
    return t == L->main ? MAIN_TASK_RESERVE : PLAT_CORO_RESERVE;
}

/* On the VM a spawned task gets the main task's big C stack: a generator chain that a builtin drives
 * (`sum(walk(n - 1))`) recurses in C on the VM, where the tree-walker gives every generator a stack of
 * its own, so only a big stack lets it go as deep inside a task (the 3000-call limit) as on the tree.
 * The stack is address space, committed on demand. A frame the loop pushes is charged that much more
 * (vm_call_scale), so plain recursion still stops where the small stack would have stopped it. */
static bool task_stack_new(Interp *I, ZoomTask *t) {
    size_t reserve = task_reserve(I->loop, t);
    t->vm.call_scale = 1;
    if (I->use_vm && reserve < MAIN_TASK_RESERVE) {
        t->vm.call_scale = MAIN_TASK_RESERVE / reserve;
        reserve = MAIN_TASK_RESERVE;
    }
#ifdef NYA_FUZZ
    /* The coroutine stack is the expensive part of a task (address space the sanitizers track: ~1 ms for a 16 MB VM
     * stack). Charge 250 steps per MB reserved, and once the budget is spent reserve nothing: the program is
     * ending anyway, and thousands of queued tasks would each pay for a stack before reaching a safe point. */
    if (I->fuzz_over) return false;
    fuzz_charge(I, (int64_t)(reserve * 250 / ((size_t)1024 * 1024)));
#endif
    /* ASan frames are bigger: a VM task needs twice the room for the same 3000-call depth. */
    if (NYA_ASAN && I->use_vm) reserve *= 2;
    t->coro = plat_coro_new(task_entry, t, reserve);
    if (!t->coro) { /* out of stacks: free the abandoned generator stacks once and retry */
        gc_collect(I);
        t->coro = plat_coro_new(task_entry, t, reserve);
    }
    return t->coro != NULL;
}

static void task_wake_waiters(ZoomLoop *L, ZoomTask *t) {
    ZoomTask **ws = t->waiters; /* detached: waking a waiter edits the lists of its other targets */
    int n = t->nwaiters;
    t->waiters = NULL;
    t->nwaiters = t->waiters_cap = 0;
    for (int i = 0; i < n; i++) {
        ZoomTask *w = ws[i];
        bool wake;
        if (w->wait_mode == WAIT_ONE) {
            wake = true;
        } else if (w->wait_mode == WAIT_ALL_OR_FAIL) {
            w->wait_pending--;
            if (!t->oc.ok && !w->wait_failed) {
                w->wait_failed = t;
                wake = true;
            } else {
                wake = w->wait_pending == 0;
            }
        } else {
            wake = --w->wait_pending == 0;
        }
        if (!wake || w->state != TASK_PAUSED) continue;
        waiter_unlink(w);
        if (w->in_sleep) sleep_remove(L, w); /* a timeout whose target finished in time */
        w->state = TASK_READY;
        ready_push(L, w);
    }
    free(ws);
}

/* The task is over (finished, failed, or cancelled before it ever ran): release its stack and
 * contexts, tell whoever waits for it. The outcome (body_ok, result or err) is set. */
static void task_finalize(Interp *I, ZoomLoop *L, ZoomTask *t) {
    for (ParkedError *p = t->own.parked; p;) { /* a task that ended normally has none */
        ParkedError *next = p->next;
        nya_free_tb(p->tb, p->ntb);
        I->parked_live--;
        p = next;
    }
    free(t->own.roots);
    t->own = (CoroCtx){0};
    t->caller = (CoroCtx){0};
    vm_stack_free(&t->vm);
    free(t->frames);
    t->frames = NULL;
    t->nframes = t->frames_cap = 0;
    free(t->defers);
    t->defers = NULL;
    t->ndefers = t->defers_cap = 0;
    if (t->coro) {
        plat_coro_free(t->coro);
        t->coro = NULL;
    }
    t->state = TASK_DONE;
    t->zoom->state = ZOOM_DONE;
    L->nlive--;
    task_wake_waiters(L, t);
}

/* A signal (os.exit, Ctrl+C) that ended a task goes to every other task. */
static void task_outcome_signal(ZoomLoop *L, ZoomTask *t) {
    if (!t->oc.has_err) return;
    int k = t->oc.err.kind;
    if (k == ERR_EXIT || k == ERR_INTERRUPT)
        loop_signal(L, k, k == ERR_EXIT ? (int)t->oc.err.error.as.i : 0);
}

/* The task's C function returned: its outcome is in t (value) or pending in I (error). */
static void task_finish(Interp *I, ZoomLoop *L, ZoomTask *t) {
    NYA_ASSERT(I->nframes == t->frame_base && I->ndefers == t->defer_base);
    if (!t->oc.ok) {
        NYA_ASSERT(I->has_error);
        err_detach(I, &t->oc.err);
        t->oc.has_err = true;
    }
    task_finalize(I, L, t);
    if (zoom_test_hook) zoom_test_hook(I, ZOOM_EV_FINISHED, t);
    task_outcome_signal(L, t);
}

/* Resumes the task `t` (just taken off the ready queue) until it pauses or finishes. */
static void task_resume(Interp *I, ZoomLoop *L, ZoomTask *t) {
    if (t->state == TASK_NEW) {
        if (t->cancel_kind) { /* cancelled before it ever ran: the body never runs */
            raise_signal(I, t->cancel_kind, t->cancel_code);
            t->oc.ok = false;
            t->frame_base = I->nframes;
            t->defer_base = I->ndefers;
            task_finish(I, L, t);
            return;
        }
        if (!task_stack_new(I, t)) {
#ifdef NYA_FUZZ
            if (I->fuzz_over) /* a spent budget ends the run like fuzz_step: uncatchable; loop_signal then cancels the other tasks before they reserve a stack */
                raise_signal(I, ERR_INTERRUPT, 0);
            else
#endif
            {
                I->cur_node = t->site;
                nya_raise(I, ERR_VALUE, "Couldn't start the task '%s': too many tasks are running.",
                          zoom_name(t->zoom));
            }
            t->oc.ok = false;
            t->frame_base = I->nframes;
            t->defer_base = I->ndefers;
            task_finish(I, L, t);
            return;
        }
    }
    if (zoom_test_hook) zoom_test_hook(I, ZOOM_EV_RESUMING, t);
    frames_restore(I, t);
    coro_ctx_save(I, &t->caller);
    coro_ctx_load(I, &t->own);
    vm_stack_swap(I, &t->vm);
    t->saved_gen = I->running_gen;
    I->running_gen = NULL;
    t->state = TASK_RUNNING;
    L->current = t;
    g_task_interp = I;
    plat_coro_resume(t->coro);

    /* back on the loop's stack */
    bool finished = plat_coro_finished(t->coro);
    coro_ctx_save(I, &t->own);
    coro_ctx_load(I, &t->caller);
    vm_stack_swap(I, &t->vm);
    I->running_gen = t->saved_gen;
    t->saved_gen = NULL;
    L->current = NULL;
    if (finished) {
        task_finish(I, L, t);
    } else {
        NYA_ASSERT(t->state != TASK_RUNNING); /* the pauser queued it and set its state */
        frames_stash(I, t);
        if (zoom_test_hook) zoom_test_hook(I, ZOOM_EV_PAUSED, t);
    }
}

static void loop_run(Interp *I, ZoomLoop *L) {
    while (L->nlive > 0) {
        if (g_nya_interrupt) { /* Ctrl+C while the loop itself was waiting (or between turns) */
            g_nya_interrupt = 0;
            loop_signal(L, ERR_INTERRUPT, 0);
        }
        if (L->main->state == TASK_DONE && !L->draining) { /* main is over: the rest is cancelled */
            L->draining = true;
            loop_cancel_all(L, ERR_CANCEL, 0);
        }
        wake_expired(L, plat_monotonic());
        ZoomTask *t = ready_pop(L);
        if (!t) {
            /* Nothing ready and no timer would be a deadlock: wait_for refuses a wait that closes a
             * cycle of tasks, so some task is always ready or asleep. */
            NYA_ASSERT(L->sleep_head);
            double dt = L->sleep_head->deadline - plat_monotonic();
            if (dt > 0) plat_sleep_interruptible(dt);
            continue;
        }
        task_resume(I, L, t);
    }
}

static void loop_free(Interp *I, ZoomLoop *L) {
    for (int i = 0; i < L->ntasks; i++) {
        ZoomTask *t = L->tasks[i];
        NYA_ASSERT(t->state == TASK_DONE);
        if (t->handle) { /* the handle outlives the record: it takes the outcome (and the error's traceback) */
            TaskHandle *h = t->handle->data;
            h->t = NULL;
            h->oc = t->oc;
            t->handle = NULL;
        } else if (t->oc.has_err) {
            nya_free_tb(t->oc.err.tb, t->oc.err.ntb);
        }
        free(t->waiters);
        free(t->wait_set);
        free(t);
    }
    free(L->tasks);
    free(L);
}

void zoom_loop_mark(Interp *I) {
    ZoomLoop *L = I->loop;
    if (!L) return;
    for (int i = 0; i < L->ntasks; i++) {
        ZoomTask *t = L->tasks[i];
        gc_mark_obj(I, (Obj *)t->zoom);
        gc_mark_value(I, t->oc.result);
        if (t->oc.has_err) gc_mark_value(I, t->oc.err.error);
        vm_stack_mark(I, &t->vm); /* the task's own while paused, the loop's while it runs */
        if (t->state == TASK_DONE) continue;
        if (t->state == TASK_RUNNING) { /* its own state is live in the interpreter */
            coro_ctx_mark(I, &t->caller);
            gc_mark_obj(I, (Obj *)t->saved_gen);
        } else {
            coro_ctx_mark(I, &t->own);
        }
        for (int k = 0; k < t->ndefers; k++) {
            gc_mark_obj(I, (Obj *)t->defers[k].env);
            gc_mark_obj(I, (Obj *)t->defers[k].module);
        }
    }
}

const char *zoom_task_name(const Interp *I) {
    if (!I->loop || !I->loop->current) return NULL;
    return zoom_name(I->loop->current->zoom);
}

size_t zoom_task_reserve(const Interp *I) {
    if (!I->loop || !I->loop->current) return PLAT_CORO_RESERVE;
    return task_reserve(I->loop, I->loop->current);
}

int zoom_task_outcome(const ZoomTask *t) {
    if (t->oc.ok) return 0;
    return t->oc.has_err ? t->oc.err.kind : -1;
}

const char *zoom_task_label(const ZoomTask *t) { return zoom_name(t->zoom); }

bool zoom_task_traceback(const ZoomTask *t, const TbEntry **tb, int *n) {
    if (!t->oc.has_err || t->oc.err.kind < 0) return false;
    *tb = t->oc.err.tb;
    *n = t->oc.err.ntb;
    return true;
}

int zoom_live_tasks(const Interp *I) { return I->loop ? I->loop->nlive : 0; }

static bool already_waited(Interp *I, const ObjZoom *z) {
    return nya_raise(I, ERR_VALUE, "The zoom call '%s' was already waited for.", zoom_name(z));
}

bool zoom_run(Interp *I, Value zv, Value *out) {
    if (!IS_ZOOM(zv))
        return nya_raise(I, ERR_TYPE, "zoomies.run() needs a zoom call like main(), got %s.",
                         value_type_name(zv));
    if (I->loop)
        return nya_raise(I, ERR_VALUE,
                         "zoomies.run() can't start a loop while another one is running; use wait_for instead.");
    ObjZoom *z = AS_ZOOM(zv);
    if (z->state != ZOOM_NEW) return already_waited(I, z);
    ROOT(I, zv);
    ZoomLoop *L = calloc(1, sizeof *L);
    if (!L) buf_oom();
    I->loop = L;
    z->state = ZOOM_STARTED;
    L->main = task_new(I, L, z, I->cur_node);
    loop_run(I, L);
    ZoomTask *m = L->main;
    bool ok = m->oc.ok;
    Value result = m->oc.result;
    int late = L->late_kind, late_code = L->late_code;
    if (!ok && !late) err_restore(I, &m->oc.err);
    I->loop = NULL;
    loop_free(I, L);
    UNROOT(I, 1);
    if (late) return raise_signal(I, late, late_code); /* a signal after main finished wins */
    if (ok) *out = result;
    return ok;
}

/* ---- task handles ---- */

static const HandleType TASK_TYPE;

bool zoom_is_task(Value v) { return IS_HANDLE(v) && AS_HANDLE(v)->type == &TASK_TYPE; }
static TaskHandle *th_of(Value v) { return AS_HANDLE(v)->data; }
ZoomTask *zoom_task_of(Value v) { return zoom_is_task(v) ? th_of(v)->t : NULL; }

static bool th_done(const TaskHandle *h) { return !h->t || h->t->state == TASK_DONE; }
static const TaskOutcome *th_outcome(const TaskHandle *h) { return h->t ? &h->t->oc : &h->oc; }

static void th_free(void *d) {
    TaskHandle *h = d;
    if (h->t) h->t->handle = NULL;
    else if (h->oc.has_err) nya_free_tb(h->oc.err.tb, h->oc.err.ntb);
    free(h->name);
    free(h);
}

static void th_mark(Interp *I, void *d) {
    const TaskHandle *h = d;
    gc_mark_value(I, h->oc.result);
    if (h->oc.has_err) gc_mark_value(I, h->oc.err.error);
}

static bool th_repr(Interp *I, Value self, Buf *out) {
    buf_appendf(out, "<task %s>", th_of(self)->name);
    return true;
}

static int th_get(Interp *I, Value self, ObjStr *name, Value *out) {
    if (name->len == 4 && memcmp(name->chars, "name", 4) == 0) {
        const char *n = th_of(self)->name;
        *out = V_OBJ(str_new(I, n, strlen(n)));
        return 1;
    }
    return 0;
}

static const char *const TASK_ATTRS[] = {"name", NULL};

static const HandleType TASK_TYPE = {
    "task", "zoomies.spawn()", NULL, th_free, th_mark, th_get, NULL, th_repr, TASK_ATTRS,
};

static TbEntry *tb_copy(const TbEntry *tb, int n) {
    if (n <= 0) return NULL;
    TbEntry *c = malloc(size_mul((size_t)n, sizeof *c));
    if (!c) buf_oom();
    for (int i = 0; i < n; i++) {
        c[i] = tb[i];
        if (i > 0) { /* entry 0 is the static "<main>"; the others own their name */
            size_t len = strlen(tb[i].name) + 1;
            char *nm = malloc(len);
            if (!nm) buf_oom();
            memcpy(nm, tb[i].name, len);
            c[i].name = nm;
        }
    }
    return c;
}

/* Raises the error `p` again (a copy of its traceback, same error value, same place). */
static bool error_reraise(Interp *I, const ParkedError *p) {
    nya_free_traceback(I);
    I->error = p->error;
    I->error_kind = p->kind;
    I->err_file = p->file;
    I->err_line = p->line;
    I->err_col = p->col;
    I->err_span = p->span;
    I->err_src = p->src;
    I->err_src_len = p->src_len;
    memcpy(I->err_hint, p->hint, sizeof I->err_hint);
    I->err_tb = tb_copy(p->tb, p->ntb);
    I->err_ntb = p->ntb;
    I->has_error = true;
    return false;
}

/* A finished task's outcome as seen by a waiter or `t.result()`: its value, its error again, or
 * CancelledError for a task that ended cancelled. Ctrl+C and os.exit stay signals. */
static bool outcome_deliver(Interp *I, const TaskOutcome *o, const char *name, Value *out) {
    if (o->ok) {
        *out = o->result;
        return true;
    }
    NYA_ASSERT(o->has_err);
    int k = o->err.kind;
    if (k == ERR_CANCEL) return nya_raise(I, ERR_CANCELLED, "The task '%s' was cancelled.", name);
    if (k == ERR_EXIT || k == ERR_INTERRUPT)
        return raise_signal(I, k, k == ERR_EXIT ? (int)o->err.error.as.i : 0);
    return error_reraise(I, &o->err);
}

static bool task_outcome_deliver(Interp *I, const TaskHandle *h, Value *out) {
    return outcome_deliver(I, th_outcome(h), h->name, out);
}

bool zoom_cancel_task(Interp *I, ZoomTask *t, int kind) {
    NYA_ASSERT(kind == ERR_CANCEL); /* the cancel code (exit code) is not carried: only the plain cancel is asked for from outside */
    if (!t || !I->loop || t->state == TASK_DONE) return false;
    task_cancel(I->loop, t, kind, 0);
    return true;
}

bool zoom_spawn(Interp *I, Value zv, Value *out) {
    if (!IS_ZOOM(zv))
        return nya_raise(I, ERR_TYPE, "zoomies.spawn() needs a zoom call like main(), got %s.",
                         value_type_name(zv));
    ZoomLoop *L = I->loop;
    if (!L)
        return nya_raise(I, ERR_VALUE,
                         "zoomies.spawn() needs a running loop; start one with zoomies.run(main()).");
    ObjZoom *z = AS_ZOOM(zv);
    if (z->state != ZOOM_NEW) return already_waited(I, z);
    ObjClan *c = native_clan_get(I, "zoomies.task");
    NYA_ASSERT(c);
    ROOT(I, zv);
    TaskHandle *h = calloc(1, sizeof *h);
    if (!h) buf_oom();
    size_t len = strlen(zoom_name(z)) + 1;
    h->name = malloc(len);
    if (!h->name) buf_oom();
    memcpy(h->name, zoom_name(z), len);
    h->oc.result = V_VOID;
    z->state = ZOOM_STARTED;
    ZoomTask *t = task_new(I, L, z, I->cur_node);
    h->t = t;
    Value hv;
    handle_new(I, c, h, &hv); /* the loop already marks the task's zoom call */
    t->handle = AS_HANDLE(hv);
    UNROOT(I, 1);
    *out = hv;
    return true;
}

/* ---- waiters ---- */

typedef enum { WAITER_SLEEP, WAITER_GATHER, WAITER_TIMEOUT } WaiterKind;

typedef struct Waiter {
    WaiterKind kind;
    bool waited;
    double seconds;     /* sleep: how long; timeout: the limit */
    Value *items;       /* gather: the zoom calls and tasks; timeout: the one zoom call or task */
    int nitems;
    char *seconds_text; /* timeout: the limit as the user wrote it (for the TimeoutError text) */
} Waiter;

static const HandleType WAITER_TYPE;

static bool is_waiter(Value v) { return IS_HANDLE(v) && AS_HANDLE(v)->type == &WAITER_TYPE; }

static bool waiter_repr(Interp *I, Value self, Buf *out) {
    const Waiter *w = AS_HANDLE(self)->data;
    buf_appendf(out, "<waiter %s>", w->kind == WAITER_SLEEP ? "sleep" : w->kind == WAITER_GATHER ? "gather" : "timeout");
    return true;
}

static void waiter_free(void *d) {
    Waiter *w = d;
    free(w->items);
    free(w->seconds_text);
    free(w);
}

static void waiter_mark(Interp *I, void *d) {
    const Waiter *w = d;
    for (int i = 0; i < w->nitems; i++) gc_mark_value(I, w->items[i]);
}

static const HandleType WAITER_TYPE = {
    "waiter", "zoomies.sleep(), zoomies.gather() or zoomies.timeout()", NULL, waiter_free, waiter_mark, NULL, NULL,
    waiter_repr, NULL,
};

/* Receiver check, first thing in every task method. */
#define TASK_SELF(fname)                                                      \
    TaskHandle *h;                                                            \
    do {                                                                      \
        void *d_;                                                             \
        if (!handle_self(I, self, &TASK_TYPE, fname, &d_)) return false;      \
        h = d_;                                                               \
    } while (0)

#define TASK_FN(name) \
    static bool name(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out)

TASK_FN(task_m_done) {
    TASK_SELF("task.done");
    BIND0("task.done");
    *out = V_BOOL(th_done(h));
    return true;
}

TASK_FN(task_m_cancel) {
    TASK_SELF("task.cancel");
    BIND0("task.cancel");
    bool asked = !th_done(h);
    if (asked) zoom_cancel_task(I, h->t, ERR_CANCEL);
    *out = V_BOOL(asked);
    return true;
}

TASK_FN(task_m_result) {
    TASK_SELF("task.result");
    BIND0("task.result");
    if (!th_done(h)) return nya_raise(I, ERR_VALUE, "The task '%s' isn't finished yet.", h->name);
    return task_outcome_deliver(I, h, out);
}

bool zoom_types_init(Interp *I) {
    ObjClan *c = handle_clan_new(I, &WAITER_TYPE);
    if (!native_clan_set(I, "zoomies.waiter", c)) return false;
    ObjClan *tc = handle_clan_new(I, &TASK_TYPE);
    if (!native_clan_set(I, "zoomies.task", tc)) return false;
    handle_method_add(I, tc, "done", task_m_done);
    handle_method_add(I, tc, "cancel", task_m_cancel);
    handle_method_add(I, tc, "result", task_m_result);
    return true;
}

bool zoom_sleep_new(Interp *I, double seconds, Value *out) {
    ObjClan *c = native_clan_get(I, "zoomies.waiter");
    NYA_ASSERT(c);
    Waiter *w = calloc(1, sizeof *w);
    if (!w) buf_oom();
    w->kind = WAITER_SLEEP;
    w->waited = false;
    w->seconds = seconds;
    return handle_new(I, c, w, out);
}

/* ---- wait_for ---- */

/* The task parks itself (its state and queue were set by the caller) and switches back to the loop;
 * when it is resumed, a pending cancel is raised in it. */
static bool task_park(Interp *I, ZoomTask *t) {
    NYA_ASSERT(I->running_gen == NULL); /* only a zoom body waits, and it never runs inside a generator */
    plat_coro_yield(t->coro);
    if (t->cancel_kind) return raise_signal(I, t->cancel_kind, t->cancel_code);
    return true;
}

static bool wait_zoom_call(Interp *I, ObjZoom *z, Value *out) {
    if (z->state != ZOOM_NEW) return already_waited(I, z);
    if (I->nframes >= I->max_depth || stack_low(I)) return recursion_error(I);
    Node *site = I->cur_node;
    z->state = ZOOM_STARTED;
    bool ok = call_function_body(I, z->fn, z->env, site, out);
    z->state = ZOOM_DONE;
    return ok;
}

/* Cycle check (extended for gather and timeout). A task that wants to wait for `starts` (distinct, unfinished
 * tasks) gets a ValueError when one of them is, through any chain of waits, waiting for `cur`: that
 * wait would never end. A wait is a link of the chain unless it is soft (a timeout's deadline, or the
 * drain of tasks that are being cancelled: those always end); a gather is a link to every one of its
 * targets (it needs all of them). Gives the start that leads back to cur, or NULL. Iterative, with a
 * stamp per search: linear in the tasks visited. */
static ZoomTask *wait_cycle_from(ZoomLoop *L, ZoomTask *cur, ZoomTask *const *starts, int n) {
    unsigned long epoch = ++L->epoch;
    ZoomTask **stack = NULL;
    int cap = 0;
    ZoomTask *hit = NULL;
    for (int s = 0; s < n && !hit; s++) {
        int sp = 0;
        if (cap < 1) {
            cap = 16;
            stack = realloc(stack, size_mul((size_t)cap, sizeof *stack));
            if (!stack) buf_oom();
        }
        stack[sp++] = starts[s];
        while (sp > 0) {
            ZoomTask *x = stack[--sp];
            if (x == cur) {
                hit = starts[s];
                break;
            }
            if (x->state == TASK_DONE || x->stamp == epoch) continue;
            x->stamp = epoch;
            if (x->state != TASK_PAUSED || x->wait_soft) continue;
            if (sp + x->nwait > cap) {
                while (cap < sp + x->nwait) cap *= 2;
                ZoomTask **ns = realloc(stack, size_mul((size_t)cap, sizeof *ns));
                if (!ns) buf_oom();
                stack = ns;
            }
            for (int k = 0; k < x->nwait; k++) stack[sp++] = x->wait_set[k];
        }
    }
    free(stack);
    return hit;
}

static bool cycle_error(Interp *I, ZoomTask *cur, ZoomTask *target) {
    if (target == cur)
        return nya_raise(I, ERR_VALUE, "The task '%s' can't wait for itself.", zoom_name(cur->zoom));
    return nya_raise(I, ERR_VALUE,
                     "The task '%s' can't wait for the task '%s': that would make them wait for each other forever.",
                     zoom_name(cur->zoom), zoom_name(target->zoom));
}

/* cur (state and targets already set by the caller, wait_set filled with waiter_add) pauses until a
 * target wakes it. Gives false when a cancel signal arrived. */
static bool wait_park(Interp *I, ZoomTask *cur) {
    cur->state = TASK_PAUSED;
    Node *site = I->cur_node;
    if (!task_park(I, cur)) return false;
    I->cur_node = site;
    return true;
}

/* Waiting for a task that is (through any chain of waits) waiting for this one would never end,
 * so that wait is a ValueError at once; this is why the loop can never run out of work while tasks
 * are alive. */
static bool wait_task(Interp *I, Value hv, Value *out) {
    TaskHandle *h = th_of(hv);
    if (th_done(h)) return task_outcome_deliver(I, h, out); /* nothing to wait for: also fine while cancelling */
    ZoomLoop *L = I->loop;
    ZoomTask *cur = L ? L->current : NULL;
    if (!cur) return nya_raise(I, ERR_VALUE, "wait_for needs a running zoomies loop.");
    if (cur->cancel_kind) /* being cancelled: a wait that would pause raises the signal again at once */
        return raise_signal(I, cur->cancel_kind, cur->cancel_code);
    ZoomTask *target = h->t;
    if (target == cur || wait_cycle_from(L, cur, &target, 1)) return cycle_error(I, cur, target);
    cur->wait_mode = WAIT_ONE;
    cur->wait_soft = false;
    waiter_add(target, cur);
    if (!wait_park(I, cur)) return false;
    NYA_ASSERT(th_done(h)); /* only the target finishing wakes a waiter without a signal */
    return task_outcome_deliver(I, h, out);
}

/* ---- gather and timeout ---- */

/* One argument of a gather, resolved: the live task (NULL when it belongs to a finished loop), its
 * outcome and name. */
typedef struct GItem {
    ZoomTask *t;
    const TaskOutcome *oc;
    const char *name;
    bool owned; /* a zoom call this gather started as a task: cancelling the gather cancels it */
} GItem;

static bool gitem_done(const GItem *g) { return !g->t || g->t->state == TASK_DONE; }

/* A zoom call becomes a task owned by the loop (like spawn, but without a handle). */
static ZoomTask *start_zoom_task(Interp *I, ZoomLoop *L, ObjZoom *z) {
    z->state = ZOOM_STARTED;
    return task_new(I, L, z, I->cur_node);
}

static void gather_cancel_rest(ZoomLoop *L, const GItem *it, int n, bool owned_only) {
    for (int i = 0; i < n; i++)
        if (!gitem_done(&it[i]) && (it[i].owned || !owned_only)) task_cancel(L, it[i].t, ERR_CANCEL, 0);
}

/* Waits (cannot be refused: every target is being cancelled) until all unfinished tasks of `it` are over. */
static bool gather_drain(Interp *I, ZoomTask *cur, const GItem *it, int n) {
    unsigned long epoch = ++I->loop->epoch;
    int pending = 0;
    cur->wait_mode = WAIT_ALL;
    cur->wait_soft = true;
    for (int i = 0; i < n; i++) {
        ZoomTask *t = it[i].t;
        if (gitem_done(&it[i]) || t->stamp == epoch) continue;
        t->stamp = epoch;
        waiter_add(t, cur);
        pending++;
    }
    if (!pending) return true;
    cur->wait_pending = pending;
    return wait_park(I, cur);
}

static bool wait_gather(Interp *I, Waiter *w, ZoomTask *cur, Value *out) {
    ZoomLoop *L = I->loop;
    int n = w->nitems;
    bool would_pause = false;
    for (int i = 0; i < n; i++) {
        Value v = w->items[i];
        if (IS_ZOOM(v) || !th_done(th_of(v))) would_pause = true;
    }
    if (cur->cancel_kind && would_pause) /* being cancelled: a wait that would pause raises the signal again */
        return raise_signal(I, cur->cancel_kind, cur->cancel_code);
    GItem *it = n ? malloc(size_mul((size_t)n, sizeof *it)) : NULL;
    ZoomTask **uniq = n ? malloc(size_mul((size_t)n, sizeof *uniq)) : NULL; /* the unfinished tasks, once each */
    if (n && (!it || !uniq)) buf_oom();
    int nuniq = 0;
    unsigned long epoch = ++L->epoch;
    bool ok = true;
    /* pass 1: check every argument (a zoom call may be started once) before anything starts */
    int started = 0; /* zoom calls marked STARTED so far (undone on an error) */
    for (int i = 0; i < n && ok; i++) {
        Value v = w->items[i];
        if (IS_ZOOM(v)) {
            ObjZoom *z = AS_ZOOM(v);
            if (z->state != ZOOM_NEW) {
                ok = already_waited(I, z);
                break;
            }
            z->state = ZOOM_STARTED;
            started = i + 1;
            it[i] = (GItem){NULL, NULL, zoom_name(z), true};
        } else {
            TaskHandle *h = th_of(v);
            it[i] = (GItem){h->t, th_outcome(h), h->name, false};
            if (!th_done(h) && h->t->stamp != epoch) {
                h->t->stamp = epoch;
                uniq[nuniq++] = h->t;
            }
        }
    }
    if (ok) {
        for (int i = 0; i < nuniq && ok; i++)
            if (uniq[i] == cur) ok = cycle_error(I, cur, cur);
        if (ok && nuniq) {
            ZoomTask *hit = wait_cycle_from(L, cur, uniq, nuniq);
            if (hit) ok = cycle_error(I, cur, hit);
        }
    }
    if (!ok) {
        for (int i = 0; i < started; i++)
            if (IS_ZOOM(w->items[i]) && AS_ZOOM(w->items[i])->state == ZOOM_STARTED && !it[i].t)
                AS_ZOOM(w->items[i])->state = ZOOM_NEW;
        free(it);
        free(uniq);
        return false;
    }
    /* pass 2: start the zoom calls as tasks, in argument order */
    for (int i = 0; i < n; i++) {
        if (!IS_ZOOM(w->items[i])) continue;
        ZoomTask *t = start_zoom_task(I, L, AS_ZOOM(w->items[i]));
        it[i].t = t;
        it[i].oc = &t->oc;
        uniq[nuniq++] = t;
    }
    /* a failure that is already there (a finished task that failed): the first one in argument order */
    const GItem *failed = NULL;
    for (int i = 0; i < n && !failed; i++)
        if (gitem_done(&it[i]) && !it[i].oc->ok) failed = &it[i];
    int pending = 0;
    for (int i = 0; i < nuniq; i++)
        if (uniq[i]->state != TASK_DONE) pending++;
    if (!failed && pending > 0) {
        cur->wait_mode = WAIT_ALL_OR_FAIL;
        cur->wait_soft = false;
        cur->wait_pending = pending;
        cur->wait_failed = NULL;
        for (int i = 0; i < nuniq; i++)
            if (uniq[i]->state != TASK_DONE) waiter_add(uniq[i], cur);
        if (!wait_park(I, cur)) { /* this task is being cancelled: so are the tasks it started */
            gather_cancel_rest(L, it, n, true);
            free(it);
            free(uniq);
            return false;
        }
        if (cur->wait_failed) {
            for (int i = 0; i < n && !failed; i++)
                if (it[i].t == cur->wait_failed) failed = &it[i];
            cur->wait_failed = NULL;
        }
    }
    bool res;
    if (failed) { /* the first error wins: the others are cancelled, their cleanup finishes, then it is raised */
        gather_cancel_rest(L, it, n, false);
        if (!gather_drain(I, cur, it, n)) {
            res = false;
        } else {
            res = outcome_deliver(I, failed->oc, failed->name, out);
        }
    } else {
        ObjList *l = list_new(I, n);
        ROOT(I, V_OBJ(l));
        for (int i = 0; i < n; i++) list_push(I, l, it[i].oc->result);
        *out = V_OBJ(l);
        UNROOT(I, 1);
        res = true;
    }
    free(it);
    free(uniq);
    return res;
}

static bool wait_timeout(Interp *I, Waiter *w, ZoomTask *cur, Value *out) {
    ZoomLoop *L = I->loop;
    Value v = w->items[0];
    ZoomTask *target;
    if (IS_ZOOM(v)) {
        ObjZoom *z = AS_ZOOM(v);
        if (z->state != ZOOM_NEW) return already_waited(I, z);
        if (cur->cancel_kind) return raise_signal(I, cur->cancel_kind, cur->cancel_code);
        target = start_zoom_task(I, L, z);
    } else {
        TaskHandle *h = th_of(v);
        if (th_done(h)) return task_outcome_deliver(I, h, out);
        if (cur->cancel_kind) return raise_signal(I, cur->cancel_kind, cur->cancel_code);
        target = h->t;
        if (target == cur) return cycle_error(I, cur, cur);
    }
    /* the deadline ends this wait, so it is never part of a cycle (wait_soft) */
    cur->wait_mode = WAIT_ONE;
    cur->wait_soft = true;
    cur->deadline = plat_monotonic() + w->seconds;
    waiter_add(target, cur);
    sleep_insert(L, cur);
    if (!wait_park(I, cur)) { /* this task is being cancelled: so is the task it started */
        if (IS_ZOOM(v)) task_cancel(L, target, ERR_CANCEL, 0); /* the task it started goes with it */
        return false;
    }
    if (target->state == TASK_DONE) return outcome_deliver(I, &target->oc, zoom_name(target->zoom), out);
    /* out of time: cancel it and wait for its cleanup to finish */
    task_cancel(L, target, ERR_CANCEL, 0);
    cur->wait_mode = WAIT_ONE;
    cur->wait_soft = true;
    waiter_add(target, cur);
    if (!wait_park(I, cur)) return false;
    NYA_ASSERT(target->state == TASK_DONE);
    const TaskOutcome *o = &target->oc;
    /* a real error from the cleanup replaces the timeout, like it replaces a cancel signal */
    if (o->ok || (o->has_err && o->err.kind != ERR_CANCEL)) return outcome_deliver(I, o, zoom_name(target->zoom), out);
    return nya_raise(I, ERR_TIMEOUT, "%s didn't finish within %s seconds.", zoom_name(target->zoom), w->seconds_text);
}

static bool wait_waiter(Interp *I, Value wv, Value *out) {
    Waiter *w = AS_HANDLE(wv)->data;
    ZoomLoop *L = I->loop;
    ZoomTask *t = L ? L->current : NULL;
    if (!t) return nya_raise(I, ERR_VALUE, "wait_for needs a running zoomies loop.");
    if (w->waited) return nya_raise(I, ERR_VALUE, "This waiter was already waited for.");
    w->waited = true;
    if (w->kind == WAITER_GATHER) return wait_gather(I, w, t, out);
    if (w->kind == WAITER_TIMEOUT) return wait_timeout(I, w, t, out);
    if (t->cancel_kind) /* being cancelled: a wait that would pause raises the signal again at once */
        return raise_signal(I, t->cancel_kind, t->cancel_code);
    if (w->seconds <= 0) { /* sleep(0): every other ready task runs once, then this one */
        t->state = TASK_READY;
        ready_push(L, t);
    } else {
        t->state = TASK_PAUSED;
        t->deadline = plat_monotonic() + w->seconds;
        sleep_insert(L, t);
    }
    Node *site = I->cur_node;
    if (!task_park(I, t)) return false;
    I->cur_node = site;
    *out = V_VOID;
    return true;
}

bool zoom_gather_new(Interp *I, Value *items, int n, Value *out) {
    for (int i = 0; i < n; i++)
        if (!IS_ZOOM(items[i]) && !zoom_is_task(items[i]))
            return nya_raise(I, ERR_TYPE, "zoomies.gather() needs zoom calls or tasks, got %s.",
                             value_type_name(items[i]));
    ObjClan *c = native_clan_get(I, "zoomies.waiter");
    NYA_ASSERT(c);
    Waiter *w = calloc(1, sizeof *w);
    if (!w) buf_oom();
    w->kind = WAITER_GATHER;
    if (n) {
        w->items = malloc(size_mul((size_t)n, sizeof *w->items));
        if (!w->items) buf_oom();
        memcpy(w->items, items, (size_t)n * sizeof *w->items);
        w->nitems = n;
    }
    return handle_new(I, c, w, out); /* the handle's mark keeps the items alive (items are rooted by the caller until now) */
}

bool zoom_timeout_new(Interp *I, Value aw, double seconds, const char *seconds_text, Value *out) {
    if (!IS_ZOOM(aw) && !zoom_is_task(aw))
        return nya_raise(I, ERR_TYPE, "zoomies.timeout() needs a zoom call or task, got %s.", value_type_name(aw));
    ObjClan *c = native_clan_get(I, "zoomies.waiter");
    NYA_ASSERT(c);
    Waiter *w = calloc(1, sizeof *w);
    if (!w) buf_oom();
    w->kind = WAITER_TIMEOUT;
    w->seconds = seconds;
    size_t len = strlen(seconds_text) + 1;
    w->seconds_text = malloc(len);
    w->items = malloc(sizeof *w->items);
    if (!w->seconds_text || !w->items) buf_oom();
    memcpy(w->seconds_text, seconds_text, len);
    w->items[0] = aw;
    w->nitems = 1;
    return handle_new(I, c, w, out);
}

bool zoom_wait(Interp *I, Value aw, Value *out) {
    ROOT(I, aw);
    bool ok;
    if (IS_ZOOM(aw)) {
        ok = wait_zoom_call(I, AS_ZOOM(aw), out);
    } else if (is_waiter(aw)) {
        ok = wait_waiter(I, aw, out);
    } else if (zoom_is_task(aw)) {
        ok = wait_task(I, aw, out);
    } else {
        ok = nya_raise(I, ERR_TYPE, "wait_for needs a zoom call, a task or a waiter, got %s.",
                       value_type_name(aw));
    }
    UNROOT(I, 1);
    return ok;
}
