// sys/uio.h -- readv and writev (posix.c): each buffer read or written
// in turn, as read and write would, stopping at the first short one

#ifndef __C4IX_SYS_UIO_H
#define __C4IX_SYS_UIO_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "../libc.h"

#ifndef __C4IX_IOVEC
#define __C4IX_IOVEC 1
struct iovec { void *iov_base; size_t iov_len; };
#endif

// the bytes moved, or -1 (errno read's or write's) when the first moved none
ssize_t readv(int fd, const struct iovec *iov, int n);
ssize_t writev(int fd, const struct iovec *iov, int n);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
