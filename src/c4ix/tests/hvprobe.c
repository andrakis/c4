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
//   hvprobe mkold N  N machines made by C_NAME, C_MB, C_ARGS, C_NEW (in
//                    records, a yield between them), a neighbour making its
//                    own so beside it; each one's name and MB looked at
//                    (C_INFO), then taken out (C_DELETE)
//   hvprobe mkset N  the same made by C_SETUP's one record, the neighbour
//                    staging its own by the four calls
//   hvprobe bm       (that neighbour: "pb", 24 MB, for ever)
//
// Each of the N asks C_STATE of id 99, which is -1 (no such machine); the
// neighbour asks it of 0, which is 2 (running). An answer that is not -1
// was given for arguments this task never wrote: misdirected. It prints
// "hvprobe MODE: N calls, M misdirected, records R" (R: 1 the hypervisor
// took records, 2 it did not and the calls went by the registers). A
// machine of ours ("pa", 16 MB) with another name or MB is a misdirected
// one too: made from what another program staged.

#include "c4ix_user.h"
#include "hvcall.h"

enum { C_STATE = 9, C_NAME = 1, C_MB = 2, C_ARGS = 3, C_NEW = 4, C_INFO = 10, C_DELETE = 11, C_SETUP = 48, C4I_MMU = 0x80000 };
static char img[64];                    // an image no one starts
static char info[3072];
// a machine NAME of MB made, by the four calls with a yield between (SET 0)
// or by C_SETUP: its id, or -1
static int mk(char *name, int mb, int set) {
    int rec[12];
    if (set) {
        rec[0] = (int)name; rec[1] = mb; rec[2] = 0; rec[3] = 1; rec[4] = (int)""; rec[5] = 0;
        rec[6] = (int)img; rec[7] = sizeof img; rec[8] = 0; rec[9] = 0; rec[10] = 0; rec[11] = 0;
        return hv_call(C_SETUP, (int)rec, 0, 0, 0);
    }
    hv_call(C_NAME, (int)name, 0, 0, 0); uyield();
    hv_call(C_MB, mb, 0, 1, 0); uyield();
    hv_call(C_ARGS, (int)"", 0, 0, 0); uyield();
    return hv_call(C_NEW, (int)img, sizeof img, 0, 0);
}
// does S have T in it: 1 or 0
static int has(char *s, char *t) {
    int n;
    n = ustrlen(t);
    while (*s) { if (!ustrncmp(s, t, n)) return 1; ++s; }
    return 0;
}
// is machine ID called NAME with MB: 1 or 0
static int is(int id, char *name, int mb) {
    char want[64], m[16];
    int n;
    if ((n = hv_call(C_INFO, id, (int)info, sizeof info - 1, 0)) < 0) return 0;
    info[n] = 0;
    ustrcpy(want, "\nname "); ustrcat(want, name); ustrcat(want, "\n");
    if (!has(info, want)) return 0;
    uitoa(mb, m);
    ustrcpy(want, "\nmb "); ustrcat(want, m); ustrcat(want, "\n");
    return has(info, want);
}

int main(int argc, char **argv) {
    int n, k, bad, r, pid, nope;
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
    if (argc == 2 && !ustrcmp(argv[1], "bm")) {
        while (1) { if ((k = mk("pb", 24, 0)) > 0) hv_call(C_DELETE, k, 0, 0, 0); uyield(); }
    }
    if (argc != 3) { ufprintf(STDERR, "usage: hvprobe old|rec|mkold|mkset N | hvprobe b|bm\n"); return 2; }
    n = uatoi(argv[2]);
    av[0] = argv[0]; av[1] = argv[1][0] == 'm' ? "bm" : "b"; av[2] = 0;
    if ((pid = spawn(argv[0], 2, av)) < 0) { ufprintf(STDERR, "hvprobe: no neighbour\n"); return 1; }
    // both on processor 0: the neighbour's calls in the same window as ours
    // (a VM 0 of one processor has them so anyway)
    uaffinity(0, 1);
    uaffinity(pid, 1);
    umsleep(50);
    bad = 0; k = 0; nope = 0;
    while (k < n && argv[1][0] == 'm') {
        // (no free slot: tried again; refused a thousand times, as an older
        // c4pc refuses C_SETUP, it gives up and says so)
        if ((r = mk("pa", 16, !ustrcmp(argv[1], "mkset"))) <= 0) { if (++nope > 1000) break; uyield(); continue; }
        if (!is(r, "pa", 16)) ++bad;
        hv_call(C_DELETE, r, 0, 0, 0);
        ++k;
    }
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
    if (k < n) uprintf("hvprobe %s: made %d of %d, refused %d times\n", argv[1], k, n, nope);
    uprintf("hvprobe %s: %d calls, %d misdirected, records %d\n", argv[1], k, bad, hvc_records);
    return 0;
}
