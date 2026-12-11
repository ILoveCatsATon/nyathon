# Answers: intermediate tutorial

[Back to the contents](README.md)

Try the exercises first. Every answer below that has output was run by the test suite; the café answers (chapter 8) extend a multi-file project and were run for real, but are shown unrun.

## Chapter 1

**1.** `1..limit` would count down for a limit of 0, so the translation uses `range(1, limit + 1)` (or `1..<limit + 1`):

```nya
think evens_doubled(limit):
    cat result = []
    for n in range(1, limit + 1):
        if n % 2 == 0:
            result.append(n)
    bring_back [n * 10 for n in result]
purr(evens_doubled(6))
purr(evens_doubled(0))
```
```output
[20, 40, 60]
[]
```

**2.**

```nya
think show_to(n):
    for i in 1..<n + 1:
        purr(i)
think show_to_again(n):
    for i in range(1, n + 1):
        purr(i)
show_to(3)
show_to_again(0)
cat n = 0
purr(list(1..n))     # the wrong way: counts 1, 0
```
```output
1
2
3
[1, 0]
```

**3.**

```nya
think counter():
    cat count = 0
    think step():
        outer count
        count += 1
        bring_back count
    bring_back step
cat next_one = counter()
purr(next_one(), next_one(), next_one())
cat other = counter()
purr(other())
```
```output
1 2 3
1
```

## Chapter 2

**1.**

```nya
clan Stack:
    think born():
        myself.items = []
    think push(x):
        myself.items.append(x)
    think pop():
        if len(myself.items) == 0:
            hiss ValueError("the stack is empty")
        bring_back myself.items.pop()
    think peek():
        if len(myself.items) == 0:
            hiss ValueError("the stack is empty")
        bring_back myself.items[-1]
    think length() => len(myself.items)
cat s = Stack()
s.push(1)
s.push(2)
purr(len(s), s.peek(), s.pop(), s.pop(), len(s))
investigate:
    s.pop()
catch ValueError as e:
    purr(e.message)
```
```output
2 2 2 1 0
the stack is empty
```

**2.** Yes, the child keeps the free constructor and adds its own fields after the parent's:

```nya
clan Cat:
    cat name: str
    cat lives: int = 9
clan Lion(Cat):
    cat mane: bool = awake
purr(Cat("Tom"), Lion("Leo"), Lion("Leo", 7, asleep))
```
```output
Cat(name="Tom", lives=9) Lion(name="Leo", lives=9, mane=awake) Lion(name="Leo", lives=7, mane=asleep)
```

**3.**

```nya
breed Coin:
    HEADS
    TAILS
think flip(coin):
    if coin == Coin.HEADS:
        bring_back Coin.TAILS
    bring_back Coin.HEADS
purr(flip(Coin.HEADS), flip(flip(Coin.HEADS)))
```
```output
Coin.TAILS Coin.HEADS
```

## Chapter 3

The modules cannot be separate files inside one test, so each answer writes its files first, exactly as chapter 3 did. In a real project the text between the triple quotes is the file.

**1.**

```nya
adopt filesystem
filesystem.write_text("temperature.nya", r"""
think to_celsius(f) => (f - 32) * 5 / 9
think to_fahrenheit(c) => c * 9 / 5 + 32
if is_main:
    purr(to_celsius(212), to_fahrenheit(100))
""")
adopt temperature
purr(temperature.to_celsius(32), temperature.to_fahrenheit(0))
```
```output
0.0 32.0
```

The `is_main` line stays quiet when the module is adopted; run `nyathon temperature.nya` and it prints `100.0 212.0`.

**2.**

```nya
adopt filesystem
filesystem.make_dir("shapes")
filesystem.write_text("shapes/circle.nya", r"""
think area(r) => 3 * r * r
""")
filesystem.write_text("shapes/_index.nya", r"""
from shapes.circle adopt area
""")
adopt shapes
purr(shapes.area(2))
```
```output
12
```

**3.** Nothing the second time. A module runs once, the first time it is adopted, and is then cached; later `adopt`s (and `from ... adopt`) only bind names to the module that already exists. Chapter 3's `greeter` block shows `greeter is loading` printed a single time.

## Chapter 4

**1.**

```nya
adopt filesystem
think count_lines(file):
    cat total = 0
    with open(file) as f:
        for line in f:
            total += 1
    bring_back total
filesystem.write_text("three.txt", "a\nb\nc\n")
purr(count_lines("three.txt"))
```
```output
3
```

**2.**

```nya
adopt json
adopt filesystem
think add(item):
    cat items = []
    if filesystem.exists("todo.json"):
        items = json.read("todo.json")
    items.append(item)
    json.write("todo.json", items)
    bring_back items
add("feed Mochi")
purr(add("wash bowls"))
```
```output
["feed Mochi", "wash bowls"]
```

**3.** A tuple is written as a JSON array, and an array is read back as a list, so the round trip gives a list and `[1, 2] != (1, 2)`:

```nya
adopt json
cat text = json.stringify({"a": (1, 2)})
purr(text)
purr(json.parse(text), json.parse(text) == {"a": (1, 2)})
```
```output
{"a": [1, 2]}
{"a": [1, 2]} asleep
```

## Chapter 5

**1.**

```nya
think parse_age(text):
    investigate:
        cat age = int(text)
    catch ValueError:
        hiss ValueError("'{text}' is not a whole number")
    if age < 0 or age > 150:
        hiss ValueError("{age} is not a believable age")
    bring_back age
for text in ["7", "cat", "200"]:
    investigate:
        purr("age", parse_age(text))
    catch ValueError as e:
        purr("hiss:", e.message)
```
```output
age 7
hiss: 'cat' is not a whole number
hiss: 200 is not a believable age
```

**2.**

```nya
clan Indent:
    think enter():
        purr("<")
        bring_back myself
    think leave(err):
        purr(">")
with Indent():
    purr("inside")
investigate:
    with Indent():
        purr("about to fail")
        int("cat")
catch ValueError:
    purr("caught outside")
```
```output
<
inside
>
<
about to fail
>
caught outside
```

**3.** The body runs, then the deferred expression, and the caller gets the value:

```nya
think f():
    defer purr("bye")
    purr("working")
    bring_back 5
purr("got", f())
```
```output
working
bye
got 5
```

## Chapter 6

**1.**

```nya
adopt testing
think is_palindrome(text):
    if type(text) != str:
        hiss TypeError("is_palindrome needs text")
    cat letters = text.lower().replace(" ", "")
    bring_back letters == letters.reverse()
testing.test("plain palindrome", kitten(): testing.expect(is_palindrome("level")))
testing.test("with spaces and capitals", kitten(): testing.expect(is_palindrome("Never odd or even")))
testing.test("not a palindrome", kitten(): testing.expect(not is_palindrome("cat")))
testing.test("empty string", kitten(): testing.expect(is_palindrome("")))
testing.test("refuses a number", kitten(): testing.expect_hiss(TypeError, kitten(): is_palindrome(5)))
testing.run()
```
```output
PASS plain palindrome
PASS with spaces and capitals
PASS not a palindrome
PASS empty string
PASS refuses a number
5 tests: 5 passed, 0 failed
```

**2.** `0.1 + 0.2` is `0.30000000000000004` in binary floating point, so `==` is false. `testing.expect_close(0.1 + 0.2, 0.3)` accepts a tiny difference (1e-9 unless you pass `tol`).

**3.** Break `double` in `pet.nya` (say `n * 3`) and `nyathon --test .` prints `FAIL doubles` with the message `expect_equal failed: got 12, want 8.`, the file and line of the failing test, a summary line, and exits with 1.

## Chapter 7

**1.**

```nya
purr([3, 1, 2] |> sorted |> reversed |> "-".join)
```
```output
3-2-1
```

**2.**

```nya
think shipping(order):
    bring_back match order:
        case {"weight": w} if w > 20 => 15
        case {"weight": w} if w >= 1 => 5
        case _ => 0
purr(shipping({"item": "tea", "weight": 2}), shipping({"item": "sofa", "weight": 40}), shipping({"item": "gift card"}))
```
```output
5 15 0
```

**3.**

```nya
breed Command:
    Go(direction)
    Drop(item)
    Quit

think parse(line):
    bring_back match line.split(" "):
        case ["go", d] => Command.Go(d)
        case ["drop", item] => Command.Drop(item)
        case ["quit"] => Command.Quit
        case _ => void

think run(cmd):
    match cmd:
        case Command.Go(d):
            purr("You walk", d)
        case Command.Drop(item):
            purr("You drop the", item)
        case Command.Quit:
            purr("Bye")
        case void:
            purr("Hiss?")

for line in ["go south", "drop fish", "sing", "quit"]:
    run(parse(line))
```
```output
You walk south
You drop the fish
Hiss?
Bye
```

## Chapter 8

These change the project's files, so they are shown in place and were run in a real copy of the project (`nyathon --test .` ended with `9 tests: 9 passed, 0 failed`).

**1.** In `cafe.nya`, inside `clan Cafe`, after `sell`:

```nya
clan Cafe:
    think restock(name, count):
        if name not in myself.menu:
            hiss UnknownItem(name)
        myself.stock[name] += count
```

And in `test_cafe.nya`:

```nya
adopt testing
from cafe adopt Cafe, Mood, UnknownItem

think small_cafe():
    cat shop = Cafe("Test Corner")
    shop.add_item("latte", 450, 2)
    bring_back shop

@testing.test
think restock_adds_stock():
    cat shop = small_cafe()
    shop.restock("latte", 3)
    testing.expect_equal(shop.stock["latte"], 5)
    testing.expect_hiss(UnknownItem, kitten(): shop.restock("soup", 1))
```

**2.** In `clan Resident`:

```nya
clan Resident:
    think born(name, mood = Mood.SLEEPY):
        myself.name = name
        myself.mood = mood
    think take_nap():
        myself.mood = Mood.SLEEPY
```

The mood is saved as `mood.name` and `mood_named` brings it back, so the nap survives saving without changing `save` or `load`. A test saves a café after `shop.residents[0].take_nap()`, loads it, and expects `Mood.SLEEPY`.

**3.** In `Cafe.load`, right after `cat data = json.read(file)`:

```nya
clan Cafe:
    @static
    think load(file):
        cat data = json.read(file)
        for key in ["name", "residents", "menu", "sales"]:
            if key not in data:
                hiss CafeError("{file} is not a café file: it has no '{key}'")
        bring_back data
```

(`bring_back data` stands in for the rest of the real method.) The test writes a file such as `{"name": "x", "residents": [], "sales": []}` with `filesystem.write_text` and checks `testing.expect_hiss(CafeError, kitten(): Cafe.load(file))`.
