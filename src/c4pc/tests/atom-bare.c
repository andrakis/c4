// atom-bare.c -- CAS, XCHG and FADD on a bare machine of one CPU, with no
// trap handler (plan-pgaccel A1; test-c4pc-atom1.sh). c4pc and libjs run
// them as instructions with CPUs or without; before, a machine without
// CPUs had none of the three, and this halted at the first ("is not an
// instruction this machine has"). Each op's result and word, and a sum of
// 1,000 FADDs; the same output, and the same cycles, on every engine.

int x;

int main() {
    int r, i, hi;
    x = 5;
    r = __c4_cas((int)&x, 5, 9);
    printf("bare: cas match %d %d\n", r, x);
    r = __c4_cas((int)&x, 5, 1);
    printf("bare: cas miss %d %d\n", r, x);
    r = __c4_xchg((int)&x, 0 - 3);
    printf("bare: xchg %d %d\n", r, x);
    r = __c4_fadd((int)&x, 10);
    printf("bare: fadd %d %d\n", r, x);
    hi = 1 << (8 * sizeof(int) - 1);
    x = hi - 1;
    r = __c4_fadd((int)&x, 1);
    printf("bare: fadd wraps %d\n", r == hi - 1 && x == hi && x < 0);
    x = 0;
    i = 0;
    while (i < 1000) { __c4_fadd((int)&x, 2); ++i; }
    printf("bare: 1000 fadds %d\n", x);
    return 0;
}
