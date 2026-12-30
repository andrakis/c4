// C4IX userland: packages -- the desktop's Packages window (plan-pkggui
// P3, docs/c4ix-packages.md). In the desktop's Terminal (TERM=c4ix-256color,
// term.c) it asks the desktop for the window, as window.c asks for one of
// its own (an APC, op W); anywhere else it says where the packages are.
#include "c4ix_user.h"

int main(int argc, char **argv) {
    char **e, s[24];
    int k;
    e = uenviron();
    k = 0;
    while (e && e[k]) {
        if (!ustrcmp(e[k], "TERM=c4ix-256color")) {
            // ESC _ G W ; packages ESC backslash
            s[0] = 27; s[1] = '_'; s[2] = 'G'; s[3] = 'W'; s[4] = ';';
            ustrcpy(s + 5, "packages");
            k = ustrlen(s);
            s[k] = 27; s[k + 1] = 92; s[k + 2] = 0;
            uprintf("%s", s);
            return 0;
        }
        ++k;
    }
    ufprintf(STDERR, "packages: the Packages window is the desktop's (Go > Packages); here: pkg list -a, pkg search WORD, pkg info NAME\n");
    return 1;
}
