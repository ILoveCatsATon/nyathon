/* The NYA_FUZZ build: outside-world functions refuse to run, and a step budget and a
 * byte budget stop runaway programs. Everything here is compiled only with -DNYA_FUZZ (`make fuzz-check`,
 * the libFuzzer build); the normal build sees empty macros and this header changes nothing.
 *
 * Inventory (every built-in and module function that touches files, folders, processes, environment
 * variables, the console/stdin, windows, or sleeps; each starts with FUZZ_REFUSE):
 *   built-ins   open (files), meow (stdin and console prompt)
 *   filesystem  exists is_file is_dir read_text write_text append_text read_lines create delete make_dir
 *               remove_dir list_dir copy move info size cwd chdir
 *   os          env set_env env_all cwd hostname username home temp_dir
 *   time        sleep
 *   zoomies     sleep timeout (the two that arm a real-time timer; the loop's own waiting is a timer wait)
 *   gui         window run (no window can exist, so every window method is unreachable)
 *   modules     loading a module from a file or folder (load_file, load_bare_package: reads the disk)
 * Allowed on purpose: print/purr to stdout (the harness discards it), the pure modules (math, string, json,
 * regex, collections, statistics, random, testing), path (text only), time clocks and formatting, os.args,
 * os.platform, os.arch, os.pid, os.cpu_count, and os.exit (it raises the exit signal ERR_EXIT, which only
 * unwinds the interpreter; the C exit() is never called).
 *
 * Budgets: Interp.fuzz_steps_left counts eval_expr/exec_stmt/call entries down; Interp.fuzz_bytes_left is
 * the most live GC bytes. Running out raises the uncatchable ERR_INTERRUPT (like Ctrl+C), so investigate/catch
 * in a loop cannot keep the program alive. 0 means unlimited. A task stack costs 250 steps per MB reserved (fuzz_charge in zoom.c). */
#ifndef NYA_FUZZ_SANDBOX_H
#define NYA_FUZZ_SANDBOX_H

#ifdef NYA_FUZZ

#include <stdlib.h>

#include "errors.h"
#include "interp.h"

/* Raises ERR_VALUE `Fuzz sandbox: <what> is turned off.` and returns false. */
static inline bool fuzz_refuse(Interp *I, const char *what) {
    return nya_raise(I, ERR_VALUE, "Fuzz sandbox: %s is turned off.", what);
}

/* Sets the budgets from NYA_FUZZ_STEPS (default 200000) and NYA_FUZZ_BYTES (default 64 MB). */
static inline long long fuzz_env_number(const char *name, long long dflt) {
    const char *v = getenv(name);
    if (!v || !*v) return dflt;
    char *end;
    long long n = strtoll(v, &end, 10);
    return (*end || n < 0) ? dflt : n;
}
static inline void fuzz_setup(Interp *I) {
    I->fuzz_steps_left = (int64_t)fuzz_env_number("NYA_FUZZ_STEPS", 200000);
    I->fuzz_bytes_left = (size_t)fuzz_env_number("NYA_FUZZ_BYTES", (long long)64 * 1024 * 1024);
    I->fuzz_over = false;
}

/* The budget safe point: true = go on, false = "Fuzz budget used up." raised as ERR_INTERRUPT. */
static inline bool fuzz_budget_raise(Interp *I) {
    I->fuzz_over = true;
    return interp_interrupt_raise(I);
}
static inline bool fuzz_step(Interp *I) {
    if (I->fuzz_over) return fuzz_budget_raise(I);
    if (I->fuzz_steps_left > 0 && --I->fuzz_steps_left == 0) return fuzz_budget_raise(I);
    if (I->fuzz_bytes_left && I->bytes > I->fuzz_bytes_left) return fuzz_budget_raise(I);
    return true;
}

/* Costs `n` steps at once (a task's stack reserve, a big copy): the budget ends at the next safe point. Both engines
 * create tasks through the same code, so they are charged alike. */
static inline void fuzz_charge(Interp *I, int64_t n) {
    if (I->fuzz_steps_left > 0 && !I->fuzz_over) {
        if (n >= I->fuzz_steps_left) I->fuzz_over = true;
        else I->fuzz_steps_left -= n;
    }
}

#define FUZZ_REFUSE(I, what) return fuzz_refuse((I), (what))
#define FUZZ_STEP_BOOL(I) do { if (!fuzz_step(I)) return false; } while (0)

#else

#define FUZZ_REFUSE(I, what) ((void)0)
#define FUZZ_STEP_BOOL(I) ((void)0)

#endif
#endif
