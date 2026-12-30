/* c4lc_prio_main.c -- see c4lc_prio_a.c */
#include <stdio.h>
static const char *order[16];
static int n;
void note (const char *s) { if (n < 16) order[n++] = s; }
void early (void) __attribute__((constructor (102)));
void early (void) { note ("main102"); }
int main (void)
{
	int i;
	for (i = 0; i < n; i++)
		printf ("ctor %s\n", order[i]);
	printf ("main\n");
	return 0;
}
