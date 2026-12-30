// c4lc_sjany.c -- setjmp where it is no whole condition (plan-perl P1,
// c4lc-design 14.52): c4lc's hoisted if and c4fc's must give one image
// (test-c4fc's C4FC_GEN_SWEEP), and the compiled c4lc the Lisp's
// (test-c4sc-back). c4fc has no typedef, so this declares what setjmp.h
// would, and stands in for libc's four; libc's bttest runs the same
// shapes against glibc.
struct __c4ix_jmp { int __w[8]; };
// stand-ins for libc's (posix.c), so that the unit is a whole program,
// as c4fc wants: test-c4fc compiles it and does not run it
int __c4ix_setjmp(struct __c4ix_jmp *b) { return b->__w[3]; }
void __c4ix_longjmp(struct __c4ix_jmp *b, int v) { b->__w[3] = v; }
int __c4ix_jmpval(struct __c4ix_jmp *b) { return b->__w[3]; }
void __c4ix_sjmask(struct __c4ix_jmp *b, int save) { b->__w[4] = save; }
struct __c4ix_jmp jb;
struct env { int ret; int pad; struct __c4ix_jmp buf; };
int g;

int f(int x) {
    int r, k, n;
    struct env e;
    // an assignment, then a block with a local of its own after it
    r = __c4ix_setjmp(&jb);
    if (r == 0) __c4ix_longjmp(&jb, 3);
    {
        int inner;
        inner = 1;
        k = !__c4ix_setjmp(&jb) + inner;
    }
    // a member (perl's old JMPENV_PUSH), inside ?:, a comma's last
    e.ret = __c4ix_setjmp(&e.buf);
    n = (__c4ix_setjmp(&jb) == 0) ? 10 : 20;
    r = (k = 4, __c4ix_setjmp(&jb));
    r = (__c4ix_sjmask(&jb, 1), __c4ix_setjmp(&jb));
    // an if's and a switch's condition that is no whole setjmp, each with
    // a body declaring a local after the hoisted one
    if ((r = __c4ix_setjmp(&jb)) != 0) {
        int deep;
        deep = r;
        g = deep;
    }
    switch (r = __c4ix_setjmp(&jb)) {
    case 0: g = 1; break;
    default: g = 2;
    }
    // the shapes that were safe already: unchanged
    if (__c4ix_setjmp(&jb)) g = 5;
    if (__c4ix_setjmp(&jb) == 0) g = 6;
    if (!__c4ix_setjmp(&jb)) g = 8;
    __c4ix_setjmp(&jb);
    if ((__c4ix_sjmask(&jb, 0), __c4ix_setjmp(&jb))) g = 7;
    while (__c4ix_setjmp(&jb) == 0) { g = 9; break; }
    return x + r + k + n + e.ret;
}

// a return's value
int h() {
    return __c4ix_setjmp(&jb) + 1;
}

int main() {
    return f(1) + h();
}
