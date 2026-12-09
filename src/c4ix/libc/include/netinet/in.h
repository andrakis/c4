// netinet/in.h -- IPv4 addresses for sockets (sys/socket.h). An address
// and a port in a struct are in network order, as BSD has them: htonl and
// htons put them there. in_addr_t is unsigned int: 32 bits of value at
// both word sizes, a word of memory at 64 (c4lc-design.md 14.1), so
// sockaddr_in is 16 bytes at 32 bits and 24 at 64.

#ifndef __C4IX_NETINET_IN_H
#define __C4IX_NETINET_IN_H 1
#include "../sys/socket.h"

typedef unsigned short in_port_t;
typedef unsigned int in_addr_t;
struct in_addr { in_addr_t s_addr; };
struct sockaddr_in {
    sa_family_t sin_family;     // AF_INET
    in_port_t sin_port;         // network order
    struct in_addr sin_addr;    // network order
    char sin_zero[8];
};

enum { IPPROTO_IP = 0, IPPROTO_ICMP = 1, IPPROTO_TCP = 6, IPPROTO_UDP = 17,
       IPPROTO_IPV6 = 41, IPPROTO_RAW = 255 };
// IPPROTO_IP's options: kept and read back, no effect
enum { IP_TOS = 1, IP_TTL = 2, IP_MULTICAST_IF = 32, IP_MULTICAST_TTL = 33 };
#define INADDR_ANY       ((in_addr_t)0x00000000)
#define INADDR_BROADCAST ((in_addr_t)0xffffffff)
#define INADDR_NONE      ((in_addr_t)0xffffffff)
#define INADDR_LOOPBACK  ((in_addr_t)0x7f000001)
#define IN_LOOPBACKNET   127
#define IPPORT_RESERVED  1024    // ports below are root's (and every login is root)
#define INET_ADDRSTRLEN  16
#define INET6_ADDRSTRLEN 46

unsigned int htonl(unsigned int v);
unsigned int ntohl(unsigned int v);
unsigned short htons(unsigned int v);
unsigned short ntohs(unsigned int v);

#endif
