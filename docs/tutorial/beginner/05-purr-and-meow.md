# Chapter 5: purr and meow

[Back to the contents](README.md) | [Previous: Chapter 4](04-strings.md) | [Next: Chapter 6, making choices](06-making-choices.md)

A program that cannot talk to you is not much fun. Two small commands do all the talking: `purr` **shows** something to the person using the program, and `meow` **asks** them for something. Programmers call these **output** (information going out) and **input** (information coming in). You have used `purr` since Chapter 1. This chapter looks at it properly and adds `meow`.

## More about purr

`purr` shows every value you give it, with a space between them, and then starts a new line:

```nya
purr("Mochi", "is", 3)
purr("Two", "lines")
purr()
purr("The line above was empty.")
```
```output
Mochi is 3
Two lines

The line above was empty.
```

`purr()` with nothing in the brackets just prints an empty line. That is useful to space out your output.

You can change what goes between the values with `sep` (short for **separator**), and what goes at the end with `end`. These are written with a name, an equals sign and a value, and they go last:

```nya
purr("a", "b", "c", sep="-")
purr("no new line", end="")
purr(" ...see?")
```
```output
a-b-c
no new line ...see?
```

`end=""` means "end with nothing", so the next `purr` carries on on the same line.

## Asking with meow

`meow` waits for the person to type a line and press Enter. Whatever they typed comes back as a string, and you will nearly always store it in a variable:

```nya
cat name = meow("What is your name? ")
purr("Hello, {name}!")
```
```input
Mochi
```
```output
What is your name? Hello, Mochi!
```

The text inside the brackets of `meow` is also called a **prompt** (like the `nya>` of Chapter 2, it tells you that Nyathon is waiting for you). It is shown first so the person knows what to type. There is a space at the end of it so that what they type does not touch the question mark.

A note about the two boxes above. The `input` box is what the person types. When you really run this in a terminal, you will see your own typing on screen, so it looks like this:

```text
What is your name? Mochi
Hello, Mochi!
```

In this tutorial's checked examples, the typing is fed in without being shown, so the output box has the question and the answer on the same line. That is only a detail of how the examples are tested. Nothing is different about your program.

Programs that wait for you cannot be tested without typed answers, so most of this tutorial's boxes with `meow` come with an `input` box like that. When you run them yourself, type what the input box says.

## Meow always gives text

Whatever is typed, `meow` hands back a **string**, even if it looks like a number. This matters, because strings and numbers behave differently. Adding two strings joins them:

```nya
cat a = meow("First number: ")
cat b = meow("Second number: ")
purr(a + b)
```
```input
3
4
```
```output
First number: Second number: 34
```

Not `7`! `"3" + "4"` is the string `"34"`. To calculate, turn the strings into numbers first:

- `int(text)` makes a whole number out of a string.
- `float(text)` makes a number with a decimal point.

```nya
cat a = int(meow("First number: "))
cat b = int(meow("Second number: "))
purr(a + b)
cat c = float(meow("A price: "))
purr(c * 2)
```
```input
3
4
2.5
```
```output
First number: Second number: 7
A price: 5.0
```

You can put one command inside another: `int(meow("..."))` first runs `meow`, then hands its answer to `int`. Read it from the inside out.

## Putting it together

Here is a small program that asks two questions and does a sum:

```nya
purr("Cat age converter")
cat name = meow("Cat's name? ")
cat years = int(meow("Age in years? "))
purr("{name} is {years * 7} in human years, give or take.")
```
```input
Mochi
4
```
```output
Cat age converter
Cat's name? Age in years? Mochi is 28 in human years, give or take.
```

## Common mistakes

**Calculating with the string.** `meow("...") + 1` fails, because text and a number do not mix. Convert with `int(...)`:

```nya-error
cat age = meow("Age? ")
purr(age + 1)
```
```input
4
```
```output
HISS! TypeError: Can't use '+' with str and int.

  File: example.nya
  Line: 2
  Column: 10

    2 | purr(age + 1)
      |          ^

  Traceback (most recent call last):
    example.nya:2  in <main>
```

**Typing something that is not a number.** `int("abc")` cannot work:

```nya-error
cat age = int(meow("Age? "))
```
```input
abc
```
```output
HISS! ValueError: Can't turn "abc" into an int.

  File: example.nya
  Line: 1
  Column: 11

    1 | cat age = int(meow("Age? "))
      |           ^^^

  Traceback (most recent call last):
    example.nya:1  in <main>
```

A `ValueError` means "the kind of value is right (a string) but this particular value is no good". Also remember that `int` wants a whole number: `int("2.5")` is a ValueError too, so use `float` for numbers with a point. In the guessing game you will see how to check the typing before converting it.

**Forgetting the brackets.** `meow` on its own does nothing. You must call it: `meow()`.

## Exercises

1. Write a program that asks for a name and a favourite food, then purrs `Name likes food.` as one sentence.
2. Ask for two whole numbers and purr their sum, their difference and their product, each on its own line.
3. Ask for a number of cats and a price for each cat toy (the price may have a decimal point). Purr the total cost.

Answers are in [answers.md](answers.md).

[Back to the contents](README.md) | [Previous: Chapter 4](04-strings.md) | [Next: Chapter 6, making choices](06-making-choices.md)
