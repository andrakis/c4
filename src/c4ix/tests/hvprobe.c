// hvprobe -- VM 0's calls to the hypervisor's window, with another task
// calling beside it (test-c4pc-hvrace.sh; plan-spflush).
//
//   hvprobe old N    N calls by the window's registers, a yield between the
//                    argument's store and CMD (where a preemption can come),
//                    it and the neighbour on processor 0
//   hvprobe rec N    N calls in one store (hvcall.h's record), a yield
//                    before and after each
//   hvprobe b        (the neighbour: by the registers, C_STATE of VM 0, for
//                    ever, a yield after each)
//
// Each of the N asks C_STATE of id 99, which is -1 (no such machine); the
// neighbour asks it of 0, which is 2 (running). An answer that is not -1
// was given for arguments this task never wrote: misdirected. It prints
// "hvprobe MODE: N calls, M misdirected, records R" (R: 1 the hypervisor
// took records, 2 it did not and the calls went by the registers).

#include "c4ix_user.h"
#include "hvcall.h"

enum { C_STATE = 9, C4I_MMU = 0x80000 };

int main(int argc, char **argv) {
    int n, k, bad, r, pid;
    char *av[3];
    if (__c4_info() & C4I_MMU) uioperm(UIOPERM_DEV);
    if (argc == 2 && !ustrcmp(argv[1], "b")) {
        while (1) {
            *(int *)HVC_A0 = 0; *(int *)HVC_A1 = 0; *(int *)HVC_A2 = 0; *(int *)HVC_A3 = 0;
            *(int *)HVC_CMD = C_STATE;
            r = *(int *)HVC_RES;
            uyield();
        }
    }
    if (argc != 3) { ufprintf(STDERR, "usage: hvprobe old|rec N | hvprobe b\n"); return 2; }
    n = uatoi(argv[2]);
    av[0] = argv[0]; av[1] = "b"; av[2] = 0;
    if ((pid = spawn(argv[0], 2, av)) < 0) { ufprintf(STDERR, "hvprobe: no neighbour\n"); return 1; }
    // both on processor 0: the neighbour's calls in the same window as ours
    // (a VM 0 of one processor has them so anyway)
    uaffinity(0, 1);
    uaffinity(pid, 1);
    umsleep(50);
    bad = 0; k = 0;
    while (k < n) {
        if (!ustrcmp(argv[1], "old")) {
            *(int *)HVC_A0 = 99; *(int *)HVC_A1 = 0; *(int *)HVC_A2 = 0; *(int *)HVC_A3 = 0;
            uyield();
            *(int *)HVC_CMD = C_STATE;
            r = *(int *)HVC_RES;
        } else {
            uyield();
            r = hv_call(C_STATE, 99, 0, 0, 0);
            uyield();
        }
        if (r != 0 - 1) ++bad;
        ++k;
    }
    ukill(pid, 9);
    uprintf("hvprobe %s: %d calls, %d misdirected, records %d\n", argv[1], n, bad, hvc_records);
    return 0;
}
