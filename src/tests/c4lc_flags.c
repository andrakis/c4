// c4lc_flags.c: -D, -U and -I, spaced or joined (src/tests/c4lc-flags.sh).
// Compiled with -D ONE -D TWO=2 -D GONE -U GONE -I src/tests/flagsinc, or
// the same joined: each #error says which flag did not take.
#include "c4lc_flags.h"
#ifndef ONE
#error -D ONE did not define ONE
#endif
#if TWO != 2
#error -D TWO=2 did not give TWO the value 2
#endif
#ifdef GONE
#error -U GONE left GONE defined
#endif
#ifndef FROM_FLAGSINC
#error -I src/tests/flagsinc did not find c4lc_flags.h there
#endif

int main() {
    return ONE + TWO + FROM_FLAGSINC - 6;
}
