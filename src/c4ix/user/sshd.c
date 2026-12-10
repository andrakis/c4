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
//
// Off until turned on, on every machine: no image ships a host key or
// starts a server, so a PC booting the ISO runs none (plan-ssh.md, the
// user's decisions of 2026-12-09). The key is made here, from this
// machine's own random numbers, when sshd is first turned on: sshd on
// refuses on a machine whose random numbers are not a cryptographic
// source's (/proc/random says weak or none: a bare PC without RDSEED or
// RDRAND), since a key made from them could be guessed.
//
// Every login is root, over the whole machine: C4IX has no users yet.
// Root logs in with its password (/etc/shadow, set by busybox passwd) or
// with a key in /root/.ssh/authorized_keys, ed25519 only (PuTTYgen:
// "EdDSA", Ed25519). sshd on asks for a password when root has neither,
// since the server would let no one in. With -s only keys work, which is
// the way for a machine reachable from beyond your own network.
//
// What is kept: the key in /etc/dropbear, the line in /etc/rc and root's
// keys, on the drive persist keeps the machine's changes on (sshd on and
// off save them: sync), or on the machine's own disk if it boots from one
// (--root). The server's log is /var/log/dropbear, which is not kept;
// its pid is /tmp/dropbear.pid.

#include "c4ix_user.h"

enum { C4I_MMU = 0x80000, SIGTERM = 15, SIGKILL = 9, BIG = 16384 };

static char *me = "sshd";
static char *KEYDIR = "/etc/dropbear";
static char *KEY = "/etc/dropbear/dropbear_ed25519_host_key";
static char *RC = "/etc/rc";
static char *PIDF = "/tmp/dropbear.pid";
static char *LOG = "/var/log/dropbear";
static char *AUTH = "/root/.ssh/authorized_keys";

static int usage() {
    ufprintf(STDERR, "usage: sshd on [-s]   turn the SSH server on, now and at every boot (-s: keys only)\n");
    ufprintf(STDERR, "       sshd off       turn it off (the host key is kept)\n");
    ufprintf(STDERR, "       sshd key       the host key's fingerprint\n");
    ufprintf(STDERR, "       sshd           whether it is on\n");
    return 2;
}

static int exists(char *path) {
    int st[4];
    return ustat(path, st) == 0 && st[0] == 2;
}

// task PID there and not ended, and a Dropbear: a pid file is this boot's
// (/tmp is never kept), but be sure of what is stopped
static int alive(int pid) {
    int info[TASKINFO_WORDS], i;
    char *name;
    i = 0;
    while (utaskinfo(i, info)) {
        if (info[0] == pid) {
            if (info[2] == TS_ZOMBIE) return 0;
            name = (char *)(info + 8);
            while (*name) { if (ustarts(name, "dropbear")) return 1; ++name; }
            return 0;
        }
        ++i;
    }
    return 0;
}

// the server's task id, or 0 if none is running
static int running() {
    char buf[32];
    int pid;
    if (uslurp(PIDF, buf, 32) <= 0) return 0;
    pid = uatoi(buf);
    return pid > 0 && alive(pid) ? pid : 0;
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
    if (!(pid = running())) { uunlink(PIDF); return 0; }
    ukill(pid, SIGTERM);
    k = 0;
    while (k < 100 && alive(pid)) { umsleep(50); ++k; }
    if (alive(pid)) ukill(pid, SIGKILL);
    k = 0;
    while (k < 20 && alive(pid)) { umsleep(50); ++k; }
    uunlink(PIDF);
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

static int on(int keysonly) {
    char buf[32], line[64], *av[6];
    int st[4], pid, pw, keys, other, rc;

    // a key made from guessable numbers is no key: refuse where the
    // kernel's source is not a cryptographic one (sys.c, /proc/random)
    if (uslurp("/proc/random", buf, 32) <= 0 || !ustarts(buf, "strong")) {
        ufprintf(STDERR, "%s: this machine's random numbers are %s, not a cryptographic source's (a PC without\n", me,
            ustarts(buf, "weak") ? "weak" : "missing");
        ufprintf(STDERR, "  RDSEED or RDRAND): a host key made from them could be guessed, so the server stays off\n");
        return 1;
    }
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
        ufprintf(STDERR, "  Put your public key there first (PuTTYgen: an EdDSA, Ed25519 key), then sshd on -s\n");
        return 1;
    }
    pw = root_password();
    if (!keysonly && !keys && pw != 0) {
        uprintf("%s: root has no password and no key, so no one could log in: give root a password\n", me);
        uprintf("  (or put a public key in %s and sshd on again)\n", AUTH);
        av[0] = "passwd"; av[1] = "root"; av[2] = 0;
        rc = run("/usr/busybox/bin/passwd", 2, av);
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
    ustrcpy(line, keysonly ? "dropbear -p 22 -s" : "dropbear -p 22");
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

int main(int argc, char **argv) {
    if (argc == 1 || (argc == 2 && !ustrcmp(argv[1], "status"))) return status();
    if (!ustrcmp(argv[1], "on")) {
        if (argc == 2) return on(0);
        if (argc == 3 && !ustrcmp(argv[2], "-s")) return on(1);
        return usage();
    }
    if (argc != 2) return usage();
    if (!ustrcmp(argv[1], "off")) return off();
    if (!ustrcmp(argv[1], "key")) {
        if (!exists(KEY)) { ufprintf(STDERR, "%s: no host key yet: sshd on makes one\n", me); return 1; }
        return show_key();
    }
    return usage();
}
