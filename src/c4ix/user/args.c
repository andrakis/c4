//
// c4ix-args: each argument in brackets, all on one line, so what a shell
// gave a program shows exactly -- an empty one as [], spaces as they are.
// test-c4ix-sh's (src/c4ix/tests/shquote.sh).
//

#include "c4ix_user.h"

int main(int argc, char **argv) {
    int i;
    i = 1;
    while (i < argc) { uprintf("[%s]", argv[i]); ++i; }
    uprintf("\n");
    return argc - 1;
}
