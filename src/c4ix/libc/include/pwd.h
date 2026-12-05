// pwd.h -- a user's entry. C4IX has no users (everyone is root, posix.c)
// and its libc no getpwnam yet: the struct is here for the programs that
// name it.

#ifndef __C4IX_PWD_H
#define __C4IX_PWD_H 1
#include "libc.h"

struct passwd {
    char *pw_name;
    char *pw_passwd;
    uid_t pw_uid;
    gid_t pw_gid;
    char *pw_gecos;
    char *pw_dir;
    char *pw_shell;
};

#endif
