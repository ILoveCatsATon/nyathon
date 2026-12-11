# Nyathon for programmers

A tutorial for someone who already programs, most likely in Python, and wants to write real programs in Nyathon. It starts with how Nyathon differs from what you know, then covers what bigger programs need, and ends with a small multi-file project with tests. If you have never programmed, start with the [beginner tutorial](../beginner/README.md) instead.

The chapters are short and dense. Every example is run by the test suite, so what you read is what happens. Where an example involves several files (modules, packages, the café project), the tutorial shows the files and then runs a one-file version that writes them itself, and it says so each time. The exercises have answers in [answers.md](answers.md); try them first.

1. [From Python to Nyathon](01-python-to-nyathon.md): the Python-to-Nyathon word table and the surprises (declaration, scope, ranges, numbers, truthiness, strings, equality).
2. [Clans and breeds](02-clans-and-breeds.md): classes, data clans, inheritance with `elder`, hooks and operators, enums that carry data.
3. [Modules and packages](03-modules-and-packages.md): `adopt`, where files are found, `is_main`, `_index.nya` packages.
4. [Files, `filesystem`, `path` and `json`](04-files-and-json.md): reading, writing, paths, saving and loading data.
5. [Errors, `defer` and `with`](05-errors.md): `investigate`/`catch`/`always`, `hiss` and `insist`, your own errors, cleanup.
6. [Testing](06-testing.md): the `testing` module and `nyathon --test`.
7. [Pipes and `match`](07-pipes-and-match.md): `|>` pipelines and pattern matching.
8. [Project: a cat café manager](08-cat-cafe.md): clans, a breed, a module, JSON save and load, and tests, together.

When you want details, the [syntax reference](../../reference/syntax.md) has an entry for every keyword and operator, and the [library reference](../../reference/library/index.md) covers the built-ins, types, errors and modules. Back to the [Nyathon README](../../../README.md).
