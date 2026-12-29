// sys/utsname.h -- the system's names (uname, posix.c): C4IX, the host's
// name (gethostname), the kernel's version (/proc/version), and the
// machine, the C4 VM's word size: c4m32 or c4m64

#ifndef __C4IX_SYS_UTSNAME_H
#define __C4IX_SYS_UTSNAME_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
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

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
