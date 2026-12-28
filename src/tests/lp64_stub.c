// lp64_stub.c -- the stub library of plan-lp64 L3's LP64 hello
// (src/tests/lp64_hello.c): a line out and a number in decimal, its own
// output, no libc (there is no LP64 libc before L5). Built c4lc -mlp64
// -c, it is linked with the hello on the bare machines (src/tests/
// lp64link.sh: c4's printf opcode) and made a shared library, -fpic, for
// C4IX (-DLP64_C4IX, src/c4pc/tests/test-c4ix-lp64.sh: SYS_WRITE, as
// libc4ix's write makes it). Built without -mlp64 it is the ILP64 copy;
// gcc -m64 -fwrapv builds both files for the golden,
// src/c4sp/tests/expected/lp64-hello.txt.
#ifdef __GNUC__
#include <stdio.h>
#endif

// what the hello hands over: 16 bytes in LP64 (gcc -m64's), 24 in ILP64
struct pair { int a; int b; long c; };

int stub_calls;          // a global int: 4 bytes in LP64

void stub_puts(char *s) {
    long n;
    ++stub_calls;
    n = 0;
    while (s[n]) ++n;
#ifdef LP64_C4IX
    // SYS_WRITE (200) to fd 1, its arguments in reverse (libc4ix.c's gate)
    __c4_opcode(n, (long)s, 1, 200);
    __c4_opcode(1, (long)"\n", 1, 200);
#else
    printf("%s\n", s);
#endif
}

// WHAT, a space and V in decimal, as a line
void stub_int(char *what, long v) {
    char buf[96], num[24];
    int i, k;
    long u, d;
    ++stub_calls;
    k = 0;
    while (what[k] && k < 64) { buf[k] = what[k]; ++k; }
    buf[k] = ' '; ++k;
    if (v < 0) { buf[k] = '-'; ++k; }
    i = 0;
    u = v;
    do {
        d = u % 10;
        if (d < 0) d = -d;
        num[i] = '0' + d; ++i;
        u = u / 10;
    } while (u);
    while (i > 0) { --i; buf[k] = num[i]; ++k; }
    buf[k] = 0;
    stub_puts(buf);
}

// the pair's fields, and the size the library has for it
long stub_pair(struct pair *p) {
    ++stub_calls;
    stub_int("a", p->a);
    stub_int("b", p->b);
    stub_int("c", p->c);
    return sizeof(struct pair);
}
