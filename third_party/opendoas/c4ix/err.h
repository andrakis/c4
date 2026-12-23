/* third_party/opendoas/c4ix/err.h -- the BSD err(3) family for C4IX,
 * whose libc has no <err.h>.  Reached as <err.h> through this directory
 * on the include path; defined in c4ix/err.c (plan-users.md U5). */
#ifndef C4IX_ERR_H
#define C4IX_ERR_H

#include <stdarg.h>

void warn(const char *, ...);
void warnx(const char *, ...);
void warnc(int, const char *, ...);
void vwarn(const char *, va_list);
void vwarnx(const char *, va_list);
void vwarnc(int, const char *, va_list);

void err(int, const char *, ...);
void errx(int, const char *, ...);
void errc(int, int, const char *, ...);
void verr(int, const char *, va_list);
void verrx(int, const char *, va_list);
void verrc(int, int, const char *, va_list);

#endif /* C4IX_ERR_H */
