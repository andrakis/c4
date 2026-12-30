// permtest -- file permissions (plan-users.md U2; docs/c4ix-users.md): what
// root and two users may do with files of their own and of others, the
// kernel's checks (vfs.c vfs_may) as libc's calls meet them. Root makes the
// files in DIR, owners and modes set; then each user, this program again by
// vfork and execv as that user (credtest's way, so it runs the same without
// the MMU), tries each thing and says what it got; then root again. Every
// line says what it checks. Its output is compared with permtest.txt (src/
// c4pc/tests/test-c4ix-perm.sh: in the RAM, on a disk, 32 and 64 bits).
//
//   permtest DIR            the test, as root: DIR made, and its files
//   permtest user NAME DIR  the user NAME's turn (alice, bob): their ids set
//   permtest show TAG [F]   its ids, tagged TAG; then F as access(2) (the
//                           real ids) and open (the effective) find it
//   permtest nosuid DIR     a setuid copy in DIR run as alice: on a disk
//                           mounted nosuid, her own ids
//
// The users: alice 1000, group 1000, and group 50 too; bob 1001, group 1001.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <utime.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <grp.h>

char *self = "/bin/permtest";
char *dir;
char *me;
char pb[256], pb2[256];

static char *ename(int e) {
    static char other[24];
    if (e == EACCES) return "EACCES";
    if (e == EPERM) return "EPERM";
    if (e == ENOENT) return "ENOENT";
    if (e == EEXIST) return "EEXIST";
    if (e == ENOTEMPTY) return "ENOTEMPTY";
    if (e == EBUSY) return "EBUSY";
    if (e == EXDEV) return "EXDEV";
    if (e == EROFS) return "EROFS";
    if (e == ENOTDIR) return "ENOTDIR";
    if (e == EISDIR) return "EISDIR";
    if (e == EINVAL) return "EINVAL";
    if (e == ENOEXEC) return "ENOEXEC";
    sprintf(other, "errno %d", e);
    return other;
}
// DIR/NAME, in one of two buffers
static char *at(char *name) { sprintf(pb, "%s/%s", dir, name); return pb; }
static char *at2(char *name) { sprintf(pb2, "%s/%s", dir, name); return pb2; }
// what a call gave: ok, or its errno
static void said(char *what, int r) {
    if (r < 0) printf("%s: %s: %s\n", me, what, ename(errno));
    else printf("%s: %s: ok\n", me, what);
}
static char *oct(int m) {
    static char b[8];
    sprintf(b, "%d%d%d%d", (m >> 9) & 7, (m >> 6) & 7, (m >> 3) & 7, m & 7);
    return b;
}
// NAME's mode, owner and group, as stat says them
static void mode_of(char *what, char *name) {
    struct stat st;
    if (stat(at(name), &st) < 0) { printf("%s: %s: stat %s\n", me, what, ename(errno)); return; }
    printf("%s: %s: %s %d %d\n", me, what, oct(st.st_mode & 4095), (int)st.st_uid, (int)st.st_gid);
}
static int try_open(char *name, int flags) {
    int fd;
    if ((fd = open(at(name), flags)) < 0) return -1;
    close(fd);
    return 0;
}
static int try_create(char *name) {
    int fd;
    if ((fd = open(at(name), O_WRONLY | O_CREAT | O_EXCL, 0644)) < 0) return -1;
    write(fd, "new\n", 4);
    close(fd);
    return 0;
}
static int try_dir(char *name) {
    DIR *d;
    if (!(d = opendir(at(name)))) return -1;
    closedir(d);
    return 0;
}

// this program again as ARGV says, by vfork and execv, as UID with its group
// GID and the supplementary NG of G (UID -1: as this task is). Its exit
// code, or -1 and execv's errno (the child's: it said it)
static int run(char *path, char **argv, int uid, int gid, int *g, int ng) {
    int pid, st;
    fflush(stdout);
    pid = vfork();
    if (pid == 0) {
        if (uid >= 0) {
            setgroups(ng, g);
            setresgid(gid, gid, gid);
            setresuid(uid, uid, uid);
        }
        execv(path, argv);
        _exit(200 + errno);
    }
    if (pid < 0 || waitpid(pid, &st, 0) < 0) return -1;
    st = WEXITSTATUS(st);
    if (st >= 200) { errno = st - 200; return -1; }
    return st;
}
static int alice_g[2] = { 1000, 50 };
static int bob_g[1] = { 1001 };
// PROG (in DIR) run as WHO with "show TAG F"
static void exec_as(char *what, char *prog, char *tag, char *f, int uid, int gid, int *g, int ng) {
    char *argv[5];
    char path[256];
    sprintf(path, "%s/%s", dir, prog);
    argv[0] = path; argv[1] = "show"; argv[2] = tag; argv[3] = f; argv[4] = 0;
    said(what, run(path, argv, uid, gid, g, ng));
}

// ---- root: the files ----

// NAME made with a line in it, then given UID, GID and MODE (chown first:
// it would take setuid off)
static void mk(char *name, int uid, int gid, int mode) {
    int fd;
    if ((fd = open(at(name), O_WRONLY | O_CREAT | O_TRUNC, 0600)) < 0) { printf("root: cannot make %s\n", name); return; }
    write(fd, "data\n", 5);
    close(fd);
    chown(at(name), uid, gid);
    chmod(at(name), mode);
}
static void mkd(char *name, int uid, int gid, int mode) {
    if (mkdir(at(name), 0700) < 0) printf("root: cannot make %s/\n", name);
    chown(at(name), uid, gid);
    chmod(at(name), mode);
}
// this program, copied to NAME, UID's, GID's, MODE
static void mkprog(char *name, int uid, int gid, int mode) {
    char buf[4096];
    int in, out, n;
    if ((in = open(self, O_RDONLY)) < 0 || (out = open(at(name), O_WRONLY | O_CREAT | O_TRUNC, 0700)) < 0) { printf("root: cannot copy %s\n", name); return; }
    while ((n = read(in, buf, 4096)) > 0) write(out, buf, n);
    close(in);
    close(out);
    chown(at(name), uid, gid);
    chmod(at(name), mode);
}

static void setup() {
    if (mkdir(dir, 0755) < 0 && errno != EEXIST) printf("root: cannot make %s\n", dir);
    chmod(dir, 0755);
    mk("f-own", 1000, 50, 0640);       // alice's; group 50 may read
    mk("f-grp", 0, 50, 0460);          // root's; group 50 reads and writes, nobody else
    mk("f-oth", 0, 0, 0604);           // root's; anyone reads
    mk("f-none", 0, 0, 0);             // root's; nobody but root
    mk("ownerfirst", 1000, 50, 0070);  // alice's, her group may: the owner's bits decide
    mk("f-dg", 1000, 1001, 0640);      // alice's, a group she is not in
    mk("wsuid", 0, 0, 04757);          // setuid, anyone writes it
    mk("rsuid", 0, 0, 04755);          // setuid, root's to write
    mkd("d-755", 0, 0, 0755);
    mkd("d-775", 0, 50, 0775);
    mkd("d-1777", 0, 0, 01777);
    mkd("d-x", 0, 0, 0700);            // not searchable but by root
    mk("d-x/in", 0, 0, 0644);
    mkd("d-nor", 0, 0, 0711);          // searchable, not readable
    mk("d-nor/in", 0, 0, 0644);
    mkd("d-sg", 0, 50, 02775);         // setgid: what is made there is group 50's
    mkprog("prog-644", 0, 0, 0644);    // a program without x
    mkprog("prog-755", 0, 0, 0755);
    mkprog("suid", 0, 0, 04755);       // setuid root
    mkprog("sgid", 0, 50, 02755);      // setgid 50
    printf("root: made the files\n");
    mode_of("suid's mode", "suid");
    mode_of("d-1777's mode", "d-1777");
}

// ---- a user's turn ----

static void user(int alice) {
    struct utimbuf ut;
    struct stat st;
    int fd;
    // reading and writing: owner, group, other, in Unix's order
    said("open f-own for reading", try_open("f-own", O_RDONLY));
    said("open f-own for writing", try_open("f-own", O_WRONLY));
    said("open f-grp for reading", try_open("f-grp", O_RDONLY));
    said("open f-grp for writing", try_open("f-grp", O_WRONLY));
    said("open f-oth for reading", try_open("f-oth", O_RDONLY));
    said("open f-oth for writing", try_open("f-oth", O_WRONLY));
    said("open f-oth with O_TRUNC", try_open("f-oth", O_RDONLY | O_TRUNC));
    said("open f-none for reading", try_open("f-none", O_RDONLY));
    said("open nosuch (not there) for writing", try_open("nosuch", O_WRONLY));
    said("open nosuch (not there) for reading and writing", try_open("nosuch", O_RDWR));
    said("open ownerfirst (0070, alice's) for reading", try_open("ownerfirst", O_RDONLY));
    // directories: x to look in one, r to list it, w to make or remove
    said("stat d-x/in (no x on d-x)", stat(at("d-x/in"), &st));
    said("open d-x/in", try_open("d-x/in", O_RDONLY));
    said("chdir d-x", chdir(at("d-x")));
    said("opendir d-nor (0711)", try_dir("d-nor"));
    said("stat d-nor/in", stat(at("d-nor/in"), &st));
    said("create d-755/new", try_create("d-755/new"));
    said("mkdir d-755/sub", mkdir(at("d-755/sub"), 0755));
    said(alice ? "create d-775/alice" : "create d-775/bob", try_create(alice ? "d-775/alice" : "d-775/bob"));
    // the sticky directory: anyone makes, only the owner removes
    if (alice) {
        said("create d-1777/alice", try_create("d-1777/alice"));
        said("create d-1777/gone", try_create("d-1777/gone"));
        said("unlink her own d-1777/gone", unlink(at("d-1777/gone")));
        said("rename d-775/alice to d-755/alice", rename(at("d-775/alice"), at2("d-755/alice")));
    } else {
        said("create d-1777/bob", try_create("d-1777/bob"));
        said("unlink alice's d-1777/alice", unlink(at("d-1777/alice")));
        said("rename alice's d-1777/alice", rename(at("d-1777/alice"), at2("d-1777/mine")));
        said("rename over alice's d-1777/alice", rename(at("d-1777/bob"), at2("d-1777/alice")));
        said("unlink root's f-oth (d 0755)", unlink(at("f-oth")));
    }
    // hard links of another's file: only one the caller may read and write
    said("link f-oth (read-only to us) to d-1777/l-oth", link(at("f-oth"), at2(alice ? "d-1777/l-oth-a" : "d-1777/l-oth-b")));
    said("link f-grp to d-1777/l-grp", link(at("f-grp"), at2(alice ? "d-1777/l-grp-a" : "d-1777/l-grp-b")));
    // modes and owners: the owner's to change
    said("chmod f-own 0600", chmod(at("f-own"), 0600));
    said("chmod f-oth 0666", chmod(at("f-oth"), 0666));
    said("chmod f-dg 02640", chmod(at("f-dg"), 02640));
    mode_of("f-dg after (setgid kept only by its group's members)", "f-dg");
    said("chown f-own to 1001", chown(at("f-own"), 1001, -1));
    said("chgrp f-own 50", chown(at("f-own"), -1, 50));
    said("chgrp f-own 1001", chown(at("f-own"), -1, 1001));
    mode_of("f-own after", "f-own");
    // times: "now" for anyone who may write it, a time given for its owner
    said("utime f-grp now", utime(at("f-grp"), 0));
    ut.actime = 1000000000; ut.modtime = 1000000000;
    said("utime f-grp to a time", utime(at("f-grp"), &ut));
    said("utime f-oth now", utime(at("f-oth"), 0));
    // access: the real ids
    said("access f-oth R_OK", access(at("f-oth"), R_OK));
    said("access f-oth W_OK", access(at("f-oth"), W_OK));
    said("access f-none R_OK", access(at("f-none"), R_OK));
    said("access prog-755 X_OK", access(at("prog-755"), X_OK));
    said("access prog-644 X_OK", access(at("prog-644"), X_OK));
    said("access d-x/in F_OK", access(at("d-x/in"), F_OK));
    // running programs: x needed; setuid and setgid give the file's ids
    exec_as("run prog-644", "prog-644", "prog-644", "f-none", -1, 0, 0, 0);
    exec_as("run prog-755", "prog-755", "prog-755", "f-none", -1, 0, 0, 0);
    exec_as("run suid (04755 root)", "suid", "suid", "f-none", -1, 0, 0, 0);
    exec_as("run sgid (02755 group 50)", "sgid", "sgid", "f-grp", -1, 0, 0, 0);
    // a setgid directory: what is made there is its group's
    if (alice) {
        said("mkdir d-sg/sub", mkdir(at("d-sg/sub"), 0777));
        said("create d-sg/f", try_create("d-sg/f"));
        mode_of("d-sg/sub", "d-sg/sub");
        mode_of("d-sg/f", "d-sg/f");
    }
    // a write by anyone but root takes setuid off
    if (!alice) {
        if ((fd = open(at("wsuid"), O_WRONLY | O_APPEND)) >= 0) { write(fd, "more\n", 5); close(fd); said("write wsuid", 0); }
        else said("write wsuid", -1);
        mode_of("wsuid after", "wsuid");
    }
    said("chroot d-755", chroot(at("d-755")));
}

// ---- root, after ----

static void root_after() {
    struct stat st;
    int fd;
    said("open f-none for reading", try_open("f-none", O_RDONLY));
    said("open f-none for writing", try_open("f-none", O_WRONLY));
    said("stat d-x/in", stat(at("d-x/in"), &st));
    said("opendir d-nor", try_dir("d-nor"));
    said("access f-none X_OK (no x bit)", access(at("f-none"), X_OK));
    said("access prog-644 X_OK (a program)", access(at("prog-644"), X_OK));
    exec_as("run prog-644", "prog-644", "root-644", "f-none", -1, 0, 0, 0);
    said("unlink bob's d-1777/bob", unlink(at("d-1777/bob")));
    said("unlink alice's d-1777/alice", unlink(at("d-1777/alice")));
    if ((fd = open(at("rsuid"), O_WRONLY | O_APPEND)) >= 0) { write(fd, "more\n", 5); close(fd); said("write rsuid", 0); }
    else said("write rsuid", -1);
    mode_of("rsuid after root's write", "rsuid");
    said("chown rsuid 0:0", chown(at("rsuid"), 0, 0));
    mode_of("rsuid after chown", "rsuid");
    mode_of("f-own", "f-own");
    mode_of("f-grp", "f-grp");
}

static int show(char *tag, char *f) {
    int r, e, s, fd;
    me = tag;
    getresuid(&r, &e, &s);
    printf("%s: uid %d %d %d\n", tag, r, e, s);
    getresgid(&r, &e, &s);
    printf("%s: gid %d %d %d\n", tag, r, e, s);
    if (f) {
        said("access (the real ids) R_OK", access(f, R_OK));
        if ((fd = open(f, O_RDONLY)) >= 0) close(fd);
        said("open (the effective) for reading", fd);
    }
    return 0;
}

int main(int argc, char **argv) {
    char *a[5];
    int r;
    if (argc >= 3 && !strcmp(argv[1], "show")) {
        // F is in the directory the program is in
        if (argc >= 4) {
            dir = strdup(argv[0]);
            if (strrchr(dir, '/')) *strrchr(dir, '/') = 0;
            return show(argv[2], at(argv[3]));
        }
        return show(argv[2], 0);
    }
    if (argc >= 4 && !strcmp(argv[1], "user")) {
        me = argv[2];
        dir = argv[3];
        printf("%s: start\n", me);
        user(!strcmp(me, "alice"));
        return 0;
    }
    if (argc >= 3 && !strcmp(argv[1], "nosuid")) {
        dir = argv[2];
        me = "nosuid";
        mkdir(dir, 0755);
        mkprog("suid", 0, 0, 04755);
        exec_as("run suid as alice", "suid", "nosuid", 0, 1000, 1000, alice_g, 2);
        return 0;
    }
    if (argc != 2) { fprintf(stderr, "usage: permtest DIR\n"); return 2; }
    dir = argv[1];
    me = "root";
    printf("permtest: start\n");
    setup();
    a[0] = self; a[1] = "user"; a[2] = "alice"; a[3] = dir; a[4] = 0;
    r = run(self, a, 1000, 1000, alice_g, 2);
    printf("root: alice's turn: %d\n", r);
    a[2] = "bob";
    r = run(self, a, 1001, 1001, bob_g, 1);
    printf("root: bob's turn: %d\n", r);
    root_after();
    printf("permtest: done\n");
    return 0;
}
