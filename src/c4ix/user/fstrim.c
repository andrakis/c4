// C4IX userland: fstrim -- a disk's free blocks given back to it.
//
//   fstrim [-v] [DIR]   DIR's disk (every disk mounted without one): its
//                       free blocks told to the disk as no longer needed;
//                       -v says how many
//   fstrim --off DIR    blocks no longer given back as they are freed, only
//                       by fstrim (for tests)
//   fstrim --on DIR     ... given back again, as mounted
//
// Only a disk that takes discards (a sparse image of a hypervisor's guest:
// docs/c4pc-hypervisor.md) is told anything; the kernel gives back what a
// file deleted frees as it goes on such a disk, so fstrim is for what it
// could not: space freed before, or by a kernel that did not. Root's
// (SYS_FSTRIM, plan-trim).

#include "c4ix_user.h"

static int ksys(int num, long a, long b, long c) { return __c4_opcode(c, b, a, num); }

int main(int argc, char **argv) {
    int i, fd, r, verbose, mode;
    char *dir;
    verbose = 0; mode = 0; dir = 0;
    i = 1;
    while (i < argc) {
        if (!ustrcmp(argv[i], "-v")) verbose = 1;
        else if (!ustrcmp(argv[i], "--off")) mode = 1;
        else if (!ustrcmp(argv[i], "--on")) mode = 2;
        else if (argv[i][0] == '-') { ufprintf(STDERR, "usage: fstrim [-v] [--off | --on] [DIR]\n"); return 2; }
        else dir = argv[i];
        ++i;
    }
    fd = 0 - 1;
    if (dir && (fd = uopen(dir, O_RD)) < 0) { ufprintf(STDERR, "fstrim: %s: cannot be opened\n", dir); return 1; }
    r = ksys(SYS_FSTRIM, fd, mode, 0);
    if (fd >= 0) uclose(fd);
    if (r < 0) {
        ufprintf(STDERR, "fstrim: %s: no disk there takes discards (or not root)\n", dir ? dir : "/");
        return 1;
    }
    if (verbose && !mode) uprintf("%s: %d blocks given back\n", dir ? dir : "all disks", r);
    return 0;
}
