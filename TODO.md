# TODO

## Done (by milestone)

- 0.1: core interpreter: project skeleton, build scripts, platform layer, diagnostics, lexer, parser, resolver and `--check`, values and GC, evaluator, control flow, functions and closures, collections, error handling, built-ins and files, CLI, examples, install and OS integration.
- 0.2: clans, breeds, `match`, generators (coroutines, `drop from`, generator expressions, lazy built-ins, hooks, operator overloading).
- 0.3: modules and standard library: `adopt` and packages, math, string, random, time, path, os, filesystem, collections, statistics, json, regex, the `testing` module and `nyathon --test`.
- 0.3.x: the `gui` module (real-window check passed 2026-11-30).
- 0.4: REPL and `help()`: help notes in the parser, REPL commands, Ctrl+C, the help tables, `--help-examples`, the line editor (manual REPL check passed 2026-12-04).
- 0.5: async: `zoom think` and `wait_for`, the `zoomies` loop, tasks and cancelling, `gather` and `timeout`, example `zoom_cafe`.
- 0.6: every-error checking and the VS Code extension: error lists and JSON, parser and resolver collect mode, CLI flags, extension.
- 0.7: Linux bring-up: runner `.only` markers, clang warnings, POSIX path rules, the X11 backend, a sanitizer build, a private history file, a tested `make install`, vsix parity.
- 0.8: documentation: `--repl-check FILE`, `--help-markdown DIR` and the generated library reference, the runner docs mode, the syntax reference, the beginner, intermediate and experienced tutorials, the docs entry page and the README.
- 1.0.0: the 1.0 release: the Linux run of the docs mode, the `NYA_FUZZ` sandbox and step budget, the libFuzzer harness and hunt scripts (`tools/fuzz`), runner docs mode fixes (tag allowlist, indented and `~~~` fences, process-tree timeout, exit-code collisions, relative `TMPDIR`, Unicode file names), Markdown escaping in the generated library reference, user-facing leftovers (a/an in messages, `dir()` of Regex/Match, `testing` internals, nested `testing.run`, `gui.run` fps message, `adopt` error paths, REPL history symlink refusal, `hiss` of a type), the release script (`tools/release.ps1`, `build.ps1 release`), `install.cmd`, `-Werror` only for test builds, the zip test, zip-first install docs, the three manual checklists (done in throwaway VMs 2026-12-10), the crash hunts, final review and tag v1.0.0.

Earlier follow-ups that are done:

- Linux: POSIX module paths are resolved with `realpath`, so a script run through a symlink searches the target's folder; `dirlink/../x` is handled consistently for remove_dir and move; the POSIX-only goldens and unit tests run on Linux, with a skip mechanism for Windows-only goldens (2002 passed, 7 skipped).
- Linux: the REPL history file refuses a symlink; X11 typed text goes through XIM/XIC and `Xutf8LookupString`, with an `XLookupString` fallback; `XSetWMHints` with `InputHint`; a `-lX11` fallback when `NYA_X11=1` and there is no `pkg-config`; X errors are reported (open fails with the X error text, later errors print one stderr line and close the window).
- `adopt games.bad` from inside `games` shows `bad.nya` in errors; JSON "a Item"/"a iterator" (a/an); `dir()` of Regex/Match; the `_expect` tag on testing errors; nested `testing.run()` counting; the `gui.run(w, frame, fps=void)` message.
- Docs mode of the runner: process-tree timeout, exit-code collisions, relative `TMPDIR`, checked `write_file`, tag allowlist, indented and `~~~` fences, UTF-8 `list_dir`, an input case in the `utf8.md` fixture, Markdown escaping of generated prose, fixed-size buffers in the help markdown, `-Werror` only for test builds.
- Kept as known limits (listed in STATUS.md "Known bugs and differences"): `random.sample` on a dense range (k close to n) uses about 4x the memory of the old array; ASan logs show `makecontext` warning noise from the task stacks; `sudo make install` after `make CC=clang` rebuilds as root with gcc (the flags stamp) and `install_test.sh` rebuilds with the default compiler; `gui.run` frame rate comes out coarse near 1000 fps (about 650 fps on Windows).

## Open

- [ ] Make the GitHub repo public and create the v1.0.0 release with the two zips and `SHA256SUMS.txt`.

Post-1.0 small fixes:

- [ ] Uninstall can leave a user `PATHEXT` that install created: install stores a copy of the system `PATHEXT` plus `.NYA` as a user value; if the system `PATHEXT` changes later, uninstall sees the copy differs, keeps it, and it keeps shadowing the system value. Fix: record in the marker file whether a user `PATHEXT` existed before install; on uninstall delete the value if install created it and only `.NYA` was removed.
- [ ] Hide underscore names (such as the `testing` module's `_expect_error`, `_depth`, `_inner_*`) in a module's `dir()`.

Known limits kept for 1.0 (listed in STATUS.md "Known bugs and differences"; not planned for 1.0):

- X11: no `@im=none` retry when the `XMODIFIERS` input method offers no style; the saved locale name is cut at 127 bytes; `keep_server` does not drain `MappingNotify` after the last window closes; the gui test log shows one expected X error line; only no window manager and no real input method (ibus/fcitx) have been tried.
- `--check` limits (past 100 errors, a broken `if`/`elif` header, only the first broken member line in a clan).
- Key names on X11 come from the first keyboard layout (group 0), which matters for non-Latin first layouts (documented in `help(gui.Window.key_down)`).

## Next

Speed 3 (tune the VM, see the Speed roadmap below) first, then Plan 7: the web libraries `spider`, `silk` and `weave` and the data library `hive`.

Speed roadmap after 1.0 (Speed 3 is next, then Plan 7). Historical, measured 2026-12-09 before Speed 1 on Windows against Python 3.14: a 10-million-step loop is about 2x slower, recursive `fib(30)` about 7x slower; start-up is faster (about 55 ms against 90 ms).

- [x] Speed 1, tune the tree-walker (1.1.0): profiled first, cheap call frames, local slots (the resolver already numbered locals; module-level names use per-name caches, not slots), inline fast paths for small integers (no GC roots for them). Done, but the goal (every benchmark at most 2x Python) was not reached: worst ratio 3.61 (generators), then methods 3.48, strings 3.41, nbody 3.09, dicts 3.07; we decided to stop tuning here and move to a bytecode interpreter (Speed 2). Numbers and causes: `bench/RESULTS.md` ("1.1.0 final").
- [x] Speed 2, bytecode VM (1.2.0): the syntax tree is compiled to register bytecode and run by a dispatch loop with computed goto; it is the default engine, and the tree-walker stays behind `--tree` as the answer key (every test runs on both; a differential fuzz target compares them). Generators are paused frames, async stays on fibers. The VM is no slower than the 1.1.0 tree-walker on any of the 11 benchmarks and clearly faster on 10 (sort is level), but the goal was not reached: worst ratio 2.90 (methods), 3 of 11 faster than Python. Numbers and causes: `bench/RESULTS.md` ("1.2.0 final").
- [ ] Speed 3, tune the VM. Goal: every benchmark under 1.0x Python (best of 5, same session). Profile again, then specialize hot instructions (for example `+` on two ints). Slowest at 1.2.0: methods 2.90, nbody 2.37, strings 2.33, dicts 2.17. Follow-ups carried over:
  - strings: presize `buf_reserve`, `split` and `join` results; avoid the per-`{i}` `ReprCtx` malloc (the `ReprCtx` is big, about 1.6 KB, and is allocated on every `{i}`).
  - dicts: ratio 2.17; profile the string-key lookup and insert paths first.
  - calls and methods: methods is 2.90 and fib 1.59. A function called from C (`sorted(key=...)`, `map`) goes through `call_function`, which binds the arguments in a heap environment and starts a new dispatch loop, so it is slower than a call from compiled code; give compiled functions a direct entry from C.
- Machine code (JIT): not planned; only as an opt-in experiment later.
