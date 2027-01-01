// C4IX userland: ftpserver -- files to and from this machine over FTP, as
// WinSCP, FileZilla, curl or any FTP client asks for them: Busybox's ftpd,
// started by Busybox's tcpsvd for each connection, run in the background
// (docs/c4pc-network.md "Copying files: FTP", docs/busybox-port.md 10).
//
//   ftpserver [-p PORT] [-r] [-a] [DIR]   serve DIR (default /home) on PORT
//                                         (default 21), and say how to connect
//   ftpserver stop [-p PORT]              stop it (every one, if no -p)
//   ftpserver status                      the ones running
//
// Logins are by a user's own name and password, and Busybox's ftpd becomes
// that user (docs/c4ix-users.md); -a takes anonymous logins too, any name and
// password, as the ftp user (nobody where there is none). Each
// login sees DIR as / and nothing above it. Uploads, new folders, renames
// and deletes are allowed; -r makes it read-only. Passive and active mode
// both work.
//
// The MMU's Busybox (/usr/busybox/mmu/bin) when the MMU is on, where ftpd
// forks; the NOMMU one (/usr/busybox/bin) when it is not. What tcpsvd and
// ftpd log goes to /tmp/ftpserver-PORT.log, tcpsvd's task id to
// /tmp/ftpserver-PORT.pid (with the line it was started by), which stop
// and status read.

#include "c4ix_user.h"
#include "c4ix_net.h"

enum { C4I_MMU = 0x80000, SIGTERM = 15 };

static char *me = "ftpserver";

static int usage() {
    ufprintf(STDERR, "usage: ftpserver [-p PORT] [-r] [-a] [DIR]   serve DIR (default /home) over FTP\n");
    ufprintf(STDERR, "       ftpserver stop [-p PORT]            stop it (every one if no -p)\n");
    ufprintf(STDERR, "       ftpserver status                    the ones running\n");
    return 2;
}

static void file_of(char *out, int port, char *ext) {
    char n[12];
    out = ustpcpy(out, "/tmp/ftpserver-");
    out = ustpcpy(out, uitoa(port, n));
    ustpcpy(out, ext);
}

// task PID there and not ended
static int alive(int pid) {
    long info[TASKINFO_WORDS];
    int i;
    i = 0;
    while (utaskinfo(i, info)) {
        if (info[0] == pid) return info[2] != TS_ZOMBIE;
        ++i;
    }
    return 0;
}

// the server on PORT: its tcpsvd's task id, its line into LINE (if not
// 0); 0 if none is running (a pid file left by one that ended is removed)
static int running(int port, char *line) {
    char path[40], buf[300], *p;
    int pid;
    file_of(path, port, ".pid");
    if (uslurp(path, buf, 300) <= 0) return 0;
    pid = uatoi(buf);
    if (pid <= 0 || !alive(pid)) { uunlink(path); return 0; }
    if (line) {
        p = buf;
        while (*p && *p != '\n') ++p;
        if (*p) ++p;
        ustrcpy(line, p);
        p = line;
        while (*p && *p != '\n') ++p;
        *p = 0;
    }
    return pid;
}

// each port with a pid file in /tmp, FN(port) for it; how many
static int each_server(int (*fn)(int)) {
    char name[UNAME_BUF];
    int i, n, k, port;
    i = 0;
    n = 0;
    while ((k = udirent("/tmp", i, name)) >= 0) {
        ++i;
        if (k || !ustarts(name, "ftpserver-") || ustrlen(name) < 15) continue;
        if (ustrcmp(name + ustrlen(name) - 4, ".pid")) continue;
        port = uatoi(name + 10);
        if (port > 0 && running(port, 0)) { fn(port); ++n; }
    }
    return n;
}

static int stop_one(int port) {
    char path[40];
    int pid, k;
    if (!(pid = running(port, 0))) { uprintf("%s: none on port %d\n", me, port); return 1; }
    ukill(pid, SIGTERM);
    k = 0;
    while (k < 40 && alive(pid)) { umsleep(50); ++k; }
    if (alive(pid)) ukill(pid, 9);
    file_of(path, port, ".pid");
    uunlink(path);
    uprintf("%s: stopped the one on port %d (task %d); logins already open end with their connections\n", me, port, pid);
    return 0;
}

static int status_one(int port) {
    char line[300];
    int pid;
    if ((pid = running(port, line))) uprintf("%s: port %d, task %d: %s\n", me, port, pid, line);
    return 0;
}

// /etc/passwd has user NAME
static int has_user(char *name) {
    char buf[8192], *p;
    int n, len;
    if ((n = uslurp("/etc/passwd", buf, 8191)) <= 0) return 0;
    buf[n] = 0;
    len = ustrlen(name);
    p = buf;
    while (*p) {
        if (!ustrncmp(p, name, len) && p[len] == ':') return 1;
        while (*p && *p != '\n') ++p;
        if (*p) ++p;
    }
    return 0;
}

// root's line in /etc/shadow: 0 a password set, 1 none (locked: no login),
// 2 empty (any password), 3 no line or no file
static int root_password() {
    char buf[2048], *p;
    int n;
    if ((n = uslurp("/etc/shadow", buf, 2048)) <= 0) return 3;
    p = buf;
    while (*p) {
        if (ustarts(p, "root:")) {
            p = p + 5;
            if (*p == ':' || *p == '\n' || !*p) return 2;
            if (*p == '*' || *p == '!') return 1;
            return 0;
        }
        while (*p && *p != '\n') ++p;
        if (*p) ++p;
    }
    return 3;
}

// this machine's address, and what its network is, said
static void say_where(int port, int anon) {
    long v[NI_WORDS];
    char a[20], url[40], *p;
    url[0] = 0;
    if (port != 21) { url[0] = ':'; uitoa(port, url + 1); }
    if (unetinfo(v) < NI_WORDS || v[NI_UP] != 1) {
        uprintf("  no network card (c4pc's hypervisor gives each machine one): only this machine connects,\n");
        uprintf("  at ftp://127.0.0.1%s/\n", url);
        return;
    }
    p = uipstr(v[NI_IP], a);
    uprintf("  connect to ftp://%s%s/ as %s -- plain FTP (in WinSCP: FTP, no encryption);\n", p, url, anon ? "a user with a password, or anonymous" : "a user with a password");
    uprintf("  passive mode and active mode both work\n");
    if ((v[NI_MAC] & 255) == 6) uprintf("  (this machine is bridged onto the PC's LAN: any computer there can connect)\n");
    else if (v[NI_GW] && v[NI_GW] == v[NI_DNS]) {
        uprintf("  NOTE: this machine is inside c4pc's NAT network, reachable from the PC's LAN only through\n");
        uprintf("  vm forward, which forwards the control port but not passive mode's data ports: bridge it\n");
        uprintf("  for other computers (vm net NAME bridge, docs/c4pc-network.md, Bridged)\n");
    }
}

int main(int argc, char **argv) {
    char dir[256], bin[64], tcpsvd[80], ftpd[80], logf[40], pidf[40], line[300], n[12], *av[12], *p;
    int i, port, ro, anon, stop, status, mmu;
    long st[4];
    int pid, fd, k, ac, s0, s1, s2, pw;

    port = 0; ro = 0; anon = 0; stop = 0; status = 0;
    dir[0] = 0;
    i = 1;
    if (argc > 1 && !ustrcmp(argv[1], "stop")) { stop = 1; ++i; }
    else if (argc > 1 && !ustrcmp(argv[1], "status")) { status = 1; ++i; }
    while (i < argc) {
        if (!ustrcmp(argv[i], "-p") && i + 1 < argc) {
            port = uatoi(argv[++i]);
            if (port <= 0 || port > 65535) { ufprintf(STDERR, "%s: %s: not a port (1 to 65535)\n", me, argv[i]); return 2; }
        } else if (!ustrcmp(argv[i], "-r")) ro = 1;
        else if (!ustrcmp(argv[i], "-a")) anon = 1;
        else if (argv[i][0] == '-' || dir[0] || stop || status) return usage();
        else if (ustrlen(argv[i]) > 200) { ufprintf(STDERR, "%s: %s: too long a path\n", me, argv[i]); return 2; }
        else if (argv[i][0] == '/') ustrcpy(dir, argv[i]);
        else { ugetcwd(line, 256); if (upathjoin(dir, 256, line, argv[i]) < 0) return usage(); }
        ++i;
    }
    if (status) {
        if (!each_server(status_one)) uprintf("%s: none running\n", me);
        return 0;
    }
    if (stop) {
        if (port) return stop_one(port);
        if (!each_server(stop_one)) uprintf("%s: none running\n", me);
        return 0;
    }
    if (!port) port = 21;
    if (!dir[0]) ustrcpy(dir, "/home");
    k = ustrlen(dir);
    while (k > 1 && dir[k - 1] == '/') dir[--k] = 0;
    if (ustat(dir, st) < 0 || st[0] != 1) {
        ufprintf(STDERR, "%s: %s: no such folder (mkdir %s, or name another)\n", me, dir, dir);
        return 1;
    }
    if ((pid = running(port, line))) {
        uprintf("%s: already serving on port %d (task %d: %s); stop it with: ftpserver stop%s%s\n", me, port, pid, line,
            port == 21 ? "" : " -p ", port == 21 ? "" : uitoa(port, n));
        return 1;
    }

    // the MMU's Busybox if the MMU is on (ftpd forks), the other if not, or if it is missing
    mmu = (__c4_info() & C4I_MMU) != 0;
    ustrcpy(bin, mmu ? "/usr/busybox/mmu/bin" : "/usr/busybox/bin");
    upathjoin(tcpsvd, 80, bin, "tcpsvd");
    if (ustat(tcpsvd, st) < 0 && mmu) {
        mmu = 0;
        ustrcpy(bin, "/usr/busybox/bin");
        upathjoin(tcpsvd, 80, bin, "tcpsvd");
    }
    upathjoin(ftpd, 80, bin, "ftpd");
    if (ustat(tcpsvd, st) < 0 || ustat(ftpd, st) < 0) {
        ufprintf(STDERR, "%s: no Busybox on this disk (%s, %s)\n", me, tcpsvd, ftpd);
        return 1;
    }
    umkdir("/tmp");

    // tcpsvd -vE 0 PORT ftpd -v [-w] [-a root] DIR
    ac = 0;
    av[ac++] = "tcpsvd"; av[ac++] = "-vE"; av[ac++] = "0"; av[ac++] = uitoa(port, n);
    av[ac++] = ftpd; av[ac++] = "-v";
    if (!ro) av[ac++] = "-w";
    // anonymous logins as the ftp user (plan-nonroot.md NR1), or nobody where
    // /etc/passwd has no ftp: they reach what anyone may
    if (anon) { av[ac++] = "-a"; av[ac++] = has_user("ftp") ? "ftp" : "nobody"; }
    av[ac++] = dir;
    av[ac] = 0;

    // its output to the log, its input nothing: it runs on after this
    // shell, or this Terminal's window, is gone
    file_of(logf, port, ".log");
    file_of(pidf, port, ".pid");
    if ((fd = uopen(logf, O_WR | O_CREATE | O_TRUNCATE)) < 0) { ufprintf(STDERR, "%s: cannot write %s\n", me, logf); return 1; }
    s0 = udup(0); s1 = udup(1); s2 = udup(2);
    k = uopen("/dev/null", O_RD);
    if (k >= 0) { udup2(k, 0); uclose(k); }
    udup2(fd, 1); udup2(fd, 2); uclose(fd);
    pid = spawn(tcpsvd, ac, av);
    udup2(s0, 0); udup2(s1, 1); udup2(s2, 2);
    uclose(s0); uclose(s1); uclose(s2);
    if (pid < 0) { ufprintf(STDERR, "%s: %s would not start (%d)\n", me, tcpsvd, pid); return 1; }

    // listening, or what went wrong (a port taken: "Address in use")
    k = 0;
    while (k < 100) {
        umsleep(50);
        if (!alive(pid)) break;
        if (uslurp(logf, line, 300) > 0) {
            p = line;
            while (*p && !ustarts(p, "listening")) ++p;
            if (*p) break;
        }
        ++k;
    }
    if (!alive(pid)) {
        ufprintf(STDERR, "%s: tcpsvd stopped at once; it said:\n", me);
        if (uslurp(logf, line, 300) > 0) ufprintf(STDERR, "%s", line);
        return 1;
    }
    if ((fd = uopen(pidf, O_WR | O_CREATE | O_TRUNCATE)) >= 0) {
        ufprintf(fd, "%d\n%s on port %d,%s%s (%s Busybox)\n", pid, dir, port, ro ? " read-only" : " writable",
            anon ? ", anonymous logins too" : "", mmu ? "the MMU's" : "the NOMMU");
        uclose(fd);
    }

    uprintf("%s: serving %s on port %d, %s, logins by password%s (Busybox ftpd, %s build; task %d)\n", me, dir, port,
        ro ? "read-only" : "uploads allowed", anon ? " or anonymous" : "", mmu ? "the MMU" : "the NOMMU", pid);
    say_where(port, anon);
    pw = root_password();
    if (pw == 1 || pw == 3) {
        uprintf("  NOTE: root has no password, so no one can log in as root: set one with: busybox passwd%s\n",
            anon ? "" : "\n  (or serve anonymous logins: ftpserver -a)");
    } else if (pw == 2) uprintf("  NOTE: root's password is empty: anyone can log in as root (busybox passwd sets one)\n");
    if (anon) uprintf("  NOTE: anonymous logins are on: anyone who can reach this machine can %s what the ftp user may in %s\n", ro ? "read" : "read and change", dir);
    uprintf("  stop it with: ftpserver stop%s%s   (log: %s)\n", port == 21 ? "" : " -p ", port == 21 ? "" : uitoa(port, n), logf);
    return 0;
}
