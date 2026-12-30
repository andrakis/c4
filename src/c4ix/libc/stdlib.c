// libc: stdlib.h. libc.h has the interface.
//
// malloc takes memory from the VM's allocator (the MALC opcode, which C4IX
// services for a protected task: a trap into the kernel) a chunk at a time,
// and gives small blocks out of it here; a large one is the VM's own block.
// One word in front of each block holds its size, which is all realloc and
// free need (a long under -mlp64, below). (The VM's own realloc opcode is not one a protected task may use.)

#include "sys.h"
#include "libc.h"

// Small blocks (2026-12-17). A program that asks for thousands, as glib's do,
// spent half its start-up in the kernel, a trap for each (docs/c4ix-design.md).
// A block is its size word and its bytes, in multiples of 8 together: one of
// each size to 128, then four sizes to each doubling, to MAL_SMALL. A free one
// waits in its size's list, its first word the next; a new one is cut from the
// end of the last chunk. Chunks grow from 4 KB to 32 as the program asks, and
// are not given back before it ends. The bytes are on 8-byte boundaries.
// With threads (docs/c4ix-threads.md) a lock goes round each call.
// The size word and the link, and so a block's bytes' alignment, are a word:
// an int, which is the word, but under -mlp64 (plan-lp64), where an int is 4
// bytes, a long: 8 bytes, and the bytes on 8
#ifdef __c4_lp64__
typedef long mal_w;
#else
typedef int mal_w;
#endif
enum { MAL_SMALL = 1024, MAL_LISTS = 29 };
static mal_w *mal_free[MAL_LISTS];
static char *mal_at, *mal_end;      // what is left of the last chunk
static int mal_chunk;               // the last one's size
static int mal_lk;
int __c4ix_threads();
void umutex_lock(long *m);
void umutex_unlock(long *m);

// the list of blocks of T bytes, their size word among them, and *T as they are
static int mal_list(int *t) {
    int n, k, step;
    n = *t;
    if (n <= 128) { *t = (n + 7) & ~7; return *t >> 3; }
    k = 17;
    step = 32;
    while (n > step * 8) { step = step * 2; k = k + 4; }
    n = (n + step - 1) / step;      // 5 to 8 of them
    *t = n * step;
    return k + n - 5;
}

static mal_w *mal_new(int t) {
    mal_w *w;
    if (mal_end - mal_at < t) {
        if (mal_chunk < 32768) mal_chunk = mal_chunk ? mal_chunk * 2 : 4096;
        // 16 short of the pages it would fill, for what the allocator keeps by it
        if (!(mal_at = __libc_malloc(mal_chunk - 16))) {
            mal_end = 0;
            mal_chunk = 0;
            return 0;
        }
        mal_end = mal_at + mal_chunk - 16;
        // a block's bytes, after its size word, on 8
        while (((mal_w)mal_at + sizeof(mal_w)) & 7) ++mal_at;
        if (mal_end - mal_at < t) return 0;
    }
    w = (mal_w *)mal_at;
    mal_at = mal_at + t;
    return w;
}

char *malloc(int n) {
    mal_w *p; int k, t, mt;
    if (n < 0) { errno = ENOMEM; return 0; }
    t = n + sizeof(mal_w);
    if (t > MAL_SMALL) {
        p = (mal_w *)__libc_malloc(t);
        if (!p) { errno = ENOMEM; return 0; }
        p[0] = n;
        return (char *)(p + 1);
    }
    if (t < 2 * sizeof(mal_w)) t = 2 * sizeof(mal_w);      // room for a free one's link
    if (t <= 128) { t = (t + 7) & ~7; k = t >> 3; }    // (mal_list's answer)
    else k = mal_list(&t);
    if ((mt = __c4ix_threads())) umutex_lock(&mal_lk);
    if ((p = mal_free[k])) mal_free[k] = (mal_w *)p[1];
    else p = mal_new(t);
    if (mt) umutex_unlock(&mal_lk);
    if (!p) { errno = ENOMEM; return 0; }
    p[0] = n;
    return (char *)(p + 1);
}

// W, a block at its size word, given back
static void mal_give(mal_w *w) {
    int t, k, mt;
    t = w[0] + sizeof(mal_w);
    if (t > MAL_SMALL) { __libc_free((char *)w); return; }
    if (t < 2 * sizeof(mal_w)) t = 2 * sizeof(mal_w);
    if (t <= 128) { t = (t + 7) & ~7; k = t >> 3; }
    else k = mal_list(&t);
    if ((mt = __c4ix_threads())) umutex_lock(&mal_lk);
    w[1] = (mal_w)mal_free[k];
    mal_free[k] = w;
    if (mt) umutex_unlock(&mal_lk);
}

// An aligned block (posix_memalign) is inside one of malloc's: the word
// before it is how far back that one is, below 0 as no size is
void free(char *p) {
    mal_w *w;
    if (!p) return;
    w = (mal_w *)p - 1;
    if (*w < 0) w = (mal_w *)(p + *w) - 1;
    mal_give(w);
}

int posix_memalign(void **out, size_t align, size_t n) {
    char *p, *q;
    if (align < (int)sizeof(mal_w) || (align & (align - 1))) return EINVAL;
    if (n < 0 || n > INT_MAX - align - 64 || !(p = malloc(n + align + 2 * sizeof(mal_w)))) return ENOMEM;
    // past p, for the two words before it: n, and the way back to p
    q = (char *)(((mal_w)p + 2 * sizeof(mal_w) + align - 1) & ~(align - 1));
    ((mal_w *)q)[-2] = n;
    ((mal_w *)q)[-1] = p - q;
    *out = q;
    return 0;
}
void *memalign(size_t align, size_t n) {
    void *p;
    int r;
    if ((r = posix_memalign(&p, align < (int)sizeof(mal_w) ? sizeof(mal_w) : align, n))) { errno = r; return 0; }
    return p;
}
void *aligned_alloc(size_t align, size_t n) { return memalign(align, n); }

char *calloc(int n, int size) {
    char *p;
    if (n < 0 || size < 0) { errno = ENOMEM; return 0; }
    if ((p = malloc(n * size))) memset(p, 0, n * size);
    return p;
}

char *realloc(char *p, int n) {
    char *q;
    int old, t, u;
    if (!p) return malloc(n);
    if (n == 0) { free(p); return 0; }
    old = ((mal_w *)p)[-1];
    if (old < 0) old = ((mal_w *)p)[-2];
    if (n <= old) return p;
    // a small block's size is its list's: there may be room where it is
    if (((mal_w *)p)[-1] >= 0 && n + sizeof(mal_w) <= MAL_SMALL) {
        t = old + sizeof(mal_w);
        if (t < 2 * sizeof(mal_w)) t = 2 * sizeof(mal_w);
        mal_list(&t);
        if (n + sizeof(mal_w) <= t) {
            // (the size word may grow only within its list)
            u = n + sizeof(mal_w);
            mal_list(&u);
            if (u == t) { ((mal_w *)p)[-1] = n; return p; }
        }
    }
    if (!(q = malloc(n))) return 0;
    memcpy(q, p, old);
    free(p);
    return q;
}

// ---- exit ----

// atexit's functions and C++'s static destructors (__cxa_atexit, which g++
// calls for each static object it constructs, plan-gccpkg G3), on one list
// in the order they came, run last first: pairs of a function and the
// argument it is called with, 0 for atexit's (which takes none: the caller
// pops the arguments, so an extra one does no harm). The list grows: C asks
// for 32 at least, and a C++ program has a destructor per static object.
static long *atexit_fns;
static int atexit_n, atexit_max;

static int atexit_add(long fn, long arg) {
    long *t;
    int m;
    if (atexit_n >= atexit_max) {
        m = atexit_max ? atexit_max * 2 : 32;
        t = (long *)realloc(atexit_fns, m * 2 * sizeof(long));
        if (!t) return -1;
        atexit_fns = t;
        atexit_max = m;
    }
    atexit_fns[2 * atexit_n] = fn;
    atexit_fns[2 * atexit_n + 1] = arg;
    ++atexit_n;
    return 0;
}
int atexit(long fn) { return atexit_add(fn, 0); }
// DSO, the image's __dso_handle (libgcc's), is the same for all: one image
int __cxa_atexit(long fn, long arg, long dso) { return atexit_add(fn, arg); }
static void atexit_run() {
    long fn, arg;
    while (atexit_n > 0) {
        --atexit_n;
        fn = atexit_fns[2 * atexit_n];
        arg = atexit_fns[2 * atexit_n + 1];
        fn(arg);
    }
}

void exit(int code) {
    atexit_run();
    fflush(0);          // every FILE open, as C has it (stdio.c)
    uexit(code);
}

void _exit(int code) { uexit(code); }
void _Exit(int code) { uexit(code); }

// A program that returns from main never calls exit: its image's
// destructors run (task_shim; bare.c's under C4DOS), libc's last. So this
// is exit's work for it, as C has return from main be exit: atexit's
// functions, then every FILE written out. Before, neither ran, and a file
// such a program never closed lost its last buffer (Busybox sed's w FILE:
// gnulib's headers, plan-buildtools.md T1). After exit, whose loop
// emptied the list, only the flush is left, and nothing is waiting
void __attribute__((destructor)) __libc_fini() {
    atexit_run();
    fflush(0);
}

void abort() {
    fflush(stdout);
    write(2, "abort\n", 6);
    uexit(134);
}

int __assert_fail(char *e, char *file, int line) {
    fprintf(stderr, "assertion failed: %s\n", e);
    abort();
    return 0;
}

// ---- numbers ----

int abs(int v) { return v < 0 ? -v : v; }
long labs(long v) { return v < 0 ? -v : v; }
long long llabs(long long v) { return v < 0 ? -v : v; }
div_t div(int n, int d) { div_t r; r.quot = n / d; r.rem = n % d; return r; }
ldiv_t ldiv(long n, long d) { ldiv_t r; r.quot = n / d; r.rem = n % d; return r; }
lldiv_t lldiv(long long n, long long d) { lldiv_t r; r.quot = n / d; r.rem = n % d; return r; }

static int digit_of(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'z') return c - 'a' + 10;
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    return 99;
}

// the value of S in BASE (0: by its prefix), its sign in *NEG and whether it
// is more than an unsigned long holds in *BIG; *END past it
static unsigned long parse_num(char *s, char **end, int base, int *neg, int *big) {
    unsigned long v, most;
    int d, any;
    char *p;
    p = s;
    while (isspace(*p)) ++p;
    *neg = 0;
    *big = 0;
    if (*p == '-') { *neg = 1; ++p; } else if (*p == '+') ++p;
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X') && digit_of(p[2]) < 16) { p = p + 2; base = 16; }
    else if (base == 0 && p[0] == '0') base = 8;
    else if (base == 0) base = 10;
    v = 0; any = 0;
    most = ULONG_MAX / 36;              // up to here no digit overflows, in any base
    while ((d = digit_of(*p)) < base) {
        if (v > most && (v > ULONG_MAX / base || v * base > ULONG_MAX - d)) *big = 1;
        v = v * base + d;
        ++p;
        any = 1;
    }
    if (end) *end = any ? p : s;
    return v;
}

long strtol(char *s, char **end, int base) {
    unsigned long v;
    int neg, big;
    v = parse_num(s, end, base, &neg, &big);
    if (big || v > (unsigned long)LONG_MAX + neg) { errno = ERANGE; return neg ? LONG_MIN : LONG_MAX; }
    return neg ? -(long)v : (long)v;
}

unsigned long strtoul(char *s, char **end, int base) {
    unsigned long v;
    int neg, big;
    v = parse_num(s, end, base, &neg, &big);
    if (big) { errno = ERANGE; return ULONG_MAX; }
    return neg ? -v : v;
}

// long long's: 64 bits, at 32 bits as at 64
static unsigned long long parse_ll(char *s, char **end, int base, int *neg, int *big) {
    unsigned long long v;
    int d, any;
    char *p;
    p = s;
    while (isspace(*p)) ++p;
    *neg = 0;
    *big = 0;
    if (*p == '-') { *neg = 1; ++p; } else if (*p == '+') ++p;
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X') && digit_of(p[2]) < 16) { p = p + 2; base = 16; }
    else if (base == 0 && p[0] == '0') base = 8;
    else if (base == 0) base = 10;
    v = 0; any = 0;
    while ((d = digit_of(*p)) < base) {
        // (a digit of base 36 can overflow from 2^58 up)
        if ((unsigned int)(v >> 58) && (v > ULLONG_MAX / base || v * base > ULLONG_MAX - d)) *big = 1;
        v = v * base + d;
        ++p;
        any = 1;
    }
    if (end) *end = any ? p : s;
    return v;
}
long long strtoll(char *s, char **end, int base) {
    unsigned long long v;
    int neg, big;
    v = parse_ll(s, end, base, &neg, &big);
    if (big || v > (unsigned long long)LLONG_MAX + neg) { errno = ERANGE; return neg ? LLONG_MIN : LLONG_MAX; }
    return neg ? -(long long)v : (long long)v;
}
unsigned long long strtoull(char *s, char **end, int base) {
    unsigned long long v;
    int neg, big;
    v = parse_ll(s, end, base, &neg, &big);
    if (big) { errno = ERANGE; return ULLONG_MAX; }
    return neg ? -v : v;
}
long long atoll(char *s) { return strtoll(s, 0, 10); }

int atoi(char *s) { return strtol(s, 0, 10); }
long atol(char *s) { return strtol(s, 0, 10); }

// ---- sorting ----

static void swap_bytes(char *a, char *b, int n) {
    int t;
    while (n > 0) { t = *a; *a = *b; *b = t; ++a; ++b; --n; }
}

// Stable, as glibc's (a merge sort): elements that compare equal keep their
// order, so a program sorts as it does on glibc (Blood's event channels:
// two barrels on one channel blow in the order the map has them). Bottom
// up, no recursion; without memory for the merge, an insertion sort, which
// is stable too. CMP is a function (c4lc calls any variable): cmp(a, b) < 0
// when a sorts first.
void qsort(char *base, int n, int size, __c4_fnword cmp) {
    int width, lo, mid, hi, i, j, k;
    char *tmp, *src, *dst, *t;
    if (n < 2 || size <= 0) return;
    if (!(tmp = malloc(n * size))) {
        i = 1;
        while (i < n) {
            j = i;
            while (j > 0 && cmp(base + (j - 1) * size, base + j * size) > 0) {
                swap_bytes(base + (j - 1) * size, base + j * size, size);
                --j;
            }
            ++i;
        }
        return;
    }
    src = base;
    dst = tmp;
    width = 1;
    while (width < n) {
        lo = 0;
        while (lo < n) {
            mid = lo + width < n ? lo + width : n;
            hi = lo + 2 * width < n ? lo + 2 * width : n;
            i = lo; j = mid; k = lo;
            // the left run's element first unless the right one sorts before it
            while (i < mid && j < hi) {
                if (cmp(src + j * size, src + i * size) < 0) { memcpy(dst + k * size, src + j * size, size); ++j; }
                else { memcpy(dst + k * size, src + i * size, size); ++i; }
                ++k;
            }
            if (i < mid) memcpy(dst + k * size, src + i * size, (mid - i) * size);
            if (j < hi) memcpy(dst + k * size, src + j * size, (hi - j) * size);
            lo = hi;
        }
        t = src; src = dst; dst = t;
        width = width * 2;
    }
    if (src != base) memcpy(base, src, n * size);
    free(tmp);
}

char *bsearch(char *key, char *base, int n, int size, __c4_fnword cmp) {
    int lo, hi, mid, r;
    lo = 0; hi = n - 1;
    while (lo <= hi) {
        mid = (lo + hi) / 2;
        r = cmp(key, base + mid * size);
        if (r == 0) return base + mid * size;
        if (r < 0) hi = mid - 1; else lo = mid + 1;
    }
    return 0;
}

// ---- the environment: this task's own, starting as execve gave it ----
//
// environ, as POSIX has it: a vector of NAME=VALUE strings, ending in 0,
// that getenv, setenv, unsetenv and putenv work on, and that execv hands
// execve (__libc_envp). A program sees libc's own variable (the loader
// gives it libc's globals, as it does stdin), set before main to libc's
// copy of the vector execve gave. A program may change its strings, or
// point environ at a vector of its own (vim and mc do): the functions
// below use whatever environ is, and setenv copies a vector that is not
// libc's before it changes it. The strings are execve's at first, then
// setenv's (the library's, freed when replaced or removed), or putenv's,
// which are the caller's own: a change to one is the environment's.
char **environ;
static char **env_mine;     // libc's vector, environ while the program has not swapped it
static int env_cap;         // room in env_mine, besides the 0 that ends it
static char **env_made;     // the strings setenv made, which go when they leave environ
static int env_nmade, env_capmade;
static char *env_none[1];   // no environment

static int env_count() {
    int n;
    n = 0;
    while (environ && environ[n]) ++n;
    return n;
}

// environ as libc's own vector, with room for N strings: 1, or 0 (ENOMEM)
static int env_room(int n) {
    char **v;
    int have, cap, i;
    if (environ && environ == env_mine && n <= env_cap) return 1;
    have = env_count();
    cap = env_cap * 2;
    if (cap < n + 16) cap = n + 16;
    if (!(v = (char **)malloc((cap + 1) * sizeof(char *)))) { errno = ENOMEM; return 0; }
    i = 0;
    while (i < have) { v[i] = environ[i]; ++i; }
    v[have] = 0;
    // libc's old vector goes; one of the program's is the program's
    if (env_mine && environ == env_mine) free((char *)env_mine);
    env_mine = v;
    env_cap = cap;
    environ = v;
    return 1;
}

// S has left the environment: free it if setenv made it
static void env_drop(char *s) {
    int i;
    i = 0;
    while (i < env_nmade && env_made[i] != s) ++i;
    if (i == env_nmade) return;
    free(s);
    env_made[i] = env_made[--env_nmade];
}

static int env_keep(char *s) {
    char **v;
    int cap;
    if (env_nmade == env_capmade) {
        cap = env_capmade * 2 + 16;
        if (!(v = (char **)realloc((char *)env_made, cap * sizeof(char *)))) { errno = ENOMEM; return 0; }
        env_made = v;
        env_capmade = cap;
    }
    env_made[env_nmade++] = s;
    return 1;
}

// libc's copy of what execve gave (the kernel's), before main
void __attribute__((constructor (100))) __env_init() {
    char **e;
    int n, k;
    e = uenviron();
    n = 0;
    while (e && e[n]) ++n;
    environ = env_none;
    if (!env_room(n)) return;
    k = 0;
    n = 0;
    while (e && e[n]) {
        if (strchr(e[n], '=')) environ[k++] = e[n];
        ++n;
    }
    environ[k] = 0;
}

// the string NAME= starts, -1 if none: N, its length (to an = in NAME, or its end)
static int env_find(char *name, int n) {
    int i;
    i = 0;
    while (environ && environ[i]) {
        if (!strncmp(environ[i], name, n) && environ[i][n] == '=') return i;
        ++i;
    }
    return -1;
}
static int env_namelen(char *s) {
    int n;
    n = 0;
    while (s[n] && s[n] != '=') ++n;
    return n;
}

// S in at I (a new one past the end), setenv's (OWN) or putenv's
static int env_put(int i, char *s, int own) {
    char *old;
    int n;
    n = env_count();
    if (!env_room(i < 0 ? n + 1 : n)) return -1;
    if (own && !env_keep(s)) return -1;
    if (i < 0) {
        environ[n] = s;
        environ[n + 1] = 0;
        return 0;
    }
    old = environ[i];
    environ[i] = s;
    if (old != s) env_drop(old);
    return 0;
}

char *getenv(char *name) {
    int i;
    if (!name || (i = env_find(name, strlen(name))) < 0) return 0;
    return environ[i] + strlen(name) + 1;
}

char ***__c4ix_environ() { return &environ; }

// NAME=VALUE for each, ending in 0: what execv hands execve (environ itself)
char **__libc_envp() { return environ ? environ : env_none; }

int setenv(char *name, char *value, int overwrite) {
    char *s;
    int i, n;
    if (!name || !*name || strchr(name, '=')) { errno = EINVAL; return -1; }
    n = strlen(name);
    i = env_find(name, n);
    if (i >= 0 && !overwrite) return 0;
    if (!(s = malloc(n + strlen(value) + 2))) { errno = ENOMEM; return -1; }
    strcpy(s, name);
    s[n] = '=';
    strcpy(s + n + 1, value);
    if (env_put(i, s, 1) < 0) { free(s); return -1; }
    return 0;
}

// NAME=VALUE itself into the environment (the caller's string, kept);
// NAME alone, out of it
int putenv(char *s) {
    int n;
    if (!s || !*s) { errno = EINVAL; return -1; }
    n = env_namelen(s);
    if (!s[n]) return unsetenv(s);
    return env_put(env_find(s, n), s, 0);
}

// NAME out, every time it is there, from whatever vector environ is
int unsetenv(char *name) {
    int i, n;
    char *old;
    if (!name || !*name || strchr(name, '=')) { errno = EINVAL; return -1; }
    n = strlen(name);
    while ((i = env_find(name, n)) >= 0) {
        old = environ[i];
        while (environ[i]) { environ[i] = environ[i + 1]; ++i; }
        env_drop(old);
    }
    return 0;
}

// none left: libc's vector, emptied (environ is never 0 here)
int clearenv() {
    int i;
    i = 0;
    while (environ && environ[i]) env_drop(environ[i++]);
    if (environ == env_mine && env_mine) env_mine[0] = 0;
    else if (env_room(0)) env_mine[0] = 0;
    else environ = env_none;
    return 0;
}

// ---- rand: the C standard's example generator ----

static unsigned int rand_next = 1;

int rand() {
    rand_next = rand_next * 1103515245 + 12345;
    return (int)((rand_next / 65536) % 32768);
}

void srand(unsigned int seed) { rand_next = seed; }

// ---- random: POSIX's, glibc's TYPE_3 generator ----
//
// 31 words of state, an additive feedback generator (r[i] = r[i-31] +
// r[i-3], 32 bits), seeded by the Park-Miller generator and run 310 times
// first: the numbers glibc's random gives for the same seed, which the BSD
// games' play can then be held to. 32-bit arithmetic at any word size.
// initstate and setstate keep this one state (the programs that call them
// give glibc's 128 bytes); the state lives here, not in the caller's.
static int rnd_r[31];
static int rnd_f, rnd_b, rnd_seeded;
static int rnd_next() {
    int v;
    v = (int)(((unsigned)rnd_r[rnd_f] + (unsigned)rnd_r[rnd_b]) & 0xffffffffu);
    rnd_r[rnd_f] = v;
    rnd_f = (rnd_f + 1) % 31;
    rnd_b = (rnd_b + 1) % 31;
    return (int)(((unsigned)v >> 1) & 0x7fffffff);
}
void srandom(unsigned int seed) {
    int i, k;
    int w, hi, lo;
    // the seed as glibc's 32-bit int: past 2^31 it is negative
    w = (int)(seed & 0xffffffffu);
    if (w > 2147483647) w = (w - 2147483647) - 2147483647 - 2;
    if (w == 0) w = 1;
    rnd_r[0] = w;
    i = 1;
    while (i < 31) {
        // 16807 * w % 2147483647, without overflow (Schrage's), as glibc
        hi = w / 127773;
        lo = w % 127773;
        w = 16807 * lo - 2836 * hi;
        if (w < 0) w = w + 2147483647;
        rnd_r[i] = w;
        ++i;
    }
    rnd_f = 3;
    rnd_b = 0;
    rnd_seeded = 1;
    k = 0;
    while (k < 310) { rnd_next(); ++k; }
}
long random(void) {
    if (!rnd_seeded) srandom(1);
    return rnd_next();
}
static char rnd_none[128];
char *initstate(unsigned int seed, char *state, size_t n) {
    srandom(seed);
    return rnd_none;
}
char *setstate(char *state) { return rnd_none; }
