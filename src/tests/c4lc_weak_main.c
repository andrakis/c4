/* c4lc_weak_main.c -- see c4lc_weak_a.c: prints what each name is, which
   is the same in every link order */
#include <stdio.h>
int f (void);
int g (void);
int h (void) { return 40; }
extern int level;
extern int (*a_table[]) (void);
int a_calls_f (void);
int a_level (void);
int b_calls_h (void);
int a_has_nowhere (void);
extern int (*a_nowhere) (void);
/* c4lc_weak_c.c's: k is this one, not its weak one */
int k (void) { return 60; }
int c_k (void);
extern int depth;
int c_has_nothing (void);
int main (void)
{
	printf ("f %d g %d h %d\n", f (), g (), h ());
	printf ("a_calls_f %d a_table %d %d b_calls_h %d\n", a_calls_f (), a_table[0] (), a_table[1] (), b_calls_h ());
	printf ("level %d a_level %d\n", level, a_level ());
	printf ("nowhere %d %d\n", a_has_nowhere (), a_nowhere == 0);
	printf ("k %d c_k %d depth %d c_nothing %d\n", k (), c_k (), depth, c_has_nothing ());
	return 0;
}
