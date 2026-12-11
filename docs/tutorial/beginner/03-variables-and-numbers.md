# Chapter 3: Variables and numbers

[Back to the contents](README.md) | [Previous: Chapter 2](02-the-repl.md) | [Next: Chapter 4, strings](04-strings.md)

So far every line of your programs has said everything it needs on the spot. Real programs need to **remember** things: a score, a name, how many tries are left. In this chapter you learn how to make Nyathon remember a value, and how to calculate with numbers.

## Variables

A **variable** is a name that holds a value, like a labelled box. You make one with the word `cat`:

```nya
cat lives = 9
purr(lives)
```
```output
9
```

Read the first line as "there is a cat called `lives`, and it is 9". The parts are:

- `cat` says "I am making a new variable".
- `lives` is the **name**. You pick it.
- `=` puts the value on the right into the box on the left. It does not mean "is equal" like in school maths. It means "store this".
- `9` is the **value**.

Making a variable is called **declaring** it. Afterwards you can use the name anywhere you could use the value. Nyathon looks inside the box:

```nya
cat lives = 9
purr(lives)
purr(lives - 1)
purr("Mochi has", lives, "lives")
```
```output
9
8
Mochi has 9 lives
```

(`purr` can take several things between its brackets. Separate them with commas, and it prints them with a space between.)

## Changing a variable

The word "variable" means the value can **vary**. To put a new value in the box, write the name, `=` and the new value. No `cat` this time, because the variable already exists:

```nya
cat lives = 9
purr(lives)
lives = 8
purr(lives)
lives = lives - 1
purr(lives)
```
```output
9
8
7
```

Look at `lives = lives - 1`. It is not a puzzle in algebra. The right side is worked out first (take what is in the box, subtract 1: 7), and then the answer goes back into the box.

Changing a number by a bit is so common that there are short forms: `lives -= 1` means `lives = lives - 1`, and `score += 10` means `score = score + 10`. There are also `*=` and `/=`.

```nya
cat score = 0
score += 10
score += 5
purr(score)
score -= 3
purr(score)
```
```output
15
12
```

## Choosing names

A name can have letters, digits and underscores `_`, and it must not start with a digit. Pick names that say what is inside: `lives` is better than `x`. Use an underscore where you would use a space: `secret_number`, not `secret number`. A few words are taken by Nyathon itself (`cat` is one) and cannot be names. Capital letters matter: `Lives` and `lives` are two different variables.

## Two kinds of number

Nyathon has two kinds of number:

- **Whole numbers** such as `9`, `-3` and `1000`. The programming word is **int**, short for integer.
- **Numbers with a decimal point** such as `2.5` and `-0.75`. The word is **float**, because the point can "float" to different places.

You choose by how you write it: `4` is an int and `4.0` is a float. Use ints to count things (lives, tries) and floats for measurements (a price, a weight).

```nya
cat price = 2.5
cat count = 4
purr(price * count)
cat total = price * count
purr("Total:", total)
```
```output
10.0
Total: 10.0
```

When you mix an int and a float, the answer is a float.

## Doing sums

| Sign | Meaning | Example | Answer |
|---|---|---|---|
| `+` | add | `7 + 2` | `9` |
| `-` | subtract | `7 - 2` | `5` |
| `*` | multiply | `7 * 2` | `14` |
| `/` | divide | `7 / 2` | `3.5` |
| `//` | divide and drop the part after the point | `7 // 2` | `3` |
| `%` | what is left over after dividing (the **remainder**) | `7 % 2` | `1` |
| `**` | power | `2 ** 10` | `1024` |

```nya
purr(7 + 2, 7 - 2, 7 * 2)
purr(7 / 2, 7 // 2, 7 % 2)
purr(2 ** 10)
purr(10 / 5)
```
```output
9 5 14
3.5 3 1
1024
2.0
```

Two things to notice. `/` always gives a float, even when the answer is exact (`10 / 5` is `2.0`). And `%` is handy for questions like "is this number even?": a number is even when `n % 2` is `0`.

Just like in school, `*` and `/` happen before `+` and `-`, and brackets go first. When in doubt, add brackets. Nyathon does not mind.

Computers are not exact with decimals. Adding `0.1 + 0.2` gives `0.30000000000000004`, because the computer stores decimals in a way that cannot hold 0.1 exactly. It is not a bug. When you want to show a tidy number, use `round(number, places)`:

```nya
purr(0.1 + 0.2)
purr(round(0.1 + 0.2, 2))
purr(round(3.14159, 2))
```
```output
0.30000000000000004
0.3
3.14
```

## Common mistakes

**Misspelling a name.** If you use a name that was never declared, Nyathon says so, and it often guesses which name you meant:

```nya-error
cat score = 10
purr(scoer)
```
```output
HISS! NameError: Undefined variable 'scoer'.
  Did you mean 'score'?

  File: example.nya
  Line: 2
  Column: 6

    2 | purr(scoer)
      |      ^^^^^

  Traceback (most recent call last):
    example.nya:2  in <main>
```

A `NameError` means "I do not know that name". Check the spelling and the capital letters. (The `Traceback` lines at the bottom of the box say where in your program the error happened. Chapter 10 explains them; you can ignore them for now.)

**Changing a variable you never made.** Leaving out `cat` the first time is an error, and it catches typos in the same way:

```nya-error
cat score = 10
scroe = 11
```
```output
HISS! NameError: 'scroe' was never declared.
  Did you mean 'score'? To create a new variable, write: cat scroe = ...

  File: example.nya
  Line: 2
  Column: 1

    2 | scroe = 11
      | ^^^^^
```

**A space in a name.** `cat my cat = 5` is not one name but three words. Use `my_cat`.

## Exercises

1. A box of cat treats costs 3.5 and you buy 6 boxes. Declare the price and the number of boxes as variables, and purr the total.
2. Declare `cat apples = 10`. Then use `-=` and `+=` to eat 3 and then pick 5, and purr what is left.
3. Mochi is 3 years old. Declare her age in years and purr her age in months. Then purr the remainder when 17 is divided by 5.

Answers are in [answers.md](answers.md).

[Back to the contents](README.md) | [Previous: Chapter 2](02-the-repl.md) | [Next: Chapter 4, strings](04-strings.md)
