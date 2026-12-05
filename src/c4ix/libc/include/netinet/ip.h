// netinet/ip.h -- an IPv4 header, as a raw ICMP socket's reads begin
// with one (net.c): Linux's struct iphdr and BSD's struct ip. The
// version and header length share a byte, low nibble first, as the
// bit-fields lay them out on this little-endian machine.

#ifndef __C4IX_NETINET_IP_H
#define __C4IX_NETINET_IP_H 1
#include "../libc.h"
#include <netinet/in.h>

struct iphdr {
    unsigned int ihl:4;
    unsigned int version:4;
    unsigned char tos;
    unsigned short tot_len;
    unsigned short id;
    unsigned short frag_off;
    unsigned char ttl;
    unsigned char protocol;
    unsigned short check;
    unsigned int saddr;
    unsigned int daddr;
};

struct ip {
    unsigned int ip_hl:4;
    unsigned int ip_v:4;
    unsigned char ip_tos;
    unsigned short ip_len;
    unsigned short ip_id;
    unsigned short ip_off;
    unsigned char ip_ttl;
    unsigned char ip_p;
    unsigned short ip_sum;
    struct in_addr ip_src;
    struct in_addr ip_dst;
};
#define IPVERSION 4
#define IP_MAXPACKET 65535
#define IP_RF 0x8000
#define IP_DF 0x4000
#define IP_MF 0x2000
#define IP_OFFMASK 0x1fff
#define IPTOS_LOWDELAY 0x10
#define IPTOS_THROUGHPUT 0x08
#define IPTOS_RELIABILITY 0x04
#define MAXTTL 255
#define IPDEFTTL 64

#endif
