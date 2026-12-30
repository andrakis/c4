// stdint.h -- the fixed-width types, as c4lc has them (docs/c4lc-design.md
// 14.1). unsigned int is 32 bits at both word sizes; int is the word, and
// int32_t is c4lc's __c4_int32 (14.19): int at 32 bits, and at 64 a word
// kept sign-extended to 32 bits, wrapping as gcc's does. c4fc has no such
// type (it does not predefine __c4_int32__), so for it int32_t is int, 64
// bits wide at 64. long long is 64 bits at both. intptr_t is the word.

#ifndef __C4IX_STDINT_H
#define __C4IX_STDINT_H 1

typedef signed char int8_t;
typedef unsigned char uint8_t;
typedef short int16_t;
typedef unsigned short uint16_t;
#ifdef __c4_int32__
typedef __c4_int32 int32_t;
#else
typedef int int32_t;
#endif
typedef unsigned int uint32_t;
typedef long long int64_t;
typedef unsigned long long uint64_t;
typedef signed char int_least8_t;
typedef unsigned char uint_least8_t;
typedef short int_least16_t;
typedef unsigned short uint_least16_t;
#ifdef __c4_int32__
typedef __c4_int32 int_least32_t;
#else
typedef int int_least32_t;
#endif
typedef unsigned int uint_least32_t;
typedef long long int_least64_t;
typedef unsigned long long uint_least64_t;
typedef int int_fast8_t;
typedef unsigned int uint_fast8_t;
typedef int int_fast16_t;
typedef unsigned int uint_fast16_t;
typedef int int_fast32_t;
typedef unsigned int uint_fast32_t;
typedef long long int_fast64_t;
typedef unsigned long long uint_fast64_t;
typedef long intptr_t;
typedef unsigned long uintptr_t;
typedef long long intmax_t;
typedef unsigned long long uintmax_t;

#define INT8_MIN (-128)
#define INT16_MIN (-32768)
#define INT32_MIN (-2147483647 - 1)
#define INT64_MIN (-9223372036854775807LL - 1)
#define INT8_MAX 127
#define INT16_MAX 32767
#define INT32_MAX 2147483647
#define INT64_MAX 9223372036854775807LL
#define UINT8_MAX 255
#define UINT16_MAX 65535
#define UINT32_MAX 4294967295U
#define UINT64_MAX 18446744073709551615ULL
#define INTMAX_MIN INT64_MIN
#define INTMAX_MAX INT64_MAX
#define UINTMAX_MAX UINT64_MAX
// size_t is an int, or for a unit that asked the word unsigned, or under
// -mlp64, unsigned long (libc.h)
#if !defined(__C4IX_UNSIGNED_SIZE_T) && !defined(__c4_lp64__)
#define SIZE_MAX INT32_MAX
#else
#define SIZE_MAX ULONG_MAX
#endif
#if defined(__c4_word__) && __c4_word__ == 8
#define PTRDIFF_MAX 0x7fffffffffffffffL
#define INTPTR_MAX 0x7fffffffffffffffL
#define UINTPTR_MAX 0xffffffffffffffffUL
#else
#define PTRDIFF_MAX INT32_MAX
#define INTPTR_MAX INT32_MAX
#define UINTPTR_MAX 4294967295UL
#endif
#define PTRDIFF_MIN (-PTRDIFF_MAX - 1)
#define INT_LEAST8_MIN INT8_MIN
#define INT_LEAST16_MIN INT16_MIN
#define INT_LEAST32_MIN INT32_MIN
#define INT_LEAST64_MIN INT64_MIN
#define INT_LEAST8_MAX INT8_MAX
#define INT_LEAST16_MAX INT16_MAX
#define INT_LEAST32_MAX INT32_MAX
#define INT_LEAST64_MAX INT64_MAX
#define UINT_LEAST8_MAX UINT8_MAX
#define UINT_LEAST16_MAX UINT16_MAX
#define UINT_LEAST32_MAX UINT32_MAX
#define UINT_LEAST64_MAX UINT64_MAX
#define INT_FAST8_MIN INTPTR_MIN
#define INT_FAST16_MIN INTPTR_MIN
#define INT_FAST32_MIN INTPTR_MIN
#define INT_FAST64_MIN INT64_MIN
#define INT_FAST8_MAX INTPTR_MAX
#define INT_FAST16_MAX INTPTR_MAX
#define INT_FAST32_MAX INTPTR_MAX
#define INT_FAST64_MAX INT64_MAX
#define UINT_FAST8_MAX UINT32_MAX
#define UINT_FAST16_MAX UINT32_MAX
#define UINT_FAST32_MAX UINT32_MAX
#define UINT_FAST64_MAX UINT64_MAX
#define SIG_ATOMIC_MIN INTPTR_MIN
#define SIG_ATOMIC_MAX INTPTR_MAX
#ifndef WCHAR_MAX
#if defined(__cplusplus) && defined(__WCHAR_MAX__)
#define WCHAR_MAX __WCHAR_MAX__              // the compiler's own wchar_t
#define WCHAR_MIN __WCHAR_MIN__
#else
#define WCHAR_MAX INTPTR_MAX                 // an int (libc.h)
#define WCHAR_MIN INTPTR_MIN
#endif
#endif
#define WINT_MIN INTPTR_MIN
#define WINT_MAX INTPTR_MAX
#define INTPTR_MIN (-INTPTR_MAX - 1)
#define INT8_C(v) (v)
#define INT16_C(v) (v)
#define INT32_C(v) (v)
#define INT64_C(v) (v ## LL)
#define UINT8_C(v) (v)
#define UINT16_C(v) (v)
#define UINT32_C(v) (v ## U)
#define UINT64_C(v) (v ## ULL)
#define INTMAX_C(v) (v ## LL)
#define UINTMAX_C(v) (v ## ULL)

#endif
