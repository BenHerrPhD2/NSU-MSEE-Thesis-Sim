
import random
r = random.Random(7)
def collatz(n):
    c = 0
    while n != 1:
        n = n // 2 if n % 2 == 0 else 3 * n + 1
        c += 1
    return c
def sieve(n):
    s = [True] * n
    for i in range(2, int(n ** 0.5) + 1):
        if s[i]:
            for j in range(i * i, n, i): s[j] = False
    return sum(s)
for it in range(30):
    sum(collatz(r.randint(1, 100000)) for _ in range(300))
    sieve(20000)
    sorted((r.random(), r.randint(0, 9)) for _ in range(2000))
