// C4IX userland: reboot -- the machine restarted: shutdown -r
// (shutdown.c). Every program ended, every disk written and unmounted
// clean, then the PC reset (c4pc's pc.c; elsewhere the host just ends).

#include "c4ix_user.h"

enum { SYS_SHUTDOWN = 254 };

static int ksys(int num, long a, long b, long c) { return __c4_opcode(c, b, a, num); }
extern long __c4ix_sys(int num, long a, long b, long c);   // libc4ix

// root, or the person at the machine: the seat's user (plan-nonroot.md NR3)
static int may() {
    if (!ugeteuid()) return 1;
    return __c4ix_sys(SYS_CRED, CR_SEAT, 0 - 1, 0) == __c4ix_sys(SYS_CRED, CR_ID, 0, 0) &&
           __c4ix_sys(SYS_CRED, CR_ID, 0, 0) != 0;
}

int main(int argc, char **argv) {
    if (argc > 1) { ufprintf(STDERR, "usage: reboot\n"); return 1; }
    if (!may()) { ufprintf(STDERR, "reboot: only root, or the person at the machine (its seat), may restart it\n"); return 1; }
    if (ksys(SYS_SHUTDOWN, 1, 0, 0) < 0) { ufprintf(STDERR, "reboot: already shutting down\n"); return 1; }
    return 0;
}
