# Benchmark results

Machine: AMD Ryzen 5 9600X 6-Core Processor, Windows 11 Home 10.0.26300.
Compiler: gcc 16.2.0 (MSYS2), built with `build.ps1 build`.
Python: 3.14.6 (`py -3`).
Times are the best of 5 runs; ratio = best Nyathon / best Python (below 1.00 means Nyathon is faster). The goal is every ratio at 2.00 or below.

## 2026-12-11 baseline (1.0.0)

| benchmark | nyathon s | python s | ratio |
|---|---|---|---|
| closures | 4.08 | 1.06 | 3.84 |
| dicts | 5.76 | 1.38 | 4.17 |
| fib | 12.43 | 1.78 | 6.99 |
| generators | 5.42 | 1.27 | 4.26 |
| lists | 2.93 | 1.36 | 2.15 |
| loop_global | 3.89 | 2.04 | 1.91 |
| loop_local | 5.78 | 2.48 | 2.33 |
| methods | 9.37 | 1.75 | 5.37 |
| nbody | 8.00 | 1.93 | 4.14 |
| sort | 3.50 | 1.69 | 2.07 |
| strings | 7.08 | 1.25 | 5.68 |

worst ratio: 6.99 (fib)

## Baseline profile (1.0.0, 2026-12-11)

Tool: gprof (`build.ps1 prof`) gave **no usable flat profile** under MSYS2 UCRT64. The interpreter runs on its own big-stack thread and gprof's sampler only watches the thread that started it, so a full `fib` run (24157817, 23 s) produced `gmon.out` and then `gprof -b -p` printed `no time accumulated` with an empty table (the call-graph output was empty too). The same limit is why the Linux `perf` profile is the planned replacement.

Stand-in used for this table: an external sampler on the normal `build/nyathon.exe` (`-O2 -g`, with symbols). It is `tools/prof/win_sample.py` (Python/ctypes) that suspends the interpreter thread about every 0.5 ms, reads its instruction pointer, and looks the address up in `nm` output. Percent = share of the samples that landed in the exe's own code (the interpreter thread also spends roughly 1 to 7 percent of its samples inside the C runtime, memcpy/malloc and the like, which is not in these tables). Small `static` functions are inlined at `-O2`, so their time shows under the function that contains them. Samples per run: fib 7183, loop_global 371, methods 5279, dicts 2348, so loop_global values carry about plus or minus 2 points of noise; treat the Linux `perf` profile as the check.

### fib

| rank | function | % of in-exe samples |
|---|---|---|
| 1 | eval_expr | 22.2 |
| 2 | gc_push_root | 21.9 |
| 3 | call_function | 11.5 |
| 4 | eval_chain | 7.9 |
| 5 | exec_stmt | 6.5 |
| 6 | read_name | 5.2 |
| 7 | stack_low | 4.7 |
| 8 | table_get_str | 2.7 |
| 9 | arith | 2.4 |
| 10 | gc_pop_roots | 2.1 |

### loop_global

| rank | function | % of in-exe samples |
|---|---|---|
| 1 | eval_expr | 22.6 |
| 2 | table_get_str | 19.1 |
| 3 | exec_stmt | 15.1 |
| 4 | gc_push_root | 12.4 |
| 5 | str_hash_bytes | 9.4 |
| 6 | arith | 5.1 |
| 7 | bind_name | 4.3 |
| 8 | read_name | 3.8 |
| 9 | stack_low | 3.5 |
| 10 | gc_pop_roots | 1.6 |

### methods

| rank | function | % of in-exe samples |
|---|---|---|
| 1 | gc_push_root | 15.8 |
| 2 | eval_expr | 12.7 |
| 3 | table_get_str | 9.4 |
| 4 | eval_chain | 7.7 |
| 5 | exec_stmt | 6.2 |
| 6 | attr_get | 4.6 |
| 7 | str_hash_bytes | 3.8 |
| 8 | read_name | 3.0 |
| 9 | table_set | 3.0 |
| 10 | arith | 2.7 |

### dicts

| rank | function | % of in-exe samples |
|---|---|---|
| 1 | gc_push_root | 20.5 |
| 2 | eval_expr | 11.6 |
| 3 | find | 8.6 |
| 4 | eval_chain | 7.1 |
| 5 | exec_stmt | 7.0 |
| 6 | read_name | 4.8 |
| 7 | stack_low | 3.6 |
| 8 | attr_get | 3.5 |
| 9 | assign_postfix | 2.9 |
| 10 | table_set | 2.9 |

A second `fib` run with the same sampler but no pause between samples (7.3 million samples, the run slowed 17x) gave the same top two (eval_expr 23.2, gc_push_root 20.1) and call_function 10.6, but the two runs **disagree on `gc_collect`**: 9.7 percent there, below the top 10 (under 2.1 percent) in the 7183-sample run. The cause is not known; a sampling period that aliases with GC is one candidate. Treat the collector's share as unmeasured until the Linux `perf` profile.

### Reading the profile

- **ROOT/UNROOT and `stack_low` are in every profile.** `gc_push_root` is 12 to 22 percent in all four, `gc_pop_roots` 2 percent and `stack_low` 3.5 to 4.7 percent, about 20 to 28 percent together on fib and dicts. The samples may be skewed toward `gc_push_root` (it is a call per expression); check it with `perf`.
- **Global lookups** (`loop_global`): `table_get_str` 19 plus `str_hash_bytes` 9 plus `read_name`/`bind_name` 8, about 36 percent.
- **Calls** (`fib`): `call_function` 11.5 plus `eval_chain` 8. How much env allocation and collection cost is not settled (see the `gc_collect` disagreement above).
- **Integer arithmetic**: `arith` is only 2 to 5 percent by itself, but `eval_expr` is the top function in fib and loop_global, so the inline int paths mostly pay by skipping `ROOT` and the call.
- `dicts` is dominated by `gc_push_root` and the generic `find` (table lookup); no planned task targets `find` directly.
- Not profiled (not asked for): strings, closures, generators, nbody, lists, sort, loop_local.

### Order of the next steps

This order is provisional. A Linux `perf` profile (checked later in the Linux VM) checks the `gc_push_root` and `gc_collect` shares and may reorder it. Env reuse keeps its full scope.

1. **Expression overhead** (`ROOT`/`UNROOT`, `stack_low`): the one item in every profile.
2. **Global lookups**: the clearest single hot spot in loop_global (the ratio is already the lowest, 1.91), and it also helps fib (`read_name`, `table_get_str`).
3. **Integer fast paths**: `eval_expr` plus `arith` in fib and loop_global.
4. **Cheap calls**, then **env reuse**: fib has the worst ratio (6.99), and `call_function` and `eval_chain` are third and fourth there.
5. **Shared string literals**, **compiler flags**, then **tuning rounds** (profile-driven, with `find`/`table_set` for dicts and a fresh perf profile in the Linux VM).

## 2026-12-11 Expression overhead

| benchmark | nyathon s | python s | ratio |
|---|---|---|---|
| closures | 3.60 | 1.17 | 3.07 |
| dicts | 5.37 | 1.49 | 3.62 |
| fib | 11.09 | 2.05 | 5.41 |
| generators | 5.21 | 1.34 | 3.88 |
| lists | 2.50 | 1.58 | 1.59 |
| loop_global | 3.53 | 2.27 | 1.55 |
| loop_local | 5.05 | 2.79 | 1.81 |
| methods | 9.08 | 1.89 | 4.80 |
| nbody | 7.36 | 2.21 | 3.33 |
| sort | 3.91 | 1.99 | 1.97 |
| strings | 7.67 | 1.34 | 5.73 |

worst ratio: 5.73 (strings)

## 2026-12-11 Globals

| benchmark | nyathon s | python s | ratio |
|---|---|---|---|
| closures | 3.69 | 1.24 | 2.97 |
| dicts | 5.49 | 1.55 | 3.53 |
| fib | 10.59 | 1.89 | 5.59 |
| generators | 5.30 | 1.39 | 3.82 |
| lists | 2.51 | 1.48 | 1.70 |
| loop_global | 2.27 | 2.21 | 1.02 |
| loop_local | 5.01 | 2.71 | 1.85 |
| methods | 8.93 | 1.93 | 4.63 |
| nbody | 6.73 | 2.07 | 3.25 |
| sort | 3.68 | 1.99 | 1.85 |
| strings | 7.51 | 1.37 | 5.48 |

worst ratio: 5.59 (fib)

## 2026-12-11 Int fast paths

| benchmark | nyathon s | python s | ratio |
|---|---|---|---|
| closures | 3.39 | 1.15 | 2.95 |
| dicts | 5.12 | 1.46 | 3.51 |
| fib | 9.42 | 1.89 | 4.99 |
| generators | 4.88 | 1.33 | 3.68 |
| lists | 2.38 | 1.48 | 1.61 |
| loop_global | 1.57 | 2.44 | 0.65 |
| loop_local | 3.82 | 2.65 | 1.44 |
| methods | 8.07 | 1.89 | 4.28 |
| nbody | 6.84 | 2.17 | 3.16 |
| sort | 3.38 | 1.75 | 1.93 |
| strings | 6.47 | 1.28 | 5.06 |

worst ratio: 5.06 (strings)

## 2026-12-11 Cheap calls A

| benchmark | nyathon s | python s | ratio |
|---|---|---|---|
| closures | 2.69 | 1.09 | 2.47 |
| dicts | 4.27 | 1.39 | 3.08 |
| fib | 7.45 | 1.83 | 4.06 |
| generators | 4.83 | 1.37 | 3.52 |
| lists | 2.41 | 1.52 | 1.59 |
| loop_global | 1.57 | 2.30 | 0.68 |
| loop_local | 3.87 | 2.78 | 1.39 |
| methods | 7.74 | 1.87 | 4.14 |
| nbody | 7.30 | 2.14 | 3.41 |
| sort | 3.74 | 1.94 | 1.93 |
| strings | 6.96 | 1.44 | 4.82 |

worst ratio: 4.82 (strings)

## 2026-12-12 Env reuse

| benchmark | nyathon s | python s | ratio |
|---|---|---|---|
| closures | 2.17 | 1.11 | 1.95 |
| dicts | 4.24 | 1.38 | 3.07 |
| fib | 4.69 | 1.81 | 2.60 |
| generators | 4.62 | 1.27 | 3.65 |
| lists | 2.22 | 1.41 | 1.57 |
| loop_global | 1.52 | 2.18 | 0.70 |
| loop_local | 3.60 | 2.55 | 1.41 |
| methods | 6.48 | 1.77 | 3.65 |
| nbody | 6.28 | 1.99 | 3.16 |
| sort | 3.06 | 1.85 | 1.65 |
| strings | 6.28 | 1.29 | 4.86 |

worst ratio: 4.86 (strings)

## 2026-12-12 String literals

| benchmark | nyathon s | python s | ratio |
|---|---|---|---|
| closures | 2.17 | 1.10 | 1.96 |
| dicts | 4.42 | 1.40 | 3.16 |
| fib | 4.76 | 1.83 | 2.61 |
| generators | 4.76 | 1.27 | 3.75 |
| lists | 2.18 | 1.41 | 1.55 |
| loop_global | 1.49 | 2.10 | 0.71 |
| loop_local | 3.58 | 2.63 | 1.36 |
| methods | 7.16 | 1.91 | 3.75 |
| nbody | 6.86 | 2.06 | 3.33 |
| sort | 3.16 | 1.90 | 1.66 |
| strings | 5.84 | 1.31 | 4.45 |

worst ratio: 4.45 (strings)

## 2026-12-12 Compiler flags

| benchmark | nyathon s | python s | ratio |
|---|---|---|---|
| closures | 2.10 | 1.07 | 1.96 |
| dicts | 4.22 | 1.40 | 3.01 |
| fib | 4.70 | 1.79 | 2.62 |
| generators | 4.60 | 1.25 | 3.67 |
| lists | 2.25 | 1.41 | 1.60 |
| loop_global | 1.54 | 2.16 | 0.72 |
| loop_local | 3.62 | 2.50 | 1.45 |
| methods | 5.97 | 1.90 | 3.14 |
| nbody | 6.39 | 2.02 | 3.16 |
| sort | 2.91 | 1.96 | 1.48 |
| strings | 5.36 | 1.29 | 4.17 |

worst ratio: 4.17 (strings)

### Compiler flag comparison (Windows gcc, best of 5, ratio = nyathon / python)

| benchmark | (a) -O2 | (b) -O3 | (c) -O2 -flto | (d) -O3 -flto | (e) c + -fno-semantic-interposition | (f) c + -flto-partition=one |
|---|---|---|---|---|---|---|
| closures | 1.96 | 1.99 | 1.98 | 2.05 | 1.96 | 1.96 |
| dicts | 3.11 | 2.73 | 3.13 | 3.02 | 3.03 | 3.12 |
| fib | 2.63 | 2.94 | 2.49 | 2.65 | 2.64 | 2.62 |
| generators | 3.66 | 3.62 | 3.78 | 3.70 | 3.72 | 3.71 |
| lists | 1.38 | 1.53 | 1.61 | 1.61 | 1.58 | 1.58 |
| loop_global | 0.71 | 0.63 | 0.67 | 0.74 | 0.73 | 0.74 |
| loop_local | 1.41 | 1.26 | 1.40 | 1.45 | 1.41 | 1.41 |
| methods | 3.90 | 3.52 | 3.63 | 3.33 | 3.53 | 3.45 |
| nbody | 3.01 | 3.13 | 3.34 | 3.25 | 3.28 | 3.11 |
| sort | 1.73 | 1.76 | 1.58 | 1.62 | 1.61 | 1.62 |
| strings | 4.50 | 4.42 | 4.06 | 4.36 | 4.07 | 4.18 |
| worst | 4.50 | 4.42 | 4.06 | 4.36 | 4.07 | 4.18 |
| improved vs (a), by ratio | - | 7 | 6 | 4 | 5 | 4 |
| nyathon s faster than (a), count (table below) | - | 6 | 4 | 3 | 4 | 8 |

Python's own time moves 5 to 15% between runs, so a ratio can change with no change in nyathon (lists: (a) 1.38 here, 1.55 in the string literals run). The threshold count is therefore also given on nyathon's own seconds. Adopted: (f), `-O2 -flto -flto-partition=one`: worst ratio 4.50 -> 4.18 (7.1%, above 3%), 8 of 11 benchmarks faster in seconds (4 by ratio). (c) has the best number but this gcc prints "using serial compilation of N LTRANS jobs" (a warning) with any -flto and several partitions; -flto-partition=one is the clean way and costs nothing measurable. (b) -O3 gives -Wmaybe-uninitialized in gui.c (3 warnings); (d) the same. -fno-semantic-interposition changes nothing on Windows (no interposition). Not applied to the SAN and FUZZ builds.

Nyathon seconds per variant (best of 5, same tables as above; bold = strictly faster than (a)). The pass/fail gate is counted on these seconds.

| benchmark | (a) | (b) | (c) | (d) | (e) | (f) | final record |
|---|---|---|---|---|---|---|---|
| closures | 2.18 | 2.31 | 2.33 | 2.34 | 2.29 | **2.13** | **2.10** |
| dicts | 4.33 | **3.92** | 4.64 | 4.40 | 4.50 | **4.32** | **4.22** |
| fib | 4.77 | 5.25 | 5.06 | 4.98 | 5.02 | 4.77 (tie) | **4.70** |
| generators | 4.67 | **4.54** | 5.01 | 4.87 | 4.95 | 4.69 | **4.60** |
| lists | 2.26 | **2.10** | 2.33 | 2.32 | 2.32 | **2.20** | **2.25** |
| loop_global | 1.63 | **1.48** | **1.57** | 1.64 | **1.57** | **1.53** | **1.54** |
| loop_local | 3.57 | 3.88 | 3.93 | 3.81 | 3.77 | 3.59 | 3.62 |
| methods | 7.07 | **6.51** | **6.76** | **6.30** | **6.57** | **6.04** | **5.97** |
| nbody | 6.41 | **6.22** | 6.74 | 6.61 | 6.55 | **5.88** | **6.39** |
| sort | 3.28 | 3.44 | **3.06** | **3.04** | **3.00** | **2.79** | **2.91** |
| strings | 6.17 | 6.18 | **5.52** | **5.92** | **5.57** | **5.38** | **5.36** |
| faster than (a) | - | 6 | 4 | 3 | 4 | 8 | 10 |

Conditions: each variant was built into its own folder and benchmarked by one `py -3 tools/bench.py --nya <exe>` run (default 5 runs), one after another in the same session on the author's PC, never two at once and never during a build or test run. Whether the Arch VM was running was not checked during those runs. (f) was measured last and the adopted build ("final record", the `compiler flags` table above) later again; (a) only once, so drift between a and f is not controlled (the string literals run of the same -O2 code gave strings 5.84, methods 7.16, nbody 6.86, sort 3.16, fib 4.76, which agrees with (a) here). An earlier version of this note listed 5 for (d) and (e); the counts above are recomputed from the table.

## 2026-12-12 Tuning round 1

| benchmark | nyathon s | python s | ratio |
|---|---|---|---|
| closures | 2.25 | 1.12 | 2.00 |
| dicts | 4.45 | 1.38 | 3.21 |
| fib | 4.74 | 1.78 | 2.66 |
| generators | 4.63 | 1.24 | 3.73 |
| lists | 2.17 | 1.37 | 1.58 |
| loop_global | 1.51 | 2.07 | 0.73 |
| loop_local | 3.58 | 2.50 | 1.43 |
| methods | 6.18 | 1.76 | 3.52 |
| nbody | 6.07 | 1.92 | 3.17 |
| sort | 2.82 | 1.76 | 1.60 |
| strings | 5.12 | 1.36 | 3.77 |

worst ratio: 3.77 (strings)

### Tuning round 1: same-session A/B of the small-object pool (nyathon seconds, 3 runs per cell, alternating pool / no-pool)

Pool off = same tree built with `-DNYA_NO_SMALL_POOL=1`. Rows alternate A/B/A/B per rep; the PC was busier than in earlier records (all times drift upward), so compare within a rep only.

| rep | strings pool | strings no pool | lists pool / no | dicts pool / no | sort pool / no |
|---|---|---|---|---|---|
| 1 | 5.41 | 5.84 | 2.31 / 2.27 | 4.41 / 4.46 | 3.63 / 3.36 |
| 2 | 5.90 | 6.39 | 2.56 / 2.60 | 5.04 / 5.39 | 3.41 / 3.68 |
| 3 | 5.92 | 6.16 | 2.37 / 2.41 | 4.67 / 4.60 | 3.04 / 3.07 |
| mean | 5.74 | 6.13 | 2.41 / 2.43 | 4.71 / 4.82 | 3.36 / 3.37 |

Decision: strings is 6.4% faster with the pool (7.4, 7.7, 3.9% per rep), at or above the 3% bar, so the pool is kept. lists, dicts and sort are unchanged within noise. The "tuning round 1" record above (strings 5.12 s) and the fix record below are separate sessions and not comparable with each other; the A/B is the evidence.

## 2026-12-12 Tuning round 1 fix

| benchmark | nyathon s | python s | ratio |
|---|---|---|---|
| closures | 2.30 | 1.14 | 2.01 |
| dicts | 4.60 | 1.47 | 3.12 |
| fib | 4.99 | 1.88 | 2.65 |
| generators | 4.87 | 1.61 | 3.02 |
| lists | 2.99 | 1.54 | 1.95 |
| loop_global | 1.59 | 2.15 | 0.74 |
| loop_local | 3.82 | 2.72 | 1.40 |
| methods | 7.44 | 2.02 | 3.69 |
| nbody | 6.80 | 2.17 | 3.14 |
| sort | 3.29 | 2.06 | 1.60 |
| strings | 5.45 | 1.41 | 3.86 |

worst ratio: 3.86 (strings)

## 2026-12-13 Tuning round 2

| benchmark | nyathon s | python s | ratio |
|---|---|---|---|
| closures | 2.13 | 1.09 | 1.96 |
| dicts | 4.25 | 1.38 | 3.08 |
| fib | 4.71 | 1.81 | 2.60 |
| generators | 4.69 | 1.24 | 3.77 |
| lists | 2.18 | 1.37 | 1.59 |
| loop_global | 1.49 | 2.01 | 0.74 |
| loop_local | 3.54 | 2.50 | 1.42 |
| methods | 6.09 | 1.76 | 3.47 |
| nbody | 5.89 | 1.92 | 3.07 |
| sort | 2.69 | 1.72 | 1.57 |
| strings | 4.72 | 1.25 | 3.79 |

worst ratio: 3.79 (strings)

## Tuning round 2: str_new single pass (A/B, same session, alternating, strings, best of 3 per cell)

| rep | BASE 85c7f8d (s) | new (s) | change |
|---|---|---|---|
| 1 | 5.03 | 4.87 | -3.2% |
| 2 | 4.86 | 4.68 | -3.7% |
| 3 | 4.86 | 4.76 | -2.1% |
| mean | 4.92 | 4.77 | -3.0% (per-pair mean -3.0%) |

str_new self time 11.8% (round 1 after-profile) to 9.6%. Worst ratio after: strings 3.79.

## 2026-12-13 Tuning round 3: generators (stop claim withdrawn, corrected 2026-12-13)

Measured same session, VM saved (not running): generators 4.99 s vs Python 1.34 s, ratio 3.73.

The first version of this section said "Stop: structural gap" because 62% of samples were outside
the exe and were blamed on `SwitchToFiber`. That number came from an unreliable sampler: it counted
samples of every thread (including the idle main thread) during its warm-up sweeps, and it could take
the wrong image base (Module32First sometimes returned ntdll, in about 1 run in 3), among other
losses; the exact mix was not isolated and the old sampler was not re-run. The sampler now counts
nothing until it has chosen the hot thread and then samples only that thread (see
tools/prof/win_sample.py). The withdrawal stands on the new numbers below.

Command: `py -3 tools/prof/win_sample.py build/nyathon.exe bench/generators.nya 10`
(hot thread only, 3542 samples: 2582 in the exe, 960 outside; exe share 72.9% of all samples).
All percentages below are % of ALL samples unless labelled.

| rank | function | % of all samples | (% of exe samples) |
|---|---|---|---|
| 1 | exec_stmt | 26.1 | 35.7 |
| 2 | eval_expr | 14.3 | 19.6 |
| 3 | gen_next | 11.5 | 15.8 |
| 4 | gen_drop | 5.6 | 7.7 |
| 5 | read_name | 4.1 | 5.6 |
| 6 | bind_name | 3.0 | 4.1 |
| 7 | env_at | 1.9 | 2.6 |
| 8 | bind_target | 1.9 | 2.6 |
| 9 | arith | 1.8 | 2.4 |
| 10 | loop_pass | 1.2 | 1.6 |

Outside the exe: kernelbase.dll 26.5% (940 samples), kernel32.dll 0.6% (the SwitchToFiber thunk);
nothing in ntdll or the C runtime. The hot kernelbase address (+0x1995b2) is unexported code after
the TlsGetValue export; SwitchToFiber itself is at +0xe3e50, so the sampler cannot name the function
(no PDB). Inference, not measurement: this is the fiber switch path, because plat_coro_resume and
plat_coro_yield call only GetCurrentFiber (an inline TEB read) and SwitchToFiber, src has no TLS use,
and the exe imports no other fiber or TLS APIs.

Switch count: bench/generators.nya runs n = 18,000,000. naturals yields 18M, squares 18M, evens 9M
(only even squares pass), which is 45M resumes, each one switch in and one switch out, so about 90M
switches (an earlier figure of 108M was wrong). The kernelbase share is 26.5% of about 5 s, so about
1.3 s, or roughly 15 ns per switch; that is an estimate from module attribution plus the 90M count,
and it depends on the inference above.

The strict stop rule of the Speed 1 design (a structural gap with profile evidence): NOT
met. gen_next alone is 11.5% of all samples (above the 5% bar), and gen_next + gen_drop is 17.1%.

Stop claim withdrawn; generators needs a profile-driven attempt. The fiber switch is not the
dominant cost: it is about a quarter of the run (26.5%) while tree dispatch in the exe
(exec_stmt + eval_expr + name/bind helpers) is about 55% of all samples. The top hot spot is
exec_stmt (26.1%, the same size as the kernelbase fiber switch), then eval_expr (14.3%) and
gen_next (11.5%). Even a free OS switch would give only about 1.36x (an estimate that depends on the same inference), short of the roughly 1.8x
needed to reach 2x from ratio 3.7; the switch plus all of gen_next/gen_drop together is 43.6%
(about 1.8x), so a real fix has to cut generator resume overhead and tree dispatch together. An
asm context switch (platform mechanism) remains an owner decision but is not by itself enough.


## 2026-12-13 Tuning round 4

| benchmark | nyathon s | python s | ratio |
|---|---|---|---|
| closures | 2.43 | 1.22 | 2.00 |
| dicts | 4.97 | 1.53 | 3.24 |
| fib | 5.09 | 1.96 | 2.60 |
| generators | 5.23 | 1.45 | 3.61 |
| lists | 2.32 | 1.49 | 1.56 |
| loop_global | 1.57 | 2.35 | 0.67 |
| loop_local | 4.21 | 3.17 | 1.33 |
| methods | 7.36 | 2.06 | 3.57 |
| nbody | 7.07 | 2.11 | 3.35 |
| sort | 3.15 | 2.08 | 1.52 |
| strings | 5.88 | 1.52 | 3.86 |

worst ratio: 3.86 (strings)

Tuning round 4 targeted dicts (no code kept). Profile (old win_sample.py, before the hot-thread fix, 394 exe samples): eval_expr 19.3,
find 16.8, exec_stmt 11.2, bind_target 10.2, read_name 7.1, hash_rec 6.3, table_set 5.1, index_set 3.3,
eval_chain 2.5, iter_next 2.5. Hot spot tried: `find` in src/table.c, inline int/int and str/str key
compare (no ROOT x3, no change-snapshot). Same-session A/B vs a67001d, 6 alternating runs each, dicts:

| build | runs (s) | min |
|---|---|---|
| base a67001d | 5.31 5.25 4.88 5.29 5.31 5.04 | 4.88 |
| inline compare | 4.98 5.28 5.15 4.89 5.16 5.21 | 4.89 |

Gain 0%, under the 3% bar, so the change was reverted (never committed). `find` time is probe
loads and cache misses, not compare overhead. The characterization test collections/dict_probe (+ _err)
is kept. The dicts ratio stays about 3.2; no structural-gap claim is made (find is above 5%).

Corrected outside share (2026-12-13, new sampler, hot thread only, 3211 samples): dicts has 83.7%
of all samples in the exe and 16.5% outside (ntdll.dll 14.8%, ucrtbase.dll 1.5%, malloc/free heap
code). The round 4 profile above was taken with the old sampler, whose outside share was unreliable and is
superseded by these numbers. Exe top 5 now: eval_expr 15.6, exec_stmt 10.5, find 10.1, eval_chain 9.7,
bind_target 6.3 (% of exe samples); find stays above 5%.

## 2026-12-13 Tuning round 5

| benchmark | nyathon s | python s | ratio |
|---|---|---|---|
| closures | 2.14 | 1.09 | 1.97 |
| dicts | 4.33 | 1.39 | 3.12 |
| fib | 4.73 | 1.80 | 2.63 |
| generators | 4.72 | 1.26 | 3.74 |
| lists | 2.20 | 1.38 | 1.60 |
| loop_global | 1.56 | 2.06 | 0.76 |
| loop_local | 3.98 | 2.69 | 1.48 |
| methods | 6.70 | 1.88 | 3.56 |
| nbody | 6.54 | 2.15 | 3.05 |
| sort | 3.14 | 1.93 | 1.62 |
| strings | 4.99 | 1.32 | 3.77 |

worst ratio: 3.77 (strings)

Heap-source counts, strings at n=500000 (instrumented scratch build, calls per iteration in brackets):
before: calloc gc.c small_alloc 3,997,281 [8.0] with matching free in sweep 3,993,151 (pool misses: cap 2048
blocks/class is far below the ~16K small objects dead per 1 MB GC cycle); realloc buf.c buf_reserve 1,560,707
[3.1]; realloc gc.c gc_realloc 1,000,058 [2.0] (list item arrays); malloc object.c value_repr ReprCtx 1608 B
530,001 [1.06]. After (pool cap = 1 MB of parked blocks per class instead of 2048 blocks): calloc 1,038,913
[2.1], free in sweep 1,026,255; the other three unchanged. Top source: pool-miss calloc/free of small objects.

Same-session A/B, strings, 4 alternating runs, base a8b3ed6 vs cap change (seconds):
| build | runs | mean |
|---|---|---|
| base a8b3ed6 | 4.71 4.72 4.69 4.88 | 4.75 |
| pool cap 1 MB/class | 4.31 4.33 4.30 4.33 | 4.32 |
Gain 9.1%, kept. Record above: strings 5.88 s (round 4 record) -> 4.99 s; ratio 3.86 -> 3.77 (the Python
side measured 1.32 s now vs 1.52 s then, so the ratio understates the gain). After-profile: exe 61.6% of all
samples (was 52.4%), ntdll 27.2%, ucrtbase 11.3%; RtlSizeHeap 15.0, RtlFreeHeap 8.6. Remaining heap sources:
buf_reserve realloc (f-string, join), list item arrays, value_repr's 1608-byte ReprCtx malloc per `{i}`.

## 2026-12-14 1.1.0 final

| benchmark | nyathon s | python s | ratio |
|---|---|---|---|
| closures | 2.16 | 1.10 | 1.96 |
| dicts | 4.36 | 1.42 | 3.07 |
| fib | 4.84 | 2.71 | 1.78 |
| generators | 4.71 | 1.31 | 3.61 |
| lists | 2.23 | 1.79 | 1.25 |
| loop_global | 1.52 | 2.28 | 0.67 |
| loop_local | 3.61 | 2.55 | 1.42 |
| methods | 6.20 | 1.78 | 3.48 |
| nbody | 6.07 | 1.96 | 3.09 |
| sort | 2.71 | 1.71 | 1.58 |
| strings | 4.28 | 1.25 | 3.41 |

worst ratio: 3.61 (generators)

## 2026-12-20 1.2.0 final

| benchmark | nyathon s | python s | ratio |
|---|---|---|---|
| closures | 1.90 | 1.18 | 1.60 |
| dicts | 3.24 | 1.49 | 2.17 |
| fib | 3.13 | 1.97 | 1.59 |
| generators | 1.68 | 1.37 | 1.22 |
| lists | 0.98 | 1.49 | 0.65 |
| loop_global | 1.03 | 2.36 | 0.43 |
| loop_local | 1.77 | 2.70 | 0.65 |
| methods | 5.56 | 1.92 | 2.90 |
| nbody | 5.04 | 2.13 | 2.37 |
| sort | 2.76 | 1.88 | 1.47 |
| strings | 3.13 | 1.34 | 2.33 |

worst ratio: 2.90 (methods)

## 2026-12-20 Speed 2: the bytecode VM (analysis)

The VM is the default engine in 1.2.0; the 1.1.0 tree-walker (`--tree`) is the baseline here. Same machine and method as the 1.1.0 final run (best of 5, nothing else running). The table compares the two engines on the same build in alternating runs (tree, VM, tree, VM; best of 5 each), so both columns come from one session; each cell is the lower of the two rounds. The Python ratios are not from these runs: they are the "1.2.0 final" record above.

| benchmark | tree-walker s | VM s |
|---|---|---|
| closures | 2.17 | 1.79 |
| dicts | 4.16 | 3.13 |
| fib | 4.90 | 2.99 |
| generators | 4.69 | 1.62 |
| lists | 2.15 | 0.94 |
| loop_global | 1.48 | 1.01 |
| loop_local | 3.56 | 1.75 |
| methods | 6.15 | 5.33 |
| nbody | 6.18 | 4.85 |
| sort | 2.73 | 2.69 |
| strings | 4.69 | 3.03 |

Reading the numbers: the VM is no slower than the tree-walker on any of the 11 and clearly faster on 10. On sort it is ahead by only about 2 percent (2.69 s in both rounds against 2.73 and 2.76 s), inside the 3 percent noise rule, so sort is level. The biggest wins are generators (4.69 s to 1.62 s; a generator is now a paused frame, so there is no stack switch) and loops and calls over local names (registers instead of environment slots). Start-up is 9.1 ms against Python's 37.8 ms (the tree-walker: 9.5 ms).

Against Python (the ratios of the "1.2.0 final" record), still slower: closures 1.60, dicts 2.17, fib 1.59, generators 1.22, methods 2.90, nbody 2.37, sort 1.47, strings 2.33; faster: lists 0.65, loop_global 0.43, loop_local 0.65. These are the Speed 3 targets: string building (the per-`{i}` `ReprCtx` allocation and result buffers), dictionary operations, method calls and calls into C builtins from compiled code, and specialised instructions for the common integer and float operations. The goal for Speed 3 is every benchmark under 1.0x Python.
