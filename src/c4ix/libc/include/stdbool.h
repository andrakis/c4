// stdbool.h -- bool is C's _Bool with c4lc: a byte, and whatever is stored
// in one is 0 or 1, so `bool b = flags & 0x100` is 1 (c4lc-design, _Bool;
// a long long by both its words, 14.35). It was an int, which kept such a
// truth but was 4 or 8 bytes, so a program's sizeof (bool) was not 1:
// PostgreSQL's configure then took bool for no C99 one and made its own
// unsigned char, which a 64-bit mask stored in it cut to its low byte
// (study-mariadb.md, gap F9). c4fc has no _Bool (it does not predefine
// __c4_int32__, as stdint.h knows): for it bool stays an int. gcc's _Bool
// is a byte too, as every ABI has it (plan-gccpkg G3: PostgreSQL by gcc
// asserts sizeof (bool) == 1). g++ has bool, true and false of its own,
// which C++11 says this header leaves alone; c4cxx's C++ gets the macros
// as before.

#ifndef __C4IX_STDBOOL_H
#define __C4IX_STDBOOL_H 1

#if !(defined(__cplusplus) && defined(__c4_gcc__))
#if defined(__c4_int32__) || defined(__c4_gcc__)
#define bool _Bool
#else
#define bool int
#endif
#define true 1
#define false 0
#endif
#define __bool_true_false_are_defined 1

#endif
