// netinet/tcp.h -- IPPROTO_TCP's options: kept and read back. C4IX's TCP
// has no Nagle to turn off (net.c), and its MSS is 1460.

#ifndef __C4IX_NETINET_TCP_H
#define __C4IX_NETINET_TCP_H 1
#include "in.h"

enum { TCP_NODELAY = 1, TCP_MAXSEG = 2 };

#endif
