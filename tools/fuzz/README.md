# Nyathon fuzzing

Four libFuzzer targets around the `NYA_FUZZ` sandbox build (see `src/fuzz_sandbox.h`):

| target       | what it does with each input                              |
| ------------ | --------------------------------------------------------- |
| `fuzz_parse` | lex + parse (`fuzz_run_source` mode 0)                     |
| `fuzz_check` | lex + parse + resolve, the `--check` pipeline (mode 1)     |
| `fuzz_run`   | runs the program (mode 2), output discarded                |
| `fuzz_diff`  | runs the program on a fresh tree-walker and a fresh VM interpreter; aborts if stdout, stderr or the exit code differ |

The sandbox makes every outside-world function (files, network, processes, ...) refuse and ends runaway
programs with step and byte budgets. Even so, **generated programs run only in the Linux VM, as the
unprivileged user `fuzz`, in a throw-away folder. Never run a fuzz binary on Windows or as your own user.**

## Repeat the hunt

In the Linux VM (Arch, clang with compiler-rt, 1 CPU), as the user `nya` (passwordless `sudo`), from the repo folder:

```sh
sh tools/fuzz/build.sh                       # build-libfuzzer/fuzz_parse, fuzz_check, fuzz_run, fuzz_diff (clang, ASan+UBSan, -Werror)
C=$(sh tools/fuzz/make_corpus.sh)            # seed corpus into a fresh folder, printed as the last line
sh tools/fuzz/hunt.sh parse 7200 "$C"        # 2 h
sh tools/fuzz/hunt.sh check 10800 "$C"       # 3 h
sh tools/fuzz/hunt.sh run 28800 "$C"         # 8 h
sh tools/fuzz/hunt.sh diff 1800 "$C/run"     # engine differences, from the run corpus (a corpus folder from tar -xJf corpus-1.0.tar.xz)
```

One target at a time (one CPU). Each hunt prints its folder, `/home/fuzz/hunt/hunt.XXXXXX`, which holds the
copied binary, the corpus (libFuzzer adds new inputs to it), the dictionary, the log `hunt_TARGET.log` and
`crashes/TARGET/` with one file per crash (`crash-*`, `oom-*`, `timeout-*`, `leak-*`). Inside it libFuzzer runs
with `-max_len=4096 -timeout=10 -rss_limit_mb=2048 -max_total_time=SECONDS`, the dictionary `nyathon.dict`, empty
stdin, and no `-jobs`/`-fork`. The script writes only inside that fresh folder and deletes nothing.

Minimize a crash and print its stack (to dedupe crashes by their first frames):

```sh
sh tools/fuzz/hunt.sh minimize /home/fuzz/hunt/hunt.XXXXXX parse /home/fuzz/hunt/hunt.XXXXXX/crashes/parse/crash-HASH
```

The result is `min/NAME` and `min/NAME.stack.txt` in the hunt folder. A crash found by `hunt.sh run` replays
with `tools/fuzz/run_one` as in `make fuzz-check` (only as user `fuzz` in the VM).

## Budgets

`hunt.sh` passes `NYA_FUZZ_STEPS` (default 200000) and `NYA_FUZZ_BYTES` (default 67108864) to the sandbox. Override
them with a number greater than 0; `0` means unlimited in the sandbox, so the script refuses it. Native C loops
(a huge regex, a sort) are not stepped and plain-`malloc` buffers are outside the byte budget: libFuzzer's
`-timeout=10` and `-rss_limit_mb=2048` cover those.

## The corpus (`make_corpus.sh`)

Copies (never moves, nothing is written inside the repo): every `tests/cases/**/*.nya`, every `examples/*.nya`
and every fenced block tagged `nya` or `nya-error` in `docs/**/*.md`. `nya-repl` blocks (a session transcript, not
a program) and `output`/`input`/other fences are left out; `nya-error` blocks are kept because a program that
fails is a fine seed. The target folder must not exist or must be empty.

## The saved corpus (`corpus-1.0.tar.xz`)

The inputs crash hunt 2 grew for 1.0 (about 85 million runs, 0 crashes), minimized with libFuzzer's `-merge=1`:
`parse/` 4680 files, `check/` 5423, `run/` 9787 (1.5 MB as `.tar.xz`). It is in the git repository only, not in
the source zip. To start a hunt from it instead of from scratch, unpack it into a fresh folder outside the repo and
give the target's folder to `hunt.sh` as the corpus, for example:

```sh
C=$(mktemp -d) && tar -xJf tools/fuzz/corpus-1.0.tar.xz -C "$C"
sh tools/fuzz/hunt.sh run 3600 "$C/run"
```

## Notes

- `fuzz_core.c` runs every input on ONE long-lived 64 MB worker thread: a new pthread per input made ASan/LSan keep
  bookkeeping for each thread ever created, and RSS grew ~190 bytes per run until `-rss_limit_mb` ended the hunt.
- `build.sh` reuses the Makefile's fuzz section (`make FUZZ=1 CC=clang BUILD=build-libfuzzer
  FUZZ_COV=-fsanitize=fuzzer-no-link fuzz-lib`), so the source list and sanitizer flags exist only once.
- `hunt.sh` sets `detect_stack_use_after_return=0`: with it on, ASan never releases the fake stack of a coroutine
  stack that is freed while its generator or task is suspended, and RSS climbs to the 2 GB limit within minutes.
  Everything else (heap, globals, stack-buffer-overflow, UBSan) is still checked.
- `nyathon.dict` holds every keyword of the lexer table (`KEYWORDS` in `src/lexer.c`), every operator, and some
  literals and layout snippets. libFuzzer dictionaries only know `\\`, `\"` and `\xNN` escapes.

## The differential target (`fuzz_diff`)

`fuzz_diff.c` runs each input twice in one process, on a fresh tree-walker `Interp` and then a fresh VM `Interp`,
and calls `abort()` naming the first differing stream (exit code, stdout, stderr). The interpreter keeps no
process-global state that carries over between the two runs (the file header lists each global and why); so there
is no fork. Not counted as a difference: two stderr texts that both are a RecursionError report (`HISS! RecursionError`)
with the same text before it (the engines word the report, its hint and its traceback repeat count differently; stdout
and the exit code must still match); a run that a step or byte budget ended (the engines count steps differently; a run
where only one engine hit the budget is logged); the one generator case where the tree-walker stops at its generator stack and the VM goes on, if the tree stdout is a prefix of the VM stdout; a program whose tree-walker output differs from run to
run (none expected: the fuzz build fixes the random seed and the clock).

`make fuzz-check` builds `build-fuzz/fuzz_diff_selftest` (the same file with `-DFUZZ_DIFF_SELFTEST`: fifteen fixed
checks, printing `selftest: 15/15`; totals of compared and skipped inputs print at exit) and runs it after the sandbox cases.
Like every fuzz binary, run it only in the Linux VM as the user `fuzz`:

```sh
make FUZZ=1 build-fuzz/fuzz_diff_selftest   # ASan+UBSan, same flags as fuzz-check
sudo -u fuzz ./build-fuzz/fuzz_diff_selftest </dev/null
```
