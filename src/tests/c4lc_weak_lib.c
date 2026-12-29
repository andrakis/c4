/* c4lc_weak_lib.c -- see c4lc_weak_a.c: a --start-lib member that defines
   the weak extern nowhere, and nothing else anything wants: not linked
   for a weak extern, as ld does an archive's member, so nowhere stays 0 */
int nowhere (void) { return 9; }
