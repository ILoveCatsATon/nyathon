# Answers to the beginner exercises

[Back to the contents](README.md)

Try each exercise yourself first. There are many correct answers: yours does not have to look like these, as long as it prints the right thing. Every program here is run by the test suite.

## Chapter 1: Your first program

**1.** Purr your own name:

```nya
purr("Mochi")
```
```output
Mochi
```

**2.** A short story with a comment on top:

```nya
# The Cat and the Box
purr("A cat saw a box.")
purr("The cat sat in the box.")
purr("The cat was very happy.")
```
```output
A cat saw a box.
The cat sat in the box.
The cat was very happy.
```

**3.** With the closing quote taken off, Nyathon says the string never ended:

```nya-error
purr("The cat sat in the box.)
```
```output
HISS! SyntaxError: Unterminated string.

  File: example.nya
  Line: 1
  Column: 6

    1 | purr("The cat sat in the box.)
      |      ^
```

Put the quote back and it works again.

## Chapter 2: The interactive prompt

**1.** 52 weeks of 7 days:

```nya-repl
nya> 7 * 52
364
```

**2.** Repeat the text four times with `*`:

```nya-repl
nya> "ha " * 4
"ha ha ha ha "
```

**3.** Any line that is not finished or not valid will do, for example `10 +`. The prompt prints a message and then a fresh `nya> `, and the next line works as if nothing had happened:

```text
nya> 10 +
HISS! SyntaxError: Expected an expression, found the end of the line.

  File: <input 1>
  Line: 1
  Column: 5

    1 | 10 +
      |     ^
nya> 10 + 1
11
```

## Chapter 3: Variables and numbers

**1.**

```nya
cat price = 3.5
cat boxes = 6
purr(price * boxes)
```
```output
21.0
```

**2.**

```nya
cat apples = 10
apples -= 3
apples += 5
purr(apples)
```
```output
12
```

**3.** Mochi's age in months, and the remainder of 17 divided by 5:

```nya
cat age_in_years = 3
purr(age_in_years * 12)
purr(17 % 5)
```
```output
36
2
```

## Chapter 4: Strings

**1.**

```nya
cat name = "Mochi"
cat number = 7
purr("My name is {name} and my favourite number is {number}.")
```
```output
My name is Mochi and my favourite number is 7.
```

**2.**

```nya
cat word = "banana"
purr(len(word))
purr(word[0])
purr(word[-1])
```
```output
6
b
a
```

**3.**

```nya
cat shout = "meow"
purr("*" * 15)
purr(shout.upper())
purr("*" * 15)
```
```output
***************
MEOW
***************
```

## Chapter 5: purr and meow

**1.** The two answers are typed on separate lines (the input box):

```nya
cat name = meow("Your name? ")
cat food = meow("Your favourite food? ")
purr("{name} likes {food}.")
```
```input
Mochi
tuna
```
```output
Your name? Your favourite food? Mochi likes tuna.
```

**2.**

```nya
cat a = int(meow("First number: "))
cat b = int(meow("Second number: "))
purr(a + b)
purr(a - b)
purr(a * b)
```
```input
9
4
```
```output
First number: Second number: 13
5
36
```

**3.** `float` accepts a price with a decimal point, and `int` is fine for a count of cats:

```nya
cat cats = int(meow("How many cats? "))
cat price = float(meow("Price of a toy? "))
purr("Total cost: {cats * price}")
```
```input
3
2.5
```
```output
How many cats? Price of a toy? Total cost: 7.5
```

## Chapter 6: Making choices

**1.** Change the 12 to try other numbers:

```nya
cat number = 12
if number % 2 == 0:
    purr("even")
else:
    purr("odd")
```
```output
even
```

**2.**

```nya
cat age = int(meow("Your age? "))
if age < 13:
    purr("child")
elif age < 18:
    purr("teenager")
else:
    purr("adult")
```
```input
15
```
```output
Your age? teenager
```

**3.**

```nya
cat password = meow("Password? ")
if password == "meow":
    purr("Welcome in!")
else:
    purr("Wrong password")
```
```input
purr
```
```output
Password? Wrong password
```

## Chapter 7: Loops

**1.** A `for` loop counting down, then the message after the loop:

```nya
for number in 10..1:
    purr(number)
purr("Blast off!")
```
```output
10
9
8
7
6
5
4
3
2
1
Blast off!
```

**2.**

```nya
for n in 1..10:
    purr("7 x {n} = {7 * n}")
```
```output
7 x 1 = 7
7 x 2 = 14
7 x 3 = 21
7 x 4 = 28
7 x 5 = 35
7 x 6 = 42
7 x 7 = 49
7 x 8 = 56
7 x 9 = 63
7 x 10 = 70
```

**3.** The first version waits for `catnip`. The second also leaves on `quit`, using `scratch`:

```nya
cat password = ""
while password != "catnip":
    password = meow("Password? ")
purr("Come in")
```
```input
tuna
catnip
```
```output
Password? Password? Come in
```

```nya
cat password = ""
while password != "catnip":
    password = meow("Password? ")
    if password == "quit":
        scratch
if password == "catnip":
    purr("Come in")
else:
    purr("Goodbye")
```
```input
tuna
quit
```
```output
Password? Password? Goodbye
```

## Chapter 8: Lists

**1.**

```nya
cat foods = ["tuna", "pizza", "rice", "apples", "soup"]
purr(foods[0])
purr(foods[-1])
purr(len(foods))
```
```output
tuna
soup
5
```

**2.**

```nya
cat numbers = [3, 8, 1, 9, 4]
for number in numbers:
    purr(number * 2)
purr(sorted(numbers))
```
```output
6
16
2
18
8
[1, 3, 4, 8, 9]
```

**3.**

```nya
cat multiples = []
for n in 1..10:
    multiples.append(n * 5)
purr(multiples)
purr(sum(multiples))
```
```output
[5, 10, 15, 20, 25, 30, 35, 40, 45, 50]
275
```

## Chapter 9: Functions

**1.**

```nya
think shout(word):
    purr(word.upper() + "!!!")

shout("meow")
shout("hello")
```
```output
MEOW!!!
HELLO!!!
```

**2.**

```nya
think bigger(a, b):
    if a > b:
        bring_back a
    bring_back b

purr(bigger(3, 8))
purr(bigger(10, 2))
```
```output
8
10
```

**3.**

```nya
think average(numbers):
    bring_back sum(numbers) / len(numbers)

purr(round(average([2, 4, 9]), 2))
```
```output
5.0
```

## Chapter 10: Reading error messages

**1.** A `SyntaxError` on line 2: the `for` line has no colon at the end. Nyathon says what it expected, and the `^` points at the end of the line:

```nya-error
cat names = ["Mochi", "Cookie"]
for name in names
    purr(name)
```
```output
HISS! SyntaxError: Expected ':' after the loop header, found the end of the line.

  File: example.nya
  Line: 2
  Column: 18

    2 | for name in names
      |                  ^
```

**2.** A `ZeroDivisionError`, pointing at the `/` on line 2:

```nya-error
cat zero = 0
purr(10 / zero)
```
```output
HISS! ZeroDivisionError: Division by zero.

  File: example.nya
  Line: 2
  Column: 9

    2 | purr(10 / zero)
      |         ^

  Traceback (most recent call last):
    example.nya:2  in <main>
```

**3.** The `IndexError` happens inside `second` (line 2), which was called from line 4 in the main program. The traceback lists the main program first and `second()` last:

```nya-error
think second(items):
    bring_back items[1]

purr(second(["only one"]))
```
```output
HISS! IndexError: Index 1 is out of range for a list of length 1.

  File: example.nya
  Line: 2
  Column: 21

    2 |     bring_back items[1]
      |                     ^

  Traceback (most recent call last):
    example.nya:4  in <main>
    example.nya:2  in second()
```

## Chapter 11: The guessing game

**1.** A game from 1 to 20 with 5 tries. With the seed in, the secret is always the same, so this run uses up all five tries on wrong guesses:

```nya
adopt random

think ask_for_number(prompt):
    while awake:
        cat text = meow(prompt).trim()
        if text.is_digit():
            bring_back int(text)
        purr("Please type a whole number, like 42.")

random.seed(7)
cat secret = random.randint(1, 20)
cat max_tries = 5
cat tries = 0
cat guess = 0
purr("I am thinking of a number from 1 to 20.")
purr("You have {max_tries} tries.")
while guess != secret and tries < max_tries:
    guess = ask_for_number("Your guess: ")
    tries += 1
    if guess < secret:
        purr("Too low!")
    elif guess > secret:
        purr("Too high!")
if guess == secret:
    purr("You got it in {tries} tries!")
else:
    purr("Out of tries. The number was {secret}.")
```
```input
1
2
3
4
5
```
```output
I am thinking of a number from 1 to 20.
You have 5 tries.
Your guess: Too low!
Your guess: Too low!
Your guess: Too low!
Your guess: Too low!
Your guess: Too low!
Out of tries. The number was 15.
```

(For your own play, delete the `random.seed(7)` line.)

**2.** The `Very close!` hint. `abs(guess - secret)` is how far the guess is from the secret:

```nya
adopt random

think ask_for_number(prompt):
    while awake:
        cat text = meow(prompt).trim()
        if text.is_digit():
            bring_back int(text)
        purr("Please type a whole number, like 42.")

random.seed(7)
cat secret = random.randint(1, 100)
cat max_tries = 7
cat tries = 0
cat guess = 0
purr("I am thinking of a number from 1 to 100.")
while guess != secret and tries < max_tries:
    guess = ask_for_number("Your guess: ")
    tries += 1
    if guess < secret:
        purr("Too low!")
    elif guess > secret:
        purr("Too high!")
    if guess != secret and abs(guess - secret) <= 5:
        purr("Very close!")
if guess == secret:
    purr("You got it in {tries} tries!")
else:
    purr("Out of tries. The number was {secret}.")
```
```input
50
97
95
```
```output
I am thinking of a number from 1 to 100.
Your guess: Too low!
Your guess: Too high!
Very close!
Your guess: You got it in 3 tries!
```

**3.** A rating after a win, with `if`, `elif` and `else`:

```nya
adopt random

think ask_for_number(prompt):
    while awake:
        cat text = meow(prompt).trim()
        if text.is_digit():
            bring_back int(text)
        purr("Please type a whole number, like 42.")

random.seed(7)
cat secret = random.randint(1, 100)
cat max_tries = 7
cat tries = 0
cat guess = 0
purr("I am thinking of a number from 1 to 100.")
while guess != secret and tries < max_tries:
    guess = ask_for_number("Your guess: ")
    tries += 1
    if guess < secret:
        purr("Too low!")
    elif guess > secret:
        purr("Too high!")
if guess == secret:
    purr("You got it in {tries} tries!")
    if tries <= 3:
        purr("Amazing!")
    elif tries <= 5:
        purr("Good job!")
    else:
        purr("You made it.")
else:
    purr("Out of tries. The number was {secret}.")
```
```input
50
75
90
97
95
```
```output
I am thinking of a number from 1 to 100.
Your guess: Too low!
Your guess: Too low!
Your guess: Too low!
Your guess: Too high!
Your guess: You got it in 5 tries!
Good job!
```


**4.** A game from an empty file. One round first, then the loop, then the score. Your game may look quite different, which is fine:

```nya
adopt random

random.seed(1)
cat score = 0
for round_number in 1..5:
    cat coin = random.choice(["heads", "tails"])
    cat guess = meow("Round {round_number}: heads or tails? ")
    if guess == coin:
        purr("Right, it was {coin}!")
        score += 1
    else:
        purr("No, it was {coin}.")
purr("You scored {score} out of 5.")
```
```input
heads
heads
tails
tails
heads
```
```output
Round 1: heads or tails? No, it was tails.
Round 2: heads or tails? Right, it was heads!
Round 3: heads or tails? No, it was heads.
Round 4: heads or tails? Right, it was tails!
Round 5: heads or tails? No, it was tails.
You scored 2 out of 5.
```

[Back to the contents](README.md)
