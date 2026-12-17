// c4lc_edgaps.c -- E1 of the editors plan: the C that glib, vim, mc and
// ncurses write and c4lc did not take (docs/c4lc-design.md, "The editors'
// gaps"). gcc wrote src/c4sp/tests/expected/c4lc-edgaps.txt; c4lc prints
// the same at 32 and 64 bits, plain, -O and -minline. Compiled with -P:
// C4 is the preprocessor's. int is a whole word in c4, so offsets are
// compared with the struct's own addresses rather than printed.

int checks;
int fails;

void check(int ok, int n) {
    checks = checks + 1;
    if (!ok) {
        fails = fails + 1;
        printf("edgaps: check %d gave the wrong answer\n", n);
    }
}

// ---- C1: a declarator in parentheses that group nothing ----
// glib's `int (g_bit_nth_lsf) (gulong mask, gint nth_bit);`, vim's
// `char_u *(names[])` and `char_u *((*fn)(expand_T *, int))`
typedef unsigned char char_u;
typedef struct { int n; } expand_T;
int (twice)(int);
int (twice)(int x) { return x * 2; }
static int ((thrice))(int x) { return x * 3; }
char_u *(names[]) = { (char_u *)"ab", (char_u *)"cd", 0 };
char *((cells)[2][3]);
int ((counter));
static char_u *getn(expand_T *e, int i) { return names[i + e->n]; }
struct cmd { int k; char_u *((*fn)(expand_T *, int)); };
char_u *((*gfn)(expand_T *, int)) = getn;

void parens(void) {
    int (local)(int);
    int (v) = 4;
    char_u *(s);
    struct cmd c;
    expand_T e;
    e.n = 0;
    c.fn = getn;
    s = c.fn(&e, 1);
    check(s[0] == 'c', 1);
    s = (*gfn)(&e, 0);
    check(s[1] == 'b', 2);
    check(twice(v) == 8 && (thrice)(v) == 12, 3);
    check(sizeof(names) == 3 * sizeof(char_u *), 4);
    check(sizeof(cells) == 6 * sizeof(char *), 5);
    counter = 5;
    check(counter == 5, 6);
    check(local(3) == 4, 7);
}
int (local)(int x) { return x + 1; }

// ---- C2: _Static_assert, at file scope and in a block ----
_Static_assert(sizeof(char) == 1, "a char is a byte");
_Static_assert(2 + 2 == 4, "arithmetic");
_Static_assert(sizeof(struct cmd) > sizeof(int));

// ---- C3: offsetof in a static initializer (ncurses, glib) ----
#define OFFSETOF(T, m) ((long)&((T *)0)->m)
struct inner { short x; int y; };
struct rec { char a; int b; char c[3]; struct inner in; int d[4]; };
static const long offs[] = { OFFSETOF(struct rec, a), OFFSETOF(struct rec, b),
    OFFSETOF(struct rec, c), OFFSETOF(struct rec, in.y), OFFSETOF(struct rec, c[2]), OFFSETOF(struct rec, d[3]) };
struct rec grec;

void offsets(void) {
    _Static_assert(OFFSETOF(struct rec, a) == 0, "the first member");
    check(offs[0] == 0, 10);
    check(offs[1] == (char *)&grec.b - (char *)&grec, 11);
    check(offs[2] == (char *)grec.c - (char *)&grec, 12);
    check(offs[3] == (char *)&grec.in.y - (char *)&grec, 13);
    check(offs[4] == (char *)&grec.c[2] - (char *)&grec, 14); check(offs[5] == (char *)&grec.d[3] - (char *)&grec, 15);
}

// ---- C4: a comment over a backslash-newline in a #define (gmacros.h) ----
#define IS_ODD_PRIME(v) ( \
  ((v) == 3) || ((v) == 5) || \
  /* a comment that goes on \
   * to the next line */ \
  ((v) == 7) || \
  0)
int after_c4 = __LINE__;

// ---- C5: a label just before case (mc's hotlist.c) ----
int labcase(int x) {
    int r;
    r = 0;
    switch (x) {
    case 1:
        r = 10;
        goto l1;
    case 2:
        return 20;
    l1:
    case 3:
        r = r + 3;
        break;
    done: default:
        r = -1;
    }
    if (x == 9) goto done2;
    return r;
done2:
    return 99;
}

// ---- C6: a block's array of structs whose designated initializer calls
// static functions, nested braces and a union (mc's QUICK_* dialogs) ----
struct B { const char *t; int a; int (*cb)(int); };
struct W { int k; union { struct B b; int z; } u; };
static const char *lab(const char *n) { return n; }
static const char *fit(const char *s, int w) { return s + w; }
static int bump(int x) { return x + 1; }
const char *cur = "0123456789abcdefghijklmnopqrstuvwxyz";

int dialog(void) {
    {
        struct W w[] = {
            { .k = 1, .u = { .z = 0, }, },
            { .k = 2, .u = { .b = { .t = fit(lab(cur), 25), .a = 100, .cb = bump, }, }, },
        };
        return w[1].u.b.a + w[1].u.b.cb(1) + w[1].u.b.t[0] + w[0].k;
    }
}

// ---- C7: __builtin_alloca under ?:, a comma, twice in a statement ----
#define g_alloca0(size) ((size) == 0 ? 0 : zero(__builtin_alloca(size), (size)))
#define g_newa0(T, n) ((T *) g_alloca0(sizeof(T) * (n)))

char *zero(char *p, int n) {
    int i;
    for (i = 0; i < n; i++) p[i] = 0;
    return p;
}
void fill(char *p, int n, int v) {
    int i;
    for (i = 0; i < n; i++) p[i] = v;
}
int apart(char *a, int na, char *b, int nb) {
    return a + na <= b || b + nb <= a;
}

int allocas(int n) {
    int *z;
    char *p, *q, *r;
    int i, s, keep;
    keep = 1234;
    s = 0;
    z = g_newa0(int, n);
    for (i = 0; i < n; i++) s = s + z[i];
    check(s == 0, 20);
    check(g_newa0(int, 0) == 0, 21);
    p = n > 2 ? __builtin_alloca(n) : __builtin_alloca(2);
    fill(p, n > 2 ? n : 2, 'p');
    q = __builtin_alloca(n + 1), q[n] = 0, fill(q, n, 'q');
    check(apart(p, n, q, n + 1) && apart((char *)z, n * sizeof(int), q, n + 1), 22);
    check(apart(__builtin_alloca(4), 4, __builtin_alloca(4), 4), 23);
    r = n && keep ? __builtin_alloca(16) : 0;
    fill(r, 16, 'r');
    check(p[0] == 'p' && q[n - 1] == 'q' && q[n] == 0 && keep == 1234, 24);
    return s + keep;
}

// ---- and what the probe met once those were through (E1's rerun) ----
// glib's g_clear_pointer(pp, f): `sizeof *(pp) == sizeof (gpointer)` in a
// _Static_assert, or without one in an array's size, pp `&dir->dirp`
struct gdir { char *dirp; int n; };
#warning "c4lc and c4fc take a #warning and go on"
int clearp(struct gdir *dir, char *message) {
    char *local;
    _Static_assert(sizeof *(&message) == sizeof(char *), "a pointer");
    typedef char assert_dirp[sizeof *(&dir->dirp) == sizeof(char *) ? 1 : -1];
    typedef char assert_local[sizeof *(&local) == sizeof(void *) ? 1 : -1];
    local = message;
    dir->dirp = 0;
    return sizeof(assert_dirp) + sizeof(assert_local) + (local == message);
}

// ---- long long constants, all 64 bits of them at 32 bits too (glib's
// gtree.c), the whole constant a word again at the end ----
_Static_assert(((1ULL) << (40 - 2)) >= 4294967295U, "a wide shift");
_Static_assert((0x100000000LL >> 32) == 1, "a wide literal");
_Static_assert((unsigned long long) -1 > 0xffffffffULL, "a cast to unsigned long long");
_Static_assert((1LL << 33) / 3 % 1000 == 530 && -(1LL << 33) / 3 % 1000 == -530, "division");
_Static_assert(~0LL >> 40 == -1 && ~0ULL >> 40 == 0xffffff, "a shift right");
_Static_assert((1LL << 40 || 0) && !(1LL << 40 && 0), "&& and ||");
enum { E_HI = (int) (0x123456789LL >> 8), E_LOW = (int) (0x100000005LL & 0xff) };
static int wide_arr[(1ULL << 34) > 0 ? 3 : -1];
int llcase(int x) {
    switch (x) {
    case (int) ((1LL << 40) >> 38): return 1;
    case (int) (1LL << 32 ? 7 : 8): return 2;
    }
    return 0;
}

// ---- constructor and destructor are names outside an attribute (glib's
// gthread.h), and an array type's sizeof is a constant (its gvariant.c) ----
struct keyfns { int (*private_new)(int destructor); int constructor; };
static int ctors;
static void __attribute__((constructor)) count_ctor(void) { ++ctors; }
static int named(int constructor, int destructor) {
    struct keyfns k;
    k.constructor = constructor * 10;
    return k.constructor + destructor;
}
_Static_assert(sizeof(char[7]) == 7 && sizeof(int[2][3]) == 6 * sizeof(int), "an array type's size");
static char sized[sizeof(short[5])];
// a long long constant expression in a static initializer, all of its 64 bits
// at 32 bits too (glib's G_GUINT64_CONSTANT: SHA-512's table)
static const unsigned long long lltab[4] = { (0x7137449123ef65cdULL), 1ULL << 40, (0xffffffffULL), 3 };
static unsigned long long llone = (0x123456789abcdef0ULL);
static long long llneg = -(5LL << 33);
static struct { int a; long long b; int c; } llmem = { 5, (0x7fffffff00000001LL), 9 };
static int llinit(void) {
    return lltab[0] >> 32 == 0x71374491 && (unsigned) lltab[0] == 0x23ef65cdU && lltab[1] >> 32 == 256
        && lltab[2] >> 32 == 0 && (unsigned) lltab[2] == 0xffffffffU && lltab[3] == 3
        && llone >> 32 == 0x12345678 && (unsigned) llone == 0x9abcdef0U && llneg == -42949672960LL
        && llmem.a == 5 && llmem.b >> 32 == 0x7fffffff && (unsigned) llmem.b == 1 && llmem.c == 9;
}
static int stepped(short **pp) {
    short **qq = pp;
    { _Static_assert(sizeof *(pp++) == sizeof(void *) && sizeof **(--qq) == 2, "the size of what a step gives"); }
    return pp == qq;
}
// a variable named include, and a < after it on its line (vim's textobject.c):
// no #include's <header>
int named_include(int include, int count) {
    if (!include && count < 2) ++count;
    return include && count < 9 ? count : count > 5 ? 0 - count : 1;
}

int main(void) {
    int i, ok;
    struct gdir gd;
    parens();
    offsets();
    check(IS_ODD_PRIME(7) && !IS_ODD_PRIME(9), 30);
    check(after_c4 == 84, 31);
    printf("labcase: %d %d %d %d %d\n", labcase(1), labcase(2), labcase(3), labcase(5), labcase(9));
    printf("dialog: %d\n", dialog());
    ok = 1;
    for (i = 0; i < 1000; i++) if (allocas(5 + i % 7) != 1234) ok = 0;
    check(ok, 32);
    check(clearp(&gd, "m") == 3 && gd.dirp == 0, 33);
    check(E_HI == 0x1234567 && E_LOW == 5, 34);
    check(sizeof(wide_arr) == 3 * sizeof(int), 35);
    check(llcase(4) == 1 && llcase(7) == 2, 36);
    check(named(4, 2) == 42 && ctors == 1, 37);
    check(sizeof(sized) == 10 && stepped(0), 38);
    check(llinit(), 39);
    check(named_include(1, 4) == 4 && named_include(0, 7) == -7 && named_include(0, 1) == 1, 40);
    printf("edgaps: %d checks, %d wrong\n", checks, fails);
    return 0;
}
