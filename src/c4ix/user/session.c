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
//                                   graphical login (desktop --greeter, run
//                                   as the greeter user) asks who, this
//                                   checks the password, then their PROG as
//                                   -d runs it; and again when it ends. -a:
//                                   the first time, USER's at once
//                                   (autologin, once a boot)
//
// The child becomes USER the way login does: its groups from /etc/group,
// its gid and uid (all three each), HOME, USER, LOGNAME and SHELL from
// /etc/passwd, PATH the shell's, C4IX_SESSION=1 (the desktop then says Log
// Out), the current directory its home (or /, said, where there is none), and
// no descriptor but 0, 1 and 2. Root's only. Without the MMU no user but root
// may log in (plan-users decision 7): refused, saying why.
#include "c4ix_user.h"

extern long __c4ix_sys(int num, long a, long b, long c);   // libc4ix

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
static int groups_of(char *user, int gid, long *g) {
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
    long g[NG];
    int ng;
    long id[3];
    int k;
    char *env[8];
    if (!pw_find(user)) { ufprintf(STDERR, "%s: no user %s\n", me, user); return 1; }
    ng = groups_of(user, f_gid, g);
    if (__c4ix_sys(SYS_CRED, CR_SETGROUPS, (long)g, ng) != 0) { ufprintf(STDERR, "%s: cannot set %s's groups\n", me, user); return 1; }
    id[0] = f_gid; id[1] = f_gid; id[2] = f_gid;
    if (__c4ix_sys(SYS_CRED, CR_SETRESGID, (long)id, 0) != 0) { ufprintf(STDERR, "%s: cannot become group %d\n", me, f_gid); return 1; }
    id[0] = f_uid; id[1] = f_uid; id[2] = f_uid;
    if (__c4ix_sys(SYS_CRED, CR_SETRESUID, (long)id, 0) != 0) { ufprintf(STDERR, "%s: cannot become %s\n", me, user); return 1; }
    if (f_uid && ugeteuid() != f_uid) { ufprintf(STDERR, "%s: not %s after all\n", me, user); return 1; }
    ustrcpy(ustrcpy(e_home, "HOME=") - 1, f_home);
    ustrcpy(ustrcpy(e_user, "USER=") - 1, user);
    ustrcpy(ustrcpy(e_logname, "LOGNAME=") - 1, user);
    ustrcpy(ustrcpy(e_shell, "SHELL=") - 1, f_shell[0] ? f_shell : "/bin/sh");
    env[0] = e_home; env[1] = e_user; env[2] = e_logname; env[3] = e_shell; env[4] = e_path; env[5] = e_sess; env[6] = 0;
    if (!f_home[0] || uchdir(f_home) < 0) {
        // (a system user's /nonexistent, the greeter's: no word of it)
        if (ustrcmp(f_home, "/nonexistent")) ufprintf(STDERR, "%s: %s has no home (%s): starting in /\n", me, user, f_home);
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
// ---- the graphical login (plan-nonroot.md NR4) ----
// desktop --greeter draws the login box as the greeter user (uid 83, no
// shell, its password locked; nobody where an older /etc has no greeter),
// given the seat so that it may have the display, and nothing of root's:
// what it is told comes down a pipe on its standard input, what it asks goes
// up one on its standard output. It asks "try NAME", then a line with the
// password; this answers "ok" (it then ends, and NAME's session starts) or
// "no WHY", which it shows. The password is checked here, as root, by
// Busybox's cryptpw, given it through a pipe (never an argument, which
// /proc/N/cmdline would show anyone), against /etc/shadow, and wiped once
// checked. A wrong one: the next try waits 2 s, and 3 s more for each wrong
// one in a row after it, held here whatever the greeter does. Each try is
// logged to /var/log/auth.log, root's alone. "power shutdown" and "power
// reboot" are its Shut Down and Restart.
enum { G_APPEND = 4096 };   // the kernel's C4IX_O_APPEND
static char *G_NOMMU = "This machine has no MMU: only root logs in here.";
static char *G_WRONG = "Wrong name or password.";
static int g_fails, g_wait_until;
static char g_buf[16385];

static void wipe(char *p, int n) { while (n-- > 0) *p++ = 0; }
// N bytes from S to D, forwards (D before S where they overlap)
static void g_move(char *d, char *s, int n) { while (n-- > 0) *d++ = *s++; }
static void g_log(char *what, char *name) {
    int fd;
    umkdir("/var");
    umkdir("/var/log");
    if ((fd = uopen3("/var/log/auth.log", O_WR + O_CREATE + G_APPEND, 384 | UMODE_GIVEN)) < 0) return;
    write(fd, "greeter: ", 9);
    write(fd, what, ustrlen(what));
    write(fd, " ", 1);
    write(fd, name, ustrlen(name));
    write(fd, "\n", 1);
    uclose(fd);
}
// the ':' line of FILE whose first field is NAME, into OUT (N): 1, or 0
static int g_line(char *file, char *name, char *out, int n) {
    char *p;
    int k, len, got;
    got = 0;
    if ((k = uslurp(file, g_buf, 16384)) > 0) {
        g_buf[k] = 0;
        len = ustrlen(name);
        p = g_buf;
        while (*p && !got) {
            if (!ustrncmp(p, name, len) && p[len] == ':') {
                k = 0;
                while (p[k] && p[k] != 10 && k < n - 1) { out[k] = p[k]; ++k; }
                out[k] = 0;
                got = 1;
            }
            while (*p && *p != 10) ++p;
            if (*p) ++p;
        }
    }
    wipe(g_buf, 16385);
    return got;
}
// field K of a ':' line, into OUT (N)
static void g_field(char *l, int k, char *out, int n) {
    int i;
    while (k > 0 && *l) { if (*l == ':') --k; ++l; }
    i = 0;
    while (*l && *l != ':' && i < n - 1) out[i++] = *l++;
    out[i] = 0;
}
// PW right for NAME: Busybox's cryptpw, the hash's method and salt, the
// password on its standard input; its output held to the hash. 1, or 0
static int g_check(char *name, char *pw) {
    char line[512], hash[256], salt[160], got[256], *av[8];
    long in[2], out[2];
    int s0, s1, pid, n, k, last, ok;
    if (!g_line("/etc/shadow", name, line, 512)) return 0;
    g_field(line, 1, hash, 256);
    wipe(line, 512);
    if (hash[0] != '$' || (hash[1] != '5' && hash[1] != '6') || hash[2] != '$') { wipe(hash, 256); return 0; }
    // the salt: between "$N$" and the last '$' (rounds=N$SALT too)
    last = 0; k = 3;
    while (hash[k]) { if (hash[k] == '$') last = k; ++k; }
    if (last <= 3 || last - 3 >= 159) { wipe(hash, 256); return 0; }
    k = 0;
    while (k < last - 3) { salt[k] = hash[3 + k]; ++k; }
    salt[k] = 0;
    if (upipe(in) < 0) { wipe(hash, 256); return 0; }
    if (upipe(out) < 0) { uclose(in[0]); uclose(in[1]); wipe(hash, 256); return 0; }
    av[0] = "cryptpw"; av[1] = "-m"; av[2] = hash[1] == '5' ? "sha256" : "sha512"; av[3] = "-S"; av[4] = salt; av[5] = 0;
    s0 = udup(0); s1 = udup(1);
    udup2(in[0], 0); udup2(out[1], 1);
    pid = spawn("/bin/busybox", 5, av);
    udup2(s0, 0); udup2(s1, 1);
    uclose(s0); uclose(s1); uclose(in[0]); uclose(out[1]);
    if (pid < 0) { uclose(in[1]); uclose(out[0]); wipe(hash, 256); return 0; }
    write(in[1], pw, ustrlen(pw));
    write(in[1], "\n", 1);
    uclose(in[1]);
    n = 0;
    while (n < 255 && (k = uread(out[0], got + n, 255 - n)) > 0) n = n + k;
    uclose(out[0]);
    uwait(pid);
    got[n] = 0;
    while (n > 0 && (got[n - 1] == 10 || got[n - 1] == 13)) got[--n] = 0;
    ok = n > 0 && !ustrcmp(got, hash);
    wipe(got, 256);
    wipe(hash, 256);
    wipe(salt, 160);
    return ok;
}
// NAME may log in here: a user with a shell (not /bin/false nor nologin);
// and, without the MMU, root alone (plan-users decision 7). 0, or what is wrong
static char *g_may(char *name) {
    char line[512], f[256];
    if (!name[0]) return "Type your name.";
    if (!g_line("/etc/passwd", name, line, 512)) return G_WRONG;
    g_field(line, 6, f, 256);
    if (!f[0] || !ustrcmp(f, "/bin/false") || !ustrcmp(f, "/sbin/nologin") || !ustrcmp(f, "/usr/sbin/nologin")) return G_WRONG;
    g_field(line, 2, f, 256);
    if (!(__c4_info() & C4I_MMU) && ustrcmp(f, "0")) return G_NOMMU;
    return 0;
}
static void g_say(int fd, char *a, char *b) {
    write(fd, a, ustrlen(a));
    if (b) write(fd, b, ustrlen(b));
    write(fd, "\n", 1);
}
// the password PW given for TRY: "ok" or "no WHY" to the greeter (FD); 1 if
// TRY logs in (into NAME)
static int g_answer(int fd, char *try, char *pw, char *name) {
    char *why;
    if (__time() - g_wait_until < 0) { g_say(fd, "no Wait a moment, then try again.", 0); return 0; }
    why = g_may(try);
    if (!why && g_check(try, pw)) {
        g_log("logged in:", try);
        g_fails = 0;
        ustrcpy(name, try);
        g_say(fd, "ok", 0);
        return 1;
    }
    g_log("refused:", try[0] ? try : "(no name)");
    g_wait_until = __time() + 2000 + 3000 * g_fails;
    ++g_fails;
    g_say(fd, "no ", why == G_NOMMU ? why : G_WRONG);
    return 0;
}
// one run of the greeter: who logged in, into NAME (33). 1 if one did
static int greet(char *name) {
    char buf[600], line[200], try[40], *gv[6], *gu, *av[2];
    long req[2], ans[2];
    int s0, s1, pid, n, k, i, uid, want_pw;
    name[0] = 0;
    gu = "greeter";
    if (!pw_find(gu) || !f_uid) {
        gu = "nobody";
        if (!pw_find(gu) || !f_uid) { ufprintf(STDERR, "%s: no greeter user (nor nobody) in /etc/passwd\n", me); return 0; }
    }
    uid = f_uid;
    if (upipe(req) < 0) return 0;
    if (upipe(ans) < 0) { uclose(req[0]); uclose(req[1]); return 0; }
    gv[0] = "session"; gv[1] = "-x"; gv[2] = gu; gv[3] = "/bin/desktop"; gv[4] = "--greeter"; gv[5] = 0;
    s0 = udup(0); s1 = udup(1);
    udup2(ans[0], 0); udup2(req[1], 1);
    __c4ix_sys(SYS_CRED, CR_SEAT, uid, 0);
    pid = spawn("/bin/session", 5, gv);
    udup2(s0, 0); udup2(s1, 1);
    uclose(s0); uclose(s1); uclose(ans[0]); uclose(req[1]);
    if (pid < 0) { __c4ix_sys(SYS_CRED, CR_SEAT, 0, 0); uclose(req[0]); uclose(ans[1]); return 0; }
    n = 0; want_pw = 0; try[0] = 0;
    while ((k = uread(req[0], buf + n, 599 - n)) > 0) {
        n = n + k;
        for (;;) {
            i = 0;
            while (i < n && buf[i] != 10) ++i;
            if (i == n) break;
            k = i < 199 ? i : 199;
            g_move(line, buf, k);
            line[k] = 0;
            ++i;
            g_move(buf, buf + i, n - i);
            wipe(buf + n - i, i);
            n = n - i;
            if (want_pw) {
                // the password's line
                want_pw = 0;
                if (!name[0]) g_answer(ans[1], try, line, name);
            } else if (ustarts(line, "try ")) {
                // a name as adduser takes it: a-z, 0-9, _ and -, at most 32
                k = 0; i = 4;
                while (k < 32 && ((line[i] >= 'a' && line[i] <= 'z') || (line[i] >= '0' && line[i] <= '9') || line[i] == '_' || line[i] == '-')) try[k++] = line[i++];
                try[k] = 0;
                want_pw = 1;
            } else if (!ustrcmp(line, "power shutdown") || !ustrcmp(line, "power reboot")) {
                av[0] = line[6] == 'r' ? "reboot" : "shutdown"; av[1] = 0;
                spawn(line[6] == 'r' ? "/bin/reboot" : "/bin/shutdown", 1, av);
            } else if (ustarts(line, "desktop")) ufprintf(STDERR, "%s\n", line);   // the greeter's complaint: why it could not start
            wipe(line, 200);
        }
        if (n >= 599) { wipe(buf, 600); n = 0; want_pw = 0; }   // a line too long: dropped
    }
    wipe(buf, 600);
    uclose(req[0]);
    uclose(ans[1]);
    uwait(pid);
    __c4ix_sys(SYS_CRED, CR_SEAT, 0, 0);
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
