# Passing blocks

A program and its output:

```nya
purr("Hi")
purr(1 + 2)
```

```output
Hi
3
```

A program that reads a line:

```nya
cat n = meow()
purr("Hi {n}")
```

```input
Mochi
```

```output
Hi Mochi
```

A program that is only checked, not run:

```nya
purr("never run")
```

An error and its text:

```nya-error
investigate:
    hiss ValueError("escapes")
always:
    purr("cleanup first")
```

```output
HISS! ValueError: escapes

  File: example.nya
  Line: 2
  Column: 5

    2 |     hiss ValueError("escapes")
      |     ^^^^

  Traceback (most recent call last):
    example.nya:2  in <main>
```

A REPL session:

```nya-repl
nya> 1 + 2
3
nya> cat x = 4
nya> x * 2
8
```

Ignored fences:

```text
nya> not checked
```

```sh
echo ```output
```
