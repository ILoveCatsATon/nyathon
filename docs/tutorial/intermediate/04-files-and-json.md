# Chapter 4: Files, `filesystem`, `path` and `json`

[Back to the contents](README.md) | [Previous: Chapter 3](03-modules-and-packages.md) | [Next: Chapter 5, errors](05-errors.md)

Real programs keep things: logs, settings, saved games. Nyathon gives you `open` and `with` for streaming a file, three small modules for everything else, and `json` to turn your data into text and back. References: [`filesystem`](../../reference/library/modules/filesystem.md), [`path`](../../reference/library/modules/path.md), [`json`](../../reference/library/modules/json.md).

Every example below runs in its own empty temporary folder, so the files it writes vanish afterwards. Do the same when you try them: use a scratch folder you do not mind changing.

## `open` and `with`

`open(path)` reads, `open(path, "w")` replaces the file, `open(path, "a")` appends. A file works with `with`, which closes it however the block ends, even on an error (the same mechanism you will build yourself in chapter 5). Looping over a file gives its lines **without** the newline. `read()` gives everything that is left, `lines()` the remaining lines as a list, and `read_line()` the next line.

```nya
with open("log.txt", "w") as out:
    out.write("first\n")
    out.write("second\n")
with open("log.txt", "a") as out:
    out.write("third\n")
with open("log.txt") as f:
    for line in f:
        purr("line:", line)
with open("log.txt") as f:
    purr(f.read_line(), f.lines())
```
```output
line: first
line: second
line: third
first ["second", "third"]
```

Text is UTF-8. A leading byte-order mark is skipped and Windows line endings (CRLF) arrive as plain `\n`, so the same file reads the same everywhere.

## `filesystem`: whole files and folders

For "read it all" and "write it all", the `filesystem` functions are shorter than `open`, and they also create, copy, move and delete things:

```nya
adopt filesystem
filesystem.make_dir("notes/old")                  # parents are made too
filesystem.write_text("notes/today.txt", "buy fish\n")
filesystem.append_text("notes/today.txt", "feed Mochi\n")
purr(filesystem.read_lines("notes/today.txt"))
purr(filesystem.exists("notes/today.txt"), filesystem.is_dir("notes"), filesystem.size("notes/today.txt"))
filesystem.copy("notes/today.txt", "notes/old/monday.txt")
filesystem.move("notes/old/monday.txt", "notes/old/archive.txt")
purr(filesystem.list_dir("notes/old"), sorted(filesystem.list_dir("notes")))
filesystem.delete("notes/old/archive.txt")
filesystem.remove_dir("notes", recursive = awake)  # without recursive a full folder is refused
purr(filesystem.exists("notes"))
```
```output
["buy fish", "feed Mochi"]
awake awake 20
["archive.txt"] ["old", "today.txt"]
asleep
```

Everything that can go wrong is a `FileError` with a plain sentence, so a missing file is something you can catch (more in chapter 5):

```nya
adopt filesystem
investigate:
    filesystem.read_text("no_such_file.txt")
catch FileError as e:
    purr(e.message)
```
```output
Can't read 'no_such_file.txt' (not found).
```

Two safety rules are built in: `remove_dir` refuses a folder that is not empty unless you pass `recursive = awake`, and it refuses drive roots, your home folder and the current folder. Even so, test destructive code in a scratch folder first.

## `path`: names as text

`path` works on file names without touching the disk. Always build paths with `path.join`, never with `"/"`, so that the program works on Windows and Linux alike (`path.sep` is `\` or `/`). `path.join` does not check that anything exists.

```nya
adopt path
cat p = path.join("photos", "cats", "mochi.png")
purr(path.basename(p), path.stem(p), path.extension(p))
purr(path.parts(p) == ["photos", "cats", "mochi.png"], path.basename(path.dirname(p)))
purr(path.basename(path.with_extension(p, ".jpg")), path.is_absolute(p))
```
```output
mochi.png mochi .png
awake cats
mochi.jpg asleep
```

## JSON

JSON is how most programs save structured data, and `json` maps it onto the types you already use: objects are dicts, arrays are lists, `true`/`false`/`null` are `awake`/`asleep`/`void`, and numbers are ints or floats. `json.stringify` writes text, `json.parse` reads it, and `json.write(path, value)` and `json.read(path)` do both steps with a file. `write` indents by 2 and ends the file with a newline.

```nya
adopt json
cat cat_record = {"name": "Mochi", "age": 3, "toys": ["mouse", "ball"], "chipped": asleep, "owner": void}
cat text = json.stringify(cat_record)
purr(text)
purr(json.parse(text) == cat_record)
purr(json.stringify([1, 2.5, "x"], indent = 1))
purr(json.parse("[1, 2.5, true, null]"))
```
```output
{"name": "Mochi", "age": 3, "toys": ["mouse", "ball"], "chipped": false, "owner": null}
awake
[
 1,
 2.5,
 "x"
]
[1, 2.5, awake, void]
```

Three things to know. JSON text contains braces, which interpolate in normal strings, so write it as a raw string in single quotes, `r'{"a": 1}'`. Tuples become arrays, and read back as lists. And only plain data can be written: sets, ranges, functions and clan instances are a `JSONError`, so convert your own clans to dicts yourself (the project in chapter 8 does).

```nya
adopt json
cat text = r'{"name": "Mochi", "toys": ["mouse"]}'
cat data = json.parse(text)
purr(data["toys"][0], data.get("age", "unknown"))
investigate:
    json.parse(r'{"name": ')
catch JSONError as e:
    purr(e.message, "at line", e.line, "column", e.column)
investigate:
    json.stringify({1, 2})
catch JSONError as e:
    purr(e.message)
```
```output
mouse unknown
Unexpected end of JSON text (line 1, column 10). at line 1 column 10
Can't turn a set into JSON.
```

`JSONError` is a kind of `ValueError`, and a bad parse tells you the line and column.

## Save and load

The usual pattern is two small functions. The first run has no file yet, so `load` takes a fallback (you can also catch the `FileError`, as chapter 5 shows):

```nya
adopt json
adopt filesystem

think load(file, fallback):
    if not filesystem.exists(file):
        bring_back fallback
    bring_back json.read(file)

think save(file, data):
    json.write(file, data)

cat scores = load("scores.json", {})
scores["Mochi"] = scores.get("Mochi", 0) + 10
save("scores.json", scores)
cat again = load("scores.json", {})
purr(again)
purr(filesystem.read_text("scores.json"))
```
```output
{"Mochi": 10}
{
  "Mochi": 10
}
```

## Exercises

1. Write `count_lines(file)` that returns how many lines a text file has, using `with open(...)`. Test it on a file you wrote with `filesystem.write_text`.
2. Make `todo.json` hold a list of strings. Write `add(item)` that loads the list (an empty one if the file is missing), appends and saves.
3. What does `json.stringify({"a": (1, 2)})` print, and what does `json.parse` of that give back? Why is it not equal to the original?

The answers are in [answers.md](answers.md).

[Next: Chapter 5, errors](05-errors.md)
