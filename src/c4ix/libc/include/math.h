//
// math.h -- C4IX's libc in floating point (docs/c4-float.md): math.c's
// functions, in double and float, and the conversions from text, which
// C puts in stdlib.h (libc.h says why they are here).
//
// math.c is fdlibm's (Sun Microsystems, 1993), measured against glibc by
// src/c4ix/libc/tests/mathtest.c: sqrt, floor, ceil, trunc, round, fmod,
// modf, frexp and ldexp exact; the rest within an ulp or two. The float
// versions are the double ones rounded. errno is EDOM (33) or ERANGE.
//

#ifndef __C4IX_MATH_H
#define __C4IX_MATH_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "libc.h"

#define EDOM 33
#define HUGE_VAL (1.0 / 0.0)
#define HUGE_VALF ((float)(1.0 / 0.0))
#define INFINITY HUGE_VALF
#define NAN ((float)(0.0 / 0.0))
#define HUGE_VALL ((long double)(1.0 / 0.0))
// fpclassify's answers, as glibc numbers them, and ilogb's for 0 and NaN
#define FP_NAN 0
#define FP_INFINITE 1
#define FP_ZERO 2
#define FP_SUBNORMAL 3
#define FP_NORMAL 4
#define FP_ILOGB0 (-2147483647 - 1)
#define FP_ILOGBNAN (-2147483647 - 1)
// errors go to errno; there are no floating-point exception flags
#define MATH_ERRNO 1
#define MATH_ERREXCEPT 2
#define math_errhandling MATH_ERRNO
// arithmetic is in each type's own precision (FLT_EVAL_METHOD 0)
typedef float float_t;
typedef double double_t;
#define M_E        2.71828182845904523536
#define M_LOG2E    1.44269504088896340736
#define M_LOG10E   0.434294481903251827651
#define M_LN2      0.693147180559945309417
#define M_LN10     2.30258509299404568402
#define M_PI       3.14159265358979323846
#define M_PI_2     1.57079632679489661923
#define M_PI_4     0.785398163397448309616
#define M_1_PI     0.318309886183790671538
#define M_2_PI     0.636619772367581343076
#define M_2_SQRTPI 1.12837916709551257390
#define M_SQRT2    1.41421356237309504880
#define M_SQRT1_2  0.707106781186547524401

double strtod(const char *s, char **end);
float  strtof(const char *s, char **end);
double atof(const char *s);

double fabs(double x);
double copysign(double x, double y);
double sqrt(double x);
double cbrt(double x);
double hypot(double x, double y);
double trunc(double x);
double floor(double x);
double ceil(double x);
double round(double x);
double modf(double x, double *ip);
double fmod(double x, double y);
double frexp(double x, int *e);
double ldexp(double x, int n);
double scalbn(double x, int n);
double fmin(double a, double b);
double fmax(double a, double b);
double exp(double x);
double expm1(double x);
double log(double x);
double log10(double x);
double log2(double x);
double log1p(double x);
double pow(double x, double y);
double sin(double x);
double cos(double x);
double tan(double x);
double asin(double x);
double acos(double x);
double atan(double x);
double atan2(double y, double x);
double sinh(double x);
double cosh(double x);
double tanh(double x);

float sqrtf(float x);
float fabsf(float x);
float floorf(float x);
float ceilf(float x);
float truncf(float x);
float roundf(float x);
long lround(double x);           // round, then an integer
long lroundf(float x);
long long llround(double x);
long long llroundf(float x);
float fmodf(float x, float y);
float expf(float x);
float logf(float x);
float log10f(float x);
float powf(float x, float y);
float sinf(float x);
float cosf(float x);
float tanf(float x);
float atanf(float x);
float atan2f(float y, float x);
float asinf(float x);
float acosf(float x);
float hypotf(float x, float y);
double rint(double x);             // to the nearest, a half to the even
double nearbyint(double x);
float rintf(float x);
float nearbyintf(float x);
int finite(double x);              // BSD's isfinite
double asinh(double x);
double acosh(double x);
double atanh(double x);
double erf(double x);
double erfc(double x);
// C99's rest (math.c): exact but for exp2 (pow's ulp), fma (within an
// ulp, not always the rounded one) and the gammas (about 1e-15 relative)
double exp2(double x);
int    ilogb(double x);
double logb(double x);
double scalbln(double x, long n);
long   lrint(double x);
long long llrint(double x);
double remainder(double x, double y);
double remquo(double x, double y, int *quo);
double nan(const char *tag);
double nextafter(double x, double y);
double nexttoward(double x, long double y);
double fdim(double x, double y);
double fma(double x, double y, double z);
double tgamma(double x);
double lgamma(double x);
double lgamma_r(double x, int *sign);
extern int signgam;                    // lgamma's sign of Gamma(x)
float acoshf(float x);
float asinhf(float x);
float atanhf(float x);
float coshf(float x);
float sinhf(float x);
float tanhf(float x);
float exp2f(float x);
float expm1f(float x);
float log1pf(float x);
float log2f(float x);
float logbf(float x);
int   ilogbf(float x);
float frexpf(float x, int *e);
float ldexpf(float x, int n);
float scalbnf(float x, int n);
float scalblnf(float x, long n);
float modff(float x, float *ip);
float cbrtf(float x);
float erff(float x);
float erfcf(float x);
float lgammaf(float x);
float tgammaf(float x);
long  lrintf(float x);
long long llrintf(float x);
float remainderf(float x, float y);
float remquof(float x, float y, int *quo);
float copysignf(float x, float y);
float nanf(const char *tag);
float fdimf(float x, float y);
float fmaxf(float x, float y);
float fminf(float x, float y);
float fmaf(float x, float y, float z);
float nextafterf(float x, float y);
float nexttowardf(float x, long double y);

// long double is double to c4lc: the *l calls are the double ones (math.c),
// so that a program, or gnulib, that asks for them finds them
long double strtold(const char *s, char **end);
long double fabsl(long double x);
long double sqrtl(long double x);
long double cbrtl(long double x);
long double truncl(long double x);
long double floorl(long double x);
long double ceill(long double x);
long double roundl(long double x);
long double expl(long double x);
long double expm1l(long double x);
long double logl(long double x);
long double log10l(long double x);
long double log2l(long double x);
long double log1pl(long double x);
long double sinl(long double x);
long double cosl(long double x);
long double tanl(long double x);
long double asinl(long double x);
long double acosl(long double x);
long double atanl(long double x);
long double sinhl(long double x);
long double coshl(long double x);
long double tanhl(long double x);
long double rintl(long double x);
long double nearbyintl(long double x);
long double asinhl(long double x);
long double acoshl(long double x);
long double atanhl(long double x);
long double erfl(long double x);
long double erfcl(long double x);
long double copysignl(long double x, long double y);
long double hypotl(long double x, long double y);
long double fmodl(long double x, long double y);
long double fminl(long double x, long double y);
long double fmaxl(long double x, long double y);
long double powl(long double x, long double y);
long double atan2l(long double y, long double x);
long double modfl(long double x, long double *ip);
long double frexpl(long double x, int *e);
long double ldexpl(long double x, int n);
long double scalbnl(long double x, int n);
long lroundl(long double x);
long long llroundl(long double x);
long double exp2l(long double x);
int ilogbl(long double x);
long double logbl(long double x);
long double scalblnl(long double x, long n);
long double lgammal(long double x);
long double tgammal(long double x);
long lrintl(long double x);
long long llrintl(long double x);
long double remainderl(long double x, long double y);
long double remquol(long double x, long double y, int *quo);
long double nanl(const char *tag);
long double nextafterl(long double x, long double y);
long double nexttowardl(long double x, long double y);
long double fdiml(long double x, long double y);
long double fmal(long double x, long double y, long double z);

int __c4ix_isnan(double x);
int __c4ix_isinf(double x);
int __c4ix_isfinite(double x);
#define isnan(x) __c4ix_isnan(x)
#define isinf(x) __c4ix_isinf(x)
#define isfinite(x) __c4ix_isfinite(x)
#define signbit(x) (copysign(1.0, (x)) < 0)
int __c4ix_fpclassify(double x);
#define fpclassify(x) __c4ix_fpclassify(x)
#define isnormal(x) (__c4ix_fpclassify(x) == FP_NORMAL)
// the comparisons that are false, not an error, for a NaN: each argument
// is read twice
#define isunordered(a, b) (isnan(a) || isnan(b))
#define isgreater(a, b) (!isunordered(a, b) && (a) > (b))
#define isgreaterequal(a, b) (!isunordered(a, b) && (a) >= (b))
#define isless(a, b) (!isunordered(a, b) && (a) < (b))
#define islessequal(a, b) (!isunordered(a, b) && (a) <= (b))
#define islessgreater(a, b) (!isunordered(a, b) && (a) != (b))

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif // __C4IX_MATH_H
