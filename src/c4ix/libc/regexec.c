// libc: regexec -- musl 1.2.5's (musl/regexec.c; TRE, MIT and BSD,
// musl/COPYRIGHT), with REG_STARTEND (musl/patches/0004-regexec-startend.patch)
#define __C4IX_UNSIGNED_SIZE_T 1    // size_t as musl has it (libc.h)
#define hidden
#include "musl/regexec.c"
