# Chapter 4: Strings

[Back to the contents](README.md) | [Previous: Chapter 3](03-variables-and-numbers.md) | [Next: Chapter 5, purr and meow](05-purr-and-meow.md)

You met strings in Chapter 1: a **string** is a piece of text, written between quote marks. Names, messages and answers typed by a player are all strings. This chapter shows how to build them, join them and take them apart.

## Making a string

Use double quotes or single quotes. They mean the same thing, as long as the opening and closing marks match:

```nya
cat greeting = "Hello"
cat cheer = 'Meow'
purr(greeting, cheer)
```
```output
Hello Meow
```

A string can be empty (`""`) and it can hold digits or symbols. `"42"` is a string that looks like a number, and it is **not** a number: you cannot calculate with it, you can only show it. (Chapter 5 shows how to turn one into the other.)

## Putting values inside a string

Put a variable's name (or a little sum) in curly brackets `{ }` inside a string, and Nyathon fills in its value. This is called **interpolation**, which means "putting something in between":

```nya
cat name = "Mochi"
cat age = 3
purr("My cat is {name}.")
purr("{name} is {age} years old, and {age * 12} months.")
```
```output
My cat is Mochi.
Mochi is 3 years old, and 36 months.
```

This is the easiest way to mix words and numbers. To show real curly brackets, write them twice: `{{` and `}}`.

## Joining and repeating

`+` glues two strings together (the programming word is **concatenation**). `*` with a whole number repeats a string:

```nya
cat first = "Mo"
cat second = "chi"
purr(first + second)
purr("ha" * 3)
purr("-" * 20)
```
```output
Mochi
hahaha
--------------------
```

## Length and letters

`len(text)` counts the characters (letters, digits, spaces and symbols) in the text.

Each character has a **position**, called its **index**. Counting starts at 0, not 1. In `"Mochi"` the letter `M` is at index 0, `o` is at 1, and so on. Write the index in square brackets right after the string. A negative index counts from the end, so `-1` is the last character.

| Index | 0 | 1 | 2 | 3 | 4 |
|---|---|---|---|---|---|
| Letter | M | o | c | h | i |
| Backwards | -5 | -4 | -3 | -2 | -1 |

```nya
cat name = "Mochi"
purr(len(name))
purr(name[0])
purr(name[1])
purr(name[-1])
```
```output
5
M
o
i
```

A piece of a string is a **slice**. `name[0:3]` gives the characters from index 0 up to, but not including, index 3. Leave a number out to go to the start or the end:

```nya
cat name = "Mochi"
purr(name[0:3])
purr(name[2:])
purr(name[:2])
```
```output
Moc
chi
Mo
```

## Things a string can do

A string has built-in helpers called **methods**. You call one by writing a dot after the string, then the method's name and brackets, as in `name.upper()`. A method never changes the original string. It gives you a new one:

```nya
cat name = "Mochi"
purr(name.upper())
purr(name.lower())
purr(name)
purr("  too many spaces  ".trim())
purr("a-b-c".replace("-", "+"))
purr("it is a cat".title())
```
```output
MOCHI
mochi
Mochi
too many spaces
a+b+c
It Is A Cat
```

`upper` makes capitals, `lower` makes small letters, `trim` removes spaces from both ends, `replace(old, new)` swaps every `old` for `new`, and `title` starts every word with a capital. `help` is a built-in command that explains things. Type `help("str")` at the prompt (or look in the [library reference](../../reference/library/types.md)) to see every method of a string.

## Special characters

A backslash `\` inside a string starts a special character. `\n` is a new line, `\t` is a tab, and `\"` is a quote mark that does not end the string:

```nya
purr("one\ntwo")
purr("a\tb")
purr("She said \"meow\".")
```
```output
one
two
a	b
She said "meow".
```

## Common mistakes

**Adding a number to a string.** `+` can add two numbers or glue two strings, but not one of each. Nyathon cannot guess which you meant:

```nya-error
cat age = 3
purr("Mochi is " + age)
```
```output
HISS! TypeError: Can't use '+' with str and int.

  File: example.nya
  Line: 2
  Column: 18

    2 | purr("Mochi is " + age)
      |                  ^

  Traceback (most recent call last):
    example.nya:2  in <main>
```

A `TypeError` means "this kind of value does not go with that action". There are two fixes. The easy one is interpolation: `"Mochi is {age}"`. The other is `str(age)`, which turns a number into a string: `"Mochi is " + str(age)`.

**Asking for a letter that is not there.** `"abc"` has indexes 0, 1 and 2. Index 3 does not exist:

```nya-error
cat word = "abc"
purr(word[3])
```
```output
HISS! IndexError: Index 3 is out of range for a str of length 3.

  File: example.nya
  Line: 2
  Column: 10

    2 | purr(word[3])
      |          ^

  Traceback (most recent call last):
    example.nya:2  in <main>
```

An `IndexError` means "there is no item at that position". The last index is always one less than the length, because counting begins at 0.

**Capital letters.** `"Mochi"` and `"mochi"` are different strings. To compare words without caring about capitals, turn both into small letters with `lower()` first.

## Exercises

1. Declare your name and your favourite number as variables, then purr one sentence that uses both with interpolation.
2. Declare `cat word = "banana"`. Purr its length, its first letter and its last letter.
3. Purr a line of 15 stars, then the word `MEOW` in capitals made from a lower-case variable, then another line of 15 stars.

Answers are in [answers.md](answers.md).

[Back to the contents](README.md) | [Previous: Chapter 3](03-variables-and-numbers.md) | [Next: Chapter 5, purr and meow](05-purr-and-meow.md)
