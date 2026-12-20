/* Differential fuzz target: runs each input on a fresh tree-walker Interp and a fresh bytecode-VM Interp and
 * aborts when stdout, stderr or the exit code differ. Built only with -DNYA_FUZZ, by build.sh (libFuzzer) or as
 * the selftest (-DFUZZ_DIFF_SELFTEST, no libFuzzer).
 *
 * Process-global state: both runs share one process and one worker thread, one after the other. Every file-scope
 * variable of src/ was checked: the interpreter's own state is in Interp (fresh per run, freed after);
 * table_epoch (table.c) only ever grows and is compared for identity, never for value; g_resume_interp and
 * g_task_interp (coroutine.c, zoom.c) are assigned right before each resume; g_coro_live (platform_*.c) is a
 * counter that returns to 0 when an Interp is freed; the gui, history, stdin and interrupt globals are
 * unreachable under the sandbox (no window, no console input, no signal). So no reset is needed and no fork.
 *
 * Not comparable, so skipped: a run that a step or byte budget ended (the engines count steps differently), and
 * a program whose own output changes between two runs of the same engine (random without seed, clocks). */
#ifndef NYA_FUZZ
#error "tools/fuzz/fuzz_diff.c is only for the NYA_FUZZ build"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "fuzz_core.h"

#ifdef FUZZ_DIFF_SELFTEST
static int g_force_diff; /* test-only: pretend the VM printed one more byte */
static int g_force_err;  /* test-only: pretend the VM printed one more byte on stderr */
static int g_force_prefix; /* test-only: pretend the VM printed one more byte first on stdout */
#endif

typedef struct {
    Buf out, err;
    int code;
} Run;

static void run_engine(const char *src, size_t len, int use_vm, Run *r) {
    buf_init(&r->out);
    buf_init(&r->err);
    r->code = fuzz_run_source_engine(src, len, use_vm, &r->out, &r->err);
    /* A negative code means the big-stack thread could not start: a harness problem, not a finding. */
    if (r->code < 0) __builtin_trap();
#ifdef FUZZ_DIFF_SELFTEST
    if (use_vm && g_force_diff) buf_append(&r->out, "!", 1);
    if (use_vm && g_force_err) buf_append(&r->err, "!", 1);
    if (use_vm && g_force_prefix) {
        Buf p;
        buf_init(&p);
        buf_append(&p, "!", 1);
        if (r->out.len) buf_append(&p, r->out.data, r->out.len);
        buf_free(&r->out);
        r->out = p;
    }
#endif
}

static void run_free(Run *r) {
    buf_free(&r->out);
    buf_free(&r->err);
}

/* The sandbox appends this last when a budget ended the run (fuzz_core.c); checked by length at the very end, so a NUL
 * byte earlier in the output cannot hide it. */
#define BUDGET_MARK "Fuzz budget used up.\n"
static int budget_ended(const Buf *b) {
    size_t n = sizeof BUDGET_MARK - 1;
    return b->len >= n && memcmp(b->data + b->len - n, BUDGET_MARK, n) == 0;
}

/* Offset of the "HISS! RecursionError" header in a stderr text, or -1. */
static long recursion_report_at(const Buf *b) {
    static const char key[] = "HISS! RecursionError";
    size_t k = sizeof key - 1;
    for (size_t i = 0; i + k <= b->len; i++) /* only at the start of a line: an echoed source line starts "    N | " */
        if ((i == 0 || b->data[i - 1] == '\n') && memcmp(b->data + i, key, k) == 0) return (long)i;
    return -1;
}

/* The recursion rule: both stderr texts are a RecursionError report and everything before the report is the same.
 * The report itself (message, hint lines, traceback repeat counts) differs by engine and is not compared. */
static int equal_by_recursion(const Buf *x, const Buf *y) {
    long ax = recursion_report_at(x), ay = recursion_report_at(y);
    return ax >= 0 && ax == ay && memcmp(x->data, y->data, (size_t)ax) == 0;
}

static int same_bytes(const Buf *a, const Buf *b) {
    return a->len == b->len && (a->len == 0 || memcmp(a->data, b->data, a->len) == 0);
}

/* The one accepted output difference of the VM: a generator frame has no small stack of its own, so deep recursion
 * inside a generator reaches --max-depth (or succeeds) where the tree-walker stops with its generator-stack message.
 * Equal only when the TREE's stderr is that report, its stderr before the report is the VM's stderr prefix, and its
 * stdout is a byte-exact prefix of the VM's. The VM's exit code is not compared. */
static int equal_by_gen_stack(const Run *t, const Run *v) {
    static const char key[] = "HISS! RecursionError: Too much recursion inside the generator";
    size_t k = sizeof key - 1;
    long at = -1;
    for (size_t i = 0; i + k <= t->err.len; i++)
        if ((i == 0 || t->err.data[i - 1] == '\n') && memcmp(t->err.data + i, key, k) == 0) { /* start of a line only */
            at = (long)i;
            break;
        }
    if (at < 0 || v->err.len < (size_t)at || (at > 0 && memcmp(t->err.data, v->err.data, (size_t)at) != 0)) return 0;
    return t->out.len == 0 || (t->out.len <= v->out.len && memcmp(t->out.data, v->out.data, t->out.len) == 0); /* an empty Buf has a NULL data */
}

/* NULL if the runs agree, else the name of the first differing stream. */
static const char *first_difference(const Run *t, const Run *v) {
    if (equal_by_gen_stack(t, v)) return NULL;
    if (t->code != v->code) return "exit code";
    if (!same_bytes(&t->out, &v->out)) return "stdout";
    if (!same_bytes(&t->err, &v->err) && !equal_by_recursion(&t->err, &v->err)) return "stderr";
    return NULL;
}

enum { VERDICT_EQUAL = 0, VERDICT_DIFFER = 1, VERDICT_SKIPPED = 2 };

static void show(const char *tag, const Buf *b) {
    fprintf(stderr, "--- %s (%zu bytes):\n%.*s\n", tag, b->len, (int)(b->len > 400 ? 400 : b->len), b->data ? b->data : "");
}

/* Totals for the hunt log (printed at exit): inputs compared, skipped because a budget ended both runs, skipped
 * because the tree-walker disagreed with itself, and runs where exactly one engine hit the budget while the other
 * finished (not an abort, since the engines count steps differently, but a VM loop bug looks like this). */
static unsigned long n_compared, n_skipped_budget, n_skipped_nondet, n_one_side_budget, n_equal_recursion, n_equal_gen_stack;

static void print_totals(void) {
    fprintf(stderr, "fuzz_diff: compared %lu, skipped_budget %lu, skipped_nondet %lu, one_side_budget %lu, equal_by_recursion %lu, equal_by_gen_stack %lu\n", n_compared,
            n_skipped_budget, n_skipped_nondet, n_one_side_budget, n_equal_recursion, n_equal_gen_stack);
}

static int compare_program(const char *src, size_t len, int verbose) {
    static int registered;
    if (!registered) {
        registered = 1;
        atexit(print_totals);
    }
    Run t, v;
    run_engine(src, len, 0, &t);
    run_engine(src, len, 1, &v);
    int verdict = VERDICT_EQUAL;
    int tb = budget_ended(&t.out), vb = budget_ended(&v.out);
    const char *what = first_difference(&t, &v);
    if (tb || vb) {
        verdict = VERDICT_SKIPPED;
        if (tb && vb) n_skipped_budget++;
        else n_one_side_budget++;
        if (verbose && tb != vb)
            fprintf(stderr, "fuzz_diff: only the %s hit the budget (%zu input bytes)\n", tb ? "tree-walker" : "VM", len);
    } else if (what) {
        Run t2;
        run_engine(src, len, 0, &t2);
        if (first_difference(&t, &t2)) {
            verdict = VERDICT_SKIPPED; /* the tree-walker disagrees with itself: nondeterministic program */
            n_skipped_nondet++;
        } else {
            verdict = VERDICT_DIFFER;
            if (verbose) {
                fprintf(stderr, "fuzz_diff: %s differs (tree exit %d, vm exit %d)\n", what, t.code, v.code);
                show("tree stdout", &t.out);
                show("vm stdout", &v.out);
                show("tree stderr", &t.err);
                show("vm stderr", &v.err);
            }
        }
        run_free(&t2);
    }
    int identical = t.code == v.code && same_bytes(&t.out, &v.out) && same_bytes(&t.err, &v.err);
    if (verdict == VERDICT_EQUAL && !identical && equal_by_gen_stack(&t, &v)) n_equal_gen_stack++;
    else if (verdict == VERDICT_EQUAL && !identical) n_equal_recursion++;
    if (verdict != VERDICT_SKIPPED) n_compared++;
    run_free(&t);
    run_free(&v);
    return verdict;
}

#ifndef FUZZ_DIFF_SELFTEST
#include <stdint.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (compare_program((const char *)data, size, 1) == VERDICT_DIFFER) {
        fflush(stderr);
        abort();
    }
    return 0;
}
#else
/* Fixed programs. 1-3: equal output, a difference forced through g_force_diff, and a recursion that ends both
 * engines in a RecursionError (equal under the recursion rule); verdicts equal, differ, equal. 4: a failing program
 * must leave a non-empty captured stderr on both engines (else the stderr check would be vacuous). 5: a program
 * that prints a NUL and the budget text mid-output is compared, not skipped as budget-ended. */
int main(void) {
    static const char *const progs[3] = {
        "purr(1 + 2)\npurr(\"meow\")\n",
        "purr(\"hello\")\n",
        "think down(n):\n    bring_back 1 + down(n + 1)\n\npurr(\"start\")\npurr(down(0))\n",
    };
    static const int want[3] = {VERDICT_EQUAL, VERDICT_DIFFER, VERDICT_EQUAL};
    int good = 0, total = 15;
    for (int i = 0; i < 3; i++) {
        g_force_diff = i == 1;
        int got = compare_program(progs[i], strlen(progs[i]), 0);
        printf("selftest %d: want %d got %d %s\n", i + 1, want[i], got, got == want[i] ? "ok" : "WRONG");
        if (got == want[i]) good++;
    }
    g_force_diff = 0;
    static const char bad[] = "purr(1 / 0)\n";
    int ok4 = 1;
    for (int e = 0; e < 2; e++) {
        Run r;
        run_engine(bad, sizeof bad - 1, e, &r);
        if (r.code == 0 || r.err.len == 0) ok4 = 0;
        run_free(&r);
    }
    printf("selftest 4: stderr captured for a failing program %s\n", ok4 ? "ok" : "WRONG");
    good += ok4;
    static const char fake[] = "purr(\"a\\0b\")\npurr(\"Fuzz budget used up.\")\npurr(\"x\")\n";
    int ok5 = compare_program(fake, sizeof fake - 1, 0) == VERDICT_EQUAL;
    printf("selftest 5: printed budget text mid-output is compared %s\n", ok5 ? "ok" : "WRONG");
    good += ok5;
    /* The recursion rule on an input found by a hunt: the engines report the limit differently (message, hint,
     * repeat count), stdout and exit code agree, so the verdict is equal. */
    static const char loop[] =
        "clan Loop:\n    think to_string() => \"{myself}\"\nthink g():\n    drop str(Loop())\nfor x in g():\n    purr(x)\n";
    int ok6 = compare_program(loop, sizeof loop - 1, 0) == VERDICT_EQUAL;
    printf("selftest 6: recursion reports of different wording are equal %s\n", ok6 ? "ok" : "WRONG");
    good += ok6;
    /* A stderr difference that is not a recursion report still differs. */
    g_force_err = 1;
    int ok7 = compare_program(bad, sizeof bad - 1, 0) == VERDICT_DIFFER;
    g_force_err = 0;
    printf("selftest 7: a non-recursion stderr difference is a difference %s\n", ok7 ? "ok" : "WRONG");
    good += ok7;
    /* The accepted generator-stack difference: the tree-walker stops, the VM goes on. Equal when the tree's stdout
     * is a prefix of the VM's; a difference inside that shared prefix still differs. */
    static const char gen[] =
        "think deep(n) => 0 if n == 0 else 1 + deep(n - 1)\n\nthink walk(n):\n    drop deep(n)\n\n"
        "purr(next(walk(10)))\npurr(next(walk(1000.0)))\n";
    int ok8 = compare_program(gen, sizeof gen - 1, 0) == VERDICT_EQUAL;
    printf("selftest 8: generator stack limit on the tree only is equal %s\n", ok8 ? "ok" : "WRONG");
    good += ok8;
    g_force_prefix = 1;
    int ok9 = compare_program(gen, sizeof gen - 1, 0) == VERDICT_DIFFER;
    g_force_prefix = 0;
    printf("selftest 9: the same with a different shared prefix differs %s\n", ok9 ? "ok" : "WRONG");
    good += ok9;
    /* The report headers inside an echoed source line (a string on the erroring line) are not a report: the
     * relaxations must not apply, so a forced stderr difference still differs. */
    static const char spoof_gen[] =
        "purr(\"HISS! RecursionError: Too much recursion inside the generator\" + 1 / 0)\n";
    static const char spoof_rec[] = "purr(\"HISS! RecursionError\" + 1 / 0)\n";
    g_force_err = 1;
    int ok10 = compare_program(spoof_gen, sizeof spoof_gen - 1, 0) == VERDICT_DIFFER;
    int ok11 = compare_program(spoof_rec, sizeof spoof_rec - 1, 0) == VERDICT_DIFFER;
    g_force_err = 0;
    printf("selftest 10: generator-stack text in a source line is not a report %s\n", ok10 ? "ok" : "WRONG");
    printf("selftest 11: RecursionError text in a source line is not a report %s\n", ok11 ? "ok" : "WRONG");
    good += ok10 + ok11;
    /* A task's coroutine stack is charged against the budget, and none is reserved once the budget is spent, so a
     * program that spawns thousands of tasks ends on the budget at once instead of running for seconds under the
     * sanitizers. Two hunt inputs (the second never gets past a NameError in each task). */
    static const char *const many[3] = {
        "adopt zoomies\n\nzoom think one(i):\n    bring_back i\n\nzoom think main():\n"
        "    cat results = wait_for zoomies.gather(*[one(i) for i in range(9940)])\n    purr(sum(results))\n\n"
        "zoomies.run(main())\n",
        "adopt zoomies\n\nzoom think snooze(i):\n    wait_for zotttttttttttttttttomi\nzoom think main():\n"
        "    cat results = wait_for zoomies.gather(*[snooze(i) for i in range(9049)])\n    purr(le[0])\n"
        "    purr(results[1999])\n    purr(sum(results))\n\nzoomies.run(main())\n",
        "adopt zoomies\n\nzoom think snooze(i):\n    wait_for zotttttttttttttttttomi\nzoom think main():\n"
        "    cat results = wait_for zoomies.gather(*[snooze(i) for i in range(89281)])\n    purr(le[0])\n"
        "    purr(results[1999])\n    purr(sum(results))\n\nzoomies.run(main())\n",
    };
    int ok12 = 1;
    for (int p = 0; p < 3; p++)
        for (int e = 0; e < 2; e++) {
            Run r;
            run_engine(many[p], strlen(many[p]), e, &r);
            if (!budget_ended(&r.out)) ok12 = 0;
            run_free(&r);
        }
    printf("selftest 12: thousands of tasks end on the budget on both engines %s\n", ok12 ? "ok" : "WRONG");
    good += ok12;
    /* Unseeded random draws from a fixed seed in the fuzz build: the same numbers on both engines and every run. */
    static const char rnd[] =
        "adopt random\npurr(len(random.sample([1, 2, 3, 4], 4)))\npurr(sorted(random.sample(\"abc\", 1)))\n"
        "purr(type(random.coin()))\ncat xs = [1, 2, 3]\nrandom.shuffle(xs)\npurr(sorted(xs))\n"
        "purr(len(random.choices(\"ab\", 1)))\npurr(0 <= random.random() < 1)\n";
    int ok13 = compare_program(rnd, sizeof rnd - 1, 0) == VERDICT_EQUAL;
    printf("selftest 13: unseeded random is equal on both engines %s\n", ok13 ? "ok" : "WRONG");
    good += ok13;
    /* An endless iterator driven from C (list() calling a compiled next() again and again): every entry into the VM
     * costs a step, so both engines end on the budget instead of the VM growing the list for seconds. */
    static const char endless[] =
        "clan Countdown:\n    cat n: int = 0\n    think born(n):\n        myself.n = n\n    think next():\n"
        "        if myself.n == 0:\n            hiss StopIteration()\n        cat v = myself.n\n        myself.n -= 0\n"
        "        bring_back v\nfor x in Countdown(3):\n    purr(list(Countdown(4)), [x * 2 for x in Countdown(2)])\n"
        "purr(list(map(kitten(x): x + 1, Countdown(3))), 9 in Countdown(3))\n";
    int ok14 = 1;
    for (int e = 0; e < 2; e++) {
        Run r;
        run_engine(endless, sizeof endless - 1, e, &r);
        if (!budget_ended(&r.out)) ok14 = 0;
        run_free(&r);
    }
    printf("selftest 14: an endless iterator ends on the budget on both engines %s\n", ok14 ? "ok" : "WRONG");
    good += ok14;
    /* Monotonic clocks and the stopwatch read fixed values too. */
    static const char clocks[] =
        "adopt time\npurr(time.monotonic())\npurr(time.perf_counter())\ncat w = time.stopwatch()\n"
        "purr(w.elapsed())\npurr(w.lap())\npurr(w)\n";
    int ok15 = compare_program(clocks, sizeof clocks - 1, 0) == VERDICT_EQUAL;
    printf("selftest 15: monotonic clocks and the stopwatch are equal on both engines %s\n", ok15 ? "ok" : "WRONG");
    good += ok15;
    printf("selftest: %d/%d\n", good, total);
    return good == total ? 0 : 1;
}
#endif
