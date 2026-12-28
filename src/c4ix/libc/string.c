// libc: string.h and ctype.h. libc.h has the interface.
//
// memcpy, memset and memcmp are the VM's own opcodes underneath
// (opcodes.c): this library is compiled with -fno-builtin, so the names
// are its to define, and the opcodes do the work at host speed.

#include "sys.h"
#include "libc.h"
#include "../include/c4ix_accel.h"

// The string loops below are the host's where the machine has them (the
// "c4str" module: c4ix_accel.h, plan-editors-speed item 5): one instruction
// for a whole string, where each byte here is 25 or so. The module's base is
// asked for again every CS_ASK calls (cs_find decodes the module's name on
// libjs), so the machine's switch for its accelerators is followed within
// a moment; 0 where it has none, and the loops run, as on every machine
// before these.
enum { CS_ASK = 4096 };
static int cs_b, cs_left;
static int cs_ask() { cs_left = CS_ASK; cs_b = cs_find(); return cs_b; }
#define cs_base() (--cs_left > 0 ? cs_b : cs_ask())

char *memcpy(char *d, char *s, int n) {
    if (n > 0) __libc_memcpy(d, s, n);
    return d;
}

char *memset(char *d, int c, int n) {
    if (n > 0) __libc_memset(d, c, n);
    return d;
}

int memcmp(char *a, char *b, int n) {
    if (n <= 0) return 0;
    return __libc_memcmp(a, b, n);
}

char *memmove(char *d, char *s, int n) {
    int i;
    if (n <= 0 || d == s) return d;
    if (d < s || d >= s + n) return memcpy(d, s, n);
    // overlapping, destination above: copy from the end
    i = n;
    while (i > 0) { --i; d[i] = s[i]; }
    return d;
}

char *memchr(char *s, int c, int n) {
    int i, b;
    if ((b = cs_base())) return (char *)cs_memchr(b, s, c, n);
    c = c & 255;
    i = 0;
    while (i < n) { if ((s[i] & 255) == c) return s + i; ++i; }
    return 0;
}

int strlen(char *s) {
    char *p;
    int b;
    if ((b = cs_base())) return cs_strlen(b, s);
    p = s;
    while (*p) ++p;
    return p - s;
}

int strnlen(char *s, int n) {
    int i;
    // n below 0: (size_t)-1 and the like, past any memory here, so no limit
    if (n < 0) return strlen(s);
    i = 0;
    while (i < n && s[i]) ++i;
    return i;
}

int strcmp(char *a, char *b) {
    int x;
    if ((x = cs_base())) return cs_strcmp(x, a, b);
    while (*a && *a == *b) { ++a; ++b; }
    return (*a & 255) - (*b & 255);
}

int strncmp(char *a, char *b, int n) {
    int x;
    if ((x = cs_base())) return cs_strncmp(x, a, b, n);
    while (n > 0 && *a && *a == *b) { ++a; ++b; --n; }
    if (n == 0) return 0;
    return (*a & 255) - (*b & 255);
}

int strcasecmp(char *a, char *b) {
    int x;
    if ((x = cs_base())) return cs_strcasecmp(x, a, b);
    while (*a && tolower(*a) == tolower(*b)) { ++a; ++b; }
    return tolower(*a & 255) - tolower(*b & 255);
}

int strncasecmp(char *a, char *b, int n) {
    int x;
    if ((x = cs_base())) return cs_strncasecmp(x, a, b, n);
    while (n > 0 && *a && tolower(*a) == tolower(*b)) { ++a; ++b; --n; }
    if (n == 0) return 0;
    return tolower(*a & 255) - tolower(*b & 255);
}

char *strcpy(char *d, char *s) {
    char *r;
    r = d;
    while ((*d = *s)) { ++d; ++s; }
    return r;
}

char *strncpy(char *d, char *s, int n) {
    int i;
    i = 0;
    while (i < n && s[i]) { d[i] = s[i]; ++i; }
    while (i < n) { d[i] = 0; ++i; }
    return d;
}

char *strcat(char *d, char *s) {
    strcpy(d + strlen(d), s);
    return d;
}

char *strncat(char *d, char *s, int n) {
    char *p;
    p = d + strlen(d);
    while (n > 0 && *s) { *p++ = *s++; --n; }
    *p = 0;
    return d;
}

char *strchr(char *s, int c) {
    int b;
    if ((b = cs_base())) return (char *)cs_strchr(b, s, c);
    c = c & 255;
    while (1) {
        if ((*s & 255) == c) return s;
        if (!*s) return 0;
        ++s;
    }
    return 0;
}

// libgen.h's, POSIX's: the last part of a path, and what comes before it.
// Slashes at the end are taken off in place; "" or a null path is "."
char *basename(char *path) {
    char *e;
    if (!path || !*path) return ".";
    e = path + strlen(path) - 1;
    while (e > path && *e == '/') { *e = 0; --e; }
    if (e == path) return path;
    while (e > path && e[-1] != '/') --e;
    return e;
}

char *dirname(char *path) {
    char *e;
    if (!path || !*path) return ".";
    e = path + strlen(path) - 1;
    while (e > path && *e == '/') --e;      // slashes at the end
    while (e >= path && *e != '/') --e;     // the last part
    if (e < path) return ".";
    while (e > path && *e == '/') --e;      // the slashes before it
    e[1] = 0;
    return path;
}

char *strrchr(char *s, int c) {
    char *r;
    int b;
    if ((b = cs_base())) return (char *)cs_strrchr(b, s, c);
    c = c & 255;
    r = 0;
    while (1) {
        if ((*s & 255) == c) r = s;
        if (!*s) return r;
        ++s;
    }
    return r;
}

// strstr and memmem: musl 1.2.5's (musl/strstr.c, musl/memmem.c, MIT; its
// README), Two-Way, linear in the haystack. The loops here before were
// quadratic, and gnulib's configure (GNU m4's: plan-buildtools.md T1)
// times strstr with alarm(5) as its watchdog, which on C4IX ends nothing
// (SIGALRM's default does nothing here): configure waited for ever. Each
// sees size_t unsigned, as musl's code wants (its ip = -1 wraps), under
// its own name; libc's own prototypes call them
#define size_t unsigned long
#define strstr __musl_strstr
#define memmem __musl_memmem
#undef MAX
#undef MIN
#include "musl/strstr.c"
#undef MAX
#undef MIN
#undef BITOP
#include "musl/memmem.c"
#undef MAX
#undef MIN
#undef BITOP
#undef strstr
#undef memmem
#undef size_t
char *strstr(char *h, char *n) { return __musl_strstr(h, n); }

char *strdup(char *s) {
    char *r;
    int n;
    n = strlen(s);
    if (!(r = malloc(n + 1))) return 0;
    memcpy(r, s, n + 1);
    return r;
}

char *strndup(char *s, int n) {
    char *r;
    n = strnlen(s, n);
    if (!(r = malloc(n + 1))) return 0;
    memcpy(r, s, n);
    r[n] = 0;
    return r;
}

int strspn(char *s, char *accept) {
    int n;
    n = 0;
    while (s[n] && strchr(accept, s[n])) ++n;
    return n;
}

int strcspn(char *s, char *reject) {
    int n;
    n = 0;
    while (s[n] && !strchr(reject, s[n])) ++n;
    return n;
}

char *strpbrk(char *s, char *accept) {
    while (*s) { if (strchr(accept, *s)) return s; ++s; }
    return 0;
}

char *strtok_r(char *s, char *delim, char **save) {
    char *t;
    if (!s) s = *save;
    if (!s) return 0;
    s = s + strspn(s, delim);
    if (!*s) { *save = 0; return 0; }
    t = s + strcspn(s, delim);
    if (*t) { *t = 0; *save = t + 1; }
    else *save = 0;
    return s;
}

// the first C in S, or its end
char *strchrnul(char *s, int c) {
    c = c & 255;
    while (*s && (*s & 255) != c) ++s;
    return s;
}

// copies that say where they ended
char *stpcpy(char *d, char *s) {
    while ((*d = *s)) { ++d; ++s; }
    return d;
}
char *stpncpy(char *d, char *s, int n) {
    char *e;
    while (n > 0 && *s) { *d = *s; ++d; ++s; --n; }
    e = d;
    while (n > 0) { *d = 0; ++d; --n; }
    return e;
}
char *mempcpy(char *d, char *s, int n) {
    memcpy(d, s, n);
    return d + n;
}

// *SP's next field, ended by any of DELIM (an empty one between two)
char *strsep(char **sp, char *delim) {
    char *s, *e;
    s = *sp;
    if (!s) return 0;
    e = s + strcspn(s, delim);
    if (*e) { *e = 0; *sp = e + 1; }
    else *sp = 0;
    return s;
}

char *strcasestr(char *h, char *n) {
    int k;
    k = strlen(n);
    while (*h) {
        if (!strncasecmp(h, n, k)) return h;
        ++h;
    }
    return k ? 0 : h;
}

// N's NN bytes in H's HN, or 0; an empty N is at H, as glibc has it
// (musl's, above, linear time)
char *memmem(char *h, int hn, char *n, int nn) {
    if (nn <= 0) return h;
    if (hn < nn) return 0;
    return (char *)__musl_memmem(h, hn, n, nn);
}

static char *strtok_save;
char *strtok(char *s, char *delim) { return strtok_r(s, delim, &strtok_save); }

// ---- ctype: ASCII ----

int isupper(int c) { return c >= 'A' && c <= 'Z'; }
int islower(int c) { return c >= 'a' && c <= 'z'; }
int isalpha(int c) { return isupper(c) || islower(c); }
int isdigit(int c) { return c >= '0' && c <= '9'; }
int isalnum(int c) { return isalpha(c) || isdigit(c); }
int isxdigit(int c) { return isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
int isspace(int c) { return c == ' ' || (c >= 9 && c <= 13); }
int isblank(int c) { return c == ' ' || c == 9; }
int iscntrl(int c) { return (c >= 0 && c < 32) || c == 127; }
int isprint(int c) { return c >= 32 && c < 127; }
int isgraph(int c) { return c > 32 && c < 127; }
int ispunct(int c) { return isgraph(c) && !isalnum(c); }
int toupper(int c) { return islower(c) ? c - 32 : c; }
int tolower(int c) { return isupper(c) ? c + 32 : c; }
int isascii(int c) { return c >= 0 && c < 128; }

// The one locale's collation, C's: a string's bytes in order (strcmp), and
// strxfrm's copy is the string itself
int strcoll(char *a, char *b) { return strcmp(a, b); }
int strxfrm(char *d, char *s, int n) {
    int k;
    k = strlen(s);
    if (k < n) memcpy(d, s, k + 1);
    return k;
}

// BSD's names for strchr and strrchr (strings.h)
char *index(char *s, int c) { return strchr(s, c); }
char *rindex(char *s, int c) { return strrchr(s, c); }
