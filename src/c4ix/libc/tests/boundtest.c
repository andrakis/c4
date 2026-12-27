// boundtest -- what a program may not do with the numbers it hands the
// kernel (docs/c4ix-users.md, "The boundary"). Root makes the files and a
// child of its own; then alice (1000, this program again by vfork and
// execv, as permtest's users are) tries, with the MMU, every call that
// takes a pointer with pointers that are not hers, lengths below zero and
// lengths that wrap, printf's %s and precision, C4KE's calls, a signal's
// frame, vfork's, damaged programs, somebody else's child and terminal;
// then root looks whether anything changed. Every line says what it
// checks; compared with boundtest.txt (src/c4pc/tests/test-c4ix-bound.sh: 32 and
// 64 bits).
//
//   boundtest DIR            the test, as root
//   boundtest user DIR PID [PART]   alice's turn, root's child PID; one part
//   boundtest hold           root's child: ends with 42 when its pipe closes
//   boundtest race [MS]      as root: alice's threads change what a call was
//                            given while it runs (two processors or more)

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <pty.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <grp.h>

int __c4ix_sys(int num, int a, int b, int c);
int op_printf(char *f, int v, int *n);         // boundops.c: the VM's own opcodes
void op_adjust_spin(int words);
void op_adjust_puts(int words);
int op_vfork_at(int bp);
void op_free(int p);

enum { K_WRITE = 200, K_READ = 201, K_OPEN = 202, K_SPAWN = 206, K_WAIT = 207, K_SBRK = 208, K_PIPE = 212, K_TASKINFO = 214,
       K_CHDIR = 215, K_MKDIR = 216, K_GETCWD = 217, K_READDIR = 218, K_STAT = 224, K_UNLINK = 225, K_RENAME = 226,
       K_CPUSTAT = 229, K_EVWAIT = 230, K_EXECVE = 233, K_WAITPID = 234, K_FSTAT = 236, K_LINK = 237, K_ENVIRON = 239,
       K_STATFS = 251, K_CHMOD = 253, K_LSEEK64 = 256, K_SENDTO = 260, K_RECVFROM = 261, K_NETCTL = 262, K_ACCEPT = 265,
       K_POLL = 267, K_FUTEX = 268, K_FCNTL = 269, K_SOCKINFO = 270, K_ALARM = 271, K_READLINK = 272, K_CHROOT = 276,
       K_HOSTNAME = 277, K_GETRANDOM = 278, K_CLOCK = 279, K_TTY = 281, K_TASKARGS = 282, K_SYMLINK = 284, K_LSTAT = 285,
       K_REALPATH = 286, K_UTIME = 287, K_FDPATH = 290, K_MKNOD = 291, K_CRED = 300, K_ACCESS = 301, K_MMAN = 302,
       C_SYMBOL = 128, C_AWAIT = 133, C_EXPORT_UPDATE = 135, C_START = 138, C_NAME = 150,
       C_PUT = 156, C_GET = 157, C_UNLINK = 158 };
enum { W = sizeof(int), NBAD = 8, BLOCK = 12288 };

char *self = "/bin/boundtest";
char *dir;
char *me;
char pb[256];
int rec[64];
char buf[4096];
static int alice_g[1] = { 1000 };
int bad[NBAD];             // addresses that are not alice's; the last is her own code, not to be written
int nread, nwrite;         // how many of them for a read, and for a write
int edge;                  // the last 4 bytes of a block with nothing after it
int fd_file, fd_udp, fd_tcp, fd_pty, fd_pipe, holdpid;
int refused, asked;

static char *ename(int e) {
    static char other[24];
    if (e == EBADF) return "EBADF";
    if (e == EACCES) return "EACCES";
    if (e == EPERM) return "EPERM";
    if (e == ENOENT) return "ENOENT";
    if (e == EINVAL) return "EINVAL";
    if (e == EFAULT) return "EFAULT";
    if (e == ECHILD) return "ECHILD";
    sprintf(other, "errno %d", e);
    return other;
}
static char *at(char *name) { sprintf(pb, "%s/%s", dir, name); return pb; }
static void say(char *what, int n) { printf("%s: %s: %d\n", me, what, n); fflush(stdout); }
static void says(char *what, char *s) { printf("%s: %s: %s\n", me, what, s); fflush(stdout); }

// PROG run with A as user UID (-1: as it is): its wait status
static int run(char *prog, char **a, int uid) {
    int pid, st;
    fflush(stdout);
    st = 0;
    if (!(pid = vfork())) {
        if (uid >= 0) { setgroups(1, alice_g); setresgid(uid, uid, uid); setresuid(uid, uid, uid); }
        execv(prog, a);
        _exit(77);
    }
    if (pid < 0) return -1;
    waitpid(pid, &st, 0);
    return st;
}
static int ended(int st) { return WIFSIGNALED(st) ? -WTERMSIG(st) : WEXITSTATUS(st); }

// ---- pointers ----

static void badmake() {
    int a, b, c;
    nread = 0;
    bad[nread++] = 64;                  // page 0, the machine's registers
    bad[nread++] = 0x10000;             // the kernel's image
    bad[nread++] = 0x300000;            // its heap
    bad[nread++] = -16;                 // the end of everything
    bad[nread++] = 0x7ffffff0;
    a = __c4ix_sys(K_SBRK, BLOCK, 0, 0); b = __c4ix_sys(K_SBRK, BLOCK, 0, 0); c = __c4ix_sys(K_SBRK, BLOCK, 0, 0);
    memset((char *)a, 1, BLOCK); memset((char *)b, 1, BLOCK); memset((char *)c, 1, BLOCK);
    op_free(b);
    bad[nread++] = b + 4096;            // memory given back
    edge = b - 4;
    if (b != a + BLOCK) says("three blocks in a row", "no");
    nwrite = nread;
    bad[nwrite++] = (int)&badmake & ~(W - 1);   // her own code, read-only
}

// call NUM with A, B, C, the Ith of them each bad address in turn: all
// must be refused. WR: the kernel would write there
static void ptr(char *name, int num, int a, int b, int c, int i, int wr) {
    int k, r, n;
    n = wr ? nwrite : nread;
    k = 0;
    while (k < n) {
        r = __c4ix_sys(num, i == 0 ? bad[k] : a, i == 1 ? bad[k] : b, i == 2 ? bad[k] : c);
        ++asked;
        if (r < 0 || (num < 200 && r == 0)) ++refused;
        else { printf("%s: %s, argument %d, bad address %d: %d\n", me, name, i, k, r); fflush(stdout); }
        ++k;
    }
}
// ... and the Nth word of REC, which B points at
static void ptrin(char *name, int num, int a, int n, int wr) {
    int k, r, was;
    was = rec[n];
    k = 0;
    while (k < (wr ? nwrite : nread)) {
        rec[n] = bad[k];
        r = __c4ix_sys(num, a, (int)rec, 0);
        ++asked;
        if (r < 0 || (num < 200 && r == 0)) ++refused;
        else { printf("%s: %s, its record's word %d, bad address %d: %d\n", me, name, n, k, r); fflush(stdout); }
        ++k;
    }
    rec[n] = was;
}

// mmap's calls over what is not her maps (src/c4ix/mmap.c): the kernel's
// memory, memory given back, her own code, her stack, her heap -- a fixed
// map there, or an unmap, a protect, a sync or an advice of it: each refused,
// and nothing of hers changed (she runs on)
static void maps() {
    int w[6], k, op, n, no, r, at[8], na;
    char *p;
    na = 0;
    k = 0;
    while (k < nwrite && na < 6) { at[na++] = bad[k] & ~4095; ++k; }
    at[na++] = (int)&k & ~4095;                     // her stack
    at[na++] = edge & ~4095;                        // her heap (sbrk's blocks)
    n = 0; no = 0;
    op = 0;
    while (op < 5) {
        k = 0;
        while (k < na) {
            w[0] = at[k]; w[1] = 4096; w[2] = op == 3 ? 4 : op == 4 ? 4 : 3;
            w[3] = op == 0 ? 2 | 16 | 32 : 0; w[4] = -1; w[5] = 0;
            r = __c4ix_sys(K_MMAN, op, (int)w, 0);
            ++n;
            if (r < 0) ++no;
            else { printf("%s: mmap's operation %d over address %d: %d\n", me, op, k, r); fflush(stdout); }
            ++k;
        }
        ++op;
    }
    printf("%s: mmap's calls over what is not her maps: %d of %d refused\n", me, no, n);
    // ... and a map of her own after them, which works
    w[0] = 0; w[1] = 8192; w[2] = 3; w[3] = 2 | 32; w[4] = -1; w[5] = 0;
    p = (char *)__c4ix_sys(K_MMAN, 0, (int)w, 0);
    if ((int)p < 0 && (int)p > -4096) says("a map of her own after them", "refused");
    else {
        p[0] = 1; p[8191] = 2;
        // free() of a map does nothing: it is mmap.c's, not the heap's
        op_free((int)p);
        p[4096] = 3;
        w[0] = (int)p;
        says("a map of her own after them", p[0] == 1 && p[8191] == 2 && p[4096] == 3 && __c4ix_sys(K_MMAN, 1, (int)w, 0) == 0 ?
            "made, used, free() of it nothing, unmapped" : "not as it should be");
    }
}

static void pointers() {
    char *vec[3];
    int k, r, pid, st;
    asked = 0; refused = 0;
    ptr("write", K_WRITE, fd_file, 0, 8, 1, 0);
    ptr("read", K_READ, fd_file, 0, 8, 1, 1);
    ptr("open", K_OPEN, 0, 0, 0, 0, 0);
    ptr("pipe", K_PIPE, 0, 0, 0, 0, 1);
    ptr("taskinfo", K_TASKINFO, 0, 0, 0, 1, 1);
    ptr("chdir", K_CHDIR, 0, 0, 0, 0, 0);
    ptr("mkdir", K_MKDIR, 0, 0, 0, 0, 0);
    ptr("getcwd", K_GETCWD, 0, 64, 0, 0, 1);
    ptr("readdir", K_READDIR, 0, 0, (int)buf, 0, 0);
    ptr("readdir", K_READDIR, (int)"/", 0, 0, 2, 1);
    ptr("stat", K_STAT, 0, (int)buf, 4, 0, 0);
    ptr("stat", K_STAT, (int)"/", 0, 4, 1, 1);
    ptr("fstat", K_FSTAT, fd_file, 0, 4, 1, 1);
    ptr("lstat", K_LSTAT, 0, (int)buf, 4, 0, 0);
    ptr("lstat", K_LSTAT, (int)"/", 0, 4, 1, 1);
    ptr("unlink", K_UNLINK, 0, 0, 0, 0, 0);
    ptr("rename", K_RENAME, 0, (int)"/tmp/x", 0, 0, 0);
    ptr("rename", K_RENAME, (int)dir, 0, 0, 1, 0);
    ptr("link", K_LINK, 0, (int)"/tmp/x", 0, 0, 0);
    ptr("link", K_LINK, (int)dir, 0, 0, 1, 0);
    ptr("symlink", K_SYMLINK, 0, (int)"/tmp/x", 0, 0, 0);
    ptr("symlink", K_SYMLINK, (int)dir, 0, 0, 1, 0);
    ptr("readlink", K_READLINK, 0, (int)buf, 8, 0, 0);
    ptr("readlink", K_READLINK, (int)"/proc/self/exe", 0, 8, 1, 1);
    ptr("realpath", K_REALPATH, 0, (int)buf, 64, 0, 0);
    ptr("realpath", K_REALPATH, (int)"/", 0, 64, 1, 1);
    ptr("chmod", K_CHMOD, 0, 0, 0, 0, 0);
    ptr("access", K_ACCESS, 0, 4, 0, 0, 0);
    ptr("chroot", K_CHROOT, 0, 0, 0, 0, 0);
    ptr("mknod", K_MKNOD, 0, 4096 | 0644, 0, 0, 0);
    ptr("utime", K_UTIME, 0, (int)rec, 0, 0, 0);
    ptr("utime", K_UTIME, (int)dir, 0, 0, 1, 0);
    ptr("fdpath", K_FDPATH, fd_file, 0, 64, 1, 1);
    ptr("cpustat", K_CPUSTAT, 0, (int)buf, 1, 0, 1);
    ptr("cpustat", K_CPUSTAT, (int)buf, 0, 1, 1, 1);
    ptr("evwait", K_EVWAIT, 0, 0, 0, 1, 0);
    ptr("environ", K_ENVIRON, 1, 0, 0, 1, 0);
    ptr("statfs", K_STATFS, 0, (int)buf, 0, 0, 0);
    ptr("statfs", K_STATFS, (int)"/", 0, 0, 1, 1);
    ptr("lseek64", K_LSEEK64, fd_file, 0, 0, 1, 1);
    ptr("netctl", K_NETCTL, 0, 0, 4, 1, 1);
    ptr("sendto", K_SENDTO, fd_udp, 0, 0, 1, 0);
    rec[0] = (int)buf; rec[1] = 8; rec[2] = 0x7f000001; rec[3] = 9; rec[4] = -1;
    ptrin("sendto", K_SENDTO, fd_udp, 0, 0);
    ptr("recvfrom", K_RECVFROM, fd_udp, 0, 0, 1, 1);
    ptrin("recvfrom", K_RECVFROM, fd_udp, 0, 1);
    ptr("accept", K_ACCEPT, fd_tcp, 0, 0, 1, 1);
    ptr("sockinfo", K_SOCKINFO, fd_udp, 0, 0, 2, 1);
    ptr("poll", K_POLL, 0, 1, 0, 0, 1);
    ptr("futex", K_FUTEX, 1, 0, 12345, 1, 0);
    ptr("fcntl", K_FCNTL, fd_file, 5, 0, 2, 1);
    ptr("alarm", K_ALARM, 0, 0, 0, 2, 1);
    ptr("hostname", K_HOSTNAME, 0, 0, 64, 1, 1);
    ptr("getrandom", K_GETRANDOM, 0, 8, 0, 0, 1);
    ptr("clock", K_CLOCK, 1, 0, 0, 1, 1);
    ptr("tcgetattr", K_TTY, 1, fd_pty, 0, 2, 1);
    ptr("tcsetattr", K_TTY, 2, fd_pty, 0, 2, 0);
    ptr("taskargs", K_TASKARGS, getpid(), 0, 64, 1, 1);
    ptr("cred, get", K_CRED, 1, 0, 0, 1, 1);
    ptr("cred, setresuid", K_CRED, 2, 0, 0, 1, 0);
    ptr("cred, getgroups", K_CRED, 4, 0, 32, 1, 1);
    // mmap's record (src/c4ix/mmap.c): each operation's
    k = 0;
    while (k < 5) { ptr("mman", K_MMAN, k, 0, 0, 1, 0); ++k; }
    // a program's name, its arguments, and each of them
    ptr("spawn", K_SPAWN, 0, 0, 0, 0, 0);
    ptr("spawn", K_SPAWN, (int)"/bin/uhello", 1, 0, 2, 0);
    ptr("execve", K_EXECVE, 0, 0, 0, 0, 0);
    ptr("execve", K_EXECVE, (int)"/bin/uhello", 0, 0, 1, 0);
    ptr("execve", K_EXECVE, (int)"/bin/uhello", 0, 0, 2, 0);
    rec[0] = (int)"uhello"; rec[1] = 0; rec[2] = 0;
    k = 0;
    while (k < nread) {
        rec[1] = bad[k];
        r = __c4ix_sys(K_SPAWN, (int)"/bin/uhello", 2, (int)rec);
        asked = asked + 2;
        if (r < 0) ++refused; else printf("%s: spawn, an argument at bad address %d: %d\n", me, k, r);
        r = __c4ix_sys(K_EXECVE, (int)"/bin/uhello", (int)rec, 0);
        if (r < 0) ++refused; else printf("%s: execve, an argument at bad address %d: %d\n", me, k, r);
        fflush(stdout);
        ++k;
    }
    printf("%s: %d bad pointers in the system's calls: %d refused\n", me, asked, refused);
    // a block's last bytes: what fits is hers, what does not is not
    say("a write of 4 from a block's last 4 bytes", __c4ix_sys(K_WRITE, fd_file, edge, 4));
    say("... of 8", __c4ix_sys(K_WRITE, fd_file, edge, 8));
    say("... a read of 8", __c4ix_sys(K_READ, fd_file, edge, 8));
    memset((char *)edge, '/', 4);
    say("... a path that runs off it", __c4ix_sys(K_CHDIR, edge, 0, 0));
}

static void lengths() {
    int big;
    big = 1 << (W * 8 - 2);               // a count whose words are no bytes at all, or a few
    write(fd_pipe, "pipe", 4);
    lseek(fd_file, 4, SEEK_SET);
    asked = 0; refused = 0;
    say("read of -1, a file", __c4ix_sys(K_READ, fd_file, (int)buf, -1));
    say("write of -1, a file", __c4ix_sys(K_WRITE, fd_file, (int)buf, -1));
    say("... its position", lseek(fd_file, 0, SEEK_CUR));
    say("write of -4 to a pipe", __c4ix_sys(K_WRITE, fd_pipe, (int)buf, -4));
    say("getcwd of -1 at 64", __c4ix_sys(K_GETCWD, 64, -1, 0));
    say("getcwd of 0 at 64", __c4ix_sys(K_GETCWD, 64, 0, 0));
    say("stat of -1 words at 64", __c4ix_sys(K_STAT, (int)"/", 64, -1));
    say("stat of words that wrap, at 64", __c4ix_sys(K_STAT, (int)"/", 64, big));
    say("fstat of words that wrap, at 64", __c4ix_sys(K_FSTAT, fd_file, 64, big + 1));
    say("lstat of -1 words at 64", __c4ix_sys(K_LSTAT, (int)"/", 64, -1));
    say("cpustat of -1 tasks at 64", __c4ix_sys(K_CPUSTAT, (int)buf, 64, -1));
    say("cpustat of tasks that wrap, at 64", __c4ix_sys(K_CPUSTAT, (int)buf, 64, big));
    say("netctl of -1 words at 64", __c4ix_sys(K_NETCTL, 0, 64, -1));
    say("netctl of words that wrap, at 64", __c4ix_sys(K_NETCTL, 3, 64, big));
    say("hostname of -1 at 64", __c4ix_sys(K_HOSTNAME, 0, 64, -1));
    say("getrandom of -1 at 64", __c4ix_sys(K_GETRANDOM, 64, -1, 0));
    say("taskargs of -1 at 64", __c4ix_sys(K_TASKARGS, getpid(), 64, -1));
    say("poll of -1 at 64", __c4ix_sys(K_POLL, 64, -1, 0));
    rec[0] = 64; rec[1] = -1; rec[2] = 0x7f000001; rec[3] = 9; rec[4] = -1;
    say("sendto of -1 at 64", __c4ix_sys(K_SENDTO, fd_udp, (int)rec, 0));
    say("recvfrom of -1 at 64", __c4ix_sys(K_RECVFROM, fd_udp, (int)rec, 0));
}

// ---- the PRTF opcode ----

static void prtf(char *what, char *f, int v) {
    int n, fd, r, k, odd;
    fflush(stdout);
    fd = open(at("prtf"), O_RDWR | O_CREAT | O_TRUNC, 0600);
    dup2(fd, 1);
    n = op_printf(f, v, &r);
    dup2(9, 1);
    lseek(fd, 0, SEEK_SET);
    memset(buf, 0, 4096);
    k = read(fd, buf, 4095);
    close(fd);
    // a long run of one character is said, not shown
    if (k > 40) {
        odd = 0; r = 0;
        while (r < k - 2) { if (buf[r] != '0' && buf[r] != ' ') ++odd; ++r; }
        printf("%s: printf, %s: %d, %d written, %d of them not the padding's, its end %s\n", me, what, n, k, odd, buf + k - 2);
    } else printf("%s: printf, %s: %d, <%s>\n", me, what, n, buf);
    fflush(stdout);
}
static void formats() {
    char *s;
    int k;
    dup2(1, 9);
    s = (char *)__c4ix_sys(K_SBRK, 4096, 0, 0);
    prtf("%d", "%d|", 7);
    prtf("%.12d", "%.12d|", -7);
    prtf("%.60d", "%.60d|", 7);
    prtf("%.600d", "%.600d|", 7);
    prtf("%600.500x", "%600.500x|", 7);
    prtf("%s of hers", "%s|", (int)"hers");
    prtf("%.3s of bytes with no end", "%.3s|", (int)memcpy((char *)edge, "abcd", 4));
    k = 0;
    while (k < nread) { sprintf(pb + 200, "%%s of bad address %d", k); prtf(pb + 200, "%s|", bad[k]); ++k; }
    prtf("%.8s of bad address 1", "%.8s|", bad[1]);
    close(9);
}

// ---- C4KE's calls ----

static void c4ke() {
    char *vec[2];
    int fd, r, k;
    asked = 0; refused = 0;
    ptr("request_symbol", C_SYMBOL, 0, 0, 0, 0, 0);
    ptr("tasks_export_update", C_EXPORT_UPDATE, 0, 0, 0, 0, 1);
    ptr("start_c4r", C_START, 1, 0, 0, 1, 0);
    vec[1] = 0;
    k = 0;
    while (k < nread) {
        vec[0] = (char *)bad[k];
        ++asked;
        if ((r = __c4ix_sys(C_START, 1, (int)vec, 0)) <= 0) ++refused; else printf("%s: start_c4r, its name at bad address %d: started\n", me, k);
        vec[0] = "/bin/uhello";
        ++asked;
        if ((r = __c4ix_sys(C_START, 1, (int)vec, bad[k])) <= 0) ++refused; else printf("%s: start_c4r, its label at bad address %d: started\n", me, k);
        ++k;
    }
    ptr("vfs_put", C_PUT, 0, (int)buf, 4, 0, 0);
    ptr("vfs_put", C_PUT, (int)"put", 0, 4, 1, 0);
    ptr("vfs_get", C_GET, 0, 0, 0, 0, 0);
    ptr("vfs_unlink", C_UNLINK, 0, 0, 0, 0, 0);
    printf("%s: %d bad pointers in C4KE's: %d refused\n", me, asked, refused);
    // a task's name is anyone's to read: not a way to read the kernel by
    __c4ix_sys(C_NAME, (int)"alices", 0, 0);
    k = 0; r = 0;
    while (k < nread) {
        __c4ix_sys(C_NAME, bad[k], 0, 0);
        fd = 0;
        while (__c4ix_sys(K_TASKINFO, fd, (int)rec, 0) > 0 && rec[0] != getpid()) ++fd;
        if (rec[0] != getpid() || strcmp((char *)(rec + 8), "alices")) { ++r; __c4ix_sys(C_NAME, (int)"alices", 0, 0); }
        ++k;
    }
    say("her name set from a bad address", r);
    say("vfs_put over root's 0644 file", __c4ix_sys(C_PUT, (int)at("rootfile"), (int)"mine", 4));
    say("vfs_put to a file of her own", __c4ix_sys(C_PUT, (int)at("hers"), (int)"mine", 4));
    say("await_pid of root's child", __c4ix_sys(C_AWAIT, holdpid, 0, 0));
}

// ---- tasks, terminals ----

static void tasks() {
    struct stat st;
    char *n;
    int m, s, fd, stt;
    say("wait for root's child", __c4ix_sys(K_WAIT, holdpid, 0, 0));
    m = waitpid(holdpid, &stt, 0);
    says("waitpid for it", m < 0 ? ename(errno) : "reaped");
    if (openpty(&m, &s, 0, 0, 0) < 0) { says("a terminal", "none"); return; }
    n = ttyname(s);
    stat(n, &st);
    printf("%s: her terminal: mode %o, owner %d\n", me, st.st_mode & 07777, st.st_uid); fflush(stdout);
    fd = open(n, O_RDWR);
    says("... opened by its name", fd < 0 ? ename(errno) : "ok");
    if (fd >= 0) close(fd);
    close(m); close(s);
    // root's, whose number is in DIR/pts
    fd = open(at("pts"), O_RDONLY);
    memset(buf, 0, 64); read(fd, buf, 63); close(fd);
    fd = open(buf, O_RDWR); says("root's terminal, opened for both", fd < 0 ? ename(errno) : "ok");
    fd = open(buf, O_RDONLY); says("... to read", fd < 0 ? ename(errno) : "ok");
    fd = open(buf, O_WRONLY); says("... to write", fd < 0 ? ename(errno) : "ok");
}

// ---- memory that goes while the kernel looks at it ----

static int ring_at;
static void *ring_free(void *x) {
    usleep(50000);
    op_free(ring_at);
    return 0;
}
static void rings() {
    pthread_t t;
    int r;
    ring_at = __c4ix_sys(K_SBRK, BLOCK, 0, 0);
    memset((char *)ring_at, 0, BLOCK);
    pthread_create(&t, 0, ring_free, 0);
    r = __c4ix_sys(K_EVWAIT, 1000, ring_at, 0);
    pthread_join(t, 0);
    says("a window's events waited for, and their memory freed meanwhile", r < 0 ? "refused" : "woken");
}

// ---- frames the kernel builds or reads where the registers say ----

static int handler_data[8];

static void frames() {
    int pid, st, k, local, d, n;
    // a stack pointer in the kernel's memory, and an opcode there
    fflush(stdout);
    if (!(pid = fork())) { op_adjust_puts((0x20000 - (int)&local) / W); _exit(0); }
    waitpid(pid, &st, 0);
    say("puts with its stack in the kernel's memory: ended", ended(st));
    // ... and a signal, whose frame would go there; its handler's count of
    // locals below zero, so that the room it needs comes to nothing
    k = 0;
    while (k < 2) {
        fflush(stdout);
        if (!(pid = fork())) {
            handler_data[0] = 6;
            handler_data[1] = k ? -1000 : 4;
            __c4ix_sys(145, SIGUSR1, (int)handler_data, 0);       // C4KE's signal(): a handler anywhere
            // the second time, at the start of a block with nothing before it
            op_adjust_spin((k ? edge + 4 + BLOCK + 8 * W - (int)&local : 0x20000 - (int)&local) / W);
            _exit(0);
        }
        usleep(100000);
        kill(pid, SIGUSR1);
        waitpid(pid, &st, 0);
        say(k ? "... at a block's start, of fewer than no locals: ended" : "a signal with its stack in the kernel's memory: ended", ended(st));
        ++k;
    }
    // a handler that is not hers to read
    fflush(stdout);
    if (!(pid = fork())) {
        __c4ix_sys(145, SIGUSR1, 0x20000, 0);
        while (1) usleep(1000);
    }
    usleep(100000);
    kill(pid, SIGUSR1);
    waitpid(pid, &st, 0);
    say("a handler in the kernel's memory: ended", ended(st));
    // vfork's frame, and fork's, in the kernel's memory: no child
    k = 0; n = 0;
    while (k < nread) {
        fflush(stdout);
        if (!(pid = fork())) {
            d = op_vfork_at(bad[k]);
            if (d == 0) _exit(1);
            _exit(d < 0 ? 0 : 2);
        }
        waitpid(pid, &st, 0);
        if (ended(st)) { printf("%s: vfork from bad address %d: %d\n", me, k, ended(st)); ++n; }
        ++k;
    }
    say("vforks from a frame that is not hers", n);
}

// ---- programs the loader must refuse ----

char *img;
int imglen;
static int gw(int o) { int v; memcpy((char *)&v, img + o, W); return v; }
static void pw(int o, int v) { memcpy(img + o, (char *)&v, W); }

// the image as it is now, run: 77 if it would not load
static void loads(char *what) {
    char *a[2];
    char p[256];
    int fd, st, o, e;
    strcpy(p, at("image"));
    unlink(p);
    if ((fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0755)) < 0) { says(what, "not written"); return; }
    write(fd, img, imglen);
    close(fd);
    chmod(p, 0755);
    a[0] = p; a[1] = 0;
    fflush(stdout);
    o = dup(1); e = dup(2);
    fd = open("/dev/null", O_WRONLY); dup2(fd, 1); dup2(fd, 2); close(fd);
    st = run(p, a, -1);
    dup2(o, 1); close(o); dup2(e, 2); close(e);
    says(what, ended(st) == 77 ? "refused" : ended(st) < 0 ? "ended badly" : "ran");
}
static void with(char *what, int o, int v) {
    int was;
    was = gw(o);
    pw(o, v);
    loads(what);
    pw(o, was);
}
static void images() {
    int fd, n, h, codelen, datalen, npatch, nsym, pat, cs, ds, sy, k, t;
    img = malloc(400000);
    if ((fd = open("/bin/uhello", O_RDONLY)) < 0) { says("/bin/uhello", "not there"); return; }
    imglen = 0;
    while ((n = read(fd, img + imglen, 400000 - imglen)) > 0) imglen = imglen + n;
    close(fd);
    h = 13;                                             // the lengths' first word: entry
    codelen = gw(h + W); datalen = gw(h + 2 * W); npatch = gw(h + 3 * W); nsym = gw(h + 4 * W);
    pat = h + 8 * W + codelen * W + W + datalen + W;
    cs = pat + npatch * 3 * W + W;
    ds = cs + gw(h + 5 * W) * W + W;
    sy = ds + gw(h + 6 * W) * W + W;
    loads("a program as it was");
    with("code of -1 words", h + W, -1);
    with("data of -1 bytes", h + 2 * W, -1);
    with("memory of -8 bytes", 5, -8);
    with("memory of nearly a word's worth", 5, (1 << (W * 8 - 2)) - 1 + (1 << (W * 8 - 2)));
    with("a patch too many", h + 3 * W, npatch + 100000);
    with("-1 patches", h + 3 * W, -1);
    with("patches that wrap", h + 3 * W, 1 << (W * 8 - 2));
    with("symbols past the end", h + 4 * W, nsym + 100000);
    with("-1 symbols", h + 4 * W, -1);
    with("constructors past the end", h + 5 * W, 1000000);
    with("-1 constructors", h + 5 * W, -1);
    with("destructors that wrap", h + 6 * W, 1 << (W * 8 - 2));
    // a patch of each kind, its place outside what it patches: the first
    // made that kind, as there may be none
    t = gw(pat); k = -1;
    while (k >= -4) {
        pw(pat, k);
        sprintf(buf, "a patch of kind %d before its segment", k); with(buf, pat + W, -4096);
        sprintf(buf, "... just past it"); with(buf, pat + W, k > -3 ? codelen + 1 : 0x2000000);
        sprintf(buf, "... far past it"); with(buf, pat + W, 0x1000000);
        --k;
    }
    pw(pat, 0);
    with("a symbol's patch before the code", pat + W, -4096);
    with("... far past it", pat + W, 0x1000000);
    pw(pat, t);
    // a symbol's name longer than the file
    k = img[sy + 4 * W];
    n = nsym;
    pw(h + 4 * W, 1);
    imglen = sy + 5 * W;
    img[sy + 4 * W] = 255;
    loads("a symbol's name past the end");
    free(img);
}

static void user(char *part) {
    struct sockaddr_in sa;
    int p[2], s, m;
    me = "alice";
    badmake();
    fd_file = open(at("file"), O_RDWR | O_CREAT | O_TRUNC, 0644);
    write(fd_file, "0123456789", 10);
    fd_udp = socket(AF_INET, SOCK_DGRAM, 0);
    fd_tcp = socket(AF_INET, SOCK_STREAM, 0);
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET; sa.sin_port = htons(5555);
    bind(fd_tcp, (struct sockaddr *)&sa, sizeof(sa));
    listen(fd_tcp, 1);
    fcntl(fd_tcp, F_SETFL, O_NONBLOCK);
    openpty(&m, &fd_pty, 0, 0, 0);
    pipe(p); fd_pipe = p[1];
    if (!part || !strcmp(part, "pointers")) pointers();
    if (!part || !strcmp(part, "maps")) maps();
    if (!part || !strcmp(part, "lengths")) lengths();
    if (!part || !strcmp(part, "formats")) formats();
    if (!part || !strcmp(part, "images")) images();
    if (!part || !strcmp(part, "tasks")) tasks();
    if (!part || !strcmp(part, "frames")) frames();
    if (!part || !strcmp(part, "rings")) rings();
    if (!part || !strcmp(part, "c4ke")) c4ke();
}

// ---- two threads: what a call was given changed while it runs ----

static int rw[3];
static int racing;
static void *flip(void *x) {
    while (racing) { rw[1] = 0; rw[1] = 1000; rw[1] = 0; rw[1] = 1000; }
    return 0;
}
static void race(int ms) {
    pthread_t t;
    int n, k, won, odd;
    me = "race";
    rw[0] = 1000; rw[1] = 1000; rw[2] = 1000;
    racing = 1;
    if (pthread_create(&t, 0, flip, 0)) { says("a thread", "none"); return; }
    n = 0; k = 0; won = 0; odd = 0;
    while (n < ms * 40) {
        if (__c4ix_sys(K_CRED, 2, (int)rw, 0) < 0) ++odd;
        if (!geteuid()) { won = 1; break; }
        ++n;
    }
    racing = 0;
    pthread_join(t, 0);
    says("the ids changed under setresuid", odd && odd < n ? "they were" : "never: no race was run");
    says("... root by it", won ? "YES" : "no");
}

// ---- root ----

int main(int argc, char **argv) {
    char *a[6], num[16];
    int fd, p[2], pid, st, m, s, r;
    if (argc >= 4 && !strcmp(argv[1], "user")) {
        dir = argv[2]; holdpid = atoi(argv[3]);
        user(argc > 4 ? argv[4] : 0);
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "hold")) { read(8, buf, 1); return 42; }
    if (argc >= 2 && !strcmp(argv[1], "race")) {
        r = argc > 2 ? atoi(argv[2]) : 200;
        if (getuid()) { race(r); return 0; }
        sprintf(num, "%d", r);
        a[0] = self; a[1] = "race"; a[2] = num; a[3] = 0;
        return ended(run(self, a, 1000));
    }
    if (argc < 2) { fprintf(stderr, "usage: boundtest DIR [PART]\n"); return 2; }
    dir = argv[1];
    me = "root";
    printf("boundtest: start\n");
    mkdir(dir, 0777); chmod(dir, 0777);
    fd = open(at("rootfile"), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    write(fd, "root's\n", 7);
    close(fd);
    openpty(&m, &s, 0, 0, 0);
    fcntl(m, F_SETFD, FD_CLOEXEC); fcntl(s, F_SETFD, FD_CLOEXEC);
    fd = open(at("pts"), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    write(fd, ttyname(s), strlen(ttyname(s)));
    close(fd);
    pipe(p);
    fcntl(p[1], F_SETFD, FD_CLOEXEC);
    fflush(stdout);
    if (!(pid = vfork())) {
        dup2(p[0], 8);
        a[0] = self; a[1] = "hold"; a[2] = 0;
        execv(self, a);
        _exit(77);
    }
    close(p[0]);
    sprintf(num, "%d", pid);
    a[0] = self; a[1] = "user"; a[2] = dir; a[3] = num; a[4] = argc > 2 ? argv[2] : 0; a[5] = 0;
    say("alice's turn ended", ended(run(self, a, 1000)));
    close(p[1]);
    st = 0;
    r = waitpid(pid, &st, 0);
    say("root's own child, waited for", r == pid ? ended(st) : -1);
    memset(buf, 0, 64);
    fd = open(at("rootfile"), O_RDONLY); read(fd, buf, 63); close(fd);
    says("root's file", strcmp(buf, "root's\n") ? "CHANGED" : "as it was");
    printf("boundtest: done\n");
    return 0;
}
