// C4IX userland: session -- a session as a user, started by root (plan-nonroot.md
// NR3, docs/c4ix-users.md "A user's desktop"). init runs it for the display's
// automatic login; the graphical login will too (NR4).
//
//   session -d USER PROG [ARG]...   the display's: the seat to USER, PROG run
//                                   as USER and waited for, the seat back to
//                                   root when it ends
//   session USER PROG [ARG]...      the same without the seat
//   session -g [-a USER] PROG [ARG]...
//                                   the display's, for good (NR4): the
//                                   graphical login (desktop --greeter) asks
//                                   who, then their PROG as -d runs it; and
//                                   again when it ends. -a: the first time,
//                                   USER's at once (autologin, once a boot)
//
// The child becomes USER the way login does: its groups from /etc/group,
// its gid and uid (all three each), HOME, USER, LOGNAME and SHELL from
// /etc/passwd, PATH the shell's, C4IX_SESSION=1 (the desktop then says Log
// Out), the current directory its home (or /, said, where there is none), and
// no descriptor but 0, 1 and 2. Root's only. Without the MMU no user but root
// may log in (plan-users decision 7): refused, saying why.
#include "c4ix_user.h"

extern int __c4ix_sys(int num, int a, int b, int c);   // libc4ix

enum { NG = 32, LINE = 512, C4I_MMU = 0x80000 };
static char *me = "session";
static char l_home[LINE], l_shell[LINE];
static char *f_name, *f_home, *f_shell;
static int f_uid, f_gid;

static int usage() {
    ufprintf(STDERR, "usage: session [-d] USER PROG [ARG]...   PROG as USER (-d: the display's, with the seat)\n");
    ufprintf(STDERR, "       session -g [-a USER] PROG [ARG]...   the display's logins, for good (-a: USER's first)\n");
    return 2;
}

// field K (0 the first) of the ':' line L, cut there: the line is ours
static char *field(char *l, int k) {
    char *p;
    while (k > 0 && *l) { if (*l == ':') --k; ++l; }
    p = l;
    while (*p && *p != ':' && *p != 10) ++p;
    *p = 0;
    return l;
}
// USER's /etc/passwd line into the f_ fields: 1, or 0 when there is none
static int pw_find(char *user) {
    char buf[8192], *p, *q;
    int n, len, k;
    if ((n = uslurp("/etc/passwd", buf, 8191)) <= 0) return 0;
    buf[n] = 0;
    len = ustrlen(user);
    p = buf;
    while (*p) {
        if (!ustrncmp(p, user, len) && p[len] == ':') {
            // NAME:PASSWORD:UID:GID:GECOS:HOME:SHELL: the line twice, its
            // home cut out of one copy and its shell out of the other
            q = p; k = 0;
            while (*q && *q != 10 && k < LINE - 1) { l_home[k] = *q; l_shell[k] = *q; ++k; ++q; }
            l_home[k] = 0; l_shell[k] = 0;
            f_home = field(l_home, 5);
            f_shell = field(l_shell, 6);
            f_name = user;
            q = p + len + 1;
            while (*q && *q != ':') ++q;
            if (*q != ':' || q[1] < '0' || q[1] > '9') return 0;
            f_uid = uatoi(q + 1);
            ++q;
            while (*q >= '0' && *q <= '9') ++q;
            if (*q != ':' || q[1] < '0' || q[1] > '9') return 0;
            f_gid = uatoi(q + 1);
            return 1;
        }
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    return 0;
}
// USER's groups: its own, and each /etc/group line naming it among the
// members (NAME:x:GID:a,b,c)
static int groups_of(char *user, int gid, int *g) {
    char buf[8192], *p, *m, *gp;
    int n, ng, len, id, k;
    ng = 0;
    g[ng++] = gid;
    if ((n = uslurp("/etc/group", buf, 8191)) <= 0) return ng;
    buf[n] = 0;
    len = ustrlen(user);
    p = buf;
    while (*p && ng < NG) {
        // past NAME and PASSWORD to GID, then the members
        k = 0; gp = p;
        while (*gp && *gp != 10 && k < 2) { if (*gp == ':') ++k; ++gp; }
        if (k == 2 && *gp >= '0' && *gp <= '9') {
            id = uatoi(gp);
            m = gp;
            while (*m && *m != ':' && *m != 10) ++m;
            if (*m == ':') {
                ++m;
                while (*m && *m != 10) {
                    if (!ustrncmp(m, user, len) && (m[len] == ',' || m[len] == 10 || m[len] == 0)) {
                        k = 0;
                        while (k < ng && g[k] != id) ++k;
                        if (k == ng) g[ng++] = id;
                        break;
                    }
                    while (*m && *m != ',' && *m != 10) ++m;
                    if (*m == ',') ++m;
                }
            }
        }
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    return ng;
}

static char e_home[300], e_user[64], e_logname[72], e_shell[300];
static char *e_path = "PATH=/bin:/usr/bin:/usr/games/bin";
static char *e_sess = "C4IX_SESSION=1";

// the child's half: become the user, and run PROG
static int become(char *user, int argc, char **argv) {
    int g[NG], ng, id[3], k;
    char *env[8];
    if (!pw_find(user)) { ufprintf(STDERR, "%s: no user %s\n", me, user); return 1; }
    ng = groups_of(user, f_gid, g);
    if (__c4ix_sys(SYS_CRED, CR_SETGROUPS, (int)g, ng) != 0) { ufprintf(STDERR, "%s: cannot set %s's groups\n", me, user); return 1; }
    id[0] = f_gid; id[1] = f_gid; id[2] = f_gid;
    if (__c4ix_sys(SYS_CRED, CR_SETRESGID, (int)id, 0) != 0) { ufprintf(STDERR, "%s: cannot become group %d\n", me, f_gid); return 1; }
    id[0] = f_uid; id[1] = f_uid; id[2] = f_uid;
    if (__c4ix_sys(SYS_CRED, CR_SETRESUID, (int)id, 0) != 0) { ufprintf(STDERR, "%s: cannot become %s\n", me, user); return 1; }
    if (f_uid && ugeteuid() != f_uid) { ufprintf(STDERR, "%s: not %s after all\n", me, user); return 1; }
    ustrcpy(ustrcpy(e_home, "HOME=") - 1, f_home);
    ustrcpy(ustrcpy(e_user, "USER=") - 1, user);
    ustrcpy(ustrcpy(e_logname, "LOGNAME=") - 1, user);
    ustrcpy(ustrcpy(e_shell, "SHELL=") - 1, f_shell[0] ? f_shell : "/bin/sh");
    env[0] = e_home; env[1] = e_user; env[2] = e_logname; env[3] = e_shell; env[4] = e_path; env[5] = e_sess; env[6] = 0;
    if (!f_home[0] || uchdir(f_home) < 0) {
        ufprintf(STDERR, "%s: %s has no home (%s): starting in /\n", me, user, f_home);
        uchdir("/");
    }
    k = 3;
    while (k < 64) { uclose(k); ++k; }
    uexecve(argv[0], argv, env);
    ufprintf(STDERR, "%s: cannot run %s\n", me, argv[0]);
    return 1;
}

// one session of USER's on the display: the seat theirs, PROG (AV from 3,
// K words) run as them and waited for, the seat back to root. Its status
static int run_seat(char *user, char **av, int k) {
    int pid, rc;
    av[0] = "session"; av[1] = "-x"; av[2] = user; av[k] = 0;
    __c4ix_sys(SYS_CRED, CR_SEAT, f_uid, 0);
    if ((pid = spawn("/bin/session", k, av)) < 0) { ufprintf(STDERR, "%s: cannot start /bin/session\n", me); rc = 1; }
    else rc = uwait(pid);
    __c4ix_sys(SYS_CRED, CR_SEAT, 0, 0);
    return rc;
}
// the graphical login: desktop --greeter, its output read for the line
// "greeter: login NAME" (its last, as it ends), into NAME (33). 1 if one came
static int greet(char *name) {
    char buf[512], *p, *gv[3];
    int fd[2], s1, pid, n, k;
    name[0] = 0;
    if (upipe(fd) < 0) return 0;
    gv[0] = "desktop"; gv[1] = "--greeter"; gv[2] = 0;
    s1 = udup(1);
    udup2(fd[1], 1);
    pid = spawn("/bin/desktop", 2, gv);
    udup2(s1, 1);
    uclose(s1); uclose(fd[1]);
    if (pid < 0) { uclose(fd[0]); return 0; }
    n = 0;
    while (n < 511 && (k = uread(fd[0], buf + n, 511 - n)) > 0) n = n + k;
    while (uread(fd[0], buf, 1) > 0) ;
    uclose(fd[0]);
    uwait(pid);
    buf[n] = 0;
    p = buf;
    while (*p) {
        if (ustarts(p, "greeter: login ")) {
            p = p + 15; k = 0;
            while (k < 32 && ((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_' || *p == '-')) name[k++] = *p++;
            name[k] = 0;
        }
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    return name[0] != 0;
}
// session -g: the display's, for good
static int greeter_loop(char *first, int argc, char **argv) {
    char *av[40], name[40];
    int k, i, quick, t;
    quick = 0;
    for (;;) {
        if (first) { ustrcpy(name, first); first = 0; }
        else {
            t = __time();
            if (!greet(name)) {
                // the greeter cannot run (no display, out of memory): not for ever
                if (__time() - t < 3000 && ++quick >= 3) { ufprintf(STDERR, "%s: the graphical login will not start: the display is left\n", me); return 1; }
                umsleep(1000);
                continue;
            }
            quick = 0;
        }
        if (!pw_find(name)) { ufprintf(STDERR, "%s: no user %s\n", me, name); continue; }
        if (f_uid && !(__c4_info() & C4I_MMU)) { ufprintf(STDERR, "%s: %s: this machine has no MMU: only root logs in here\n", me, name); continue; }
        k = 3; i = 0;
        while (i < argc && k < 39) av[k++] = argv[i++];
        run_seat(name, av, k);
    }
}

int main(int argc, char **argv) {
    char *av[40];
    int i, k, seat, pid, rc;
    seat = 0;
    i = 1;
    if (i < argc && !ustrcmp(argv[i], "-g")) {
        char *first;
        first = 0;
        ++i;
        if (i + 1 < argc && !ustrcmp(argv[i], "-a")) { first = argv[i + 1]; i = i + 2; }
        if (i >= argc) return usage();
        if (!uroot(me, "run the display's logins")) return 1;
        return greeter_loop(first, argc - i, argv + i);
    }
    if (i < argc && !ustrcmp(argv[i], "-d")) { seat = 1; ++i; }
    // -x: the child's half (this program, started by its parent below)
    if (i < argc && !ustrcmp(argv[i], "-x")) {
        if (ugeteuid()) return 1;
        if (i + 2 >= argc) return usage();
        return become(argv[i + 1], argc - i - 2, argv + i + 2);
    }
    if (i + 1 >= argc) return usage();
    if (!uroot(me, "start another user's session")) return 1;
    if (!pw_find(argv[i])) { ufprintf(STDERR, "%s: no user %s\n", me, argv[i]); return 1; }
    if (f_uid && !(__c4_info() & C4I_MMU)) {
        ufprintf(STDERR, "%s: %s: this machine has no MMU, so one user's memory is every user's: only root logs in here\n", me, argv[i]);
        return 1;
    }
    k = 0;
    av[k++] = "session"; av[k++] = "-x"; av[k++] = argv[i];
    ++i;
    while (i < argc && k < 39) av[k++] = argv[i++];
    av[k] = 0;
    if (seat) __c4ix_sys(SYS_CRED, CR_SEAT, f_uid, 0);
    if ((pid = spawn("/bin/session", k, av)) < 0) {
        ufprintf(STDERR, "%s: cannot start /bin/session\n", me);
        rc = 1;
    } else rc = uwait(pid);
    // the session over: the display is root's again (as init gives it back
    // after a console login)
    if (seat) __c4ix_sys(SYS_CRED, CR_SEAT, 0, 0);
    return rc;
}
