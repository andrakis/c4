// netdb.h -- names to addresses and back (src/c4ix/libc/net.c). A host
// is looked for as a dotted quad, then in /etc/hosts, then among the
// machines on the hypervisor's switch (vmN and the names it knows), then
// by DNS: A records, asked of /etc/resolv.conf's nameserver or else the
// switch router's (docs/c4pc-network.md N4). IPv4 only.

#ifndef __C4IX_NETDB_H
#define __C4IX_NETDB_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "netinet/in.h"

struct hostent {
    char *h_name;
    char **h_aliases;
    int h_addrtype;             // AF_INET
    int h_length;               // 4: each address's bytes, network order
    char **h_addr_list;
};
#define h_addr h_addr_list[0]
struct servent { char *s_name; char **s_aliases; int s_port; char *s_proto; };
struct protoent { char *p_name; char **p_aliases; int p_proto; };
struct addrinfo {
    int ai_flags;
    int ai_family;
    int ai_socktype;
    int ai_protocol;
    socklen_t ai_addrlen;
    struct sockaddr *ai_addr;
    char *ai_canonname;
    struct addrinfo *ai_next;
};

enum { AI_PASSIVE = 1, AI_CANONNAME = 2, AI_NUMERICHOST = 4, AI_V4MAPPED = 8,
       AI_ALL = 16, AI_ADDRCONFIG = 32, AI_NUMERICSERV = 1024 };
enum { EAI_BADFLAGS = -1, EAI_NONAME = -2, EAI_AGAIN = -3, EAI_FAIL = -4,
       EAI_FAMILY = -6, EAI_SOCKTYPE = -7, EAI_SERVICE = -8, EAI_MEMORY = -10,
       EAI_SYSTEM = -11, EAI_OVERFLOW = -12 };
enum { NI_NUMERICHOST = 1, NI_NUMERICSERV = 2, NI_NOFQDN = 4, NI_NAMEREQD = 8, NI_DGRAM = 16 };
enum { NI_MAXHOST = 1025, NI_MAXSERV = 32 };
// ... and visible to #ifdef, as macros of themselves: Dropbear's
// fake-rfc2553.h makes its own of those it cannot see, with other values
// (its NI_NUMERICSERV was NI_NOFQDN here)
#define AI_PASSIVE AI_PASSIVE
#define AI_CANONNAME AI_CANONNAME
#define AI_NUMERICHOST AI_NUMERICHOST
#define AI_V4MAPPED AI_V4MAPPED
#define AI_ALL AI_ALL
#define AI_ADDRCONFIG AI_ADDRCONFIG
#define AI_NUMERICSERV AI_NUMERICSERV
#define EAI_BADFLAGS EAI_BADFLAGS
#define EAI_NONAME EAI_NONAME
#define EAI_AGAIN EAI_AGAIN
#define EAI_FAIL EAI_FAIL
#define EAI_FAMILY EAI_FAMILY
#define EAI_SOCKTYPE EAI_SOCKTYPE
#define EAI_SERVICE EAI_SERVICE
#define EAI_MEMORY EAI_MEMORY
#define EAI_SYSTEM EAI_SYSTEM
#define EAI_OVERFLOW EAI_OVERFLOW
#define NI_NUMERICHOST NI_NUMERICHOST
#define NI_NUMERICSERV NI_NUMERICSERV
#define NI_NOFQDN NI_NOFQDN
#define NI_NAMEREQD NI_NAMEREQD
#define NI_DGRAM NI_DGRAM
#define NI_MAXHOST NI_MAXHOST
#define NI_MAXSERV NI_MAXSERV
// h_errno's
enum { HOST_NOT_FOUND = 1, TRY_AGAIN = 2, NO_RECOVERY = 3, NO_DATA = 4, NO_ADDRESS = 4 };

extern int h_errno;
int getaddrinfo(const char *host, const char *serv, const struct addrinfo *hints, struct addrinfo **res);
void freeaddrinfo(struct addrinfo *ai);
char *gai_strerror(int e);
int getnameinfo(struct sockaddr *sa, socklen_t salen, char *host, socklen_t hostlen,
                char *serv, socklen_t servlen, int flags);
struct hostent *gethostbyname(const char *name);          // its own buffers, the next call's too
struct hostent *gethostbyaddr(const void *addr, socklen_t len, int type);
char *hstrerror(int e);
void herror(const char *s);
struct servent *getservbyname(const char *name, const char *proto);
struct servent *getservbyport(int port, const char *proto);   // PORT in network order
struct protoent *getprotobyname(const char *name);
struct protoent *getprotobynumber(int proto);
int gethostname(char *name, size_t len);
int sethostname(const char *name, size_t len);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
