// A variadic with a double or a long long before its "...", called in another
// unit through its prototype (c4lc_vwide_b.c defines them): the words of the
// fixed parameters are counted from the prototype's types, and the arguments
// after them gathered from the right place (glib's g_test_maximized_result,
// E6). gcc wrote the golden, c4lc-vwide.txt.
#ifndef __c4_word__
#include <stdio.h>
#elif defined(__c4_lp64__)
// -mlp64 (plan-lp64 L2b): the same, the bundle's words a long's, as the
// LP64 stdarg.h has them (plan-lp64 L4)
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
#else
// stdarg.h's, as include/stdarg.h has it
int va_stack[64];
int va_top, *va_from, *va_at, va_n;
int *__c4cc_make_va(int count) {
    va_n = count;
    va_at = &count + count;
    va_from = va_stack + va_top;
    va_stack[va_top++] = count;
    while (va_n--) { va_stack[va_top++] = *va_at; --va_at; }
    return va_from;
}
#endif
void v_double(double q, char *what, ...);
void v_long(long long q, char *what, ...);
void v_both(char *what, double a, int b, long long c, ...);
void v_plain(char *what, ...);
// A long long constant that initializes a double or a float is its value, an
// unsigned one's too, and the most negative int's (c4lc-design 14.24)
static double wd[7] = { (0xFFFFFFFFFFFFFFFFULL), 1 ? 0xFFFFFFFF80000000ULL : 0, (5LL << 33), -(5LL << 33), (0xFFFFFFFFULL), (-1LL), (-2147483647 - 1) };
static float wf = (0xFFFFFFFFFFFFFFFFULL);
static struct { double a; unsigned long long b; unsigned c; } wm = { (0xFFFFFFFFFFFFFFFFULL), (0xFFFFFFFFFFFFFFFEULL), (0xFFFFFFFFFFFFFFFEULL) };
static int widefp(void) {
    double ld[3] = { (0xFFFFFFFFFFFFFFFFULL), (5LL << 33), (-2147483647 - 1) };
    long long lv[2] = { (5LL << 33), (0xFFFFFFFFFFFFFFFFULL) };
    int li[2] = { (int) (5LL << 33), (7LL) };
    // (where an int is 64 bits c4lc still takes an unsigned constant that fills
    // the word for a signed one here, as it does 0xFFFFFFFF at 32)
    if (sizeof(int) == 4 && !(wd[0] == 18446744073709551616.0 && wd[1] == 18446744071562067968.0
            && wf == 18446744073709551616.0f && wm.a == 18446744073709551616.0 && ld[0] == 18446744073709551616.0)) return 0;
    return wd[2] == 42949672960.0 && wd[3] == -42949672960.0 && wd[4] == 4294967295.0 && wd[5] == -1.0
        && wd[6] == -2147483648.0 && wm.b + 2 == 0 && wm.c == 0xFFFFFFFEu
        && ld[1] == 42949672960.0 && ld[2] == -2147483648.0
        && lv[0] >> 33 == 5 && lv[1] == -1 && li[0] == (sizeof(int) == 4 ? 0 : (int) (5LL << 33)) && li[1] == 7;
}

int main(void) {
    double d = 2.5;
    v_double(d, "one", 7);
    v_double(0.5, "two", 8, 9);
    v_long(3LL << 32, "three", 10, 11);
    v_both("four", 1.25, 12, 5LL << 32, 13, 14);
    v_plain("five", 15, 16);
    printf("wide constants in doubles: %s\n", widefp() ? "right" : "WRONG");
    return 0;
}
