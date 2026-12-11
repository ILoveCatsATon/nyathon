/* Zoom calls and the zoomies loop. `f(args)` of a `zoom think` gives an ObjZoom; nothing
 * runs at the call. `wait_for` runs a zoom call's body inline on the current stack; only waiters
 * (zoomies.sleep, later tasks, gather, timeout) pause a task: its C stack is switched back to the loop
 * (zoom.c). */
#ifndef NYA_ZOOM_H
#define NYA_ZOOM_H

#include "interp.h"
#include "value.h"

typedef enum { ZOOM_NEW, ZOOM_STARTED, ZOOM_DONE } ZoomState;
typedef struct ZoomTask ZoomTask; /* private to zoom.c */

struct ObjZoom {
    Obj obj;
    ObjFunction *fn; /* the zoom function (GC-marked) */
    ObjEnv *env;     /* its call env, arguments already bound (GC-marked) */
    ZoomState state;
};

/* Makes the zoom call object for `fn` with `env`. fn and env must be rooted by the caller;
 * *out is unrooted. */
bool zoom_call_new(Interp *I, ObjFunction *fn, ObjEnv *env, Value *out);

void zoom_mark(Interp *I, ObjZoom *z);

/* ---- the loop ---- */

/* zoomies.run(z): runs the zoom call `z` as the main task of a new loop until it finishes, cancels
 * and unwinds every other task, frees the loop and gives `z`'s result. The argument check comes first (TypeError for a
 * non-zoom-call, ValueError for a running loop or an already started call). *out is unrooted. */
bool zoom_run(Interp *I, Value z, Value *out);

/* `wait_for X` (called from eval.c with X evaluated, unrooted): a zoom call runs its body right here
 * on the current stack; a waiter pauses the current task until it is ready. *out is unrooted. */
bool zoom_wait(Interp *I, Value awaitable, Value *out);

/* zoomies.sleep(seconds): a waiter handle (`<waiter sleep>`). `seconds` was checked by the caller
 * (finite, not negative). The clock starts when the waiter is waited for. *out is unrooted. */
bool zoom_sleep_new(Interp *I, double seconds, Value *out);

/* zoomies.gather(*aws): a waiter whose result is the list of the results in argument order. Every
 * item must be a zoom call or a task (TypeError otherwise); `items` are copied. Zoom calls are started as
 * tasks of the loop when the waiter is waited for, not before. *out is unrooted. */
bool zoom_gather_new(Interp *I, Value *items, int n, Value *out);

/* zoomies.timeout(aw, seconds): a waiter for the zoom call or task `aw` (TypeError otherwise) with
 * a limit. `seconds` was checked by the caller; `seconds_text` is the limit as the user wrote it (copied;
 * it shows in the TimeoutError text). The clock starts when the waiter is waited for. *out is unrooted. */
bool zoom_timeout_new(Interp *I, Value aw, double seconds, const char *seconds_text, Value *out);

/* Registers the `waiter` handle clan (native clan key "zoomies.waiter"); called by the module init. */
bool zoom_types_init(Interp *I);

/* ---- tasks ---- */

/* zoomies.spawn(z): starts the zoom call `z` as a new task of the running loop (it first runs at the
 * loop's next turn) and gives its task handle (`<task NAME>`). Checks: TypeError for a non-zoom-call,
 * ValueError without a running loop or for a started call. *out is unrooted. */
bool zoom_spawn(Interp *I, Value z, Value *out);

/* Asks the task `t` of the running loop to stop with the signal `kind` (ERR_CANCEL for a plain cancel;
 * it is delivered when the task next wakes from its waiter; a task that never ran never runs). Gives
 * true if this asked it to stop, false if it had already finished. NULL `t` (a handle whose loop is over)
 * counts as finished. */
bool zoom_cancel_task(Interp *I, ZoomTask *t, int kind);

/* Task handles (HandleType `task`, native clan key "zoomies.task"). zoom_task_of gives the live task
 * record of a handle, or NULL when it is not a task handle or its loop is over (the record is freed
 * with the loop; the handle keeps a copy of the outcome). */
bool zoom_is_task(Value v);
ZoomTask *zoom_task_of(Value v);

/* The C stack the running task got (the main task of `run` has 16 MB, spawned tasks 1 MB). */
size_t zoom_task_reserve(const Interp *I);

/* GC: marks every task of the running loop (called from mark_roots; no-op without a loop). */
void zoom_loop_mark(Interp *I);

/* The name of the zoom function the running task is executing, or NULL when not inside a task
 * (recursion_error uses it: task stacks are small). */
const char *zoom_task_name(const Interp *I);

/* ---- test support (tests/unit/test_zoom.c) ---- */
typedef enum { ZOOM_EV_RESUMING, ZOOM_EV_PAUSED, ZOOM_EV_FINISHED } ZoomEvent;
/* Called on the loop's stack just before a task is resumed (RESUMING: its frames and defers are
 * still stored in the task), right after it paused (PAUSED: they were moved out again) and right after
 * it finished (FINISHED: its stack is freed, its outcome is set, the waiters are not woken yet). NULL
 * = off. */
extern void (*zoom_test_hook)(Interp *I, ZoomEvent ev, const ZoomTask *t);
/* Tasks of the running loop that have not finished (0 without a loop). */
int zoom_live_tasks(const Interp *I);
/* The outcome of a FINISHED task: 0 = it brought a value, else the error kind (ERR_CANCEL, ERR_EXIT,
 * ERR_VALUE, ...). */
int zoom_task_outcome(const ZoomTask *t);
/* The zoom function's name. */
const char *zoom_task_label(const ZoomTask *t);
/* The traceback snapshot of a FINISHED task that failed with a real error (false otherwise). */
bool zoom_task_traceback(const ZoomTask *t, const TbEntry **tb, int *n);

#endif
