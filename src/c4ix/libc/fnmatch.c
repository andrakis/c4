// libc: fnmatch, glob and globfree -- musl 1.2.5's (musl/fnmatch.c,
// musl/glob.c; MIT, musl/COPYRIGHT), as they are
#define __C4IX_UNSIGNED_SIZE_T 1    // size_t as musl has it (libc.h)
#define hidden
#define __strchrnul strchrnul          // musl's own, libc's here
#include "musl/fnmatch.c"
#include "musl/glob.c"
