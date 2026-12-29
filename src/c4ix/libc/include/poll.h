// poll.h -- poll over C4IX's SYS_POLL, for any descriptor: pipes,
// sockets, the console, files (src/c4ix/libc/net.c). 64 at most at once.

#ifndef __C4IX_POLL_H
#define __C4IX_POLL_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "libc.h"

typedef unsigned int nfds_t;
struct pollfd { int fd; short events; short revents; };
// Linux's numbers, which the kernel's are; POLLRDNORM and POLLWRNORM are
// POLLIN and POLLOUT, and POLLPRI never comes
#define POLLIN       1
#define POLLPRI      2
#define POLLOUT      4
#define POLLERR      8
#define POLLHUP      16
#define POLLNVAL     32
#define POLLRDNORM   64
#define POLLRDBAND   128
#define POLLWRNORM   256
#define POLLWRBAND   512

int poll(struct pollfd *fds, nfds_t n, int ms);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
