def work(n):
    words = []
    for i in range(1000):
        words.append(f"w{i * 37 % 1000}")
    counts = {}
    for i in range(n):
        w = words[i % 1000]
        counts[w] = counts.get(w, 0) + 1
    other = {}
    for i in range(n // 4):
        other[i % 5000] = i
    total = len(counts) + len(other)
    for w in words:
        total += counts[w] * len(w)
    for k in other:
        total += other[k] % 10
    return total


print(work(24000000))
