// c4lc_inclnext.c -- #include_next (gcc's, c4lc-design 14.33): a header
// that wraps the one of the same name it hides, as bsd-games' include/
// wraps libc's stdio.h, signal.h and sys/cdefs.h, and gnulib's wrap the
// system's. With -I src/tests/inclnext/a -I src/tests/inclnext/b
// -I src/tests/inclnext/c, each #include_next searches the directories
// after the one its own file was found in:
//   nx.h       a's adds to b's, and both are guarded, so the second
//              #include <nx.h> gives nothing
//   chain.h    a's, b's and c's, each including the next
//   sys/sub.h  a name with a directory; b has none, so c's
//   skip.h     in a and c: a's finds c's
//   here.h     #include_next in this file, which no -I found: <here.h>'s
//              search, as gcc's (which warns)
//   q.h        "..." in an #include_next is the same search after a
// gcc wrote the golden (c4lc-inclnext.txt); any word size. Wants -P.
#include <nx.h>
#include <chain.h>
#include <sys/sub.h>
#include <skip.h>
#include_next <here.h>
#include "q.h"
#include <nx.h>

int main() {
  printf("nx %d %d\n", NX_A, NX_B);
  printf("chain %d\n", CHAIN);
  printf("sub %d %d\n", SUB_A, SUB_C);
  printf("skip %d\n", SKIP);
  printf("here %d\n", HERE);
  printf("q %d %d\n", Q_A, Q_B);
  return 0;
}
