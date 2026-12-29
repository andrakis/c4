// c4lc_lp64b.c -- c4lc -mlp64's semantics (plan-lp64 L2b, c4lc-design
// 14.46): int is C's 32-bit int at 64 bits, so its arithmetic wraps as gcc
// -fwrapv's does (globals, locals, members, elements, through pointers, the
// values of ++ and --, compound assignments, folded constants), the narrow
// types promote to it, and it meets long and unsigned by C's rules: long
// from int sign-extends, int from long is cut, unsigned stays 32 bits. Calls
// through function-pointer tables, and a variadic's int and long arguments.
// Under __LP64__ only (gcc -m64, c4lc -mlp64 at 64 bits): C's types for
// literals, ?: with a pointer or a long arm, sizeof's unsigned long. Every
// int is printed as a long (pl), so a value left unwrapped in its word would
// show. Two goldens: gcc -m64 -fwrapv's (c4lc-lp64b-64.txt) and gcc -m32
// -fwrapv's (c4lc-lp64b-32.txt, the 32-bit target, where -mlp64 changes
// nothing). It has two casts gcc warns about, which -mlp64 warns about too.
#ifndef __c4_word__
#include <stdio.h>
#include <stdarg.h>
#endif
// a long a variadic gets: past 32 bits only where long is
#ifdef __LP64__
#define BIG 5000000000L
#define BIG2 (1L << 40)
#else
#define BIG 500000L
#define BIG2 (1L << 20)
#endif

void pl(char *what, long v) { printf("%s %ld\n", what, v); }
void pu(char *what, unsigned long v) { printf("%s %lu\n", what, v); }

typedef int (*ifn)(int);
typedef long (*lfn)(long);
typedef unsigned (*ufn)(unsigned);

int gx = 2147483647, gy = -2147483647 - 1;
int ga[3] = { 2147483647, -2147483647 - 1, 1073741824 };
struct st { char c; int m; long l; unsigned u; } gs = { 1, 2147483647, 2147483647, 4294967295u };
enum { EMAX = 2147483647, EMIN = -2147483647 - 1 };
int folded = 2147483647 + 1;
int foldmul = 65536 * 65536 + 7;
int foldshl = 1 << 31;
long foldlong = 2147483647L + 1;

int inc(int x) { return x + 1; }
int dbl(int x) { return x * 2; }
int ident(int x) { return x; }
long linc(long x) { return x + 1; }
unsigned uneg(unsigned x) { return -x; }
int narrow(long v) { return v; }
long widen(int x) { return x; }
long uwiden(unsigned u) { return u; }
long mixed(int i, unsigned u, long l) { return i + u + l; }
int lowbits(char *p) { return (int)p - (int)p; }
char *mkptr(int v) { return (char *)v; }

ifn itab[3] = { inc, dbl, inc };
struct optab { ifn f; lfn g; ufn h; } ot = { dbl, linc, uneg };

#ifndef __c4_word__
long vsum(int n, ...) {
    va_list ap; long s = 0; int k;
    va_start(ap, n);
    for (k = 0; k < n; k++) {
        if (k & 1) s = s * 3 + va_arg(ap, long);
        else s = s * 3 + va_arg(ap, int);
    }
    va_end(ap);
    return s;
}
#else
// the variadic bundle is words, so a long's (the LP64 stdarg.h's walk;
// libc's is plan-lp64 L4's): ap[0] the count, the arguments after it
long va_stack[64];
long va_top, *va_from, *va_at, va_n;
long *__c4cc_make_va(long count) {
    va_n = count;
    va_at = &count + count;
    va_from = va_stack + va_top;
    va_stack[va_top++] = count;
    while (va_n--) { va_stack[va_top++] = *va_at; --va_at; }
    return va_from;
}
long vsum(int n, ...) {
    long *ap; long s = 0; int k;
    ap = *((long **)&n - 1);
    for (k = 0; k < n; k++) {
        if (k & 1) s = s * 3 + ap[k + 1];
        else s = s * 3 + (int)ap[k + 1];
    }
    va_top = 0;
    return s;
}
#endif

int main() {
    int i, j, x, lx, *pi, k, n;
    unsigned u, uu;
    long l, r;
    short s; unsigned short us; unsigned char a, b, c;
    struct st ls;
    int la[3];
    char *cp;

    // wrap: + - * << and unary -, on operands the compiler does not know
    x = gx; i = gy;
    pl("add", x + 1);
    pl("sub", i - 1);
    pl("mul", x * 3);
    pl("mul2", (x / 2 + 1) * 2);
    pl("shl", (x >> 1) << 2);
    pl("neg", -i);
    pl("div", (x + 1) / 2);
    pl("mod", (x + 1) % 3);
    pl("shr", (x + 1) >> 28);
    pl("cmp", x + 1 < x);
    pl("enum", EMAX + gx - gx + 1);
    // the values of ++ and --, and what is left
    pl("preinc", ++gx); pl("after", gx);
    pl("postdec", gx--); pl("after", gx);
    lx = 2147483647; lx++; pl("local", lx);
    lx = -2147483647 - 1; pl("predec", --lx); pl("after", lx);
    ga[0]++; ga[1]--; pl("elem", ga[0]); pl("elem", ga[1]);
    gs.m += 1; pl("member", gs.m);
    gs.l += 1; pl("lmember", gs.l);
    gs.u += 1; pl("umember", gs.u);
    pi = &ga[2]; *pi *= 2; pl("ptr", *pi);
    ls = gs; ls.m = 2147483647; ls.m <<= 1; pl("lsm", ls.m);
    la[0] = 2147483647; la[0] += la[0]; pl("la", la[0]);
    j = 1073741824; j *= 4; pl("cmul", j);
    j = 5; j -= 2147483647; j -= 10; pl("csub", j);
    // folded constants
    pl("folded", folded); pl("foldmul", foldmul); pl("foldshl", foldshl);
    pl("foldlong", foldlong);
    pl("fold2", 2147483647 + 2);
    pl("foldneg", -(-2147483647 - 1));
    // promotions: the narrow types meet in int
    a = 200; b = 200; pl("ucmul", a * b * 60000);
    c = 128; pl("ucshl", c << 24);
    s = -1; us = 65535; pl("seq", s == us); pl("usmul", us * us);
    s = 30000; pl("sadd", s + s);
    // int, long and unsigned
    i = -1; u = 1; l = -1;
    pl("iltu", i < u); pl("ltu", l < u); pl("illu", i < (long)u);
    pl("ipl", i + 0L);
    x = 100000; pl("imul", x * x); pl("lmul", (long)x * x); pl("lmul2", x * 100000L);
    pl("trunc", narrow(4294967297L)); pl("trunc2", narrow(2147483648L));
    pl("argcut", ident(4294967297L));
    pl("widen", widen(-1)); pl("uwiden", uwiden(4294967295u));
    pu("ulfromi", (unsigned long)i);
    pu("ulfromu", (unsigned long)u);
    pl("mixed", mixed(-1, 0, 0)); pl("mixed2", mixed(-1, 0, 1));
    u = 3000000000u; pl("uwrap", u * 2); pl("uplus", u + u);
    l = 5000000000L; x = l; pl("assigncut", x);
    x = (int)4294967295u; pl("castu", x);
    x = l + 1; pl("cut2", x);
    i = -7; pl("sdiv", i / 2); pl("smod", i % 3);
    u = 7; pl("udiv", i / u);
    pl("shr", -1 >> 28); pl("ushr", (unsigned)-1 >> 28);
    // through function-pointer tables
    pl("tab0", itab[0](2147483647)); pl("tab1", itab[1](1073741824)); pl("tab2", itab[2](5));
    pl("otf", ot.f(-1073741825)); pl("otg", ot.g(2147483647)); pl("oth", ot.h(1));
    pl("cond", (gx ? dbl : inc)(1073741824));
    for (k = 0, r = 0; k < 3; k++) r = r * 7 + itab[k](k * 1000000000);
    pl("loop", r);
    // a variadic's int and long arguments
    x = 2147483647;
    pl("va", vsum(4, -5, BIG, x + 1, -7L));
    pl("va2", vsum(3, (int)BIG, BIG2, (short)-3));
    // casts gcc warns about at LP64
    cp = "lp"; pl("lowbits", lowbits(cp)); pl("mkptr", mkptr(0) == 0);
    pl("wstr", sizeof(L"ab"));
#ifdef __LP64__
    // C's types for literals: int, unsigned, long, unsigned long
    pl("lits", sizeof(2147483647) * 10 + sizeof(2147483648));
    pl("lits2", sizeof(0x7FFFFFFF) * 10 + sizeof(0x80000000));
    pl("lits3", sizeof(0x100000000) * 10 + sizeof(1u));
    pl("lits4", sizeof(1L) * 10 + sizeof(1UL));
    pl("hexu", 0x80000000 > 0); pl("decl", -2147483648 < 0);
    pl("uwrapl", 0xFFFFFFFF + 1); pl("lwrapl", 4294967295 + 1);
    pl("ucmp", -1 < 0x80000000); pl("lcmp", -1L < 0x80000000);
    pl("ulit", 0xFFFFFFFFFFFFFFFF > 0);
    // ?: takes C's type
    k = 1; l = 2; x = 100000; cp = "abc";
    pl("condsz", sizeof(k ? l : x)); pl("condsz2", sizeof(k ? x : 'a'));
    pl("condlong", (k ? 1L : x) * x);
    pl("condlong2", (k ? x : 1L) * x);
    pl("condptr", *((k ? cp : 0) + 1));
    pl("condptr2", *((!k ? 0 : cp) + 2));
    pl("condiptr", *((k ? ga : 0) + 2));
    u = 4294967295u; i = -1;
    pl("condu", k ? i : u); pl("condl", (long)(k ? u : 0L));
    pl("condfp", (k ? ot.f : 0)(21));
    // sizeof is unsigned long
    i = -1;
    pl("szneg", i < sizeof(int)); pl("szsub", sizeof(int) - 5 > 0);
    pu("szdiv", (sizeof(int) - 5) / 2);
    n = sizeof(ga) / sizeof(ga[0]); pl("szn", n);
    {
        enum { SZ = sizeof(int) - 5 > 0 };
        int arr2[sizeof(long) - sizeof(int) > 0 ? 3 : 5];
        pl("szenum", SZ); pl("szarr", sizeof(arr2) / sizeof(arr2[0]));
    }
    // a case label converted to the switch's type
    x = -2147483647 - 1;
    switch (x) { case 0x80000000: pl("case", 1); break; default: pl("case", 0); }
#endif
    return 0;
}
