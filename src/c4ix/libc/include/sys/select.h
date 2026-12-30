// sys/select.h -- select over poll (src/c4ix/libc/net.c): descriptors 0
// to 63, a task's all. The except set is cleared: nothing here is
// out-of-band.

#ifndef __C4IX_SYS_SELECT_H
#define __C4IX_SYS_SELECT_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "time.h"

#define FD_SETSIZE 64
typedef struct { unsigned int fds_bits[2]; } fd_set;     // 32 descriptors a word, at both word sizes
#define FD_ZERO(s)     ((s)->fds_bits[0] = 0, (s)->fds_bits[1] = 0)
#define FD_SET(fd, s)  ((s)->fds_bits[(fd) >> 5] = (s)->fds_bits[(fd) >> 5] | (1U << ((fd) & 31)))
#define FD_CLR(fd, s)  ((s)->fds_bits[(fd) >> 5] = (s)->fds_bits[(fd) >> 5] & ~(1U << ((fd) & 31)))
#define FD_ISSET(fd, s) (((s)->fds_bits[(fd) >> 5] >> ((fd) & 31)) & 1)

int select(int n, fd_set *rd, fd_set *wr, fd_set *ex, struct timeval *tv);
// ... with MASK (signal.h's sigset_t) the signals blocked meanwhile; TS 0: no limit (posix.c)
struct __c4ix_sigset;
int pselect(int n, fd_set *rd, fd_set *wr, fd_set *ex, const struct timespec *ts, const struct __c4ix_sigset *mask);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
