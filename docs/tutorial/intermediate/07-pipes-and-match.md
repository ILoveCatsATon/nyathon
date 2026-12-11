# Chapter 7: Pipes and `match`

[Back to the contents](README.md) | [Previous: Chapter 6](06-testing.md) | [Next: Chapter 8, the cat café](08-cat-cafe.md)

Two features that Python does not have in this form: the pipe `|>`, which writes a chain of steps in reading order, and `match`, which takes data apart by its shape. Syntax: [`|>`](../../reference/syntax.md#expressions-and-operators), [`match`](../../reference/syntax.md#match).

## The pipe `|>`

`x |> f` means `f(x)`. It exists so that "take this, then that, then that" reads left to right instead of inside out.

```nya
think double(n) => n * 2
think add(a, b) => a + b
purr(5 |> double, 5 |> double |> double)
purr(double(double(5)))       # the same, inside out
```
```output
10 20
20
```

When the right side is a call, the piped value becomes the **first** argument, unless you mark the place with `_`:

```nya
think add(a, b) => a + b
think sub(a, b) => a - b
purr(10 |> add(1), 10 |> sub(1), 10 |> sub(1, _))
```
```output
11 9 -9
```

The `_` form is what you need for `map` and `filter`, which take the data **last**. A line that starts with `|>` continues the line before, so a pipeline can be laid out as steps:

```nya
cat words = ["pear", "fig", "apple", "kiwi", "plum"]
cat shout = words
    |> filter(kitten(w): len(w) > 3, _)
    |> map(kitten(w): w.upper(), _)
    |> sorted
    |> ", ".join
purr(shout)
```
```output
APPLE, KIWI, PEAR, PLUM
```

Any value that can be called works on the right: a function, a built-in (`sum`, `len`, `sorted`), a bound method like `", ".join` or `text.trim`. Three rules:

- The pipe binds looser than arithmetic, so `a + b |> f` is `f(a + b)`, and tighter than comparison.
- A `kitten` in the middle of a pipeline needs parentheses (`|> (kitten(x): x + 1)`), as it does anywhere inside a bigger expression (it is bare only as a call argument, a list item or the right side of `cat x =`).
- It is just a function call underneath, so errors in a step show that step in the traceback.

A pipeline is a way to write, not a new kind of loop: `map` and `filter` give a list when the input is a list. Use it when each step feeds the next; use a plain loop when you are updating things as you go.

```nya
adopt statistics
cat scores = [4, 8, 15, 16, 23, 42]
cat result = scores
    |> filter(kitten(n): n % 2 == 0, _)
    |> map(kitten(n): n * 10, _)
    |> statistics.mean
purr(result)
purr(scores |> sum |> str |> len)
```
```output
175.0
3
```

## `match`: patterns instead of `if` chains

`match value:` tries each `case` from the top and runs the first that fits. A pattern can be:

| Pattern | Matches |
|---|---|
| `3`, `"go"`, `awake`, `void` | that value (`1` also matches `1.0`, never `awake`) |
| `1..9` | a number in that range (floats inside the range match too) |
| `int(n)`, `str(s)` | a value of that type, naming it `n` |
| `name` | anything, and `name` now holds it (a **capture**) |
| `_` | anything, without keeping it |
| `[a, b]`, `[first, *rest]` | a list of that shape |
| `{"kind": "cat", "name": n}` | a dict having those keys (it may have more) |
| `Shape.Rect(w, h)`, `Point(x: a)` | a breed variant or clan, by position or by field name |
| `p \| q` | either pattern |
| `pattern as name` | the pattern, and the whole matched value as `name` |
| `pattern if condition` | the pattern, if the condition also holds (a **guard**) |

As a statement, `match` runs the block of the first matching case, and does nothing when none fits. As a value it uses `=>` after each case, and has to end with something that always matches, because no match is a `MatchError`. The value form is allowed as the whole right side of `cat`, `=` or `bring_back`.

```nya
think describe(x):
    bring_back match x:
        case 0 => "zero"
        case int(n) if n < 0 => "negative {n}"
        case 1..9 => "a digit"
        case int(n) => "big {n}"
        case str(s) => "text '{s}'"
        case [] => "an empty list"
        case [first, *rest] => "a list of {len(rest) + 1}, starting with {first}"
        case {"kind": "cat", "name": n} => "the cat {n}"
        case {"kind": k} => "a {k}"
        case void => "nothing"
        case _ => "something else"
for v in [0, -3, 5, 50, "hi", [], [1, 2, 3], {"kind": "cat", "name": "Tom", "age": 3}, {"kind": "dog"}, void, 2.5]:
    purr(describe(v))
```
```output
zero
negative -3
a digit
big 50
text 'hi'
an empty list
a list of 3, starting with 1
the cat Tom
a dog
nothing
a digit
```

Watch for the capture trap: a bare name in a pattern **binds**, it does not compare. To compare with a variable use a guard.

```nya
cat limit = 10
cat n = 3
match n:
    case limit:
        purr("this matches anything, and now limit is", limit)
match 3:
    case x if x == 3:
        purr("a guard compares")
```
```output
this matches anything, and now limit is 3
a guard compares
```

## `match` and breeds: the pair that replaces class hierarchies

A breed whose variants carry data, plus a `match`, is the way to say "a value that is one of these shapes" without writing a clan for each. A command interpreter is the classic example:

```nya
breed Command:
    Go(direction)
    Take(item, count)
    Look
    Quit

think parse(line):
    bring_back match line.split(" "):
        case ["go", d] => Command.Go(d)
        case ["take", item] => Command.Take(item, 1)
        case ["take", item, count] => Command.Take(item, int(count))
        case ["look"] => Command.Look
        case ["quit"] | ["exit"] => Command.Quit
        case _ => void

think run(cmd):
    match cmd:
        case Command.Go(d):
            purr("You walk", d)
        case Command.Take(item, count):
            purr("You take {count} x {item}")
        case Command.Look:
            purr("You see a cat café")
        case Command.Quit:
            purr("Bye")
        case void:
            purr("Hiss? (not a command)")

for line in ["look", "go north", "take fish 3", "dance", "exit"]:
    run(parse(line))
```
```output
You see a cat café
You walk north
You take 3 x fish
Hiss? (not a command)
Bye
```

A `match` makes no new scope: captured names stay set after it. It works on your own clans too, by position (`Point(x, y)`) or by field name (`Point(x: a)`), including data clans.

## Exercises

1. Rewrite `[3, 1, 2]` -> sorted -> reversed -> joined with `"-"` as one pipeline, so it prints `3-2-1`.
2. Write `shipping(order)` with `match` on a dict such as `{"item": "tea", "weight": 2}`: weights over 20 cost 15, weights 1 to 20 cost 5, and a dict with no `weight` key costs 0.
3. Add a `Command.Drop(item)` to the interpreter above, and make `parse` understand `drop X`.

The answers are in [answers.md](answers.md).

[Next: Chapter 8, the cat café](08-cat-cafe.md)
