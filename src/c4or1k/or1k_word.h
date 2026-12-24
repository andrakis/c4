// or1k_word.h -- the widths c4or1k's code means, named, for every build
// (B0 of ~/gate/plans/plan-or1k-c4pc.md: c4or1k inside c4pc.elf, an i486
// kernel, and c4pc64.elf).
//
//   oword    a host word: wide enough for a pointer (a size, an index)
//   i32/u32  a guest register or a 32-bit field of the machine, signed or
//            unsigned
//   i64/u64  the few places that need more than 32 bits: l.mul's
//            overflow and carry tests, and main.c's instruction counts
//
// Each build picks them:
//   - c4lc and c4fc (both predefine `__c4_inttypes__`, and a gcc -E that
//     stands in for them passes it): `int` is the word. i32 and u32
//     stay `int`, kept sign-extended by sext() and masked by uval() as
//     they always were, so the hosted images are what they were before
//     these names. i64 is the word at 64 bits, `long long` at 32 (c4lc's
//     two-word long long, docs/c4lc-design.md 14.7).
//   - gcc, 32 or 64 bits (native.h, and c4pc's or1kshim.h): exact
//     <stdint.h> types. `int` is C's 32 bits, so a register wraps as
//     jor1k's Int32Array does; build with -fwrapv.
// Until B0, native.h did `#define int long` instead, which only worked
// where long is 64 bits.

#ifndef OR1K_WORD_H
#define OR1K_WORD_H

#ifdef __c4_inttypes__
/* macros, not typedefs: c4fc has no typedef */
#define oword int
#define i32 int
#define u32 int
#if defined(__c4_word__) && __c4_word__ == 4
#define i64 long long
#define u64 unsigned long long
#else
#define i64 int
#define u64 int
#endif
#else
#include <stdint.h>
typedef intptr_t oword;
typedef int32_t i32;
typedef uint32_t u32;
typedef int64_t i64;
typedef uint64_t u64;
// a word that cannot hold a pointer refuses to build
typedef char or1k_oword_holds_a_pointer[sizeof(oword) >= sizeof(void *) ? 1 : -1];
typedef char or1k_int_is_32_bits[sizeof(int) == 4 ? 1 : -1];
#endif

#endif
