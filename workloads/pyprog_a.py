
import random
r = random.Random(1)
def qsort(a):
    if len(a) <= 1: return a
    p = a[len(a)//2]
    return qsort([x for x in a if x < p]) + [x for x in a if x == p] + qsort([x for x in a if x > p])
class Node:
    __slots__ = ("k", "l", "r")
    def __init__(s, k): s.k = k; s.l = None; s.r = None
def insert(root, k):
    if root is None: return Node(k)
    n = root
    while True:
        if k < n.k:
            if n.l is None: n.l = Node(k); return root
            n = n.l
        else:
            if n.r is None: n.r = Node(k); return root
            n = n.r
for it in range(40):
    a = [r.randint(0, 10000) for _ in range(3000)]
    qsort(a)
    root = None
    for x in a[:1500]: root = insert(root, x)
    d = {}
    for w in ("".join(chr(97 + r.randint(0, 5)) for _ in range(3)) for _ in range(2000)):
        d[w] = d.get(w, 0) + 1
