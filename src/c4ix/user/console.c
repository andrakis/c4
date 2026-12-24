// C4IX userland: console -- console settings.  `console login on|off|status`
// turns the console login (plan-users.md U7) on or off: with it on, init runs
// Busybox's /bin/login on the console at boot, in a respawn loop, instead of
// root's shell.  The setting is a line in /etc/c4ix.conf (0644 root), kept on
// the persistent drive like sshd's /etc/rc line.  Root only to change it.
#include "c4ix_user.h"

static char *CONF = "/etc/c4ix.conf";
static char *me = "console";

extern int __c4ix_sys(int num, int a, int b, int c);  // libc4ix

// /etc/c4ix.conf into BUF (NUL-terminated); its length, or 0 if it is not there.
static int conf_read(char *buf, int cap) {
    int n = uslurp(CONF, buf, cap - 1);
    if (n < 0) n = 0;
    buf[n] = 0;
    return n;
}

// a "login on" line set?  "login off" or no line at all means off.
static int login_is_on(char *buf) {
    char *p = buf;
    while (*p) {
        if (ustarts(p, "login on") && (p[8] == 0 || p[8] == '\n')) return 1;
        while (*p && *p != '\n') ++p;
        if (*p) ++p;
    }
    return 0;
}

// rewrite /etc/c4ix.conf with the login line set ON or off, every other line
// kept as it was.
static int conf_set_login(int on) {
    char buf[4096], out[4300], *p, *q, *s, *l;
    int n, fd, o = 0;
    n = conf_read(buf, sizeof buf);
    (void) n;
    for (p = buf; *p; p = q) {
        q = p; while (*q && *q != '\n') ++q;
        if (*q) ++q;
        if (ustarts(p, "login on") || ustarts(p, "login off")) continue;
        for (s = p; s < q; ++s) out[o++] = *s;
    }
    for (l = on ? "login on\n" : "login off\n"; *l; ++l) out[o++] = *l;
    if ((fd = uopen(CONF, O_WR | O_CREATE | O_TRUNCATE)) < 0) {
        ufprintf(STDERR, "%s: cannot write %s\n", me, CONF);
        return 1;
    }
    write(fd, out, o);
    uclose(fd);
    uchmod(CONF, 0644);
    uprintf("console login is now %s (at the next boot)\n", on ? "on" : "off");
    return 0;
}

int main(int argc, char **argv) {
    char buf[4096];
    if (argc == 3 && !ustrcmp(argv[1], "login")) {
        if (!ustrcmp(argv[2], "status")) {
            conf_read(buf, sizeof buf);
            uprintf("console login is %s\n", login_is_on(buf) ? "on" : "off");
            return 0;
        }
        if (!ustrcmp(argv[2], "on") || !ustrcmp(argv[2], "off")) {
            if (!uroot(me, "change the console login")) return 1;
            return conf_set_login(!ustrcmp(argv[2], "on"));
        }
    }
    if (argc == 2 && !ustrcmp(argv[1], "seat")) {
        uprintf("seat uid %d\n", __c4ix_sys(SYS_CRED, CR_SEAT, 0 - 1, 0));
        return 0;
    }
    ufprintf(STDERR, "usage: console login on|off|status | console seat\n");
    ufprintf(STDERR, "  on   init asks for a name and password on the console at boot\n");
    ufprintf(STDERR, "  off  the console boots straight to root's shell (the default)\n");
    return 1;
}
