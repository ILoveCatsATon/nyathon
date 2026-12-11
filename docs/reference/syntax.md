# Nyathon syntax reference

Every keyword and every operator of Nyathon, with its rule and one example that really runs. The standard library (functions, types, modules) is in [the library reference](library/index.md). This page is the language itself.

Contents: [Lexical structure](#lexical-structure), [Statements](#statements), [Expressions and operators](#expressions-and-operators), [Functions](#functions), [Clans and breeds](#clans-and-breeds), [Errors](#errors), [Modules](#modules), [Generators](#generators), [Async](#async), [Soft keywords](#soft-keywords).

## Lexical structure

### Comments

`#` starts a comment that runs to the end of the line. `#=` starts a block comment that ends at `=#`; block comments nest. A first line such as `#!/usr/bin/env nyathon` is an ordinary comment.

```nya
# a line comment
cat a = 1  # after code
#= a block comment
   #= nested =#
   still a comment
=#
purr(a)
```
```output
1
```

### Indentation and lines

A block starts after a line that ends with `:` and is indented deeper than that line. Use spaces; mixing tabs and spaces in one file is a SyntaxError. A one-line block may follow the colon. A line continues when a bracket is still open, when it ends with `\`, or when the next line starts with `|>` or `.name`. Several statements fit on one line with `;`.

```nya
cat total = 1 + \
    2
cat xs = [
    1,
    2,
]
if total == 3: purr("three"); purr(len(xs))
cat words = ["b", "a"]
    .sorted()
purr(words)
```
```output
three
2
["a", "b"]
```

### Names

A name starts with a letter or `_` and continues with letters, digits and `_` (letters from any language are fine). The reserved words below can never be names. Keywords are allowed after a dot (`"ab".repeat(3)`).

```nya-error
cat cat = 1
```
```output
HISS! SyntaxError: 'cat' is a keyword, so it can't be a variable name. Try 'kitty'.

  File: example.nya
  Line: 1
  Column: 5

    1 | cat cat = 1
      |     ^^^
```

### Numbers

Whole numbers are 64-bit ints and overflow is an `OverflowError`. Write them in decimal, `0x` hex, `0o` octal or `0b` binary, with `_` between digits. A float has a point or an exponent: `1.5`, `.5`, `1e-3`. `1..5` is a range, never the float `1.`.

```nya
purr(1_000, 0xFF, 0o17, 0b101)
purr(1.5, .5, 1e-3)
purr(list(1..3))
```
```output
1000 255 15 5
1.5 0.5 0.001
[1, 2, 3]
```

### Strings

A string is written with `"..."` or `'...'` (both the same), or `"""..."""` / `'''...'''` across several lines. Escapes: `\n \t \\ \" \' \x41 \u{1F431}`. A prefix `r` makes a raw string (no escapes, no interpolation). Strings hold UTF-8 text and are indexed by character.

```nya
purr("tab\there", 'single', "\x41\u{1F431}")
purr(r"C:\no\{interp}")
cat poem = """
roses are red
"""
purr(len(poem))
```
```output
tab	here single A🐱
C:\no\{interp}
15
```

### Interpolation

Every normal string fills in `{expression}` with the value. `{x:spec}` formats it (`.2f`, `>5`, ...), `{x=}` prints `x=value`, and `{{` and `}}` give literal braces. Use a raw string (or doubled braces) for text that contains braces, such as JSON.

```nya
cat name = "Mochi"
cat price = 3.14159
purr("Hi, {name}! {price:.2f} {price=} {{braces}} {1 + 2}")
```
```output
Hi, Mochi! 3.14 price=3.14159 {braces} 3
```

## Statements

### `cat`

Declares a variable. The first use of a name must be a `cat`; after that a plain `=` changes it. `cat a, b = 1, 2` declares several. A type after the name is checked when the value is stored. `cat` on a name already in the same scope rebinds it. Blocks (`if`, loops) do not create scopes.

```nya
cat name = "Mochi"
cat age: int = 3
cat a, b = 1, 2
age = age + 1
a, b = b, a
purr(name, age, a, b)
```
```output
Mochi 4 2 1
```

Assigning a name that was never declared is an error, which catches typos:

```nya-error
cat name = "Mochi"
nmae = 5
```
```output
HISS! NameError: 'nmae' was never declared.
  Did you mean 'name'? To create a new variable, write: cat nmae = ...

  File: example.nya
  Line: 2
  Column: 1

    2 | nmae = 5
      | ^^^^
```

### `fixed`

Declares a constant: the name can never be given a new value (the contents of a fixed list can still change).

```nya-error
fixed LIVES = 9
LIVES = 8
```
```output
HISS! TypeError: 'LIVES' is fixed and can't be changed.

  File: example.nya
  Line: 2
  Column: 1

    2 | LIVES = 8
      | ^^^^^
```

### `if`

Runs a block when the condition is true. A trailing `if` after a statement (`purr("hi") if loud`) runs that statement only when the condition holds; it has no `else` and works only for a whole statement. `expr if cond else other` is the ternary expression.

```nya
cat age = 15
if age >= 18:
    purr("adult")
elif age >= 13:
    purr("teenager")
else:
    purr("kitten")
cat size = "big" if age > 5 else "small"
purr(size)
purr("loud") if age > 10
```
```output
teenager
big
loud
```

### `elif`

Asks another question when the `if` before it was not true. Only the first block whose condition holds runs. It needs an `if` right before it at the same indentation.

```nya
cat n = 5
if n < 3:
    purr("small")
elif n < 10:
    purr("medium")
elif n < 100:
    purr("large")
```
```output
medium
```

### `else`

The block that runs when no condition above it held. It follows an `if`, `elif` or `unless` block. (`catch` and `always` have their own place in an `investigate` block.)

```nya
cat fed = asleep
if fed:
    purr("purring")
else:
    purr("hungry")
```
```output
hungry
```

### `unless`

`unless x:` means `if not x:`, and may have an `else`. As a trailing form, `bring_back void unless valid` and `purr("x") unless quiet` skip the statement when the condition holds.

```nya
cat mood = "happy"
unless mood == "sad":
    purr("all fine")
else:
    purr("hug")
```
```output
all fine
```

### `while`

Repeats a block as long as the condition is true; it is checked before every round.

```nya
cat n = 3
while n > 0:
    purr(n)
    n -= 1
```
```output
3
2
1
```

### `until`

`until x:` repeats until the condition becomes true; it is `while not x:`.

```nya
cat n = 0
until n == 3:
    n += 1
    purr("tick", n)
```
```output
tick 1
tick 2
tick 3
```

### `for`

Goes through a list, str, tuple, set, dict, range, file or generator one item at a time. Several names unpack each item (`for i, toy in enumerate(toys)`). `1..3` includes both ends; `0..<3` stops before 3; `by` sets a step. A loop does not create a scope.

```nya
for i in 1..3:
    purr(i)
for i, ch in enumerate("hi"):
    purr(i, ch)
for key, value in {"a": 1}.items():
    purr(key, value)
```
```output
1
2
3
0 h
1 i
a 1
```

### `in`

In a `for` loop it comes before the thing to loop over. As an operator, `x in c` asks whether `x` is an item of a list, str (substring), tuple, set, range, or a key of a dict. `x not in c` is the opposite.

```nya
purr(2 in [1, 2, 3], "z" in "cat", 5 not in [1, 2], "a" in {"a": 1})
```
```output
awake asleep awake awake
```

### `repeat`

`repeat 3:` runs the block three times; the count is an expression and a negative count is a ValueError. A plain `repeat:` runs forever until `scratch`.

```nya
repeat 2:
    purr("meow")
repeat:
    purr("once")
    scratch
```
```output
meow
meow
once
```

### `scratch`

Leaves the loop it is in. With a loop label (`scratch rows`) it leaves that outer loop. `scratch if x` is the one-line form. Outside a loop it is a SyntaxError.

```nya
for i in 1..10:
    scratch if i == 3
    purr(i)
```
```output
1
2
```

### `leap`

Skips the rest of this round and starts the next one. It also takes a loop label.

```nya
for i in 1..5:
    leap if i % 2 == 0
    purr(i)
```
```output
1
3
5
```

### `nap`

Does nothing. A block cannot be empty, so `nap` holds its place.

```nya
think todo():
    nap
purr(todo())
```
```output
void
```

### `pride`

Lets a function change a module-level variable. Without it, assigning to such a name inside a function is a NameError.

```nya
cat total = 0
think add(k):
    pride total
    total += k
add(5)
add(2)
purr(total)
```
```output
7
```

### `outer`

Lets an inner function change a variable of the function around it. Reading an outer variable needs nothing. The name must belong to an enclosing function.

```nya
think count():
    cat n = 0
    think step():
        outer n
        n += 1
    step()
    step()
    bring_back n
purr(count())
```
```output
2
```

### `shoo`

Removes a dict key, a list item, or a variable (using the variable afterwards is a NameError).

```nya
cat d = {"a": 1, "b": 2}
shoo d["a"]
cat xs = [1, 2, 3]
shoo xs[0]
purr(d, xs)
```
```output
{"b": 2} [2, 3]
```

### `defer`

Plans an expression to run when the function ends, however it ends. Several defers run last-planned-first.

```nya
think bye():
    defer purr("one")
    defer purr("two")
    purr("body")
bye()
```
```output
body
two
one
```

### `with`

Opens something, runs the block, and closes it however the block ends. The thing needs `enter` and `leave` methods (a file has them). `as` names what `enter` gives back; several items are separated by commas.

```nya
clan Door:
    think enter():
        purr("opened")
        bring_back myself
    think leave(err):
        purr("closed")
with Door() as d:
    purr("inside")
```
```output
opened
inside
closed
```

### `insist`

Checks a condition and raises an `InsistError` when it is false. The message after the comma is optional.

```nya-error
think check(n):
    insist n > 0, "n must be positive"
    bring_back n
check(-1)
```
```output
HISS! InsistError: n must be positive

  File: example.nya
  Line: 2
  Column: 5

    2 |     insist n > 0, "n must be positive"
      |     ^^^^^^

  Traceback (most recent call last):
    example.nya:4  in <main>
    example.nya:2  in check()
```

## Expressions and operators

Precedence from the loosest binding to the tightest. Operators on one line bind equally.

1. `kitten(...)`: lambda
2. `:=` (right)
3. `a if c else b` (right)
4. `or`
5. `and`
6. `not`
7. `==  !=  <  >  <=  >=  in  not in  is  is not` (chained: `1 < x < 10`)
8. `|>`
9. `??` (right)
10. `..  ..<` with `by` (no chaining)
11. `|`
12. `^`
13. `&`
14. `<<  >>`
15. `+  -`
16. `*  /  //  %`
17. unary `-  +  ~`
18. `**` (right; `-2 ** 2` is `-4`)
19. `wait_for`
20. call, index, slice, `.`, `?.`, `?[`

So `a + b |> f` is `f(a + b)`, and `1..n + 1` is `1..(n + 1)`.

### `and`

True when both sides are true. It stops early and gives back the deciding side.

```nya
purr(awake and asleep, 3 > 1 and 2 > 1)
purr(0 and "never", "x" and "y")
```
```output
asleep awake
0 y
```

### `or`

True when at least one side is true; it stops early and gives back the deciding side.

```nya
purr(awake or asleep, 1 > 2 or 2 > 3)
purr("" or "default")
```
```output
awake asleep
default
```

### `not`

Turns true into false and the other way round. Falsy values are `asleep`, `void`, `0`, `0.0`, `""` and empty collections; everything else is truthy. `not in` and `is not` are the opposite of `in` and `is`.

```nya
purr(not awake, not 5 > 10, not [])
```
```output
asleep awake awake
```

### `is`

Asks whether two names are the very same thing; mostly used to test for `void`. `==` asks whether two things are equal. `is not` is the opposite.

```nya
cat x = void
purr(x is void, x is not void, [1] == [1], [1] is [1])
```
```output
awake asleep awake asleep
```

### `awake`

The yes value, true. Comparisons give `awake` or `asleep`. Bools are not numbers: `awake == 1` is `asleep` and `awake + 1` is a TypeError.

```nya
purr(5 > 3, type(awake), bool("hi"))
```
```output
awake <type bool> awake
```

### `asleep`

The no value, false.

```nya
purr(5 < 3, bool(0), bool([]))
```
```output
asleep asleep asleep
```

### `void`

The value that means nothing is here (null). A function with no `bring_back` gives it. `a ?? b` picks `b` when `a` is `void`; `a?.name` gives `void` instead of an error when `a` is `void`.

```nya
cat pet = void
purr(type(void), void ?? "stranger", pet?.name)
```
```output
<type void> stranger void
```

### `+`

Adds numbers, joins strs, lists and tuples. Unary `+` returns its number.

```nya
purr(1 + 2, "a" + "b", [1] + [2], +3)
```
```output
3 ab [1, 2] 3
```

### `-`

Subtracts numbers (and sets); unary `-` negates.

```nya
purr(5 - 3, -4, {1, 2} - {2})
```
```output
2 -4 {1}
```

### `*`

Multiplies numbers; a str or list times an int repeats it. In a parameter list or a call, `*` packs or spreads positional values (see [Functions](#functions)).

```nya
purr(3 * 4, "ab" * 2, [0] * 3)
```
```output
12 abab [0, 0, 0]
```

### `/`

Division always gives a float. Dividing by zero is a ZeroDivisionError.

```nya
purr(7 / 2, 6 / 3)
```
```output
3.5 2.0
```

### `//`

Floor division: rounds down.

```nya
purr(7 // 2, -7 // 2)
```
```output
3 -4
```

### `%`

Remainder; the result has the sign of the divisor.

```nya
purr(7 % 3, -7 % 3)
```
```output
1 2
```

### `**`

Power; right-associative, and binds tighter than unary minus on its left (`-2 ** 2` is `-4`). A negative exponent gives a float. In a parameter list or call, `**` packs or spreads keyword arguments.

```nya
purr(2 ** 10, 2 ** 3 ** 2, -2 ** 2, 2 ** -1)
```
```output
1024 512 -4 0.5
```

### `==`

Equal. Built-in collections compare by content; different types are simply not equal (`1 == 1.0` is true). A clan can define `operator ==`.

```nya
purr([1, 2] == [1, 2], 1 == 1.0, "1" == 1)
```
```output
awake awake asleep
```

### `!=`

Not equal; the opposite of `==`.

```nya
purr(1 != 2, "a" != "a")
```
```output
awake asleep
```

### `<`

Less than. Comparisons chain: `1 < x < 10` means `1 < x and x < 10`. Ordering unrelated types is a TypeError.

```nya
cat x = 5
purr(1 < x < 10, 3 < 2)
```
```output
awake asleep
```

### `>`

Greater than.

```nya
purr(3 > 2, "b" > "a")
```
```output
awake awake
```

### `<=`

Less than or equal.

```nya
purr(2 <= 2, 3 <= 2)
```
```output
awake asleep
```

### `>=`

Greater than or equal.

```nya
purr(2 >= 2, 1 >= 2)
```
```output
awake asleep
```

### `&`

Bitwise and of ints; also the intersection of sets.

```nya
purr(5 & 3, {1, 2} & {2, 3})
```
```output
1 {2}
```

### `|`

Bitwise or of ints; the union of sets. In a type, `int | str` means either; in a `case` or `catch` it separates alternatives.

```nya
purr(5 | 3, {1} | {2})
```
```output
7 {1, 2}
```

### `^`

Bitwise exclusive or of ints; the symmetric difference of sets.

```nya
purr(5 ^ 3, {1, 2} ^ {2, 3})
```
```output
6 {1, 3}
```

### `~`

Bitwise not of an int: `~x` is `-x - 1`.

```nya
purr(~5, ~0)
```
```output
-6 -1
```

### `<<`

Shifts the bits of an int left; a negative count is a ValueError.

```nya
purr(1 << 4)
```
```output
16
```

### `>>`

Shifts the bits of an int right.

```nya
purr(256 >> 2)
```
```output
64
```

### `=`

Assigns. Also gives a default to a parameter, names an argument in a call (`greet(greeting = "Hi")`), and sets the value in `cat`, `fixed` and breed variants (`SLEEPY = "zzz"`). `a, b = b, a` swaps; `cat [first, *rest] = xs` and `cat {name, age} = pet` destructure.

```nya
cat xs = [1, 2, 3]
cat [first, *rest] = xs
cat pet = {"name": "Mochi", "age": 3}
cat {name, age} = pet
purr(first, rest, name, age)
```
```output
1 [2, 3] Mochi 3
```

### `+=`

Adds to a variable, item or field in place: `x += 1` is `x = x + 1`. All the augmented forms below work the same way for their operator.

```nya
cat n = 1
n += 4
purr(n)
```
```output
5
```

### `-=`

Subtracts from a variable, item or field in place: `x -= 1` is `x = x - 1`.

```nya
cat n = 10
n -= 3
purr(n)
```
```output
7
```

### `*=`

Multiplies a variable, item or field in place: `x *= 2` is `x = x * 2`.

```nya
cat n = 3
n *= 4
purr(n)
```
```output
12
```

### `/=`

Divides a variable, item or field in place: `x /= 2` is `x = x / 2` (the result is a decimal number).

```nya
cat n = 9
n /= 2
purr(n)
```
```output
4.5
```

### `//=`

Divides and rounds down in place: `x //= 2` is `x = x // 2`.

```nya
cat n = 9
n //= 2
purr(n)
```
```output
4
```

### `%=`

Keeps the remainder in place: `x %= 4` is `x = x % 4`.

```nya
cat n = 9
n %= 4
purr(n)
```
```output
1
```

### `**=`

Raises to a power in place: `x **= 2` is `x = x ** 2`.

```nya
cat n = 3
n **= 2
purr(n)
```
```output
9
```

### `&=`

Bitwise and, in place: `x &= 3` is `x = x & 3`.

```nya
cat n = 6
n &= 3
purr(n)
```
```output
2
```

### `|=`

Bitwise or, in place: `x |= 1` is `x = x | 1`.

```nya
cat n = 4
n |= 1
purr(n)
```
```output
5
```

### `^=`

Bitwise exclusive or, in place: `x ^= 3` is `x = x ^ 3`.

```nya
cat n = 6
n ^= 3
purr(n)
```
```output
5
```

### `<<=`

Shifts the bits left in place: `x <<= 3` is `x = x << 3`.

```nya
cat n = 1
n <<= 3
purr(n)
```
```output
8
```

### `>>=`

Shifts the bits right in place: `x >>= 2` is `x = x >> 2`.

```nya
cat n = 16
n >>= 2
purr(n)
```
```output
4
```

### `??=`

Gives a variable a value only when it is `void` now.

```nya
cat nick = void
nick ??= "kit"
nick ??= "other"
purr(nick)
```
```output
kit
```

### `:=`

The walrus: assigns inside an expression and gives the value. Handy in a loop condition.

```nya
cat xs = [3, 1, 2]
if (n := len(xs)) > 2:
    purr("long:", n)
```
```output
long: 3
```

### `??`

Void-coalescing: `a ?? b` is `a` unless `a` is `void`, then `b` (only `void` counts, `0` and `""` stay). Right-associative.

```nya
purr(void ?? "stranger", 0 ?? 5, [] ?? [1])
```
```output
stranger 0 []
```

### `?.`

Optional chaining: `a?.name` is `void` when `a` is `void`, otherwise `a.name`; the rest of the chain is skipped too.

```nya
clan Pet:
    think born(name):
        myself.name = name
cat p = Pet("Tom")
cat q = void
purr(p?.name, q?.name, q?.name.upper())
```
```output
Tom void void
```

### `?[`

Optional indexing: `d?["key"]` is `void` when `d` is `void`.

```nya
cat d = {"k": 1}
cat nothing = void
purr(d?["k"], nothing?["k"])
```
```output
1 void
```

### `|>`

Pipeline: `x |> f` is `f(x)`. `x |> f(a, _)` puts `x` where `_` is; without `_`, `x |> f(a)` is `f(x, a)`. A line starting with `|>` continues the line before.

```nya
cat result = [1, -2, 3]
    |> filter(kitten(n): n > 0, _)
    |> map(kitten(n): n * 10, _)
    |> list
    |> sum
purr(result)
```
```output
40
```

### `..`

A range that includes both ends: `1..5` is 1, 2, 3, 4, 5. It counts down when the start is bigger, `by` sets the step, and ranges support `in`, `len`, indexing and loops.

```nya
purr(list(1..5), list(10..0 by -5), 3 in 1..5, len(1..5))
```
```output
[1, 2, 3, 4, 5] [10, 5, 0] awake 5
```

### `..<`

A range that stops before the end: `0..<3` is 0, 1, 2.

```nya
purr(list(0..<3), list(0..<10 by 4))
```
```output
[0, 1, 2] [0, 4, 8]
```

### `.`

Reads an attribute, field or method (`pet.name`, `"abc".upper()`), or a module member (`math.pi`). A line starting with `.name` continues the line before, for chains.

```nya
cat names = ["b", "a", "c"]
    .sorted()
purr(names, "abc".upper())
```
```output
["a", "b", "c"] ABC
```

### `(` `)`

Group an expression, call a function, or write a tuple (`(1,)` has one item, `()` none). Inside them a line may break freely.

```nya
purr((1 + 2) * 3, len("abc"), (1, 2), (1,))
```
```output
9 3 (1, 2) (1,)
```

### `[` `]`

A list display `[1, 2]`, indexing `xs[0]` and `xs[-1]`, and slicing `xs[1:3]`, `xs[::-1]`. In a type, `list[int]` gives generic arguments (only the outer type is checked).

```nya
cat xs = [10, 20, 30, 40]
purr(xs[0], xs[-1], xs[1:3], xs[::-1])
```
```output
10 40 [20, 30] [40, 30, 20, 10]
```

### `{` `}`

A dict `{"a": 1}` (keeps insertion order), a set `{1, 2}` (an empty set is `set()`, `{}` is an empty dict), dict destructuring `cat {name} = pet`, and the fields of an interpolation `"{x}"`. `{**a, "k": 1}` and `[*xs, 4]` spread.

```nya
cat base = {"a": 1}
cat more = {**base, "b": 2}
cat xs = [*[1, 2], 3]
purr(more, xs, {1, 2, 2}, {})
```
```output
{"a": 1, "b": 2} [1, 2, 3] {1, 2} {}
```

### `,`

Separates items, arguments, parameters and targets. A trailing comma is allowed. `1,` makes a one-item tuple.

```nya
cat t = 1, 2
purr(t, len([1, 2, ]))
```
```output
(1, 2) 2
```

### `:`

Starts a block after a header line, separates a dict key from its value, marks slices, introduces a type annotation, and a format spec in an interpolation.

```nya
cat d = {"k": 1}
cat n: int = 4
purr(d, n, [1, 2, 3][1:], "{n:03d}")
```
```output
{"k": 1} 4 [2, 3] 004
```

### `;`

Separates statements on one line.

```nya
cat a = 1; cat b = 2; purr(a + b)
```
```output
3
```

### `@`

Starts a decorator line before a `think` or `clan`. See [Decorators](#decorators).

```nya
think shout(fn):
    think wrapper(x) => fn(x).upper()
    bring_back wrapper
@shout
think greet(name) => "hi {name}"
purr(greet("mochi"))
```
```output
HI MOCHI
```

### `->`

Declares the return type of a function; it is checked at run time.

```nya
think area(w: float, h: float) -> float:
    bring_back w * h
purr(area(2.0, 3.0))
```
```output
6.0
```

### `=>`

Gives a function a one-expression body (`think square(x) => x * x`), and separates a `case` from its value in an expression-form `match`.

```nya
think square(x) => x * x
cat label = match 2:
    case 1 => "one"
    case 2 => "two"
    case _ => "many"
purr(square(5), label)
```
```output
25 two
```

### `?`

After a type it means "that type or `void`": `str?`.

```nya
cat nick: str? = void
nick = "kit"
purr(nick)
```
```output
kit
```

## Functions

### `think`

Makes a function. After the name come the parameters; a parameter can have a type and a default (`name: str = "x"`), and defaults are evaluated on every call. `*rest` collects extra positional arguments, `**opts` extra keyword arguments, and parameters after a bare `*` can only be given by name. Call with positional arguments, then `name = value`. `*xs` and `**d` spread into a call. A function must be defined before it runs (no hoisting). A `"""string"""` on the first line is its help note. Recursion deeper than 3000 calls is a RecursionError.

```nya
think hello(name, greeting = "Hello"):
    bring_back "{greeting}, {name}!"
think total(*nums, **options):
    bring_back sum(nums) + len(options)
think connect(host, *, port = 80):
    bring_back "{host}:{port}"
purr(hello("Mochi"), hello("Mochi", greeting = "Hi"))
purr(total(1, 2, 3, scale = 2), connect("x", port = 8080))
cat args = [4, 5]
purr(total(*args))
```
```output
Hello, Mochi! Hi, Mochi!
7 x:8080
9
```

A wrong number of arguments is a TypeError:

```nya-error
think hello(name):
    bring_back name
hello()
```
```output
HISS! TypeError: hello() is missing argument 'name'.

  File: example.nya
  Line: 3
  Column: 1

    3 | hello()
      | ^^^^^

  Traceback (most recent call last):
    example.nya:3  in <main>
```

### `kitten`

A small anonymous function on one line: `kitten(x): x * 2`. It takes the same parameters as `think` and its body is one expression.

```nya
cat double = kitten(x): x * 2
purr(double(4), list(map(kitten(n): n + 1, [1, 2])))
```
```output
8 [2, 3]
```

### `bring_back`

Hands a value back and ends the function. `bring_back a, b` gives a tuple. A function that never reaches one gives `void`. A trailing `if` or `unless` works too. Outside a function it is a SyntaxError.

```nya
think add(a, b):
    bring_back a + b
think pair():
    bring_back 1, 2
think nothing():
    purr("hi")
purr(add(2, 3), pair(), nothing())
```
```output
hi
5 (1, 2) void
```

### `as`

Gives something another name: `adopt math as m`, `from math adopt sqrt as root`, `catch ValueError as e`, `with open(f) as h`, and `case [x, y] as pair`.

```nya
from math adopt sqrt as root
purr(root(25))
investigate:
    purr(1 / 0)
catch ZeroDivisionError as e:
    purr(e.message)
```
```output
5.0
Division by zero.
```

### Decorators

`@name` on the line above a `think` or `clan` passes it through the function `name` and binds the result. `@name(args)` calls `name(args)` first. In a clan body `@static`, `@property` and `@name.setter` are built in (see [`clan`](#clan)).

```nya
think twice(fn):
    think wrapper(*args):
        fn(*args)
        bring_back fn(*args)
    bring_back wrapper
@twice
think say(x):
    purr("say", x)
    bring_back x
purr(say(1))
```
```output
say 1
say 1
1
```

## Clans and breeds

### `clan`

Makes a new kind of thing (a class). `cat x = v` is an attribute shared by the clan; `cat x: T` is a typed field each one holds (with `= v` a default); `think` lines are methods. `born` runs when one is made. A clan with only typed fields and no `born` gets a constructor and a display for free, and compares field by field. `clan Lion(Cat):` makes a child with everything Cat has (single inheritance). `@static` makes a method that takes no `myself`; `@property` makes a method read like a field. Hooks a clan can define: `born`, `to_string`, `length` (for `len`), `contains` (`in`), `iterate`/`next` (looping), `call` (calling the object), `enter`/`leave` (`with`), `hash`, and `think operator`. Errors are clans that inherit from `Error`.

```nya
clan Cat:
    cat species = "Felis catus"
    think born(name, lives = 9):
        myself.name = name
        myself.lives = lives
    think speak() => "{myself.name} says meow"
    @static
    think kinds() => ["house", "wild"]
    @property
    think nine_lives() => myself.lives == 9
clan Point:
    cat x: int
    cat y: int = 0
cat c = Cat("Tom")
purr(c.speak(), Cat.species, Cat.kinds(), c.nine_lives)
purr(Point(3, 4), Point(3) == Point(3, 0))
```
```output
Tom says meow Felis catus ["house", "wild"] awake
Point(x=3, y=4) awake
```

### `myself`

The thing a method is working on (other languages say `self`). It is always there inside a method; never list it as a parameter (a Python habit that gets a helpful SyntaxError). Outside a clan's methods it is a SyntaxError.

```nya
clan Counter:
    cat count = 0
    think bump():
        myself.count += 1
        bring_back myself.count
cat c = Counter()
purr(c.bump(), c.bump())
```
```output
1 2
```

### `elder`

Calls a method of the parent clan: `elder.born(name)`. It works directly inside a method (not in a function nested inside it).

```nya
clan Cat:
    think speak():
        bring_back "meow"
clan Lion(Cat):
    think speak():
        bring_back elder.speak() + " (loudly)"
purr(Lion().speak())
```
```output
meow (loudly)
```

### `breed`

Makes a fixed set of named choices (an enum). One variant per line: `NAME`, `NAME = value`, `NAME(field, ...)`. Variants without a value count up from 0 (or from the previous int value). Every variant has `.name` and `.value`; looping over the breed gives its variants; variants with fields are made by calling them, and `match` takes them apart.

```nya
breed Mood:
    HAPPY
    SLEEPY = "zzz"
breed Shape:
    Circle(radius)
    Rect(w, h)
purr(Mood.SLEEPY.value, Mood.HAPPY.name, Mood.HAPPY.value)
for m in Mood:
    purr(m.name)
match Shape.Rect(2, 3):
    case Shape.Circle(r):
        purr("round", r)
    case Shape.Rect(w, h):
        purr("box", w * h)
```
```output
zzz HAPPY 0
HAPPY
SLEEPY
box 6
```

### `operator`

Soft keyword (see [Soft keywords](#soft-keywords)): after `think` inside a clan it overloads an operator. The ones you can set are `+ - * / // % ** == < [] []=` and unary `-`; `!=`, `>`, `<=` and `>=` come from `==` and `<`. `to_string` says how `purr` shows the thing.

```nya
clan Vec:
    cat x: int
    cat y: int
    think operator +(o):
        bring_back Vec(myself.x + o.x, myself.y + o.y)
    think to_string() => "({myself.x}, {myself.y})"
purr(Vec(1, 2) + Vec(3, 4))
```
```output
(4, 6)
```

## Errors

### `investigate`

Tries a block and lets you deal with an error instead of stopping. It needs at least one `catch` or an `always`.

```nya
investigate:
    purr(int("abc"))
catch ValueError as e:
    purr("oops:", e.message)
always:
    purr("done")
```
```output
oops: Can't turn "abc" into an int.
done
```

### `catch`

Handles an error from the `investigate` block above it. Name the error type, or several with `|` (`catch TypeError | KeyError`), and `as e` keeps the error (`e.message`). A `catch` with no type takes any error. A bare `hiss` inside a catch raises the same error again.

```nya
investigate:
    purr([1][5])
catch IndexError | KeyError as e:
    purr("caught:", e.message)
```
```output
caught: Index 5 is out of range for a list of length 1.
```

### `always`

Runs its block at the end of an `investigate`, with or without an error.

```nya
investigate:
    purr("working")
always:
    purr("cleaning up")
```
```output
working
cleaning up
```

### `hiss`

Raises an error: `hiss ValueError("too much")`. Your own errors are clans from `Error`. A lone `hiss` inside a `catch` raises the caught error again. Built-in errors: `Error` (the base), `SyntaxError`, `NameError`, `TypeError`, `ValueError`, `IndexError`, `KeyError`, `AttributeError`, `ZeroDivisionError`, `OverflowError`, `RecursionError`, `ImportError`, `FileError`, `InsistError`, `MatchError`, `StopIteration`, and the ones modules add; see [the errors page](library/errors.md).

```nya
clan Hairball(Error):
    nap
think pour(ml):
    if ml > 100:
        hiss ValueError("too much")
    bring_back ml
investigate:
    pour(500)
catch ValueError as e:
    purr(e.message)
investigate:
    hiss Hairball("cough")
catch Hairball as e:
    purr("got a hairball:", e.message)
```
```output
too much
got a hairball: cough
```

An uncaught error ends the program with a traceback and exit code 1:

```nya-error
hiss ValueError("too much")
```
```output
HISS! ValueError: too much

  File: example.nya
  Line: 1
  Column: 1

    1 | hiss ValueError("too much")
      | ^^^^

  Traceback (most recent call last):
    example.nya:1  in <main>
```

## Modules

### `adopt`

Loads a module so you can use it: `adopt math` then `math.sqrt(16)`. `adopt math as m` renames it, `adopt games.snake` loads `games/snake.nya`. A module runs once and is cached. Your own `.nya` files are found next to the importing file, then in `NYATHON_PATH`, then in the `lib` folder of the install. An unknown name is an ImportError that lists where Nyathon looked. `is_main` is `awake` only in the file that was run directly.

```nya
adopt math
adopt math as m
purr(math.sqrt(16), m.pi, is_main)
```
```output
4.0 3.141592653589793 awake
```

### `from`

Takes only some names from a module: `from math adopt sqrt, pi`; `from helpers adopt *` takes all of them (names starting with `_` are private). It is also used in `drop from`.

```nya
from math adopt sqrt, pi
purr(sqrt(9), pi)
```
```output
3.0 3.141592653589793
```

## Generators

### `drop`

Hands out a value and pauses, so the function can give more later. A `think` containing `drop` is a generator: calling it gives something you can loop over, one value at a time (it may be endless). `drop from other` hands out everything from a list or another generator. A generator ends when the function does. Async generators (`zoom think` with `drop`) are not supported. `drop` outside a function is a SyntaxError.

```nya
think up(n):
    cat i = 1
    while i <= n:
        drop i
        i += 1
think two():
    drop from [1, 2]
    drop 3
for x in up(3):
    purr(x)
purr(list(two()))
cat squares = (x * x for x in 1..4)
purr(next(squares), list(squares))
```
```output
1
2
3
[1, 2, 3]
1 [4, 9, 16]
```

## Async

### `zoom`

Marks a function that can wait: `zoom think`. Calling it runs nothing yet; it gives a zoom call that `wait_for` or `zoomies.run` runs. `zoom` must come right before `think`. Async `for` and `with`, and async generators, are not supported.

```nya
zoom think double(n):
    bring_back n * 2
purr(type(double(4)))
```
```output
<type zoom>
```

### `wait_for`

Waits for a zoom call (or a task) and gives its result. It only works inside a `zoom think`.

```nya
adopt zoomies
zoom think fetch(n):
    wait_for zoomies.sleep(0.01)
    bring_back n * 2
zoom think main():
    cat results = wait_for zoomies.gather(fetch(1), fetch(2))
    purr(results)
zoomies.run(main())
```
```output
[2, 4]
```

## Soft keywords

These five words are special only in one place and stay usable as ordinary names everywhere else (so `regex.match` and `cat match = 3` work): `match`, `case`, `by`, `named` and `operator`.

### `match`

Compares a value with patterns and runs the first `case` that fits. A pattern is a literal, a range (`1..9`), a name that captures the value, `_` for anything, a list `[x, *rest]`, a dict `{"type": "dot"}`, a breed variant or clan `Shape.Rect(w, h)` (positional or by field name, `Circle(radius: r)`), a type `int(n)`, alternatives `a | b`, a capture `[x, y] as pair`, and a guard `case x if x > 0`. A statement with no matching case does nothing. As a value (the whole right side of `cat`, `=` or `bring_back`) each case uses `=>`, and no match is a MatchError.

```nya
cat command = ["go", "north"]
match command:
    case ["go", direction]:
        purr("going", direction)
    case ["quit"] | ["exit"]:
        purr("bye")
    case _:
        purr("unknown")
match 5:
    case 1..9:
        purr("digit")
    case _:
        purr("big")
```
```output
going north
digit
```

### `case`

One branch of a `match`: a pattern, an optional `if` guard, then a block or `=> value`.

```nya
cat label = match 7:
    case int(n) if n < 0 => "negative"
    case 0 => "zero"
    case _ => "positive"
purr(label)
```
```output
positive
```

### `by`

Sets the step of a range; a negative step counts down. It is special only right after a range.

```nya
purr(list(1..10 by 3), list(10..0 by -5))
```
```output
[1, 4, 7, 10] [10, 5, 0]
```

### `named`

Gives a loop a label after its header, so `scratch label` or `leap label` can leave or continue that outer loop from an inner one. It works on `for`, `while`, `until` and `repeat`.

```nya
for row in [[1, 2], [3, 4]] named rows:
    for cell in row:
        scratch rows if cell == 2
        purr(cell)
```
```output
1
```

## Python habits

Words from Python are not Nyathon words; the interpreter tells you the Nyathon one (`def` -> `think`, `class` -> `clan`, `return` -> `bring_back`, `print` -> `purr`, `True`/`False`/`None` -> `awake`/`asleep`/`void`, `import` -> `adopt`, `try`/`except`/`finally` -> `investigate`/`catch`/`always`, `raise` -> `hiss`, `pass` -> `nap`, `break`/`continue` -> `scratch`/`leap`, `lambda` -> `kitten`, `async`/`await` -> `zoom`/`wait_for`). `help("def")` and friends explain each one.
