# Nyathon documentation: start here

Nyathon is a cat-themed, Python-like programming language. These pages teach it at three levels and then look every keyword, operator, built-in and module up. Every example in them is run by the test suite, so what you read is what the interpreter really prints.

## Pick a tutorial

- **[Beginner](tutorial/beginner/README.md)**: you have never programmed. Eleven short chapters (install, the prompt, variables, text, choices, loops, lists, functions, error messages) that end with a number-guessing game you write yourself. Exercises have answers.
- **[Intermediate](tutorial/intermediate/README.md)**: you program in another language, most likely Python. Starts with a Python-to-Nyathon table, then clans and breeds, modules, files and JSON, errors, testing, pipes and `match`, and ends with a small multi-file project with tests. Exercises have answers.
- **[Experienced](tutorial/experienced.md)**: you are evaluating the language and have an afternoon. One dense page on what is different, then generators, async, operator overloading, `--check` and the VS Code extension, the `gui` module, the REPL and `help()`, how it is built, and an honest list of limits.

## Look things up

- **[Syntax reference](reference/syntax.md)**: one entry for every keyword and every operator, each with a runnable example.
- **[Library reference](reference/library/index.md)**: every built-in, type method, error and module. It is generated from the same text that `help()` shows at the prompt, so the two cannot disagree.
- **[STATUS.md](../STATUS.md)**: what is built, what is tested, what is not, and the known bugs. The honest list.
- **[README.md](../README.md)**: building and installing Nyathon.

## How the examples are tested

A code block tagged `nya` is saved as a file and run in a fresh folder. An `output` block right after it holds the exact text it must print, and an `input` block holds what it reads from the keyboard. A `nya-error` block must fail with exactly the error shown, and a `nya-repl` block is a session typed at the `nya>` prompt. A `nya` block with no output block is only checked for mistakes, not run (that is how window examples work without a screen). The library reference is also compared with what the interpreter generates.

To run these checks yourself, build Nyathon (see the [README](../README.md)) and then, from the folder that holds `build.ps1`:

    powershell -ExecutionPolicy Bypass -File build.ps1 test

That runs everything. The docs part alone, on Windows after a build:

    build\runner.exe build\nyathon.exe --docs docs docs\reference\library

It prints `docs: N passed, 0 failed, S skipped` and `reference: fresh` when all is well. The docs checks run on Linux too: `make test` has them wired in, and CI and the Arch VM run them (`docs: 326 passed, 0 failed`; see [STATUS.md](../STATUS.md)).
