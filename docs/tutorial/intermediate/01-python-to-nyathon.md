# Chapter 1: From Python to Nyathon

[Back to the contents](README.md) | [Next: Chapter 2, clans and breeds](02-clans-and-breeds.md)

Nyathon looks like Python with different words: indentation blocks, `:` after headers, lists, dicts, comprehensions, slicing, `with`, decorators, generators. If you can read Python you can read most Nyathon on the first day. This chapter gives you the vocabulary swap, then the handful of places where the same-looking thing behaves differently. The rest of the tutorial covers what real programs need: clans, modules, files, errors, tests, pipes and `match`, and ends with a small project.

Everything here is run by the test suite, so what you read is what the interpreter does. The [syntax reference](../../reference/syntax.md) has one entry for every keyword and operator, and the [library reference](../../reference/library/index.md) covers the built-ins and modules; this tutorial links to them instead of repeating them.

## The commands

```sh
nyathon program.nya        # run a file (extra words become os.args)
nyathon                    # the REPL: try things line by line
nyathon --check file.nya   # list every syntax error and the static problems it can see, without running
nyathon --test folder      # run the tests (chapter 6)
nyathon -c 'purr(1 + 2)'   # run a snippet
```

In the REPL, `help(len)` and `help("keywords")` explain things on the spot. An uncaught error prints a `HISS!` block with a traceback and exits with 1 (2 for a syntax or static error found before running, 64 for wrong command-line use).

## Python to Nyathon

| Python | Nyathon | Notes |
|---|---|---|
| `def f(x):` | `think f(x):` | `think f(x) => x * 2` for a one-expression body |
| `return x` | `bring_back x` | `bring_back a, b` gives a tuple |
| `lambda x: x * 2` | `kitten(x): x * 2` | needs parentheses inside a bigger expression, except as a call argument, a list item or the right side of `cat x =` |
| `print(x)` | `purr(x)` | `sep=` and `end=` work as in Python |
| `input("? ")` | `meow("? ")` | gives `void` at the end of input |
| `True`, `False`, `None` | `awake`, `asleep`, `void` | |
| `x = 1` (first time) | `cat x = 1` | later `x = 2` is plain |
| `X = 1` (constant) | `fixed X = 1` | cannot be reassigned |
| `class Cat:` | `clan Cat:` | |
| `class Lion(Cat):` | `clan Lion(Cat):` | single inheritance |
| `self` | `myself` | never written in the parameter list |
| `__init__` | `born` | |
| `super().f()` | `elder.f()` | |
| `__str__` / `__repr__` | `to_string` | the one display hook |
| `__len__`, `__contains__`, `__call__` | `length`, `contains`, `call` | |
| `__iter__`, `__next__` | `iterate`, `next` | |
| `__enter__`, `__exit__` | `enter`, `leave` | used by `with` |
| `__eq__`, `__add__`, `__getitem__`, `__setitem__` | `operator ==`, `operator +`, `operator []`, `operator []=` | |
| `@staticmethod` | `@static` | |
| `@dataclass` | a clan with typed fields and no `born` | `cat x: int` |
| `enum.Enum` | `breed` | variants can carry fields |
| `pass`, `del d["k"]` | `nap`, `shoo d["k"]` | `shoo` also removes list items and names |
| `break`, `continue` | `scratch`, `leap` | both take a loop label: `for row in rows named grid:` ... `scratch grid` leaves the outer loop |
| `if not x:` | `unless x:` | `unless` may have an `else` |
| `while not x:` | `until x:` | |
| `for _ in range(3):` | `repeat 3:` | |
| `try` / `except E as e` / `finally` | `investigate` / `catch E as e` / `always` | |
| `raise E("m")`, `assert c, "m"` | `hiss E("m")`, `insist c, "m"` | a bare `hiss` re-raises |
| `global x`, `nonlocal x` | `pride x`, `outer x` | |
| `import m` | `adopt m` | `adopt m as n`, `adopt a.b` |
| `from m import a, b` | `from m adopt a, b` | `from m adopt *` takes all |
| `yield x`, `yield from` | `drop x`, `drop from` | |
| `async def` / `await` | `zoom think` / `wait_for` | not covered here |
| `f"{x:.2f}"` | `"{x:.2f}"` | every string interpolates |
| `if __name__ == "__main__":` | `if is_main:` | |
| `sys.argv` | `os.args` | without the script name |
| `a if a is not None else b` | `a ?? b` | only `void` counts |
| `s.strip()`, `s.startswith(p)` | `s.trim()`, `s.starts_with(p)` | also `ends_with`, `pad_left` |
| `range(1, 6)` | `1..5` | both ends included, see below |
| `unittest`, `pytest` | `testing`, `nyathon --test` | chapter 6 |

Same as in Python: `if`, `elif`, `else`, `while`, `for ... in`, `in`, `not in`, `and`, `or`, `not`, `is`, `with`, `as`, `from`, `match`/`case` (soft keywords). `unless`, `until` and `repeat` are Nyathon's own. If you type a Python word by habit, the interpreter tells you the Nyathon one:

```nya-error
def greet(name):
    return name
```
```output
HISS! SyntaxError: Nyathon uses 'think' instead of 'def'.

  File: example.nya
  Line: 1
  Column: 1

    1 | def greet(name):
      | ^^^
```

## Declare first with `cat`

The first time you use a name it must be introduced with `cat`. After that, plain `=` changes it. Assigning to a name that was never declared is an error, which turns typos into loud failures instead of silent new variables:

```nya-error
cat mood = "sleepy"
mod = "hungry"
```
```output
HISS! NameError: 'mod' was never declared.
  Did you mean 'mood'? To create a new variable, write: cat mod = ...

  File: example.nya
  Line: 2
  Column: 1

    2 | mod = "hungry"
      | ^^^
```

`cat x: int = 3` adds an optional type, checked at run time on every assignment.

## Scope: functions have it, blocks do not

Like Python, `if`, `for` and `while` blocks do not create a scope, so a name made inside one is visible after it. Functions do create one, and a `cat` inside a function is always a new local, even when a module-level name is the same. To change a module-level variable from a function say `pride name`; to change a variable of an enclosing function say `outer name`. Reading needs nothing.

```nya
cat total = 10
think shadow():
    cat total = 1          # a new local
    bring_back total
think bump():
    pride total            # the module-level one
    total += 5
if awake:
    cat inside_if = "still here"
for i in 1..3:
    cat last = i
shadow()
bump()
purr(total, inside_if, i, last)
```
```output
15 still here 3 3
```

Without `pride`, assigning to `total` inside a function is a `NameError` that tells you to write it. Closures capture variables, not values, as in Python: `[kitten(): i for i in 1..3]` all see the final `i`. One difference: a default value such as `bag = []` is evaluated again on every call, so the classic shared-mutable-default bug does not exist:

```nya
think add_to(item, bag = []):
    bag.append(item)
    bring_back bag
purr(add_to(1), add_to(2))
```
```output
[1] [2]
```

## Ranges: `1..5` includes the 5

`a..b` includes both ends, `a..<b` stops before `b` (that is Python's `range(a, b)`), and `range(n)` still means `0..<n`. A range counts **down** when the start is bigger, and `by` sets the step. The surprising case is an empty count: `1..n` with `n` zero is not empty.

```nya
purr(list(1..5), list(0..<3), list(range(3)), list(5..1), list(10..0 by -5))
cat n = 0
purr(list(1..n))              # counts down from 1 to 0!
purr(list(1..<n + 1))         # empty, as you wanted
purr(list(range(1, n + 1)))   # also empty
```
```output
[1, 2, 3, 4, 5] [0, 1, 2] [0, 1, 2] [5, 4, 3, 2, 1] [10, 5, 0]
[1, 0]
[]
[]
```

For "all items of a list" prefer `for x in items:`, or `0..<len(items)` when you need positions.

## Numbers, booleans and truthiness

`/` always gives a float, `//` rounds down and `%` takes the sign of the divisor, all as in Python. Ints are 64-bit: there are no big integers, and going past 2^63 is an `OverflowError` instead of silently growing. Booleans are **not** numbers: `awake == 1` is `asleep` and `awake + 1` is a `TypeError`.

```nya
purr(7 / 2, 7 // 2, -7 // 2, -7 % 3, 2 ** 62)
purr(awake == 1, 1 == 1.0, "1" == 1)
```
```output
3.5 3 -4 2 4611686018427387904
asleep awake asleep
```

```nya-error
purr(2 ** 63)
```
```output
HISS! OverflowError: Integer overflow in **.

  File: example.nya
  Line: 1
  Column: 8

    1 | purr(2 ** 63)
      |        ^^

  Traceback (most recent call last):
    example.nya:1  in <main>
```

Falsy values are `asleep`, `void`, `0`, `0.0`, `""` and empty lists, tuples, dicts and sets. Everything else is truthy, including `"0"`, `[0]` and every instance of a clan (even one with a `length` of zero; ask `len(x) == 0` when you mean that). `and` and `or` give back the deciding operand, like Python.

```nya
purr(bool(""), bool("0"), bool([]), bool([0]), bool(0.0), bool(void))
purr(0 or "default", "x" and "y", void ?? 0, 0 ?? 5)
```
```output
asleep awake asleep awake asleep asleep
default y 0 0
```

## Strings and collections

Every string interpolates: `"{name}"`, `"{price:.2f}"`, `"{x=}"`. There is no `f` prefix, so a literal brace is written `\{` or `{{`, or you use a raw string `r"..."` (handy for JSON text). Strings hold UTF-8 and are indexed by character. Method names follow a more English pattern than Python's (`trim`, `starts_with`, `pad_left`), and `sep.join(list)` and `list.join(sep)` both work. `help(str)` lists them all.

```nya
cat name = "Mochi"
purr("{name} has {len(name)} letters; {name.upper()}")
purr("{{braces}} and \{this}", r"{raw}")
purr("  cat ".trim(), "cat".starts_with("c"), ", ".join(["a", "b"]), ["a", "b"].join("+"))
```
```output
Mochi has 5 letters; MOCHI
{braces} and {this} {raw}
cat awake a, b a+b
```

Collections look like Python's, with a few changes of habit. `xs.sort()` sorts in place and gives back `void`; `xs.sorted()` and `sorted(xs)` give a new list. `d.keys()`, `d.values()` and `d.items()` give lists, not views. `d["missing"]` is a `KeyError` with a "did you mean" hint, and `d.get("missing", 0)` is the safe read. Comprehensions, slices, unpacking (`cat first, *rest = xs`), `{**a, "k": 1}` and `[*xs, 4]` all work as you expect.

```nya
cat xs = [3, 1, 2]
purr(xs.sort(), xs, sorted(xs, reverse=awake))
cat ages = {"Mochi": 3, "Cookie": 5}
purr(ages.keys(), ages.get("Tom", 0), {k: v + 1 for k, v in ages.items()})
cat first, *rest = xs
purr(first, rest, xs[::-1], [x * x for x in xs if x > 1])
```
```output
void [1, 2, 3] [3, 2, 1]
["Mochi", "Cookie"] 0 {"Mochi": 4, "Cookie": 6}
1 [2, 3] [3, 2, 1] [4, 9]
```

## Equality and comparison

`==` compares contents for lists, dicts, sets and tuples, and a clan can define `operator ==`. `is` asks whether two names are the very same object, and is mostly used as `x is void`. Ordering values of unrelated types (`1 < "a"`) is a `TypeError`, as in Python 3.

```nya
cat a = [1, 2]
cat b = [1, 2]
purr(a == b, a is b, a is a, (1, 2) == (1, 2), {"k": 1} == {"k": 1})
```
```output
awake asleep awake awake awake
```

## Exercises

1. Translate this Python into Nyathon and run it (`evens_doubled(6)` should print `[20, 40, 60]`):

   ```text
   def evens_doubled(limit):
       result = []
       for n in range(1, limit + 1):
           if n % 2 == 0:
               result.append(n)
       return [n * 10 for n in result]
   ```
2. A program should print the numbers from 1 to `n`, and print nothing when `n` is 0. Write it with `..<` and then with `range`, and show that `1..n` is wrong for `n = 0`.
3. Write a function `counter()` that returns another function; each call of the inner function gives 1, 2, 3, ... (use `outer`).

The answers are in [answers.md](answers.md).

[Next: Chapter 2, clans and breeds](02-clans-and-breeds.md)
