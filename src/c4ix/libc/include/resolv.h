// resolv.h -- the resolver's state (src/c4ix/libc/netdb.c): which DNS
// server getaddrinfo and the rest ask. res_init fills it from
// /etc/resolv.conf's first nameserver, or else the router's (NETCTL 0);
// a program may then put its own in nsaddr_list[0] (Busybox's nslookup
// HOST SERVER).

#ifndef __C4IX_RESOLV_H
#define __C4IX_RESOLV_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "libc.h"
#include <netinet/in.h>

#define MAXNS 3
#define MAXDNSRCH 6
struct __res_state {
    int retrans;
    int retry;
    unsigned int options;
    int nscount;
    struct sockaddr_in nsaddr_list[MAXNS];
    unsigned short id;
    char *dnsrch[MAXDNSRCH + 1];
    char defdname[256];
};
typedef struct __res_state *res_state;
extern struct __res_state _res;
#define RES_INIT 1
#define RES_DEBUG 2
#define RES_USEVC 8
#define RES_RECURSE 64
#define RES_DEFNAMES 128
#define RES_DNSRCH 512
int res_init();

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
