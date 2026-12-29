// forkmem-hog.c MB SEED -- memory filled and checked (test-c4pc-forkmem.sh):
// MB of a private anonymous map, every word of every page written with a
// value its place and SEED give, then read back twice. Two at once on a
// machine whose memory they fill send pages out to swap and back. One
// line: "hog MB SEED: ok", or the first word that differs.
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <errno.h>

static long val(long i, long seed) { return i * 2654435761L + seed * 40503L + 17; }

int main(int argc, char **argv) {
    long mb, seed, n, i, pass, bad;
    long *p;
    if (argc != 3) { printf("usage: forkmem-hog MB SEED\n"); return 2; }
    mb = atol(argv[1]);
    seed = atol(argv[2]);
    n = mb * 1048576L / (long)sizeof(long);
    p = mmap(0, mb * 1048576L, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) { printf("hog %ld %ld: no map (errno %d)\n", mb, seed, errno); return 1; }
    i = 0;
    while (i < n) { p[i] = val(i, seed); ++i; }
    pass = 0;
    while (pass < 2) {
        i = 0;
        bad = -1;
        while (i < n && bad < 0) { if (p[i] != val(i, seed)) bad = i; ++i; }
        if (bad >= 0) { printf("hog %ld %ld: word %ld differs on pass %ld\n", mb, seed, bad, pass + 1); return 1; }
        ++pass;
    }
    printf("hog %ld %ld: ok\n", mb, seed);
    munmap((void *)p, mb * 1048576L);
    return 0;
}
