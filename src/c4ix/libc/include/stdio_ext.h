// stdio_ext.h -- a look into a FILE, glibc's names (and musl's three
// __fread* ones): what gnulib's closeout, fpending, freading, fpurge,
// fseterr, freadahead, freadptr and freadseek ask for (stdio.c). Only
// here, as glibc has them, so that a program that doesn't include this
// lists none of them
#ifndef __C4IX_STDIO_EXT_H
#define __C4IX_STDIO_EXT_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "libc.h"

enum { FSETLOCKING_QUERY = 0, FSETLOCKING_INTERNAL = 1, FSETLOCKING_BYCALLER = 2 };
#define FSETLOCKING_QUERY FSETLOCKING_QUERY
#define FSETLOCKING_INTERNAL FSETLOCKING_INTERNAL
#define FSETLOCKING_BYCALLER FSETLOCKING_BYCALLER

size_t __fpending(FILE *f);      // bytes written and not yet out
size_t __fbufsize(FILE *f);
int    __freadable(FILE *f);
int    __fwritable(FILE *f);
int    __freading(FILE *f);      // opened only to read, or read from last
int    __fwriting(FILE *f);      // opened only to write, or written to last
int    __flbf(FILE *f);          // line-buffered
void   __fpurge(FILE *f);        // what is buffered, either way, thrown away
int    fpurge(FILE *f);          // the BSDs' name for it (0)
void   __fseterr(FILE *f);       // ferror(F) from now on
void   _flushlbf();
int    __fsetlocking(FILE *f, int type);   // FSETLOCKING_INTERNAL, always
// musl's: bytes read ahead and not yet taken; where they are (0 if none,
// or a byte ungetc gave back comes first); taking INC of them
size_t __freadahead(FILE *f);
char  *__freadptr(FILE *f, size_t *sizep);
void   __freadptrinc(FILE *f, size_t inc);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif // __C4IX_STDIO_EXT_H
