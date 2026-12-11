# Chapter 8: Lists

[Back to the contents](README.md) | [Previous: Chapter 7](07-loops.md) | [Next: Chapter 9, functions](09-functions.md)

A variable holds one value. But what if you want to keep ten values, like the names of all the cats in a cafe? You do not want ten variables called `cat1`, `cat2`, `cat3`... You want one variable that holds a whole row of values. That is a **list**.

## Making a list

Write the values between square brackets, with commas between them:

```nya
cat toys = ["ball", "mouse", "yarn"]
purr(toys)
cat scores = [10, 7, 9]
purr(scores)
cat nothing = []
purr(nothing)
```
```output
["ball", "mouse", "yarn"]
[10, 7, 9]
[]
```

A list keeps its items **in order**, and the items can be of any kind (even mixed). `[]` is an empty list. Each item has a position called its **index**, and just like in a string, counting starts at 0:

| Index | 0 | 1 | 2 |
|---|---|---|---|
| Item | `"ball"` | `"mouse"` | `"yarn"` |
| Backwards | -3 | -2 | -1 |

```nya
cat toys = ["ball", "mouse", "yarn"]
purr(toys[0])
purr(toys[2])
purr(toys[-1])
purr(toys[0:2])
purr(len(toys))
```
```output
ball
yarn
yarn
["ball", "mouse"]
3
```

Everything you learned for strings works the same here: `[ ]` with an index picks one item, `[0:2]` takes a slice, and `len` counts the items.

## Changing a list

Unlike a string, a list can be changed after you make it. Put a new value at an index to replace an item, and use the list's **methods** (helper commands you call with a dot, as in Chapter 4) to add and remove items:

```nya
cat toys = ["ball", "mouse", "yarn"]
toys[1] = "laser"
purr(toys)
toys.append("box")
purr(toys)
toys.insert(0, "feather")
purr(toys)
toys.remove("ball")
purr(toys)
cat last = toys.pop()
purr(last)
purr(toys)
```
```output
["ball", "laser", "yarn"]
["ball", "laser", "yarn", "box"]
["feather", "ball", "laser", "yarn", "box"]
["feather", "laser", "yarn", "box"]
box
["feather", "laser", "yarn"]
```

- `append(item)` adds an item at the end.
- `insert(index, item)` puts an item at a position and pushes the others along.
- `remove(item)` takes out the first item that equals the one you give.
- `pop()` takes out the last item and gives it back to you, so you can store it. `pop(0)` takes out the first.

Starting with an empty list and `append`ing to it in a loop is the standard way to collect things:

```nya
cat squares = []
for n in 1..5:
    squares.append(n * n)
purr(squares)
```
```output
[1, 4, 9, 16, 25]
```

## Looking things up

`in` asks whether an item is in the list, and gives `awake` or `asleep`. A few built-in commands do sums over a list of numbers:

```nya
cat toys = ["ball", "mouse", "yarn"]
purr("yarn" in toys)
purr("laser" in toys)
cat scores = [5, 2, 9, 1]
purr(sum(scores), max(scores), min(scores))
purr(len(scores))
```
```output
awake
asleep
17 9 1
4
```

`sum` adds the numbers, `max` finds the biggest and `min` the smallest.

## Going through a list

A `for` loop goes through a list one item at a time, just as it went through the letters of a string in Chapter 7:

```nya
cat toys = ["ball", "mouse", "yarn"]
for toy in toys:
    purr("Mochi plays with the {toy}.")
```
```output
Mochi plays with the ball.
Mochi plays with the mouse.
Mochi plays with the yarn.
```

If you also want the position of each item, use `enumerate`. It gives pairs of an index and an item, so the loop names both. The two names `index, toy` each pick up one half of the pair, the first half and the second half. Splitting a pair into separate names like this is called **unpacking**.

```nya
cat toys = ["ball", "mouse", "yarn"]
for index, toy in enumerate(toys):
    purr(index, toy)
```
```output
0 ball
1 mouse
2 yarn
```

Here is a loop that adds up the prices of a list and finds the most expensive one by hand:

```nya
cat prices = [2.5, 10, 4]
cat total = 0
cat most = 0
for price in prices:
    total += price
    if price > most:
        most = price
purr("Total {total}, most expensive {most}")
```
```output
Total 16.5, most expensive 10
```

## Sorting and joining

In the next sentences, `list` is not a real name: it stands for any list of yours. `sorted(list)` gives a new list in order and leaves the original alone. `list.sort()` puts the list itself in order, and `list.reverse()` turns it round. A list of strings can be glued into one string with `", ".join(list)`, and a string can be cut into a list with `split`:

```nya
cat scores = [5, 2, 9, 1]
purr(sorted(scores))
purr(scores)
scores.sort()
scores.reverse()
purr(scores)
cat names = ["Mochi", "Cookie", "Tom"]
purr(", ".join(names))
purr("a b c".split(" "))
```
```output
[1, 2, 5, 9]
[5, 2, 9, 1]
[9, 5, 2, 1]
Mochi, Cookie, Tom
["a", "b", "c"]
```

## Common mistakes

**Asking for an index that is not there.** A list of 3 items has the indexes 0, 1 and 2:

```nya-error
cat toys = ["ball", "mouse", "yarn"]
purr(toys[3])
```
```output
HISS! IndexError: Index 3 is out of range for a list of length 3.

  File: example.nya
  Line: 2
  Column: 10

    2 | purr(toys[3])
      |          ^

  Traceback (most recent call last):
    example.nya:2  in <main>
```

**Removing something that is not in the list.**

```nya-error
cat toys = ["ball"]
toys.remove("yarn")
```
```output
HISS! ValueError: "yarn" isn't in the list.

  File: example.nya
  Line: 2
  Column: 6

    2 | toys.remove("yarn")
      |      ^^^^^^

  Traceback (most recent call last):
    example.nya:2  in <main>
```

Check with `in` first: `if "yarn" in toys:` and then remove it.

**Inventing a method name.** A list has `append`, not `add`:

```nya-error
cat toys = ["ball"]
toys.add("yarn")
```
```output
HISS! AttributeError: list has no attribute 'add'.

  File: example.nya
  Line: 2
  Column: 1

    2 | toys.add("yarn")
      | ^^^^

  Traceback (most recent call last):
    example.nya:2  in <main>
```

An `AttributeError` means "this kind of thing does not have what you asked for". Type `help("list")` at the prompt to see every method a list has.

## Exercises

1. Make a list of five of your favourite foods. Purr the first, the last, and how many there are.
2. Make a list of the numbers 3, 8, 1, 9, 4. Use a loop to purr each number doubled, then purr the list in sorted order.
3. Start with an empty list. Use a loop to append the first ten multiples of 5 (5, 10, ..., 50), then purr the list and the sum of its items.

Answers are in [answers.md](answers.md).

[Back to the contents](README.md) | [Previous: Chapter 7](07-loops.md) | [Next: Chapter 9, functions](09-functions.md)
