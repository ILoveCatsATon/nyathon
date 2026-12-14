# Benchmarks

Each benchmark is a pair, `<name>.nya` and `<name>.py`: the same algorithm, written the idiomatic way in each language, with no library shortcut on one side only. Each program prints a checksum as its last line, and the runner checks that the two checksums match, so a broken optimization cannot win by doing less work. Each workload is sized so Python takes roughly 1 to 3 seconds.

| Name | Exercises |
|---|---|
| `fib` | recursive calls, int arithmetic, compare |
| `loop_global` | top-level `while` with global reads and writes |
| `loop_local` | the same loop inside a function (locals) |
| `nbody` | floats and attribute reads/writes on clan instances |
| `strings` | building, joining, slicing and templates |
| `lists` | append, index, iterate, `for` over `range` |
| `dicts` | word-count style get/set with string keys |
| `methods` | method calls on clans, `myself`, small objects being created |
| `closures` | kittens and closures, higher-order calls (`map`/`filter`) |
| `generators` | a generator pipeline, `for` over a generator |
| `sort` | sorting lists, with and without a key function |

## Running

Build Nyathon first (`powershell -ExecutionPolicy Bypass -File build.ps1 build`, or `make`), then from the repository root:

```sh
py -3 tools/bench.py                       # all pairs, best of 5
py -3 tools/bench.py --only fib --runs 3   # one pair
py -3 tools/bench.py --record "my label"   # also append the table to bench/RESULTS.md
```

Options: `--nya PATH` (default `build/nyathon.exe`, or `build/nyathon` off Windows), `--py "CMD"` (default `py -3`, or `python3`), `--dir DIR` (default `bench`), `--runs N` (default 5). The output is a Markdown table with the best time of each side and the ratio, then a `worst ratio` line. Exit code 0 is fine, 1 means a program failed or a checksum differs, 2 is a usage error. Do not run it while the test suite or another heavy job is running; the timings would be wrong.

The runner kills a program that runs longer than `--timeout SECONDS` (default 120) and counts it as a failed program (named on stderr, exit code 1, nothing recorded). The fixtures in `tools/bench_selftest/` test the runner itself: `py -3 tools/bench.py --dir tools/bench_selftest --only ok --runs 1` exits 0, `--only bad` exits 1 (checksums differ), and `--only slow --runs 1 --timeout 1` exits 1 (timed out).

## Profiling

`powershell -ExecutionPolicy Bypass -File build.ps1 prof` builds `build-prof/nyathon.exe`: the normal flags plus `-pg`, not stripped, and `build/` is never touched. On Linux, `make prof` builds `build-prof/nyathon` the same way (objects in `build-prof/obj`, never mixed with `build/`).

A `-pg` binary writes `gmon.out` into the current directory when it exits, so run it from a fresh empty folder, with stdin redirected:

```sh
mkdir /tmp/prof && cd /tmp/prof
<repo>/build-prof/nyathon <repo>/bench/fib.nya < /dev/null
gprof -b -p <repo>/build-prof/nyathon gmon.out | head -20     # flat profile, top functions by self time
```

Known limit on Windows: the interpreter runs on its own big-stack thread, and the MinGW gprof only samples the thread that started the clock, so the flat profile comes out empty ("no time accumulated"). Two ways around it:

- **Windows sampler:** `py -3 tools/prof/win_sample.py build/nyathon.exe bench/fib.nya [TOPN]` runs the program (stdin from the null device, no window) on a normal build, which has symbols, and prints a Markdown table of the top functions by self time. It suspends the interpreter thread about every 0.5 ms (real period near 3 ms) and maps the instruction pointer through `nm`. Limits: no inline-frame resolution, so inlined helpers are charged to their callers; `.cold`/`.part` clones show as separate names; the ~3 ms real period can alias with periodic work such as GC; percentages are of samples inside the exe only. Run it with nothing else using the CPU, and treat small differences between runs as noise.

Since Speed 1 the normal build uses LTO (`-flto`), which inlines across source files: in `win_sample.py` and gprof output, time of small helpers moves into their callers, so profile numbers from before LTO are not comparable function by function.
- **Linux:** `perf record -g <repo>/build/nyathon <repo>/bench/fib.nya < /dev/null` and `perf report --stdio` on a normal `make` build.

Read a profile as self time of the function that a hot sample lands in; small functions are inlined (`-O2`), so their time shows up under the function that contains them.
