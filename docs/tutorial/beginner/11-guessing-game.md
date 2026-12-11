# Chapter 11: The guessing game

[Back to the contents](README.md) | [Previous: Chapter 10](10-error-messages.md)

Time to put everything together. We will build a game where the computer secretly picks a number from 1 to 100, and you try to guess it. After each guess the computer says "Too low!" or "Too high!". We will build it in six small steps. Each step is a complete program that you can type in and run, and each one adds one idea.

Remember from Chapter 5 that in this tutorial's checked examples the answers you type appear in an `input` box and are not echoed in the output. When you play for real, you will see your own typing.

## Step 1: one guess

First the heart of the game: compare a guess with a secret. For now the secret is fixed at 42, and you only get one guess.

```nya
cat secret = 42
cat guess = int(meow("Your guess: "))
if guess < secret:
    purr("Too low!")
elif guess > secret:
    purr("Too high!")
else:
    purr("You got it!")
```
```input
50
```
```output
Your guess: Too high!
```

This uses `meow` and `int` (Chapter 5) and `if`, `elif` and `else` (Chapter 6). Try it with 42 and with 10.

## Step 2: keep asking

One guess is not much of a game. We need a loop (Chapter 7). A `while` loop is right here, because we do not know how many guesses the player will need. We keep going **while the guess is not the secret**. The variable `guess` must exist before the loop starts, so we give it a starting value of 0 that can never be right.

```nya
cat secret = 42
cat guess = 0
while guess != secret:
    guess = int(meow("Your guess: "))
    if guess < secret:
        purr("Too low!")
    elif guess > secret:
        purr("Too high!")
purr("You got it!")
```
```input
50
30
42
```
```output
Your guess: Too high!
Your guess: Too low!
Your guess: You got it!
```

Notice that the `else` is gone. The loop ends by itself when the guess equals the secret, and then the program runs `purr("You got it!")`, which is not indented, so it belongs to the part after the loop.

## Step 3: count the tries

Players like to know how they did. We add a variable `tries` that starts at 0, and add 1 to it for every guess (Chapter 3). When the game is over we can say how many it took.

```nya
cat secret = 42
cat guess = 0
cat tries = 0
while guess != secret:
    guess = int(meow("Your guess: "))
    tries += 1
    if guess < secret:
        purr("Too low!")
    elif guess > secret:
        purr("Too high!")
purr("You got it in {tries} tries!")
```
```input
50
30
42
```
```output
Your guess: Too high!
Your guess: Too low!
Your guess: You got it in 3 tries!
```

## Step 4: a secret that is different every time

A fixed 42 is boring, because after the first game you know the answer. We want the computer to pick a random number. Nyathon keeps its random tools in a **module**. A module is a ready-made toolbox of extra commands that you fetch with the word `adopt`:

```text
adopt random
```

After that, `random.randint(1, 100)` means "use the `randint` tool from `random`", and it gives a random **whole number between 1 and 100, both included**.

One thing about computers: they cannot truly roll dice. The numbers come from a recipe that only *looks* random. The recipe starts from a number called the **seed**, and the same seed always gives the same "random" numbers. This is handy for us: with `random.seed(7)` the secret is always 95, so the examples in this tutorial always print the same thing. For the real game you will remove that line, and the secret will be different each time. Here is step 4, with the seed in:

```nya
adopt random

random.seed(7)
cat secret = random.randint(1, 100)
cat guess = 0
cat tries = 0
purr("I am thinking of a number from 1 to 100.")
while guess != secret:
    guess = int(meow("Your guess: "))
    tries += 1
    if guess < secret:
        purr("Too low!")
    elif guess > secret:
        purr("Too high!")
purr("You got it in {tries} tries!")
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
```

Each guess halves the range of numbers left, so you can always find a number from 1 to 100 in seven guesses if you pick the middle each time.

## Step 5: typing that is not a number

Right now typing `cat` crashes the game with a `ValueError`, as you saw in Chapter 5. We want the game to refuse such typing and ask again. First, a tool for checking. The string method `is_digit()` (Chapter 4 showed methods) answers `awake` when a text is not empty and has only the digits 0 to 9, and `asleep` otherwise:

```nya-repl
nya> "42".is_digit()
awake

nya> "cat".is_digit()
asleep

nya> "".is_digit()
asleep
```

Now a function (Chapter 9) called `ask_for_number` that asks, checks, and asks again until the typing is a whole number. Its `while awake:` loop is meant to run forever. It ends only when `bring_back` hands a number back and the function stops. `trim()` first removes stray spaces. The game below uses it in place of `int(meow(...))`:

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
cat guess = 0
cat tries = 0
purr("I am thinking of a number from 1 to 100.")
while guess != secret:
    guess = ask_for_number("Your guess: ")
    tries += 1
    if guess < secret:
        purr("Too low!")
    elif guess > secret:
        purr("Too high!")
purr("You got it in {tries} tries!")
```
```input
50
cat
75
90
97
95
```
```output
I am thinking of a number from 1 to 100.
Your guess: Too low!
Your guess: Please type a whole number, like 42.
Your guess: Too low!
Your guess: Too low!
Your guess: Too high!
Your guess: You got it in 5 tries!
```

The mistyped `cat` was refused, and it did not use up a try, because `tries += 1` only happens after a real number came back.

## Step 6: a limit on the tries

One last improvement. With a `max_tries` of 7 the game can be lost, which makes winning more fun. We stop the loop in two cases: the player guessed right, or the tries ran out. In words: keep going **while** the guess is wrong **and** there are tries left. `and` is awake only when both sides are (Chapter 6). After the loop we check which case happened:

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
50
cat
75
90
97
95
```
```output
I am thinking of a number from 1 to 100.
You have 7 tries.
Your guess: Too low!
Your guess: Please type a whole number, like 42.
Your guess: Too low!
Your guess: Too low!
Your guess: Too high!
Your guess: You got it in 5 tries!
```

## The finished game, for you to play

This is the same program without the `random.seed` line, so the secret is different every time. It waits for you to type, so it is not run by the tutorial's checks. Save it as `guess.nya` and play it with `nyathon guess.nya`.

```nya
adopt random

think ask_for_number(prompt):
    while awake:
        cat text = meow(prompt).trim()
        if text.is_digit():
            bring_back int(text)
        purr("Please type a whole number, like 42.")

cat secret = random.randint(1, 100)
cat max_tries = 7
cat tries = 0
cat guess = 0
purr("I am thinking of a number from 1 to 100.")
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

You wrote a real game. Everything in it is something you learned in this tutorial.

## Common mistakes

- **Forgetting `adopt random`.** Without it, `random.randint` is a `NameError`: Nyathon does not know the name `random`.
- **Getting the loop condition wrong.** `while guess == secret` stops at once, because the loop only runs while the question is awake. You want `!=`.
- **Putting `tries += 1` outside the loop.** Then it counts once, not per guess. Check the indentation.
- **Leaving `random.seed(7)` in the final game.** The secret would be 95 every time.

## Exercises

1. Change the game so the number is from 1 to 20 and the player has 5 tries.
2. Add a hint: when the guess is wrong by 5 or less, print `Very close!` too. (Tip: `abs(guess - secret)` is the distance, with no minus sign.)
3. After a win, print a rating that depends on the tries: 1 to 3 is `Amazing!`, 4 to 5 is `Good job!`, anything else is `You made it.`

4. **Write a game from an empty file, without copying.** A coin-flip game: the computer flips a coin with `random.choice(["heads", "tails"])` (it picks one item of the list at random). The player types `heads` or `tails` to guess, and the program says whether they were right. Play five rounds and show the score at the end. Tip: write and test one round first, then put it in a loop, then add the score variable. Use `random.seed(1)` while you test, and remove it to play for real.

Answers are in [answers.md](answers.md).

## Where next?

You can now write small programs on your own. Some ideas to practise: a quiz with a list of questions, a number-adding calculator, a program that asks for a list of names and then purrs them sorted. When you are stuck, type `help(name)` at the prompt, for example `help(len)` or `help("for")`. There is a full [library reference](../../reference/library/index.md) of every command, and a [syntax reference](../../reference/syntax.md) for every word of the language, for when you want more detail. Also see the [README](../../../README.md) for what else Nyathon can do.

[Back to the contents](README.md) | [Previous: Chapter 10](10-error-messages.md)
