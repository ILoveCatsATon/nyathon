# Chapter 10: Reading error messages

[Back to the contents](README.md) | [Previous: Chapter 9](09-functions.md) | [Next: Chapter 11, the guessing game](11-guessing-game.md)

Every programmer, however experienced, sees error messages every day. They are not a sign that you are bad at this. They are the computer telling you, as exactly as it can, what went wrong and where. Learning to read them is the most useful skill in this tutorial, and the last one you need before the big project.

In Nyathon an error message starts with `HISS!`, as if the cat were annoyed. You have seen many in the "common mistakes" sections. Let's take one apart.

## The parts of a message

Here is a small program with a mistake in it. One thing about the boxes in this chapter: the box after a program that fails shows only the **error message**. Whatever the program printed before the error (here, the line `Starting`) would appear in your terminal just above the message, but it is not part of the box.

```nya-error
think average(numbers):
    cat total = sum(numbers)
    bring_back total / len(numbers)

think report(scores):
    purr("Average:", average(scores))

purr("Starting")
report([])
```
```output
HISS! ZeroDivisionError: Division by zero.

  File: example.nya
  Line: 3
  Column: 22

    3 |     bring_back total / len(numbers)
      |                      ^

  Traceback (most recent call last):
    example.nya:9  in <main>
    example.nya:6  in report()
    example.nya:3  in average()
```

Read it from the top:

1. **`HISS! ZeroDivisionError: Division by zero.`** The first line says what kind of error it is (`ZeroDivisionError`) and then explains it in words. You cannot divide by zero, and the list was empty, so `len(numbers)` was 0.
2. **`File`, `Line` and `Column`** say where. This is the file name, the line number and the position on that line. Your editor shows line numbers, so you can jump straight there.
3. **The code line and the caret `^`.** Nyathon shows the line itself, and the `^` points at the exact spot. Here it points at the `/`.
4. **The traceback.** It lists the chain of calls that led to the error, **oldest first**. Here: the main program (`<main>`) called `report` on line 9, `report` called `average` on line 6, and `average` failed on line 3. A real program might have a long chain, and the last line of it is the place that actually failed.

The top lines tell you *what* went wrong, the bottom lines tell you *how it got there*. Most of the time the first line and the code line are all you need.

Before the message, you might see the output of lines that ran fine. In the program above, `Starting` was shown, and then the error stopped everything. When an error happens, the program ends right there. Nothing after the failing line runs.

## Two sorts of error

**Syntax errors** are mistakes in how you wrote the program, like a missing colon or bracket (the word *syntax* means "grammar"). Nyathon finds them *before* running anything. So when a program has a syntax error, even the lines above it do not run.

```nya-error
purr("this line is fine")
cat x = (1 + 2
purr("so is this one")
```
```output
HISS! SyntaxError: Unclosed '('.

  File: example.nya
  Line: 2
  Column: 9

    2 | cat x = (1 + 2
      |         ^
```

The first line never ran. Syntax errors usually point at the line with the problem, or the line just after it. When a message says something is "unclosed" or "expected", look at the line shown and the line before it.

**Runtime errors** are problems that only show up while the program is running, like dividing by zero, asking for the fifth item of a list that has three, or turning `"abc"` into a number. The lines before it did run:

```nya-error
purr("Start")
cat toys = ["a", "b"]
purr(toys[2])
purr("never shown")
```
```output
HISS! IndexError: Index 2 is out of range for a list of length 2.

  File: example.nya
  Line: 3
  Column: 10

    3 | purr(toys[2])
      |          ^

  Traceback (most recent call last):
    example.nya:3  in <main>
```

(In your terminal, `Start` appears just above that message, because that line ran before the failure. The box shows only the error.)

To check a file for syntax mistakes without running it, use `--check`:

```text
nyathon --check hello.nya
```

It prints `OK: hello.nya` when it finds none.

## The kinds you will meet

| Message starts | It means | Usual cause |
|---|---|---|
| `SyntaxError` | Nyathon cannot read the program | missing `:` or bracket or quote, wrong indent |
| `NameError` | a name is not known | typo in a variable name, calling before defining |
| `TypeError` | the wrong kind of value | `"a" + 1`, wrong number of arguments |
| `ValueError` | the right kind, but a bad value | `int("abc")` |
| `IndexError` | a position that does not exist | `toys[10]` in a short list |
| `ZeroDivisionError` | divided by zero | `x / 0` |

## Hints are your friend

Nyathon often adds a helpful second line. It notices typos, and it notices words from other languages. If you have programmed elsewhere, you might type `print`:

```nya-error
print("hello")
```
```output
HISS! NameError: Nyathon uses 'purr' instead of 'print'.

  File: example.nya
  Line: 1
  Column: 1

    1 | print("hello")
      | ^^^^^
```

And with a misspelled name you get a "Did you mean" line, as you saw in Chapter 3. Read these hints before anything else.

## How to fix a problem

1. **Read the first line**, slowly, word by word. Say what it means in your own words.
2. **Look at the line number** and the line the message shows. Check for a typo, a missing quote, bracket or colon.
3. If nothing looks wrong, **look at the line above** the one shown. A missing bracket there makes the next line look wrong.
4. Use `purr` to see what is really inside your variables. Something like `purr("guess is", guess)` often shows at once that a value is not what you thought:

```nya
cat items = []
purr("items is", items, "and has", len(items), "entries")
```
```output
items is [] and has 0 entries
```

5. **Make the problem small.** Comment out lines (put `#` at the start) until the program runs again, then bring them back one at a time.
6. Do not panic and do not change ten things at once. Change one thing and run again.

## Common mistakes about mistakes

- **Fixing only the first error.** After you fix one, the next one may appear, especially with syntax errors that hide each other. That is normal. Just repeat.
- **Reading only the last line.** The last lines of a traceback show *where*, but the first line shows *what*. Read both.
- **Believing the line number too much.** It is the line where Nyathon *noticed*. The cause can be a bit earlier.

## Exercises

1. This program has one mistake. Without running it, say which kind of error you expect and on which line. Then run it and compare.

```text
cat names = ["Mochi", "Cookie"]
for name in names
    purr(name)
```

2. Write a program that divides 10 by a variable that is 0, and read the message. Which line does it point to?
3. Write a function `second(items)` that brings back `items[1]`. Call it with a list of one item and read the traceback. In which function does the error occur, and from which line was it called?

Answers are in [answers.md](answers.md).

[Back to the contents](README.md) | [Previous: Chapter 9](09-functions.md) | [Next: Chapter 11, the guessing game](11-guessing-game.md)
