# Chapter 1: Your first program

[Back to the contents](README.md) | [Next: Chapter 2, the interactive prompt](02-the-repl.md)

Welcome! This tutorial is for someone who has never written a program. You do not need to know anything first. By the end you will write small games on your own, like one that thinks of a secret number and lets you guess it.

## What a program is

A **program** is a list of instructions for a computer, written in a way the computer understands. Computers are fast but very literal: they do exactly what the instructions say, nothing more and nothing less.

The way you write instructions is called a **programming language**. This one is called **Nyathon**. It looks a bit like English, and a few of its words are cat words (you will meet `purr`, `cat`, `think` and others). Do not worry about them yet. We will take one new idea at a time.

## Getting Nyathon

You need to put Nyathon on your computer once. This is the hardest part of the whole tutorial, because it asks you to use a terminal before you have learned anything. Go slowly. After this, everything is easier.

A **terminal** is a window where you type a line of text, press Enter, and the computer does what the line says. To open one:

- **Windows:** open the Start menu, type `PowerShell` and press Enter (Windows Terminal also works).
- **Linux:** open your Terminal app from the applications menu.

A terminal is always "standing" in one folder. A **folder** (also called a **directory**) is a place on your disk that holds files. The command `cd` means "change directory": it moves the terminal into another folder. For example `cd Downloads` moves into the folder called `Downloads`, and `cd ..` moves back up one level. You will use `cd` to go into the folder where you unpacked the Nyathon files.

First you need that folder on your disk. Nyathon comes packed into one `.zip` file that you downloaded or were given. To **unpack** (also called **extract**) a `.zip` file means to turn it back into the normal folder of files inside it.

### On Windows

**Step 1: download.** Get the file named `nyathon-<version>-windows-x64.zip` from the [Nyathon releases page](https://github.com/ILoveCatsATon/nyathon/releases/latest), where `<version>` is the version number. (To **download** means to copy a file from the internet onto your computer.) At the time of writing the real name is `nyathon-1.0.0-windows-x64.zip`; if yours has a newer version number in it, that is fine. Everything on this page works the same. `x64` only says that it is for an ordinary 64-bit PC, which is nearly every Windows computer today.

**Step 2: unpack.** Right-click the `.zip` file, choose `Extract All...` and pick your home folder (your personal folder, named after you, such as `C:\Users\YourName`) as the place to put it. Afterwards, open the new folder (it is called `nyathon-1.0.0` or similar) and check that `README.md` is directly inside it, next to a file called `install.cmd`. Often Windows puts it one level deeper, inside a folder named like the zip file: `nyathon-1.0.0-windows-x64\nyathon-1.0.0`. If so, the inner one is the right one; you can move it up to your home folder, or remember the longer path for `cd` later.

**Step 3: check the download (recommended).** On the same page as the zip there is a small text file called `SHA256SUMS.txt`; download it too, into the same folder as the zip. It lists a **checksum** for each zip: a short fingerprint made from the whole file. If even one letter of the file changes, the fingerprint changes, so you can tell whether your copy is exactly the one that was published. Do this before you install, and always if Windows shows the warning described in step 4. Open PowerShell in the folder that holds the zip (for example `cd Downloads`) and type:

```powershell
Get-FileHash .\nyathon-1.0.0-windows-x64.zip
```

(Change the name to your real file name.) It prints a long line of letters and digits under `Hash`. Open `SHA256SUMS.txt` in Notepad and look at the line with the same file name: the two should be the same, ignoring the difference between capital and small letters. If they differ, download the file again. One honest limit: the checksums come from the same page as the zip, so this check catches a broken or incomplete download, but not a file that someone changed on purpose together with its checksum line.

**Step 4: install.** Double-click `install.cmd` in the unpacked folder. A black window opens and prints a few lines about what it is doing. When it says `Nyathon installed.`, press any key to close it. (If you prefer a terminal: open one in that folder, for example `cd nyathon-1.0.0` if you extracted into your home folder, and type the line below. The `.\` means "the file in this folder", which PowerShell asks for.)

```powershell
.\install.cmd
```

If Windows says **"Windows protected your PC"**: Windows shows this blue box for any program that is new or that no company has **signed**. (A **signature** is a stamp that companies buy so that Windows can see who made a program; Nyathon has none yet, so Windows cannot tell who made it.) The box is a real warning. Only when the zip came from the official Nyathon download page and the check in step 3 matched, click `More info` and then `Run anyway`. This is for this one file only: if Windows shows the box for some other program, do not just click through it.

Some computers show a smaller box instead, called **"Open File - Security Warning"**, which says the publisher could not be verified. It is the same warning in an older form (Windows uses it when it cannot ask the internet about the file). The same rule applies: only for this zip from the official page with a matching check, click `Run`.

`install.cmd` needs no administrator rights (an **administrator** is a user who may change the whole computer, and the installer does not ask for that) and changes only things that belong to you. It copies the program `nyathon.exe` and its cat icon to the folder `C:\Users\YourName\AppData\Local\Nyathon`, adds that folder to your `PATH` (the list of folders the terminal looks in when you type a program's name), and teaches Windows that files ending in `.nya` are Nyathon programs. Close any terminal that was already open and open a new one, because an open terminal does not notice the change.

**To remove Nyathon again** later, open a terminal in the same unpacked folder (so keep that folder, or download the zip again and unpack it) and type `.\install.cmd -Uninstall`. It removes exactly what the installer added, and nothing else.

### On Linux

On Linux you build the program from its **source**, which is only one command. (The source is the text that programmers wrote Nyathon in; building turns it into a program you can run, as explained below.) Download `nyathon-<version>-source.zip` (at the time of writing, `nyathon-1.0.0-source.zip`) and unpack it: use your file manager's `Extract` entry, or type this in a terminal in the folder that holds the file (change the name to the real one):

```sh
unzip nyathon-1.0.0-source.zip
cd nyathon-1.0.0-source
```

Check that `README.md` and a file called `Makefile` are directly inside that folder. **Building** a program means turning its text into a program the computer can run, and it needs a **compiler** (a tool that does that). The compiler is called `gcc`, and `make` is a tool that runs it for you. Install both with your system's **package manager** (the Linux tool that downloads and installs programs for you), for example `sudo apt install gcc make unzip` on Debian or Ubuntu. (`sudo` means "do this as the administrator", and it asks for your password.) Then, in a terminal that is inside the Nyathon folder:

```sh
make
make install PREFIX=$HOME/.local
```

`make` builds Nyathon. The second line installs it for your user only, without `sudo`: `$HOME` is your home folder, and `PREFIX=` says where to put the program, so it lands in `~/.local/bin`. That folder is probably not on your `PATH` yet. Put it there once with this line, then close the terminal and open a new one:

```sh
echo 'export PATH="$HOME/.local/bin:$PATH"' >> ~/.bashrc
```

(`~` is another short name for your home folder. The line writes a setting that puts `~/.local/bin` on your `PATH` at the end of `~/.bashrc`, a file the common `bash` shell reads each time it starts. Other shells use another file.)

### Check that it worked

In a new terminal type this and press Enter:

```text
nyathon --version
```

It should answer with the word `Nyathon` and a version number, for example `Nyathon 1.0.0`. If the terminal says it cannot find `nyathon`, close it, open a new one and try again.

## Writing a file

A program lives in a **file**. A file is a named piece of text saved on your disk. Nyathon files end in `.nya`.

1. Make a new folder called `cats` for your practice programs, inside your home folder (on Windows, the folder named after you, such as `C:\Users\YourName`). Then you always know where it is.
2. Open a plain text editor: Notepad on Windows, or any editor on Linux. (Optional: Visual Studio Code is a bigger editor that can colour your Nyathon words. The Nyathon folder holds the extension (`vscode-nyathon-1.0.0.vsix`), and the "Editor support" section of its `README.md` explains how to install it. Skip it for now if you like.)
3. Type exactly this one line:

```nya
purr("Hello, world!")
```
```output
Hello, world!
```

4. Save it in your `cats` folder with the name `hello.nya`. Careful: Notepad likes to add `.txt` to the end. In the Save dialog, set "Save as type" to "All files" so the name stays `hello.nya`.

The first box above shows the program, and the second box shows what it prints when it runs. We will always show a program and its output this way.

## Running the file

In the terminal, go into the folder with the program using `cd`, as you did before. A new terminal starts in your home folder, so `cats` is right there. (If you made `cats` somewhere else, `cd` to that place instead.)

```text
cd cats
nyathon hello.nya
```

You should see:

```text
Hello, world!
```

You just ran your first program. (On Windows you can also double-click a `.nya` file. A black window shows the output and waits for you to press Enter before it closes.)

## What the line means

```nya
purr("Hello, world!")
```
```output
Hello, world!
```

- `purr` is a **command word**: it shows something on the screen. Cats purr to say how they feel, and Nyathon purrs to show you things.
- The brackets `( )` hold what you want purred. Whatever goes between the brackets is handed to `purr`.
- `"Hello, world!"` is some **text**. Programmers call text a **string** (a string of letters, one after another). You write a string between double quote marks. The quote marks are not shown on screen; they only tell Nyathon where the text begins and ends.

Using a command word with brackets is called **calling** it. You called `purr` and gave it one string.

You can call `purr` as many times as you like. Nyathon runs the lines from the top to the bottom, one after another:

```nya
purr("Hello, world!")
purr("My name is Mochi.")
purr("I am a cat.")
```
```output
Hello, world!
My name is Mochi.
I am a cat.
```

## Notes to yourself

A line that starts with `#` is a **comment**. Nyathon ignores it completely. Comments are notes for human readers, including you next week when you have forgotten what the program does.

```nya
# This program says hello.
purr("Hello!")  # a comment can also follow a line
```
```output
Hello!
```

## Common mistakes

Everyone makes mistakes, and the computer will tell you about them. When something is wrong, Nyathon stops and prints a message that begins with `HISS!` (an angry cat). It names the kind of problem, the file, and the line where it happened. Chapter 10 is all about reading these messages. For now, here are two you will probably meet today.

**A missing closing quote.** The text must end with a quote mark too:

```nya-error
purr("Hello, world!)
```
```output
HISS! SyntaxError: Unterminated string.

  File: example.nya
  Line: 1
  Column: 6

    1 | purr("Hello, world!)
      |      ^
```

(Your message shows your own file name instead of `example.nya`.) A `SyntaxError` means "this is not written in a way Nyathon can read", like a sentence with bad grammar. "Unterminated" means "never ended". The little `^` points at the place where the string started.

**A missing closing bracket.** Every `(` needs its `)`:

```nya-error
purr("Hello, world!"
```
```output
HISS! SyntaxError: Unclosed '('.

  File: example.nya
  Line: 1
  Column: 5

    1 | purr("Hello, world!"
      |     ^
```

Spelling matters too. `Purr` with a capital letter is a different word from `purr`, and Nyathon would not know it.

## Exercises

1. Write a program that purrs your own name.
2. Write a program with three `purr` lines that tells a short story, one sentence per line. Put a comment at the top saying what the story is called.
3. Make a mistake on purpose: take the closing quote off one of your lines and run it. Read the message. Then fix it.

Answers are in [answers.md](answers.md).

## Build it yourself (optional)

You do not need this section if the install above worked. It is for people who want to turn Nyathon's source files into the program themselves on Windows. (On Linux you already did exactly that.) Use the source zip, `nyathon-<version>-source.zip`, and unpack it the Windows way: right-click, `Extract All...`. Building needs the compiler `gcc`, which is not part of Windows, so install it first:

1. Install MSYS2 from msys2.org, open its "MSYS2 UCRT64" terminal, and type `pacman -S mingw-w64-ucrt-x86_64-gcc`.
2. Add its `bin` folder to your Windows `PATH`, so that PowerShell finds `gcc`:
   1. Open the Start menu, type `Edit the system environment variables` and press Enter.
   2. Click `Environment Variables...`.
   3. Under "User variables", select `Path` and click `Edit...`.
   4. Click `New` and type `C:\msys64\ucrt64\bin` (the usual place; use the real folder if you installed MSYS2 somewhere else).
   5. Click OK in every window.
3. Close PowerShell and open a new one, because a terminal that was already open does not notice the change. Check with `gcc --version`. Setting up `gcc` is the fiddly bit: if you get stuck, ask someone who has done it before.

Then, in a terminal inside the unpacked source folder:

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1
powershell -ExecutionPolicy Bypass -File install.ps1
```

The first line builds Nyathon, the second installs it for your user only, the same way `install.cmd` does. Then close the terminal and open a new one. The [README](../../../README.md) has the same steps in short form.

[Back to the contents](README.md) | [Next: Chapter 2, the interactive prompt](02-the-repl.md)
