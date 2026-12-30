// the other unit of c4lc_vwide_a.c
#ifndef __c4_word__
#include <stdio.h>
#include <stdarg.h>
#define TWO(LAST, N) va_list ap; int x, y; va_start(ap, LAST); x = va_arg(ap, int); y = N > 1 ? va_arg(ap, int) : 0; va_end(ap)
#elif defined(__c4_lp64__)
#define TWO(LAST, N) long *ap; int x, y; ap = *((long **)&LAST - 1); x = ap[1]; y = N > 1 ? ap[2] : 0
#else
#define TWO(LAST, N) int *ap, x, y; ap = *((int **)&LAST - 1); x = ap[1]; y = N > 1 ? ap[2] : 0
#endif
void v_double(double q, char *what, ...) { TWO(what, (what[0] == 't' ? 2 : 1)); printf("%s %d: %d %d\n", what, (int)(q * 100), x, y); }
void v_long(long long q, char *what, ...) { TWO(what, 2); printf("%s %d: %d %d\n", what, (int)(q >> 32), x, y); }
void v_both(char *what, double a, int b, long long c, ...) { TWO(c, 2); printf("%s %d %d %d: %d %d\n", what, (int)(a * 100), b, (int)(c >> 32), x, y); }
void v_plain(char *what, ...) { TWO(what, 2); printf("%s: %d %d\n", what, x, y); }
