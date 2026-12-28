/* c4lc_weak_a.c -- with _b.c and _main.c (test-c4lc-weak): weak
   definitions (plan-c4cxx X6). This one's weak f and weak table give way
   to _b.c's, which are not weak; its weak g is the only g; its own calls
   and the code address in its data move to the one kept. */
int __attribute__((weak)) f (void) { return 1; }
int __attribute__((weak)) g (void) { return 10; }
int __attribute__((weak)) level = 100;
int (*a_table[]) (void) = { f, g };
int a_calls_f (void) { return f (); }
int a_level (void) { return level; }
/* an extern nothing defines, weak: 0 */
int nowhere (void) __attribute__((weak));
int a_has_nowhere (void) { return nowhere != 0; }
int (*a_nowhere) (void) = nowhere;
