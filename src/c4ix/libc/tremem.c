// libc: TRE's allocator, which regcomp uses -- musl 1.2.5's
// (musl/tre-mem.c; MIT and BSD, musl/COPYRIGHT), as it is
#define __C4IX_UNSIGNED_SIZE_T 1    // size_t as musl has it (libc.h)
#define hidden
#include "musl/tre-mem.c"
