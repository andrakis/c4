// tasksprobe -- the hypervisor's C_TASKS (52), as a guest's kernel and VM 0's
// vmtop use it (docs/c4pc-vmtop.md; test-c4pc-tasks.sh, plan-vmtop V1). It
// plays both ends with made-up records, so the call is tested before any
// kernel puts real ones.
//
//   tasksprobe ask          (a guest) C_TASKS with A1 0: does VM 0 want them
//   tasksprobe put          (a guest) a record of three tasks put, one named
//                           and run with terminal escapes and a state letter
//                           that is none, and bytes past a name's NUL; then
//                           puts that must be refused: at once again (the
//                           rate), too short, too long, not TSK1, more tasks
//                           than its length holds; VM 0's form of the call
//                           (an id, a buffer: nothing copied out to it); and
//                           another machine's INFO
//   tasksprobe read ID [N]  (VM 0) machine ID's tasks into N bytes (24608):
//                           the answer, the header, each task as hv kept it
//
// Each prints "tasksprobe WHAT: ANSWER" and, for read, a line a task:
// "task ID PARENT TGID STATE UID NICE CPU MEM START NSYS USER KERNEL
// name=NAME cmd=CMD tail0=yes|no", a byte not printable ASCII as \xNN.

#include "c4ix_user.h"
#include "hvcall.h"

enum { C_INFO = 10, C_TASKS = 52, C4I_MMU = 0x80000,
       HDR = 32, HEAD = 64, ENTRY = 128, MAXB = 24608 };
static unsigned char rec[4096];
static unsigned char buf[MAXB];
static char info[256];

static void p16(unsigned char *p, int v) { p[0] = v & 255; p[1] = (v >> 8) & 255; }
static void p32(unsigned char *p, int v) { p16(p, v); p16(p + 2, (v >> 16) & 65535); }
static int g16(unsigned char *p) { return p[0] | (p[1] << 8); }
static int g32(unsigned char *p) { return g16(p) | (g16(p + 2) << 16); }
// N bytes of S into P (S's NUL ends it; the rest of P as it was)
static void put_s(unsigned char *p, char *s, int n) {
    int k;
    k = 0;
    while (k < n && s[k]) { p[k] = s[k]; ++k; }
    if (k < n) p[k] = 0;
}
// task K of the record: its numbers, name and command line
static void task(int k, int id, int parent, int state, int uid, char *name, char *cmd) {
    unsigned char *e;
    e = rec + HEAD + k * ENTRY;
    p32(e, id); p32(e + 4, parent); p32(e + 8, id); e[12] = state;
    p32(e + 16, uid); p32(e + 20, 0); p32(e + 24, 0 - 1); p32(e + 28, 100 + k);
    p32(e + 32, 1000 * k); p32(e + 36, 7 * k); p32(e + 40, 1000000 * (k + 1)); p32(e + 48, 5000 * (k + 1));
    put_s(e + 56, name, 16);
    put_s(e + 72, cmd, 56);
}
// the record of N tasks: its length
static int make(int n) {
    int k;
    k = 0;
    while (k < (int)sizeof rec) { rec[k] = 0; ++k; }
    rec[0] = 'T'; rec[1] = 'S'; rec[2] = 'K'; rec[3] = '1';
    p16(rec + 4, HEAD); p16(rec + 6, ENTRY); p32(rec + 8, n); p32(rec + 12, n);
    p32(rec + 16, 123456); p32(rec + 20, 100000); p32(rec + 24, 1); p32(rec + 28, 200000);
    p32(rec + 32, 65536); p32(rec + 36, 4096); p32(rec + 56, 0);
    task(0, 1, 0, 'S', 0, "init", "/sbin/init");
    // bytes past the name's NUL: hv makes them 0
    rec[HEAD + 56 + 5] = 27; rec[HEAD + 56 + 6] = 'X';
    task(1, 7, 1, 'R', 1000, "spin", "spin --forever");
    // a name and command line with terminal escapes, a state that is none
    task(2, 9, 1, 'X', 0, "\033[31mevil\007", "evil \033]0;pwned\007 \233end");
    return HEAD + n * ENTRY;
}
static int tasks(int a0, int a1, int a2) { return hv_call(C_TASKS, a0, a1, a2, 0); }
static void say(char *what, int r) { uprintf("tasksprobe %s: %d\n", what, r); }
// N bytes at P, shown: to the first NUL, a byte not printable as \xNN
static void show(unsigned char *p, int n) {
    int k;
    char x[8];
    k = 0;
    while (k < n && p[k]) {
        if (p[k] < 32 || p[k] > 126) { x[0] = '\\'; x[1] = 'x'; x[2] = "0123456789abcdef"[p[k] >> 4]; x[3] = "0123456789abcdef"[p[k] & 15]; x[4] = 0; }
        else { x[0] = p[k]; x[1] = 0; }
        uprintf("%s", x);
        ++k;
    }
}
// are P's N bytes from its first NUL all 0
static int tail0(unsigned char *p, int n) {
    int k;
    k = 0;
    while (k < n && p[k]) ++k;
    while (k < n) { if (p[k]) return 0; ++k; }
    return 1;
}

int main(int argc, char **argv) {
    int r, n, k, id, len, head, entry, nt;
    unsigned char *e;
    if (__c4_info() & C4I_MMU) uioperm(UIOPERM_DEV);
    if (argc == 2 && !ustrcmp(argv[1], "ask")) { say("ask", tasks(0, 0, 0)); return 0; }
    if (argc == 2 && !ustrcmp(argv[1], "put")) {
        say("ask", tasks(0, 0, 0));
        n = make(3);
        say("put", tasks((int)rec, n, 0));
        say("again", tasks((int)rec, n, 0));
        umsleep(300);
        say("short", tasks((int)rec, 63, 0));
        say("long", tasks((int)rec, 24577, 0));
        rec[3] = '2';
        say("magic", tasks((int)rec, n, 0));
        rec[3] = '1';
        say("many", tasks((int)rec, HEAD + 2 * ENTRY, 0));
        // VM 0's form: A0 an id, A1 a buffer, A2 its length -- to hv a put
        // of a length out of range; nothing is written to the buffer
        k = 0;
        while (k < 4096) { buf[k] = 0xa5; ++k; }
        r = tasks(1, (int)buf, 4096);
        k = 0;
        while (k < 4096 && buf[k] == 0xa5) ++k;
        say(k == 4096 ? "asvm0 untouched" : "asvm0 WRITTEN", r);
        say("info", hv_call(C_INFO, 1, (int)info, sizeof info - 1, 0));
        say("records", hvc_records);
        return 0;
    }
    if ((argc == 3 || argc == 4) && !ustrcmp(argv[1], "read")) {
        id = uatoi(argv[2]);
        len = argc == 4 ? uatoi(argv[3]) : MAXB;
        if (len > MAXB) len = MAXB;
        r = tasks(id, (int)buf, len);
        uprintf("tasksprobe read %d: %d\n", id, r);
        if (r < HDR) return 0;
        if (buf[0] != 'H' || buf[1] != 'V' || buf[2] != 'T' || buf[3] != '1') { uprintf("tasksprobe: not HVT1\n"); return 0; }
        // (the ms as their low 32 bits: an age is a difference)
        uprintf("hdr len %d state %d bits %d put %s age %d\n", g32(buf + 4), g32(buf + 8), g32(buf + 12),
                g32(buf + 16) || g32(buf + 20) ? "yes" : "no", g32(buf + 16) || g32(buf + 20) ? g32(buf + 24) - g32(buf + 16) : 0 - 1);
        if (r < HDR + HEAD) return 0;
        e = buf + HDR;
        head = g16(e + 4); entry = g16(e + 6); nt = g32(e + 8);
        uprintf("rec head %d entry %d ntasks %d total %d ms %d\n", head, entry, nt, g32(e + 12), g32(e + 16));
        k = 0;
        while (k < nt && HDR + head + (k + 1) * entry <= r) {
            e = buf + HDR + head + k * entry;
            uprintf("task %d %d %d %c %d %d %d %d %d %d %d %d name=", g32(e), g32(e + 4), g32(e + 8), e[12], g32(e + 16), g32(e + 20),
                    g32(e + 24), g32(e + 28), g32(e + 32), g32(e + 36), g32(e + 40), g32(e + 48));
            show(e + 56, 16);
            uprintf(" cmd=");
            show(e + 72, 56);
            uprintf(" tail0=%s\n", tail0(e + 56, 16) && tail0(e + 72, 56) && !e[13] && !e[14] && !e[15] ? "yes" : "no");
            ++k;
        }
        return 0;
    }
    ufprintf(STDERR, "usage: tasksprobe ask | put | read ID [BYTES]\n");
    return 2;
}
