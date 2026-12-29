/* c4lc_weak_b.c -- see c4lc_weak_a.c: f and level that are not weak, and
   a weak h that _main.c's h replaces */
int f (void) { return 2; }
int level = 200;
int __attribute__((weak)) h (void) { return 30; }
int b_calls_h (void) { return h (); }
