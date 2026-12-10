// C4IX userland: stty -- the terminal's size, and nothing else of stty's
//
//   stty size    its rows and columns, as GNU's says them: 25 80
//   stty         rows 25; columns 80;
//
// The size is ioctl's TIOCGWINSZ (uioctl): an ssh login's pty's, or the one
// a desktop Terminal keeps on its pipes and changes as its window is
// resized (the SYS_WINSZ syscall). The console and files have none.

#include "c4ix_user.h"

int main(int argc, char **argv) {
    struct winsize w;

    if (argc > 2 || (argc == 2 && ustrcmp(argv[1], "size"))) {
        ufprintf(STDERR, "usage: stty [size]\n");
        return 1;
    }
    if (uioctl(STDIN, TIOCGWINSZ, &w) && uioctl(STDOUT, TIOCGWINSZ, &w)) {
        ufprintf(STDERR, "stty: standard input: not a terminal\n");
        return 1;
    }
    if (argc == 2) uprintf("%d %d\n", w.ws_row, w.ws_col);
    else uprintf("rows %d; columns %d;\n", w.ws_row, w.ws_col);
    return 0;
}
