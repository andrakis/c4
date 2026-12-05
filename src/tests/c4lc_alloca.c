// c4lc_alloca.c -- __builtin_alloca (docs/busybox-port.md section 9, O4):
// n bytes in the caller's frame, rounded up to words, freed when it
// returns. In a loop and in recursion, as a statement, a for's first
// clause and a local's initializer, under a cast, into a global, through
// a pointer and into a struct member, and as an argument -- Busybox's
// strcpy(alloca(n), s); the locals, later calls' arguments and the stack
// after a thousand calls intact; and a tail call (-O) from one such
// function into another. c4lc and c4fc compile it alike.

int checks;
int fails;
int *gp;
int firstblock;
struct box { char *b; int n; };

void check(int ok, int n) {
    checks = checks + 1;
    if (!ok) {
        fails = fails + 1;
        printf("alloca: check %d gave the wrong answer\n", n);
    }
}

int sum3(int a, int b, int c) { return a * 100 + b * 10 + c; }

int fill(char *p, int n, int v) {
    int i;
    i = 0;
    while (i < n) { p[i] = v; i = i + 1; }
    return n;
}

char *filled(char *p, int n, int v) {
    fill(p, n, v);
    return p;
}

int same(char *p, int n, int v) {
    int i;
    i = 0;
    while (i < n) { if (p[i] != v) return 0; i = i + 1; }
    return 1;
}

// where the stack is: a local's address, one call down
int where(void) {
    int x;
    x = 0;
    return (int)&x;
}

// recursion: each level's block outlives the deeper levels' calls
int deep(int n) {
    char *p;
    int r;
    p = __builtin_alloca(n + 3);
    fill(p, n + 3, 'a' + n);
    r = 1;
    if (n > 0) r = deep(n - 1);
    return r && same(p, n + 3, 'a' + n);
}

// a loop: ten blocks, all live at once, each below the one before
int loop(void) {
    char *ps[10];
    int i;
    int ok;
    for (i = 0; i < 10; i++) {
        ps[i] = __builtin_alloca(i * 7 + 1);
        fill(ps[i], i * 7 + 1, '0' + i);
    }
    ok = 1;
    for (i = 0; i < 10; i++) {
        if (!same(ps[i], i * 7 + 1, '0' + i)) ok = 0;
        if (i > 0) if (ps[i] >= ps[i - 1]) ok = 0;
    }
    return ok;
}

// a local's initializer, under a cast; the locals either side untouched
int init(int n) {
    int before = 1234;
    long *w = (long *)__builtin_alloca(n * sizeof(long));
    int after = 5678;
    int i;
    for (i = 0; i < n; i++) w[i] = i * i;
    for (i = 0; i < n; i++) if (w[i] != i * i) return 0;
    return before == 1234 && after == 5678;
}

// into a global, through a pointer, into a struct member, and a for's
// first clause; a call with arguments afterwards
int places(void) {
    struct box bx;
    int **pp;
    char *q;
    int i;
    pp = &gp;
    gp = __builtin_alloca(4 * sizeof(int));
    gp[0] = 11;
    gp[3] = 44;
    if (gp[0] + gp[3] != 55) return 0;
    *pp = __builtin_alloca(sizeof(int));
    **pp = 77;
    bx.b = __builtin_alloca(16);
    bx.n = 16;
    fill(bx.b, bx.n, 'x');
    i = 0;
    for (q = __builtin_alloca(16); i < 16; i++) q[i] = i;
    for (i = 0; i < 16; i++) if (q[i] != i) return 0;
    return *gp == 77 && same(bx.b, bx.n, 'x') && sum3(1, 2, 3) == 123;
}

// as an argument: of a call that is an assignment's right side, of one
// that is an initializer, and of one that is the whole statement
int args(void) {
    char *c = filled((char *)__builtin_alloca(5), 5, 'c');
    char *a;
    char *b;
    a = filled(__builtin_alloca(12), 12, 'a');
    filled(__builtin_alloca(3), 3, 'z');
    b = filled(__builtin_alloca(7), 7, 'b');
    return same(a, 12, 'a') && same(b, 7, 'b') && same(c, 5, 'c') && b < a && a < c;
}

// word-aligned; 0 bytes is no words; 1 byte past a word is two (c4's
// rounding: gcc's alloca rounds to 16 bytes, and fails this one)
int sizes(void) {
    char *a;
    char *b;
    char *c;
    a = __builtin_alloca(1);
    b = __builtin_alloca(0);
    c = __builtin_alloca(sizeof(char *) + 1);
    return ((int)a & (sizeof(char *) - 1)) == 0 && b == a
        && a - c == 2 * sizeof(char *);
}

// freed on return: a thousand calls of 2000 bytes would be 2 MB of
// stack if not, and every call's block is where the first one's was
int once(int n) {
    char *p;
    p = __builtin_alloca(2000);
    if (firstblock == 0) firstblock = (int)p;
    if ((int)p != firstblock) return -1;
    p[0] = n;
    p[1999] = n;
    return p[0] + p[1999];
}

int many(void) {
    int i;
    int s;
    s = 0;
    for (i = 0; i < 1000; i++) s = s + once(i & 63);
    return s;
}

// -O makes `return tailee();` a jump into tailee past its ENT, in this
// frame, with tailer's block still below it
int tailee(void) {
    char *p;
    p = __builtin_alloca(32);
    fill(p, 32, 't');
    return same(p, 32, 't') + sum3(4, 5, 6);
}

int tailer(void) {
    char *p;
    p = __builtin_alloca(64);
    fill(p, 64, 'u');
    if (!same(p, 64, 'u')) return 0;
    return tailee();
}

int main() {
    int w0;
    int w;
    w0 = where();
    check(deep(12), 1);
    check(loop(), 2);
    check(init(9), 3);
    check(places(), 4);
    check(sizes(), 5);
    check(many() == 62040, 6);
    w = where();            // at a statement's level, as w0 was
    check(w == w0, 7);
    check(tailer() == 457, 8);
    w = where();
    check(w == w0, 9);
    check(args(), 10);
    printf("alloca: %d checks, %d wrong\n", checks, fails);
    return fails != 0;
}
