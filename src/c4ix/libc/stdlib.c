// libc: stdlib.h. libc.h has the interface.
//
// malloc is the VM's allocator (the MALC opcode, which C4IX services for
// a protected task), with one word in front of each block holding its
// size: that is all realloc needs to copy, since the VM's own realloc
// opcode is not one a protected task may use.

#include "sys.h"
#include "libc.h"

char *malloc(int n) {
    int *p;
    if (n < 0) { errno = ENOMEM; return 0; }
    p = (int *)__libc_malloc(n + sizeof(int));
    if (!p) { errno = ENOMEM; return 0; }
    p[0] = n;
    return (char *)(p + 1);
}

void free(char *p) {
    if (p) __libc_free((char *)((int *)p - 1));
}

char *calloc(int n, int size) {
    char *p;
    if (n < 0 || size < 0) { errno = ENOMEM; return 0; }
    if ((p = malloc(n * size))) memset(p, 0, n * size);
    return p;
}

char *realloc(char *p, int n) {
    char *q;
    int old;
    if (!p) return malloc(n);
    if (n == 0) { free(p); return 0; }
    old = ((int *)p)[-1];
    if (n <= old) return p;
    if (!(q = malloc(n))) return 0;
    memcpy(q, p, old);
    free(p);
    return q;
}

// ---- exit ----

static int *atexit_fns;
static int atexit_n;

int atexit(int fn) {
    if (!atexit_fns) atexit_fns = (int *)malloc(32 * sizeof(int));
    if (!atexit_fns || atexit_n >= 32) return -1;
    atexit_fns[atexit_n++] = fn;
    return 0;
}

void exit(int code) {
    int fn;
    while (atexit_n > 0) { fn = atexit_fns[--atexit_n]; fn(); }
    fflush(stdout);
    fflush(stderr);
    uexit(code);
}

void _exit(int code) { uexit(code); }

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
int labs(int v) { return v < 0 ? -v : v; }

static int digit_of(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'z') return c - 'a' + 10;
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    return 99;
}

// the value of S in BASE (0: by its prefix), its sign in *NEG; *END past it
static unsigned int parse_num(char *s, char **end, int base, int *neg) {
    unsigned int v;
    int d, any;
    char *p;
    p = s;
    while (isspace(*p)) ++p;
    *neg = 0;
    if (*p == '-') { *neg = 1; ++p; } else if (*p == '+') ++p;
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X') && digit_of(p[2]) < 16) { p = p + 2; base = 16; }
    else if (base == 0 && p[0] == '0') base = 8;
    else if (base == 0) base = 10;
    v = 0; any = 0;
    while ((d = digit_of(*p)) < base) { v = v * base + d; ++p; any = 1; }
    if (end) *end = any ? p : s;
    return v;
}

int strtol(char *s, char **end, int base) {
    unsigned int v;
    int neg;
    v = parse_num(s, end, base, &neg);
    return neg ? -(int)v : (int)v;
}

unsigned int strtoul(char *s, char **end, int base) {
    unsigned int v;
    int neg;
    v = parse_num(s, end, base, &neg);
    return neg ? -v : v;
}

// long long's: 64 bits, at 32 bits as at 64
static unsigned long long parse_ll(char *s, char **end, int base, int *neg) {
    unsigned long long v;
    int d, any;
    char *p;
    p = s;
    while (isspace(*p)) ++p;
    *neg = 0;
    if (*p == '-') { *neg = 1; ++p; } else if (*p == '+') ++p;
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X') && digit_of(p[2]) < 16) { p = p + 2; base = 16; }
    else if (base == 0 && p[0] == '0') base = 8;
    else if (base == 0) base = 10;
    v = 0; any = 0;
    while ((d = digit_of(*p)) < base) { v = v * base + d; ++p; any = 1; }
    if (end) *end = any ? p : s;
    return v;
}
long long strtoll(char *s, char **end, int base) {
    unsigned long long v;
    int neg;
    v = parse_ll(s, end, base, &neg);
    return neg ? -(long long)v : (long long)v;
}
unsigned long long strtoull(char *s, char **end, int base) {
    unsigned long long v;
    int neg;
    v = parse_ll(s, end, base, &neg);
    return neg ? -v : v;
}
long long atoll(char *s) { return strtoll(s, 0, 10); }

int atoi(char *s) { return strtol(s, 0, 10); }
int atol(char *s) { return strtol(s, 0, 10); }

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
void qsort(char *base, int n, int size, int cmp) {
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

char *bsearch(char *key, char *base, int n, int size, int cmp) {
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
// execve (__libc_envp). Its strings are execve's at first, then setenv's
// (the library's, freed when replaced), or putenv's, which are the
// caller's own: a change to one is the environment's. A program reaches
// the vector through environ (libc.h), *__c4ix_environ(), since a shared
// library hands programs functions and not data.
static char **env_vec;       // environ
static char *env_own;        // each string's: 1 if setenv made it (and frees it)
static int env_n;            // strings in env_vec
static int env_cap;          // room for, besides the 0 that ends it
static int env_ready;

static int env_room(int n) {
    char **v;
    char *o;
    int cap, i;
    if (env_vec && n <= env_cap) return 1;    // (made even for none: its ending 0)
    cap = env_cap * 2;
    if (cap < n + 16) cap = n + 16;
    if (!(v = (char **)malloc((cap + 1) * sizeof(int)))) return 0;
    if (!(o = malloc(cap + 1))) { free((char *)v); return 0; }
    i = 0;
    while (i < env_n) { v[i] = env_vec[i]; o[i] = env_own[i]; ++i; }
    v[env_n] = 0;
    if (env_vec) { free((char *)env_vec); free(env_own); }
    env_vec = v;
    env_own = o;
    env_cap = cap;
    return 1;
}

static void env_import() {
    char **e;
    int n;
    env_ready = 1;
    e = uenviron();
    n = 0;
    while (e && e[n]) ++n;
    if (!env_room(n)) return;
    n = 0;
    while (e && e[n]) {
        if (strchr(e[n], '=')) { env_vec[env_n] = e[n]; env_own[env_n] = 0; ++env_n; }
        ++n;
    }
    env_vec[env_n] = 0;
}

// the string NAME= starts, -1 if none: N, its length (to an = in NAME, or its end)
static int env_find(char *name, int n) {
    int i;
    if (!env_ready) env_import();
    i = 0;
    while (i < env_n) {
        if (!strncmp(env_vec[i], name, n) && env_vec[i][n] == '=') return i;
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

// S in at I (a new one past the end), its own (setenv's) or not (putenv's)
static int env_put(int i, char *s, int own) {
    if (i < 0) {
        if (!env_room(env_n + 1)) { errno = ENOMEM; return -1; }
        i = env_n++;
        env_vec[env_n] = 0;
    } else if (env_own[i]) free(env_vec[i]);
    env_vec[i] = s;
    env_own[i] = own;
    return 0;
}

char *getenv(char *name) {
    int i;
    if (!name || (i = env_find(name, strlen(name))) < 0) return 0;
    return env_vec[i] + strlen(name) + 1;
}

char ***__c4ix_environ() {
    if (!env_ready) env_import();
    return &env_vec;
}

// NAME=VALUE for each, ending in 0: what execv hands execve (environ itself)
char **__libc_envp() {
    if (!env_ready) env_import();
    if (!env_vec) env_room(0);
    return env_vec;
}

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

int unsetenv(char *name) {
    int i;
    if (!name || !*name || strchr(name, '=')) { errno = EINVAL; return -1; }
    if ((i = env_find(name, strlen(name))) < 0) return 0;
    if (env_own[i]) free(env_vec[i]);
    while (i < env_n) { env_vec[i] = env_vec[i + 1]; env_own[i] = env_own[i + 1]; ++i; }
    --env_n;
    return 0;
}

int clearenv() {
    int i;
    if (!env_ready) env_import();
    i = 0;
    while (i < env_n) { if (env_own[i]) free(env_vec[i]); ++i; }
    env_n = 0;
    if (env_vec) env_vec[0] = 0;
    return 0;
}

// ---- rand: the C standard's example generator ----

static unsigned int rand_next = 1;

// No shell takes a command line from a program here yet: system(0) says
// there is none, and anything else fails
int system(char *cmd) {
    if (!cmd) return 0;
    errno = ENOSYS;
    return -1;
}

int rand() {
    rand_next = rand_next * 1103515245 + 12345;
    return (int)((rand_next / 65536) % 32768);
}

void srand(unsigned int seed) { rand_next = seed; }
