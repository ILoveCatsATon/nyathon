def work(n):
    xs = []
    seed = 12345
    for i in range(n):
        seed = (seed * 1103515245 + 12345) % 2147483648
        xs.append(seed % 1000000)
    a = sorted(xs)
    b = sorted(xs, key=lambda x: x % 1000)
    c = sorted(xs, key=lambda x: -x)
    words = []
    for i in range(n // 4):
        words.append(f"k{xs[i]}")
    words.sort()
    return a[0] + a[n // 2] + b[0] % 1000 + b[n - 1] + c[0] + len(words[0]) + len(words[n // 8])


print(work(2400000))
