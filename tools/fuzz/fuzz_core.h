/* The interface the libFuzzer target and run_one.c share. Built only with -DNYA_FUZZ. */
#ifndef NYA_FUZZ_CORE_H
#define NYA_FUZZ_CORE_H

#include <stddef.h>

#include "buf.h"

/* Runs `len` bytes of source: mode 0 = lex + parse, 1 = parse + resolve (the --check pipeline), 2 = run.
 * The source need not end in a NUL. Runs on one long-lived 64 MB stack worker thread (reused for every call) with a fresh Interp that is freed
 * afterwards; the program's stdout and stderr are discarded. Returns 0 ok, 1 runtime error, 2 syntax or
 * check error (the exit codes of nyathon), or a negative value if the stack thread could not start. */
int fuzz_run_source(const char *src, size_t len, int mode);

/* The same, but the program's output (purr and friends) is appended to `out`, and "Fuzz budget used up."
 * is appended when a budget ended the run. `out` may be NULL (= fuzz_run_source). */
int fuzz_run_source_capture(const char *src, size_t len, int mode, Buf *out);

/* Runs the program (mode 2) on the tree-walker (use_vm 0) or the bytecode VM (use_vm 1). Its output goes to `out`
 * and what it prints to stderr (error report, traceback) to `err`; either may be NULL. Same return codes. */
int fuzz_run_source_engine(const char *src, size_t len, int use_vm, Buf *out, Buf *err);

#endif
