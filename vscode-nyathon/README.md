# Nyathon for VS Code

Support for the Nyathon language (`.nya` files).

## What is in 0.6.0
- Syntax highlighting for every keyword, strings with `{templates}`, numbers, comments and
  the error clans.
- Snippets: type a prefix such as `think`, `clan`, `match` or `zoomthink` and press Tab.
- Language configuration: `#` and `#= =#` comments, bracket closing, indentation folding and
  automatic indent after a line that ends with `:`.
- Commands: Run File (play button, Ctrl+F5), Run Selection (relative `adopt`s do not resolve), Check File, Open REPL.
- Live errors: every syntax and static error gets a squiggle while you type (`nyathon.checkWhileTyping`, `nyathon.checkDelay`) and on save (`nyathon.checkOnSave`).
- Hover and completion (after `math.` and so on) from `nyathon --help-json`.
- Setting `nyathon.interpreterPath`: empty means `nyathon` on PATH, then `%LOCALAPPDATA%\Nyathon\nyathon.exe`. A path that is set but does not exist is not replaced silently: you get a notification with Open Settings. The same notification appears when the interpreter is too old (live checking needs `nyathon --check -`, version 0.6.0 or newer); the old squiggles stay.
- Folders you have not trusted (VS Code's Restricted Mode): highlighting, snippets, live errors, hover and completion still work, because `--check` only reads code. Run File, Run Selection and Open REPL instead ask you to trust the folder, and the folder's own `nyathon.interpreterPath` is ignored until you do.

## Tasks
There is no task type. To run a file from a task, use a shell task with the `$nyathon` problem matcher (it reads the machine error format):

    {
      "label": "nyathon: run file",
      "type": "shell",
      "command": "nyathon",
      "args": ["--error-format=machine", "${file}"],
      "problemMatcher": "$nyathon"
    }

## Known limits
- A broken `if`/`elif` header hides errors in its later clauses.
- Inside a clan only the first broken member line is reported.
- A misspelled name is a runtime NameError, so checking does not flag it.
- Past 100 errors, habit errors may be dropped.
- `package.sh` builds the same `.vsix` as `package.ps1` (same 16 files, same manifest version; compared in a Linux VM), but it is not run by the test suite.

## Install
Build the package from the repository root, then install it from your own terminal:

    powershell -ExecutionPolicy Bypass -File vscode-nyathon/package.ps1
    code --install-extension build/vscode-nyathon-1.0.0.vsix

On Linux and macOS use `sh vscode-nyathon/package.sh` (needs `zip`).
