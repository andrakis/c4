// iconv.h -- one encoding's text into another's (iconv.c, a library of its
// own: link with `-l libiconv.c4l`, as elsewhere -liconv; its tables would
// otherwise be in every task's copy of libc's data)
#ifndef __C4IX_ICONV_H
#define __C4IX_ICONV_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "libc.h"

typedef void *iconv_t;

iconv_t iconv_open(const char *to, const char *from);
size_t iconv(iconv_t cd, char **in, size_t *inleft, char **out, size_t *outleft);
int iconv_close(iconv_t cd);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
