# Chapter 2: The interactive prompt

[Back to the contents](README.md) | [Previous: Chapter 1](01-first-program.md) | [Next: Chapter 3, variables and numbers](03-variables-and-numbers.md)

In Chapter 1 you wrote a whole file and ran it. That is the normal way to make a program. But sometimes you just want to ask Nyathon a quick question, like "what is 12 times 7?", without making a file. For that there is the **interactive prompt**. Programmers call it the **REPL** (say "reppel"). The name stands for "read, evaluate, print, loop": it reads what you type, works it out, prints the answer, and goes back to wait for more.

## Starting it

In a terminal, type `nyathon` and nothing else:

```text
nyathon
```

You see a small cat and a prompt:

```text
     /\_/\
    ( o.o )  Nyathon
     > ^ <
Ready to purr.   (:help for help, :quit to leave)
nya>
```

(The banner also shows the version number.) `nya>` is the **prompt**. It means "Nyathon is ready, type something". Type a line, press Enter, and Nyathon answers.

## Asking questions

Try some arithmetic. Type `1 + 1` after the prompt and press Enter. The next box shows what a session looks like. Lines that start with `nya> ` are the ones you type, and the line under it is Nyathon's answer:

```nya-repl
nya> 1 + 1
2

nya> 12 * 7
84

nya> 100 - 58
42
```

`+` is plus, `-` is minus and `*` is times. For divide, use `/`:

```nya-repl
nya> 10 / 4
2.5

nya> 20 / 5
4.0
```

Notice that `20 / 5` gives `4.0`, not `4`. A number with a point in it is a different kind of number, and Chapter 3 explains the two kinds.

Brackets work like in school maths: what is inside them is worked out first.

```nya-repl
nya> 2 + 3 * 4
14

nya> (2 + 3) * 4
20
```

A thing you type that has an answer, like `2 + 3 * 4`, is called an **expression**. The answer is called its **value**. The prompt shows the value of every expression you type.

## Text works too

Text in quote marks has a value as well. The prompt shows it with its quote marks, so you can tell text from a number:

```nya-repl
nya> "hello"
"hello"

nya> "cat" + "nap"
"catnap"

nya> "meow " * 3
"meow meow meow "
```

You can add two pieces of text to glue them together, and you can multiply text by a number to repeat it.

## purr at the prompt

`purr` works here as well. The difference: `purr` shows text *without* quote marks, as a program would, and it gives back no value, so no result line appears under its output: you see only the text and then a new prompt.

```nya-repl
nya> purr("Hello from the prompt")
Hello from the prompt
```

## Mistakes cost nothing

At the prompt a mistake only prints a message, and then you get a new prompt. Nothing breaks. Here is a session in which the second line is a mistake (`*` needs a number on both sides):

```text
nya> 2 + * 3
HISS! SyntaxError: Expected an expression, found '*'.

  File: <input 1>
  Line: 1
  Column: 5

    1 | 2 + * 3
      |     ^
nya> 2 + 3
5
```

The file name shows as `<input 1>`, which means "the first thing you typed". That makes the prompt a very good place to try something out when you are not sure how it works.

## Handy keys and commands

- Press the Up arrow to bring back the line you typed before, so you can fix it instead of typing it again.
- Type `:help` to see the list of prompt commands. Commands that start with a colon belong to the prompt itself and are not part of the language.
- Type `:quit` to leave. (On Windows, Ctrl+Z then Enter also leaves. On Linux, press Ctrl+D.)
- Press Ctrl+C if something seems stuck. It stops what is running and gives the prompt back.

## When to use which

Use the prompt for quick experiments, and the file for anything you want to keep or run again. A good habit: try a new idea at the prompt, and once it works, copy it into a file.

In the rest of this tutorial, program boxes show a whole file and are meant to be saved and run. Boxes whose lines start with `nya> ` show prompt sessions.

## Common mistakes

- **Typing `nya> ` yourself.** The prompt prints `nya> ` for you. Type only what comes after it.
- **Typing a program line like `purr("hi")` into a terminal that is not at the `nya>` prompt.** If your terminal shows `PS C:\...>` or `$` you are still talking to Windows or Linux, not Nyathon. Type `nyathon` first.
- **Leaving with `quit` or `exit`.** To leave you need the colon: `:quit`. Without it Nyathon thinks `quit` is a name you made up and answers with a `NameError` (a message saying it does not know that name).

## Exercises

1. At the prompt, work out how many days are in 52 weeks (7 times 52).
2. Make the prompt show `"ha ha ha ha "` (text repeated four times) without typing the word `ha` more than once.
3. Type a line with a mistake on purpose, such as `10 +`. Look at the message, then type a correct line to see that the prompt still works.

Answers are in [answers.md](answers.md).

[Back to the contents](README.md) | [Previous: Chapter 1](01-first-program.md) | [Next: Chapter 3, variables and numbers](03-variables-and-numbers.md)
