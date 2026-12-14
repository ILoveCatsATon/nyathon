def make_adder(k):
    return lambda x: x + k


def make_counter():
    n = 0

    def bump():
        nonlocal n
        n += 1
        return n

    return bump


def apply_twice(f, x):
    return f(f(x))


def work(n):
    total = 0
    counter = make_counter()
    for i in range(n):
        add = make_adder(i % 10)
        total += apply_twice(add, i) % 100
        total += counter() % 7
    xs = list(range(200000))
    for round in range(3):
        doubled = map(lambda x: x * 2 + round, xs)
        kept = filter(lambda x: x % 3 == 0, doubled)
        for v in kept:
            total += v % 5
    return total


print(work(5600000))
