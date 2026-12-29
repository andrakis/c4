/* c4lc_prio_a.c -- with _b.c and _main.c (test-c4lc-prio): constructors
   and destructors with priorities (plan-c4cxx X6), across units. As gcc:
   constructors lowest priority first, destructors highest first; one
   without a priority is 65535. Constructors note their order (main
   prints it: a static link runs libc's own constructors among the
   program's), destructors print. */
#include <stdio.h>
void note (const char *s);
void __attribute__((constructor (300))) a300 (void) { note ("a300"); }
void __attribute__((constructor (101))) a101 (void) { note ("a101"); }
void __attribute__((destructor (300))) da300 (void) { printf ("dtor a 300\n"); }
void late (void) __attribute__((destructor (150)));
void late (void) { printf ("dtor a 150\n"); }
