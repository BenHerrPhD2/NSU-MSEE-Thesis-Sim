/* Small static test program for the gem5 functional check: data-dependent branches,
 * quicksort, binary-search-tree pointer chasing and a tiny bytecode interpreter. */
#include <stdio.h>
#include <stdlib.h>
static unsigned s = 12345;
static unsigned rnd(void) { s = s * 1103515245u + 12345u; return s >> 8; }
static void qs(int *a, int lo, int hi) {
    while (lo < hi) {
        int p = a[(lo + hi) / 2], i = lo, j = hi;
        while (i <= j) { while (a[i] < p) i++; while (a[j] > p) j--; if (i <= j) { int t = a[i]; a[i] = a[j]; a[j] = t; i++; j--; } }
        if (j - lo < hi - i) { qs(a, lo, j); lo = i; } else { qs(a, i, hi); hi = j; }
    }
}
struct node { int k; struct node *l, *r; };
static struct node pool[20000]; static int np;
static struct node *ins(struct node *t, int k) {
    struct node **p = &t;
    while (*p) p = (k < (*p)->k) ? &(*p)->l : &(*p)->r;
    *p = &pool[np++]; (*p)->k = k; (*p)->l = (*p)->r = 0; return t;
}
static long interp(const unsigned char *code, int n, int iters) {
    long acc = 0, x = 1;
    for (int it = 0; it < iters; it++)
        for (int pc = 0; pc < n; pc++) {
            switch (code[pc]) {
            case 0: acc += x; break;
            case 1: x = (x * 3 + 1) & 1023; break;
            case 2: if (acc & 1) acc >>= 1; else acc += 7; break;
            case 3: if (x > 500) pc++; break;
            default: acc ^= x;
            }
        }
    return acc;
}
int main(void) {
    static int a[50000]; long sum = 0;
    for (int r = 0; r < 2; r++) {
        for (int i = 0; i < 50000; i++) a[i] = rnd() % 100000;
        for (int i = 0; i < 50000; i++) if (a[i] & 4) sum += a[i]; else if (a[i] % 3 == 0) sum -= 1;
        qs(a, 0, 49999);
        struct node *t = 0; np = 0;
        for (int i = 0; i < 20000; i++) t = ins(t, rnd() % 100000);
    }
    unsigned char code[64]; for (int i = 0; i < 64; i++) code[i] = rnd() % 5;
    sum += interp(code, 64, 8000);
    printf("%ld\n", sum);
    return 0;
}
