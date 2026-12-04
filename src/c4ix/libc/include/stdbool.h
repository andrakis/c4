// stdbool.h -- bool is an int here: c4lc has no _Bool, and an int keeps
// a truth that a byte might lose (flags & 0x100). C's conversion of any
// nonzero value to 1 is not made.

#ifndef __C4IX_STDBOOL_H
#define __C4IX_STDBOOL_H 1

#define bool int
#define true 1
#define false 0
#define __bool_true_false_are_defined 1

#endif
