// crypt.h -- a password's hash (libc crypt.c: musl 1.2.5's crypt). The salt
// picks the method: $1$ MD5, $2b$ bcrypt, $5$ SHA-256, $6$ SHA-512, else DES

#ifndef __C4IX_CRYPT_H
#define __C4IX_CRYPT_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "libc.h"

struct crypt_data {
    int initialized;
    char __buf[256];
};

char *crypt(const char *key, const char *salt);
char *crypt_r(const char *key, const char *salt, struct crypt_data *data);
void setkey(const char *key);
void encrypt(char *block, int edflag);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
