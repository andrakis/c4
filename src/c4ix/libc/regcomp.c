// libc: regcomp, regfree and regerror -- musl 1.2.5's (musl/regcomp.c,
// musl/regerror.c; TRE, MIT and BSD, musl/COPYRIGHT), as they are
#define __C4IX_UNSIGNED_SIZE_T 1    // size_t as musl has it (libc.h)
#define hidden
#include "musl/regcomp.c"
#include "musl/regerror.c"
