// libc: names to addresses and back -- netdb.h (docs/c4pc-network.md N5).
//
// A host is looked for as a dotted quad, then in /etc/hosts, then among
// the machines on the hypervisor's switch (NETCTL 2: their names and vmN),
// then by DNS -- an A record, past any CNAMEs, asked of /etc/resolv.conf's
// first nameserver or else the one the switch's router names (NETCTL 0),
// or of _res's first, when res_init has filled it (resolv.h) and a
// program has put its own there.
// The DNS query is c4ix_net.h's udnsq, which C4IX's own tools keep.
// Services are a short table of the well-known ones, then /etc/services.

#include "sys.h"
#include "libc.h"
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <resolv.h>
#include <sys/random.h>

enum { KS_SOCKET = 258, KS_BIND = 259, KS_SENDTO = 260, KS_RECVFROM = 261, KS_NETCTL = 262, KS_HOSTNAME = 277 };
enum { KK_UDP = 1, KNI_IP = 7, KNI_DNS = 22, KNI_WORDS = 24 };
#define LOOPBACK 2130706433
// an address in host order, 0 to 2^32 - 1 in a word (-1 at 32 bits): an
// unsigned made an int takes its sign from bit 31 (c4lc-design 14.27), so
// ntohl(x) is made an int first and then masked: (int)ntohl(x) & ALL32
#define ALL32 0xffffffffL

int h_errno;

// "a.b.c.d" as a host-order address; 0 not one
static int dotted(char *s) {
    struct in_addr a;
    if (!s || !inet_aton(s, &a)) return 0;
    return (int)ntohl(a.s_addr) & ALL32;
}
static char *ip_text(int a, char *out) {
    sprintf(out, "%d.%d.%d.%d", (a >> 24) & 255, (a >> 16) & 255, (a >> 8) & 255, a & 255);
    return out;
}

// ---- files: a line at a time, its words split on blanks ----

// the next line of F's words into W (N at most), '#' to the end left out: how many, -1 the end
static int words(FILE *f, char *line, int len, char **w, int n) {
    char *p;
    int k;
    if (!fgets(line, len, f)) return 0 - 1;
    if ((p = strchr(line, '#'))) *p = 0;
    k = 0;
    p = line;
    // blanks: space, tab (9), newline, CR (13) -- written as numbers, since
    // C4IX's builds compile '\t' and '\r' to 8 and 10 (c4lc without -conforming)
    while (k < n) {
        while (*p == ' ' || *p == 9 || *p == '\n' || *p == 13) ++p;
        if (!*p) break;
        w[k++] = p;
        while (*p && *p != ' ' && *p != 9 && *p != '\n' && *p != 13) ++p;
        if (*p) *p++ = 0;
    }
    return k;
}

// localhost, which /etc/hosts need not say: as hosts() below
static int localhost(char *name, int ip, char *out, int outlen) {
    if (name) return !strcasecmp(name, "localhost") ? LOOPBACK : 0;
    if (ip != LOOPBACK || outlen < 10) return 0;
    strcpy(out, "localhost");
    return 1;
}

// /etc/hosts, if there is one: NAME's address (0 none); or, when NAME is 0,
// IP's first name into OUT (OUTLEN bytes), and 1
static int hosts(char *name, int ip, char *out, int outlen) {
    FILE *f;
    char line[256];
    char *w[16];
    int n, i, a;
    if (!(f = fopen("/etc/hosts", "r"))) return localhost(name, ip, out, outlen);
    while ((n = words(f, line, 256, w, 16)) >= 0) {
        if (n < 2 || !(a = dotted(w[0]))) continue;
        if (name) {
            for (i = 1; i < n; i++) if (!strcasecmp(w[i], name)) { fclose(f); return a; }
        } else if (a == ip) {
            strncpy(out, w[1], outlen - 1);
            out[outlen - 1] = 0;
            fclose(f);
            return 1;
        }
    }
    fclose(f);
    return localhost(name, ip, out, outlen);
}

// the DNS server: resolv.conf's, or the router's; 0 none
static int dns_server_conf();
struct __res_state _res;

// _res as the configuration has it: one server, port 53
int res_init() {
    int a;
    a = dns_server_conf();
    memset((char *)&_res, 0, sizeof(struct __res_state));
    _res.retrans = 5;
    _res.retry = 2;
    _res.options = RES_INIT | RES_RECURSE | RES_DEFNAMES | RES_DNSRCH;
    // with none configured the first is still an address, 127.0.0.1
    // as glibc's, but nscount stays 0: lookups go on finding the
    // network's own (dns_server)
    _res.nscount = a ? 1 : 0;
    _res.nsaddr_list[0].sin_family = AF_INET;
    _res.nsaddr_list[0].sin_port = htons(53);
    _res.nsaddr_list[0].sin_addr.s_addr = htonl(a ? a : LOOPBACK);
    return 0;
}

static int dns_server() {
    if (_res.nscount > 0 && _res.nsaddr_list[0].sin_family == AF_INET)
        return (int)ntohl(_res.nsaddr_list[0].sin_addr.s_addr) & ALL32;
    return dns_server_conf();
}

static int dns_server_conf() {
    FILE *f;
    char line[256];
    char *w[4];
    int n, a; long v[KNI_WORDS];
    if ((f = fopen("/etc/resolv.conf", "r"))) {
        while ((n = words(f, line, 256, w, 4)) >= 0)
            if (n >= 2 && !strcmp(w[0], "nameserver") && (a = dotted(w[1]))) { fclose(f); return a; }
        fclose(f);
    }
    if (__c4ix_sys(KS_NETCTL, 0, (long)v, KNI_WORDS) < KNI_WORDS) return 0;
    return v[KNI_DNS] & ALL32;
}

// DNS's name at R[K] (N bytes) passed over: where what follows it is, -1 none
static int dns_skip(char *r, int n, int k) {
    int l;
    while (k < n) {
        l = r[k] & 255;
        if (l == 0) return k + 1;
        if ((l & 192) == 192) return k + 2;
        k = k + 1 + l;
    }
    return 0 - 1;
}

// NAME's first A record, asked of SERVER: the address; 0 none (*AGAIN set
// when nothing answered, so the name may be there yet)
static int dns_query(char *name, int server, int *again) {
    char q[300], r[512];
    char *p;
    int fd, k, lab, n, id, tries, until; long w[5]; int an, i, type, rdlen, a, answered;
    *again = 0;
    if (!server || !*name) return 0;
    // a number nobody can guess, as the port it is asked from (net.c): an answer
    // is taken by it, and a forged one must not be
    if (getrandom(&id, sizeof(int), 0) != sizeof(int)) id = __time() * 7919 + 17;
    id = id & 65535;
    q[0] = id >> 8; q[1] = id; q[2] = 1; q[3] = 0; q[4] = 0; q[5] = 1;     // recursion wanted; a question
    for (k = 6; k < 12; k++) q[k] = 0;
    p = name;
    while (*p) {
        lab = k; ++k; n = 0;
        while (*p && *p != '.') { if (k > 280) return 0; q[k] = *p; ++k; ++p; ++n; }
        if (n == 0 || n > 63) return 0;
        q[lab] = n;
        if (*p == '.') ++p;
    }
    q[k] = 0; q[k + 1] = 0; q[k + 2] = 1; q[k + 3] = 0; q[k + 4] = 1;     // type A, class IN
    k = k + 5;
    if ((fd = __c4ix_sys(KS_SOCKET, KK_UDP, 0, 0)) < 0) { *again = 1; return 0; }
    if (__c4ix_sys(KS_BIND, fd, 0, 0) < 0) { close(fd); *again = 1; return 0; }
    a = 0;
    answered = 0;
    for (tries = 0; tries < 2 && !a && !answered; tries++) {
        w[0] = (long)q; w[1] = k; w[2] = server; w[3] = 53;
        if (__c4ix_sys(KS_SENDTO, fd, (long)w, 0) < 0) break;
        until = __time() + 1500;
        while (1) {
            w[0] = (long)r; w[1] = 512; w[2] = 0; w[3] = 0; w[4] = until;
            n = __c4ix_sys(KS_RECVFROM, fd, (long)w, 0);
            if (n < 0) break;
            if (n > 512) n = 512;
            if (n < 12 || (w[2] & ALL32) != server || w[3] != 53 || (((r[0] & 255) << 8) | (r[1] & 255)) != id || !(r[2] & 128)) continue;
            answered = 1;
            if (r[3] & 15) break;                       // no such name, or the server failed
            if ((i = dns_skip(r, n, 12)) < 0) break;
            i = i + 4;
            an = ((r[6] & 255) << 8) | (r[7] & 255);
            while (an > 0 && i < n) {
                if ((i = dns_skip(r, n, i)) < 0 || i + 10 > n) break;
                type = ((r[i] & 255) << 8) | (r[i + 1] & 255);
                rdlen = ((r[i + 8] & 255) << 8) | (r[i + 9] & 255);
                if (type == 1 && rdlen == 4 && i + 14 <= n) {
                    a = ((r[i + 10] & 255) << 24) | ((r[i + 11] & 255) << 16) | ((r[i + 12] & 255) << 8) | (r[i + 13] & 255);
                    break;
                }
                i = i + 10 + rdlen;
                --an;
            }
            break;
        }
    }
    close(fd);
    if (!answered) *again = 1;
    return a & ALL32;
}

// HOST's address, host order: 0 none, with h_errno saying why
static int resolve(char *host) {
    int a, again;
    h_errno = 0;
    if ((a = dotted(host))) return a;
    if ((a = hosts(host, 0, 0, 0))) return a;
    if ((a = __c4ix_sys(KS_NETCTL, 2, (long)host, 0) & ALL32)) return a;
    if ((a = dns_query(host, dns_server(), &again))) return a;
    h_errno = again ? TRY_AGAIN : HOST_NOT_FOUND;
    return 0;
}

// ---- services and protocols ----

static char *svc_name[] = { "echo", "discard", "daytime", "ftp-data", "ftp", "ssh", "telnet", "smtp",
    "time", "domain", "tftp", "finger", "http", "www", "pop3", "ntp", "imap", "snmp", "https", "syslog", 0 };
static int svc_port[] = { 7, 9, 13, 20, 21, 22, 23, 25, 37, 53, 69, 79, 80, 80, 110, 123, 143, 161, 443, 514, 0 };
// 1 TCP only, 2 UDP only, 3 both
static int svc_on[] = { 3, 3, 3, 1, 1, 1, 1, 1, 3, 3, 2, 1, 1, 1, 1, 2, 1, 2, 1, 2, 0 };

static int proto_bit(char *proto) {
    if (!proto) return 3;
    if (!strcmp(proto, "tcp")) return 1;
    if (!strcmp(proto, "udp")) return 2;
    return 0;
}

// NAME's port for PROTO ("tcp", "udp", 0 either), or the name for PORT
// (NAME 0) into OUT; 0 none. *GOT, if not 0, the protocol it was found under
static int service(char *name, int port, char *proto, char *out, int outlen, int *got) {
    FILE *f;
    char line[256];
    char *w[16], *sl;
    int i, n, p, bit, want;
    want = proto_bit(proto);
    for (i = 0; svc_name[i]; i++) {
        if (!(svc_on[i] & want)) continue;
        if (name ? !strcmp(svc_name[i], name) : svc_port[i] == port) {
            if (got) *got = (svc_on[i] & want & 1) ? 1 : 2;
            if (!name) { strncpy(out, svc_name[i], outlen - 1); out[outlen - 1] = 0; }
            return name ? svc_port[i] : 1;
        }
    }
    if (!(f = fopen("/etc/services", "r"))) return 0;
    while ((n = words(f, line, 256, w, 16)) >= 0) {
        if (n < 2 || !(sl = strchr(w[1], '/'))) continue;
        *sl = 0;
        p = atoi(w[1]);
        bit = proto_bit(sl + 1);
        if (!(bit & want) || p <= 0) continue;
        if (name) {
            for (i = 0; i < n; i++) if (i != 1 && !strcmp(w[i], name)) { fclose(f); if (got) *got = bit; return p; }
        } else if (p == port) {
            strncpy(out, w[0], outlen - 1);
            out[outlen - 1] = 0;
            fclose(f);
            if (got) *got = bit;
            return 1;
        }
    }
    fclose(f);
    return 0;
}

// ---- getaddrinfo ----

static int all_digits(char *s) {
    if (!*s) return 0;
    while (*s) { if (*s < '0' || *s > '9') return 0; ++s; }
    return 1;
}

static struct addrinfo *ai_new(int ip, int port, int type, int proto, int flags) {
    struct addrinfo *ai;
    struct sockaddr_in *in;
    ai = (struct addrinfo *)malloc(sizeof(struct addrinfo) + sizeof(struct sockaddr_in));
    if (!ai) return 0;
    memset((char *)ai, 0, sizeof(struct addrinfo) + sizeof(struct sockaddr_in));
    in = (struct sockaddr_in *)((char *)ai + sizeof(struct addrinfo));
    in->sin_family = AF_INET;
    in->sin_port = htons(port);
    in->sin_addr.s_addr = htonl(ip);
    ai->ai_flags = flags;
    ai->ai_family = AF_INET;
    ai->ai_socktype = type;
    ai->ai_protocol = proto;
    ai->ai_addrlen = sizeof(struct sockaddr_in);
    ai->ai_addr = (struct sockaddr *)in;
    return ai;
}

void freeaddrinfo(struct addrinfo *ai) {
    struct addrinfo *next;
    while (ai) {
        next = ai->ai_next;
        if (ai->ai_canonname) free(ai->ai_canonname);
        free((char *)ai);
        ai = next;
    }
}

int getaddrinfo(char *host, char *serv, struct addrinfo *hints, struct addrinfo **res) {
    int flags, family, type, proto, ip, port, tcp_port, udp_port, got;
    struct addrinfo *first, *last, *ai;
    flags = hints ? hints->ai_flags : 0;
    family = hints ? hints->ai_family : AF_UNSPEC;
    type = hints ? hints->ai_socktype : 0;
    proto = hints ? hints->ai_protocol : 0;
    *res = 0;
    if (flags & ~(AI_PASSIVE | AI_CANONNAME | AI_NUMERICHOST | AI_V4MAPPED | AI_ALL | AI_ADDRCONFIG | AI_NUMERICSERV))
        return EAI_BADFLAGS;
    if (family != AF_UNSPEC && family != AF_INET) return EAI_FAMILY;
    if (type != 0 && type != SOCK_STREAM && type != SOCK_DGRAM && type != SOCK_RAW) return EAI_SOCKTYPE;
    if (!host && !serv) return EAI_NONAME;
    if ((flags & AI_CANONNAME) && !host) return EAI_BADFLAGS;
    // the port: for TCP and for UDP, -1 where the service has none
    tcp_port = 0; udp_port = 0;
    if (serv && *serv) {
        if (all_digits(serv)) {
            tcp_port = atoi(serv);
            if (tcp_port > 65535) return EAI_SERVICE;
            udp_port = tcp_port;
        } else {
            if (flags & AI_NUMERICSERV) return EAI_NONAME;
            if (type == SOCK_RAW) return EAI_SERVICE;
            tcp_port = type == SOCK_DGRAM ? 0 - 1 : service(serv, 0, "tcp", 0, 0, &got);
            udp_port = type == SOCK_STREAM ? 0 - 1 : service(serv, 0, "udp", 0, 0, &got);
            if (!tcp_port) tcp_port = 0 - 1;
            if (!udp_port) udp_port = 0 - 1;
            if (tcp_port < 0 && udp_port < 0) return EAI_SERVICE;
        }
    }
    // the host
    if (!host) ip = (flags & AI_PASSIVE) ? 0 : LOOPBACK;
    else if (!(ip = dotted(host))) {
        if (flags & AI_NUMERICHOST) return EAI_NONAME;
        if (!(ip = resolve(host))) return h_errno == TRY_AGAIN ? EAI_AGAIN : EAI_NONAME;
    }
    first = 0; last = 0;
    for (got = 0; got < 3; got++) {
        if (got == 0) { if ((type && type != SOCK_STREAM) || (proto && proto != IPPROTO_TCP) || tcp_port < 0) continue; port = tcp_port; }
        if (got == 1) { if ((type && type != SOCK_DGRAM) || (proto && proto != IPPROTO_UDP) || udp_port < 0) continue; port = udp_port; }
        if (got == 2) { if (type != SOCK_RAW) continue; port = 0; }
        ai = ai_new(ip, port, got == 0 ? SOCK_STREAM : got == 1 ? SOCK_DGRAM : SOCK_RAW,
                    got == 0 ? IPPROTO_TCP : got == 1 ? IPPROTO_UDP : proto, flags);
        if (!ai) { freeaddrinfo(first); return EAI_MEMORY; }
        if (!first) first = ai; else last->ai_next = ai;
        last = ai;
    }
    if (!first) return EAI_SERVICE;
    if ((flags & AI_CANONNAME) && !(first->ai_canonname = strdup(host))) { freeaddrinfo(first); return EAI_MEMORY; }
    *res = first;
    return 0;
}

char *gai_strerror(int e) {
    if (e == 0) return "Success";
    if (e == EAI_BADFLAGS) return "Bad value for ai_flags";
    if (e == EAI_NONAME) return "Name or service not known";
    if (e == EAI_AGAIN) return "Temporary failure in name resolution";
    if (e == EAI_FAIL) return "Non-recoverable failure in name resolution";
    if (e == EAI_FAMILY) return "ai_family not supported";
    if (e == EAI_SOCKTYPE) return "ai_socktype not supported";
    if (e == EAI_SERVICE) return "Servname not supported for ai_socktype";
    if (e == EAI_MEMORY) return "Memory allocation failure";
    if (e == EAI_SYSTEM) return "System error";
    if (e == EAI_OVERFLOW) return "Argument buffer overflow";
    return "Unknown error";
}

int getnameinfo(struct sockaddr *sa, socklen_t salen, char *host, socklen_t hostlen,
                char *serv, socklen_t servlen, int flags) {
    struct sockaddr_in *in;
    char name[256];
    int ip, port;
    if (!sa || salen < (int)sizeof(struct sockaddr_in)) return EAI_FAMILY;
    in = (struct sockaddr_in *)sa;
    if (in->sin_family != AF_INET) return EAI_FAMILY;
    ip = (int)ntohl(in->sin_addr.s_addr) & ALL32;
    port = ntohs(in->sin_port);
    if (host && hostlen > 0) {
        name[0] = 0;
        if (!(flags & NI_NUMERICHOST)) hosts(0, ip, name, 256);
        if (!name[0]) {
            if (flags & NI_NAMEREQD) return EAI_NONAME;
            ip_text(ip, name);
        }
        if (strlen(name) + 1 > hostlen) return EAI_OVERFLOW;
        strcpy(host, name);
    }
    if (serv && servlen > 0) {
        name[0] = 0;
        if (!(flags & NI_NUMERICSERV)) service(0, port, (flags & NI_DGRAM) ? "udp" : "tcp", name, 256, 0);
        if (!name[0]) sprintf(name, "%d", port);
        if (strlen(name) + 1 > servlen) return EAI_OVERFLOW;
        strcpy(serv, name);
    }
    return 0;
}

// ---- the old calls: their own buffers, the next call's too ----

static struct hostent h_ent;
static char h_name[256];
static char *h_none[1];
static char *h_addrs[2];
static unsigned int h_addr4;

static struct hostent *host_ent(int ip, char *name) {
    strncpy(h_name, name, 255);
    h_name[255] = 0;
    h_addr4 = htonl(ip);
    h_none[0] = 0;
    h_addrs[0] = (char *)&h_addr4;
    h_addrs[1] = 0;
    h_ent.h_name = h_name;
    h_ent.h_aliases = h_none;
    h_ent.h_addrtype = AF_INET;
    h_ent.h_length = 4;
    h_ent.h_addr_list = h_addrs;
    return &h_ent;
}

struct hostent *gethostbyname(char *name) {
    int ip;
    if (!name || !(ip = resolve(name))) return 0;
    return host_ent(ip, name);
}

struct hostent *gethostbyaddr(void *addr, socklen_t len, int type) {
    char name[256];
    int ip;
    if (type != AF_INET || len < 4) { h_errno = NO_RECOVERY; return 0; }
    ip = (int)ntohl(*(unsigned int *)addr) & ALL32;
    name[0] = 0;
    if (!hosts(0, ip, name, 256)) { h_errno = HOST_NOT_FOUND; return 0; }
    return host_ent(ip, name);
}

char *hstrerror(int e) {
    if (e == HOST_NOT_FOUND) return "Unknown host";
    if (e == TRY_AGAIN) return "Host name lookup failure";
    if (e == NO_RECOVERY) return "Unknown server error";
    if (e == NO_DATA) return "No address associated with name";
    return "Resolver internal error";
}
void herror(char *s) {
    if (s && *s) fprintf(stderr, "%s: %s\n", s, hstrerror(h_errno));
    else fprintf(stderr, "%s\n", hstrerror(h_errno));
}

static struct servent s_ent;
static char s_name[64];
static char s_proto[4];
static char *s_none[1];

static struct servent *serv_ent(char *name, int port, int bit) {
    strncpy(s_name, name, 63);
    s_name[63] = 0;
    strcpy(s_proto, bit == 2 ? "udp" : "tcp");
    s_none[0] = 0;
    s_ent.s_name = s_name;
    s_ent.s_aliases = s_none;
    s_ent.s_port = htons(port);
    s_ent.s_proto = s_proto;
    return &s_ent;
}

struct servent *getservbyname(char *name, char *proto) {
    int port, bit;
    if (!name || !proto_bit(proto)) return 0;
    if (!(port = service(name, 0, proto, 0, 0, &bit))) return 0;
    return serv_ent(name, port, proto ? proto_bit(proto) : bit);
}

struct servent *getservbyport(int port, char *proto) {
    char name[64];
    int bit;
    port = ntohs(port);
    if (!proto_bit(proto) || !service(0, port, proto, name, 64, &bit)) return 0;
    return serv_ent(name, port, proto ? proto_bit(proto) : bit);
}

static struct protoent p_ent;
static char *p_none[1];
static char *p_names[] = { "ip", "icmp", "tcp", "udp", 0 };
static int p_nums[] = { 0, 1, 6, 17 };

static struct protoent *proto_ent(int i) {
    p_none[0] = 0;
    p_ent.p_name = p_names[i];
    p_ent.p_aliases = p_none;
    p_ent.p_proto = p_nums[i];
    return &p_ent;
}
struct protoent *getprotobyname(char *name) {
    int i;
    for (i = 0; p_names[i]; i++) if (!strcmp(p_names[i], name)) return proto_ent(i);
    return 0;
}
struct protoent *getprotobynumber(int proto) {
    int i;
    for (i = 0; p_names[i]; i++) if (p_nums[i] == proto) return proto_ent(i);
    return 0;
}

// The kernel's name (SYS_HOSTNAME): /etc/hostname's, else the hypervisor's
// for this machine, else c4ix, until sethostname gives another
int gethostname(char *name, size_t len) {
    char buf[68];
    if (__c4ix_sys(KS_HOSTNAME, 0, (long)buf, 68) < 0) strcpy(buf, "c4ix");
    if (strlen(buf) + 1 > len) { errno = ENAMETOOLONG; return 0 - 1; }
    strcpy(name, buf);
    return 0;
}

// 1 to 64 printed characters, no blank; EINVAL for any other. Root's (EPERM)
int sethostname(char *name, size_t len) {
    if (len < 1 || len > 64 || __c4ix_sys(KS_HOSTNAME, 1, (long)name, (int)len) < 0) { errno = geteuid() ? EPERM : EINVAL; return 0 - 1; }
    return 0;
}
