// ptytest -- C4IX's pseudo-terminals (docs/c4ix-ssh.md, S1): a pair from
// /dev/ptmx, the kernel's line discipline on it (cooked lines with their
// editing and echo, raw bytes with VMIN and VTIME, CR and NL, the console's
// ESC _ T modes), sessions with a controlling terminal and a foreground
// group that Ctrl-C and Ctrl-\ signal, the size and SIGWINCH, and the
// hang-up, and a full terminal's EAGAIN; and isatty on what is not a pty
// (the console, a file, pipes with a size and without). Its output is compared with ptytest.txt (libjs/tests/
// test-libjs.sh, with the MMU and without; src/c4pc/tests/test-c4pc.sh), and
// every line says what it checks. Children are this program again, by
// vfork and execv, so it runs the same without the MMU:
//
//   ptytest                  the test
//   ptytest leader NAME      a session on the slave NAME: the jobs
//   ptytest spin own|same    a job: waits to be signalled, in a group of its own or its parent's
//   ptytest hup NAME         a session on NAME whose master closes: its exit says what it saw
//   ptytest wait             reads its terminal until it ends
//
// Control characters are written ~X, Ctrl-X (~? DEL, ~[ ESC, ~M CR), and
// made bytes here (keys).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <poll.h>
#include <termios.h>
#include <time.h>
#include <sys/wait.h>
#include <sys/ioctl.h>
#include <pty.h>

char *self = "/bin/ptytest";
int m, s;                       // the pair's master and slave
char name[32];                  // the slave's path

static int ms() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

// N bytes of B as text: \n \r \b \e, and ^X for the other control characters
static void show(char *what, char *b, int n) {
    int i, c;
    printf("%s [", what);
    i = 0;
    while (i < n) {
        c = b[i] & 255;
        if (c == 10) printf("\\n");
        else if (c == 13) printf("\\r");
        else if (c == 8) printf("\\b");
        else if (c == 27) printf("\\e");
        else if (c < 32) printf("^%c", c + 64);
        else if (c == 127) printf("^?");
        else putchar(c);
        ++i;
    }
    printf("]");
}

// whether a read of FD would not wait, within WAIT ms: something to
// read, or its end (POLLHUP, as a pipe's)
static int ready(int fd, int wait) {
    struct pollfd p;
    p.fd = fd;
    p.events = POLLIN;
    p.revents = 0;
    return poll(&p, 1, wait) > 0 && (p.revents & (POLLIN | POLLHUP)) != 0;
}

// what FD has now, at most N (0 when it has nothing)
static int take(int fd, char *b, int n) {
    if (!ready(fd, 0)) return 0;
    return read(fd, b, n);
}

// K's ~X made bytes, into OUT: how many
static int keys(char *k, char *out) {
    int n;
    n = 0;
    while (*k) {
        if (*k == '~' && k[1]) { out[n] = k[1] == '?' ? 127 : k[1] - 64; k = k + 2; }
        else { out[n] = *k; ++k; }
        ++n;
    }
    return n;
}

// keys typed at the master
static void type(char *k) {
    char b[64];
    write(m, b, keys(k, b));
}

// bytes the slave writes
static void out(char *k) {
    char b[64];
    write(s, b, keys(k, b));
}

// ---- the parent: the master's side ----

// The master, not given to the children: a vfork child has every fd its
// parent has until its execve, and holding the master would keep the
// pair from its hang-up
static int master() {
    int fd;
    fd = posix_openpt(O_RDWR | O_NOCTTY);
    if (fd >= 0) fcntl(fd, F_SETFD, FD_CLOEXEC);
    return fd;
}

static void test_pair() {
    int r, locked;
    m = master();
    r = grantpt(m);
    strcpy(name, ptsname(m));
    locked = open(name, O_RDWR | O_NOCTTY) < 0;
    r = r | unlockpt(m);
    s = open(name, O_RDWR | O_NOCTTY);
    printf("pair: master %d, slave %s %d, locked until unlockpt %d, grantpt and unlockpt %d\n",
           m >= 0, strncmp(name, "/dev/pts/", 9) ? "?" : "/dev/pts/N", s >= 0, locked, r);
    printf("pair: isatty %d %d, ttyname is ptsname %d, tcgetpgrp with no session %d\n",
           isatty(m), isatty(s), !strcmp(ttyname(s), name), tcgetpgrp(s));
}

// isatty past the pair (docs/c4ix-terminal.md, "What is a terminal"): the
// console this is typed at, yes; a file, a pipe, /dev/null and a closed fd,
// no, with Linux's errno; a pipe with a terminal's size, as the desktop's
// Terminal gives its pipes (SYS_WINSZ 1), yes, at both ends
int __c4ix_sys(int num, int a, int b, int c);
static int no_tty(int fd, int e) { errno = 0; return !isatty(fd) && errno == e; }
static void test_others() {
    int f, n, p[2], st;
    f = open("/tmp/ptytest.f", O_RDWR | O_CREAT | O_TRUNC, 0644);
    n = open("/dev/null", O_RDWR);
    st = pipe(p);
    printf("others: the console %d %d %d, a file %d, /dev/null %d, a closed fd %d\n",
           isatty(0), isatty(1), isatty(2), no_tty(f, ENOTTY), no_tty(n, ENOTTY), no_tty(60, EBADF));
    printf("others: a pipe %d %d", no_tty(p[0], ENOTTY), no_tty(p[1], ENOTTY));
    if (st == 0) __c4ix_sys(280, 1, p[0], (24 << 16) | 80);
    printf(", with a size %d %d\n", isatty(p[0]), isatty(p[1]));
    close(f); close(n); close(p[0]); close(p[1]);
    unlink("/tmp/ptytest.f");
}

// a line typed at the master: what the slave reads, and the master's echo
static void cooked(char *what, char *k) {
    char b[256];
    int r;
    type(k);
    r = take(s, b, 256);
    printf("%s: ", what);
    show("read", b, r > 0 ? r : 0);
    show(" echo", b, take(m, b, 256));
    printf("\n");
}

static void test_cooked() {
    char b[64];
    int r, a;
    cooked("erase", "ab~?c\n");
    cooked("kill", "xyz~Uok\n");
    cooked("word erase", "one two~Wthree\n");
    cooked("CR as NL", "hi~M");
    cooked("control echo", "~A\n");
    // a line half typed is not there to read; two lines are read one at a time
    type("part");
    a = ready(s, 0);
    type("\nl2\n");
    r = read(s, b, 64);
    printf("lines: half a line readable %d,", a);
    show(" then", b, r);
    r = read(s, b, 64);
    show(" and", b, r);
    take(m, b, 64);
    printf("\n");
    // VEOF: at a line's start the reader's end of file, else the line without its newline
    type("~D");
    r = read(s, b, 64);
    type("ab~D");
    a = read(s, b, 64);
    printf("eof: at the start %d,", r);
    show(" mid-line", b, a);
    show(" echo", b, take(m, b, 64));
    printf("\n");
    // the slave's writes, with ONLCR
    out("one\ntwo\n");
    show("output", b, take(m, b, 64));
    printf("\n");
}

static void test_raw() {
    struct termios t, was;
    char b[64];
    int r, a, t0, t1;
    tcgetattr(s, &was);
    memcpy((char *)&t, (char *)&was, sizeof(struct termios));
    cfmakeraw(&t);
    tcsetattr(s, TCSANOW, &t);
    tcgetattr(s, &t);
    printf("raw: ICANON %d ECHO %d ISIG %d OPOST %d,", (t.c_lflag & ICANON) != 0, (t.c_lflag & ECHO) != 0,
           (t.c_lflag & ISIG) != 0, (t.c_oflag & OPOST) != 0);
    type("q~?~C~M");
    r = read(s, b, 64);
    show(" read", b, r);
    printf(", echoed %d\n", take(m, b, 64));
    // VMIN 3: two bytes are not enough
    t.c_cc[VMIN] = 3;
    t.c_cc[VTIME] = 0;
    tcsetattr(s, TCSANOW, &t);
    type("12");
    a = ready(s, 0);
    type("3");
    r = read(s, b, 64);
    printf("raw: VMIN 3, readable after two %d,", a);
    show(" after three", b, r);
    // VMIN 0, VTIME 0: what there is, none
    t.c_cc[VMIN] = 0;
    tcsetattr(s, TCSANOW, &t);
    printf(", VMIN 0 VTIME 0 reads %d", read(s, b, 64));
    // ... and poll waits for a byte, as Linux's does: VMIN 0 VTIME 0 is how
    // btop reads keys without a read waiting, and it waits in poll instead
    t0 = ms();
    a = ready(s, 300);
    t1 = ms();
    printf(", polled %d after 0.3 s %d,", a, t1 - t0 >= 250 && t1 - t0 < 5000);
    type("k");
    a = ready(s, 0);
    r = read(s, b, 64);
    printf(" a key %d", a);
    show(" then", b, r);
    printf("\n");
    // VMIN 0, VTIME 2: none, after a fifth of a second
    t.c_cc[VTIME] = 2;
    tcsetattr(s, TCSANOW, &t);
    t0 = ms();
    r = read(s, b, 64);
    t1 = ms();
    printf("raw: VTIME 2 reads %d after 0.2 s %d,", r, t1 - t0 >= 150 && t1 - t0 < 5000);
    // ... or what came first
    type("z");
    r = read(s, b, 64);
    show(" or", b, r);
    printf("\n");
    tcsetattr(s, TCSANOW, &was);
    tcgetattr(s, &t);
    printf("raw: cooked again, ICANON %d ECHO %d\n", (t.c_lflag & ICANON) != 0, (t.c_lflag & ECHO) != 0);
}

// what the console's modes, ESC _ T mode ESC \, do on a pty
// a full terminal: the master's writes with O_NONBLOCK, raw and nothing
// reading the slave, until its queue has no room: -1 and errno EAGAIN (since
// S5; before, write left errno as it was)
static void test_full() {
    struct termios t, was;
    char b[1024];
    int f, fs, n, r, total, e;
    tcgetattr(s, &was);
    memcpy((char *)&t, (char *)&was, sizeof(struct termios));
    cfmakeraw(&t);
    tcsetattr(s, TCSANOW, &t);
    f = fcntl(m, F_GETFL, 0);
    fcntl(m, F_SETFL, f | O_NONBLOCK);
    memset(b, 'x', sizeof(b));
    total = 0; e = 0; r = 0;
    errno = ENOENT;
    for (n = 0; n < 400; n++) {
        r = write(m, b, sizeof(b));
        if (r < 0) { e = errno; break; }
        total = total + r;
    }
    printf("full: the master's writes stop 1 KB on %d, errno EAGAIN %d\n", r < 0 && total >= 1024, e == EAGAIN);
    fcntl(m, F_SETFL, f);
    // what the slave holds, read away
    fs = fcntl(s, F_GETFL, 0);
    fcntl(s, F_SETFL, fs | O_NONBLOCK);
    while (read(s, b, sizeof(b)) > 0) ;
    fcntl(s, F_SETFL, fs);
    tcsetattr(s, TCSANOW, &was);
}

static void test_escape() {
    struct termios t;
    char b[64];
    int r, raw, cooked2, noecho;
    out("~[_Tr~[\\");
    tcgetattr(s, &t);
    raw = (t.c_lflag & ICANON) == 0 && (t.c_lflag & ECHO) == 0;
    out("x~[_Tc~[\\y");
    r = take(m, b, 64);
    tcgetattr(s, &t);
    cooked2 = (t.c_lflag & ICANON) != 0 && (t.c_lflag & ECHO) != 0;
    printf("escape: r makes it raw %d, c cooked %d,", raw, cooked2);
    show(" the master sees", b, r);
    out("~[_Tn~[\\");
    tcgetattr(s, &t);
    noecho = (t.c_lflag & ICANON) != 0 && (t.c_lflag & ECHO) == 0;
    type("pw\n");
    r = read(s, b, 64);
    printf(", n lines unseen %d", noecho);
    show(":", b, r);
    printf(" echoed %d\n", take(m, b, 64));
    out("~[_Tc~[\\");
}

static void test_size() {
    struct winsize w;
    w.ws_row = 30; w.ws_col = 100; w.ws_xpixel = 0; w.ws_ypixel = 0;
    ioctl(m, TIOCSWINSZ, &w);
    w.ws_row = 0; w.ws_col = 0;
    ioctl(s, TIOCGWINSZ, &w);
    printf("size: set on the master, the slave's %dx%d\n", w.ws_row, w.ws_col);
}

// a child running this program with A1 and A2 (0 for none)
static int run(char *a1, char *a2) {
    char *av[4];
    int pid;
    av[0] = "ptytest"; av[1] = a1; av[2] = a2; av[3] = 0;
    fflush(stdout);
    if (!(pid = vfork())) { execv(self, av); _exit(127); }
    return pid;
}

// The master's lines (CR taken out) printed as they come, until one that
// is WANT, or end of file (0: until then): 1 if it came. While nothing has
// the slave open the master is at its end too: then it looks again
static char held[1024];
static int nheld;
static int expect(char *want) {
    char b[256];
    int i, k, r, t0;
    t0 = ms();
    while (1) {
        i = 0;
        while (i < nheld && held[i] != 10) ++i;
        if (i < nheld) {
            held[i] = 0;
            printf("tty: %s\n", held);
            r = want && !strcmp(held, want);
            nheld = nheld - i - 1;
            k = 0;
            while (k < nheld) { held[k] = held[i + 1 + k]; ++k; }
            if (r) return 1;
            continue;
        }
        if (ms() - t0 > 120000) { printf("tty: no '%s' in two minutes\n", want ? want : "end"); return 0; }
        if (!ready(m, 1000)) continue;
        r = read(m, b, 256);
        if (r <= 0 && want) { usleep(20000); continue; }
        if (r <= 0) {
            if (nheld) { held[nheld] = 0; printf("tty: %s\n", held); nheld = 0; }
            return 1;
        }
        i = 0;
        while (i < r) {
            if (b[i] != 13 && nheld < 1023) { held[nheld] = b[i]; ++nheld; }
            ++i;
        }
    }
    return 0;
}

static void test_jobs() {
    struct winsize w;
    char b[8];
    int pid, st;
    close(s);
    s = 0 - 1;
    printf("closed: the slave's last close, the master reads %d\n", read(m, b, 8));
    pid = run("leader", name);
    expect("ready1");
    type("~C");                                       // Ctrl-C: A, the foreground job
    expect("ready2");
    type("~C");                                       // Ctrl-C: C, in the shell's own group
    expect("ready3");
    type("~\\");                                      // Ctrl-\: D
    expect("ready4");
    w.ws_row = 40; w.ws_col = 120; w.ws_xpixel = 0; w.ws_ypixel = 0;
    ioctl(m, TIOCSWINSZ, &w);
    expect(0);
    st = 0;
    printf("jobs: the leader %d exits %d\n", waitpid(pid, &st, 0) == pid, WEXITSTATUS(st));
}

static void test_hangup() {
    int pid, st, h;
    close(m);
    m = master();
    grantpt(m);
    unlockpt(m);
    strcpy(name, ptsname(m));
    pid = run("hup", name);
    expect("ready5");
    expect("ready6");
    close(m);
    st = 0;
    h = waitpid(pid, &st, 0) == pid;
    st = WEXITSTATUS(st);
    printf("hangup: the session's leader %d had SIGHUP %d and end of file %d; its job, no handler, killed by SIGHUP %d\n",
           h, st / 100 % 10, st / 10 % 10, st % 10);
}

// ---- the children: the slave's side ----

static int gotsig;
static void onsig(int sig) { gotsig = sig; }

// A session on NM, its controlling terminal: jobs in the foreground and
// in the background, and what reaches them
static int leader(char *nm) {
    struct winsize w;
    int fd, a, b, c, d, st, k;
    setsid();
    if ((fd = open(nm, O_RDWR)) < 0) return 2;
    dup2(fd, 0); dup2(fd, 1); dup2(fd, 2);
    if (fd > 2) close(fd);
    k = open("/dev/tty", O_RDWR);
    printf("L: a session leader %d, the terminal's session %d, its group %d, /dev/tty opens %d\n",
           getsid(0) == getpid(), tcgetsid(0) == getpid(), tcgetpgrp(0) == getpgrp(), k >= 0);
    if (k >= 0) close(k);
    // A in a group of its own, the foreground; B in another, the background
    a = run("spin", "own");
    setpgid(a, a);
    b = run("spin", "own");
    setpgid(b, b);
    tcsetpgrp(0, a);
    printf("L: A the foreground %d, B in a group of its own %d\n", tcgetpgrp(0) == a, getpgid(b) == b);
    printf("ready1\n");
    fflush(stdout);
    st = 0;
    waitpid(a, &st, 0);
    printf("L: A killed by SIGINT %d, B still running %d\n", WIFSIGNALED(st) && WTERMSIG(st) == SIGINT, kill(b, 0) == 0);
    kill(b, SIGTERM);
    waitpid(b, &st, 0);
    // a shell with no job control: its job in its own group, which is the
    // foreground; the leader, with no handler, is spared
    tcsetpgrp(0, getpgrp());
    c = run("spin", "same");
    printf("ready2\n");
    fflush(stdout);
    st = 0;
    waitpid(c, &st, 0);
    printf("L: C killed by SIGINT %d, the leader is spared\n", WIFSIGNALED(st) && WTERMSIG(st) == SIGINT);
    d = run("spin", "same");
    printf("ready3\n");
    fflush(stdout);
    st = 0;
    waitpid(d, &st, 0);
    printf("L: D killed by SIGQUIT %d\n", WIFSIGNALED(st) && WTERMSIG(st) == SIGQUIT);
    // the size, and SIGWINCH to the foreground group
    signal(SIGWINCH, onsig);
    gotsig = 0;
    printf("ready4\n");
    fflush(stdout);
    k = 0;
    while (!gotsig && k < 1000) { usleep(10000); ++k; }
    ioctl(0, TIOCGWINSZ, &w);
    printf("L: SIGWINCH %d, the size %dx%d\n", gotsig == SIGWINCH, w.ws_row, w.ws_col);
    printf("L: done\n");
    fflush(stdout);
    return 0;
}

// A job: in a group of its own (OWN), else its parent's; waits to be signalled
static int spin(char *own) {
    int k;
    if (!strcmp(own, "own")) setpgid(0, 0);
    k = 0;
    while (k < 6000) { usleep(20000); ++k; }
    return 0;
}

// A session on NM, and a job in it reading the terminal. The master is
// closed: this leader has a handler for SIGHUP, the job none. The exit,
// three digits: SIGHUP came; this read's end of file; the job killed by SIGHUP
static int hup(char *nm) {
    char b[8];
    int fd, j, st, r, k;
    signal(SIGHUP, onsig);
    gotsig = 0;
    setsid();
    if ((fd = open(nm, O_RDWR)) < 0) return 2;
    dup2(fd, 0); dup2(fd, 1); dup2(fd, 2);
    if (fd > 2) close(fd);
    j = run("wait", 0);
    printf("ready5\n");
    fflush(stdout);
    k = 0;
    while (k < 100) { usleep(10000); ++k; }
    printf("ready6\n");
    fflush(stdout);
    r = read(0, b, 8);
    st = 0;
    waitpid(j, &st, 0);
    return (gotsig == SIGHUP) * 100 + (r == 0) * 10 + (WIFSIGNALED(st) && WTERMSIG(st) == SIGHUP);
}

static int waitread() {
    char b[64];
    while (read(0, b, 64) > 0) { }
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 2 && !strcmp(argv[1], "leader")) return leader(argv[2]);
    if (argc > 2 && !strcmp(argv[1], "spin")) return spin(argv[2]);
    if (argc > 2 && !strcmp(argv[1], "hup")) return hup(argv[2]);
    if (argc > 1 && !strcmp(argv[1], "wait")) return waitread();
    test_pair();
    test_others();
    if (m < 0 || s < 0) { printf("ptytest: no pair\n"); return 1; }
    test_cooked();
    test_raw();
    test_full();
    test_escape();
    test_size();
    test_jobs();
    test_hangup();
    printf("ptytest: done\n");
    return 0;
}
