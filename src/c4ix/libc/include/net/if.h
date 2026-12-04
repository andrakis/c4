// net/if.h -- the network's interfaces by name (src/c4ix/libc/posix.c):
// lo is 1, and eth0, the card, 2

#ifndef __C4IX_NET_IF_H
#define __C4IX_NET_IF_H 1
#include "../libc.h"

#define IFNAMSIZ 16
#define IF_NAMESIZE 16
int if_nametoindex(char *name);
char *if_indextoname(int i, char *name);

#endif
