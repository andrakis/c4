// netinet/in.h -- IPv4 addresses for sockets (sys/socket.h). An address
// and a port in a struct are in network order, as BSD has them: htonl and
// htons put them there. in_addr_t is unsigned int: 32 bits of value at
// both word sizes, a word of memory at 64 (c4lc-design.md 14.1), so
// sockaddr_in is 16 bytes at 32 bits and 24 at 64.

#ifndef __C4IX_NETINET_IN_H
#define __C4IX_NETINET_IN_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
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
// (macros of themselves, for a program that asks #ifdef: Perl's Socket)
#define IPPROTO_IP IPPROTO_IP
#define IPPROTO_ICMP IPPROTO_ICMP
#define IPPROTO_TCP IPPROTO_TCP
#define IPPROTO_UDP IPPROTO_UDP
#define IPPROTO_IPV6 IPPROTO_IPV6
#define IPPROTO_RAW IPPROTO_RAW
// IPPROTO_IP's options: kept and read back, no effect
enum { IP_TOS = 1, IP_TTL = 2, IP_MULTICAST_IF = 32, IP_MULTICAST_TTL = 33 };
#define IP_TOS IP_TOS
#define IP_TTL IP_TTL
#define IP_MULTICAST_IF IP_MULTICAST_IF
#define IP_MULTICAST_TTL IP_MULTICAST_TTL
#define INADDR_ANY       ((in_addr_t)0x00000000)
#define INADDR_BROADCAST ((in_addr_t)0xffffffff)
#define INADDR_NONE      ((in_addr_t)0xffffffff)
#define INADDR_LOOPBACK  ((in_addr_t)0x7f000001)
#define IN_LOOPBACKNET   127
#define IPPORT_RESERVED  1024    // ports below are root's (and every login is root)
#define INET_ADDRSTRLEN  16
#define INET6_ADDRSTRLEN 46

// IPv6's names, for programs written for both families (PostgreSQL's
// libpq and hba.c, study-mariadb.md gap L6): C4IX's sockets are IPv4's, so
// socket(AF_INET6, ...) still fails and such a program goes on in IPv4
struct in6_addr { unsigned char s6_addr[16]; };
struct sockaddr_in6 {
    sa_family_t sin6_family;    // AF_INET6
    in_port_t sin6_port;        // network order
    unsigned int sin6_flowinfo;
    struct in6_addr sin6_addr;
    unsigned int sin6_scope_id;
};
extern struct in6_addr in6addr_any;        // ::
extern struct in6_addr in6addr_loopback;   // ::1
#define IN6ADDR_ANY_INIT { { 0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0 } }
#define IN6ADDR_LOOPBACK_INIT { { 0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,1 } }
enum { IPV6_V6ONLY = 26 };
#define IPV6_V6ONLY IPV6_V6ONLY
int __c4ix_in6is(const struct in6_addr *a, int what);
#define IN6_IS_ADDR_UNSPECIFIED(a) __c4ix_in6is((a), 0)
#define IN6_IS_ADDR_LOOPBACK(a)    __c4ix_in6is((a), 1)
#define IN6_IS_ADDR_V4MAPPED(a)    __c4ix_in6is((a), 2)
#define IN6_IS_ADDR_LINKLOCAL(a)   __c4ix_in6is((a), 3)
#define IN6_IS_ADDR_MULTICAST(a)   ((a)->s6_addr[0] == 0xff)

unsigned int htonl(unsigned int v);
unsigned int ntohl(unsigned int v);
unsigned short htons(unsigned int v);
unsigned short ntohs(unsigned int v);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
