/* The zoomies loop: frame and defer hand-over of paused tasks, nothing freed while
 * a task is paused, and a clean interpreter after every run (normal, error, Ctrl+C, os.exit).
 * Natives are injected into the main module; inputs run through repl_eval. Normal and gc_stress. */
#include "unit.h"

#include <stdio.h>
#include <string.h>

#include "builtins.h"
#include "errors.h"
#include "gc.h"
#include "interp.h"
#include "modules.h"
#include "object.h"
#include "platform.h"
#include "repl.h"
#include "table.h"
#include "types.h"
#include "zoom.h"

static char logbuf[512];

static bool nat_log(Interp *I, Value self, int argc, Value *argv, ObjDict *kw, Value *out) {
    char item[64];
    if (IS_STR(argv[0])) snprintf(item, sizeof item, "%s", AS_STR(argv[0])->chars);
    else if (IS_INT(argv[0])) snprintf(item, sizeof item, "%lld", (long long)argv[0].as.i);
    else snprintf(item, sizeof item, "?");
    if (logbuf[0]) strncat(logbuf, "|", sizeof logbuf - strlen(logbuf) - 1);
    strncat(logbuf, item, sizeof logbuf - strlen(logbuf) - 1);
    *out = V_VOID;
    return true;
}

/* _probe(tag): notes the call-frame and defer counts as the running task sees them. */
static int probe_tag[16], probe_frames[16], probe_defers[16], nprobes;

static bool nat_probe(Interp *I, Value self, int argc, Value *argv, ObjDict *kw, Value *out) {
    if (nprobes < 16) {
        probe_tag[nprobes] = (int)argv[0].as.i;
        probe_frames[nprobes] = I->nframes;
        probe_defers[nprobes] = I->ndefers;
        nprobes++;
    }
    *out = V_VOID;
    return true;
}

/* What the loop sees around each switch (the hook runs on the loop's stack). */
static int ev_count[3], ev_bad_frames, ev_bad_defers, ev_expect_frames, ev_expect_defers;
static int ev_live_at_pause, ev_gc_at_pause;
static bool hook_interrupt, hook_collect, hook_late_interrupt;
static int hook_interrupt_at, paused_n;            /* Ctrl+C when the Nth pause happens */
static int fin_kind[16], nfin;                     /* outcome kind of every task that finished */
static char tb_name[8][64];
static int tb_line[8], tb_n;                       /* traceback of the failing task "main" */
static bool hook_capture_tb;

static void hook(Interp *I, ZoomEvent ev, const ZoomTask *t) {
    ev_count[ev]++;
    if (I->nframes != ev_expect_frames) ev_bad_frames++;
    if (I->ndefers != ev_expect_defers) ev_bad_defers++;
    if (I->running_gen != NULL) ev_bad_frames++;
    if (ev == ZOOM_EV_FINISHED) {
        int k = zoom_task_outcome(t);
        if (nfin < 16) fin_kind[nfin++] = k;
        if (k == 0 && hook_late_interrupt) { /* main returned: Ctrl+C arrives while the rest is drained */
            hook_late_interrupt = false;
            g_nya_interrupt = 1;
        }
        const TbEntry *tb;
        int ntb;
        if (hook_capture_tb && k == ERR_VALUE && strcmp(zoom_task_label(t), "main") == 0 &&
            zoom_task_traceback(t, &tb, &ntb)) {
            tb_n = ntb < 8 ? ntb : 8;
            for (int i = 0; i < tb_n; i++) {
                snprintf(tb_name[i], sizeof tb_name[i], "%s", tb[i].name);
                tb_line[i] = tb[i].line;
            }
        }
    }
    if (ev == ZOOM_EV_PAUSED) {
        paused_n++;
        if (hook_interrupt_at && paused_n == hook_interrupt_at) {
            hook_interrupt_at = 0;
            g_nya_interrupt = 1;
        }
        ev_live_at_pause = zoom_live_tasks(I);
        if (hook_collect) { /* a paused task is never freed: collect, the run must carry on */
            gc_collect(I);
            ev_gc_at_pause++;
        }
        if (hook_interrupt) {
            hook_interrupt = false;
            g_nya_interrupt = 1; /* Ctrl+C while the only task sleeps */
        }
    }
}

static void setg(Interp *I, const char *name, Value v) {
    ROOT(I, v);
    ObjStr *k = str_intern(I, name, strlen(name));
    table_set(I, &interp_main_module(I)->globals, V_OBJ(k), v);
    UNROOT(I, 1);
}

static int last_code;

static ReplStatus go(Interp *I, const char *src) {
    logbuf[0] = '\0';
    last_code = 0;
    return repl_eval(I, src, strlen(src), &last_code);
}

/* After every run: the loop is gone, no stack leaked, the root stack is as it was. */
static void clean_after(Interp *I, int coros, int nroots) {
    CHECK(I->loop == NULL);
    CHECK_INT(plat_coro_live(), coros);
    CHECK_INT(I->nroots, nroots);
    CHECK(!I->has_error);
    CHECK_INT(I->nframes, 0);
    CHECK_INT(I->ndefers, 0);
    CHECK(I->running_gen == NULL);
    CHECK_INT(zoom_live_tasks(I), 0);
    CHECK_INT(g_nya_interrupt, 0);
    CHECK_INT(I->parked_live, 0);
}

static void run(bool stress) {
    Interp I;
    interp_init(&I);
    I.gc_stress = stress;
    interp_ensure_init(&I);
    setg(&I, "_log", V_OBJ(native_new(&I, "_log", nat_log, 1, 1)));
    setg(&I, "_probe", V_OBJ(native_new(&I, "_probe", nat_probe, 1, 1)));
    zoom_test_hook = hook;
    int coros = plat_coro_live();
    int nroots = I.nroots;
    CHECK_INT(go(&I, "adopt zoomies\n"), REPL_OK);
    nroots = I.nroots;

    /* a task that pauses three times inside nested zoom calls with defers of its own, run from a
     * function that has a frame and a defer: the loop's frames and defers stay put, the task's come back */
    nprobes = 0;
    ev_count[0] = ev_count[1] = ev_bad_frames = ev_bad_defers = ev_gc_at_pause = 0;
    ev_expect_frames = 1; /* go() */
    ev_expect_defers = 1; /* go()'s defer */
    hook_collect = true;
    CHECK_INT(go(&I,
                 "zoom think deep():\n"
                 "    defer _log(\"deep deferred\")\n"
                 "    _probe(1)\n"
                 "    wait_for zoomies.sleep(0.01)\n"
                 "    _probe(2)\n"
                 "    wait_for zoomies.sleep(0.01)\n"
                 "    _probe(3)\n"
                 "zoom think main():\n"
                 "    defer _log(\"main deferred\")\n"
                 "    wait_for deep()\n"
                 "    _probe(4)\n"
                 "think go():\n"
                 "    defer _log(\"go deferred\")\n"
                 "    zoomies.run(main())\n"
                 "go()\n"),
              REPL_OK);
    CHECK_STR(logbuf, "deep deferred|main deferred|go deferred");
    CHECK_INT(ev_count[ZOOM_EV_RESUMING], 3); /* first run + two wakes */
    CHECK_INT(ev_count[ZOOM_EV_PAUSED], 2);
    CHECK_INT(ev_bad_frames, 0);
    CHECK_INT(ev_bad_defers, 0);
    CHECK_INT(ev_live_at_pause, 1); /* the paused task is still owned by the loop */
    CHECK_INT(ev_gc_at_pause, 2);
    CHECK_INT(nprobes, 4);
    /* inside the task: go, main, deep frames and go's, main's, deep's defers - the same after each pause */
    CHECK_INT(probe_frames[0], 3);
    CHECK_INT(probe_defers[0], 3);
    CHECK_INT(probe_frames[1], 3);
    CHECK_INT(probe_defers[1], 3);
    CHECK_INT(probe_frames[2], 3);
    CHECK_INT(probe_defers[2], 3);
    CHECK_INT(probe_frames[3], 2); /* back in main: deep's frame and defer are gone */
    CHECK_INT(probe_defers[3], 2);
    hook_collect = false;
    clean_after(&I, coros, nroots);

    /* a normal run, one that fails after pausing, and one that fails before pausing */
    CHECK_INT(go(&I, "zoom think ok():\n    wait_for zoomies.sleep(0.01)\n    bring_back [1, 2]\n"
                     "_log(zoomies.run(ok())[1])\n"),
              REPL_OK);
    CHECK_STR(logbuf, "2");
    clean_after(&I, coros, nroots);
    ev_expect_frames = ev_expect_defers = 0;
    CHECK_INT(go(&I, "zoom think bad():\n    defer _log(\"d\")\n    wait_for zoomies.sleep(0.01)\n"
                     "    hiss ValueError(\"x\")\n"
                     "zoomies.run(bad())\n"),
              REPL_FAILED);
    CHECK_STR(logbuf, "d");
    clean_after(&I, coros, nroots);
    CHECK_INT(go(&I, "zoom think bad2():\n    hiss ValueError(\"y\")\nzoomies.run(bad2())\n"), REPL_FAILED);
    clean_after(&I, coros, nroots);
    CHECK_INT(go(&I, "_log(zoomies.run(ok())[0])\n"), REPL_OK); /* the session still works */
    CHECK_STR(logbuf, "1");
    clean_after(&I, coros, nroots);

    /* Ctrl+C while the task sleeps (flag set from the loop's hook): the task wakes with the signal,
     * its always runs once, the outcome is ERR_INTERRUPT, nothing leaks */
    hook_interrupt = true;
    CHECK_INT(go(&I, "zoom think sleeper():\n    investigate:\n        wait_for zoomies.sleep(5)\n"
                     "        _log(\"not reached\")\n    always:\n        _log(\"always\")\n"
                     "zoomies.run(sleeper())\n"),
              REPL_INTERRUPTED);
    CHECK_STR(logbuf, "always");
    CHECK(!hook_interrupt);
    clean_after(&I, coros, nroots);

    /* the same while the task is deep in an expression, with a catch that must not stop it */
    hook_interrupt = true;
    CHECK_INT(go(&I, "think pair(a, b):\n    bring_back [a, b]\n"
                     "zoom think deepsleep():\n    investigate:\n"
                     "        _log(pair(1, wait_for zoomies.sleep(5)))\n"
                     "    catch:\n        _log(\"caught\")\n    always:\n        _log(\"always2\")\n"
                     "zoomies.run(deepsleep())\n"),
              REPL_INTERRUPTED);
    CHECK_STR(logbuf, "always2");
    clean_after(&I, coros, nroots);

    /* a wait inside the cleanup while the signal unwinds raises it again at once (the sleep never
     * happens, so the run is fast) */
    hook_interrupt = true;
    CHECK_INT(go(&I, "zoom think cleanup():\n    investigate:\n        wait_for zoomies.sleep(5)\n"
                     "    always:\n        _log(\"before\")\n        wait_for zoomies.sleep(5)\n"
                     "        _log(\"after\")\n"
                     "zoomies.run(cleanup())\n"),
              REPL_INTERRUPTED);
    CHECK_STR(logbuf, "before");
    clean_after(&I, coros, nroots);

    /* Ctrl+C while three spawned tasks (and main) are paused (Review Focus 5): each always runs once and
     * every task ends with ERR_INTERRUPT; the interrupt comes out of run */
    nfin = 0;
    paused_n = 0;
    hook_interrupt_at = 4; /* main pauses first, then the three sleepers */
    CHECK_INT(go(&I, "zoom think sleeper(n):\n    investigate:\n        wait_for zoomies.sleep(5)\n"
                     "    always:\n        _log(n)\n"
                     "zoom think main():\n    zoomies.spawn(sleeper(1))\n    zoomies.spawn(sleeper(2))\n"
                     "    zoomies.spawn(sleeper(3))\n    wait_for zoomies.sleep(5)\n"
                     "zoomies.run(main())\n"),
              REPL_INTERRUPTED);
    CHECK_STR(logbuf, "1|2|3");
    CHECK_INT(nfin, 4);
    for (int i = 0; i < nfin && i < 4; i++) CHECK_INT(fin_kind[i], ERR_INTERRUPT);
    CHECK_INT(hook_interrupt_at, 0);
    clean_after(&I, coros, nroots);

    /* r1: a signal that arrives after main finished still leaves run: Ctrl+C seen by the loop,
     * os.exit in a draining task, and either one on top of main's own error */
    nfin = 0;
    hook_late_interrupt = true;
    CHECK_INT(go(&I, "zoom think sleeper():\n    investigate:\n        wait_for zoomies.sleep(5)\n"
                     "    always:\n        _log(\"drained\")\n"
                     "zoom think main():\n    zoomies.spawn(sleeper())\n    wait_for zoomies.sleep(0.01)\n"
                     "    bring_back 7\n"
                     "_log(zoomies.run(main()))\n"),
              REPL_INTERRUPTED);
    CHECK_STR(logbuf, "drained");
    CHECK(!hook_late_interrupt);
    clean_after(&I, coros, nroots);
    CHECK_INT(go(&I, "adopt os\nzoom think leaver():\n    investigate:\n        wait_for zoomies.sleep(5)\n"
                     "    always:\n        os.exit(5)\n"
                     "zoom think main():\n    zoomies.spawn(leaver())\n    wait_for zoomies.sleep(0.01)\n"
                     "    bring_back 7\n"
                     "_log(zoomies.run(main()))\n"),
              REPL_EXIT);
    CHECK_STR(logbuf, "");
    CHECK_INT(last_code, 5);
    CHECK(I.has_error && I.error_kind == ERR_EXIT);
    interp_reset_top(&I);
    clean_after(&I, coros, nroots);
    CHECK_INT(go(&I, "zoom think main2():\n    zoomies.spawn(leaver())\n    wait_for zoomies.sleep(0.01)\n"
                     "    hiss ValueError(\"main failed first\")\n"
                     "zoomies.run(main2())\n"),
              REPL_EXIT); /* the exit leaves run, not main's earlier error */
    CHECK_INT(last_code, 5);
    interp_reset_top(&I);
    clean_after(&I, coros, nroots);

    /* r2: a failing task's traceback is <main> then only its own frames, in call order; a paused
     * bystander's frames are not in it (Review Focus 2) */
    hook_capture_tb = true;
    tb_n = 0;
    CHECK_INT(go(&I, "zoom think nested():\n    wait_for zoomies.sleep(0.05)\n"
                     "zoom think bystander():\n    wait_for nested()\n"
                     "zoom think fail():\n    hiss ValueError(\"x\")\n"
                     "zoom think main():\n    zoomies.spawn(bystander())\n    wait_for zoomies.sleep(0.01)\n"
                     "    wait_for fail()\n"
                     "zoomies.run(main())\n"),
              REPL_FAILED);
    hook_capture_tb = false;
    CHECK_INT(tb_n, 3);
    CHECK_STR(tb_name[0], "<main>");
    CHECK_STR(tb_name[1], "main()");
    CHECK_STR(tb_name[2], "fail()");
    CHECK_INT(tb_line[0], 11);
    CHECK_INT(tb_line[1], 10);
    CHECK_INT(tb_line[2], 6);
    clean_after(&I, coros, nroots);

    /* os.exit inside the task: always runs, the exit code comes out of run */
    CHECK_INT(go(&I, "adopt os\nzoom think leaver():\n    investigate:\n        wait_for zoomies.sleep(0.01)\n"
                     "        os.exit(3)\n    always:\n        _log(\"always3\")\n"
                     "zoomies.run(leaver())\n"),
              REPL_EXIT);
    CHECK_STR(logbuf, "always3");
    CHECK_INT(last_code, 3);
    CHECK(I.has_error && I.error_kind == ERR_EXIT); /* the exit signal is still pending for the session */
    CHECK(I.loop == NULL);
    CHECK_INT(plat_coro_live(), coros);
    interp_reset_top(&I);
    clean_after(&I, coros, nroots);

    /* gather and timeout: failure, timeout and os.exit leave no stack and no root behind; the
     * cancelled children's cleanup has finished when the waiter raises */
    CHECK_INT(go(&I, "adopt os\nzoom think sl(n):\n    investigate:\n        wait_for zoomies.sleep(5)\n"
                     "    always:\n        _log(\"c\" + str(n))\n"
                     "zoom think bad():\n    wait_for zoomies.sleep(0.01)\n    hiss ValueError(\"x\")\n"
                     "zoom think main():\n    investigate:\n        wait_for zoomies.gather(sl(1), bad(), sl(2))\n"
                     "    catch ValueError as e:\n        _log(\"caught\")\n"
                     "    investigate:\n        wait_for zoomies.timeout(sl(3), 0.01)\n"
                     "    catch TimeoutError as e:\n        _log(\"timeout\")\n"
                     "zoomies.run(main())\n"),
              REPL_OK);
    CHECK_STR(logbuf, "c1|c2|caught|c3|timeout");
    clean_after(&I, coros, nroots);
    CHECK_INT(go(&I, "zoom think leaver():\n    wait_for zoomies.sleep(0.01)\n    os.exit(4)\n"
                     "zoom think main():\n    wait_for zoomies.gather(sl(1), leaver(), sl(2))\n"
                     "zoomies.run(main())\n"),
              REPL_EXIT);
    CHECK_STR(logbuf, "c1|c2");
    CHECK_INT(last_code, 4);
    interp_reset_top(&I);
    clean_after(&I, coros, nroots);

    zoom_test_hook = NULL;
    CHECK_INT(go(&I, "1 + 1\n"), REPL_OK);
    repl_session_end();
    interp_free(&I);
    CHECK_INT(plat_coro_live(), 0);
}

static void run_tests(void) {
    run(false);
    run(true);
}

UNIT_MAIN()
