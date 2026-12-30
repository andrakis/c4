// pipetest -- a pipe holds 64 KB (docs/c4ix-files.md, "Pipes"): a writer
// ahead of its reader waits for room, one with O_NONBLOCK is told EAGAIN,
// one with no reader left EPIPE, and a write of PIPE_BUF bytes or fewer goes
// in whole, never mixed with another writer's. Its output is compared with
// pipetest.txt (src/c4pc/tests/test-c4ix-pipe.sh), which is what it prints under
// Linux (gcc -o pipetest pipetest.c; ./pipetest /tmp): every line says what
// it checks.
//
//   pipetest DIR          the test, its FIFO in DIR
//   pipetest DIR nofork   ... the cases that need a child left out (C4IX
//                         without the MMU has no fork): every line starting
//                         "slow:", "atomic:", "wait:" or "sigdfl:"
//
// SIGPIPE is ignored, so that a write says EPIPE; sigdfl's children set
// their own: SIGPIPE's and SIGALRM's defaults end the task, as POSIX has
// them (C4IX's since c4pc-sigdfl). Writes of 1024 and 10240 fill a Linux pipe's pages exactly, so
// its count of bytes is C4IX's. Before each fork stdout is flushed: the
// child has a copy of its buffer.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <poll.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/ioctl.h>
#include <sys/socket.h>

enum { CAP = 65536, ATOM = 4096, BIG = 524288, CHUNK = 10240, RECS = 64, PIECE = 1000 };
static char buf[131072];
static char rec[4096];
static char path[256];
char *tdir;
int forks = 1;

static char *ename(int e) {
    static char other[32];
    if (e == 0) return "no error";
    if (e == EAGAIN) return "EAGAIN";
    if (e == EPIPE) return "EPIPE";
    if (e == EBADF) return "EBADF";
    if (e == EINTR) return "EINTR";
    if (e == ENXIO) return "ENXIO";
    sprintf(other, "errno %d", e);
    return other;
}

static void nonblock(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK); }

// what poll says of writing FD now
static char *pollsay(int fd) {
    struct pollfd p;
    p.fd = fd;
    p.events = POLLOUT;
    p.revents = 0;
    if (poll(&p, 1, 0) < 0) return "poll failed";
    if (p.revents & POLLERR) return "POLLERR";
    return (p.revents & POLLOUT) ? "POLLOUT" : "no POLLOUT";
}

static int held(int fd) {
    int n;
    n = 0 - 1;
    if (ioctl(fd, FIONREAD, &n) < 0) return 0 - 1;
    return n;
}

// FD (O_NONBLOCK) written N at a time until a write is refused or falls
// short: the bytes taken, and in *ERR the refusal's errno (0: one fell short)
static int fill(int fd, int n, int *err) {
    int total, r;
    memset(buf, 'x', n);
    total = 0;
    *err = 0;
    while (total <= 4 * CAP) {
        r = write(fd, buf, n);
        if (r < 0) { *err = errno; return total; }
        total = total + r;
        if (r < n) return total;
    }
    return total;          // more than a pipe holds: no bound at all
}

// FD (O_NONBLOCK) read until it has nothing: the bytes
static int drain(int fd) {
    int total, r;
    total = 0;
    while ((r = read(fd, buf, sizeof(buf))) > 0) total = total + r;
    return total;
}

static void cap() {
    int p[2], got, e, r;
    if (pipe(p) < 0) { printf("cap: pipe: %s\n", ename(errno)); return; }
    nonblock(p[0]);
    nonblock(p[1]);
    got = fill(p[1], 1024, &e);
    printf("cap: an empty pipe takes %d bytes in writes of 1024, then %s\n", got, ename(e));
    printf("cap: full, poll says %s\n", pollsay(p[1]));
    printf("cap: FIONREAD says %d\n", held(p[0]));
    r = write(p[1], buf, 1);
    printf("cap: a write of 1 to it: %d %s\n", r, r < 0 ? ename(errno) : "");
    r = read(p[0], buf, ATOM);
    printf("cap: a read of %d takes %d\n", ATOM, r);
    printf("cap: then poll says %s\n", pollsay(p[1]));
    memset(buf, 'y', 2 * ATOM);
    r = write(p[1], buf, 2 * ATOM);
    printf("cap: a write of %d with %d of room takes %d\n", 2 * ATOM, ATOM, r);
    r = write(p[1], buf, ATOM);
    printf("cap: a write of %d then: %d %s\n", ATOM, r, r < 0 ? ename(errno) : "");
    printf("cap: drained, %d bytes\n", drain(p[0]));
    printf("cap: empty, poll says %s\n", pollsay(p[1]));
    close(p[0]);
    close(p[1]);
}

static void epipe() {
    int p[2], r;
    if (pipe(p) < 0) { printf("epipe: pipe: %s\n", ename(errno)); return; }
    close(p[0]);
    r = write(p[1], "x", 1);
    printf("epipe: a write with no reader: %d %s\n", r, r < 0 ? ename(errno) : "");
    printf("epipe: poll says %s\n", pollsay(p[1]));
    nonblock(p[1]);
    r = write(p[1], buf, 2 * ATOM);
    printf("epipe: with O_NONBLOCK too: %d %s\n", r, r < 0 ? ename(errno) : "");
    close(p[1]);
}

static void fifo() {
    int r, w, got, e;
    sprintf(path, "%s/pipetest.fifo", tdir);
    unlink(path);
    if (mkfifo(path, 420) < 0) { printf("fifo: mkfifo: %s\n", ename(errno)); return; }
    r = open(path, O_RDONLY | O_NONBLOCK);
    w = open(path, O_WRONLY | O_NONBLOCK);
    if (r < 0 || w < 0) { printf("fifo: open: %s\n", ename(errno)); return; }
    got = fill(w, 1024, &e);
    printf("fifo: takes %d bytes in writes of 1024, then %s\n", got, ename(e));
    printf("fifo: read back, %d bytes\n", drain(r));
    close(r);
    r = write(w, "x", 1);
    printf("fifo: its reader gone, a write: %d %s\n", r, r < 0 ? ename(errno) : "");
    close(w);
    unlink(path);
}

// A writer far ahead of a slow reader: BIG bytes in writes of CHUNK (more
// than PIPE_BUF, so each goes in as room comes), each wanted whole
static void slow() {
    int p[2], pid, st, i, j, k, r, bad, total, ok, n;
    if (pipe(p) < 0) { printf("slow: pipe: %s\n", ename(errno)); return; }
    fflush(stdout);
    if ((pid = fork()) == 0) {
        close(p[0]);
        bad = 0;
        i = 0;
        while (i < BIG) {
            k = BIG - i < CHUNK ? BIG - i : CHUNK;
            j = 0;
            while (j < k) { buf[j] = (i + j) % 251; ++j; }
            r = write(p[1], buf, k);
            if (r != k) bad = 1;
            i = i + k;
        }
        _exit(bad);
    }
    if (pid < 0) { printf("slow: fork: %s\n", ename(errno)); return; }
    close(p[1]);
    usleep(500000);
    printf("slow: the writer far ahead, the pipe holds %d\n", held(p[0]));
    total = 0;
    ok = 1;
    n = 0;
    while (1) {
        // the first reads small and slow, the rest whole
        r = read(p[0], buf, n < 16 ? PIECE : 100000);
        if (r <= 0) break;
        j = 0;
        while (j < r) { if ((buf[j] & 255) != (total + j) % 251) ok = 0; ++j; }
        total = total + r;
        if (n < 16) usleep(2000);
        ++n;
    }
    close(p[0]);
    printf("slow: %d bytes read, in order: %s\n", total, ok ? "yes" : "no");
    st = 0 - 1;
    waitpid(pid, &st, 0);
    printf("slow: the writer's every write whole: %s\n", WIFEXITED(st) && WEXITSTATUS(st) == 0 ? "yes" : "no");
}

// Two writers, RECS records of PIPE_BUF bytes each, all their own letter,
// through a full pipe: the reader takes the stream PIECE at a time (records
// cut across) and looks at each record
static void atomic() {
    int p[2], pid[2], st, c, i, j, r, bad, got, na, nb, mixed, recs, n;
    if (pipe(p) < 0) { printf("atomic: pipe: %s\n", ename(errno)); return; }
    fflush(stdout);
    c = 0;
    while (c < 2) {
        if ((pid[c] = fork()) == 0) {
            close(p[0]);
            memset(buf, 'a' + c, ATOM);
            bad = 0;
            i = 0;
            while (i < RECS) {
                if (write(p[1], buf, ATOM) != ATOM) bad = 1;
                ++i;
            }
            _exit(bad);
        }
        ++c;
    }
    close(p[1]);
    usleep(300000);
    got = 0; na = 0; nb = 0; mixed = 0; recs = 0; n = 0;
    while ((r = read(p[0], buf, PIECE)) > 0) {
        j = 0;
        while (j < r) {
            rec[got] = buf[j];
            ++got;
            ++j;
            if (got == ATOM) {
                i = 1;
                while (i < ATOM && rec[i] == rec[0]) ++i;
                if (i < ATOM || (rec[0] != 'a' && rec[0] != 'b')) ++mixed;
                else if (rec[0] == 'a') ++na;
                else ++nb;
                ++recs;
                got = 0;
            }
        }
        if (++n % 16 == 0) usleep(1000);
    }
    close(p[0]);
    printf("atomic: %d records of %d from two writers: %d a, %d b, %d mixed, %d bytes over\n", recs, ATOM, na, nb, mixed, got);
    bad = 0;
    c = 0;
    while (c < 2) {
        st = 0 - 1;
        waitpid(pid[c], &st, 0);
        if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) bad = 1;
        ++c;
    }
    printf("atomic: every write whole: %s\n", bad ? "no" : "yes");
}

// A writer waiting on a full pipe, and a poll waiting to write to one
static void waits() {
    struct pollfd q;
    int p[2], pid, st, r, r2, e2;
    if (pipe(p) < 0) { printf("wait: pipe: %s\n", ename(errno)); return; }
    fflush(stdout);
    if ((pid = fork()) == 0) {
        close(p[0]);
        memset(buf, 'w', 100000);
        r = write(p[1], buf, 100000);
        r2 = write(p[1], buf, 1);
        e2 = errno;
        _exit(r != CAP ? 1 : r2 >= 0 || e2 != EPIPE ? 2 : 0);
    }
    close(p[1]);
    usleep(300000);
    printf("wait: a writer of 100000 waits with %d in the pipe\n", held(p[0]));
    close(p[0]);
    st = 0 - 1;
    waitpid(pid, &st, 0);
    r = WIFEXITED(st) ? WEXITSTATUS(st) : 9;
    printf("wait: the reader gone, its write gives the %d it wrote, then EPIPE: %s\n", CAP, r == 0 ? "yes" : r == 1 ? "no, not that count" : "no, not EPIPE");

    if (pipe(p) < 0) { printf("wait: pipe: %s\n", ename(errno)); return; }
    nonblock(p[1]);
    fill(p[1], 1024, &r);
    fflush(stdout);
    if ((pid = fork()) == 0) {
        close(p[0]);
        q.fd = p[1];
        q.events = POLLOUT;
        q.revents = 0;
        r = poll(&q, 1, 10000);
        _exit(r == 1 && (q.revents & POLLOUT) ? 0 : 1);
    }
    close(p[1]);
    usleep(300000);
    r = read(p[0], buf, ATOM);
    st = 0 - 1;
    waitpid(pid, &st, 0);
    printf("wait: a poll for POLLOUT on a full pipe, woken by a read of %d: %s\n", r, WIFEXITED(st) && WEXITSTATUS(st) == 0 ? "yes" : "no");
    close(p[0]);
}

// SIGPIPE's and SIGALRM's defaults, each in a child of its own: a write
// with no reader under the default ends it (signal 13); with a handler, the
// handler runs and the write says EPIPE; ignored (the parent's, inherited),
// EPIPE alone; a socketpair's send with MSG_NOSIGNAL, EPIPE alone under the
// default; an alarm nobody handles ends it (signal 14), and so does one that
// comes between a child's sleeps (sd_between)
static int sd_hits;
static void sd_on_pipe(int sig) { ++sd_hits; }
static void sd_report(char *what, int pid) {
    int st;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) { }
    if (WIFSIGNALED(st)) printf("sigdfl: %s: ended by signal %d\n", what, WTERMSIG(st));
    else printf("sigdfl: %s: exit %d\n", what, WEXITSTATUS(st));
}

// 6. Alarms nobody handles, each in a child that works a little and sleeps
// 1 ms, over and over, so that a tick of the clock comes in the middle of its
// call to sleep. C4IX's tick sends the signal there, in the child's own trap,
// and its default ended the child; the sleep the trap then went on to serve
// put it back to sleep, a zombie no longer, and its parent waited for ever
// (sched.c, sched_trap; test-c4ix-pipe32 at -m 64 at plan-lp64 L8d's tip).
// The work differs a child to the next, as does the alarm's ms. Each child
// is waited for 4 s at most, and one that has not ended is said, not waited for.
enum { SD_KIDS = 16 };
static int sd_spun;
static void sd_spin(int n) { int i; i = 0; while (i < n) { sd_spun = sd_spun + i; ++i; } }
static void sd_between() {
    struct itimerval it;
    int k, pid, w, st, tries, killed, other, hung;
    killed = 0; other = 0; hung = 0;
    k = 0;
    while (k < SD_KIDS) {
        fflush(stdout);
        if (!(pid = fork())) {
            signal(SIGALRM, SIG_DFL);
            memset((char *)&it, 0, sizeof(it));
            it.it_value.tv_usec = (20 + 3 * k) * 1000;
            setitimer(ITIMER_REAL, &it, 0);
            while (1) { sd_spin(400 + 600 * k); usleep(1000); }
        }
        tries = 0;
        st = 0;
        while ((w = waitpid(pid, &st, WNOHANG)) == 0 && tries < 400) { usleep(10000); ++tries; }
        if (w == pid && WIFSIGNALED(st) && WTERMSIG(st) == SIGALRM) ++killed;
        else if (w == pid) ++other;
        else ++hung;
        ++k;
    }
    printf("sigdfl: %d alarms between a child's sleeps: %d ended by signal 14, %d otherwise, %d not ended\n",
        SD_KIDS, killed, other, hung);
}
static void sigdfl() {
    int p[2], sv[2], pid, r;
    // 1. the default
    fflush(stdout);
    if (!(pid = fork())) { signal(SIGPIPE, SIG_DFL); pipe(p); close(p[0]); write(p[1], "x", 1); _exit(0); }
    sd_report("a write with no reader, SIGPIPE's default", pid);
    // 2. a handler: it runs, and the write says EPIPE
    fflush(stdout);
    if (!(pid = fork())) {
        signal(SIGPIPE, sd_on_pipe);
        pipe(p); close(p[0]);
        r = write(p[1], "x", 1);
        _exit(r == -1 && errno == EPIPE ? 10 + sd_hits : 9);
    }
    sd_report("with a handler (exit 11: it ran once, and EPIPE)", pid);
    // 3. ignored, as this task has it
    fflush(stdout);
    if (!(pid = fork())) { pipe(p); close(p[0]); r = write(p[1], "x", 1); _exit(r == -1 && errno == EPIPE ? 20 : 9); }
    sd_report("ignored (exit 20: EPIPE alone)", pid);
    // 4. MSG_NOSIGNAL, under the default
    fflush(stdout);
    if (!(pid = fork())) {
        signal(SIGPIPE, SIG_DFL);
        socketpair(AF_UNIX, SOCK_STREAM, 0, sv); close(sv[1]);
        r = send(sv[0], "x", 1, MSG_NOSIGNAL);
        _exit(r == -1 && errno == EPIPE ? 30 : 9);
    }
    sd_report("a socketpair's send with MSG_NOSIGNAL (exit 30: EPIPE alone)", pid);
    // 5. an alarm nobody handles
    fflush(stdout);
    if (!(pid = fork())) { signal(SIGALRM, SIG_DFL); alarm(1); pause(); _exit(0); }
    sd_report("an alarm with no handler", pid);
    sd_between();
}

int main(int argc, char **argv) {
    if (argc < 2) { printf("usage: pipetest DIR [nofork]\n"); return 2; }
    tdir = argv[1];
    if (argc > 2 && !strcmp(argv[2], "nofork")) forks = 0;
    signal(SIGPIPE, SIG_IGN);
    printf("pipetest: start\n");
    cap();
    epipe();
    fifo();
    if (forks) {
        slow();
        atomic();
        waits();
        sigdfl();
    }
    printf("pipetest: done\n");
    return 0;
}
