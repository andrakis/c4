// stdlib.h: C4IX's libc keeps its whole interface in libc.h -- but for
// the floating-point part, which is math.h's (docs/c4-float.md says why);
// C puts these four here too
#include "libc.h"
#include "alloca.h"
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
double strtod(const char *s, char **end);
float  strtof(const char *s, char **end);
double atof(const char *s);
long double strtold(const char *s, char **end);   // long double is double to c4lc
// the load over 1, 5 and 15 minutes, from /proc/loadavg: how many it gave (at most 3), or -1
int getloadavg(double *loadavg, int nelem);
#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
