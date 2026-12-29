/* c4lc_weak_c.c -- see c4lc_weak_a.c: __attribute__ ahead of the type, as
   opendoas's explicit_bzero.c writes `__attribute__((weak)) void
   __explicit_bzero_hook(...)`: weak there too. Its k gives way to
   _main.c's; its hook and depth are the only ones; c_nothing is a weak
   extern nothing defines (0). (__UNUSED written out: test-c4lc's parse
   sweep has no preprocessor.) */
__attribute__((weak)) int k (void) { return 50; }
__attribute__((weak)) void
hook (__attribute__ ((unused)) void *buf, __attribute__ ((unused)) int len)
{
}
__attribute__((weak)) int depth = 7;
__attribute__((weak)) extern int c_nothing (void);
int c_k (void) { hook (0, 0); return k (); }
int c_has_nothing (void) { return c_nothing != 0; }
