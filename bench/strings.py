def work(n):
    total = 0
    for i in range(n):
        s = f"cat-{i}-purr"
        parts = s.split("-")
        joined = ",".join(parts)
        piece = joined[2:9]
        total += len(piece) + len(joined) + ord(piece[0])
        if "pur" in s:
            total += 1
        if i % 5000 == 0:
            big = ""
            for k in range(300):
                big += f"x{k}"
            total += len(big)
    return total


print(work(5000000))
