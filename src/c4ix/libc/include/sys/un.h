// sys/un.h -- a Unix-domain socket's address. C4IX's network has no such
// sockets (socket() gives EAFNOSUPPORT); the struct is for the programs
// that name it.

#ifndef __C4IX_SYS_UN_H
#define __C4IX_SYS_UN_H 1
#include "../libc.h"
#include <sys/socket.h>

struct sockaddr_un {
    unsigned short sun_family;
    char sun_path[108];
};

#endif
