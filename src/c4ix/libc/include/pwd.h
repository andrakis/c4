// pwd.h -- a user's entry, /etc/passwd's (users.c). Everyone runs as root:
// where the file does not name root, root is there anyway (uid 0), its home
// $HOME or /.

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

struct passwd *getpwnam(char *name);
struct passwd *getpwuid(uid_t uid);
int getpwnam_r(char *name, struct passwd *pw, char *buf, size_t n, struct passwd **res);
int getpwuid_r(uid_t uid, struct passwd *pw, char *buf, size_t n, struct passwd **res);
struct passwd *getpwent();
void setpwent();
void endpwent();

#endif
