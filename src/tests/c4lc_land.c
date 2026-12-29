// c4lc_land.c -- what && and || give (docs/c4lc-design.md 14.42). c4lc
// (both word sizes, plain, -O and -conforming) and c4fc give C's 1 or 0,
// gcc's answers (c4lc-land.txt). c4cc, c4's own compiler, keeps c4's rule:
// the value of the operand that decided -- `a && b` is b where a is not 0,
// and 0 where it is; `a || b` is a where a is not 0, and else b
// (c4lc-land-c4cc.txt). As a condition, and through !!, all agree.
//
// Printed: each expression's value, then what it is in a condition, then
// !!'s. make test-c4lc-land.

int calls;
int f(int v) { calls = calls + 1; return v; }
int pass(int v) { return v; }
int g;

int main() {
    int a, b, z, n, i;
    char *s;
    a = 5; b = 7; z = 0; s = "str";
    printf("5 && 7: %d, 7 && 5: %d, 0 && 7: %d, 5 && 0: %d\n", a && b, b && a, z && b, a && z);
    printf("5 || 7: %d, 0 || 7: %d, 0 || 0: %d\n", a || b, z || b, z || z);
    printf("5 && 7 && 9: %d, 0 || 0 || 9: %d, 5 && 0 || 9: %d\n", a && b && 9, z || z || 9, a && z || 9);
    printf("constants: %d %d %d %d\n", 3 && 4, 3 || 4, 0 || 4, 3 && 0);
    g = a && b;
    printf("stored: %d; passed: %d; returned and added to: %d\n", g, pass(a && b), pass(z || b) + 1);
    n = 0;
    i = 0;
    while (i < 4) { n = n + (i && 3); ++i; }
    printf("counted: %d\n", n);
    printf("comparisons are 0 or 1: %d %d %d\n", (a == 5) && (b == 7), (a == 5) && (b > 9), (a < b) || z);
    // as a condition, and through !!, they are C's
    n = 0;
    if (a && b) n = n + 1;
    if (!(z && b)) n = n + 2;
    if (z || b) n = n + 4;
    n = n + (a && b ? 8 : 0);
    while (a && n < 100) n = n + 100;
    printf("conditions: %d\n", n);
    printf("!!: %d %d %d %d\n", !!(a && b), !!(z || b), !!(z && b), !(a && b));
    // the second operand's calls happen only where the first does not decide
    calls = 0;
    n = f(0) && f(1);
    n = f(1) || f(1);
    printf("calls: %d\n", calls);
    n = f(2) && f(3);
    printf("f(2) && f(3): %d, calls: %d\n", n, calls);
    // a pointer's: 1 in C, the pointer itself in c4
    printf("a pointer: %d\n", ((int)s && (int)s) == 1);
    return 0;
}
