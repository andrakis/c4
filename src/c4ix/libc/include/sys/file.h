// sys/file.h -- BSD's whole-file locks. C4IX's programs that lock files
// run one at a time, as with fcntl's record locks (libc.h), so flock
// takes any lock on an open descriptor at once, and gives it up.

#ifndef __C4IX_SYS_FILE_H
#define __C4IX_SYS_FILE_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "../libc.h"
#include "../fcntl.h"

#define LOCK_SH 1       // shared
#define LOCK_EX 2       // exclusive
#define LOCK_NB 4       // or'd in: don't wait (never needed)
#define LOCK_UN 8       // give it up

int flock(int fd, int op);     // 0; EBADF for no such descriptor, EINVAL for no such OP

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
