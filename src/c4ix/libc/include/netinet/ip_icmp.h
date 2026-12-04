// netinet/ip_icmp.h -- an ICMP message (RFC 792): Linux's struct icmphdr
// and BSD's struct icmp, which ping builds and reads

#ifndef __C4IX_NETINET_IP_ICMP_H
#define __C4IX_NETINET_IP_ICMP_H 1
#include "../libc.h"
#include <netinet/in.h>
#include <netinet/ip.h>

enum { ICMP_ECHOREPLY = 0, ICMP_DEST_UNREACH = 3, ICMP_SOURCE_QUENCH = 4, ICMP_REDIRECT = 5,
       ICMP_ECHO = 8, ICMP_TIME_EXCEEDED = 11, ICMP_PARAMETERPROB = 12, ICMP_TIMESTAMP = 13,
       ICMP_TIMESTAMPREPLY = 14, ICMP_INFO_REQUEST = 15, ICMP_INFO_REPLY = 16, ICMP_ADDRESS = 17,
       ICMP_ADDRESSREPLY = 18 };
#define NR_ICMP_TYPES 18
// BSD's names
#define ICMP_UNREACH ICMP_DEST_UNREACH
#define ICMP_SOURCEQUENCH ICMP_SOURCE_QUENCH
#define ICMP_TIMXCEED ICMP_TIME_EXCEEDED
#define ICMP_PARAMPROB ICMP_PARAMETERPROB
#define ICMP_TSTAMP ICMP_TIMESTAMP
#define ICMP_TSTAMPREPLY ICMP_TIMESTAMPREPLY
#define ICMP_IREQ ICMP_INFO_REQUEST
#define ICMP_IREQREPLY ICMP_INFO_REPLY
#define ICMP_MASKREQ ICMP_ADDRESS
#define ICMP_MASKREPLY ICMP_ADDRESSREPLY
#define ICMP_MINLEN 8
#define ICMP_TSLEN (8 + 3 * 4)
#define ICMP_MASKLEN 12
#define ICMP_ADVLENMIN (8 + 20 + 8)

struct icmphdr {
    unsigned char type;
    unsigned char code;
    unsigned short checksum;
    union {
        struct { unsigned short id; unsigned short sequence; } echo;
        unsigned int gateway;
        struct { unsigned short __unused; unsigned short mtu; } frag;
    } un;
};

struct icmp {
    unsigned char icmp_type;
    unsigned char icmp_code;
    unsigned short icmp_cksum;
    union {
        unsigned char ih_pptr;
        struct in_addr ih_gwaddr;
        struct { unsigned short icd_id; unsigned short icd_seq; } ih_idseq;
        unsigned int ih_void;
    } icmp_hun;
    union {
        struct { unsigned int its_otime; unsigned int its_rtime; unsigned int its_ttime; } id_ts;
        struct { struct ip idi_ip; } id_ip;
        unsigned int id_mask;
        unsigned char id_data[1];
    } icmp_dun;
};
#define icmp_pptr icmp_hun.ih_pptr
#define icmp_gwaddr icmp_hun.ih_gwaddr
#define icmp_id icmp_hun.ih_idseq.icd_id
#define icmp_seq icmp_hun.ih_idseq.icd_seq
#define icmp_void icmp_hun.ih_void
#define icmp_otime icmp_dun.id_ts.its_otime
#define icmp_rtime icmp_dun.id_ts.its_rtime
#define icmp_ttime icmp_dun.id_ts.its_ttime
#define icmp_ip icmp_dun.id_ip.idi_ip
#define icmp_mask icmp_dun.id_mask
#define icmp_data icmp_dun.id_data

#endif
