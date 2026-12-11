# Chapter 8: Project, a cat café manager

[Back to the contents](README.md) | [Previous: Chapter 7](07-pipes-and-match.md)

Time to use everything together. The program manages a small cat café: resident cats with moods, a menu with stock, sales, a report, and saving everything to a JSON file and loading it back. It has a module with the logic, a short main program, and a test file. It uses clans and a breed (chapter 2), your own module (3), JSON and files (4), your own errors (5), tests (6), and a pipe (7).

```text
cafe/
    cafe.nya         the module: errors, a breed, clans, save and load
    main.nya         the program you run: nyathon main.nya
    test_cafe.nya    the tests: nyathon --test .
```

## The module and the program

The block below is the whole program, and it **runs** in this tutorial's tests, which can only run one file at a time. So its first statement writes `cafe.nya` itself, from the text between the triple quotes (a raw string, so the braces stay literal), and everything after that statement is `main.nya`. In your own project, copy the text between the quotes into `cafe.nya`, and the rest into `main.nya`.

```nya
adopt filesystem
filesystem.write_text("cafe.nya", r"""
adopt json
adopt filesystem

# ---- errors ----
clan CafeError(Error):
    nap

clan UnknownItem(CafeError):
    think born(name):
        elder.born("there is no '{name}' on the menu")

clan OutOfStock(CafeError):
    think born(name):
        elder.born("we are out of {name}")
        myself.item = name

# ---- a breed for the resident cats' moods ----
breed Mood:
    SLEEPY
    PLAYFUL
    GRUMPY

think mood_named(text):
    for mood in Mood:
        if mood.name == text:
            bring_back mood
    hiss ValueError("no mood called '{text}'")

# ---- clans ----
clan Resident:
    think born(name, mood = Mood.SLEEPY):
        myself.name = name
        myself.mood = mood
    think to_string() => "{myself.name} ({myself.mood.name})"
    think to_data() => {"name": myself.name, "mood": myself.mood.name}
    @static
    think from_data(data) => Resident(data["name"], mood_named(data["mood"]))

clan MenuItem:
    cat name: str
    cat cents: int

think money(cents) => "${cents // 100}.{cents % 100:02d}"

clan Cafe:
    think born(name):
        myself.name = name
        myself.residents = []
        myself.menu = {}
        myself.stock = {}
        myself.sales = []

    think adopt_cat(name, mood = Mood.SLEEPY):
        myself.residents.append(Resident(name, mood))

    think add_item(name, cents, stock):
        myself.menu[name] = MenuItem(name, cents)
        myself.stock[name] = stock

    think sell(name, count = 1):
        if name not in myself.menu:
            hiss UnknownItem(name)
        if myself.stock[name] < count:
            hiss OutOfStock(name)
        myself.stock[name] -= count
        myself.sales.append({"item": name, "count": count})
        bring_back myself.menu[name].cents * count

    @property
    think revenue():
        cat total = 0
        for sale in myself.sales:
            total += myself.menu[sale["item"]].cents * sale["count"]
        bring_back total

    think report():
        cat lines = ["{myself.name}: {len(myself.residents)} cats, revenue {money(myself.revenue)}"]
        for item in myself.menu.values():
            lines.append("  {item.name}: {myself.stock[item.name]} left at {money(item.cents)}")
        bring_back "\n".join(lines)

    think save(file):
        json.write(file, {
            "name": myself.name,
            "residents": [r.to_data() for r in myself.residents],
            "menu": [[i.name, i.cents, myself.stock[i.name]] for i in myself.menu.values()],
            "sales": myself.sales,
        })

    @static
    think load(file):
        cat data = json.read(file)
        cat cafe = Cafe(data["name"])
        for r in data["residents"]:
            cafe.residents.append(Resident.from_data(r))
        for [name, cents, stock] in data["menu"]:
            cafe.add_item(name, cents, stock)
        cafe.sales = data["sales"]
        bring_back cafe
""")
from cafe adopt Cafe, Mood, OutOfStock, UnknownItem, money

cat shop = Cafe("Whisker Corner")
shop.adopt_cat("Mochi", Mood.PLAYFUL)
shop.adopt_cat("Cookie", Mood.GRUMPY)
shop.add_item("latte", 450, 2)
shop.add_item("cake", 525, 5)

for [item, count] in [["latte", 1], ["cake", 2], ["latte", 5], ["soup", 1]]:
    investigate:
        cat cost = shop.sell(item, count)
        purr("sold {count} {item} for {money(cost)}")
    catch OutOfStock | UnknownItem as e:
        purr("sorry:", e.message)

purr(shop.report())
purr("items sold:", shop.sales |> map(kitten(s): s["count"], _) |> sum)

shop.save("whisker_corner.json")
cat again = Cafe.load("whisker_corner.json")
purr(again.report() == shop.report(), again.residents)
```
```output
sold 1 latte for $4.50
sold 2 cake for $10.50
sorry: we are out of latte
sorry: there is no 'soup' on the menu
Whisker Corner: 2 cats, revenue $15.00
  latte: 1 left at $4.50
  cake: 3 left at $5.25
items sold: 3
awake [Mochi (PLAYFUL), Cookie (GRUMPY)]
```

Read the module in this order:

- **Errors.** `CafeError` is the family; `UnknownItem` and `OutOfStock` build their own messages in `born` and `OutOfStock` also keeps the `item`. `main` catches `OutOfStock | UnknownItem` together, and a caller who only cares that "the café said no" could catch `CafeError`.
- **`Mood` is a breed**, and `mood_named` turns the saved text back into a variant by looping over the breed. JSON cannot hold a breed variant (only plain data), so the clan stores `mood.name`.
- **`MenuItem` is a data clan**: typed fields and no `born`, so `MenuItem("latte", 450)` and a readable display come free. Prices are whole cents because `450` is exact and `4.5` is a float; `money` formats them with `{cents % 100:02d}`.
- **`Resident` converts to and from plain data** (`to_data`, and the `@static` `from_data`). Keep that conversion next to the clan it belongs to.
- **`Cafe`** keeps its state in `born`, never in clan-level `cat` attributes, so two cafés never share a list. `revenue` is an `@property`, so it reads like a field and is always up to date. `sell` checks before it changes anything, so a refused sale leaves the stock alone.
- **`save` and `load`**: `save` builds a dict of plain lists and dicts and hands it to `json.write`; `load` is `@static` (called as `Cafe.load(file)`, no `myself`) and rebuilds the clans. The `for [name, cents, stock] in ...` line unpacks each saved row.

In `main`, notice the pipe that adds up the units sold, `shop.sales |> map(kitten(s): s["count"], _) |> sum`, and that `shop.report() == again.report()` checks the round trip through the file.

## The tests

The tests sit next to `cafe.nya`, so `from cafe adopt ...` finds it. They cover the happy path, both refusals (and that a refusal changes nothing), the helpers, and the save-and-load round trip, which writes to the system temp folder and deletes the file with `defer` even if the test fails. This file cannot run alone in this tutorial's tests either, so it is shown unrun; its real output is below it.

```nya
# test_cafe.nya
adopt testing
adopt filesystem
adopt path
adopt os
from cafe adopt Cafe, Mood, Resident, OutOfStock, UnknownItem, mood_named, money

think small_cafe():
    cat shop = Cafe("Test Corner")
    shop.adopt_cat("Mochi", Mood.PLAYFUL)
    shop.add_item("latte", 450, 2)
    bring_back shop

@testing.test
think selling_lowers_stock_and_returns_the_price():
    cat shop = small_cafe()
    testing.expect_equal(shop.sell("latte"), 450)
    testing.expect_equal(shop.stock["latte"], 1)

@testing.test
think revenue_adds_up_every_sale():
    cat shop = small_cafe()
    shop.sell("latte")
    shop.sell("latte")
    testing.expect_equal(shop.revenue, 900)

@testing.test
think unknown_and_sold_out_items_are_refused():
    cat shop = small_cafe()
    testing.expect_hiss(UnknownItem, kitten(): shop.sell("soup"))
    testing.expect_hiss(OutOfStock, kitten(): shop.sell("latte", 3))
    testing.expect_equal(shop.revenue, 0)

@testing.test
think money_has_two_decimals():
    testing.expect_equal(money(1500), "$15.00")
    testing.expect_equal(money(405), "$4.05")

@testing.test
think moods_are_found_by_name():
    testing.expect_equal(mood_named("GRUMPY"), Mood.GRUMPY)
    testing.expect_hiss(ValueError, kitten(): mood_named("hungry"))

@testing.test
think saving_and_loading_gives_the_same_cafe():
    cat file = path.join(os.temp_dir(), "cafe_test_{os.pid()}.json")
    defer filesystem.delete(file)
    cat shop = small_cafe()
    shop.sell("latte")
    shop.save(file)
    cat copy = Cafe.load(file)
    testing.expect_equal(copy.report(), shop.report())
    testing.expect_equal(copy.residents[0].mood, Mood.PLAYFUL)
```

```sh
nyathon --test .
```

```text
== ./test_cafe.nya
PASS selling_lowers_stock_and_returns_the_price
PASS revenue_adds_up_every_sale
PASS unknown_and_sold_out_items_are_refused
PASS money_has_two_decimals
PASS moods_are_found_by_name
PASS saving_and_loading_gives_the_same_cafe
6 tests: 6 passed, 0 failed
Total: 1 file, 6 tests: 6 passed, 0 failed
```

A cheap way to see what the tests protect: in `cafe.nya` change `<` to `<=` in the stock check of `sell`, run `nyathon --test .`, and watch `revenue_adds_up_every_sale` fail (the last latte can no longer be sold), with the error and its line. Then change it back.

## Where to go next

- Read orders from the player with `meow` and run them with a `match` over the words, like the command interpreter in chapter 7.
- Add `Cafe.on_menu()` as a generator with `drop`, and loop over it.
- Keep a second module, `money.nya`, for the formatting, and adopt it from `cafe.nya`.
- Look through the [library reference](../../reference/library/index.md) for `time` (timestamps on sales), `collections.group_by` (sales per item) and `statistics`.
- The [syntax reference](../../reference/syntax.md) has one entry for every keyword and operator.

## Exercises

1. Add a `restock(name, count)` method, a test for it, and make it raise `UnknownItem` for items that are not on the menu.
2. Give `Resident` a `take_nap()` method that changes the mood to `SLEEPY` (`nap` itself is a keyword, so it cannot be a method name), and check that the mood survives save and load.
3. Make `Cafe.load` raise a clear `CafeError` (not a bare `KeyError`) when the file lacks a `"menu"` key, and write a test with `expect_hiss`.

The answers are in [answers.md](answers.md).

Back to the [contents](README.md), or to the [Nyathon README](../../../README.md).
