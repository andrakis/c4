// A variadic with a double or a long long before its "...", called in another
// unit through its prototype (c4lc_vwide_b.c defines them): the words of the
// fixed parameters are counted from the prototype's types, and the arguments
// after them gathered from the right place (glib's g_test_maximized_result,
// E6). gcc wrote the golden, c4lc-vwide.txt.
#ifndef __c4_word__
#include <stdio.h>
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
int main(void) {
    double d = 2.5;
    v_double(d, "one", 7);
    v_double(0.5, "two", 8, 9);
    v_long(3LL << 32, "three", 10, 11);
    v_both("four", 1.25, 12, 5LL << 32, 13, 14);
    v_plain("five", 15, 16);
    return 0;
}
