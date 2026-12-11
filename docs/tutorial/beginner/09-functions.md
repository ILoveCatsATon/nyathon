# Chapter 9: Functions

[Back to the contents](README.md) | [Previous: Chapter 8](08-lists.md) | [Next: Chapter 10, reading error messages](10-error-messages.md)

You have been using **functions** all along without the name: `purr`, `meow`, `len` and `int` are all functions. A function is a named recipe: a block of instructions that you give a name, so you can run it whenever you like just by saying its name. In this chapter you make your own.

## Why functions?

Imagine your program greets a player in five places. Without functions you would write the same three lines five times, and if you wanted to change the greeting you would have to find and change all five. With a function you write the lines **once**, give them a name, and **call** the function (use it) in five places. Change the recipe once and every call changes.

## Defining a function

You make a function with `think`, because a cat thinks before acting:

```nya
think say_hello():
    purr("Hello!")
    purr("Welcome to the cat cafe.")

say_hello()
say_hello()
```
```output
Hello!
Welcome to the cat cafe.
Hello!
Welcome to the cat cafe.
```

The first three lines **define** the function: `think`, the name (you choose it, with the same rules as variable names), brackets, and a colon. The indented lines are the **body**, the recipe itself, and they work like the block of an `if`. Defining does not run anything. The function runs only when you call it: `say_hello()`, the name with brackets.

A function must be defined **before** the line that calls it, because Nyathon reads the file from top to bottom.

## Giving a function information

Most recipes need ingredients. A function receives them through the brackets. The names in the brackets of the definition are called **parameters**. The values you pass in when you call it are called **arguments**:

```nya
think greet(name):
    purr("Hello, {name}!")

greet("Mochi")
greet("Cookie")
```
```output
Hello, Mochi!
Hello, Cookie!
```

Here `name` is the parameter. In the first call the argument is `"Mochi"`, so `name` holds `"Mochi"` while the body runs. A function can take several parameters, separated by commas:

```nya
think introduce(name, age):
    purr("{name} is {age} years old.")

introduce("Mochi", 3)
introduce("Tom", 12)
```
```output
Mochi is 3 years old.
Tom is 12 years old.
```

The arguments go in the same order as the parameters.

## Default values

A parameter can have a default value, which is used when the caller leaves that argument out. Write `= value` after the parameter. You may also name an argument when you call (`times=2`), which is clearer and lets you give them in any order:

```nya
think greet(name, times=1):
    for turn in 1..times:
        purr("Hello, {name}!")

greet("Mochi")
greet("Cookie", 2)
greet(times=2, name="Tom")
```
```output
Hello, Mochi!
Hello, Cookie!
Hello, Cookie!
Hello, Tom!
Hello, Tom!
```

## Giving an answer back

So far the functions only **show** things. Often you want a function to work something out and hand the answer back, like `len` does. The word for that is `bring_back` (a cat brings back a present). Whatever you bring back is the **return value**, and the call itself takes the place of the answer:

```nya
think double(n):
    bring_back n * 2

purr(double(4))
cat answer = double(10) + 1
purr(answer)
```
```output
8
21
```

When Nyathon reaches `bring_back`, the function stops right there and the answer is handed over. Anything after it in the body does not run. That makes it good for early decisions:

```nya
think size(n):
    if n > 100:
        bring_back "huge"
    if n > 10:
        bring_back "big"
    bring_back "small"

purr(size(500), size(50), size(5))
```
```output
huge big small
```

A function that never reaches a `bring_back` gives back `void`, which means "nothing". That is fine for functions that only show things, like `greet`.

A function can bring back a yes or no answer (`awake` or `asleep`), and then you can use the call directly as the question of an `if`:

```nya
think is_even(n):
    bring_back n % 2 == 0

for number in 1..4:
    if is_even(number):
        purr("{number} is even")
    else:
        purr("{number} is odd")
```
```output
1 is odd
2 is even
3 is odd
4 is even
```

## Variables inside a function

A variable made inside a function belongs to that function. It is created when the function runs and forgotten when it finishes, so the rest of your program cannot see it. That is on purpose: functions are self-contained. What a function needs comes in through the parameters, and what it produces goes out through `bring_back`.

```nya
think rectangle_area(width, height):
    cat area = width * height
    bring_back area

purr(rectangle_area(3, 4))
purr(rectangle_area(10, 2))
```
```output
12
20
```

A function may use a variable that was made outside it, but only to read it. (How to change one is beyond this tutorial. Passing values in and out with parameters and `bring_back` is cleaner anyway.)

## Common mistakes

**Using a function's inner variable outside.**

```nya-error
think make_area():
    cat area = 12

make_area()
purr(area)
```
```output
HISS! NameError: Undefined variable 'area'.

  File: example.nya
  Line: 5
  Column: 6

    5 | purr(area)
      |      ^^^^

  Traceback (most recent call last):
    example.nya:5  in <main>
```

**Calling with the wrong number of arguments.**

```nya-error
think double(n):
    bring_back n * 2

purr(double(1, 2))
```
```output
HISS! TypeError: double() takes 1 argument but got 2.

  File: example.nya
  Line: 4
  Column: 6

    4 | purr(double(1, 2))
      |      ^^^^^^

  Traceback (most recent call last):
    example.nya:4  in <main>
```

**Calling before defining.** The call must come after the `think`:

```nya-error
purr(double(2))

think double(n):
    bring_back n * 2
```
```output
HISS! NameError: 'double' is defined later (line 3).
  Call it after its definition.

  File: example.nya
  Line: 1
  Column: 6

    1 | purr(double(2))
      |      ^^^^^^

  Traceback (most recent call last):
    example.nya:1  in <main>
```

**Forgetting the brackets when calling.** `say_hello` without `()` names the function but does not run it. Nothing happens. And **forgetting `bring_back`**: `n * 2` on its own line computes an answer and throws it away, so the call gives back `void`.

## Exercises

1. Write a function `shout(word)` that purrs the word in capital letters with three exclamation marks after it. Call it twice.
2. Write a function `bigger(a, b)` that brings back the larger of two numbers (do not use `max`). Purr `bigger(3, 8)` and `bigger(10, 2)`.
3. Write a function `average(numbers)` that takes a list and brings back the sum divided by how many there are. Purr the average of `[2, 4, 9]` rounded to 2 places.

Answers are in [answers.md](answers.md).

[Back to the contents](README.md) | [Previous: Chapter 8](08-lists.md) | [Next: Chapter 10, reading error messages](10-error-messages.md)
