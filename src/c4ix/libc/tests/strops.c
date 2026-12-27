// strops.c -- libc's string functions (the host's where the machine has the
// "c4str" accelerators: docs/accel.md 7, plan-editors-speed item 5) held to
// the C loops they stand for, on many strings: mixed case, bytes 128-255,
// lengths 0 to 300, n below 0 to past the end, c of 0, past 255 and below 0.
// Prints the checks, the first ten wrong ones, and a checksum of every
// result, the same with the accelerators and without (strops.txt).
//   strops time [N]       ... then N rounds of strlen, strchr and strcmp of
//                         1000 bytes, timed by the machine's clock
//   strops short N [LEN]  only N strlens and strcmps of a LEN-byte string,
//                         for the host to time
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static unsigned int seed = 12345;
static int rnd(int n) { seed = seed * 1103515245 + 12345; return (int)((seed >> 8) % (unsigned int)n); }

static int r_strlen(char *s) { char *p; p = s; while (*p) ++p; return p - s; }
static char *r_strchr(char *s, int c) { c = c & 255; while (1) { if ((*s & 255) == c) return s; if (!*s) return 0; ++s; } }
static char *r_strrchr(char *s, int c) { char *r; c = c & 255; r = 0; while (1) { if ((*s & 255) == c) r = s; if (!*s) return r; ++s; } }
static int r_strcmp(char *a, char *b) { while (*a && *a == *b) { ++a; ++b; } return (*a & 255) - (*b & 255); }
static int r_strncmp(char *a, char *b, int n) { while (n > 0 && *a && *a == *b) { ++a; ++b; --n; } if (n == 0) return 0; return (*a & 255) - (*b & 255); }
static char *r_memchr(char *s, int c, int n) { int i; c = c & 255; i = 0; while (i < n) { if ((s[i] & 255) == c) return s + i; ++i; } return 0; }
static int lw(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int r_strcasecmp(char *a, char *b) { while (*a && lw(*a) == lw(*b)) { ++a; ++b; } return lw(*a & 255) - lw(*b & 255); }
static int r_strncasecmp(char *a, char *b, int n) { while (n > 0 && *a && lw(*a) == lw(*b)) { ++a; ++b; --n; } if (n == 0) return 0; return lw(*a & 255) - lw(*b & 255); }

static int checks, wrong;
static unsigned int sum;
static void got(char *what, int i, long long a, long long b) {
    ++checks;
    sum = sum * 31 + (unsigned int)a;
    if (a != b) { if (wrong < 10) printf("WRONG %s at %d: %lld, the loop's %lld\n", what, i, a, b); ++wrong; }
}

static void fill(char *s, int len, int kind) {
    int i, c;
    for (i = 0; i < len; i++) {
        c = rnd(kind == 0 ? 4 : 40);
        if (kind == 0) c = "aAbB"[c];
        else if (c < 26) c = 'a' + c; else if (c < 34) c = 'A' + c - 26; else c = 128 + rnd(128);
        s[i] = (char)c;
    }
    s[len] = 0;
}

int main(int argc, char **argv) {
    char *a, *b, *big;
    int i, k, la, lb, n, c, j, reps;
    long t0, t1;
    // strops short N [LEN]: N strlens and strcmps of a LEN-byte string, nothing else (timed by the host)
    if (argc > 2 && !strcmp(argv[1], "short")) {
        reps = atoi(argv[2]); la = argc > 3 ? atoi(argv[3]) : 4;
        a = malloc(la + 1); b = malloc(la + 1); memset(a, 'q', la); a[la] = 0; strcpy(b, a);
        k = 0;
        for (i = 0; i < reps; i++) k = k + strlen(a) + strcmp(a, b);
        printf("strops short: %d (%d)\n", reps, k);
        return 0;
    }
    a = malloc(1024); b = malloc(1024);
    for (i = 0; i < 4000; i++) {
        la = rnd(8) ? rnd(40) : rnd(300);
        fill(a, la, rnd(3) == 0 ? 0 : 1);
        if (rnd(3) == 0) { strcpy(b, a); lb = la; if (lb && rnd(2)) { j = rnd(lb); b[j] = (char)(rnd(2) ? b[j] ^ 32 : rnd(256)); } }
        else { lb = rnd(40); fill(b, lb, rnd(3) == 0 ? 0 : 1); }
        c = rnd(5) == 0 ? 0 : rnd(4) == 0 ? (rnd(2) ? 256 + rnd(256) : 0 - rnd(300)) : (la ? a[rnd(la)] : 'x');
        n = rnd(6) == 0 ? 0 - rnd(3) : rnd(la + 4);
        got("strlen", i, strlen(a), r_strlen(a));
        got("strchr", i, strchr(a, c) ? strchr(a, c) - a : -1, r_strchr(a, c) ? r_strchr(a, c) - a : -1);
        got("strrchr", i, strrchr(a, c) ? strrchr(a, c) - a : -1, r_strrchr(a, c) ? r_strrchr(a, c) - a : -1);
        got("strcmp", i, strcmp(a, b), r_strcmp(a, b));
        got("strncmp", i, strncmp(a, b, n), r_strncmp(a, b, n));
        got("memchr", i, memchr(a, c, n > la ? la : n) ? (char *)memchr(a, c, n > la ? la : n) - a : -1, r_memchr(a, c, n > la ? la : n) ? r_memchr(a, c, n > la ? la : n) - a : -1);
        got("strcasecmp", i, strcasecmp(a, b), r_strcasecmp(a, b));
        got("strncasecmp", i, strncasecmp(a, b, n), r_strncasecmp(a, b, n));
    }
    printf("strops: %d checks, %d wrong, checksum %u\n", checks, wrong, sum);
    if (argc > 1 && !strcmp(argv[1], "time")) {
        // the time of 2000 strlens and strchrs of a 1000-byte string, and strcmps of two
        big = malloc(2048);
        memset(big, 'q', 1000); big[1000] = 0;
        strcpy(big + 1024, big);
        reps = argc > 2 ? atoi(argv[2]) : 2000;
        t0 = clock();
        k = 0;
        for (i = 0; i < reps; i++) { k = k + strlen(big); k = k + (strchr(big, 'z') == 0); k = k + strcmp(big, big + 1024); }
        t1 = clock();
        printf("strops: %d x (strlen, strchr, strcmp) of 1000 bytes: %ld ms (%d)\n", reps, (t1 - t0) * 1000 / CLOCKS_PER_SEC, k);
    }
    printf("strops: done\n");
    return wrong != 0;
}
