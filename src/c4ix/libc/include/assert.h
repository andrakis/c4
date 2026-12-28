// assert.h: C4IX's libc keeps its whole interface in libc.h. assert is
// made again at each inclusion, by whether NDEBUG is defined then (C 7.2):
// a program may include it with NDEBUG and again without, and SQLite
// defines NDEBUG before including it after other headers have included
// libc.h (study-mariadb.md, gap L2).
#include "libc.h"
#undef assert
#ifdef NDEBUG
#define assert(e) ((void) 0)
#else
#define assert(e) ((e) ? 0 : __assert_fail(#e, "", 0))
#endif
