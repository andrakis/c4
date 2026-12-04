// poll.h -- poll over C4IX's SYS_POLL, for any descriptor: pipes,
// sockets, the console, files (src/c4ix/libc/net.c). 64 at most at once.

#ifndef __C4IX_POLL_H
#define __C4IX_POLL_H 1
#include "libc.h"

typedef unsigned int nfds_t;
struct pollfd { int fd; short events; short revents; };
// Linux's numbers, which the kernel's are; POLLRDNORM and POLLWRNORM are
// POLLIN and POLLOUT, and POLLPRI never comes
enum { POLLIN = 1, POLLPRI = 2, POLLOUT = 4, POLLERR = 8, POLLHUP = 16, POLLNVAL = 32,
       POLLRDNORM = 64, POLLRDBAND = 128, POLLWRNORM = 256, POLLWRBAND = 512 };

int poll(struct pollfd *fds, nfds_t n, int ms);

#endif
