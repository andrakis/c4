// fnmatch.h -- a name against a shell pattern: musl 1.2.5's
// (../musl/fnmatch.c; MIT, ../musl/COPYRIGHT), libc's unit fnmatch

#ifndef __C4IX_FNMATCH_H
#define __C4IX_FNMATCH_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "libc.h"

#define FNM_PATHNAME    0x1
#define FNM_NOESCAPE    0x2
#define FNM_PERIOD      0x4
#define FNM_LEADING_DIR 0x8
#define FNM_CASEFOLD    0x10
#define FNM_FILE_NAME   FNM_PATHNAME

#define FNM_NOMATCH 1
#define FNM_NOSYS   (-1)

int fnmatch(const char *pattern, const char *string, int flags);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
