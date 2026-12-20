# Nyathon for experienced programmers

[Back to the docs](../README.md)

You are evaluating a language and have an afternoon. This page is the shortest honest route: what is different, how the deeper features behave, what the tooling does, how the implementation is built, and where it is thin. There are no exercises. Every example below is run by the test suite (the runner also runs them under `--gc-stress`), so each output shown is what the interpreter printed. Anything marked "check-only" is parsed with `--check` but never run.

Nyathon is a small, dynamically typed, Python-like language written in C11 as a bytecode virtual machine (the older tree-walking interpreter is kept for checking). It has indentation blocks, first-class functions, closures, single-inheritance classes (called clans), sum types (breeds), pattern matching, generators, cooperative async, optional type annotations that are checked at runtime, and a standard library of 14 modules. The keywords are cat words (`think` is `def`, `bring_back` is `return`, `purr` is `print`). This page describes version 1.2.0.

Where to look things up while you read:

- [Syntax reference](../reference/syntax.md): one entry per keyword and operator.
- [Library reference](../reference/library/index.md): every built-in, type method and module, generated from `help()`.
- [`STATUS.md`](../../STATUS.md): what is tested, untested and missing, kept current.

## Running it

```sh
nyathon program.nya [args...]   # run a file; args become os.args
nyathon                         # the REPL
nyathon -c 'purr(1 + 2)'        # a snippet
nyathon --check program.nya     # report every syntax and static problem, run nothing
nyathon --test path             # run `testing` tests in a file or folder
nyathon --debug program.nya     # GC counts and run time on stderr
nyathon --max-depth N program   # call-depth limit (default 3000)
nyathon --gc-stress program     # collect at every allocation (a test tool)
```

Exit codes: `0` success, `1` an uncaught error at run time, `2` a syntax or static error found before running (and every `--check` that finds a problem), `64` wrong command-line use. An uncaught error prints a `HISS!` block with the source line, a caret and a traceback, on stderr.

## What is different, on one page

If you know Python, most of the vocabulary maps one to one (the [intermediate tutorial](intermediate/01-python-to-nyathon.md) has the full table). The differences that change how you write or read code:

- **Declaration is explicit.** The first use of a name is `cat x = 1` (or `fixed X = 1` for a constant). A later `x = 2` is plain assignment, and assigning a name that was never declared is a `NameError` with a did-you-mean hint, so a typo cannot create a new variable. A type after the name (`cat n: int = 0`) is checked every time the name is assigned.
- **Blocks do not create scopes.** Only functions (and clans and modules) do. A function assigning to an outer name needs `pride x` (global) or `outer x` (enclosing function).
- **Every string interpolates.** `"total: {n * 2:>5}"` needs no `f` prefix. A lone `}` is literal; write `\{` for a literal opening brace.
- **`awake`, `asleep`, `void`** are true, false and none. Bools are not numbers: `awake + 1` is a `TypeError`. Instances and breed values are always truthy.
- **Integers are 64-bit.** There are no big integers: overflow raises `OverflowError`. `//` and `%` floor like Python.
- **Ranges are values.** `1..5` includes both ends, `0..<5` excludes the end, `10..0 by -5` steps. They index, slice, test `in` and loop.
- **Null-safe access and pipes.** `a?.b`, `a?[i]`, `a ?? default`, `x |> f`, `x |> f(1, _)`.
- **Loops have labels:** `scratch` (break) and `leap` (continue) take a loop label, and there is `repeat n:`, `until`, and `unless`.
- **Errors are values with clans:** `investigate`/`catch`/`always`, `hiss` to raise, `insist` for an assertion, `defer` to schedule cleanup in the current function.
- **Data clans:** a clan with typed fields and no `born` gets a constructor, a display and field-wise `==` and `hash` for free.
- **`match` is a statement and an expression** with list, dict, clan, breed, range, type and guard patterns.

One program using several of these:

```nya
fixed LIMIT = 3
cat total: int = 0
repeat LIMIT:
    total += 2
purr(total, 1..4, list(1..<4), "{total * 2:>5}|")

clan Point:
    cat x: int
    cat y: int
purr(Point(x=3, y=4), Point(1, 2) == Point(1, 2))

breed Shape:
    Circle(radius)
    Rect(w, h)
    Dot

think area(s):
    cat a = match s:
        case Shape.Circle(r) => 3 * r * r
        case Shape.Rect(w, h) => w * h
        case Shape.Dot => 0
    bring_back a
purr(area(Shape.Rect(2, 5)), area(Shape.Dot), Shape.Circle(2))

cat words = ["pounce", "nap", "purr"]
purr(words |> map(str.upper, _) |> list)
purr([w for w in words if len(w) > 3], {w: len(w) for w in words})
cat [first, *rest] = words
purr(first, rest)
```
```output
6 1..4 [1, 2, 3]    12|
Point(x=3, y=4) awake
10 0 Shape.Circle(radius=2)
["POUNCE", "NAP", "PURR"]
["pounce", "purr"] {"pounce": 6, "nap": 3, "purr": 4}
pounce ["nap", "purr"]
```

Some things worth poking at, because they are decisions rather than accidents:

```nya
cat n: int = 3
investigate:
    n = "a"
catch TypeError as e:
    purr(e.message)
investigate:
    purr(awake + 1)
catch TypeError as e:
    purr(e.message)
investigate:
    purr(9223372036854775807 + 1)
catch OverflowError as e:
    purr(e.message)
cat nothing = void
purr(nothing?.name, nothing ?? "default", nothing?[0])
purr(isinstance(1, float), 7 // 2, -7 // 2, 7 / 2, 10 / 5)
purr(0.1 + 0.2, 1e15)
```
```output
'n' is declared int but got str "a".
Can't use '+' with bool and int.
Integer overflow in +.
void default void
asleep 3 -4 3.5 2.0
0.30000000000000004 1e+15
```

`isinstance` is exact (`1` is not a float, although a variable declared `float` accepts an int), and floats from `1e15` up print in exponent form. Both are listed in STATUS under known differences.

## Errors and tracebacks

Errors are reported once, at the raise site, with a source excerpt and a traceback. Repeated frames in a runaway recursion are collapsed.

```nya-error
think depth(d, items):
    bring_back items[d]
think run():
    bring_back depth(5, [1, 2, 3])
run()
```
```output
HISS! IndexError: Index 5 is out of range for a list of length 3.

  File: example.nya
  Line: 2
  Column: 21

    2 |     bring_back items[d]
      |                     ^

  Traceback (most recent call last):
    example.nya:5  in <main>
    example.nya:4  in run()
    example.nya:2  in depth()
```

Python words are caught with a pointer to the Nyathon word (`def` gives "Nyathon uses 'think' instead of 'def'"). The error clans are `Error` and its children `TypeError`, `ValueError`, `NameError`, `IndexError`, `KeyError`, `AttributeError`, `ZeroDivisionError`, `OverflowError`, `RecursionError`, `ImportError`, `FileError`, `InsistError`, `MatchError`, `StopIteration`, `SyntaxError` and the module ones (`JSONError`, `RegexError`, `StatisticsError`, `CancelledError`, `TimeoutError`); see the [error reference](../reference/library/errors.md). You can write your own with `clan Hairball(Error):`.

## Generators

A `think` that contains `drop` is a generator function: calling it gives a lazy iterator, and `drop` hands out a value and pauses. `drop` works at any depth of the generator's own body, inside loops, `investigate` blocks and `with`.

```nya
think naturals():
    cat n = 0
    while awake:
        drop n
        n += 1

think evens(src):
    for x in src:
        if x % 2 == 0:
            drop x

think take(n, src):
    cat i = 0
    for x in src:
        if i >= n:
            scratch
        drop x
        i += 1

purr(list(take(5, evens(naturals()))))
cat g = naturals()
purr(type(g), next(g), next(g))
purr(list(map(kitten(x): x * x, take(3, naturals()))))
think inner():
    drop from [1, 2]
    drop from take(2, naturals())
purr(list(inner()))
cat squares = (x * x for x in 1..4)
purr(next(squares), list(squares))
```
```output
[0, 2, 4, 6, 8]
<type generator> 0 1
[0, 1, 4]
[1, 2, 0, 1]
1 [4, 9, 16]
```

`map`, `filter`, `zip` and `enumerate` are lazy when any data argument is a generator and give lists otherwise. `drop from x` delegates to a list or another generator. There is no `send` or `throw`, and a generator function cannot have a return type.

### Cleanup is deterministic when you stop early

A generator you stop early (a `scratch` or `bring_back` out of a `for` over a generator call, an error out of the loop, or `g.close()`) runs its `always` blocks, `defer`s and `with` exits. `catch` never catches the close.

```nya
think reader():
    purr("open")
    investigate:
        drop 1
        drop 2
    always:
        purr("closed")

for v in reader():
    purr("got", v)
    scratch
cat r = reader()
purr(next(r))
r.close()
purr("after close")
cat gg = reader()
purr(list(gg))
purr(list(gg))
investigate:
    next(gg)
catch StopIteration as e:
    purr("stop:", e.message)
```
```output
open
got 1
closed
open
1
closed
after close
open
closed
[1, 2]
[]
stop: The iterator has no more items.
```

The rule has limits. A generator you simply forget is freed by the GC and runs no cleanup. `x in gen()`, `any` and `all` abandon a temporary generator on an early match the same way. A `drop` while a generator is closing raises `ValueError`. Details are in STATUS under "Closing limits".

### An object as an iterator

A clan with `iterate` (or `next`) is iterable; if its `iterate` is a generator function, an early exit closes that generator too.

```nya
clan Countdown:
    cat start: int
    think iterate():
        cat n = myself.start
        while n > 0:
            drop n
            n -= 1
for n in Countdown(3):
    purr(n)
purr(list(Countdown(2)), sum(Countdown(4)))
```
```output
3
2
1
[2, 1] 10
```

## Async: `zoom think`, `wait_for`, `zoomies`

Async is cooperative and single-threaded. `zoom think f()` defines a function that can wait. Calling it runs nothing: it gives a zoom call. `wait_for` runs a zoom call (or waits for a task or waiter) right there and gives its result, and it is only legal inside a `zoom think` (outside one is a `SyntaxError` found before the program runs). The `zoomies` module supplies the loop: `run`, `sleep`, `gather`, `spawn`, `timeout`, and tasks with `done()`, `result()` and `cancel()`.

While one task waits, the loop runs the others, so the example below finishes in about the longest sleep, not the sum. The sleeps are far enough apart that the printed order never depends on timing noise.

```nya
adopt zoomies

zoom think brew(name, secs):
    purr("start", name)
    wait_for zoomies.sleep(secs)
    purr("done", name)
    bring_back name.upper()

zoom think main():
    cat results = wait_for zoomies.gather(brew("a", 0.25), brew("b", 0.05), brew("c", 0.15))
    purr(results)
    cat t = zoomies.spawn(brew("d", 0.01))
    purr("spawned", t.done())
    purr(wait_for t)
    purr(t.done(), t.result())
    investigate:
        wait_for zoomies.timeout(brew("slow", 5), 0.05)
    catch TimeoutError as e:
        purr("timeout:", e.message)
    cat t2 = zoomies.spawn(brew("x", 5))
    wait_for zoomies.sleep(0.05)
    t2.cancel()
    investigate:
        wait_for t2
    catch CancelledError as e:
        purr("cancelled")
    bring_back "end"

purr(zoomies.run(main()))
```
```output
start a
start b
start c
done b
done c
done a
["A", "B", "C"]
spawned asleep
start d
done d
D
awake D
start slow
timeout: brew didn't finish within 0.05 seconds.
start x
cancelled
end
```

`gather` keeps argument order in its result. An error in a gathered call comes out of `wait_for`, where you can catch it:

```nya
adopt zoomies
zoom think job(n):
    wait_for zoomies.sleep(0.01)
    hiss ValueError("job {n} failed")
zoom think main():
    investigate:
        wait_for zoomies.gather(job(1), job(2))
    catch ValueError as e:
        purr("caught:", e.message)
zoomies.run(main())
```
```output
caught: job 1 failed
```

What async does not have: async generators (`zoom think` with `drop` is a `SyntaxError`), async `for` and `with`, queues, locks, events, threads, network I/O, waiting on file I/O (a file read blocks the loop), and `wait_for` at the REPL top level. A spawned task has about 900 KB of usable stack, a few hundred calls deep; the main task of `zoomies.run` has 16 MB. Ctrl+C in any task comes out of `zoomies.run`.

## Operator overloading and hooks

Inside a clan, `think operator +(o):` overloads an operator. The settable ones are `+ - * / // % ** == < [] []=` and unary `-`. `!=`, `>`, `<=` and `>=` are derived from `==` and `<`. The rules to know:

- **The left value decides.** There is no reflected `__radd__`: `5 + money` is a `TypeError` even if `Money` supports `money + 5`.
- **`==` also tries the right value**, but `a == a` is true without calling your `operator ==`, so `operator ==` can be handed values of any type and must check the type itself.
- A method that forgets `bring_back` is a `TypeError`; `@static` or `@property` on an operator is a `SyntaxError`.
- Other hooks are plain method names: `to_string` (the only display hook), `length`, `contains`, `call`, `hash`, `iterate`/`next`, `enter`/`leave` (for `with`).

```nya
clan Money:
    cat cents: int
    think operator +(o):
        bring_back Money(myself.cents + o.cents)
    think operator ==(o):
        bring_back isinstance(o, Money) and myself.cents == o.cents
    think operator <(o):
        bring_back myself.cents < o.cents
    think operator [](i):
        bring_back myself.cents // 100 if i == 0 else myself.cents % 100
    think to_string() => "{myself.cents // 100}.{myself.cents % 100:02}"
    think hash() => hash(myself.cents)
    think length() => 2

cat a = Money(250)
cat b = Money(199)
purr(a + b, a == b, a != b, a > b, a <= b, a[0], a[1], len(a))
purr(a == 5, 5 == a)
purr(sorted([a, b, Money(5)]))
purr({a: "x"}[Money(250)])
investigate:
    purr(5 + a)
catch TypeError as e:
    purr(e.message)
investigate:
    purr(a * 2)
catch TypeError as e:
    purr(e.message)
```
```output
4.49 asleep awake awake asleep 2 50 2
asleep asleep
[0.05, 1.99, 2.50]
x
Can't use '+' with int and Money.
Can't use '*' with Money and int.
```

A clan with `hash` but no `==` gives identity-equal dictionary keys, so define both. Hooks are found on the clan chain only (an instance field named `length` is ignored).

## Tooling

### `--check` and error formats

`nyathon --check file.nya` parses and resolves the whole file, reports every problem it can find, and runs nothing. It prints `OK: file` and exits 0, or the problems and `N problems found.` with exit 2.

```text
$ nyathon --check bad.nya
HISS! SyntaxError: Expected ':' or '=>' after the function header, found the end of the line.

  File: bad.nya
  Line: 1
  Column: 11

    1 | think f(x)
      |           ^

HISS! SyntaxError: Nyathon uses 'think' instead of 'def'.

  File: bad.nya
  Line: 3
  Column: 1

    3 | def g():
      | ^^^

HISS! SyntaxError: Unclosed '('.

  File: bad.nya
  Line: 5
  Column: 9

    5 | cat y = (1,
      |         ^

3 problems found.
```

For tools there are two machine formats, usable with `--check` and with a normal run:

```text
$ nyathon --check --error-format=machine bad.nya
bad.nya:1:11: error: SyntaxError: Expected ':' or '=>' after the function header, found the end of the line.
bad.nya:3:1: error: SyntaxError: Nyathon uses 'think' instead of 'def'.
bad.nya:5:9: error: SyntaxError: Unclosed '('.

$ nyathon --check --error-format=json bad.nya
{"file":"bad.nya","line":1,"col":11,"span":1,"severity":"error","kind":"SyntaxError","message":"Expected ':' or '=>' after the function header, found the end of the line.","hint":"","stage":"parse"}
{"file":"bad.nya","line":3,"col":1,"span":3,"severity":"error","kind":"SyntaxError","message":"Nyathon uses 'think' instead of 'def'.","hint":"","stage":"parse"}
{"file":"bad.nya","line":5,"col":9,"span":1,"severity":"error","kind":"SyntaxError","message":"Unclosed '('.","hint":"","stage":"parse"}
```

`nyathon --check - --stdin-name buf.nya` checks code read from standard input under a name you choose; an editor uses it to check an unsaved buffer. `--help-json` prints every keyword, module and help entry as JSON.

`--check` is static. It finds syntax errors, Python habits, misplaced `wait_for`/`drop`, and name problems the resolver can see, but not a misspelled name used as a value: `purr(nmae)` passes `--check` and is a `NameError` when it runs. Past 100 errors some habit errors may be dropped, a broken `if` or `elif` header hides errors in its later clauses, and inside a clan only the first broken member line is reported.

### VS Code

`vscode-nyathon/` is an extension (version 1.0.0, shipped in the Windows zip as `vscode-nyathon-1.0.0.vsix`, or built with `vscode-nyathon/package.ps1` or `package.sh` into a `.vsix`). It gives highlighting, snippets, run file / run selection / check file / open REPL commands, a squiggle for every error `--check` finds while you type and on save (it uses `--check -`, so the interpreter must be 0.6.0 or newer), and hover and completion text from `--help-json`. The interpreter path comes from the `nyathon.interpreterPath` setting, else `nyathon` on `PATH`, else `%LOCALAPPDATA%\Nyathon\nyathon.exe`. In a folder you have not trusted, checking, hover and completion still work and anything that runs code asks you to trust the folder. `package.sh` builds the same `.vsix` (compared on Linux). It was checked by hand in a real VS Code (see STATUS).

### Tests

`nyathon --test file_or_folder` runs functions registered with the `testing` module (`test`, `expect`, `expect_equal`, `expect_close`, `expect_hiss` and friends) and reports failures with the same `HISS!` format; it accepts `--gc-stress` and `--error-format=machine`. See [chapter 6 of the intermediate tutorial](intermediate/06-testing.md).

## The `gui` module

`gui` is a small canvas toolkit: a window you draw on (`rect`, `circle`, `line`, `text`, `pixel`), widgets (`button`, `label`, `textbox`), input (`events()`, `key_down`, `mouse`) and `gui.run(w, frame, fps)`, which calls `frame(dt)` until the window closes. Windows use Win32/GDI; on Linux the backend is Xlib, so it needs an X11 session (Wayland only through XWayland) and the libX11 headers at build time. Without them the interpreter builds, and `adopt gui` raises `ImportError`.

A window made with `hidden=awake` is drawn in memory and never shown, and its `dt` is exactly `1 / fps`. `w.simulate(...)` injects pretend input, so the whole module can be tested headless. This is what the reference examples and the project's own tests use. The example below is check-only here: the docs never open a window.

```nya
adopt gui
cat w = gui.window("bouncer", 120, 60, hidden=awake)
cat x = 0
cat clicks = []
think frame(dt):
    pride x
    for e in w.events():
        if e.kind == "mouse_down":
            clicks.append((e.x, e.y))
    w.clear("black")
    w.circle(x, 30, 5, "orange")
    x += 20
    if x >= 60:
        w.close()
w.simulate("mouse_down", x=7, y=9, button="left")
gui.run(w, frame, fps=30)
purr(x, clicks, w.is_open)
```

Run on the author's machine, that program prints `60 [(7, 9)] asleep`. Remove `hidden=awake` to see a real window; `examples/gui_paint.nya` in the repository is a fuller program (buttons, a text box, mouse painting). The built-in font draws only ASCII; other characters appear as boxes.

## The REPL and `help()`

`nyathon` with no file starts a REPL. It continues a block with `...` until a blank line, keeps one history entry per block (a file in your home folder on Linux, none on Windows), recalls with Up and Down, stops a running loop on Ctrl+C, and leaves with `:quit` or Ctrl+D (Ctrl+Z then Enter on Windows). `:vars` lists your names. A failed input does not lose your variables.

```nya-repl
nya> cat x = 2

nya> x * 21
42

nya> think twice(n):
...     bring_back n * 2
...

nya> twice(x)
4
```

`help(thing)` explains a built-in, a type, a method, a module or a topic; `help("keywords")` and `help("math")` take names as strings. Its examples are the same ones that make up the library reference and are run by the test suite.

```text
nya> help(len)
len(value)

Counts the items in a list, tuple, dict, set or range, or the
characters in a str.

nya> len([4, 5, 6])
3
nya> len("meow")
4

Something with no length is a TypeError: len() needs a str, list,
tuple, dict, set or range, got int.
```

Numbering note: an input that fails with a `SyntaxError` does not use up its `<input N>` number.

## Implementation notes for a tester

- **Bytecode VM.** Source goes through a lexer, a parser and a resolver. A compiler then turns each function into register bytecode that a dispatch loop runs (computed goto on gcc and clang, a `switch` elsewhere). Generators are paused frames of that loop, not separate C stacks; async tasks (`zoom think`) still run on their own stacks. The older tree-walking evaluator is kept as the answer key: `--tree` selects it, and the test suite runs every program on both engines and compares the output. `--tokens` and `--ast` dump the first two stages.
- **Garbage collector.** Mark-and-sweep, precise (no stack scanning) and non-moving; native code protects values it holds with explicit roots. `--gc-stress` collects at every allocation, and the whole test suite runs every case twice, normally and under it. `--debug` prints allocation, free and collection counts when the run ends.
- **Coroutines.** Generators are paused frames of the VM and need no stack of their own. Each async task (`zoom think`) has its own C stack (Windows Fibers, POSIX `ucontext` with a guard page), which is why `wait_for` works anywhere in a body, and also why the depth available inside a task is smaller: a spawned task has about 900 KB. (With `--tree`, generators have their own 1 MB stacks as well.)
- **Numbers and text.** Integers are 64-bit with checked overflow; floats are doubles. Strings are UTF-8, indexed and counted by character, but case conversion and `is_alpha`-style checks are ASCII only, and `\xHH` means the code point U+00HH. The lexer treats every byte of 0x80 or above as part of an identifier.
- **Random.** `random` is a built-in xoshiro256** generator, so a seeded sequence is identical on Windows and Linux.
- **Platforms.** Windows 11 (gcc, UCRT64) is the main target, with an installer. Linux (Makefile, gcc and clang, ASan and UBSan runs, X11 gui) is tested on one Arch Linux VM; it has not been checked on real hardware yet. macOS, Wayland without XWayland and musl (`ucontext` is missing) are untested or unsupported.
- **Size of the suite.** Over a thousand golden programs (each run twice: normally and under `--gc-stress`), dozens of C unit programs, a runner self-check, and this documentation. See [`STATUS.md`](../../STATUS.md) for the current numbers.

A rough speed check: on the author's machine (AMD Ryzen 5 9600X, Windows 11), against Python 3.14.6, the 11 small benchmarks in `bench/` take Nyathon 1.2.0 between 0.43 times (a loop over global names, faster than Python) and 2.90 times (methods) as long as Python; start-up is faster than Python's (9.1 ms against 37.8 ms). Against 1.1.0's tree-walker on the same build (alternating runs) the bytecode VM is clearly faster on 10 of the 11 and level on `sort` (about 2 percent ahead, inside the noise); for example generators go from 4.69 s to 1.62 s and `fib` from 4.90 s to 2.99 s. Treat these as rough: run-to-run noise is usually 10 to 30 percent. Three of the 11 (lists and the two loops) beat Python; the rest do not yet; tuning the VM is the next step. The full table, the method and the causes are in [bench/RESULTS.md](../../bench/RESULTS.md).

## Limits and known issues

This is a summary; [`STATUS.md`](../../STATUS.md) is the full and current list.

**Language**

- Integers are 64-bit with no big integers; `int("1_000")` is rejected; floats from `1e15` up print as `1e+15`; float `round()` is slow.
- Recursion stops at 3000 calls by default (`--max-depth`); less inside a spawned task, and with `--tree` also inside generators.
- `isinstance` is exact. `(d?.a).b` gives void (parentheses do not end a `?.` chain). Tuples have no `+` or `*`. A range slice gives a list.
- Method hooks and clans: `elder` works only in a method of the clan that defines it; a decorated `born` that returns a non-function breaks instantiation; hooks look only at the clan chain.
- `adopt` works only at the top level of a file.
- Dict and set change detection while looping compares sizes only.
- `isinstance` is exact (`1` is not a float), while declared `float` types accept ints. Walrus can rebind a comprehension's own loop variable. Module-level `shoo x` then reading `x` says "declared but has no value yet".
- `map`, `filter`, `zip` and `enumerate` give a lazy iterator when any data argument is a generator, an `iter()` object, a file or an instance, and a list otherwise; `reversed` returns a list.
- Case conversion and `is_alpha`-style checks are ASCII-only, and the lexer treats every byte from 0x80 up as an identifier character (a pasted smart quote becomes a name). The `e` format spec ignores `,`.

**Library**

- `random.sample` with k close to n on a dense range uses about four times the memory of the old array. `gui.run` frame rates near 1000 fps come out coarse. On POSIX, reading an opened folder returns "".
- `regex` has no look-ahead, look-behind or back-references, and `\d \w \s` are ASCII-only. `random` is not cryptographically secure. `statistics` turns ints into floats. `time.local()` is limited for dates before 1970. Reading a big file is slow (per-byte reads).
- There is no network, database or threading support. The web and data libraries (`spider`, `silk`, `weave`, `hive`) are planned after 1.0.

**Async and generators**

- No async generators, async `for`/`with`, queues, locks, events or threads; a file read blocks the loop; no `wait_for` at the REPL top level. Abandoned generators run no cleanup (see above).

**Tooling and platform**

- The REPL has no history file on Windows and is checked only in tmux on Linux. On Windows, typing at a `meow` prompt in a real console (it reads through `ReadConsoleW`) was checked by hand in a Windows 11 VM on 2026-12-10, besides the piped-stdin tests.
- The VS Code extension in a real VS Code, the Windows installer from the zip and the Arch source zip were all checked by hand in virtual machines on 2026-12-10 (see `STATUS.md`); a look on a real Arch PC is optional and has not been done.
- `--check` lists up to 100 errors; past that some may be dropped, a broken `if`/`elif` header hides errors in its later clauses, and inside a clan only the first broken member line is reported. `--tokens --ast` dumps only tokens, and `--debug` prints nothing when the file has a syntax error.
- Linux: a `remove_dir` or `move` target ending in `/.` or `/..` is resolved through links, so `remove_dir("dirlink/.", recursive=awake)` removes the link's target tree (protected folders are still refused). `sudo make install` after `make CC=clang` rebuilds with gcc, and ASan logs show some `makecontext` noise.
- Linux and X11 are tested on one VM; other distributions, macOS and Wayland are not. X11 has a few small leftovers listed in `STATUS.md` (no `@im=none` retry, a 127-byte locale name, no `MappingNotify` drain, one expected X error line in the gui test log, no real input method tried).
- Multi-line `insist` messages are truncated in tracebacks; some `help()` text is English only.

If you find something that is not on this list, or an example here that disagrees with what you see, that is a bug in the docs or the interpreter and worth reporting.
