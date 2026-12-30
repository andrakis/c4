// stdlib.h: C4IX's libc keeps its whole interface in libc.h -- but for
// the floating-point part, which is math.h's (docs/c4-float.md says why);
// C puts these four here too
#include "libc.h"
#include "alloca.h"
double strtod(char *s, char **end);
float  strtof(char *s, char **end);
double atof(char *s);
long double strtold(char *s, char **end);   // long double is double to c4lc
// the load over 1, 5 and 15 minutes, from /proc/loadavg: how many it gave (at most 3), or -1
int getloadavg(double *loadavg, int nelem);
