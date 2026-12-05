// locale_impl.h -- what musl's regerror.c and fnmatch.c take from musl's
// own locale code. C4IX's libc has the C locale alone: a character a byte
// (MB_CUR_MAX, libc.h), and messages as they are written.
#ifndef __C4IX_MUSL_LOCALE_IMPL_H
#define __C4IX_MUSL_LOCALE_IMPL_H 1
#include "libc.h"
#define LCTRANS_CUR(msg) (msg)
#endif
