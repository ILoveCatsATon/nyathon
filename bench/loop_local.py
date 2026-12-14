def run(n):
    i = 0
    total = 0
    while i < n:
        total = (total + i * 3) % 1000003
        i += 1
    return total


print(run(70000000))
