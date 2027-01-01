// privtest -- the calls that are root's, and what one user may do to
// another's tasks (plan-users.md U3; docs/c4ix-users.md, sys.c sys_refused,
// task.c task_maysig). Root starts tasks of its own, of bob's, and leaves
// alice to start hers and a setuid one; then alice (1000, this program
// again by vfork and execv, as permtest's users are) tries each call on
// each, and root the same ones, which work. Every line says what it checks;
// compared with privtest.txt (src/c4pc/tests/test-c4ix-priv.sh: with the MMU and
// without).
//
//   privtest DIR          the test, as root (DIR for a setuid copy)
//   privtest hold [FD]    sleeps; first, where its memory is, into FD
//   privtest wait         starts a hold and waits for it
//   privtest user DIR ROOT WAIT BOB   alice's turn, and the ids of their tasks
//   privtest seat         alice asks for the display, the seat hers
//   privtest mmu DIR      what only the MMU enforces: memory, registers
//   privtest disk         sectors of hd0 read, by root and by alice
//   privtest as PROG ...  PROG run as alice (there is no su until U4)

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <dirent.h>
#include <pty.h>
#include <termios.h>
#include <time.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <grp.h>

int __c4ix_sys(int num, int a, int b, int c);
enum { K_OPEN = 202, K_SPAWN = 206, K_INTR = 222, K_LAZYFILE = 227, K_DISPLAY = 240, K_AFFINITY = 242, K_NICE = 243,
       K_IOPERM = 244, K_MAPFROM = 245, K_RELAZY = 246, K_FDGIVE = 247, K_MOUNT = 248, K_UMOUNT = 249, K_MKFS = 250,
       K_SHUTDOWN = 254, K_BLKIO = 255, K_FMAP = 257, K_NETCTL = 262, K_HOSTNAME = 277, K_CLOCK = 279, K_CRED = 300 };

char *self = "/bin/privtest";
char *dir;
char *me;
char pb[256];
static int alice_g[1] = { 1000 };
static int bob_g[1] = { 1001 };

static char *ename(int e) {
    static char other[24];
    if (e == EACCES) return "EACCES";
    if (e == EPERM) return "EPERM";
    if (e == ENOENT) return "ENOENT";
    if (e == ESRCH) return "ESRCH";
    if (e == EINVAL) return "EINVAL";
    if (e == EADDRINUSE) return "EADDRINUSE";
    sprintf(other, "errno %d", e);
    return other;
}
// a libc call's answer: ok, or its errno
static void said(char *what, int r) {
    if (r < 0) printf("%s: %s: %s\n", me, what, ename(errno));
    else printf("%s: %s: ok\n", me, what);
}
// a kernel call's own answer
static void raw(char *what, int r) { printf("%s: %s: %d\n", me, what, r); }

// PATH run as ARGV says and left running, as UID (-1: as this task is)
static int start(char *path, char **argv, int uid, int *g) {
    int pid;
    fflush(stdout);
    pid = vfork();
    if (pid == 0) {
        if (uid >= 0) { setgroups(1, g); setresgid(uid, uid, uid); setresuid(uid, uid, uid); }
        execv(path, argv);
        _exit(99);
    }
    return pid;
}
static int hold(char *path, int uid, int *g) {
    char *a[3];
    a[0] = path; a[1] = "hold"; a[2] = 0;
    return start(path, a, uid, g);
}
// PID ended: how
static int ended(int pid) {
    int st;
    if (waitpid(pid, &st, 0) < 0) return -1;
    return WIFSIGNALED(st) ? WTERMSIG(st) : 0 - WEXITSTATUS(st);
}
static void stop(int pid) { kill(pid, SIGKILL); ended(pid); }
// /proc/PID/WHAT
static char *pr(int pid, char *what) { sprintf(pb, "/proc/%d%s%s", pid, what[0] ? "/" : "", what); return pb; }
static int try_open(char *path) {
    int fd;
    if ((fd = open(path, O_RDONLY)) < 0) return -1;
    close(fd);
    return 0;
}
static int try_dir(char *path) {
    DIR *d;
    if (!(d = opendir(path))) return -1;
    closedir(d);
    return 0;
}
static int try_link(char *path) { char b[200]; return readlink(path, b, 200) > 0 ? 0 : -1; }
static int try_bind(int port) {
    struct sockaddr_in sa;
    int s, r, e;
    if ((s = socket(AF_INET, SOCK_STREAM, 0)) < 0) return -1;
    memset((char *)&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    r = bind(s, (struct sockaddr *)&sa, sizeof(sa));
    e = errno;
    close(s);
    errno = e;
    return r;
}
static void uids(int pid) {
    char b[512], *p;
    int fd, n;
    if ((fd = open(pr(pid, "status"), O_RDONLY)) < 0) { printf("%s: no status\n", me); return; }
    n = read(fd, b, 511);
    close(fd);
    b[n > 0 ? n : 0] = 0;
    if (!(p = strstr(b, "Uid:"))) { printf("%s: no Uid\n", me); return; }
    n = 0;
    while (p[n] && p[n] != 10) { if (p[n] == 9) p[n] = ' '; ++n; }
    p[n] = 0;
    printf("%s: its status says %s\n", me, p);
}

// the calls that are root's, as they answer anyone: -1
static void roots() {
    int w[4];
    char name[70];
    struct timespec ts;
    raw("mount", __c4ix_sys(K_MOUNT, 7, (int)"/tmp/m", 0));
    raw("umount", __c4ix_sys(K_UMOUNT, (int)"/tmp", 0, 0));
    raw("mkfs", __c4ix_sys(K_MKFS, 7, 0, 0));
    raw("fmap", __c4ix_sys(K_FMAP, 0, 0, (int)w));
    raw("shutdown", __c4ix_sys(K_SHUTDOWN, 0, 0, 0));
    raw("ioperm", __c4ix_sys(K_IOPERM, 2, 0, 0));
    raw("lazyfile", __c4ix_sys(K_LAZYFILE, (int)"/tmp/lazy", (int)"c4ix-passwd", 10));
    raw("relazy", __c4ix_sys(K_RELAZY, (int)"/tmp/lazy", (int)"c4ix-passwd", 0));
    gethostname(name, 70);
    said("sethostname", sethostname(name, strlen(name)));
    clock_gettime(CLOCK_REALTIME, &ts);
    said("clock_settime", clock_settime(CLOCK_REALTIME, &ts));
    raw("the address set", __c4ix_sys(K_NETCTL, 1, 0, 24));
    raw("the gateway set", __c4ix_sys(K_NETCTL, 5, 0, 0));
    raw("the seat taken", __c4ix_sys(K_CRED, 6, 1000, 0));
}

// PID, WHOSE: signalled, reniced, pinned, given an fd, looked into
static void at_task(char *whose, int pid) {
    printf("%s: -- %s\n", me, whose);
    said("kill 0", kill(pid, 0));
    raw("nice asked", __c4ix_sys(K_NICE, pid, 99, 0));
    raw("pinned", __c4ix_sys(K_AFFINITY, pid, 1, 0));
    raw("given an fd", __c4ix_sys(K_FDGIVE, pid, 0, 9) == 9);
    said("open /proc/N/stat", try_open(pr(pid, "stat")));
    said("opendir /proc/N", try_dir(pr(pid, "")));
    said("opendir /proc/N/fd", try_dir(pr(pid, "fd")));
    said("readlink /proc/N/exe", try_link(pr(pid, "exe")));
    said("readlink /proc/N/cwd", try_link(pr(pid, "cwd")));
    said("readlink /proc/N/fd/1", try_link(pr(pid, "fd/1")));
    said("kill SIGTERM", kill(pid, SIGTERM));
}

static void user(int root, int rwait, int bob) {
    int own, suid, m, s, fd;
    char path[200];
    roots();
    sprintf(path, "%s/suid", dir);
    at_task("root's task", root);
    at_task("bob's task", bob);
    raw("Ctrl-C for root's wait", __c4ix_sys(K_INTR, rwait, 0, 0));
    said("killpg root's", killpg(getpgid(root), SIGTERM));
    said("kill of no task", kill(99999, SIGTERM));
    raw("root's reniced", __c4ix_sys(K_NICE, root, 5, 0));
    // her own
    own = hold(self, -1, 0);
    uids(own);
    raw("her own at nice 5", __c4ix_sys(K_NICE, own, 5, 0));
    raw("... back at 0", __c4ix_sys(K_NICE, own, 0, 0));
    raw("herself at -5", __c4ix_sys(K_NICE, 0, -5, 0));
    at_task("her own task", own);
    raw("her own ended by", ended(own));
    // a setuid program she started: hers to stop, not to look into
    suid = hold(path, -1, 0);
    at_task("her setuid root task", suid);
    raw("the setuid one ended by", ended(suid));
    // ports, sockets
    said("bind port 80", try_bind(80));
    said("bind port 8080", try_bind(8080));
    s = socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP);
    said("a ping socket", s);
    if (s >= 0) close(s);
    // the host's drives: the store's files are root's, what a drive is anyone's
    raw("open 1:c4ix-persist.tar", __c4ix_sys(K_OPEN, (int)"1:c4ix-persist.tar", 0, 0));
    raw("open b:c4ix-persist.tar", __c4ix_sys(K_OPEN, (int)"b:c4ix-persist.tar", 0, 0));
    raw("open 1:.c4pc-drive refused", __c4ix_sys(K_OPEN, (int)"1:.c4pc-drive", 0, 0) == -13);
    raw("the display taken", __c4ix_sys(K_DISPLAY, 0, 0, 0));
    sync();
    // a terminal of her own, and root's tasks not its foreground
    if (openpty(&m, &s, 0, 0, 0) < 0) { said("openpty", -1); return; }
    said("setsid", setsid());
    said("the terminal hers", ioctl(s, TIOCSCTTY, 0));
    said("tcsetpgrp to root's group", tcsetpgrp(s, getpgid(root)));
    said("tcsetpgrp to her own", tcsetpgrp(s, getpgrp()));
}

static void copy_suid() {
    char buf[4096], path[200];
    int in, out, n;
    mkdir(dir, 0755);
    sprintf(path, "%s/suid", dir);
    if ((in = open(self, O_RDONLY)) < 0 || (out = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0700)) < 0) { printf("root: cannot copy\n"); return; }
    while ((n = read(in, buf, 4096)) > 0) write(out, buf, n);
    close(in); close(out);
    chmod(path, 04755);
}

// where a hold's memory is, by a pipe, and whether it may be mapped here
static void mapped(char *what, char *path) {
    char *a[4], fdn[8];
    int p[2], pid, va;
    long r;
    pipe(p);
    sprintf(fdn, "%d", p[1]);
    a[0] = path; a[1] = "hold"; a[2] = fdn; a[3] = 0;
    pid = start(path, a, -1, 0);
    close(p[1]);
    va = 0;
    read(p[0], (char *)&va, sizeof(int));
    close(p[0]);
    // (an address, mapped: said as 0; -1 refused)
    r = __c4ix_sys(K_MAPFROM, va, 64, 0);
    raw(what, r == 0 - 1 ? 0 - 1 : r ? 0 : 0 - 2);
    stop(pid);
}
// page 0's word at ADDR read by a child as UID, which first, as root, asks
// for the devices (ASK): 0 read, or the signal that ended it
static int peek(int addr, int uid, int ask) {
    char *a[5], an[12], un[12];
    sprintf(an, "%d", addr); sprintf(un, "%d", uid);
    a[0] = self; a[1] = ask ? "peekdev" : "peek"; a[2] = an; a[3] = un; a[4] = 0;
    return ended(start(self, a, -1, 0)) != 0;
}

int main(int argc, char **argv) {
    char *a[8], n1[12], n2[12], n3[12];
    int root, rwait, bob, st, w[128], *p;
    if (argc >= 2 && !strcmp(argv[1], "hold")) {
        if (argc > 2) {
            p = (int *)malloc(64);
            p[0] = 1234;
            st = (int)p;
            write(atoi(argv[2]), (char *)&st, sizeof(int));
            close(atoi(argv[2]));
        }
        sleep(600);
        return 0;
    }
    if (argc >= 2 && !strcmp(argv[1], "wait")) { ended(hold(self, -1, 0)); return 0; }
    if (argc >= 4 && (!strcmp(argv[1], "peek") || !strcmp(argv[1], "peekdev"))) {
        if (argv[1][4]) __c4ix_sys(K_IOPERM, 2, 0, 0);
        if (atoi(argv[3])) setresuid(atoi(argv[3]), atoi(argv[3]), atoi(argv[3]));
        st = *(int *)atoi(argv[2]);
        return 0;
    }
    if (argc >= 2 && !strcmp(argv[1], "seat")) {
        me = "alice";
        raw("the display taken, the seat hers", __c4ix_sys(K_DISPLAY, 0, 0, 0));
        __c4ix_sys(K_DISPLAY, 3, 0, 0);
        return 0;
    }
    if (argc >= 6 && !strcmp(argv[1], "user")) {
        me = "alice"; dir = argv[2];
        user(atoi(argv[3]), atoi(argv[4]), atoi(argv[5]));
        return 0;
    }
    if (argc >= 2 && !strcmp(argv[1], "disk")) {
        me = getuid() ? "alice" : "root";
        raw("a sector of hd0 read", __c4ix_sys(K_BLKIO, 0, 2, (int)w));
        if (!getuid()) { a[0] = self; a[1] = "disk"; a[2] = 0; ended(start(self, a, 1000, alice_g)); }
        return 0;
    }
    if (argc >= 3 && !strcmp(argv[1], "as")) {
        sprintf(pb, "/bin/%s", argv[2]);
        return ended(start(pb, argv + 2, 1000, alice_g)) != 0;
    }
    if (argc >= 3 && !strcmp(argv[1], "mapuser")) {
        me = "alice"; dir = argv[2];
        mapped("her own task's memory mapped", self);
        sprintf(pb, "%s/suid", dir);
        mapped("her setuid task's", strdup(pb));
        return 0;
    }
    if (argc >= 3 && !strcmp(argv[1], "mmu")) {
        me = "mmu"; dir = argv[2];
        copy_suid();
        a[0] = self; a[1] = "mapuser"; a[2] = dir; a[3] = 0;
        ended(start(self, a, 1000, alice_g));
        raw("root, the disks' registers asked for: ended", peek(392, 0, 1));
        raw("... and then user 1000: ended", peek(392, 1000, 1));
        raw("user 1000, the display's: ended", peek(1024, 1000, 0));
        __c4ix_sys(K_CRED, 6, 1000, 0);
        raw("... the seat theirs: ended", peek(1024, 1000, 0));
        __c4ix_sys(K_CRED, 6, 0, 0);
        return 0;
    }
    if (argc != 2) { fprintf(stderr, "usage: privtest DIR\n"); return 2; }
    dir = argv[1];
    me = "root";
    printf("privtest: start\n");
    copy_suid();
    root = hold(self, -1, 0);
    a[0] = self; a[1] = "wait"; a[2] = 0;
    rwait = start(self, a, -1, 0);
    bob = hold(self, 1001, bob_g);
    sleep(1);
    sprintf(n1, "%d", root); sprintf(n2, "%d", rwait); sprintf(n3, "%d", bob);
    a[0] = self; a[1] = "user"; a[2] = dir; a[3] = n1; a[4] = n2; a[5] = n3; a[6] = 0;
    raw("alice's turn", ended(start(self, a, 1000, alice_g)));
    // root: the same, which work
    said("root's task still there", kill(root, 0));
    said("bob's task still there", kill(bob, 0));
    raw("whose the seat is", __c4ix_sys(K_CRED, 6, -1, 0));
    __c4ix_sys(K_CRED, 6, 1000, 0);
    a[1] = "seat"; a[2] = 0;
    ended(start(self, a, 1000, alice_g));
    __c4ix_sys(K_CRED, 6, 0, 0);
    raw("ioperm", __c4ix_sys(K_IOPERM, 2, 0, 0));
    __c4ix_sys(K_IOPERM, 0, 0, 0);
    raw("lazyfile", __c4ix_sys(K_LAZYFILE, (int)"/tmp/lazy", (int)"c4ix-passwd", 10));
    unlink("/tmp/lazy");
    gethostname(pb, 70);
    said("sethostname", sethostname(pb, strlen(pb)));
    raw("the gateway set", __c4ix_sys(K_NETCTL, 5, 167772418, 0));
    __c4ix_sys(K_NETCTL, 0, (int)w, 24);
    raw("... and said back", w[21] == 167772418);
    __c4ix_sys(K_NETCTL, 5, 0, 0);
    said("bind port 80", try_bind(80));
    raw("itself at -5", __c4ix_sys(K_NICE, 0, -5, 0));
    raw("... and back", __c4ix_sys(K_NICE, 0, 0, 0));
    raw("open 1:c4ix-persist.tar refused", __c4ix_sys(K_OPEN, (int)"1:c4ix-persist.tar", 0, 0) == -13);
    at_task("bob's task", bob);
    raw("bob's ended by", ended(bob));
    raw("Ctrl-C for its own wait", __c4ix_sys(K_INTR, rwait, 0, 0));
    ended(rwait);
    stop(root);
    printf("privtest: done\n");
    return 0;
}
