// C4IX userland: stty -- the terminal's size, and nothing else of stty's
//
//   stty size    its rows and columns, as GNU's says them: 25 80
//   stty         rows 25; columns 80;
//
// The size is the one a desktop Terminal keeps on its pipes and changes as
// its window is resized (uwinsize, the SYS_WINSZ syscall; libc's ioctl
// TIOCGWINSZ reads the same). The console and files have none.

#include "c4ix_user.h"

int main(int argc, char **argv) {
    int s;

    if (argc > 2 || (argc == 2 && ustrcmp(argv[1], "size"))) {
        ufprintf(STDERR, "usage: stty [size]\n");
        return 1;
    }
    if ((s = uwinsize(STDIN)) <= 0) s = uwinsize(STDOUT);
    if (s <= 0) { ufprintf(STDERR, "stty: standard input: not a terminal\n"); return 1; }
    if (argc == 2) uprintf("%d %d\n", s >> 16, s & 65535);
    else uprintf("rows %d; columns %d;\n", s >> 16, s & 65535);
    return 0;
}
