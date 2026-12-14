// C4IX userland: mkfifo -- named pipes (docs/c4ix-files.md, F6).
//
//   mkfifo [-m MODE] NAME...
//
// Each NAME made a FIFO: what one task writes into it another reads out, in
// order, while both have it open (a writer's open waits for a reader). MODE
// in octal, the umask taken off (default 0666, so 0644 under umask 022).

#include "c4ix_user.h"

int main(int argc, char **argv) {
    int a, mode, i, bad, r;
    mode = 438;
    a = 1;
    if (a + 1 < argc && !ustrcmp(argv[a], "-m")) {
        mode = 0;
        i = 0;
        while (argv[a + 1][i]) {
            if (argv[a + 1][i] < '0' || argv[a + 1][i] > '7') { ufprintf(STDERR, "mkfifo: %s: an octal mode, as 644\n", argv[a + 1]); return 1; }
            mode = mode * 8 + argv[a + 1][i] - '0';
            ++i;
        }
        a = a + 2;
    }
    if (a >= argc) { ufprintf(STDERR, "usage: mkfifo [-m MODE] NAME...\n"); return 1; }
    bad = 0;
    while (a < argc) {
        if ((r = umkfifo(argv[a], mode)) < 0) {
            if (r == 0 - 17) ufprintf(STDERR, "mkfifo: %s is there already\n", argv[a]);
            else ufprintf(STDERR, "mkfifo: cannot make %s (error %d)\n", argv[a], 0 - r);
            bad = 1;
        }
        ++a;
    }
    return bad;
}
