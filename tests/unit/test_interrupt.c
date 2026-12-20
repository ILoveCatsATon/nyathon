/* Ctrl+C in the REPL: the uncatchable ERR_INTERRUPT unwind. The flag is set by
 * an injected native (never a real Ctrl+C); inputs run through repl_eval. Runs normal and gc_stress. */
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

static char logbuf[512];

static bool nat_ctrl_c(Interp *I, Value self, int argc, Value *argv, ObjDict *kw, Value *out) {
    g_nya_interrupt = 1;
    *out = V_VOID;
    return true;
}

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

static void setg(Interp *I, const char *name, Value v) {
    ROOT(I, v);
    ObjStr *k = str_intern(I, name, strlen(name));
    table_set(I, &interp_main_module(I)->globals, V_OBJ(k), v);
    UNROOT(I, 1);
}

static ReplStatus go(Interp *I, const char *src) {
    int code = 0;
    logbuf[0] = '\0';
    return repl_eval(I, src, strlen(src), &code);
}

static uintptr_t top_stack_base; /* I->stack_base at the top level (each in-loop VM frame charges it) */

/* After every case: the interpreter is back at a clean top level and still works. */
static void clean_after(Interp *I) {
    CHECK_INT(g_nya_interrupt, 0);
    CHECK(!I->has_error);
    CHECK_INT(I->nframes, 0);
    CHECK_INT(I->vm_nframes, 0);
    CHECK_INT(I->nroots, 0);
    CHECK_INT(I->ndefers, 0);
    CHECK_INT(I->parked_live, 0);
    CHECK_INT((long long)I->stack_base, (long long)top_stack_base);
    CHECK_INT(go(I, "1 + 1\n"), REPL_OK);
}

static void run(bool stress, bool vm) {
    Interp I;
    interp_init(&I);
    I.gc_stress = stress;
    I.use_vm = vm;
    interp_ensure_init(&I);
    top_stack_base = I.stack_base;
    setg(&I, "_ctrl_c", V_OBJ(native_new(&I, "_ctrl_c", nat_ctrl_c, 0, 0)));
    setg(&I, "_log", V_OBJ(native_new(&I, "_log", nat_log, 1, 1)));

    /* the poll with the flag clear: true, nothing raised */
    g_nya_interrupt = 0;
    CHECK(NYA_POLL_INTERRUPT(&I));
    CHECK(!I.has_error);

    /* console read classification (Windows Ctrl+C handling, pure) */
    CHECK_INT(plat_console_read_class(true, 0, 995, false), PLAT_READ_INTERRUPTED);  /* success + abort code, flag late */
    CHECK_INT(plat_console_read_class(false, 0, 995, false), PLAT_READ_INTERRUPTED);
    CHECK_INT(plat_console_read_class(true, 0, 0, true), PLAT_READ_INTERRUPTED);     /* nothing read, flag set */
    CHECK_INT(plat_console_read_class(true, 0, 0, false), PLAT_READ_EOF);            /* real end of input */
    CHECK_INT(plat_console_read_class(false, 0, 6, false), PLAT_READ_EOF);           /* other failure */
    CHECK_INT(plat_console_read_class(true, 5, 0, false), PLAT_READ_DATA);           /* data (Ctrl+Z is data 0x1A) */
    CHECK_INT(plat_console_read_class(true, 5, 0, true), PLAT_READ_DATA);            /* flag alone never cuts data */

    /* a set flag: the poll raises ERR_INTERRUPT, clears the flag, returns false */
    g_nya_interrupt = 1;
    CHECK(!NYA_POLL_INTERRUPT(&I));
    CHECK(I.has_error);
    CHECK_INT(I.error_kind, ERR_INTERRUPT);
    CHECK_INT(g_nya_interrupt, 0);
    interp_reset_top(&I);

    /* a plain loop */
    CHECK_INT(go(&I, "while awake:\n    _ctrl_c()\n"), REPL_INTERRUPTED);
    clean_after(&I);

    /* repeat and for loops */
    CHECK_INT(go(&I, "repeat:\n    _ctrl_c()\n"), REPL_INTERRUPTED);
    clean_after(&I);
    CHECK_INT(go(&I, "for i in range(1000000):\n    _ctrl_c()\n"), REPL_INTERRUPTED);
    clean_after(&I);

    /* a comprehension loop */
    CHECK_INT(go(&I, "cat xs = [_ctrl_c() for i in range(100000)]\n"), REPL_INTERRUPTED);
    clean_after(&I);

    /* a call entry (no loop): the flag set before the next call raises there */
    CHECK_INT(go(&I, "_ctrl_c()\n_log(\"after\")\n"), REPL_INTERRUPTED);
    CHECK_STR(logbuf, "");
    clean_after(&I);

    /* a bare catch never matches it */
    CHECK_INT(go(&I, "investigate:\n    _ctrl_c()\n    purr(1)\ncatch:\n    _log(\"caught\")\n"),
              REPL_INTERRUPTED);
    CHECK_STR(logbuf, "");
    clean_after(&I);
    CHECK_INT(go(&I, "investigate:\n    _ctrl_c()\n    purr(1)\ncatch Error as e:\n    _log(\"caught\")\n"),
              REPL_INTERRUPTED);
    CHECK_STR(logbuf, "");
    clean_after(&I);

    /* always runs once */
    CHECK_INT(go(&I, "investigate:\n    while awake:\n        _ctrl_c()\nalways:\n    _log(\"always\")\n"),
              REPL_INTERRUPTED);
    CHECK_STR(logbuf, "always");
    clean_after(&I);

    /* an error raised by always is dropped, the interrupt continues */
    CHECK_INT(go(&I, "investigate:\n    while awake:\n        _ctrl_c()\nalways:\n    _log(\"always\")\n"
                     "    hiss ValueError(\"x\")\n"),
              REPL_INTERRUPTED);
    CHECK_STR(logbuf, "always");
    clean_after(&I);

    /* an outer catch does not see an error dropped inside, and a bring_back in always does not stop it */
    CHECK_INT(go(&I, "think f():\n    investigate:\n        while awake:\n            _ctrl_c()\n"
                     "    always:\n        bring_back 5\n"
                     "investigate:\n    f()\n    _log(\"after f\")\ncatch:\n    _log(\"caught\")\n"),
              REPL_INTERRUPTED);
    CHECK_STR(logbuf, "");
    clean_after(&I);

    /* a defer runs; an error from it is dropped */
    CHECK_INT(go(&I, "think f():\n    defer _log(\"d\")\n    while awake:\n        _ctrl_c()\nf()\n"),
              REPL_INTERRUPTED);
    CHECK_STR(logbuf, "d");
    clean_after(&I);
    CHECK_INT(go(&I, "think boom():\n    hiss ValueError(\"x\")\n"
                     "think f():\n    defer boom()\n    defer _log(\"d2\")\n    while awake:\n        _ctrl_c()\nf()\n"),
              REPL_INTERRUPTED);
    CHECK_STR(logbuf, "d2");
    clean_after(&I);

    /* a top-level defer of the same input runs */
    CHECK_INT(go(&I, "defer _log(\"top\")\nwhile awake:\n    _ctrl_c()\n"), REPL_INTERRUPTED);
    CHECK_STR(logbuf, "top");
    clean_after(&I);

    /* with: leave runs (with void), its error is dropped */
    CHECK_INT(go(&I, "clan R:\n    think enter():\n        bring_back myself\n"
                     "    think leave(e):\n        _log(\"leave\")\n        hiss ValueError(\"x\")\n"
                     "with R() as r:\n    while awake:\n        _ctrl_c()\n"),
              REPL_INTERRUPTED);
    CHECK_STR(logbuf, "leave");
    clean_after(&I);

    /* a generator being iterated is closed: its always runs */
    CHECK_INT(go(&I, "think g():\n    investigate:\n        drop 1\n        drop 2\n    always:\n"
                     "        _log(\"gclose\")\n"
                     "for x in g():\n    _ctrl_c()\n"),
              REPL_INTERRUPTED);
    CHECK_STR(logbuf, "gclose");
    clean_after(&I);

    /* the interrupt hits inside a running generator body */
    CHECK_INT(go(&I, "think g():\n    investigate:\n        while awake:\n            _ctrl_c()\n"
                     "        drop 1\n    always:\n        _log(\"gbody\")\n"
                     "for x in g():\n    _log(x)\n"),
              REPL_INTERRUPTED);
    CHECK_STR(logbuf, "gbody");
    clean_after(&I);

    /* a different generator, paused in a global, survives and resumes */
    CHECK_INT(go(&I, "think h():\n    drop 1\n    drop 2\n    drop 3\ncat g2 = h()\n_log(next(g2))\n"), REPL_OK);
    CHECK_STR(logbuf, "1");
    CHECK_INT(go(&I, "think g():\n    investigate:\n        drop 1\n    always:\n        _log(\"gclose\")\n"
                     "for x in g():\n    _ctrl_c()\n"),
              REPL_INTERRUPTED);
    clean_after(&I);
    CHECK_INT(go(&I, "_log(next(g2))\n_log(next(g2))\n"), REPL_OK);
    CHECK_STR(logbuf, "2|3");

    /* through a chain of generators resuming each other (on the VM: frames in one loop), paused
     * inside catch and always blocks: every level's always runs, innermost first */
    const char *chain = "think g(n):\n    investigate:\n        if n == 0:\n            investigate:\n"
                        "                hiss ValueError(\"x\")\n            catch ValueError:\n"
                        "                drop 0\n                while awake:\n                    _ctrl_c()\n"
                        "        else:\n            drop from g(n - 1)\n    always:\n        _log(n)\n";
    char src[1024];
    snprintf(src, sizeof src, "%sfor x in g(3):\n    _log(\"got\")\n", chain);
    CHECK_INT(go(&I, src), REPL_INTERRUPTED);
    CHECK_STR(logbuf, "got|0|1|2|3");
    clean_after(&I);
    /* the interrupt in the loop body while the chain is paused: closing it unwinds every level */
    snprintf(src, sizeof src, "%sfor x in g(3):\n    _ctrl_c()\n", chain);
    CHECK_INT(go(&I, src), REPL_INTERRUPTED);
    CHECK_STR(logbuf, "0|1|2|3");
    clean_after(&I);
    /* the same driven by next() from a function with a defer */
    snprintf(src, sizeof src, "%sthink f():\n    defer _log(\"d\")\n    cat it = g(2)\n    next(it)\n    next(it)\nf()\n", chain);
    CHECK_INT(go(&I, src), REPL_INTERRUPTED);
    CHECK_STR(logbuf, "0|1|2|d");
    clean_after(&I);

    /* a clan hook called back from a native is a safe point too */
    /* `cnt += 1` makes no call, so only the entry poll of the second hook call can stop the sort at 1 */
    CHECK_INT(go(&I, "cat cnt = 0\nclan K:\n    cat n: int\n    think operator <(o):\n        pride cnt\n"
                     "        cnt += 1\n        _ctrl_c()\n        bring_back myself.n < o.n\n"
                     "cat ks = [K(3), K(1), K(2), K(0)]\ncat ss = sorted(ks)\n_log(\"sorted\")\n"),
              REPL_INTERRUPTED);
    CHECK_STR(logbuf, "");
    CHECK_INT(go(&I, "_log(cnt)\n"), REPL_OK);
    CHECK_STR(logbuf, "1");
    clean_after(&I);

    /* an interrupt in a loop under a stack of calls with defers, always blocks and a sort key
     * callback pending: everything unwinds in order and the interpreter is back where it was */
    CHECK_INT(go(&I, "1 + 1\n"), REPL_OK);
    int nframes = I.nframes, nroots = I.nroots, ndefers = I.ndefers;
    uintptr_t stack_base = I.stack_base; /* each in-loop VM frame charges it, unwinding gives it back */
    CHECK_INT(go(&I, "think f(n):\n    defer _log(\"d\" + str(n))\n    investigate:\n"
                     "        if n == 0:\n            while awake:\n                _ctrl_c()\n"
                     "        f(n - 1)\n    always:\n        _log(\"a\" + str(n))\n"
                     "cat r = sorted([1], key=kitten(x): f(3))\n"),
              REPL_INTERRUPTED);
    CHECK_STR(logbuf, "a0|d0|a1|d1|a2|d2|a3|d3");
    CHECK_INT(I.nframes, nframes);
    CHECK_INT(I.nroots, nroots);
    CHECK_INT(I.ndefers, ndefers);
    CHECK_INT((long long)I.stack_base, (long long)stack_base);
    clean_after(&I);

    /* the same with a catch around it that must not take the interrupt, and a catch body that was
     * running when the next interrupt arrives */
    CHECK_INT(go(&I, "think g(n):\n    investigate:\n        investigate:\n            hiss ValueError(\"x\")\n"
                     "        catch ValueError:\n            while awake:\n                _ctrl_c()\n"
                     "        always:\n            _log(\"a\" + str(n))\n    catch Error:\n        _log(\"never\")\n"
                     "g(1)\n"),
              REPL_INTERRUPTED);
    CHECK_STR(logbuf, "a1");
    CHECK_INT(I.nframes, nframes);
    CHECK_INT(I.nroots, nroots);
    CHECK_INT(I.ndefers, ndefers);
    CHECK_INT((long long)I.stack_base, (long long)stack_base);
    clean_after(&I);

    /* two interrupts in a row each work */
    CHECK_INT(go(&I, "while awake:\n    _ctrl_c()\n"), REPL_INTERRUPTED);
    CHECK_INT(go(&I, "while awake:\n    _ctrl_c()\n"), REPL_INTERRUPTED);
    clean_after(&I);

    repl_session_end();
    interp_free(&I);
}

static void run_tests(void) {
    run(false, false);
    run(true, false);
    run(false, true);
    run(true, true);
}

UNIT_MAIN()
