// sys/utsname.h -- the system's names (uname, posix.c): C4IX, the host's
// name (gethostname), and the machine, c4

#ifndef __C4IX_SYS_UTSNAME_H
#define __C4IX_SYS_UTSNAME_H 1
#include "../libc.h"

struct utsname {
    char sysname[65];
    char nodename[65];
    char release[65];
    char version[65];
    char machine[65];
    char domainname[65];
};
int uname(struct utsname *u);

#endif
