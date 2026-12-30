// spin -- tasks for test-c4pc-vmtasks.sh (plan-vmtop V2) to find in a
// guest's task record, as VM 0's `vm tasks` shows it.
//
//   spin          spins for ever
//   spin evil     a second name for this program beside it, with terminal
//                 escapes in it (ESC [31m ... BEL), started with escapes in
//                 its arguments too, which spins; its id printed
//
// The guest's kernel reports both; the hypervisor cleans what it reports,
// so VM 0's terminal gets no escape of the guest's.

#include "c4ix_user.h"

int main(int argc, char **argv) {
    char path[128], *av[4];
    int k, slash, pid;
    if (argc == 2 && !ustrcmp(argv[1], "evil")) {
        // the second name: in this program's directory (a link is in one file system)
        slash = 0 - 1;
        k = 0;
        while (argv[0][k] && k < 100) { path[k] = argv[0][k]; if (path[k] == '/') slash = k; ++k; }
        path[slash + 1] = 0;
        ustrcat(path, "\033[31mevil\007");
        uunlink(path);
        if (ulink(argv[0], path) < 0) { uprintf("spin: no second name\n"); return 1; }
        av[0] = path; av[1] = "loop"; av[2] = "\033]0;pwned\007"; av[3] = 0;
        if ((pid = spawn(path, 3, av)) < 0) { uprintf("spin: not started\n"); return 1; }
        uprintf("spin: evil is %d\n", pid);
        return 0;
    }
    while (1) { }
    return 0;
}
