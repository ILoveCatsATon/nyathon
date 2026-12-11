# Chapter 7: Loops

[Back to the contents](README.md) | [Previous: Chapter 6](06-making-choices.md) | [Next: Chapter 8, lists](08-lists.md)

Computers are good at doing the same thing again and again without getting bored. A **loop** is a way to say "do this several times" without writing the same line over and over. Loops are how a game keeps asking you for another guess.

Nyathon has two main kinds. A `for` loop repeats something for each item in a group, or a set number of times. A `while` loop repeats as long as a question stays `awake`.

## The for loop over numbers

`1..5` means "the numbers from 1 to 5, counting both ends". A `for` loop can take them one at a time:

```nya
for number in 1..5:
    purr(number)
purr("Done!")
```
```output
1
2
3
4
5
Done!
```

Read it as: "for each `number` from 1 to 5, do the indented block". `number` is a variable that the loop makes for you. On the first round it holds 1, on the next round 2, and so on. The indented lines are the block that repeats, just as with `if`. The unindented `purr("Done!")` runs once, after the loop is finished. Each run through the block is called an **iteration** (or a "round").

You can use the loop variable in your calculations:

```nya
for number in 1..5:
    purr("{number} times 3 is {number * 3}")
```
```output
1 times 3 is 3
2 times 3 is 6
3 times 3 is 9
4 times 3 is 12
5 times 3 is 15
```

## Other ways to count

Computers often start counting at 0 (you saw that with string positions in Chapter 4). Two helpers make that easy:

- `0..<3` means 0, 1, 2. The `<` means "stop before 3".
- `range(3)` means exactly the same thing: `range(n)` counts `n` numbers starting at 0.

You can also count down (`5..1`), and `by` sets the step size:

```nya
for i in range(3):
    purr("range", i)
for i in 5..1:
    purr("down", i)
for i in 1..10 by 3:
    purr("step", i)
```
```output
range 0
range 1
range 2
down 5
down 4
down 3
down 2
down 1
step 1
step 4
step 7
step 10
```

If you just want something to happen a certain number of times and do not need the number, loop over `range` and ignore the variable:

```nya
for turn in range(3):
    purr("Meow!")
```
```output
Meow!
Meow!
Meow!
```

## The for loop over text

A string is a row of characters, so a `for` loop can walk along it one character at a time:

```nya
for letter in "meow":
    purr(letter)
```
```output
m
e
o
w
```

## The while loop

A `for` loop knows in advance how many rounds it will run. A `while` loop does not: it checks its question before every round, and keeps going while the answer is `awake`.

```nya
cat countdown = 3
while countdown > 0:
    purr(countdown)
    countdown -= 1
purr("Liftoff!")
```
```output
3
2
1
Liftoff!
```

Step by step: the question `countdown > 0` is asked; it is awake, so the block runs: it shows 3 and lowers `countdown` to 2. Back to the top, ask again, and so on. When `countdown` reaches 0 the question is asleep, the loop ends, and Nyathon moves on to `Liftoff!`.

A `while` loop is the right tool when you do not know how many rounds you need, for example "keep asking until the person types the right answer":

```nya
cat answer = ""
while answer != "meow":
    answer = meow("Say the magic word: ")
purr("Correct!")
```
```input
woof
purr
meow
```
```output
Say the magic word: Say the magic word: Say the magic word: Correct!
```

(With real typing, each question would appear on its own line, because pressing Enter ends the line.) Notice that `answer` starts as an empty string `""` so that the first question is awake and the loop starts.

## Adding things up

A loop plus a variable is the standard way to add things up:

```nya
cat total = 0
for number in 1..100:
    total += number
purr("The numbers from 1 to 100 add up to {total}")
```
```output
The numbers from 1 to 100 add up to 5050
```

The variable `total` starts at 0 *before* the loop and grows by one number per round.

## Leaving a loop early: scratch

The word `scratch` leaves the loop immediately, like a cat scratching its way out of a box. It usually sits inside an `if`:

```nya
cat number = 1
while awake:
    purr(number)
    if number >= 3:
        scratch
    number += 1
purr("out")
```
```output
1
2
3
out
```

`while awake:` means "forever", because `awake` is always awake. Only `scratch` can leave it. This pattern is very common in games.

A related word, `leap`, skips the rest of the current round and goes straight to the next one:

```nya
for number in 1..5:
    if number == 3:
        leap
    purr(number)
```
```output
1
2
4
5
```

## A loop inside a loop

The block of a loop can hold another loop. The inner one runs completely for every round of the outer one:

```nya
for row in 1..3:
    for column in 1..3:
        purr("{row} x {column} = {row * column}")
```
```output
1 x 1 = 1
1 x 2 = 2
1 x 3 = 3
2 x 1 = 2
2 x 2 = 4
2 x 3 = 6
3 x 1 = 3
3 x 2 = 6
3 x 3 = 9
```

## Common mistakes

**A loop that never ends.** If nothing inside the loop changes the question, a `while` loop runs forever. In this example `n` never changes, so `n > 0` stays `awake`. Do not run it; if you ever do by accident, press **Ctrl+C**, which stops any running program.

```nya
cat n = 3
while n > 0:
    purr(n)
purr("never reached")
```

(That box has no output box on purpose: it is not meant to be run.) The fix is a line that moves the question towards `asleep`, like `n -= 1`.

**Off by one.** `1..5` has five numbers but `range(5)` also has five numbers, and they are not the same ones: `range(5)` is 0 to 4. When the count looks wrong by one, check where you started counting.

**Forgetting the colon or the indent.** Loops need both, just like `if` in Chapter 6:

```nya-error
for i in 1..3
    purr(i)
```
```output
HISS! SyntaxError: Expected ':' after the loop header, found the end of the line.

  File: example.nya
  Line: 1
  Column: 14

    1 | for i in 1..3
      |              ^
```

## Exercises

1. Purr the numbers from 10 down to 1, and then `Blast off!`.
2. Use a loop to purr the "seven times table" from `7 x 1 = 7` up to `7 x 10 = 70`.
3. Use a `while` loop that asks `Password? ` over and over until the person types `catnip`, then purrs `Come in`. Then change it so that it also stops after the person types `quit`.

Answers are in [answers.md](answers.md).

[Back to the contents](README.md) | [Previous: Chapter 6](06-making-choices.md) | [Next: Chapter 8, lists](08-lists.md)
