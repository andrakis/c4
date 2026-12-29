// shadow.h -- /etc/shadow's entries: a user's password hash (libc users.c)

#ifndef __C4IX_SHADOW_H
#define __C4IX_SHADOW_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "libc.h"

struct spwd {
    char *sp_namp;
    char *sp_pwdp;
    long sp_lstchg;
    long sp_min;
    long sp_max;
    long sp_warn;
    long sp_inact;
    long sp_expire;
    unsigned long sp_flag;
};

struct spwd *getspnam(const char *name);
int getspnam_r(const char *name, struct spwd *sp, char *buf, size_t n, struct spwd **res);
struct spwd *getspent();
void setspent();
void endspent();
int putspent(const struct spwd *sp, FILE *f);
int lckpwdf();
int ulckpwdf();

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
