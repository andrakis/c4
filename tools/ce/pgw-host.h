// pgw-host.h -- POSIX under the names C4IX gives pgwire.c (src/c4ix/ce/pgwire.c,
// built with -D PGW_HOST by tools/ce/test-pgwire.sh). Every function takes and
// gives long, so the driver may make int a long after this file (-D PGW_ILP64:
// int a word, as in 64-bit C4IX).
#ifndef PGW_HOST_H
#define PGW_HOST_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define SOCK_TCP 1
static long ustrlen(char *s) { return (long)strlen(s); }
static char *ustrcpy(char *d, char *s) { return strcpy(d, s); }
static char *ustrcat(char *d, char *s) { return strcat(d, s); }
static long ustrcmp(char *a, char *b) { return strcmp(a, b); }
static long uread(long fd, char *b, long n) { return (long)read((int)fd, b, (size_t)n); }
static long uclose(long fd) { return close((int)fd); }
static long usocket(long type) { (void)type; return socket(AF_INET, SOCK_STREAM, 0); }
static long uconnect(long fd, long ip, long port) {
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)port);
    a.sin_addr.s_addr = htonl((unsigned)ip);
    return connect((int)fd, (struct sockaddr *)&a, sizeof a) ? -1 : 0;
}
// a dotted address or localhost, as C4IX's uresolve gives it: host order, 0 for none
static long uresolve(char *s) {
    struct in_addr a;
    if (!strcmp(s, "localhost")) return 0x7f000001L;
    if (inet_aton(s, &a)) return (long)ntohl(a.s_addr);
    return 0;
}
// cedb's units built with int a word (tools/ce/cedb-host.sh, CE_ILP64=1): pgwire.c too
#if defined(CE_ILP64) && !defined(CE_HOST_H)
#define int long
#endif
#endif
