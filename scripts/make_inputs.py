"""Deterministically generates inputs for the QEMU-traced real-program workloads."""
import os
import random
import sys

out = sys.argv[1]
os.makedirs(out, exist_ok=True)
WORDS = ("the quick brown fox jumps over lazy dog query thing walked talking quality "
         "theory three quiet threshold thinking branch predictor history table weight "
         "update queue thread quote quoted quarter thousand thrilled jumped").split()


def text(path, seed, n_words):
    rnd = random.Random(seed)
    with open(path, "w") as f:
        line = []
        for _ in range(n_words):
            w = rnd.choice(WORDS)
            if rnd.random() < 0.1:
                w += "".join(rnd.choice("abcdefghijklmnopqrstuvwxyz") for _ in range(rnd.randint(1, 6)))
            line.append(w)
            if len(line) >= rnd.randint(6, 14):
                f.write(" ".join(line) + "\n")
                line = []


def lines(path, seed, n):
    rnd = random.Random(seed)
    with open(path, "w") as f:
        for _ in range(n):
            f.write("%s %d %s\n" % (rnd.choice(WORDS), rnd.randint(0, 10**6), rnd.choice(WORDS)))


def sql(path, seed, n):
    rnd = random.Random(seed)
    with open(path, "w") as f:
        f.write("CREATE TABLE t(id INTEGER PRIMARY KEY, k INTEGER, name TEXT, v REAL);\nBEGIN;\n")
        for i in range(n):
            f.write("INSERT INTO t(k,name,v) VALUES(%d,'%s',%f);\n" % (rnd.randint(0, 500), rnd.choice(WORDS), rnd.random()))
        f.write("COMMIT;\nCREATE INDEX ik ON t(k);\n")
        f.write("SELECT k, count(*), avg(v) FROM t GROUP BY k ORDER BY 3 DESC LIMIT 20;\n")
        f.write("SELECT name, sum(v) FROM t WHERE v > 0.3 AND k % 7 = 3 GROUP BY name;\n")
        f.write("SELECT a.id, b.id FROM t a JOIN t b ON a.k = b.k WHERE a.v < 0.01 AND b.v > 0.99;\n")


PY_A = r'''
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
'''

PY_B = r'''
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
'''

PERL = r'''
my %h; my $n = 0;
open(my $f, "<", $ARGV[0]) or die;
while (my $l = <$f>) {
  for my $w (split /\s+/, $l) {
    if ($w =~ /^(th|qu)/) { $h{$1}++ } elsif ($w =~ /(ing|ed)$/) { $h{$1}++ } else { $n++ }
    $w =~ s/[aeiou]/X/g;
  }
}
print join(",", map {"$_=$h{$_}"} sort keys %h), " $n\n";
'''

text(os.path.join(out, "text_a.txt"), 1, 400000)
text(os.path.join(out, "text_b.txt"), 2, 400000)
lines(os.path.join(out, "lines_a.txt"), 3, 200000)
lines(os.path.join(out, "lines_b.txt"), 4, 200000)
sql(os.path.join(out, "queries_a.sql"), 5, 30000)
sql(os.path.join(out, "queries_b.sql"), 6, 30000)
open(os.path.join(out, "pyprog_a.py"), "w").write(PY_A)
open(os.path.join(out, "pyprog_b.py"), "w").write(PY_B)
open(os.path.join(out, "regex_a.pl"), "w").write(PERL)
