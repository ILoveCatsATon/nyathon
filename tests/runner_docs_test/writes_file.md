# A program that writes a file

```nya
adopt filesystem
filesystem.write_text("made.txt", "hello")
purr("ok")
```

```output
ok
```

A program that fails when its file already exists runs in a fresh folder both times:

```nya
adopt filesystem
filesystem.create("only_once.txt")
purr("created")
```

```output
created
```

A REPL block that creates a file, run twice in fresh folders:

```nya-repl
nya> adopt filesystem
nya> filesystem.create("repl_once.txt")
```
