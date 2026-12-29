/* c4lc_prio_b.c -- see c4lc_prio_a.c */
#include <stdio.h>
void note (const char *s);
void __attribute__((constructor (200))) b200 (void) { note ("b200"); }
void __attribute__((constructor)) bdefault (void) { note ("bdefault"); }
void __attribute__((destructor (101))) db101 (void) { printf ("dtor b 101\n"); }
void __attribute__((destructor)) dbdefault (void) { printf ("dtor b default\n"); }
