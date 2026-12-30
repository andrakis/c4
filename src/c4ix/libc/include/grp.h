// grp.h -- a group's entry, /etc/group's (users.c); the group root (gid 0)
// is there where the file does not name it

#ifndef __C4IX_GRP_H
#define __C4IX_GRP_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "libc.h"

struct group {
    char *gr_name;
    char *gr_passwd;
    gid_t gr_gid;
    char **gr_mem;
};

struct group *getgrnam(const char *name);
struct group *getgrgid(gid_t gid);
struct group *getgrent();
void setgrent();
void endgrent();
int getgrouplist(const char *user, gid_t group, gid_t *groups, int *ngroups);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
