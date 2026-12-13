// C4IX userland: ps. The task table is kernel memory, so this asks
// for one fixed-shape record at a time rather than walking anything.
//
// Columns are padded by libc4ix's upad* helpers, which top uses too,
// so the two look the same. They date from before libc4ix's printf
// took widths (8c53fff).
//
// USER, each task's effective user by its name in /etc/passwd (else its
// number), shows once some task is not root (plan-users.md U1): until then
// the columns are what they always were.

#include "c4ix_user.h"

static char *ps_state(int st) {
    if (st == TS_READY) return "ready";
    if (st == TS_RUNNING) return "run";
    if (st == TS_ZOMBIE) return "zombie";
    if (st == TS_WAITING) return "wait";
    if (st == TS_BLOCKED) return "block";
    if (st == TS_SLEEPING) return "sleep";
    if (st == TS_VFORK) return "vfork";
    return "?";
}

// UID's name in /etc/passwd, read once (NAME:PASSWORD:UID:...), or 0
static char pw_text[4096];
static int pw_read;
static char pw_name[16];
static char *user_name(int uid) {
    char *p, *q;
    int k;
    if (!pw_read) { pw_read = 1; uslurp("/etc/passwd", pw_text, sizeof pw_text); }
    p = pw_text;
    while (*p) {
        q = p;
        k = 0;
        while (*q && *q != 10 && k < 2) { if (*q == ':') ++k; ++q; }
        if (k == 2 && *q >= '0' && *q <= '9' && uatoi(q) == uid) {
            k = 0;
            while (p[k] && p[k] != ':' && k < 15) { pw_name[k] = p[k]; ++k; }
            pw_name[k] = 0;
            return pw_name;
        }
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    return 0;
}

int main(int argc, char **argv) {
    int info[TASKINFO_WORDS];
    int i, total, total_hi, stable, smp, users;
    char *un;
    char numbuf[16];

    // -s omits the counters. They are exact and useful, but they
    // shift with every change to the kernel, so a test that pins
    // ps output needs a column set that does not.
    stable = 0;
    if (argc > 1) { if (argv[1][0] == '-') { if (argv[1][1] == 's') stable = 1; } }
    // On several CPUs, which one runs each task (docs/c4ix-smp.md S4);
    // on one, the columns there have always been
    smp = utaskinfo(0, info) && info[TI_NCPU] > 1;
    // some task not root: USER (a kernel from before U1 left the words as they were: 0)
    users = 0;
    i = 0;
    info[TI_UID] = 0; info[TI_EUID] = 0;
    while (utaskinfo(i, info)) {
        if (info[TI_UID] || info[TI_EUID]) users = 1;
        info[TI_UID] = 0; info[TI_EUID] = 0;
        ++i;
    }

    // Headings go through the same widths as the values below, so
    // the two cannot drift apart.
    upadhdr("ID", 4);
    upadhdr("PPID", 5);
    upadstr("STATE", 8);
    if (smp) upadhdr("CPU", 4);
    upadstr("PRIV", 8);
    if (users) upadstr("USER", 9);
    if (!stable) {
        upadhdr("SYSCALLS", 8);
        upadhdr("TRAPS", 9);
        upadhdr("CYCLES", 11);
    }
    uprintf(" NAME\n");
    total = 0;
    total_hi = 0;
    i = 0;
    while (utaskinfo(i, info)) {
        upadnum(info[0], 4);
        upadnum(info[1], 5);
        upadstr(ps_state(info[2]), 8);
        if (smp) { if (info[TI_CPU] >= 0) upadnum(info[TI_CPU], 4); else upadhdr("-", 4); }
        upadstr(info[3] ? "user" : "kernel", 8);
        if (users) {
            if (!(un = user_name(info[TI_EUID]))) un = uitoa(info[TI_EUID], numbuf);
            upadstr(un, 9);
        }
        if (!stable) {
            upadnum(info[4], 8);
            upadnum(info[5], 9);
            upadcycles2(info[7], info[6], 11);
        }
        uprintf(" %s\n", (char *)(info + 8));
        total = total + info[6];
        total_hi = total_hi + info[7];
        while (total >= 1000000000) { total = total - 1000000000; ++total_hi; }
        info[TI_UID] = 0; info[TI_EUID] = 0;
        ++i;
    }
    if (stable) uprintf("%d tasks\n", i);
    else {
        uprintf("%d tasks, ", i);
        upadcycles2(total_hi, total, 0);
        uprintf("cycles accounted\n");
    }
    return 0;
}
