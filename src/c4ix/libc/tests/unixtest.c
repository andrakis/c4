// unixtest -- the kernel's POSIX calls, through libc (M7c,
// docs/busybox-port.md §4): lseek; fstat and stat; O_APPEND and O_EXCL;
// link, rename and truncate; symbolic links; waitpid; and vfork with execve
// and an environment;
// then signals with handlers, alarm and setitimer, /dev/null, and
// /proc/self/exe (M7, Busybox's network applets); every FILE written out
// at exit and on return from main (c4pc-exitflush).
// Its output is compared with unixtest.txt (libjs/tests/test-libjs.sh),
// and every line says what it checks.
//
//   unixtest              the test
//   unixtest child ARGS   what it execs: prints ARGS and $GREETING, exits 10 + argc
//   unixtest sleep MS     sleeps, then exits 3
//   unixtest fd N         says whether descriptor N is open
//   unixtest statvfs PATH statvfs and fstatvfs of PATH, and whether they agree (F4)
//   unixtest lockprobe PATH  takes a write lock on PATH, and says what was in the way (F7)
//
// Busybox's NOMMU code is the model for the vfork cases: the parent
// flushes stdio first; the child calls only execve, _exit and the plain
// descriptor calls, and tells the parent through its locals.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/time.h>
#include <termios.h>
#include <sys/time.h>
#include <signal.h>
#include <poll.h>
#include <sys/statvfs.h>
#include <sys/file.h>
#include <sys/times.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>

int ukill(int pid, int sig);       // libc4ix's, in libc.c4s; kill() is M7d's
int ucloexec(int fd, int on);      // fcntl(F_SETFD) is M7d's

int fcheck(int fd);

char *self = "/bin/unixtest";
char *env_hello[2];

static void say(char *s) { write(1, s, strlen(s)); }

// a whole small file, as a string
static char *slurp(char *path) {
    static char buf[64];
    int fd, n;
    buf[0] = 0;
    if ((fd = open(path, O_RDONLY)) < 0) return "(none)";
    n = read(fd, buf, 63);
    close(fd);
    buf[n > 0 ? n : 0] = 0;
    return buf;
}

// Deep enough to write well below the frame that called vfork: on the
// parent's stack, this would be over the parent's own state.
static int churn(int n) {
    int a[16], i;
    i = 0;
    while (i < 16) { a[i] = n * 16 + i; ++i; }
    if (n > 0) return churn(n - 1) + a[3] - a[2];
    return 0;
}

static int child_main(int argc, char **argv) {
    int i;
    char *g;
    printf("child:");
    i = 2;
    while (i < argc) { printf(" %s", argv[i]); ++i; }
    g = getenv("GREETING");
    printf(" GREETING=%s\n", g ? g : "(unset)");
    fflush(stdout);
    return 10 + argc;
}

static void test_lseek() {
    char b[8];
    int fd, p[2], r1, r2, r3, r4, bad, e1, pipe_r, e2, size;
    struct stat st;
    fd = open("/tmp/ut", O_RDWR | O_CREAT | O_TRUNC, 420);
    write(fd, "0123456789", 10);
    r1 = lseek(fd, 3, SEEK_SET);
    read(fd, b, 2); b[2] = 0;
    printf("lseek: set %d read %s", r1, b);
    r2 = lseek(fd, -2, SEEK_END);
    read(fd, b, 2); b[2] = 0;
    r3 = lseek(fd, 0, SEEK_CUR);
    printf(" end %d read %s cur %d", r2, b, r3);
    // past the end: the gap reads as zeros
    r4 = lseek(fd, 4, SEEK_END);
    write(fd, "X", 1);
    fstat(fd, &st);
    size = st.st_size;
    lseek(fd, 10, SEEK_SET);
    read(fd, b, 5);
    printf(" past %d size %d gap %d%d%d%d%c\n", r4, size, b[0], b[1], b[2], b[3], b[4]);
    bad = lseek(fd, -1, SEEK_SET); e1 = errno;
    pipe(p);
    pipe_r = lseek(p[0], 0, SEEK_SET); e2 = errno;
    printf("lseek: before the start %d %s, a pipe %d %s\n", bad, e1 == EINVAL ? "EINVAL" : "?", pipe_r, e2 == ESPIPE ? "ESPIPE" : "?");
    close(p[0]); close(p[1]);
    close(fd);
}

static void test_stat() {
    struct stat a, b, d, pr;
    int fd, m1, n1, p[2];
    fd = open("/tmp/ut", O_RDWR);
    fstat(fd, &a);
    stat("/tmp/ut", &b);
    stat("/tmp", &d);
    stat(self, &pr);
    printf("stat: size %d mode %o nlink %d same file %d, /tmp %o dir %d, program %o\n", (int)a.st_size, a.st_mode, a.st_nlink,
           a.st_ino == b.st_ino && a.st_dev == b.st_dev && a.st_ino != d.st_ino, d.st_mode, S_ISDIR(d.st_mode) != 0, pr.st_mode);
    m1 = a.st_mtime;
    n1 = a.st_mtim.tv_nsec;
    write(fd, "y", 1);
    fstat(fd, &a);
    pipe(p);
    fstat(p[1], &b);
    printf("stat: a write moves mtime %d, a pipe is a fifo %d, uid %d gid %d, nothing there %d %s\n",
           a.st_mtime > m1 || (a.st_mtime == m1 && a.st_mtim.tv_nsec > n1),
           S_ISFIFO(b.st_mode) != 0, a.st_uid, a.st_gid, stat("/tmp/none", &b), errno == ENOENT ? "ENOENT" : "?");
    close(p[0]); close(p[1]);
    close(fd);
}

static void test_append() {
    int fd, f1, f2, e1, e2, x1, x2;
    fd = open("/tmp/ut2", O_WRONLY | O_CREAT | O_TRUNC, 420);
    write(fd, "ab", 2);
    close(fd);
    fd = open("/tmp/ut2", O_WRONLY | O_APPEND);
    lseek(fd, 0, SEEK_SET);           // O_APPEND writes at the end whatever the position
    write(fd, "cd", 2);
    close(fd);
    f1 = open("/tmp/ut2", O_WRONLY | O_APPEND);
    f2 = open("/tmp/ut2", O_WRONLY | O_APPEND);
    write(f1, "1", 1);
    write(f2, "2", 1);                // after f1's byte, not over it
    close(f1); close(f2);
    printf("append: %s\n", slurp("/tmp/ut2"));
    x1 = open("/tmp/ut2", O_WRONLY | O_CREAT | O_EXCL, 420); e1 = errno;
    unlink("/tmp/ut3");
    x2 = open("/tmp/ut3", O_WRONLY | O_CREAT | O_EXCL, 420);
    close(x2);
    fd = open("/tmp/ut3", O_WRONLY | O_CREAT | O_EXCL, 420); e2 = errno;
    printf("excl: existing %d %s, new %d, again %d %s\n", x1, e1 == EEXIST ? "EEXIST" : "?", x2 >= 0, fd, e2 == EEXIST ? "EEXIST" : "?");
}

static void test_link() {
    struct stat a, b;
    DIR *d;
    struct dirent *e;
    int r, e1, e2, fd, seen;
    r = link("/tmp/ut2", "/tmp/ut2b");
    stat("/tmp/ut2", &a);
    stat("/tmp/ut2b", &b);
    printf("link: %d same %d nlink %d %d", r, a.st_ino == b.st_ino, a.st_nlink, b.st_nlink);
    r = link("/tmp/ut2", "/tmp/ut3"); e1 = errno;
    printf(", onto a file %d %s", r, e1 == EEXIST ? "EEXIST" : "?");
    r = link("/tmp", "/tmp/dirlink"); e2 = errno;
    printf(", a directory %d %s\n", r, e2 == EPERM ? "EPERM" : "?");
    // written through one name, read through the other
    fd = open("/tmp/ut2b", O_WRONLY | O_APPEND);
    write(fd, "L", 1);
    close(fd);
    printf("link: through the other name %s", slurp("/tmp/ut2"));
    // the first name goes, and the file stays under the second
    unlink("/tmp/ut2");
    stat("/tmp/ut2b", &b);
    printf(", first name gone %d, kept %s nlink %d\n", stat("/tmp/ut2", &a), slurp("/tmp/ut2b"), b.st_nlink);
    // a link in another directory; the file's own name goes again, so
    // the file moves there, and a rename moves only a name
    mkdir("/tmp/ud", 493);
    link("/tmp/ut2b", "/tmp/ud/x");
    unlink("/tmp/ut2b");
    rename("/tmp/ud/x", "/tmp/ud/y");
    d = opendir("/tmp/ud");
    seen = 0;
    while ((e = readdir(d))) { if (!strcmp(e->d_name, "y") && e->d_type == DT_REG) seen = 1; else seen = -1; }
    closedir(d);
    stat("/tmp/ud/y", &b);
    printf("link: moved to /tmp/ud/y %d %s nlink %d", seen, slurp("/tmp/ud/y"), b.st_nlink);
    printf(", last name gone %d %d\n", unlink("/tmp/ud/y"), stat("/tmp/ud/y", &b));
    rmdir("/tmp/ud");
}

// rename moves, anywhere on one filesystem (it was a copy between
// directories before): into a directory, over a file, a directory with
// what is in it (its ".." the new parent); a bare TO is the working
// directory's; refused into itself, over a full directory, and a file over
// a directory. Across filesystems (EXDEV) is test-c4pc's, on a disk.
static void put(char *path, char *s) {
    int fd;
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 420);
    write(fd, s, strlen(s));
    close(fd);
}
static void test_rename() {
    struct stat a, b;
    int r1, r2, r3, e3, r4, e4, r5, e5;
    mkdir("/tmp/ur", 493);
    mkdir("/tmp/ur/sub", 493);
    put("/tmp/ur/f", "eff");
    stat("/tmp/ur/f", &a);
    r1 = rename("/tmp/ur/f", "/tmp/ur/sub/g");
    stat("/tmp/ur/sub/g", &b);
    printf("rename: into a directory %d %s same file %d", r1, slurp("/tmp/ur/sub/g"), a.st_ino == b.st_ino);
    printf(", old name gone %d", stat("/tmp/ur/f", &a));
    put("/tmp/ur/h", "aitch");
    r2 = rename("/tmp/ur/h", "/tmp/ur/sub/g");
    printf(", over a file %d %s\n", r2, slurp("/tmp/ur/sub/g"));
    mkdir("/tmp/ur/d", 493);
    put("/tmp/ur/d/in", "inner");
    r3 = rename("/tmp/ur/d", "/tmp/ur/sub/d");
    chdir("/tmp/ur/sub/d");
    stat("..", &a);
    stat("/tmp/ur/sub", &b);
    printf("rename: a directory moved %d %s, its .. the new parent %d", r3, slurp("in"), a.st_ino == b.st_ino);
    r4 = rename("/tmp/ur/sub", "/tmp/ur/sub/d/x"); e4 = errno;
    printf(", into itself %d %s", r4, e4 == EINVAL ? "EINVAL" : "?");
    mkdir("/tmp/ur/full", 493);
    put("/tmp/ur/full/z", "z");
    r5 = rename("/tmp/ur/sub/d", "/tmp/ur/full"); e5 = errno;
    printf(", over a full one %d %s\n", r5, e5 == ENOTEMPTY ? "ENOTEMPTY" : "?");
    chdir("/tmp/ur");
    r1 = rename("sub/g", "g2");
    printf("rename: a bare name is here %d %s", r1, slurp("/tmp/ur/g2"));
    printf(", not there %d", stat("/tmp/ur/sub/g2", &a));
    r2 = rename("g2", "g3");
    printf(", in place %d %s", r2, slurp("g3"));
    mkdir("/tmp/ur/e", 493);
    r3 = rename("/tmp/ur/g3", "/tmp/ur/e"); e3 = errno;
    printf(", a file over a directory %d %s\n", r3, e3 == EISDIR ? "EISDIR" : "?");
    chdir("/");
    unlink("/tmp/ur/g3");
    unlink("/tmp/ur/full/z"); rmdir("/tmp/ur/full");
    unlink("/tmp/ur/sub/d/in"); rmdir("/tmp/ur/sub/d"); rmdir("/tmp/ur/sub");
    rmdir("/tmp/ur/e"); rmdir("/tmp/ur");
}

// symbolic links (docs/c4ix-files.md): made and read; followed, relative
// and absolute, to a directory, through a chain; lstat sees the link, stat
// what it names; one naming nothing, and a loop (ELOOP); O_NOFOLLOW and
// O_EXCL; O_CREAT through a link makes what it names; rename and unlink
// take the link, not its file; realpath, whose ".." is the real parent's;
// readdir's d_type. On a disk: test-c4ix-links.
static void test_symlink() {
    struct stat a, b;
    char buf[64], cwd[64];
    char *rp1, *rp2;
    DIR *d;
    struct dirent *e;
    int r, r2, n, e1, e2, fd, fok, ta, td, tf;
    mkdir("/tmp/us", 493);
    mkdir("/tmp/us/dir", 493);
    put("/tmp/us/f", "target");
    r = symlink("f", "/tmp/us/rel");
    n = readlink("/tmp/us/rel", buf, 63);
    buf[n > 0 ? n : 0] = 0;
    printf("symlink: made %d, readlink %d %s, through it %s", r, n, buf, slurp("/tmp/us/rel"));
    lstat("/tmp/us/rel", &a);
    stat("/tmp/us/rel", &b);
    printf(", lstat a link %d size %d, stat a file %d\n", S_ISLNK(a.st_mode), (int)a.st_size, S_ISREG(b.st_mode));
    symlink("/tmp/us/dir", "/tmp/us/abs");
    put("/tmp/us/abs/in", "inside");
    symlink("abs/in", "/tmp/us/chain");
    chdir("/tmp/us/abs");
    getcwd(cwd, 63);
    chdir("/");
    printf("symlink: to a directory, a file made through it %s, a chain %s, cd through it %s\n",
           slurp("/tmp/us/dir/in"), slurp("/tmp/us/chain"), cwd);
    r = symlink("nothing", "/tmp/us/dang");
    r2 = stat("/tmp/us/dang", &a); e1 = errno;
    printf("symlink: naming nothing %d, stat %d %s, lstat %d", r, r2, e1 == ENOENT ? "ENOENT" : "?", lstat("/tmp/us/dang", &a));
    symlink("loop2", "/tmp/us/loop1");
    symlink("loop1", "/tmp/us/loop2");
    r = open("/tmp/us/loop1", O_RDONLY); e1 = errno;
    r2 = symlink("x", "/tmp/us/f"); e2 = errno;
    printf(", a loop %d %s, over a file %d %s\n", r, e1 == ELOOP ? "ELOOP" : "?", r2, e2 == EEXIST ? "EEXIST" : "?");
    r = open("/tmp/us/rel", O_RDONLY | O_NOFOLLOW); e1 = errno;   // a link at the end: ELOOP
    fok = open("/tmp/us/f", O_RDONLY | O_NOFOLLOW);               // a plain file: opens
    if (fok >= 0) close(fok);
    r2 = open("/tmp/us/dang", O_WRONLY | O_CREAT | O_EXCL, 420); e2 = errno;
    if ((fd = open("/tmp/us/dang", O_WRONLY | O_CREAT, 420)) >= 0) { write(fd, "made", 4); close(fd); }
    printf("symlink: O_NOFOLLOW link %d %s plain %s, O_EXCL on a link %d %s, O_CREAT through one made %s\n",
           r, e1 == ELOOP ? "ELOOP" : "?", fok >= 0 ? "ok" : "?",
           r2, e2 == EEXIST ? "EEXIST" : "?", slurp("/tmp/us/nothing"));
    rename("/tmp/us/rel", "/tmp/us/rel2");
    n = readlink("/tmp/us/rel2", buf, 63);
    buf[n > 0 ? n : 0] = 0;
    r = unlink("/tmp/us/rel2");
    rp1 = realpath("/tmp/us/chain", 0);
    rp2 = realpath("/tmp/us/abs/../f", 0);
    printf("symlink: renamed %s, unlinked %d, its file kept %s, realpath %s %s\n",
           buf, r, slurp("/tmp/us/f"), rp1 ? rp1 : "(none)", rp2 ? rp2 : "(none)");
    ta = td = tf = 0 - 1;
    if ((d = opendir("/tmp/us"))) {
        while ((e = readdir(d))) {
            if (!strcmp(e->d_name, "abs")) ta = e->d_type;
            if (!strcmp(e->d_name, "dir")) td = e->d_type;
            if (!strcmp(e->d_name, "f")) tf = e->d_type;
        }
        closedir(d);
    }
    printf("symlink: readdir abs %s, dir %s, f %s\n", ta == DT_LNK ? "DT_LNK" : "?", td == DT_DIR ? "DT_DIR" : "?", tf == DT_REG ? "DT_REG" : "?");
    unlink("/tmp/us/abs"); unlink("/tmp/us/chain"); unlink("/tmp/us/dang"); unlink("/tmp/us/nothing");
    unlink("/tmp/us/loop1"); unlink("/tmp/us/loop2"); unlink("/tmp/us/f");
    unlink("/tmp/us/dir/in"); unlink("/tmp/us/dir"); unlink("/tmp/us");
}

// modes and owners (F3, docs/c4ix-files.md), stored and said: the task's
// umask, taken off a created file's and directory's mode; fchmod; fchown,
// and chown leaving the owner (-1)
static void test_modes() {
    struct stat a;
    int fd, old, m1, m2, m3, u1, g1, u2, g2;
    old = umask(63);                     // 077
    fd = open("/tmp/um", O_RDWR | O_CREAT | O_TRUNC, 438);
    fstat(fd, &a); m1 = a.st_mode & 4095;
    fchmod(fd, 416);                     // 0640
    fstat(fd, &a); m2 = a.st_mode & 4095;
    fchown(fd, 3, 4);
    fstat(fd, &a); u1 = a.st_uid; g1 = a.st_gid;
    close(fd);
    chown("/tmp/um", -1, 9);
    stat("/tmp/um", &a); u2 = a.st_uid; g2 = a.st_gid;
    mkdir("/tmp/umd", 511);
    stat("/tmp/umd", &a); m3 = a.st_mode & 4095;
    printf("modes: umask %o, open %o, fchmod %o, fchown %d %d, chown -1 9: %d %d, mkdir %o, umask then %o\n",
           old, m1, m2, u1, g1, u2, g2, m3, umask(old));
    unlink("/tmp/um"); unlink("/tmp/umd");
}

// the *at calls from a directory's fd, O_CLOEXEC, dup3 and pipe2 (F4,
// docs/c4ix-files.md)
static void test_at() {
    struct stat a;
    char buf[64];
    int d, fd, r1, r2, r3, r4, r5, r6, r7, p[2], c;
    mkdir("/tmp/ua", 493);
    mkdir("/tmp/ua/sub", 493);
    d = open("/tmp/ua", O_RDONLY | O_DIRECTORY);
    fd = openat(d, "f", O_WRONLY | O_CREAT, 420);
    write(fd, "at", 2);
    close(fd);
    r1 = fstatat(d, "f", &a, 0) == 0 && a.st_size == 2;
    r2 = mkdirat(d, "m", 493) == 0 && stat("/tmp/ua/m", &a) == 0;
    r3 = renameat(d, "f", d, "sub/g") == 0 && stat("/tmp/ua/sub/g", &a) == 0;
    r4 = linkat(d, "sub/g", d, "h", 0) == 0 && stat("/tmp/ua/h", &a) == 0 && a.st_nlink == 2;
    r5 = symlinkat("h", d, "l") == 0 && readlinkat(d, "l", buf, 63) == 1;
    r6 = faccessat(d, "h", 0, 0) == 0 && fchmodat(d, "h", 384, 0) == 0 && stat("/tmp/ua/h", &a) == 0 && (a.st_mode & 4095) == 384;
    r7 = unlinkat(d, "m", AT_REMOVEDIR) == 0 && unlinkat(d, "l", 0) == 0 && stat("/tmp/ua/m", &a) < 0;
    printf("at: openat and fstatat %d, mkdirat %d, renameat %d, linkat %d, symlinkat and readlinkat %d, faccessat and fchmodat %d, unlinkat %d\n",
           r1, r2, r3, r4, r5, r6, r7);
    fd = open("/tmp/ua/h", O_RDONLY | O_CLOEXEC);
    c = (fcntl(fd, F_GETFD) & FD_CLOEXEC) != 0;
    r1 = dup3(fd, 20, O_CLOEXEC) == 20 && (fcntl(20, F_GETFD) & FD_CLOEXEC);
    r2 = dup3(fd, fd, 0) < 0 && errno == EINVAL;
    r3 = pipe2(p, O_NONBLOCK | O_CLOEXEC) == 0 && read(p[0], buf, 1) < 0 && errno == EAGAIN && (fcntl(p[1], F_GETFD) & FD_CLOEXEC);
    printf("cloexec: open %d, dup3 %d, dup3 of an fd onto itself EINVAL %d, pipe2 non-blocking and cloexec %d\n", c, r1 != 0, r2, r3 != 0);
    close(fd); close(20); close(p[0]); close(p[1]); close(d);
    unlink("/tmp/ua/h"); unlink("/tmp/ua/sub/g"); unlink("/tmp/ua/sub"); unlink("/tmp/ua");
}

// /dev's others (F5): /dev/zero, /dev/full, /dev/stdout and /dev/fd/N
static void test_dev() {
    char b[8], *s;
    int fd, r1, r2, e, f;
    fd = open("/dev/zero", O_RDWR);
    memset(b, 1, 8);
    r1 = read(fd, b, 8) == 8 && !b[0] && !b[7] && write(fd, "x", 1) == 1;
    close(fd);
    fd = open("/dev/full", O_RDWR);
    memset(b, 1, 8);
    r2 = write(fd, "x", 1) < 0 && errno == ENOSPC && read(fd, b, 4) == 4 && !b[3];
    close(fd);
    // a file's write with no room for it: past the most a file may be at
    // 32 bits, more memory than there is at 64: ENOSPC too, not EBADF
    fd = open("/tmp/ufull", O_RDWR | O_CREAT | O_TRUNC, 420);
    errno = 0;
    f = lseek(fd, sizeof(long) > 4 ? (long)1 << 40 : 0x7FFFFFF0, SEEK_SET) > 0 && write(fd, "0123456789abcdef0123456789abcdef", 32) < 0 && errno == ENOSPC;
    close(fd);
    unlink("/tmp/ufull");
    fflush(stdout);
    fd = open("/dev/stdout", O_WRONLY);
    s = "dev: /dev/stdout writes here\n";
    write(fd, s, strlen(s));
    close(fd);
    fd = open("/dev/fd/1", O_WRONLY);
    s = "dev: and so does /dev/fd/1\n";
    write(fd, s, strlen(s));
    close(fd);
    e = open("/dev/fd/40", O_RDONLY) < 0;
    printf("dev: /dev/zero %d, /dev/full ENOSPC %d, /dev/fd/40 not open %d, a file with no room ENOSPC %d\n", r1, r2, e, f);
}

// FIFOs (F6): made; a writer that would not wait has no reader (ENXIO); a
// reader that does not wait, then a writer, and the bytes through; stat
static void test_fifo() {
    struct stat a;
    char b[8];
    int r, w, e, n, isf;
    r = mkfifo("/tmp/uf", 420);
    w = open("/tmp/uf", O_WRONLY | O_NONBLOCK); e = errno;
    printf("fifo: made %d, a writer with no reader %d %s", r, w, w < 0 && e == ENXIO ? "ENXIO" : "?");
    r = open("/tmp/uf", O_RDONLY | O_NONBLOCK);
    w = open("/tmp/uf", O_WRONLY);
    write(w, "piped", 5);
    close(w);
    memset(b, 0, 8);
    n = read(r, b, 7);
    close(r);
    isf = stat("/tmp/uf", &a) == 0 && S_ISFIFO(a.st_mode);
    printf(", through it %d %s, a fifo %d\n", n, b, isf);
    unlink("/tmp/uf");
}

// record locks between two processes (F7): the parent's write lock in a
// child's way, then not once the parent lets it go
static void test_locks() {
    struct flock fl;
    char *av[4];
    int fd, pid, st;
    fd = open("/tmp/ul", O_RDWR | O_CREAT | O_TRUNC, 420);
    write(fd, "lockme", 6);
    fl.l_type = F_WRLCK; fl.l_whence = SEEK_SET; fl.l_start = 0; fl.l_len = 0; fl.l_pid = 0;
    printf("locks: the parent's write lock %d\n", fcntl(fd, F_SETLK, &fl));
    av[0] = "unixtest"; av[1] = "lockprobe"; av[2] = "/tmp/ul"; av[3] = 0;
    fflush(stdout);
    if (!(pid = vfork())) { execve(self, av, env_hello); _exit(127); }
    waitpid(pid, &st, 0);
    fl.l_type = F_UNLCK;
    fcntl(fd, F_SETLK, &fl);
    fflush(stdout);
    if (!(pid = vfork())) { execve(self, av, env_hello); _exit(127); }
    waitpid(pid, &st, 0);
    close(fd);
    unlink("/tmp/ul");
}

// /proc/N (F8): /proc/self is the caller; its stat's pid, its cmdline,
// its exe, and fd/0 a link
static void test_procpid() {
    char b[256], me[16];
    int n, fd, self, statpid, cmd, exe, fd0;
    sprintf(me, "%d", getpid());
    n = readlink("/proc/self", b, 255);
    b[n > 0 ? n : 0] = 0;
    self = !strcmp(b, me);
    statpid = 0;
    if ((fd = open("/proc/self/stat", O_RDONLY)) >= 0) { n = read(fd, b, 255); b[n > 0 ? n : 0] = 0; close(fd); statpid = atoi(b) == getpid() && strstr(b, "(") != 0; }
    cmd = 0;
    if ((fd = open("/proc/self/cmdline", O_RDONLY)) >= 0) { n = read(fd, b, 255); close(fd); cmd = n > 8 && (!strcmp(b, "unixtest") || !strcmp(b, "lp64-unixtest")); }
    n = readlink("/proc/self/exe", b, 255);
    b[n > 0 ? n : 0] = 0;
    exe = strstr(b, "unixtest") != 0;
    fd0 = readlink("/proc/self/fd/0", b, 255) > 0;
    printf("proc: /proc/self is me %d, its stat's pid %d, its cmdline %d, its exe %d, fd/0 a link %d\n", self, statpid, cmd, exe, fd0);
}

static void test_truncate() {
    struct stat st;
    char b[16];
    int fd, ro, p[2], s1, s2, s3, r1, r2;
    fd = open("/tmp/ut", O_RDWR);
    ftruncate(fd, 4);
    fstat(fd, &st); s1 = st.st_size;
    ftruncate(fd, 8);
    fstat(fd, &st); s2 = st.st_size;
    lseek(fd, 0, SEEK_SET);
    read(fd, b, 8);
    printf("truncate: %d then %d: %c%c%c%c %d%d%d%d", s1, s2, b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]);
    close(fd);
    truncate("/tmp/ut", 2);
    stat("/tmp/ut", &st); s3 = st.st_size;
    ro = open("/tmp/ut", O_RDONLY);
    r1 = ftruncate(ro, 0);
    close(ro);
    pipe(p);
    r2 = ftruncate(p[1], 0);
    close(p[0]); close(p[1]);
    printf(", by name %d, read-only %d, a pipe %d\n", s3, r1, r2);
}

// waitpid, on children made by vfork and execve
static void test_waitpid() {
    char *av[4];
    int pid, pid2, r, st, e;
    av[0] = "unixtest"; av[1] = "sleep"; av[2] = "300"; av[3] = 0;
    fflush(stdout);
    if (!(pid = vfork())) { execve(self, av, env_hello); _exit(127); }
    r = waitpid(pid, &st, WNOHANG);
    printf("waitpid: still running %d", r);
    r = waitpid(-1, &st, 0);
    printf(", then any child %d exited %d status %d\n", r == pid, WIFEXITED(st) != 0, WEXITSTATUS(st));
    r = waitpid(-1, &st, 0); e = errno;
    printf("waitpid: no children %d %s, not a child %d\n", r, e == ECHILD ? "ECHILD" : "?", waitpid(1, &st, WNOHANG));
    // killed: the signal is in the status
    av[2] = "100000";
    fflush(stdout);
    if (!(pid = vfork())) { execve(self, av, env_hello); _exit(127); }
    av[2] = "10";
    if (!(pid2 = vfork())) { execve(self, av, env_hello); _exit(127); }
    ukill(pid, 15);
    r = waitpid(pid, &st, 0);
    printf("waitpid: killed %d signalled %d signal %d", r == pid, WIFSIGNALED(st) != 0, WTERMSIG(st));
    r = wait(&st);
    printf(", wait %d status %d\n", r == pid2, WEXITSTATUS(st));
}

static void test_vfork() {
    char *av[5];
    char kb[8];
    volatile int failed;
    int pid, r, st, fd, keep, sum;

    // exec with an environment, and the child's exit status
    av[0] = "unixtest"; av[1] = "child"; av[2] = "a"; av[3] = "b"; av[4] = 0;
    fflush(stdout);
    if (!(pid = vfork())) { execve(self, av, env_hello); _exit(127); }
    waitpid(pid, &st, 0);
    printf("vfork: exec'd child exited %d\n", WEXITSTATUS(st));

    // The parent's state below the vfork call survives a child that
    // calls deep: 1000 was pushed before vfork was called
    fflush(stdout);
    r = 1000 + vfork();
    if (r == 1000) { sum = churn(40); _exit(sum == 40 ? 5 : 6); }
    // r - 1000 is the child's id only if the 1000 survived
    printf("vfork: the parent's pending sum survived %d", waitpid(r - 1000, &st, 0) == r - 1000);
    printf(", the child churned and exited %d\n", WEXITSTATUS(st));

    // a child that fails to exec says why through the parent's local,
    // as Busybox's spawn() does, and _exits
    failed = 0;
    av[0] = "nothing";
    fflush(stdout);
    if (!(pid = vfork())) {
        execve("/bin/no-such-program", av, env_hello);
        failed = errno;
        _exit(111);
    }
    waitpid(pid, &st, 0);
    printf("vfork: exec failed %s, status %d\n", failed == ENOENT ? "ENOENT" : "?", WEXITSTATUS(st));

    // The child redirects its stdout and writes before it execs, and the
    // program it execs inherits the redirection. The parent's fd 1 is
    // its own still. A close-on-exec descriptor is the child's until it
    // execs, and not the new program's.
    keep = open("/tmp/ut", O_RDONLY);
    ucloexec(keep, 1);
    av[0] = "unixtest"; av[1] = "child"; av[2] = "redirected"; av[3] = 0;
    fflush(stdout);
    if (!(pid = vfork())) {
        fd = open("/tmp/vout", O_WRONLY | O_CREAT | O_TRUNC, 420);
        dup2(fd, 1);
        close(fd);
        say("pre-exec ");
        if (fcheck(keep)) say("has-keep ");
        execve(self, av, 0);
        _exit(127);
    }
    waitpid(pid, &st, 0);
    printf("vfork: the parent's stdout, and the child's: %s", slurp("/tmp/vout"));
    sprintf(kb, "%d", keep);
    av[1] = "fd"; av[2] = kb; av[3] = 0;
    fflush(stdout);
    if (!(pid = vfork())) { execve(self, av, 0); _exit(127); }
    waitpid(pid, &st, 0);
    close(keep);
    unlink("/tmp/vout");
}

static int alarms, usr1s, pipe_w;
static void on_alarm(int sig) { ++alarms; }
static void on_alarm_write(int sig) { ++alarms; write(pipe_w, "x", 1); }
static void on_usr1(int sig) { usr1s = usr1s * 10 + sig; }

static void test_signals() {
    struct itimerval it, old;
    sigset_t set;
    int fds[2], n, a, b;
    char c[4];

    // The handler runs while the task waits in read, and the read, which
    // waits again after it, then has what the handler wrote
    pipe(fds);
    pipe_w = fds[1];
    signal(SIGALRM, on_alarm_write);
    alarms = 0;
    memset((char *)&it, 0, sizeof(struct itimerval));
    it.it_value.tv_usec = 100000;
    setitimer(ITIMER_REAL, &it, 0);
    n = read(fds[0], c, 4);
    printf("signal: an alarm while blocked in read: handler ran %d, read %d %c\n", alarms, n, n > 0 ? c[0] : '?');
    close(fds[0]);
    close(fds[1]);

    // an interval timer fires again and again, until it is stopped
    signal(SIGALRM, on_alarm);
    alarms = 0;
    it.it_value.tv_sec = 0; it.it_value.tv_usec = 100000;
    it.it_interval.tv_sec = 0; it.it_interval.tv_usec = 100000;
    setitimer(ITIMER_REAL, &it, 0);
    while (alarms < 3) pause();
    memset((char *)&it, 0, sizeof(struct itimerval));
    setitimer(ITIMER_REAL, &it, &old);
    printf("setitimer: fired %d times, every %d ms\n", alarms, old.it_interval.tv_usec / 1000);
    a = alarm(5);
    b = alarm(0);
    printf("alarm: none set %d, then %d left, then %d\n", a, b, alarm(0));
    signal(SIGALRM, SIG_DFL);

    // raise runs the handler at once; a blocked signal waits for sigprocmask
    usr1s = 0;
    signal(SIGUSR1, on_usr1);
    raise(SIGUSR1);
    a = usr1s;
    sigemptyset(&set);
    sigaddset(&set, SIGUSR1);
    sigprocmask(SIG_BLOCK, &set, 0);
    kill(getpid(), SIGUSR1);
    b = usr1s;
    sigprocmask(SIG_UNBLOCK, &set, 0);
    printf("signal: raise %d, blocked %d, let through %d\n", a, b, usr1s);
    signal(SIGUSR1, SIG_DFL);
    a = kill(getpid(), 0);
    b = kill(99999, 0);
    printf("kill: 0 to me %d, to nobody %d %s\n", a, b, errno == ESRCH ? "ESRCH" : "?");
}

// /dev/null: nothing to read, and anything written goes
static void test_devnull() {
    struct stat st;
    char c[4];
    int fd, r, w;
    fd = open("/dev/null", O_RDWR);
    r = read(fd, c, 4);
    w = write(fd, "abc", 3);
    close(fd);
    fd = open("/dev/null", O_WRONLY | O_CREAT | O_TRUNC, 420);
    w = w * 10 + write(fd, "de", 2);
    close(fd);
    printf("/dev/null: open %d, read %d, writes %d, size %d\n", fd >= 0, r, w, stat("/dev/null", &st) == 0 ? (int)st.st_size : -1);
}

// /proc/self/exe: the program's own path, and a vfork child execs it
static void test_exe() {
    char buf[64];
    char *av[4];
    int n, pid, st;
    n = readlink("/proc/self/exe", buf, 63);
    buf[n > 0 ? n : 0] = 0;
    printf("readlink: /proc/self/exe %d %s", n, buf);
    n = readlink("/tmp", buf, 63);
    printf(", /tmp %d %s\n", n, errno == EINVAL ? "EINVAL" : "?");
    av[0] = "unixtest"; av[1] = "child"; av[2] = "via-exe"; av[3] = 0;
    fflush(stdout);
    if (!(pid = vfork())) { execve("/proc/self/exe", av, env_hello); _exit(127); }
    waitpid(pid, &st, 0);
    printf("vfork: exec of /proc/self/exe exited %d\n", WEXITSTATUS(st));
}

// the exec calls that take a list: each child is this program, as "sleep 0"
// (it exits 3) or as "child" (which says its environment)
static void test_execl() {
    int pid, st, a, b;
    fflush(stdout);
    if (!(pid = vfork())) { execl(self, "unixtest", "sleep", "0", (char *)0); _exit(127); }
    waitpid(pid, &st, 0);
    a = WEXITSTATUS(st);
    if (!(pid = vfork())) { execlp("unixtest", "unixtest", "sleep", "0", (char *)0); _exit(127); }
    waitpid(pid, &st, 0);
    b = WEXITSTATUS(st);
    if (!(pid = vfork())) { execle(self, "unixtest", "child", "via-execle", (char *)0, env_hello); _exit(127); }
    waitpid(pid, &st, 0);
    printf("execl: exited %d, execlp along PATH %d, execle %d\n", a, b, WEXITSTATUS(st));
}

// is descriptor FD open?
int fcheck(int fd) {
    struct stat st;
    return fstat(fd, &st) == 0;
}

// A pipe's write end polls POLLERR once its reader is gone, as on Linux;
// before, while there is one, POLLOUT alone
static void test_pollerr() {
    int p[2], a, b;
    struct pollfd pf;
    pipe(p);
    pf.fd = p[1]; pf.events = POLLOUT; pf.revents = 0;
    a = poll(&pf, 1, 0);
    b = pf.revents;
    close(p[0]);
    pf.revents = 0;
    pf.events = 0;
    printf("poll: a pipe's write end %d %s, its reader closed %d %s\n", a, b == POLLOUT ? "POLLOUT" : "?",
           poll(&pf, 1, 0), pf.revents == POLLERR ? "POLLERR" : "?");
    close(p[1]);
}

// A handler ends a poll that was waiting: -1 and EINTR (signal()'s handlers
// restart a read, but never a poll, as glibc has it). A poll after it waits
// its own time, not the cut one's.
static void test_poll_eintr() {
    int p[2], r, e, r2;
    struct pollfd pf;
    struct itimerval it;
    pipe(p);
    signal(SIGALRM, on_alarm);
    alarms = 0;
    memset((char *)&it, 0, sizeof(struct itimerval));
    it.it_value.tv_usec = 100000;
    setitimer(ITIMER_REAL, &it, 0);
    pf.fd = p[0]; pf.events = POLLIN; pf.revents = 0;
    errno = 0;
    r = poll(&pf, 1, 0 - 1);
    e = errno;
    r2 = poll(&pf, 1, 50);
    printf("poll: an alarm while blocked in poll: handler ran %d, poll %d %s, then a 50 ms poll %d\n",
           alarms, r, e == EINTR ? "EINTR" : "?", r2);
    signal(SIGALRM, SIG_DFL);
    close(p[0]);
    close(p[1]);
}

// unixtest statvfs PATH (F4): statvfs and fstatvfs of PATH, and whether they agree
static int statvfs_main(char *path) {
    struct statvfs sv1, sv2;
    int fd;
    fd = open(path, O_RDONLY);
    if (statvfs(path, &sv1) < 0 || fd < 0 || fstatvfs(fd, &sv2) < 0) { printf("statvfs %s: failed, errno %d\n", path, errno); return 1; }
    printf("statvfs %s: blocks %d free %d, fstatvfs the same %d\n", path, (int)sv1.f_blocks, (int)sv1.f_bfree,
           sv1.f_blocks == sv2.f_blocks && sv1.f_bsize == sv2.f_bsize && sv1.f_fsid == sv2.f_fsid);
    return 0;
}

// unixtest lockprobe PATH (F7): a write lock on all of PATH, F_SETLK; what
// F_GETLK finds in the way (its parent's); and flock, a lock of another kind
static int lockprobe(char *path) {
    struct flock fl;
    int fd, r, e, held, fr;
    fd = open(path, O_RDWR);
    fl.l_type = F_WRLCK; fl.l_whence = SEEK_SET; fl.l_start = 0; fl.l_len = 0; fl.l_pid = 0;
    r = fcntl(fd, F_SETLK, &fl); e = errno;
    fl.l_type = F_WRLCK; fl.l_whence = SEEK_SET; fl.l_start = 0; fl.l_len = 0;
    fcntl(fd, F_GETLK, &fl);
    held = fl.l_type == F_WRLCK && fl.l_pid == getppid();
    fr = flock(fd, LOCK_EX | LOCK_NB);
    if (r < 0) printf("lockprobe: setlk %s, the parent's lock seen %d, flock %d\n", e == EAGAIN ? "EAGAIN" : "?", held, fr);
    else printf("lockprobe: setlk %d, none in the way %d, flock %d\n", r, fl.l_type == F_UNLCK, fr);
    return 0;
}

// va_arg of a long long, two words of the list on a 32-bit machine, with
// others before and after it, and through a va_list's address
static long long va_next(va_list *ap) { return va_arg(*ap, long long); }
static void va_wide(char *what, ...) {
    va_list ap;
    int i;
    long long a, b;
    char *s;
    va_start(ap, what);
    i = va_arg(ap, int);
    a = va_arg(ap, long long);
    s = va_arg(ap, char *);
    b = va_next(&ap);
    printf("%s: %d %lld %s %lld", what, i, a, s, b);
    i = va_arg(ap, int);
    printf(" %d\n", i);
    va_end(ap);
}

// a list read by a function that ends its own copy, with the caller's list
// and its caller's in use; and va_end of no list
static int va_sum(int n, ...) {
    va_list ap;
    int i, s;
    va_start(ap, n);
    s = 0;
    for (i = 0; i < n; i++) s += va_arg(ap, int);
    va_end(ap);
    return s;
}
static void va_nest(char *what, ...) {
    va_list ap, own;
    int i, v;
    va_start(ap, what);
    printf("%s:", what);
    while ((v = va_arg(ap, int))) {
        va_copy(own, ap);
        i = va_arg(own, int);
        va_end(own);
        printf(" %d(%d,%d)", v, i, va_sum(5, 1000, 2000, 3000, 4000, 5000));
    }
    va_end(ap);
    own = 0;
    va_end(own);
    printf("\n");
}

// a list of many, read by a function with next to nothing on the stack: its
// own calls' lists are made from above where the arguments were gathered. The
// call in the loop is of sixteen so that it is made from below what the calls
// before this one have left: it can then only drop, and write over, this list
static void va_sixteen(int n, ...) { }
static void va_many(char *what, ...) {
    va_list ap;
    va_start(ap, what);
    while (what) {
        printf(" %s", what);
        va_sixteen(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16);
        what = va_arg(ap, char *);
    }
    va_end(ap);
    printf("\n");
}

// exit, and a return from main, write out every FILE (c4pc-exitflush):
// before, only stdout's and stderr's went, and a return from main ran no
// atexit function either, so a file never closed lost its last buffer.
// Children that write 2,500 bytes and never close the file: one returns
// from main, one calls exit, one returns with an atexit function that
// writes a file of its own; and fflush(0) of a FILE of this task's
static void ef_atexit() {
    int fd;
    fd = open("/tmp/ut-atexit", O_WRONLY | O_CREAT | O_TRUNC, 420);
    write(fd, "atexit ran\n", 11);
    close(fd);
}
static int ef_child(char *how, char *path) {
    FILE *f;
    int i;
    f = fopen(path, "w");
    i = 0;
    while (i < 2496) { fputc('a' + i % 26, f); ++i; }
    fputs("end\n", f);
    if (!strcmp(how, "atexit")) atexit(ef_atexit);
    if (!strcmp(how, "exit")) exit(0);
    return 0;
}
static int ef_size(char *path) {
    char b[512];
    int fd, n, k;
    if ((fd = open(path, O_RDONLY)) < 0) return -1;
    n = 0;
    while ((k = read(fd, b, 512)) > 0) n = n + k;
    close(fd);
    return n;
}
static void test_exitflush() {
    char *av[5], *hows[3], buf[16];
    FILE *f;
    int i, pid, st, fd, n, r;
    hows[0] = "return"; hows[1] = "exit"; hows[2] = "atexit";
    unlink("/tmp/ut-atexit");
    i = 0;
    while (i < 3) {
        av[0] = "unixtest"; av[1] = "noclose"; av[2] = hows[i]; av[3] = "/tmp/ut-noclose"; av[4] = 0;
        fflush(stdout);
        if (!(pid = vfork())) { execve(self, av, env_hello); _exit(127); }
        waitpid(pid, &st, 0);
        printf("exitflush: %s, the file never closed: %d bytes\n", hows[i], ef_size("/tmp/ut-noclose"));
        unlink("/tmp/ut-noclose");
        ++i;
    }
    n = 0;
    if ((fd = open("/tmp/ut-atexit", O_RDONLY)) >= 0) { n = read(fd, buf, 15); close(fd); }
    buf[n > 0 ? n - 1 : 0] = 0;
    printf("exitflush: the atexit function on return from main: %s\n", n > 0 ? buf : "did not run");
    unlink("/tmp/ut-atexit");
    f = fopen("/tmp/ut-flush0", "w");
    fputs("abc", f);
    r = fflush(0);
    printf("exitflush: fflush(0) %d, the file %d bytes\n", r, ef_size("/tmp/ut-flush0"));
    fclose(f);
    unlink("/tmp/ut-flush0");
}

// tcflow, tcsendbreak and ctermid (plan-perl P4); ITIMER_REAL and the
// termios constants are #defines, as a program's #if needs
static void test_termx(void) {
    char b[L_ctermid];
    int fd, a, s;
    fd = open("/tmp/ut-term", O_WRONLY | O_CREAT | O_TRUNC, 0644);
#if defined(ITIMER_REAL) && defined(TCSANOW) && defined(TCOON)
    printf("termx: ITIMER_REAL %d, TCSANOW %d, TCOON %d\n", ITIMER_REAL, TCSANOW, TCOON);
#else
    printf("termx: no #defines\n");
#endif
    a = tcflow(fd, TCOON);
    s = tcsendbreak(fd, 0);
    printf("termx: on a file, tcflow %d %s, tcsendbreak %d\n", a, errno == ENOTTY ? "ENOTTY" : "?", s);
    errno = 0;
    a = tcflow(0, 9);
    printf("termx: a bad action %d %s\n", a, errno == EINVAL ? "EINVAL" : "?");
    printf("termx: ctermid %s %s\n", ctermid(b), ctermid(0));
    close(fd);
    unlink("/tmp/ut-term");
}

// perl's tests (plan-perl P5): SIG_BLOCK and friends #defines; a relative
// opendir's dirfd, asked for after a chdir, the directory opened, not one
// of that name where the caller has gone; times' user time, counted
static void test_perlx(void) {
    char here[256], back[256];
    struct tms t0, t1;
    struct timeval a, b;
    long x;
    DIR *d;
    int fd, ok;
#if defined(SIG_BLOCK) && defined(SIG_UNBLOCK) && defined(SIG_SETMASK)
    printf("perlx: SIG_BLOCK %d, SIG_UNBLOCK %d, SIG_SETMASK %d\n", SIG_BLOCK, SIG_UNBLOCK, SIG_SETMASK);
#else
    printf("perlx: no SIG_BLOCK #defines\n");
#endif
    mkdir("/tmp/ut-dirfd", 0755);
    getcwd(here, sizeof(here));
    chdir("/tmp");
    d = opendir("ut-dirfd");
    chdir("/");
    fd = d ? dirfd(d) : -1;
    ok = fd >= 0 && fchdir(fd) == 0 && getcwd(back, sizeof(back)) && !strcmp(back, "/tmp/ut-dirfd");
    printf("perlx: dirfd after a chdir: %s\n", ok ? "the directory opened" : back);
    if (d) closedir(d);
    chdir(here);
    rmdir("/tmp/ut-dirfd");
    times(&t0);
    gettimeofday(&a, 0);
    x = 0;
    do {
        long i;
        for (i = 0; i < 100000; i++) x = x + i;
        times(&t1);
        gettimeofday(&b, 0);
    } while (t1.tms_utime <= t0.tms_utime && b.tv_sec - a.tv_sec < 10);
    printf("perlx: times: user time %s\n", t1.tms_utime > t0.tms_utime ? "counted" : "not counted");
    printf("perlx: strerror(EBUSY) %s, strerror(ECANCELED) %s\n", strerror(EBUSY), strerror(ECANCELED));
#if defined(SOCK_STREAM) && defined(SOL_SOCKET) && defined(SO_REUSEADDR) && defined(MSG_PEEK) && \
    defined(SHUT_RDWR) && defined(SOMAXCONN) && defined(IPPROTO_TCP) && defined(IP_TTL) && defined(TCP_NODELAY)
    printf("perlx: socket #defines: SOCK_STREAM %d, SO_REUSEADDR %d, IPPROTO_TCP %d, TCP_NODELAY %d\n",
           SOCK_STREAM, SO_REUSEADDR, IPPROTO_TCP, TCP_NODELAY);
#else
    printf("perlx: no socket #defines\n");
#endif
}

// an alarm whose handler has no SA_RESTART (perl's are so) cuts a waitpid
// short, EINTR, as POSIX has it; the child, waited for again, is there
// (perl's system() under alarm, t/op/alarm.t). SA_RESTART waits on.
static void test_waitpid_eintr(void) {
    struct sigaction sa;
    struct itimerval it;
    char *av[4];
    int pid, r, e, r2, st, a0;
    av[0] = "unixtest"; av[1] = "sleep"; av[2] = "1000"; av[3] = 0;
    memset((char *)&sa, 0, sizeof(sa));
    sa.sa_handler = on_alarm;
    sa.sa_flags = 0;
    sigaction(SIGALRM, &sa, 0);
    alarms = 0;
    memset((char *)&it, 0, sizeof(struct itimerval));
    it.it_value.tv_usec = 200000;
    fflush(stdout);
    if (!(pid = vfork())) { execve(self, av, env_hello); _exit(127); }
    setitimer(ITIMER_REAL, &it, 0);
    errno = 0;
    r = waitpid(pid, &st, 0);
    e = errno;
    a0 = alarms;
    r2 = waitpid(pid, &st, 0);
    printf("waitpid: an alarm without SA_RESTART: handler ran %d, waitpid %d %s, then the child %d status %d\n",
           a0, r, e == EINTR ? "EINTR" : "?", r2 == pid, WEXITSTATUS(st));
    sa.sa_flags = SA_RESTART;
    sigaction(SIGALRM, &sa, 0);
    alarms = 0;
    av[2] = "500";
    fflush(stdout);
    if (!(pid = vfork())) { execve(self, av, env_hello); _exit(127); }
    setitimer(ITIMER_REAL, &it, 0);
    r = waitpid(pid, &st, 0);
    printf("waitpid: with SA_RESTART: handler ran %d, waitpid the child %d status %d\n", alarms, r == pid, WEXITSTATUS(st));
    signal(SIGALRM, SIG_DFL);
}

int main(int argc, char **argv) {
    int ok;
    if (argc >= 3 && !strcmp(argv[1], "lockprobe")) return lockprobe(argv[2]);
    if (argc >= 3 && !strcmp(argv[1], "statvfs")) return statvfs_main(argv[2]);
    if (argc >= 2 && !strcmp(argv[1], "child")) return child_main(argc, argv);
    if (argc >= 4 && !strcmp(argv[1], "noclose")) return ef_child(argv[2], argv[3]);
    if (argc >= 3 && !strcmp(argv[1], "sleep")) { usleep(atoi(argv[2]) * 1000); return 3; }
    if (argc >= 3 && !strcmp(argv[1], "fd")) {
        printf("vfork: after exec, the close-on-exec fd %s\n", fcheck(atoi(argv[2])) ? "is open" : "is closed");
        return 0;
    }
    env_hello[0] = "GREETING=hello";
    env_hello[1] = 0;
    test_lseek();
    test_stat();
    test_append();
    test_link();
    test_rename();
    test_symlink();
    test_modes();
    test_at();
    test_dev();
    test_fifo();
    test_locks();
    test_procpid();
    test_truncate();
    test_waitpid();
    test_vfork();
    test_signals();
    test_devnull();
    test_exe();
    test_execl();
    test_pollerr();
    test_poll_eintr();
    test_exitflush();
    test_termx();
    test_perlx();
    test_waitpid_eintr();
    va_wide("va_arg", 1, 131LL, "then", -5000000000LL, 7);
    va_nest("va_end", 1, 2, 3, 4, 5, 6, 0, 0);
    va_many("many:", "a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m", "n", "o", "p", "q", "r", "s", "t",
            "u", "v", "w", "x", "y", "z", "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M", "N", (char *)0);
    // exec that fails in a task that is no vfork child changes nothing
    ok = execve("/bin/no-such-program", argv, 0);
    printf("execve: missing %d %s, still here\n", ok, errno == ENOENT ? "ENOENT" : "?");
    unlink("/tmp/ut");
    unlink("/tmp/ut3");
    printf("unixtest: done\n");
    return 0;
}
