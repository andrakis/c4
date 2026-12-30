// utime.h -- a file's times, set by name (posix.c, the kernel's SYS_UTIME;
// docs/c4ix-files.md, F2).

#ifndef __C4IX_UTIME_H
#define __C4IX_UTIME_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "libc.h"

struct utimbuf {
    time_t actime;      // the access time
    time_t modtime;     // the modification time
};
int utime(const char *path, const struct utimbuf *times);     // TIMES 0: now

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
