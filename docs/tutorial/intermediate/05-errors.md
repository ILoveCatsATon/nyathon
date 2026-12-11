# Chapter 5: Errors, `defer` and `with`

[Back to the contents](README.md) | [Previous: Chapter 4](04-files-and-json.md) | [Next: Chapter 6, testing](06-testing.md)

Nyathon reports problems as errors, and as in Python an error you do not catch stops the program with a traceback. This chapter is about catching them, raising your own, and making sure cleanup happens. Syntax: [`investigate`, `catch`, `always`, `hiss`](../../reference/syntax.md#errors); the built-in error types are on the [errors page](../../reference/library/errors.md).

## `investigate`, `catch`, `always`

`investigate` is `try`, `catch` is `except`, `always` is `finally`. `catch ValueError as e` keeps the error; `e.message` is its text and `e.type` its type name. `catch A | B` takes either. A bare `catch:` takes anything. Catch clauses are tried top to bottom and the first match wins.

```nya
think safe_ratio(a, b):
    investigate:
        bring_back a / b
    catch ZeroDivisionError:
        bring_back void
    always:
        purr("checked", a, b)
purr(safe_ratio(6, 3), safe_ratio(1, 0))
for text in ["12", "cat"]:
    investigate:
        purr(int(text) + 1)
    catch ValueError as e:
        purr("not a number:", e.message)
investigate:
    purr([1, 2][9])
catch KeyError | IndexError as e:
    purr(e.type, "-", e.message)
```
```output
checked 6 3
checked 1 0
2.0 void
13
not a number: Can't turn "cat" into an int.
IndexError - Index 9 is out of range for a list of length 2.
```

Three differences from Python. There is no `else` clause on `investigate` (put the follow-up code inside the block). `always` also runs when the block leaves with `bring_back`, as above. And a syntax error in the main program is found before anything runs, so it can never be caught; one in a module you `adopt` can be.

Catch narrowly. `catch Error` takes everything, including your own typos (`NameError`), which is rarely what you want.

## Raising: `hiss` and `insist`

`hiss` raises an error **instance**: `hiss ValueError("too much")`. Writing the clan alone (`hiss ValueError`) is a `TypeError` that tells you so. A bare `hiss` inside a `catch` raises the same error again, and raising a new error inside a `catch` replaces it, while `always` still runs. `insist condition, "message"` raises an `InsistError` when the condition is false, which is the tool for "this can never happen" checks.

```nya
think pour(ml):
    insist ml >= 0, "can't pour a negative amount"
    if ml > 100:
        hiss ValueError("the cup only holds 100 ml")
    bring_back ml
for amount in [50, 500, -5]:
    investigate:
        purr("poured", pour(amount))
    catch ValueError | InsistError as e:
        purr(e.type, e.message)
investigate:
    investigate:
        pour(500)
    catch ValueError:
        purr("logging it, then passing it on")
        hiss
catch Error as e:
    purr("outer got:", e.message)
```
```output
poured 50
ValueError the cup only holds 100 ml
InsistError can't pour a negative amount
logging it, then passing it on
outer got: the cup only holds 100 ml
```

An uncaught error ends the program with a `HISS!` block and exit code 1:

```nya-error
think pour(ml):
    if ml > 100:
        hiss ValueError("the cup only holds 100 ml")
    bring_back ml
purr(pour(500))
```
```output
HISS! ValueError: the cup only holds 100 ml

  File: example.nya
  Line: 3
  Column: 9

    3 |         hiss ValueError("the cup only holds 100 ml")
      |         ^^^^

  Traceback (most recent call last):
    example.nya:5  in <main>
    example.nya:3  in pour()
```

## Your own errors

An error type is a clan that inherits from `Error` (or from another error clan). Give it fields and its own message in `born`, and organise a family so callers can catch as widely or narrowly as they like:

```nya
clan CafeError(Error):
    nap
clan OutOfStock(CafeError):
    think born(item):
        elder.born("we are out of {item}")
        myself.item = item
clan Closed(CafeError):
    nap
think order(item, stock):
    if stock.get(item, 0) <= 0:
        hiss OutOfStock(item)
    stock[item] -= 1
    bring_back item
cat stock = {"latte": 1}
for item in ["latte", "latte"]:
    investigate:
        purr("served", order(item, stock))
    catch OutOfStock as e:
        purr(e.message, "|", e.item)
investigate:
    hiss Closed("it is midnight")
catch CafeError as e:
    purr(e.type, isinstance(e, CafeError), e.message)
```
```output
served latte
we are out of latte | latte
Closed awake it is midnight
```

## `defer`: cleanup next to the thing it cleans up

`defer expression` plans an expression to run when the **function** ends, however it ends: normal finish, `bring_back` or an error. Deferred expressions run last-planned-first. It puts the cleanup right after the acquire, instead of far below in an `always`:

```nya
cat log = []
think use_file(name, fail):
    log.append("open " + name)
    defer log.append("close " + name)
    if fail:
        hiss ValueError("disk full")
    log.append("wrote " + name)
investigate:
    use_file("a.txt", asleep)
    use_file("b.txt", awake)
catch ValueError:
    nap
purr(log)
```
```output
["open a.txt", "wrote a.txt", "close a.txt", "open b.txt", "close b.txt"]
```

Two things catch Python programmers out. The deferred expression is evaluated when the function ends, not when `defer` runs, so it sees the **latest** values of its variables. And `defer` inside a loop plans one run per round, all at function end. At the top level of a file it runs when the program ends.

```nya
think demo():
    cat x = 1
    defer purr("deferred sees", x)
    x = 2
    for i in 1..3:
        defer purr("round", i)
demo()
```
```output
round 3
round 3
round 3
deferred sees 2
```

So defer cleanup of something that does not change after you defer it (an open file, a counter that only the cleanup reads), not a message about a variable that keeps moving.

## `with`: your own context managers

`with thing as name:` calls `thing.enter()`, gives you what it returned, runs the block, and calls `thing.leave(err)` however the block ends. `err` is `void` on success or the error. Python's `__enter__` and `__exit__` are `enter` and `leave`. A `leave` cannot swallow an error: whatever it returns, the error keeps travelling. Several items are separated by commas and leave in reverse order, and files already work this way.

```nya
clan Timer:
    think born(label):
        myself.label = label
    think enter():
        purr("start", myself.label)
        bring_back myself
    think leave(err):
        purr("stop", myself.label, "error:", err)
with Timer("a") as t:
    purr("working on", t.label)
investigate:
    with Timer("b"), Timer("c"):
        hiss ValueError("oops")
catch ValueError as e:
    purr("after the with:", e.message)
```
```output
start a
working on a
stop a error: void
start b
start c
stop c error: ValueError: oops
stop b error: ValueError: oops
after the with: oops
```

## Which to use?

- `defer` for cleanup inside one function.
- `with` when the cleanup belongs to an object that many functions use (files, locks, timers).
- `investigate`/`always` when you also want to handle the error right there.

## Exercises

1. Write `parse_age(text)` that returns an int, or hisses a `ValueError` with a friendly message when the text is not a whole number from 0 to 150. Call it with `"7"`, `"cat"` and `"200"` inside `investigate`.
2. Write a clan `Indent` for `with` that prints `<` on enter and `>` on leave, and use it to wrap a `purr` and a failing block.
3. In a function, `defer purr("bye")`, then `bring_back 5`. In what order do you see things? Run it.

The answers are in [answers.md](answers.md).

[Next: Chapter 6, testing](06-testing.md)
