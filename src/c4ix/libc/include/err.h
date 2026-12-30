// err.h -- BSD's messages on stderr (posix.c): the program's name
// (__progname, getprogname), ": ", the message, and for err, warn and
// their v forms ": " and errno's strerror; err, errx, verr and verrx then
// exit with CODE. A null FMT is no message. (bsd-games' 230 calls.)

#ifndef __C4IX_ERR_H
#define __C4IX_ERR_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "libc.h"
#include "stdarg.h"
void err(int code, const char *fmt, ...);
void errx(int code, const char *fmt, ...);
void warn(const char *fmt, ...);
void warnx(const char *fmt, ...);
void verr(int code, const char *fmt, va_list ap);
void verrx(int code, const char *fmt, va_list ap);
void vwarn(const char *fmt, va_list ap);
void vwarnx(const char *fmt, va_list ap);
#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
