// C4IX userland: console -- console settings.  `console login on|off|status`
// turns the console login (plan-users.md U7) on or off: with it on, init runs
// Busybox's /bin/login on the console at boot, in a respawn loop, instead of
// root's shell.  `console autologin NAME|off|status` (plan-nonroot.md NR2):
// the console's first login of each boot is NAME's, asked nothing, and
// login: after it ends.  The settings are lines in /etc/c4ix.conf (0644
// root), kept on the persistent drive like sshd's /etc/rc line.  Root only
// to change them.
#include "c4ix_user.h"

static char *CONF = "/etc/c4ix.conf";
static char *me = "console";

extern long __c4ix_sys(int num, long a, long b, long c);  // libc4ix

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

// the "autologin NAME" line's NAME into NAME (at most 32), or 0: none
static int autologin_of(char *buf, char *name) {
    char *p = buf;
    int k;
    while (*p) {
        if (ustarts(p, "autologin ")) {
            p = p + 10;
            k = 0;
            while (*p && *p != '\n' && *p != ' ' && k < 32) name[k++] = *p++;
            name[k] = 0;
            return k > 0 && ustrcmp(name, "off");
        }
        while (*p && *p != '\n') ++p;
        if (*p) ++p;
    }
    return 0;
}

// NAME's line in /etc/passwd: 0 a user who may log in (not root, a shell that
// is not /bin/false or nologin), else what is wrong with it
static char *who_cannot(char *name) {
    char buf[8192], *p, *q, *s;
    int n, len, k;
    for (s = name; *s; ++s)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') || *s == '_' || *s == '-')) return "not a user's name";
    if (ustrlen(name) > 32) return "not a user's name";
    if ((n = uslurp("/etc/passwd", buf, 8191)) <= 0) return "/etc/passwd cannot be read";
    buf[n] = 0;
    len = ustrlen(name);
    p = buf;
    while (*p) {
        if (!ustrncmp(p, name, len) && p[len] == ':') {
            // NAME:PASSWORD:UID:GID:GECOS:HOME:SHELL
            q = p + len + 1; k = 1;
            while (*q && *q != '\n' && k < 2) { if (*q == ':') ++k; ++q; }
            if (uatoi(q) == 0) return "root's console is console login off";
            while (*q && *q != '\n' && k < 6) { if (*q == ':') ++k; ++q; }
            if (ustarts(q, "/bin/false") || ustarts(q, "/sbin/nologin") || ustarts(q, "/usr/sbin/nologin") || *q == '\n' || !*q)
                return "that user has no shell";
            return 0;
        }
        while (*p && *p != '\n') ++p;
        if (*p) ++p;
    }
    return "no such user";
}

// rewrite /etc/c4ix.conf with the autologin line NAME (0: none), every other
// line kept as it was
static int conf_set_autologin(char *name) {
    char buf[4096], out[4300], *p, *q, *s, *l;
    int fd, o = 0;
    conf_read(buf, sizeof buf);
    for (p = buf; *p; p = q) {
        q = p; while (*q && *q != '\n') ++q;
        if (*q) ++q;
        if (ustarts(p, "autologin ")) continue;
        for (s = p; s < q && o < 4000; ++s) out[o++] = *s;
    }
    if (name) {
        for (l = "autologin "; *l; ++l) out[o++] = *l;
        for (l = name; *l; ++l) out[o++] = *l;
        out[o++] = '\n';
    }
    if ((fd = uopen(CONF, O_WR | O_CREATE | O_TRUNCATE)) < 0) {
        ufprintf(STDERR, "%s: cannot write %s\n", me, CONF);
        return 1;
    }
    write(fd, out, o);
    uclose(fd);
    uchmod(CONF, 0644);
    if (name) uprintf("console autologin is now %s: the console's first login at each boot, then login: (at the next boot)\n", name);
    else uprintf("console autologin is now off (at the next boot)\n");
    return 0;
}

int main(int argc, char **argv) {
    char buf[4096], name[40], *why;
    if (argc == 3 && !ustrcmp(argv[1], "autologin")) {
        if (!ustrcmp(argv[2], "status")) {
            conf_read(buf, sizeof buf);
            if (autologin_of(buf, name)) uprintf("console autologin is %s\n", name);
            else uprintf("console autologin is off\n");
            return 0;
        }
        if (!uroot(me, "change the console's autologin")) return 1;
        if (!ustrcmp(argv[2], "off")) return conf_set_autologin(0);
        if ((why = who_cannot(argv[2]))) { ufprintf(STDERR, "%s: autologin %s: %s\n", me, argv[2], why); return 1; }
        return conf_set_autologin(argv[2]);
    }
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
    ufprintf(STDERR, "usage: console login on|off|status | console autologin NAME|off|status | console seat\n");
    ufprintf(STDERR, "  login on      init asks for a name and password on the console at boot\n");
    ufprintf(STDERR, "  login off     the console boots straight to root's shell (the default)\n");
    ufprintf(STDERR, "  autologin N   the console's first login of each boot is N's, asked nothing; then login:\n");
    return 1;
}
