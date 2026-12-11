# Chapter 6: Making choices

[Back to the contents](README.md) | [Previous: Chapter 5](05-purr-and-meow.md) | [Next: Chapter 7, loops](07-loops.md)

Up to now every program ran the same lines in the same order. Real programs **decide**: "if the guess is too high, say so". This chapter teaches Nyathon to choose between different lines.

## Questions with yes or no answers

First we need a way to ask a question. Comparing two values gives an answer that is either yes or no. Nyathon writes yes as `awake` and no as `asleep` (a cat is either awake or asleep). Programmers call these two answers **booleans**, or **bools** for short.

In the table, `a` and `b` stand for any two values you want to compare, such as two numbers or two pieces of text.

| Question | Written | Meaning |
|---|---|---|
| are they equal? | `a == b` | two equals signs |
| are they different? | `a != b` | the `!` means "not" |
| is `a` smaller? | `a < b` | |
| is `a` bigger? | `a > b` | |
| smaller or equal? | `a <= b` | |
| bigger or equal? | `a >= b` | |

```nya
purr(3 == 3)
purr(3 != 3)
purr(3 < 5)
purr(3 > 5)
purr("cat" == "cat")
purr("cat" == "Cat")
```
```output
awake
asleep
awake
asleep
awake
asleep
```

Be careful: `==` (two signs) **asks** "are these equal?" and `=` (one sign) **stores** a value. They are different things.

## if

An `if` runs some lines only when its question is `awake`:

```nya
cat age = 15
if age >= 13:
    purr("You are a teenager.")
purr("This line always runs.")
```
```output
You are a teenager.
This line always runs.
```

Look at how it is written:

- `if`, then the question, then a colon `:`. The colon means "the lines that belong to this come next".
- The lines that belong to the `if` are **indented**: they start a few spaces further right. Four spaces is the habit. This group of indented lines is called a **block**. The block runs only when the question is `awake`.
- The first line that is not indented any more is outside the `if`, so it always runs.

Change `age` to `10` and run it again: the first message disappears.

## else

`else` is the "otherwise" part. It runs when the question was `asleep`:

```nya
cat age = 10
if age >= 13:
    purr("You are a teenager.")
else:
    purr("You are younger than that.")
```
```output
You are younger than that.
```

## elif

When there are more than two possibilities, add `elif` (short for "else if"), as many as you like. Nyathon checks the questions from the top and runs the block of the **first** one that is `awake`. Then it skips all the rest:

```nya
cat temperature = 22
if temperature < 5:
    purr("Freezing! The cat stays in.")
elif temperature < 15:
    purr("Chilly. A cat naps by the radiator.")
elif temperature < 25:
    purr("Lovely. A cat sits in the window.")
else:
    purr("Hot! The cat looks for shade.")
```
```output
Lovely. A cat sits in the window.
```

Follow it with 22. Is `22 < 5`? No (asleep). Is `22 < 15`? No. Is `22 < 25`? Yes (awake), so that block runs and the `else` is skipped. Read it like a row of doors: Nyathon tries each door in order, goes through the first one that opens, and ignores the rest. So the order matters. If `temperature < 25` came first, even a freezing day would match it.

## Choosing from what the person types

```nya
cat answer = meow("Is the cat hungry? (yes or no) ")
if answer == "yes":
    purr("Fetch the food bowl!")
elif answer == "no":
    purr("Let the cat nap.")
else:
    purr("Please answer yes or no.")
```
```input
yes
```
```output
Is the cat hungry? (yes or no) Fetch the food bowl!
```

Remember from Chapter 5 that the typing is not shown in these checked examples. You would see `yes` after the question when you run it.

A number typed in needs `int(...)` first, as you learned in Chapter 5:

```nya
cat guess = int(meow("Pick a number: "))
if guess == 7:
    purr("Right!")
else:
    purr("Not 7.")
```
```input
5
```
```output
Pick a number: Not 7.
```

## and, or, not

You can combine questions:

Here `a` and `b` stand for any two questions (anything that is `awake` or `asleep`):

- `a and b` is `awake` only if both are.
- `a or b` is `awake` if at least one is.
- `not a` flips `awake` to `asleep` and back.

```nya
cat age = 15
if age >= 13 and age < 18:
    purr("teenager")
if age < 3 or age > 100:
    purr("that is unusual")
if not age == 15:
    purr("not fifteen")
purr("done")
```
```output
teenager
done
```

## Blocks inside blocks

An `if` can sit inside another `if`. Indent the inner block four more spaces:

```nya
cat raining = awake
cat cold = asleep
if raining:
    purr("Stay in.")
    if cold:
        purr("Wear a coat if you must go.")
    else:
        purr("At least it is warm.")
```
```output
Stay in.
At least it is warm.
```

## Common mistakes

**One equals sign instead of two.** `=` stores, `==` compares:

```nya-error
cat x = 1
if x = 1:
    purr("one")
```
```output
HISS! SyntaxError: Expected ':' after the condition, found '='.

  File: example.nya
  Line: 2
  Column: 6

    2 | if x = 1:
      |      ^
```

**Forgetting the colon.**

```nya-error
cat x = 1
if x == 1
    purr("one")
```
```output
HISS! SyntaxError: Expected ':' after the condition, found the end of the line.

  File: example.nya
  Line: 2
  Column: 10

    2 | if x == 1
      |          ^
```

**Forgetting to indent the block.** The line after the colon must be indented:

```nya-error
cat x = 1
if x == 1:
purr("one")
```
```output
HISS! SyntaxError: Expected an indented block, found 'purr'.

  File: example.nya
  Line: 3
  Column: 1

    3 | purr("one")
      | ^^^^
```

**Comparing a number with text.** `==` between `"5"` and `5` is simply `asleep` (a string is never equal to a number). But `<` between them is an error, so convert first:

```nya-error
cat guess = "5"
if guess < 10:
    purr("small")
```
```output
HISS! TypeError: Can't compare str and int with '<'.

  File: example.nya
  Line: 2
  Column: 10

    2 | if guess < 10:
      |          ^

  Traceback (most recent call last):
    example.nya:2  in <main>
```

## Exercises

1. Declare `cat number = 12`. Purr `even` if it is even and `odd` if it is not. (Hint: Chapter 3, the remainder.) Try other numbers.
2. Ask for the person's age with `meow`. Purr `child` under 13, `teenager` from 13 to 17, and `adult` from 18.
3. Ask for a password. If it is exactly `meow`, purr `Welcome in!`, otherwise purr `Wrong password`.

Answers are in [answers.md](answers.md).

[Back to the contents](README.md) | [Previous: Chapter 5](05-purr-and-meow.md) | [Next: Chapter 7, loops](07-loops.md)
