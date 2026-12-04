// grp.h -- a group's entry; as pwd.h, the struct alone

#ifndef __C4IX_GRP_H
#define __C4IX_GRP_H 1
#include "libc.h"

struct group {
    char *gr_name;
    char *gr_passwd;
    gid_t gr_gid;
    char **gr_mem;
};

#endif
