// libc: users and groups -- /etc/passwd, /etc/shadow and /etc/group where
// they are (Busybox's passwd writes /etc/shadow), a line each, as Linux has
// them:
//   passwd  NAME:PASSWORD:UID:GID:GECOS:HOME:SHELL
//   shadow  NAME:HASH:LASTCHANGE:MIN:MAX:WARN:INACTIVE:EXPIRE:FLAG
//   group   NAME:PASSWORD:GID:MEMBER,MEMBER...
// Everything in C4IX runs as root. Where /etc/passwd is not there, or does
// not name root, root is there anyway: uid 0, gid 0, its home $HOME or /
// (as an empty home field is: the disk's /etc/passwd leaves root's empty),
// its password "x" (its hash in /etc/shadow, if anywhere); and so is the
// group root, gid 0. A field past a line's end is empty; an empty number in
// /etc/shadow is -1, as glibc reads it.

#include <termios.h>
#include "libc.h"
#include <pwd.h>
#include <shadow.h>
#include <grp.h>

#define U_LINE 512

// line S, its end of line taken off, cut at its colons into F (N fields at
// most; the rest are empty): how many it had
static int u_cut(char *s, char **f, int n) {
    char *e;
    int k, had;
    e = s + strlen(s);
    while (e > s && (e[-1] == 10 || e[-1] == 13)) { --e; *e = 0; }
    k = 0;
    f[k] = s;
    ++k;
    while (*s) {
        if (*s == ':') {
            *s = 0;
            if (k < n) { f[k] = s + 1; ++k; }
        }
        ++s;
    }
    had = k;
    while (k < n) { f[k] = e; ++k; }
    return had;
}
static long u_num(char *s) { return *s ? atol(s) : 0 - 1; }

// ---- passwd ----
static char pw_buf[U_LINE];
static struct passwd pw_ent;
static FILE *pw_fp;
static int pw_state;           // getpwent: 0 not begun, 1 in the file, 2 done, 3 root alone (no file)
static char *pw_home() {
    char *h;
    h = getenv("HOME");
    return h && *h ? h : "/";
}
static void pw_root(struct passwd *pw, char *home) {
    pw->pw_name = "root";
    pw->pw_passwd = "x";
    pw->pw_uid = 0;
    pw->pw_gid = 0;
    pw->pw_gecos = "root";
    pw->pw_dir = home;
    pw->pw_shell = "/bin/sh";
}
static int pw_parse(char *line, struct passwd *pw) {
    char *f[7];
    if (u_cut(line, f, 7) < 3 || !f[0][0]) return 0;
    if (!f[5][0]) f[5] = pw_home();
    pw->pw_name = f[0];
    pw->pw_passwd = f[1];
    pw->pw_uid = atoi(f[2]);
    pw->pw_gid = atoi(f[3]);
    pw->pw_gecos = f[4];
    pw->pw_dir = f[5];
    pw->pw_shell = f[6][0] ? f[6] : "/bin/sh";
    return 1;
}
// NAME's entry (by UID where NAME is 0) into PW, its strings in BUF (N
// bytes): 1, 0 if there is none, -1 if BUF is too small for root's home
static int pw_find(char *name, uid_t uid, struct passwd *pw, char *buf, int n) {
    FILE *f;
    char *h;
    if ((f = fopen("/etc/passwd", "r"))) {
        while (fgets(buf, n, f))
            if (pw_parse(buf, pw) && (name ? !strcmp(pw->pw_name, name) : pw->pw_uid == uid)) { fclose(f); return 1; }
        fclose(f);
    }
    if (name ? strcmp(name, "root") != 0 : uid != 0) return 0;
    h = pw_home();
    if ((int)strlen(h) + 1 > n) return 0 - 1;
    strcpy(buf, h);
    pw_root(pw, buf);
    return 1;
}
struct passwd *getpwnam(char *name) {
    if (!name) return 0;
    return pw_find(name, 0, &pw_ent, pw_buf, U_LINE) > 0 ? &pw_ent : 0;
}
struct passwd *getpwuid(uid_t uid) { return pw_find(0, uid, &pw_ent, pw_buf, U_LINE) > 0 ? &pw_ent : 0; }
int getpwnam_r(char *name, struct passwd *pw, char *buf, size_t n, struct passwd **res) {
    int r;
    r = name ? pw_find(name, 0, pw, buf, n) : 0;
    *res = r > 0 ? pw : 0;
    return r < 0 ? ERANGE : 0;
}
int getpwuid_r(uid_t uid, struct passwd *pw, char *buf, size_t n, struct passwd **res) {
    int r;
    r = pw_find(0, uid, pw, buf, n);
    *res = r > 0 ? pw : 0;
    return r < 0 ? ERANGE : 0;
}
void endpwent() {
    if (pw_fp) fclose(pw_fp);
    pw_fp = 0;
    pw_state = 0;
}
void setpwent() { endpwent(); }
struct passwd *getpwent() {
    if (pw_state == 0) { pw_fp = fopen("/etc/passwd", "r"); pw_state = pw_fp ? 1 : 3; }
    if (pw_state == 3) { pw_state = 2; strcpy(pw_buf, pw_home()); pw_root(&pw_ent, pw_buf); return &pw_ent; }
    if (pw_state != 1) return 0;
    while (fgets(pw_buf, U_LINE, pw_fp))
        if (pw_parse(pw_buf, &pw_ent)) return &pw_ent;
    fclose(pw_fp);
    pw_fp = 0;
    pw_state = 2;
    return 0;
}

// ---- shadow ----
static char sp_buf[U_LINE];
static struct spwd sp_ent;
static FILE *sp_fp;
static int sp_parse(char *line, struct spwd *sp) {
    char *f[9];
    if (u_cut(line, f, 9) < 2 || !f[0][0]) return 0;
    sp->sp_namp = f[0];
    sp->sp_pwdp = f[1];
    sp->sp_lstchg = u_num(f[2]);
    sp->sp_min = u_num(f[3]);
    sp->sp_max = u_num(f[4]);
    sp->sp_warn = u_num(f[5]);
    sp->sp_inact = u_num(f[6]);
    sp->sp_expire = u_num(f[7]);
    sp->sp_flag = (unsigned long)u_num(f[8]);
    return 1;
}
static int sp_find(char *name, struct spwd *sp, char *buf, int n) {
    FILE *f;
    if (!name || !(f = fopen("/etc/shadow", "r"))) return 0;
    while (fgets(buf, n, f))
        if (sp_parse(buf, sp) && !strcmp(sp->sp_namp, name)) { fclose(f); return 1; }
    fclose(f);
    return 0;
}
struct spwd *getspnam(char *name) { return sp_find(name, &sp_ent, sp_buf, U_LINE) ? &sp_ent : 0; }
int getspnam_r(char *name, struct spwd *sp, char *buf, size_t n, struct spwd **res) {
    *res = sp_find(name, sp, buf, n) ? sp : 0;
    return 0;
}
void endspent() {
    if (sp_fp) fclose(sp_fp);
    sp_fp = 0;
}
void setspent() { endspent(); }
struct spwd *getspent() {
    if (!sp_fp && !(sp_fp = fopen("/etc/shadow", "r"))) return 0;
    while (fgets(sp_buf, U_LINE, sp_fp))
        if (sp_parse(sp_buf, &sp_ent)) return &sp_ent;
    return 0;
}
// a line of /etc/shadow, written to F
int putspent(struct spwd *sp, FILE *f) {
    char n[7][16];
    long v[7];
    int k;
    v[0] = sp->sp_lstchg; v[1] = sp->sp_min; v[2] = sp->sp_max; v[3] = sp->sp_warn;
    v[4] = sp->sp_inact; v[5] = sp->sp_expire; v[6] = (long)sp->sp_flag;
    k = 0;
    while (k < 7) { if (v[k] < 0) n[k][0] = 0; else snprintf(n[k], 16, "%ld", v[k]); ++k; }
    return fprintf(f, "%s:%s:%s:%s:%s:%s:%s:%s:%s\n", sp->sp_namp, sp->sp_pwdp ? sp->sp_pwdp : "",
                   n[0], n[1], n[2], n[3], n[4], n[5], n[6]) < 0 ? 0 - 1 : 0;
}
// the files' locks: one task at a time is all C4IX's tools need
int lckpwdf() { return 0; }
int ulckpwdf() { return 0; }

// ---- group ----
#define GR_MEM 33
static char gr_buf[U_LINE];
static char *gr_memv[GR_MEM];
static char *gr_none[1];
static struct group gr_ent;
static FILE *gr_fp;
static int gr_state;           // as pw_state
static void gr_root(struct group *gr) {
    gr->gr_name = "root";
    gr->gr_passwd = "x";
    gr->gr_gid = 0;
    gr_none[0] = 0;
    gr->gr_mem = gr_none;
}
static int gr_parse(char *line, struct group *gr) {
    char *f[4], *s;
    int k;
    if (u_cut(line, f, 4) < 3 || !f[0][0]) return 0;
    gr->gr_name = f[0];
    gr->gr_passwd = f[1];
    gr->gr_gid = atoi(f[2]);
    k = 0;
    s = f[3];
    while (*s && k < GR_MEM - 1) {
        gr_memv[k] = s;
        ++k;
        while (*s && *s != ',') ++s;
        if (*s) { *s = 0; ++s; }
    }
    gr_memv[k] = 0;
    gr->gr_mem = gr_memv;
    return 1;
}
static struct group *gr_find(char *name, gid_t gid) {
    FILE *f;
    if ((f = fopen("/etc/group", "r"))) {
        while (fgets(gr_buf, U_LINE, f))
            if (gr_parse(gr_buf, &gr_ent) && (name ? !strcmp(gr_ent.gr_name, name) : gr_ent.gr_gid == gid)) { fclose(f); return &gr_ent; }
        fclose(f);
    }
    if (name ? strcmp(name, "root") != 0 : gid != 0) return 0;
    gr_root(&gr_ent);
    return &gr_ent;
}
struct group *getgrnam(char *name) { return name ? gr_find(name, 0) : 0; }
struct group *getgrgid(gid_t gid) { return gr_find(0, gid); }
void endgrent() {
    if (gr_fp) fclose(gr_fp);
    gr_fp = 0;
    gr_state = 0;
}
void setgrent() { endgrent(); }
struct group *getgrent() {
    if (gr_state == 0) { gr_fp = fopen("/etc/group", "r"); gr_state = gr_fp ? 1 : 3; }
    if (gr_state == 3) { gr_state = 2; gr_root(&gr_ent); return &gr_ent; }
    if (gr_state != 1) return 0;
    while (fgets(gr_buf, U_LINE, gr_fp))
        if (gr_parse(gr_buf, &gr_ent)) return &gr_ent;
    fclose(gr_fp);
    gr_fp = 0;
    gr_state = 2;
    return 0;
}
// the groups USER is in: GROUP, then each other that names it
int getgrouplist(char *user, gid_t group, gid_t *groups, int *ngroups) {
    struct group *g;
    char **m;
    int n, k;
    n = 0;
    if (*ngroups > 0) groups[0] = group;
    n = 1;
    setgrent();
    while ((g = getgrent())) {
        if (g->gr_gid == group) continue;
        m = g->gr_mem;
        k = 0;
        while (m[k] && strcmp(m[k], user)) ++k;
        if (!m[k]) continue;
        if (n < *ngroups) groups[n] = g->gr_gid;
        ++n;
    }
    endgrent();
    k = n <= *ngroups;
    *ngroups = n;
    return k ? n : 0 - 1;
}

// getpass: the prompt and the line on the terminal (/dev/tty, else stdin
// and stderr), with termios ECHO off while the line is read, so a password
// is not shown where the terminal can stop echoing; the newline taken off.
// At most 127 characters, in libc's own buffer, until the next call. Here,
// not in stdio.c, because the bare libc has no termios (Dropbear's dbclient
// asks with it: docs/c4ix-ssh.md)
char *getpass(char *prompt) {
    static char buf[128];
    struct termios old, quiet;
    int fd, ofd, n, on;
    char c;
    fd = open("/dev/tty", O_RDWR);
    ofd = fd;
    if (fd < 0) { fd = 0; ofd = 2; }
    on = tcgetattr(fd, &old) == 0;
    if (on) {
        quiet = old;
        quiet.c_lflag = quiet.c_lflag & ~ECHO;
        tcsetattr(fd, TCSAFLUSH, &quiet);
    }
    write(ofd, prompt, strlen(prompt));
    n = 0;
    while (read(fd, &c, 1) == 1 && c != '\n' && c != 13)
        if (n < 127) buf[n++] = c;
    buf[n] = 0;
    if (on) {
        tcsetattr(fd, TCSAFLUSH, &old);
        write(ofd, "\n", 1);
    }
    if (fd != 0) close(fd);
    return buf;
}
