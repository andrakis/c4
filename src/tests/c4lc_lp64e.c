// c4lc_lp64e.c -- -mlp64's NULL initializers (plan-lp64 L8c): a global
// given libc's LP64 NULL, ((void *)0), is a zero in the data, as `= 0` is,
// not a start-up initializer (c4lc-design 14.51). As one, __c4lc_init stored
// it after the constructors before it had run, and undid what they set:
// glib's quark table, made by glib_init's constructor, was NULL again, and
// every LP64 glib program stopped at its first g_quark. A constructor here
// sets the globals; main must see what it set. Then the forms that are still
// start-up initializers (a cast to another type, a float) keep their values.
// One golden (each line a truth): gcc -m64's and -m32's, the Lisp and lc64
// with and without -mlp64, lc32 at 32 bits.
#ifndef __c4_word__
#include <stdio.h>
#endif
#define LNULL ((void *)0)

static int x, y;
static int *p = LNULL;
static int *q = (void *)0;
int *r = ((void *)0), *s = LNULL;
static char *t = (char *)0;
static double d = 1.0 / 4;
static long n = 3;

static void __attribute__((constructor)) early(void)
{
	p = &x;
	q = &y;
	r = &x;
	s = &y;
}

int main(void)
{
	printf("p set by the constructor: %d\n", p == &x);
	printf("q set by the constructor: %d\n", q == &y);
	printf("r and s set by the constructor: %d %d\n", r == &x, s == &y);
	printf("t null: %d\n", t == LNULL);
	printf("d a quarter: %d, n %ld\n", d == 0.25, n);
	return 0;
}
