# Non-ASCII

```nya
purr("é 日 🐱")
```

```output
é 日 🐱
```

A line with non-ASCII characters through `meow`:

```nya
cat line = meow()
purr(line)
purr(len(line))
```

```input
é 日 🐱
```

```output
é 日 🐱
5
```
