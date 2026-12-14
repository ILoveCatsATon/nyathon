def naturals(limit):
    n = 0
    while n < limit:
        yield n
        n += 1


def squares(src):
    for x in src:
        yield x * x


def evens(src):
    for x in src:
        if x % 2 == 0:
            yield x


def work(n):
    total = 0
    for v in evens(squares(naturals(n))):
        total += v % 1000
    return total


print(work(18000000))
