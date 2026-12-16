// C4IX userland: hostname -- this machine's name, which the shell's prompt
// shows: c4ix@NAME:/$
//
//   hostname         say it
//   hostname NAME    set it, until the machine stops
//
// At boot it is /etc/hostname's first word, or else the name the hypervisor
// has for the machine (vm create NAME; "control" for VM 0), or else c4ix.
// So a name is kept with: echo NAME > /etc/hostname

#include "c4ix_user.h"

int main(int argc, char **argv) {
    char name[68];

    if (argc == 1) {
        if (ugethostname(name, 68) < 0) { ufprintf(STDERR, "hostname: the kernel has no name to give\n"); return 1; }
        uprintf("%s\n", name);
        return 0;
    }
    if (argc != 2 || argv[1][0] == '-') {
        ufprintf(STDERR, "usage: hostname [NAME]\n");
        return 1;
    }
    if (!uroot("hostname", "set the machine's name")) return 1;
    if (usethostname(argv[1], ustrlen(argv[1])) < 0) {
        ufprintf(STDERR, "hostname: %s: a name is 1 to 64 characters, with no blank\n", argv[1]);
        return 1;
    }
    return 0;
}
