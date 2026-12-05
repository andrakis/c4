// alloca.h -- n bytes in the caller's frame, rounded up to words, freed
// when it returns: c4lc's and c4fc's __builtin_alloca. One a statement
// (an expression statement, a for's first or third clause, a local's
// initializer), anywhere but under ?: && || or a comma; anything else is
// a compile error (docs/busybox-port.md section 9, O4). stdlib.h
// includes it, as glibc's does.
#ifndef C4IX_ALLOCA_H
#define C4IX_ALLOCA_H
#define alloca(n) __builtin_alloca(n)
#endif
