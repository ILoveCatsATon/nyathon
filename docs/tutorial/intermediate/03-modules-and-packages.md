# Chapter 3: Modules and packages

[Back to the contents](README.md) | [Previous: Chapter 2](02-clans-and-breeds.md) | [Next: Chapter 4, files and JSON](04-files-and-json.md)

Every `.nya` file is a module, and `adopt` brings one in. There is no package manager and no build step: a module is a file, a package is a folder. The rules are in the [syntax reference](../../reference/syntax.md#modules).

## Using a module

You already know the standard library modules (`adopt math`, `adopt json`). Your own files work the same way, because Nyathon looks in this order:

1. the built-in modules (`math`, `json`, ...);
2. the folder of the file that is doing the `adopt`;
3. each folder named in the `NYATHON_PATH` environment variable (separated by `;` on Windows, `:` elsewhere);
4. the `lib` folder next to `nyathon` itself.

A name that is nowhere gives an `ImportError` that lists exactly where it looked. Suppose a folder holds `menu.nya` and `main.nya`:

```text
cafe/
    main.nya
    menu.nya
```

```nya
# menu.nya
fixed PRICES = {"latte": 4, "tea": 3, "cake": 5}

think price_of(item):
    bring_back PRICES[item]

think _tax(amount) => amount * 1.2     # a leading _ means private by convention

if is_main:
    purr("menu.nya was run directly")
```

```nya
# main.nya
adopt menu
from menu adopt price_of as price
purr(menu.price_of("tea"), price("cake"))
```

The forms are the ones from Python with `adopt` in place of `import`: `adopt menu`, `adopt menu as m`, `from menu adopt price_of`, `from menu adopt price_of as price`, and `from menu adopt *`. Two details differ:

- `from m adopt *` skips names that start with `_`. A leading underscore is the only "private" there is; `menu._tax` is still reachable by its full name.
- `adopt` works only at the top level of a file, not inside a function.

## What a module is

A module runs **once**, the first time anyone adopts it, and is cached; its top-level names become its members. `is_main` is `awake` only in the file you started with `nyathon file.nya`, so `if is_main:` is the replacement for Python's `if __name__ == "__main__":`. It is the place for a demo or a test run that should not happen when the file is adopted.

Because the two files above cannot run alone in this tutorial's tests, the block below makes a small package and a module itself with `filesystem` (chapter 4), using raw `r"""..."""` strings so that `{` stays literal, and then adopts them. This one really runs: it shows the once-only load, the three `adopt` forms, `_` names and packages.

```nya
adopt filesystem
filesystem.write_text("greeter.nya", r"""
purr("greeter is loading")
cat default_name = "friend"
cat _hidden = "secret"
think greet(name = default_name) => "Hello, {name}!"
if is_main:
    purr("run directly")
""")
filesystem.make_dir("zoo")
filesystem.write_text("zoo/_index.nya", r"""
from zoo.animals adopt Lion
cat count = 1
""")
filesystem.write_text("zoo/animals.nya", r"""
clan Lion:
    think roar() => "ROAR"
""")

adopt greeter                   # prints "greeter is loading" once
adopt greeter as g              # cached: no second load
from greeter adopt *
purr(greeter.greet(), g.greet("Mochi"), greet("Tom"), default_name)
purr(greeter is g, greeter._hidden, is_main)
investigate:
    purr(_hidden)               # skipped by adopt *
catch NameError as e:
    purr(e.message)

adopt zoo                       # a package: zoo/_index.nya
adopt zoo.animals               # a module inside it
purr(zoo.count, zoo.Lion().roar(), zoo.animals.Lion().roar())
```
```output
greeter is loading
Hello, friend! Hello, Mochi! Hello, Tom! friend
awake secret awake
Undefined variable '_hidden'.
1 ROAR ROAR
```

## Packages

A folder with a file called `_index.nya` is a package: `adopt zoo` runs `zoo/_index.nya` and gives you its names. A folder **without** one cannot be adopted by its bare name (`adopt pets` is an `ImportError` that says so), but a file inside it can: `adopt pets.tabby`. The `_index.nya` is where you decide what the package offers: it can adopt its own parts and re-export them (`from zoo.animals adopt Lion` above makes `zoo.Lion` work). `adopt zoo.animals` binds the name `zoo` (reach the module as `zoo.animals`), while `adopt zoo.animals as animals` binds `animals`.

```text
cafe/
    main.nya
    cafe/
        _index.nya       # from cafe.menu adopt price_of
        menu.nya
        orders.nya
```

Inside a package, its own files adopt each other by the full dotted name (`from cafe.menu adopt price_of`), and that works from any file in the package folder. Two modules that adopt each other are an `ImportError` (`circular import: main.nya → a.nya → b.nya → a.nya`), so move what they share into a third module.

## A module is a good place for

- a clan and the functions that go with it (the café project in chapter 8 does this);
- constants (`fixed`);
- tests: a `test_*.nya` file next to the module, adopting it (chapter 6);
- a demo under `if is_main:`.

A module's globals are not shared: each module has its own, and `pride` reaches only the module it is written in.

## Exercises

1. Write `temperature.nya` with `to_celsius(f)` and `to_fahrenheit(c)`, and a second file that adopts it. Put a tiny self-check under `if is_main:` in the module.
2. Make a package `shapes` whose `_index.nya` re-exports `area` from `shapes/circle.nya`, so that `shapes.area(2)` works.
3. What does `adopt` print when you adopt the same module twice? Why?

The answers are in [answers.md](answers.md).

[Next: Chapter 4, files and JSON](04-files-and-json.md)
