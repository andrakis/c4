// arpa/inet.h -- IPv4 addresses as text and back (src/c4ix/libc/net.c).
// AF_INET6 is not here: inet_pton and inet_ntop say EAFNOSUPPORT.

#ifndef __C4IX_ARPA_INET_H
#define __C4IX_ARPA_INET_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "../netinet/in.h"

int inet_aton(const char *s, struct in_addr *out);       // 1, or 0 not an address
in_addr_t inet_addr(const char *s);                       // INADDR_NONE not an address
char *inet_ntoa(struct in_addr a);                  // a buffer of its own, the next call's too
int inet_pton(int af, const char *s, void *out);          // 1, 0 not an address, -1 not AF_INET
char *inet_ntop(int af, const void *a, char *out, socklen_t n);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
