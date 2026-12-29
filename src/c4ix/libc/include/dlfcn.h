// dlfcn.h -- dlopen and dlsym of modules linked into the program (L9).
// C4IX loads no library at run time that a program asks for: a program
// built with its modules in it names them to libc, from a constructor,
// with __c4ix_dlregister, and dlopen then finds one by the file's base
// name less its extension ("/usr/lib/postgresql/plpgsql.so" is
// "plpgsql"), and dlsym a symbol in its list. Anything else: no handle,
// and dlerror says why. PostgreSQL's modules, folded into postgres
// (study-mariadb.md).
#ifndef __C4IX_DLFCN_H
#define __C4IX_DLFCN_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "libc.h"
#define RTLD_LAZY     1
#define RTLD_NOW      2
#define RTLD_GLOBAL   0x100
#define RTLD_LOCAL    0
#define RTLD_NOLOAD   4
#define RTLD_DEFAULT  ((void *) 0)
struct __c4ix_dlsym { char *name; void *addr; };
struct __c4ix_dlmod { char *name; struct __c4ix_dlsym *syms; };   // syms end with a 0 name
int   __c4ix_dlregister(struct __c4ix_dlmod *mods);                 // a list ending with a 0 name
void *dlopen(const char *path, int mode);
void *dlsym(void *handle, const char *name);
int   dlclose(void *handle);
char *dlerror(void);
#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
