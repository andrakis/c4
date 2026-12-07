// netdb.h -- names to addresses and back (src/c4ix/libc/net.c). A host
// is looked for as a dotted quad, then in /etc/hosts, then among the
// machines on the hypervisor's switch (vmN and the names it knows), then
// by DNS: A records, asked of /etc/resolv.conf's nameserver or else the
// switch router's (docs/c4pc-network.md N4). IPv4 only.

#ifndef __C4IX_NETDB_H
#define __C4IX_NETDB_H 1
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
// h_errno's
enum { HOST_NOT_FOUND = 1, TRY_AGAIN = 2, NO_RECOVERY = 3, NO_DATA = 4, NO_ADDRESS = 4 };

extern int h_errno;
int getaddrinfo(char *host, char *serv, struct addrinfo *hints, struct addrinfo **res);
void freeaddrinfo(struct addrinfo *ai);
char *gai_strerror(int e);
int getnameinfo(struct sockaddr *sa, socklen_t salen, char *host, socklen_t hostlen,
                char *serv, socklen_t servlen, int flags);
struct hostent *gethostbyname(char *name);          // its own buffers, the next call's too
struct hostent *gethostbyaddr(void *addr, socklen_t len, int type);
char *hstrerror(int e);
void herror(char *s);
struct servent *getservbyname(char *name, char *proto);
struct servent *getservbyport(int port, char *proto);   // PORT in network order
struct protoent *getprotobyname(char *name);
struct protoent *getprotobynumber(int proto);
int gethostname(char *name, size_t len);
int sethostname(char *name, size_t len);

#endif
