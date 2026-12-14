# Nyathon

Nyathon is a cat-themed interpreted programming language written in C11. It reads like Python with cat words (`think` defines a function, `bring_back` returns, `purr` prints), and it has clans (classes), breeds (enums that carry data), `match`, generators, async (`zoom think`, `wait_for`), a standard library of 14 modules, a `gui` module, a REPL with `help()`, and a VS Code extension. This is version 1.1.0. See `STATUS.md` for exactly what is built and tested.

## A taste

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

## Documentation

Start at **[docs/README.md](docs/README.md)**. It helps you pick a tutorial:

- [Beginner tutorial](docs/tutorial/beginner/README.md): never programmed before; ends with a guessing game you write yourself.
- [Intermediate tutorial](docs/tutorial/intermediate/README.md): you program in another language (Python most of all) and want real programs in Nyathon.
- [Experienced tutorial](docs/tutorial/experienced.md): you are evaluating the language; a one-afternoon tour with the limits stated plainly.
- [Syntax reference](docs/reference/syntax.md) and [library reference](docs/reference/library/index.md): one entry per keyword, operator, built-in and module.

Every example in the docs is run by the test suite.

## Install on Windows

Download `nyathon-<version>-windows-x64.zip` from the [Nyathon releases page](https://github.com/ILoveCatsATon/nyathon/releases/latest) (the current file is `nyathon-1.1.0-windows-x64.zip`) together with `SHA256SUMS.txt` from the same page, and extract the zip. Then, in this order:

1. Check the download (recommended): `Get-FileHash .\nyathon-1.1.0-windows-x64.zip` in PowerShell, in the folder that holds the zip, prints a hash that should match the line for that file in `SHA256SUMS.txt` (capital or small letters make no difference). The checksums come from the same page as the zip, so this catches a broken download, not a file changed on purpose together with its checksum line.
2. Double-click `install.cmd` in the extracted folder, or open a terminal in that folder and type `.\install.cmd`. Per-user, no admin rights, nothing to build.
3. If Windows says "Windows protected your PC", that is a real warning: it appears for programs that are new or have no signature (a stamp from a company that shows who made the program), and Nyathon has none yet. Only when the zip came from the official download page and the hash matched in step 1, click "More info", then "Run anyway", for this one file only. Without an internet connection Windows may show an "Open File - Security Warning" box ("The publisher could not be verified") instead; the same rule applies, then click "Run".

To remove it again, run `.\install.cmd -Uninstall` from the same folder, so keep the extracted folder (or download the zip again).

`install.cmd` runs `install.ps1` beside it. It copies `nyathon.exe` and the cat icon to `%LOCALAPPDATA%\Nyathon`, and changes three things for your user only: your user `PATH` (adds that folder), your user `PATHEXT` (adds `.NYA`, so `hello.nya` runs when typed alone), and the `.nya` file association (cat icon; double-clicking runs the script and waits for Enter). `-Uninstall` removes exactly those. Open a new terminal afterwards.

The zip holds `nyathon.exe`, `nyathon.ico`, `install.cmd`, `install.ps1`, this README, `LICENSE`, `STATUS.md`, `docs\`, `examples\` and the VS Code extension (`vscode-nyathon-1.0.0.vsix`).

## Install on Linux

Download `nyathon-<version>-source.zip` from the [Nyathon releases page](https://github.com/ILoveCatsATon/nyathon/releases/latest) (the current file is `nyathon-1.1.0-source.zip`), unpack it, and work inside the unpacked folder. Needs gcc or clang and make. X11 is optional and only the `gui` module uses it: install `libx11-dev` and `pkg-config` (Debian/Ubuntu) for it, or build without it with `make NYA_X11=0`.

    make
    make test                              # under a desktop, or: xvfb-run -a -s "-noreset" make test
    sudo make install                      # system-wide, PREFIX=/usr/local
    make install PREFIX=$HOME/.local       # per user, no sudo (put $HOME/.local/bin on your PATH)
    make uninstall [PREFIX=...]            # removes the binary; lib/nyathon only if empty

`make install DESTDIR=/some/staging` stages the files for packaging. The binary goes in `PREFIX/bin`; modules you drop in `PREFIX/lib/nyathon` can be adopted from any script. A script that starts with `#!/usr/bin/env nyathon` and is `chmod +x` runs directly. REPL history is kept in `~/.nyathon_history`, readable only by you.

## Build it yourself

Windows (PowerShell, gcc on PATH). If script execution is disabled on your machine, call the script through `powershell -ExecutionPolicy Bypass -File`:

    powershell -ExecutionPolicy Bypass -File build.ps1          # build build\nyathon.exe
    powershell -ExecutionPolicy Bypass -File build.ps1 test     # build, run unit, golden and docs tests
    powershell -ExecutionPolicy Bypass -File build.ps1 test -Jobs 8   # the same, golden cases in 8 parallel shards (-Jobs 0: min(8, cores-2))
    # (golden cases that write files must live in tests/cases/files, lib_fs or lib_json, or SHARD_PINNED in tests/runner.c must be updated)
    powershell -ExecutionPolicy Bypass -File build.ps1 clean

Linux (see "Install on Linux" above):

    make
    make test
    make clean
    make LTO=0           # build without link-time optimisation (the default is on for the normal build)

The `gui` module on Linux needs the X11 development files (`libx11-dev` on Debian/Ubuntu, plus `pkg-config`); the Makefile switches the X11 backend on by itself when `pkg-config --exists x11` succeeds (`make NYA_X11=0` forces it off and `make test` then skips the gui tests; `NYA_X11=1` forces it on, linking `-lX11` directly when there is no `pkg-config`). Without a desktop, run the tests under Xvfb with server resets off, since every golden is its own process and could race an Xvfb reset: `xvfb-run -a -s "-noreset" make test`.

## Run

    nyathon examples\hello.nya        # run a file
    nyathon -c "purr(6 * 7)"          # run a snippet
    nyathon --check examples\fizzbuzz.nya   # list every syntax and static error, run nothing
    nyathon                           # the REPL (:help lists its commands)

(If you built it yourself and have not installed it, use `build\nyathon.exe` in place of `nyathon`.) Options must come before the file name: anything after the file becomes a script argument (`os.args`). `nyathon --help` lists them all; the [experienced tutorial](docs/tutorial/experienced.md) explains the common ones.

## Editor support

The folder `vscode-nyathon/` is a VS Code extension for `.nya` files: highlighting, snippets, Run File, Run Selection, Check File, Open REPL, live error squiggles and help on hover. The Windows zip already holds the package; install it from a terminal in the extracted folder:

    code --install-extension vscode-nyathon-1.0.0.vsix

From a source checkout it is built without downloads:

    powershell -ExecutionPolicy Bypass -File vscode-nyathon\package.ps1
    code --install-extension build\vscode-nyathon-1.0.0.vsix

On Linux, `sh vscode-nyathon/package.sh` builds the same package (needs `zip`).

## Examples

`examples/` has `hello.nya`, `fizzbuzz.nya`, `closures.nya`, `pipelines.nya`, `cat_cafe.nya` (breeds, clans, generators and `match` together), `cat_journal.nya` (your own module, JSON, regex, statistics, time and path together), `gui_paint.nya` (opens a window) and `zoom_cafe.nya` (async: spawn, gather, timeout and cancel).
