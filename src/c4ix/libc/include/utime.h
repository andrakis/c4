// utime.h -- a file's times, set by name: C4IX keeps none a program may
// set (posix.c), so utime says whether the file is there and changes
// nothing, as utimes and utimensat do.

#ifndef __C4IX_UTIME_H
#define __C4IX_UTIME_H 1
#include "libc.h"

struct utimbuf {
    time_t actime;      // the access time
    time_t modtime;     // the modification time
};
int utime(char *path, struct utimbuf *times);     // TIMES 0: now

#endif
