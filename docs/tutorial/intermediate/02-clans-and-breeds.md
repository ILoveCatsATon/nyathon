# Chapter 2: Clans and breeds

[Back to the contents](README.md) | [Previous: Chapter 1](01-python-to-nyathon.md) | [Next: Chapter 3, modules and packages](03-modules-and-packages.md)

A `clan` is Nyathon's class. The shape is the same as in Python: fields, methods, inheritance, a few special hooks. The differences are small and mostly about what you no longer have to write. A `breed` is Nyathon's enum, and it is more powerful than most: a variant can carry data. Both are in the [syntax reference](../../reference/syntax.md#clans-and-breeds).

## A first clan

`think born(...)` is the constructor (`__init__`) and `myself` is the object. You never list `myself` as a parameter, and you never write `self.` anywhere; the `to_string` method says how `purr` shows an instance.

```nya
clan Cat:
    think born(name, age = 1):
        myself.name = name
        myself.age = age
    think birthday():
        myself.age += 1
        bring_back myself
    think to_string() => "{myself.name} ({myself.age})"
cat tom = Cat("Tom")
tom.birthday().birthday()
purr(tom, "{tom}", type(tom))
purr(Cat("Mochi", age = 3))
```
```output
Tom (3) Tom (3) <type Cat>
Mochi (3)
```

Writing `self` out of habit gets a friendly error that names `myself` (a `SyntaxError` for a `self` parameter, a `NameError` for `self.x` in a body). Reading a field that was never set is an `AttributeError`; you can add new fields to an instance at any time (`tom.nick = "T"`).

## Fields, attributes and data clans

Inside a clan body, `cat x = value` makes an **attribute shared by the whole clan**, like a Python class attribute, so a list there is shared by every instance. `cat x: type` (with an optional `= default`) declares a **typed field** that each instance holds, and assigning the wrong type later is a `TypeError`.

A clan that has only typed fields and no `born` anywhere in its chain is a **data clan**: it gets a constructor (positional or by name), a readable display and field-by-field `==` for free. That is Nyathon's `@dataclass`.

```nya
clan Point:
    cat x: int
    cat y: int = 0
    think dist2() => myself.x ** 2 + myself.y ** 2
cat p = Point(3, 4)
purr(p, Point(y = 2, x = 1), p == Point(3, 4), p.dist2())
p.x = 10
purr(p)
```
```output
Point(x=3, y=4) Point(x=1, y=2) awake 25
Point(x=10, y=4)
```

```nya-error
clan Point:
    cat x: int
    cat y: int = 0
cat p = Point(1)
p.x = "far"
```
```output
HISS! TypeError: 'x' is declared int but got str "far".

  File: example.nya
  Line: 5
  Column: 3

    5 | p.x = "far"
      |   ^

  Traceback (most recent call last):
    example.nya:5  in <main>
```

```nya
clan Basket:
    cat toys = []            # shared by every Basket!
    think add(toy):
        myself.toys.append(toy)
cat one = Basket()
cat two = Basket()
one.add("mouse")
purr(two.toys, Basket.toys is one.toys)
```
```output
["mouse"] awake
```

If every instance needs its own list, create it in `born`: `myself.toys = []`.

## Inheritance and `elder`

`clan Lion(Cat):` makes a child with everything `Cat` has. There is single inheritance only. `elder` calls the parent's version of a method, which is Python's `super()` without the brackets, and `isinstance` follows the chain. A method found on the clan chain and read through an instance is bound to that instance, so `tom.birthday` is a function you can pass around.

```nya
clan Animal:
    think born(name):
        myself.name = name
    think sound() => "..."
    think intro() => "{myself.name} says {myself.sound()}"
clan Cat(Animal):
    think sound() => "meow"
clan Lion(Cat):
    think born(name):
        elder.born(name + " the lion")
    think sound() => elder.sound().upper() + "!"
cat leo = Lion("Leo")
purr(leo.intro())
purr(isinstance(leo, Cat), isinstance(leo, Animal), isinstance(Cat("x"), Lion))
cat f = leo.intro
purr(f())
```
```output
Leo the lion says MEOW!
awake awake asleep
Leo the lion says MEOW!
```

`elder` works directly inside a method, not inside a function nested in it.

## Static methods and properties

`@static` makes a method that takes no `myself` and is called on the clan. `@property` makes a method read like a field, and `@name.setter` lets you assign to it, which is the place to check values:

```nya
clan Thermometer:
    think born(deg):
        myself._deg = deg
    @static
    think freezing() => 0
    @property
    think deg() => myself._deg
    @deg.setter
    think deg(value):
        insist value >= -273, "colder than possible"
        myself._deg = value
cat t = Thermometer(5)
t.deg = 12
purr(t.deg, Thermometer.freezing())
investigate:
    t.deg = -500
catch InsistError as e:
    purr("refused:", e.message)
```
```output
12 0
refused: colder than possible
```

(A leading `_` in a name means "private by convention", as in Python; nothing enforces it.)

## Hooks: making your clan feel built in

A clan can define methods with special names that the language calls for you: `to_string` (display), `length` (`len`), `contains` (`in`), `iterate` and `next` (looping), `call` (calling the object), `enter` and `leave` (`with`, chapter 5), `hash`, and `think operator ...` for `+ - * / // % ** == < [] []=`. `!=`, `>`, `<=` and `>=` come from `==` and `<`. The left value decides which `operator` runs; there is no reflected `__radd__`, and an instance is always truthy whatever its `length`.

```nya
clan Menu:
    think born(*dishes):
        myself.dishes = list(dishes)
    think length() => len(myself.dishes)
    think contains(dish) => dish in myself.dishes
    think operator +(other):
        bring_back Menu(*myself.dishes, *other.dishes)
    think operator [](i) => myself.dishes[i]
    think iterate():
        myself.pos = 0
        bring_back myself
    think next():
        if myself.pos >= len(myself.dishes):
            hiss StopIteration()
        myself.pos += 1
        bring_back myself.dishes[myself.pos - 1]
    think to_string() => "Menu({", ".join(myself.dishes)})"
cat both = Menu("latte", "tea") + Menu("cake")
purr(both, len(both), "tea" in both, "soup" in both, both[2])
for dish in both:
    purr("-", dish)
```
```output
Menu(latte, tea, cake) 3 awake asleep cake
- latte
- tea
- cake
```

The full list of hooks and operators is in the [syntax reference](../../reference/syntax.md#operator). `operator ==` can be handed a value of any type, so check the type before comparing fields.

## Your own errors are clans

Errors are clans that inherit from `Error` (chapter 5 uses them): `clan OutOfMilk(Error):`. They carry a `message`.

## Breeds: enums that carry data

`breed` lists named variants, one per line. A variant can have a value (`NAME = value`, otherwise counting up from 0), or fields like a tiny data clan (`Circle(radius)`). Variants have `.name` and `.value`, compare with `==`, work as dict keys, and you can loop over the breed (as long as no variant has fields). Variants with fields are taken apart with `match` (chapter 7), which is what makes a breed the right tool for "a value that is one of several shapes".

```nya
breed Size:
    SMALL
    MEDIUM
    LARGE
breed Order:
    Coffee(size)
    Cake(slice)
    Nothing
purr(Size.MEDIUM.name, Size.MEDIUM.value, Size.LARGE == Size.LARGE, len(Size))
for s in Size:
    purr(s.name, s.value)
cat price = {Size.SMALL: 2, Size.LARGE: 4}
purr(price[Size.LARGE])
cat o = Order.Coffee(Size.SMALL)
purr(o, Order.Nothing, o.size)
```
```output
MEDIUM 1 awake 3
SMALL 0
MEDIUM 1
LARGE 2
4
Order.Coffee(size=Size.SMALL) Order.Nothing Size.SMALL
```

## Exercises

1. Write a clan `Stack` with `push(x)`, `pop()` and `peek()` methods and a `length` hook, so that `len(stack)` works. Popping an empty stack should `hiss` a `ValueError`.
2. Write a data clan `Cat` with typed fields `name: str` and `lives: int = 9`, then a child clan `Lion(Cat)`. Does the child still have the free constructor? (Run it and see.)
3. Make a breed `Coin` with `HEADS` and `TAILS`, and a function `flip(coin)` that returns the other one.

The answers are in [answers.md](answers.md).

[Next: Chapter 3, modules and packages](03-modules-and-packages.md)
