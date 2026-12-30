// C4IX userland: sshd -- logins to this machine over SSH, from PuTTY or
// OpenSSH: Dropbear's server, turned on and off for this machine alone
// (docs/c4ix-ssh.md, S3).
//
//   sshd on [-s]   make this machine's host key if it has none, make sure
//                  root can log in, put the server in the boot script
//                  (/etc/rc) and start it; -s: keys only, no passwords
//   sshd off       stop it and take it out of the boot script; the host
//                  key is kept, so the next sshd on has the same one
//   sshd key       the host key's public half and fingerprint, to check
//                  against what PuTTY or ssh shows at the first login
//   sshd           whether it is on, running, and how root logs in
//   sshd add KEY   root's ed25519 public key (its line, as PuTTYgen or
//                  ssh-keygen gives it) into /root/.ssh/authorized_keys,
//                  after options if given (no-port-forwarding: no ssh -L
//                  or -R with that key; S6)
//   sshd client    this machine's own key for dbclient, made if it has
//                  none (/root/.ssh/id_dropbear), and its public half
//   sshd on -n     never ask (vm ssh, S4): where sshd on would ask for
//                  root's password, it says so and stops instead
//
// From the control machine, vm ssh NAME on|off|key|add types these at
// machine NAME's console and prints its answer (vm.c, docs/c4ix-ssh.md S4).
//
// Off until turned on, on every machine: no image ships a host key or
// starts a server, so a PC booting the ISO runs none (plan-ssh.md, the
// user's decisions of 2026-12-09). The key is made here, from this
// machine's own random numbers, when sshd is first turned on: sshd on
// refuses on a machine whose random numbers are not a cryptographic
// source's (/proc/random says weak or none: a bare PC without RDSEED or
// RDRAND), since a key made from them could be guessed.
//
// Root and the machine's other users log in (plan-users.md U6), each as
// themselves (others_login, below). Root logs in with its password
// (/etc/shadow, set by busybox passwd) or
// with a key in /root/.ssh/authorized_keys, ed25519 only (PuTTYgen:
// "EdDSA", Ed25519). sshd on asks for a password when root has neither,
// since the server would let no one in. With -s only keys work, which is
// the way for a machine reachable from beyond your own network.
//
// What is kept: the key in /etc/dropbear, the line in /etc/rc and root's
// keys, on the drive persist keeps the machine's changes on (sshd on and
// off save them: sync), or on the machine's own disk if it boots from one
// (--root). The server's log is /var/log/dropbear, which is not kept;
// its pid is /var/run/dropbear.pid, which Dropbear writes (localoptions.h).

#include "c4ix_user.h"

enum { C4I_MMU = 0x80000, SIGTERM = 15, SIGKILL = 9, BIG = 16384 };

static char *me = "sshd";
static char *KEYDIR = "/etc/dropbear";
static char *KEY = "/etc/dropbear/dropbear_ed25519_host_key";
static char *RC = "/etc/rc";
static char *RUNDIR = "/var/run";
static char *PIDF = "/var/run/dropbear.pid";
// where a Dropbear before 2026-12-25 wrote it: read, so `sshd off` still
// stops one running, but only if root wrote the file and the task it names
// is a Dropbear of root's. /tmp is anyone's; never written here
static char *OLDPIDF = "/tmp/dropbear.pid";
static char *LOG = "/var/log/dropbear";
static char *AUTH = "/root/.ssh/authorized_keys";
static char *CKEY = "/root/.ssh/id_dropbear";
// the base64 of an ed25519 public key blob's start: its type's length and
// name, "ssh-ed25519", then its 32 bytes' length; 68 characters in all
static char *ED_B64 = "AAAAC3NzaC1lZDI1NTE5AAAAI";

static int usage() {
    ufprintf(STDERR, "usage: sshd on [-s] [-n]  turn the SSH server on, now and at every boot (-s: keys only;\n");
    ufprintf(STDERR, "                          -n: never ask for root's password, stop instead)\n");
    ufprintf(STDERR, "       sshd off       turn it off (the host key is kept)\n");
    ufprintf(STDERR, "       sshd key       the host key's fingerprint\n");
    ufprintf(STDERR, "       sshd add [OPTIONS] ssh-ed25519 KEY [COMMENT]  root's public key, to log in with\n");
    ufprintf(STDERR, "                      (OPTIONS as authorized_keys has them: no-port-forwarding,no-pty)\n");
    ufprintf(STDERR, "       sshd client    this machine's key for dbclient (made if none) and its public half\n");
    ufprintf(STDERR, "       sshd           whether it is on\n");
    return 2;
}

static int exists(char *path) {
    long st[4];
    return ustat(path, st) == 0 && st[0] == 2;
}

// task PID there and not ended, a Dropbear (its program's name) and root's:
// a pid file may be an old boot's (a disk's /var/run is kept) or, the old
// one, anyone's, so be sure of what is stopped
static int alive(int pid) {
    long info[TASKINFO_WORDS];
    int i;
    char *name, *base;
    if (pid <= 1) return 0;
    i = 0;
    while (utaskinfo(i, info)) {
        if (info[0] == pid) {
            if (info[2] == TS_ZOMBIE || info[TI_UID] != 0) return 0;
            name = (char *)(info + 8);
            base = name;
            while (*name) { if (*name == '/') base = name + 1; ++name; }
            return !ustrcmp(base, "dropbear");
        }
        ++i;
    }
    return 0;
}

// the number in pid file PATH, if root wrote it: a file, not a link,
// root's and no one else's to write (as sh judges /tmp/c4ix-desktop); else 0
static int pidin(char *path) {
    char buf[32];
    int fd, n;
    long st[ST_WORDS];
    if ((fd = uopen(path, O_RD | O_NOFOLLOW)) < 0) return 0;
    if (ufstat(fd, st, ST_WORDS) < 0 || st[ST_TYPE] != 2 ||
        st[ST_UID] != 0 || (st[ST_MODE] & 18)) { uclose(fd); return 0; }
    n = uread(fd, buf, 31);
    uclose(fd);
    if (n <= 0) return 0;
    buf[n] = 0;
    return uatoi(buf);
}

// /var/run, made if none (Dropbear makes it too): 1 if it is a folder of
// root's only root writes
static int rundir() {
    long st[ST_WORDS];
    umkdir("/var");
    umkdir2(RUNDIR, 493 | UMODE_GIVEN);
    return ulstat2(RUNDIR, st, ST_WORDS) == 0 && st[ST_TYPE] == 1 &&
           st[ST_UID] == 0 && !(st[ST_MODE] & 18);
}

// the pid files gone: the old one only if root's (someone else's is left be)
static void unpid() {
    uunlink(PIDF);
    if (pidin(OLDPIDF)) uunlink(OLDPIDF);
}

// task PID still in the task table, a zombie too
static int listed(int pid) {
    long info[TASKINFO_WORDS];
    int i;
    i = 0;
    while (utaskinfo(i, info)) {
        if (info[0] == pid) return 1;
        ++i;
    }
    return 0;
}

// the server's task id, or 0 if none is running
static int running() {
    int pid;
    if ((pid = pidin(PIDF)) && alive(pid)) return pid;
    if ((pid = pidin(OLDPIDF)) && alive(pid)) return pid;
    return 0;
}

// root's line in /etc/shadow: 0 a password set, 1 locked (no login), 2
// empty (which Dropbear refuses too), 3 no line or no file
static int root_password() {
    char buf[2048], *p;
    if (uslurp("/etc/shadow", buf, 2048) <= 0) return 3;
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

// root's authorized keys: the ed25519 ones; *other those of other types,
// which this Dropbear does not take (ed25519 only, docs/c4ix-ssh.md)
static int root_keys(int *other) {
    char *buf, *p, *q;
    int n;
    *other = 0;
    buf = (char *)malloc(BIG);
    if (uslurp(AUTH, buf, BIG) <= 0) { free(buf); return 0; }
    n = 0;
    p = buf;
    while (*p) {
        q = p;
        while (*q && *q != '\n') ++q;
        while (p < q && (*p == ' ' || *p == 9)) ++p;
        if (p < q && *p != '#' && *p != 13) {
            // the type is a word of the line: options may come before it
            while (p < q && !ustarts(p, "ssh-ed25519 ")) ++p;
            if (p < q) ++n; else *other = *other + 1;
        }
        p = *q ? q + 1 : q;
    }
    free(buf);
    return n;
}

// PROG with its ARGV (AC of them), waited for: its exit status, or -1
// if it would not start
static int run(char *prog, int ac, char **av) {
    int pid;
    if ((pid = spawn(prog, ac, av)) < 0) return 0 - 1;
    return uwait(pid);
}

// the boot script's server line into LINE ("" if none): 1 if it has one
static int rc_line(char *line) {
    char buf[4096], *p, *q;
    line[0] = 0;
    if (uslurp(RC, buf, 4096) <= 0) return 0;
    p = buf;
    while (*p) {
        q = p;
        while (*q && *q != '\n') ++q;
        if (ustarts(p, "dropbear ")) {
            if (q - p < 200) { memcpy(line, p, q - p); line[q - p] = 0; }
            return 1;
        }
        p = *q ? q + 1 : q;
    }
    return 0;
}

// the boot script with its server line taken out, and LINE put in if it
// is not 0. A script with nothing left but comments is removed, or left
// with only them where it cannot be (a program has it open).
static int rc_write(char *line) {
    char buf[4096], out[4400], *p, *q, *o;
    int fd, len, other;
    // nothing to take out of a script that is not there
    if (!line && !exists(RC)) return 0;
    if ((len = uslurp(RC, buf, 4096)) < 0) { buf[0] = 0; len = 0; }
    if (len == 0)
        ustrcpy(buf, "# /etc/rc: the boot script. sh runs it at every boot, once the system's\n"
                     "# files are there (persist.c, init.c). sshd on adds the SSH server's line,\n"
                     "# sshd off takes it out (docs/c4ix-ssh.md).\n");
    o = out;
    other = 0;
    p = buf;
    while (*p) {
        q = p;
        while (*q && *q != '\n') ++q;
        if (!ustarts(p, "dropbear ")) {
            memcpy(o, p, q - p);
            o = o + (q - p);
            *o++ = '\n';
            if (q > p && *p != '#') ++other;
        }
        p = *q ? q + 1 : q;
    }
    if (line) { o = ustpcpy(o, line); *o++ = '\n'; ++other; }
    *o = 0;
    if (!other && uunlink(RC) == 0) return 0;
    if ((fd = uopen(RC, O_WR | O_CREATE | O_TRUNCATE)) < 0) { ufprintf(STDERR, "%s: cannot write %s\n", me, RC); return 0 - 1; }
    write(fd, out, o - out);
    uclose(fd);
    return 0;
}

// the changes saved where this machine keeps them (persist save), and
// said where that is
static void keep() {
    char *av[2], buf[512], *p;
    av[0] = "sync";
    av[1] = 0;
    if (run("/bin/sync", 1, av) == 0) return;
    // a system on its own disk keeps every change as it is made
    if (uslurp("/proc/mounts", buf, 512) > 0) {
        p = buf;
        while (*p) {
            while (*p && *p != ' ') ++p;
            if (ustarts(p, " / ")) { uprintf("%s: kept on this machine's disk, which / is\n", me); return; }
            while (*p && *p != '\n') ++p;
            if (*p) ++p;
        }
    }
    uprintf("%s: NOTE: this machine keeps nothing from one boot to the next (no drive for persist, and / is\n", me);
    uprintf("  not on a disk): the host key and the boot line last until it stops\n");
}

// the server stopped: 1 if one was running
static int stop() {
    int pid, k;
    if (!(pid = running())) { unpid(); return 0; }
    ukill(pid, SIGTERM);
    k = 0;
    while (k < 100 && alive(pid)) { umsleep(50); ++k; }
    if (alive(pid)) ukill(pid, SIGKILL);
    k = 0;
    while (k < 20 && alive(pid)) { umsleep(50); ++k; }
    // and gone: killed from here, its descriptors are closed when its
    // zombie is reaped (sched.c, task_zombify), not as it dies -- until
    // then port 22 is its, and a server started at once (sshd on, again)
    // found it taken. The idle task reaps it, as we sleep here
    k = 0;
    while (k < 100 && listed(pid)) { umsleep(50); ++k; }
    unpid();
    uprintf("%s: stopped the server (task %d); logins already open go on until they end\n", me, pid);
    return 1;
}

// the log's last lines, on standard error
static void run_tail() {
    char *buf, *p;
    int n, lines;
    buf = (char *)malloc(BIG);
    if ((n = uslurp(LOG, buf, BIG)) > 0) {
        p = buf + n;
        lines = 0;
        while (p > buf && lines < 6) { --p; if (*p == '\n' && p < buf + n - 1) ++lines; }
        if (*p == '\n') ++p;
        ufprintf(STDERR, "%s", p);
    }
    free(buf);
}

// the server started, with the words the boot script's line has: its
// task id, or 0
static int start(int keysonly) {
    char *av[6];
    int ac, pid, fd, k, s0, s1, s2, rc;
    // its pid file is root's folder's, or none started: one that could
    // not be stopped
    if (!rundir()) { ufprintf(STDERR, "%s: %s is not a folder only root writes\n", me, RUNDIR); return 0; }
    ac = 0;
    av[ac++] = "dropbear"; av[ac++] = "-p"; av[ac++] = "22";
    if (keysonly) av[ac++] = "-s";
    av[ac] = 0;
    // its input nothing and its output the log, so it runs on after this
    // shell or this Terminal's window is gone; once in the background it
    // opens the log itself (patch 0004)
    if ((fd = uopen(LOG, O_WR | O_CREATE)) < 0) { ufprintf(STDERR, "%s: cannot write %s\n", me, LOG); return 0; }
    ulseek(fd, 0, 2);
    s0 = udup(0); s1 = udup(1); s2 = udup(2);
    k = uopen("/dev/null", O_RD);
    if (k >= 0) { udup2(k, 0); uclose(k); }
    udup2(fd, 1); udup2(fd, 2); uclose(fd);
    pid = spawn("/bin/dropbear", ac, av);
    udup2(s0, 0); udup2(s1, 1); udup2(s2, 2);
    uclose(s0); uclose(s1); uclose(s2);
    if (pid < 0) { ufprintf(STDERR, "%s: /bin/dropbear would not start (%d)\n", me, pid); return 0; }
    // the first Dropbear loads the key, listens, forks the server and ends
    rc = uwait(pid);
    k = 0;
    while (k < 200 && !(pid = running())) { umsleep(50); ++k; }
    if (rc != 0 || !pid) {
        ufprintf(STDERR, "%s: the server did not start (status %d); %s says:\n", me, rc, LOG);
        run_tail();
        return 0;
    }
    return pid;
}

// the host key's public half and fingerprint (dropbearkey -y)
static int show_key() {
    char *av[5];
    av[0] = "dropbearkey"; av[1] = "-y"; av[2] = "-f"; av[3] = KEY; av[4] = 0;
    return run("/bin/dropbearkey", 4, av);
}

// a key made from guessable numbers is no key: 1 where the kernel's
// source is a cryptographic one (sys.c, /proc/random), else 0, said why
static int strong(char *what) {
    char buf[32];
    if (uslurp("/proc/random", buf, 32) > 0 && ustarts(buf, "strong")) return 1;
    ufprintf(STDERR, "%s: this machine's random numbers are %s, not a cryptographic source's (a PC without\n", me,
        ustarts(buf, "weak") ? "weak" : "missing");
    ufprintf(STDERR, "  RDSEED or RDRAND): a key made from them could be guessed, so %s\n", what);
    return 0;
}

// Can a user other than root log in by password?  A non-root /etc/shadow
// line whose password field is a hash (begins '$').  Keys only (-s) count
// no passwords, so the check falls to root's own key.  (plan-users.md U6)
static int others_login(int keysonly) {
    char buf[4096], *p, *q, *c1;
    int len;
    if (keysonly) return 0;
    if ((len = uslurp("/etc/shadow", buf, 4096)) <= 0) return 0;
    if (len >= 4096) len = 4095;
    buf[len] = 0;
    p = buf;
    while (*p) {
        q = p; while (*q && *q != '\n') ++q;
        c1 = p; while (c1 < q && *c1 != ':') ++c1;   // the name, up to the first ':'
        if (!(c1 - p == 4 && !ustrncmp(p, "root", 4)) && c1 + 1 < q && c1[1] == '$') return 1;
        p = *q ? q + 1 : q;
    }
    return 0;
}

static int on(int keysonly, int never_ask, int rootpw) {
    char line[64], *av[6];
    long st[4];
    int pid, pw, keys, other, rc;

    if (!strong("the server stays off")) return 1;
    // each connection is a fork
    if (!(__c4_info() & C4I_MMU)) {
        ufprintf(STDERR, "%s: the server needs C4IX's MMU (it forks for each connection), and this machine runs without it\n", me);
        return 1;
    }
    if (ustat("/bin/dropbear", st) < 0) { ufprintf(STDERR, "%s: no Dropbear on this disk (/bin/dropbear)\n", me); return 1; }

    // root's way in: a key, or a password (not with -s)
    umkdir("/root");
    umkdir("/root/.ssh");
    keys = root_keys(&other);
    if (other) uprintf("%s: NOTE: %s has %d key%s this server does not take: ed25519 only\n", me, AUTH, other, other == 1 ? "" : "s");
    if (keysonly && !keys) {
        ufprintf(STDERR, "%s: keys only (-s), and root has no ed25519 key in %s: no one could log in.\n", me, AUTH);
        ufprintf(STDERR, "  Put your public key there first (sshd add, its line: PuTTYgen's EdDSA, Ed25519 key), then sshd on -s\n");
        return 1;
    }
    pw = root_password();
    // Who can log in?  root by key always; by password only with
    // --root-password (and not -s).  A user other than root by their own
    // password (unless -s) or an ed25519 key (others_login).
    if (keys || (rootpw && !keysonly && pw == 0) || others_login(keysonly)) {
        /* someone can: on we go */
    } else if (keysonly) {
        ufprintf(STDERR, "%s: keys only (-s), and no one has an ed25519 key: no one could log in.\n", me);
        ufprintf(STDERR, "  Put a public key in %s (sshd add), or in a user's ~/.ssh/authorized_keys, first.\n", AUTH);
        return 1;
    } else if (!rootpw) {
        ufprintf(STDERR, "%s: no one could log in: root has no ed25519 key, root's password logins are off\n", me);
        ufprintf(STDERR, "  (decision 3), and no other user can log in. Give root a key (sshd add), give a user a\n");
        ufprintf(STDERR, "  password (passwd NAME) or key, or allow root's password (sshd on --root-password).\n");
        return 1;
    } else if (never_ask) {
        ufprintf(STDERR, "%s: root has no password and no key, so no one could log in, and -n asks for none:\n", me);
        ufprintf(STDERR, "  give root a password here (passwd, or sshd on without -n), or a key (sshd add), first\n");
        return 1;
    } else {
        uprintf("%s: root has no password and no key, so no one could log in: give root a password\n", me);
        uprintf("  (or put a public key in %s and sshd on again)\n", AUTH);
        av[0] = "passwd"; av[1] = "root"; av[2] = 0;
        rc = run("/bin/passwd", 2, av);
        if (rc != 0 || root_password() != 0) {
            ufprintf(STDERR, "%s: root still has no password, so the server stays off\n", me);
            return 1;
        }
    }

    // the host key: this machine's own, made now, once
    umkdir(KEYDIR);
    if (!exists(KEY)) {
        av[0] = "dropbearkey"; av[1] = "-t"; av[2] = "ed25519"; av[3] = "-f"; av[4] = KEY; av[5] = 0;
        rc = run("/bin/dropbearkey", 5, av);
        if (rc != 0 || !exists(KEY)) { ufprintf(STDERR, "%s: dropbearkey could not make the host key (%d)\n", me, rc); return 1; }
    } else {
        uprintf("%s: the host key made before, in %s:\n", me, KEY);
        show_key();
    }

    // at every boot, and now
    ustrcpy(line, "dropbear -p 22");
    if (keysonly) ustrcat(line, " -s");            // no passwords at all
    else if (!rootpw) ustrcat(line, " -g");        // root logs in by key only (decision 3)
    if (rc_write(line) < 0) return 1;
    stop();
    if (!(pid = start(keysonly))) return 1;
    uprintf("%s: on: listening on port 22 (task %d), %s; and at every boot (%s)\n", me, pid,
        keysonly ? "keys only" : "passwords and keys", RC);
    keep();
    return 0;
}

static int off() {
    char line[256];
    int was;
    was = rc_line(line);
    // the server first: it is what the boot script started
    if (!stop() && !was) uprintf("%s: it was off\n", me);
    if (rc_write(0) < 0) return 1;
    if (exists(KEY)) uprintf("%s: off; the host key is kept (%s), so sshd on gives the same one\n", me, KEY);
    else uprintf("%s: off\n", me);
    if (was) keep();
    return 0;
}

static int status() {
    char line[256];
    int pid, pw, keys, other;
    pid = running();
    if (rc_line(line)) uprintf("%s: on at boot (%s: %s)", me, RC, line);
    else uprintf("%s: off at boot", me);
    if (pid) uprintf("; running, task %d\n", pid); else uprintf("; not running\n");
    if (exists(KEY)) uprintf("  host key %s (sshd key: its fingerprint)\n", KEY);
    else uprintf("  no host key yet: sshd on makes one\n");
    pw = root_password();
    keys = root_keys(&other);
    uprintf("  root: %s, %d ed25519 key%s in %s\n", pw == 0 ? "a password" : "no password", keys, keys == 1 ? "" : "s", AUTH);
    return 0;
}

// a base64 character
static int b64(int c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+' || c == '/' || c == '=';
}

// The options this Dropbear takes before a key in authorized_keys
// (svr-authpubkeyoptions.c), between blanks; those ending in = take a
// "quoted" value. It refuses a key whose options it does not know, so
// sshd add refuses them first. no-port-forwarding (or restrict) keeps a
// key from ssh -L and -R (docs/c4ix-ssh.md S6).
static char *OPTNAMES = " no-port-forwarding no-agent-forwarding no-x11-forwarding no-pty restrict no-touch-required verify-required command= permitopen= permitlisten= ";

// LINE has the key's type as a word after its start: options before it
static int typed_later(char *line) {
    char *p;
    p = line + 1;
    while (*p) {
        if ((p[0 - 1] == ' ' || p[0 - 1] == 9) && ustarts(p, "ssh-ed25519 ")) return 1;
        ++p;
    }
    return 0;
}

// the option name N characters at P (with its = if it has a value) among
// OPTNAMES, case ignored as Dropbear ignores it
static int known_option(char *p, int n) {
    char *o, *w;
    int k;
    o = OPTNAMES;
    while (*o) {
        w = o + 1;
        k = 0;
        while (w[k] && w[k] != ' ') ++k;
        if (k == n) {
            k = 0;
            while (k < n && utolower(p[k]) == w[k]) ++k;
            if (k == n) return 1;
        }
        o = w + k;
        if (*o == ' ' && !o[1]) return 0;
    }
    return 0;
}

// the options at the start of LINE, before its key: their length (up to
// the blank after them), or -1 having said why Dropbear would refuse them.
// Options are NAME or NAME="VALUE" (\" a quote inside), comma between.
static int options(char *line) {
    char *q, *o, name[40];
    int n;
    q = line;
    while (1) {
        o = q;
        while (*q && *q != ',' && *q != '=' && *q != ' ' && *q != 9 && *q != '"') ++q;
        n = q - o;
        if (n > 39) n = 39;
        memcpy(name, o, n);
        name[n] = 0;
        if (!known_option(o, (q - o) + (*q == '='))) {
            ufprintf(STDERR, "%s: add: \"%s\" is not an option this server takes before a key: it would refuse the key.\n", me, name);
            ufprintf(STDERR, "  It takes no-port-forwarding, no-pty, restrict, command=\"...\", permitopen=\"...\" and permitlisten=\"...\"\n");
            return 0 - 1;
        }
        if (*q == '=') {
            if (q[1] != '"') { ufprintf(STDERR, "%s: add: %s= wants its value in double quotes\n", me, name); return 0 - 1; }
            q = q + 2;
            while (*q && *q != '"') { if (*q == '\\' && q[1]) ++q; ++q; }
            if (*q != '"') { ufprintf(STDERR, "%s: add: %s=\"...\" has no closing quote\n", me, name); return 0 - 1; }
            ++q;
        }
        if (*q == ',') { ++q; continue; }
        if (*q == ' ' || *q == 9) return q - line;
        ufprintf(STDERR, "%s: add: the options before the key are not as authorized_keys has them (OPTION,OPTION ssh-ed25519 KEY)\n", me);
        return 0 - 1;
    }
}

// sshd add [OPTIONS] ssh-ed25519 KEY [COMMENT...]: the line, its words
// joined by a space each as the shell split them, onto root's keys,
// unless the same key is there already. Quoted (sshd add 'LINE') the line
// is one word and arrives as it is; unquoted, a line typed or pasted after
// "sshd add " arrives as its words, which this joins again. OPTIONS, as
// authorized_keys has them (no-port-forwarding,no-pty), limit what the
// key may do; the same key again with other options takes their place.
// NAME's home from /etc/passwd into HOME (<= 256 bytes), uid as the result,
// or -1 if there is no such user.  (plan-users.md U6)
// For `sshd add -u USER` run by root: do the file work in the user's home as
// the user, not as root, so a symlink the user owns (~/.ssh or
// authorized_keys -> /etc/shadow, say) cannot make root write or hand over a
// file the user could not otherwise reach.  Switch the effective gid then
// uid to the target (the real and saved ids stay root's, so root switches
// back); set_eids(0, 0) restores.  (plan-users.md U6)
extern long __c4ix_sys(int num, long a, long b, long c);
// to_user: switch the effective gid, uid and supplementary groups to the
// target for the file work, saving root's groups in keep[]/*nkeep.  The
// groups matter: root's process keeps group 0 (task.c), which would else let
// the user still reach a group-0, group-writable root file through a link.
static int to_user(int uid, int gid, long *keep, int *nkeep) {
    long w[3];
    int n;
    n = __c4ix_sys(SYS_CRED, CR_GETGROUPS, (long)keep, CR_NGROUPS);
    *nkeep = n < 0 ? 0 : n;
    if (__c4ix_sys(SYS_CRED, CR_SETGROUPS, (long)keep, 0) < 0) return 0 - 1;   // none while we are the user
    w[0] = 0 - 1; w[1] = gid; w[2] = 0 - 1;
    if (__c4ix_sys(SYS_CRED, CR_SETRESGID, (long)w, 0) < 0) return 0 - 1;
    w[1] = uid;
    if (__c4ix_sys(SYS_CRED, CR_SETRESUID, (long)w, 0) < 0) return 0 - 1;
    return 0;
}

// to_root: euid then egid back to root, then root's saved supplementary groups.
static void to_root(long *keep, int nkeep) {
    long w[3];
    w[0] = 0 - 1; w[1] = 0; w[2] = 0 - 1;
    __c4ix_sys(SYS_CRED, CR_SETRESUID, (long)w, 0);
    __c4ix_sys(SYS_CRED, CR_SETRESGID, (long)w, 0);
    __c4ix_sys(SYS_CRED, CR_SETGROUPS, (long)keep, nkeep);
}

static int user_home(char *name, char *home, int *gid) {
    char buf[4096], *p, *q, *f[7];
    int len, i, nl, j;
    nl = ustrlen(name);
    if ((len = uslurp("/etc/passwd", buf, 4096)) <= 0) return 0 - 1;
    if (len >= 4096) len = 4095;
    buf[len] = 0;
    for (p = buf; *p; p = *q ? q + 1 : q) {
        q = p; while (*q && *q != '\n') ++q;
        for (i = 0; i < 7; ++i) f[i] = 0;
        f[0] = p; i = 1;
        { char *c = p; while (c < q && i < 7) { if (*c == ':') { *c = 0; f[i++] = c + 1; } ++c; } }
        if (f[0] && f[2] && f[5] && (int)ustrlen(f[0]) == nl && !ustrncmp(f[0], name, nl)) {
            for (j = 0; f[5][j] && j < 255; ++j) home[j] = f[5][j];
            home[j] = 0;
            if (gid) *gid = f[3] ? uatoi(f[3]) : uatoi(f[2]);
            return uatoi(f[2]);
        }
    }
    return 0 - 1;
}

// the name of uid UID from /etc/passwd into NAME (<= 200 bytes); 0, or -1.
static int name_of_uid(int uid, char *name) {
    char buf[4096], *p, *q, *c1, *c2;
    int len, j;
    if ((len = uslurp("/etc/passwd", buf, 4096)) <= 0) return 0 - 1;
    if (len >= 4096) len = 4095;
    buf[len] = 0;
    for (p = buf; *p; p = *q ? q + 1 : q) {
        q = p; while (*q && *q != '\n') ++q;
        c1 = p; while (c1 < q && *c1 != ':') ++c1;        // end of name
        if (c1 >= q) continue;
        c2 = c1 + 1; while (c2 < q && *c2 != ':') ++c2;    // end of passwd
        if (c2 >= q) continue;
        if (uatoi(c2 + 1) == uid) {
            for (j = 0; p + j < c1 && j < 199; ++j) name[j] = p[j];
            name[j] = 0;
            return 0;
        }
    }
    return 0 - 1;
}

static int add(int argc, char **argv) {
    char line[512], tssh[320], tgt[320], home[256], *buf, *p, *q, *s, *blob, *key;
    int k, fd, n, len, euid, tuid, tgid, k0, asuser, rc, ngkeep;
    long gkeep[CR_NGROUPS];
    euid = ugeteuid();
    tgid = 0;
    // -u USER: whose keys.  root may add anyone's; a user only its own.
    k0 = 2;
    if (argc > 3 && !ustrcmp(argv[2], "-u")) {
        if ((tuid = user_home(argv[3], home, &tgid)) < 0) { ufprintf(STDERR, "%s: add: no user \"%s\" in /etc/passwd\n", me, argv[3]); return 1; }
        if (euid != 0 && euid != tuid) { ufprintf(STDERR, "%s: add -u %s: only root may add another user's key\n", me, argv[3]); return 1; }
        k0 = 4;
    } else if (euid == 0) {
        tuid = 0; ustrcpy(home, "/root");
    } else {
        char nm[200];
        if (name_of_uid(euid, nm) < 0 || (tuid = user_home(nm, home, &tgid)) < 0) { ufprintf(STDERR, "%s: add: cannot find your home in /etc/passwd\n", me); return 1; }
    }
    ustrcpy(tssh, home); ustrcat(tssh, "/.ssh");
    ustrcpy(tgt, tssh); ustrcat(tgt, "/authorized_keys");
    if (k0 >= argc) return usage();
    line[0] = 0;
    k = k0;
    while (k < argc) {
        if (ustrlen(line) + ustrlen(argv[k]) + 2 >= 512) { ufprintf(STDERR, "%s: add: that line is too long for a key\n", me); return 1; }
        if (k > k0) ustrcat(line, " ");
        ustrcat(line, argv[k]);
        ++k;
    }
    // options, if the line does not start with the key's type
    key = line;
    if (line[0] && !ustarts(line, "ssh-ed25519 ") && typed_later(line)) {
        if ((k = options(line)) < 0) return 1;
        key = line + k;
        while (*key == ' ' || *key == 9) ++key;
    }
    // ssh-ed25519, then the key's 68 characters of base64
    blob = key + 12;
    n = 0;
    while (b64(blob[n])) ++n;
    if (!ustarts(key, "ssh-ed25519 ") || n != 68 || !ustarts(blob, ED_B64) || (blob[n] && blob[n] != ' ')) {
        ufprintf(STDERR, "%s: add: not an ed25519 public key: give its line, ssh-ed25519 AAAAC3NzaC1lZDI1NTE5... (PuTTYgen:\n", me);
        ufprintf(STDERR, "  EdDSA, Ed25519, the box \"Public key for pasting into OpenSSH authorized_keys file\")\n");
        return 1;
    }
    (void) n;
    // The file work below is done as the target user when root adds for
    // someone else, so a symlink that user owns cannot aim it at a file root
    // can reach but the user cannot.  Her own files are then already hers, so
    // no chown is needed.  One exit (goto done) restores root's ids.
    asuser = (euid == 0 && tuid != 0);
    if (asuser && to_user(tuid, tgid, gkeep, &ngkeep) < 0) { to_root(gkeep, ngkeep); ufprintf(STDERR, "%s: add -u: cannot act as %s to add safely\n", me, argv[3]); return 1; }
    rc = 0;    /* 0 added, 1 already there, 2 options replaced, <0 error */
    buf = 0;
    umkdir(home); umkdir(tssh); uchmod(tssh, 0700);
    if (!(buf = (char *)malloc(BIG))) { rc = 0 - 1; goto done; }
    len = uslurp(tgt, buf, BIG);
    if (len < 0) len = 0;
    if (len >= BIG) { rc = 0 - 2; goto done; }
    buf[len] = 0;
    // a line with the same 68 characters: the same key
    p = buf;
    while (*p) {
        q = p;
        while (*q && *q != '\n') ++q;
        s = p;
        while (s + 68 <= q && (ustrncmp(s, blob, 68) || (s > p && b64(s[0 - 1])) || b64(s[68]))) ++s;
        if (s + 68 <= q) {
            if (s - p == blob - line && !ustrncmp(p, line, s - p)) { rc = 1; goto done; }
            // other options: the line in its place
            if ((fd = uopen(tgt, O_WR | O_CREATE | O_TRUNCATE)) < 0) { rc = 0 - 3; goto done; }
            write(fd, buf, p - buf);
            write(fd, line, ustrlen(line));
            if (*q) write(fd, q, len - (q - buf));
            else write(fd, "\n", 1);
            uclose(fd);
            uchmod(tgt, 0600);
            rc = 2;
            goto done;
        }
        p = *q ? q + 1 : q;
    }
    if ((fd = uopen(tgt, O_WR | O_CREATE)) < 0) { rc = 0 - 3; goto done; }
    ulseek(fd, 0, 2);
    if (len > 0 && buf[len - 1] != '\n') write(fd, "\n", 1);
    write(fd, line, ustrlen(line));
    write(fd, "\n", 1);
    uclose(fd);
    uchmod(tgt, 0600);
    rc = 0;
done:
    if (buf) free(buf);
    if (asuser) to_root(gkeep, ngkeep);
    if (rc == 0 - 2) { ufprintf(STDERR, "%s: %s is too long to add to\n", me, tgt); return 1; }
    if (rc == 0 - 3) { ufprintf(STDERR, "%s: cannot write %s (is it, ~/.ssh or the home a symlink, or not yours?)\n", me, tgt); return 1; }
    if (rc < 0) { ufprintf(STDERR, "%s: add: out of memory\n", me); return 1; }
    if (rc == 1) { uprintf("%s: that key is already in %s\n", me, tgt); return 0; }
    if (rc == 2) uprintf("%s: that key was already in %s: its line now has %s\n", me, tgt, key == line ? "no options" : "these options");
    else uprintf("%s: the key is added to %s%s\n", me, tgt, key == line ? "" : ", with its options");
    keep();
    return 0;
}
// sshd client: this machine's own key for dbclient, which looks for it
// at ~/.ssh/id_dropbear; made here, from this machine's random numbers,
// if it has none. Its public line is printed, and kept beside it (.pub),
// where vm ssh on the control machine reads it to give to a guest.
static int client() {
    char *av[6];
    int rc;
    umkdir("/root");
    umkdir("/root/.ssh");
    if (exists(CKEY)) {
        uprintf("%s: this machine's key for dbclient, made before (%s):\n", me, CKEY);
        av[0] = "dropbearkey"; av[1] = "-y"; av[2] = "-f"; av[3] = CKEY; av[4] = 0;
        return run("/bin/dropbearkey", 4, av);
    }
    if (!strong("none is made")) return 1;
    av[0] = "dropbearkey"; av[1] = "-t"; av[2] = "ed25519"; av[3] = "-f"; av[4] = CKEY; av[5] = 0;
    rc = run("/bin/dropbearkey", 5, av);
    if (rc != 0 || !exists(CKEY)) { ufprintf(STDERR, "%s: dropbearkey could not make the key (%d)\n", me, rc); return 1; }
    uprintf("%s: dbclient logs in with it where that public line is in root's keys (sshd add there;\n", me);
    uprintf("  from the control machine, vm ssh NAME add or vm ssh NAME on gives it to NAME)\n");
    keep();
    return 0;
}

int main(int argc, char **argv) {
    int k, s, n, rp;
    if (argc == 1 || (argc == 2 && !ustrcmp(argv[1], "status"))) return status();
    // add [-u USER] KEY: a user may add its own key, root anyone's (add() checks)
    if (!ustrcmp(argv[1], "add")) return argc > 2 ? add(argc, argv) : usage();
    if (!uroot("sshd", "turn SSH logins on or off")) return 1;
    if (!ustrcmp(argv[1], "on")) {
        s = 0; n = 0; rp = 0;
        k = 2;
        while (k < argc) {
            if (!ustrcmp(argv[k], "-s")) s = 1;
            else if (!ustrcmp(argv[k], "-n")) n = 1;
            else if (!ustrcmp(argv[k], "--root-password")) rp = 1;
            else return usage();
            ++k;
        }
        if (s && rp) { ufprintf(STDERR, "%s: on -s is keys only, so --root-password makes no sense\n", me); return 1; }
        return on(s, n, rp);
    }
    if (argc != 2) return usage();
    if (!ustrcmp(argv[1], "client")) return client();
    if (!ustrcmp(argv[1], "off")) return off();
    if (!ustrcmp(argv[1], "key")) {
        if (!exists(KEY)) { ufprintf(STDERR, "%s: no host key yet: sshd on makes one\n", me); return 1; }
        return show_key();
    }
    return usage();
}
