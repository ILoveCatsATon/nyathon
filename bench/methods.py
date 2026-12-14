class Vec:
    def __init__(self, x, y):
        self.x = x
        self.y = y

    def add(self, o):
        return Vec(self.x + o.x, self.y + o.y)

    def dot(self, o):
        return self.x * o.x + self.y * o.y


class Counter:
    def __init__(self, step):
        self.step = step
        self.n = 0

    def bump(self):
        self.n += self.step
        return self.n


def work(n):
    c = Counter(3)
    acc = Vec(0, 0)
    total = 0
    for i in range(n):
        v = Vec(i % 10, i % 7)
        acc = acc.add(v)
        total += v.dot(acc) % 1000
        total += c.bump() % 11
        if i % 1000 == 0:
            acc = Vec(0, 0)
    return total


print(work(6500000))
