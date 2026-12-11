# Chapter 6: Testing

[Back to the contents](README.md) | [Previous: Chapter 5](05-errors.md) | [Next: Chapter 7, pipes and match](07-pipes-and-match.md)

Testing is part of the language's tooling: the `testing` module is built in and `nyathon --test` finds and runs your tests. There is nothing to install and no test class to inherit. Reference: [`testing`](../../reference/library/modules/testing.md).

## A test is a function that does not fail

A test is a function that does nothing when everything is fine and raises an error when something is wrong. You register it with `testing.test` (as a decorator, or with a name), check things with the `expect` functions, and call `testing.run()`, which runs every registered test and prints one line each plus a summary.

```nya
adopt testing

think double(n) => n * 2

@testing.test
think doubles():
    testing.expect_equal(double(4), 8)
    testing.expect_not_equal(double(1), 3)

testing.test("doubling zero", kitten(): testing.expect(double(0) == 0, "zero stays zero"))
testing.test("float sums", kitten(): testing.expect_close(0.1 + 0.2, 0.3))
testing.test("bad input is refused", kitten(): testing.expect_hiss(ValueError, kitten(): int("x")))
testing.run()
```
```output
PASS doubles
PASS doubling zero
PASS float sums
PASS bad input is refused
4 tests: 4 passed, 0 failed
```

The tools, all raising an `InsistError` with a readable message on failure:

| Call | Passes when |
|---|---|
| `testing.expect(cond, msg)` | `cond` is true |
| `testing.expect_equal(got, want)` | `got == want` |
| `testing.expect_not_equal(got, other)` | the two differ |
| `testing.expect_close(got, want, tol)` | the numbers differ by at most `tol` (default 1e-9); use it for floats |
| `testing.expect_hiss(ErrorType, fn)` | calling `fn()` raises that error type (or a child of it) |

## Reading a failure

A failing test prints `FAIL`, the message and the line, and keeps going. A test that crashes with some other error shows that error's type and message. `testing.run()` gives back `awake` only when nothing failed, and never ends the program itself.

```nya
adopt testing
think half(n) => n / 2
testing.test("half of 5", kitten(): testing.expect_equal(half(5), 2))
testing.test("crash", kitten(): int("cat"))
testing.test("fine", kitten(): testing.expect_equal(half(4), 2))
cat all_passed = testing.run()
purr(all_passed)
```
```output
FAIL half of 5
    expect_equal failed: got 2.5, want 2.
    example.nya:3
FAIL crash
    ValueError: Can't turn "cat" into an int.
    example.nya:4
PASS fine
3 tests: 1 passed, 2 failed
asleep
```

Notice the lesson in the first failure: `half(5)` is `2.5`, because `/` always gives a float. The test found a real surprise.

## Tests in files, run by `nyathon --test`

Put the tests of `pet.nya` in `test_pet.nya`, **next to it** (modules are found from the importing file's folder). Only files named `test_*.nya` are picked up.

```text
project/
    pet.nya
    test_pet.nya
```

```nya
# pet.nya
think double(n) => n * 2

think safe_div(a, b):
    if b == 0:
        hiss ValueError("no zero")
    bring_back a / b
```

```nya
# test_pet.nya
adopt testing
from pet adopt double, safe_div

@testing.test
think doubles():
    testing.expect_equal(double(4), 8)

@testing.test
think zero_is_refused():
    testing.expect_hiss(ValueError, kitten(): safe_div(1, 0))

@testing.test
think doubles_again():
    testing.expect_equal(double(2), 5)
```

Run one file, or a whole folder (it walks the sub-folders too, sorted by name):

```sh
nyathon --test test_pet.nya
```

```text
== test_pet.nya
PASS doubles
PASS zero_is_refused
FAIL doubles_again
    expect_equal failed: got 4, want 5.
    test_pet.nya:15
3 tests: 2 passed, 1 failed
Total: 1 file, 3 tests: 2 passed, 1 failed
```

The exit code is 0 when everything passed and 1 otherwise, so a script or a CI job can use it directly. `nyathon --test .` prints each file as `== ./test_pet.nya`, and says so plainly when it finds no test files (exit code 64). Each file runs in a fresh interpreter, so tests in one file cannot disturb another, and a file that does not even load counts as a failed file with its error shown.

Two details of test files. You never call `testing.run()` yourself: `--test` runs what you registered. And `is_main` is `asleep` under `--test`, so this idiom lets the same file also run on its own:

```nya
adopt testing
think double(n) => n * 2
testing.test("doubles", kitten(): testing.expect_equal(double(4), 8))
if is_main:
    testing.run()      # runs when you start this file; skipped under --test
```
```output
PASS doubles
1 test: 1 passed, 0 failed
```

(Running a test file directly without that last line runs nothing and prints nothing.)

## What to test

- **Pure functions and clans:** the easy wins. Give them inputs, compare outputs.
- **Errors:** `expect_hiss` makes "it must refuse this" a one-liner.
- **Files:** write to a throwaway place and clean up with `defer`, so a failing test leaves nothing behind:

```nya
adopt testing
adopt json
adopt filesystem
adopt path
adopt os

think check_round_trip():
    cat file = path.join(os.temp_dir(), "nyathon_tutorial_{os.pid()}.json")
    defer filesystem.delete(file)
    cat data = {"names": ["Mochi", "Cookie"], "visits": 3}
    json.write(file, data)
    testing.expect_equal(json.read(file), data)

testing.test("json round trip", check_round_trip)
testing.run()
```
```output
PASS json round trip
1 test: 1 passed, 0 failed
```

A habit that works well: write the test for a bug before fixing it, watch it fail with `--test`, fix the code, watch it pass. Chapter 8 ends with a test file for the café project.

## Exercises

1. Write a function `is_palindrome(text)` and four tests for it, including one for an empty string and one that uses `expect_hiss` (make it `hiss` a `TypeError` for anything that is not a string).
2. A float test `expect_equal(0.1 + 0.2, 0.3)` fails. Why, and which expect function fixes it?
3. In a scratch folder make `shapes.nya` and `test_shapes.nya`, and run `nyathon --test .`. What does the output look like when you break a function on purpose?

The answers are in [answers.md](answers.md).

[Next: Chapter 7, pipes and match](07-pipes-and-match.md)
