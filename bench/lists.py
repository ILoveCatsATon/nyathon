def work(n):
    xs = []
    for i in range(n):
        xs.append(i * 7 % 1000)
    total = 0
    for round in range(15):
        for x in xs:
            total += x
        for i in range(n):
            total += xs[i] - round
    j = 0
    while j < n:
        xs[j] = xs[j] + 1
        j += 2
    for i in range(0, n, 3):
        total += xs[i]
    return total % 1000000007


print(work(2000000))
