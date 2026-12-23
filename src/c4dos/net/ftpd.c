// ftpd.c -- FTPD: C4DOS's files over FTP, one session at a time
// (plan-c4dos-net.md 3.6; the user's D4: anonymous and read-only unless
// told otherwise).
//
//   FTPD [-p PORT] [-w] [-u USER:PASS] [-n COUNT] [-v] [DIR]
//
// Serves DIR (the prompt's drive's root if not given; B: or B:\FTP name
// another) on PORT (21). Anyone may log in, as any name, and read; -u
// takes only USER with PASS. -w lets the client write: uploads (to where
// DOS writes, the RAM disk or the home drive), deletes, new folders. -n
// ends it after COUNT sessions (0, the default: it runs until the machine
// is switched off, or grin's FTP Server window stops it). Passive mode
// only (PASV and EPSV), which works through NAT. -v says each command.
//
// DOS's files are read and written through its API (open, read, create,
// write: slots 6-8, 2-4; unlink 18, mkdir 33, rmdir 34), a piece at a
// time. A directory's listing is its c4dos.dir, and at DIR's root what
// the RAM disk holds too; sizes are the RAM disk's, and 0 for a drive's
// files (finding one means reading it: SIZE does, LIST does not).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dosnet.h"
#include "dosnetc.h"

extern int *__c4dos_api;
enum { D_VERSION = 5, D_CREATE = 2, D_WRITE = 3, D_CLOSE = 4, D_OPEN = 6, D_READ = 7, D_RCLOSE = 8,
       D_COUNT = 9, D_ENTNAME = 10, D_ENTSIZE = 11, D_UNLINK = 18, D_MKDIR = 33, D_RMDIR = 34 };
enum { LINE = 600, PATHMAX = 300, BUF = 4096, PASV0 = 40000, PASVN = 1000 };

static char root[PATHMAX];          // DIR, as DOS writes it, with its slash: "/", "B:/", "B:/FTP/"
static char cwd[PATHMAX];           // the session's directory, from DIR: "/" or "/GAMES/DOOM"
static char line[LINE], reply[LINE], dpath[PATHMAX], tmp[PATHMAX], buf[BUF];
static char *user, *pass;
static int writable, verbose, ctl, pasv = -1, pasv_port, pasv_next, logged;
static struct dn_rd rd;

static int d1(int slot, int a) { return ((int (*)(int))__c4dos_api[slot])(a); }
static int d3(int slot, int a, int b, int c) { return ((int (*)(int, int, int))__c4dos_api[slot])(a, b, c); }
static int has(int slot) { return __c4dos_api && __c4dos_api[D_VERSION] >= 2 && __c4dos_api[slot]; }

// a reply line: TEXT, or FMT with a number or a string
static int say0(char *text) {
    int n;
    n = snprintf(reply, LINE - 2, "%s", text);
    if (n >= LINE - 2) n = LINE - 3;
    if (verbose) printf("FTPD: > %s\n", reply);
    reply[n] = '\r'; reply[n + 1] = '\n';
    return dn_send_all(ctl, reply, n + 2);
}
static char sayb[LINE];
static int sayn(char *fmt, int a) { snprintf(sayb, LINE, fmt, a); return say0(sayb); }
static int says(char *fmt, char *b) { snprintf(sayb, LINE, fmt, b); return say0(sayb); }

// the client's path P (absolute, or from cwd) made absolute and tidy into
// OUT ("/" or "/A/B"), never above DIR's root: -1 if it would be. Refused
// too: a path that does not fit (P, cwd and P, or DOS's name for it --
// never cut short, which would make it another path), and a part with a
// ':' in it ("C:" would be another drive, outside DIR) or a control
// character
static int clean(char *p, char *out) {
    char *src, *q;
    int n, k, i;
    k = strlen(p);
    if (k >= PATHMAX - 2) return -1;
    if (*p == '/' || *p == '\\') strcpy(tmp, p);
    else {
        if (strlen(cwd) + 1 + k >= PATHMAX - 2) return -1;
        strcpy(tmp, strcmp(cwd, "/") ? cwd : "");
        strcat(tmp, "/");
        strcat(tmp, p);
    }
    for (i = 0; tmp[i]; i++) if (tmp[i] == ':' || (tmp[i] & 255) < 32 || tmp[i] == 127) return -1;
    n = 0;
    out[n++] = '/';
    src = tmp;
    while (*src) {
        while (*src == '/' || *src == '\\') ++src;
        if (!*src) break;
        q = src;
        while (*q && *q != '/' && *q != '\\') ++q;
        k = q - src;
        if (k == 1 && src[0] == '.') { }
        else if (k == 2 && src[0] == '.' && src[1] == '.') {
            if (n == 1) return -1;
            --n;
            while (n > 1 && out[n - 1] != '/') --n;
            if (n > 1) --n;
        } else {
            if (n + k + 2 >= PATHMAX) return -1;
            if (n > 1) out[n++] = '/';
            memcpy(out + n, src, k);
            n = n + k;
        }
        src = q;
    }
    out[n] = 0;
    if (strlen(root) + n + 12 >= PATHMAX) return -1;     // DOS's name for it, and its c4dos.dir's, must fit
    return 0;
}
// the absolute path A (clean's) as DOS names it: DIR's root, then A
static char *dos_of(char *a, char *out) {
    snprintf(out, PATHMAX, "%s%s", root, a + 1);
    return out;
}

// what the client said: its command (upper case) and its argument
static char *arg_of(char *l) {
    char *p;
    p = l;
    while (*p && *p != ' ') { if (*p >= 'a' && *p <= 'z') *p = *p - 32; ++p; }
    if (*p) { *p = 0; ++p; }
    return p;
}

// the passive listener: one, on a port of 40000-40999 that is free
static int open_pasv(void) {
    int k, s;
    if (pasv >= 0) { dn_close(pasv); pasv = -1; }
    for (k = 0; k < PASVN; k++) {
        pasv_port = PASV0 + (pasv_next++ % PASVN);
        if ((s = dn_tcp_listen(pasv_port, 1)) >= 0) { pasv = s; return 0; }
    }
    return -1;
}
// the data connection the client makes to the passive port, waited for 10 s
static int data_conn(void) {
    int s;
    if (pasv < 0) { say0("425 Use PASV first."); return -1; }
    s = dn_accept_until(pasv, 0, dn_now() + 10000);
    dn_close(pasv);
    pasv = -1;
    if (s < 0) { say0("425 No data connection."); return -1; }
    return s;
}
static void data_done(int s) { dn_shutdown(s); dn_drain(s, 10000); dn_close(s); }

// a listing of the absolute directory A: LONG as ls -l has it, else names
static int list(char *a, int lng) {
    int fd, n, s, k, i, isdir, cnt;
    char *e, *p, *name;
    char row[400], name1[300];
    snprintf(dpath, PATHMAX, "%s%s%sc4dos.dir", root, a + 1, a[1] ? "/" : "");
    if ((fd = d1(D_OPEN, (int)dpath)) < 0) {
        // the RAM disk's root has no c4dos.dir: an empty listing there
        if (strcmp(a, "/")) { say0("550 No such directory."); return -1; }
    }
    say0("150 Here comes the directory listing.");
    if ((s = data_conn()) < 0) { if (fd >= 0) d1(D_RCLOSE, fd); return -1; }
    cnt = 0;
    if (fd >= 0) {
        n = 0;
        while (n < BUF - 1 && (k = d3(D_READ, fd, (int)(buf + n), BUF - 1 - n)) > 0) n = n + k;
        d1(D_RCLOSE, fd);
        buf[n] = 0;
        p = buf;
        while (*p) {
            e = p;
            while (*e && *e != '\n' && *e != '\r') ++e;
            k = e - p;
            if (k > 0 && k < 290) {
                memcpy(name1, p, k);
                name1[k] = 0;
                isdir = name1[k - 1] == '/';
                if (isdir) name1[k - 1] = 0;
                if (strcasecmp(name1, "c4dos.dir")) {
                    if (lng) n = snprintf(row, 400, "%s 1 dos dos %8d Jan  1  2026 %s\r\n", isdir ? "drwxr-xr-x" : "-rw-r--r--", 0, name1);
                    else n = snprintf(row, 400, "%s\r\n", name1);
                    dn_send_all(s, row, n);
                    ++cnt;
                }
            }
            p = e;
            while (*p == '\n' || *p == '\r') ++p;
        }
    }
    // at DIR's root, if DIR is the prompt's drive's root: what the RAM disk holds
    if (!strcmp(a, "/") && !strcmp(root, "/") && has(D_COUNT)) {
        k = d1(D_COUNT, 0);
        for (i = 0; i < k; i++) {
            name = (char *)d1(D_ENTNAME, i);
            if (!name || strchr(name, '/') || strchr(name, '\\')) continue;
            if (lng) n = snprintf(row, 400, "-rw-r--r-- 1 dos dos %8d Jan  1  2026 %s\r\n", d1(D_ENTSIZE, i), name);
            else n = snprintf(row, 400, "%s\r\n", name);
            dn_send_all(s, row, n);
            ++cnt;
        }
    }
    data_done(s);
    say0("226 Directory send OK.");
    return cnt;
}

static int retr(char *a) {
    int fd, n, s, total, t0;
    dos_of(a, dpath);
    if ((fd = d1(D_OPEN, (int)dpath)) < 0) { say0("550 No such file."); return -1; }
    say0("150 Opening BINARY mode data connection.");
    if ((s = data_conn()) < 0) { d1(D_RCLOSE, fd); return -1; }
    total = 0;
    t0 = dn_now();
    while ((n = d3(D_READ, fd, (int)buf, BUF)) > 0) {
        if (dn_send_all(s, buf, n) < 0) break;
        total = total + n;
    }
    d1(D_RCLOSE, fd);
    data_done(s);
    printf("FTPD: sent %s, %d bytes in %d ms\n", a, total, dn_now() - t0);
    say0("226 Transfer complete.");
    return 0;
}

static int stor(char *a) {
    int h, n, s, total, t0;
    if (!writable) { say0("550 Permission denied (FTPD -w lets clients write)."); return -1; }
    if (!has(D_CREATE)) { say0("550 Nowhere to write (no RAM disk, no home drive)."); return -1; }
    dos_of(a, dpath);
    if ((h = d1(D_CREATE, (int)dpath)) < 0) { say0("550 Cannot create the file."); return -1; }
    say0("150 Ok to send data.");
    if ((s = data_conn()) < 0) { d1(D_CLOSE, h); return -1; }
    total = 0;
    t0 = dn_now();
    while ((n = dn_recv_until(s, buf, BUF, dn_now() + 30000)) > 0) {
        if (d3(D_WRITE, h, (int)buf, n) != n) { total = -1; break; }
        total = total + n;
    }
    d1(D_CLOSE, h);
    dn_close(s);
    if (total < 0) { say0("451 Cannot write (the disk is full?)."); return -1; }
    printf("FTPD: received %s, %d bytes in %d ms\n", a, total, dn_now() - t0);
    say0("226 Transfer complete.");
    return 0;
}

static int size_of(char *a) {
    int fd, n, total;
    dos_of(a, dpath);
    if ((fd = d1(D_OPEN, (int)dpath)) < 0) return -1;
    total = 0;
    while ((n = d3(D_READ, fd, (int)buf, BUF)) > 0) total = total + n;
    d1(D_RCLOSE, fd);
    return total;
}

static int is_dir(char *a) {
    int fd;
    if (!strcmp(a, "/")) return 1;
    snprintf(dpath, PATHMAX, "%s%s/c4dos.dir", root, a + 1);
    if ((fd = d1(D_OPEN, (int)dpath)) < 0) return 0;
    d1(D_RCLOSE, fd);
    return 1;
}

// one session, on connection C
static void session(int c) {
    char *cmd, *arg, a[PATHMAX], ip[20];
    int v[NETI_WORDS], n, quit;
    ctl = c;
    strcpy(cwd, "/");
    logged = 0;
    dn_rd_init(&rd, c);
    say0("220 C4DOS FTPD ready.");
    quit = 0;
    while (!quit) {
        n = dn_rd_line(&rd, line, LINE, dn_now() + 300000);
        if (n == -3) {
            // a line longer than any command: the rest of it let go, and said so
            while ((n = dn_rd_line(&rd, line, LINE, dn_now() + 30000)) == -3) ;
            if (n < 0) break;
            say0("500 The line is too long.");
            continue;
        }
        if (n < 0) break;
        if (verbose) printf("FTPD: < %s\n", strncasecmp(line, "PASS", 4) ? line : "PASS ...");
        arg = arg_of(line);
        cmd = line;
        if (!strcmp(cmd, "USER")) {
            if (user && strcmp(arg, user)) { say0("530 Login incorrect."); continue; }
            say0("331 Please specify the password.");
        } else if (!strcmp(cmd, "PASS")) {
            if (pass && strcmp(arg, pass)) { say0("530 Login incorrect."); continue; }
            logged = 1;
            say0("230 Login successful.");
        } else if (!strcmp(cmd, "QUIT")) { say0("221 Goodbye."); quit = 1; }
        else if (!strcmp(cmd, "NOOP")) say0("200 NOOP ok.");
        else if (!logged) say0("530 Please login with USER and PASS.");
        else if (!strcmp(cmd, "SYST")) say0("215 UNIX Type: L8");
        else if (!strcmp(cmd, "FEAT")) say0("211 No features.");
        else if (!strcmp(cmd, "OPTS")) say0("200 Always in UTF8 mode.");
        else if (!strcmp(cmd, "TYPE")) says("200 Switching to %s mode (every file is sent as it is).", (*arg == 'A' || *arg == 'a') ? "ASCII" : "Binary");
        else if (!strcmp(cmd, "PWD") || !strcmp(cmd, "XPWD")) says("257 \"%s\" is the current directory", cwd);
        else if (!strcmp(cmd, "CWD") || !strcmp(cmd, "CDUP") || !strcmp(cmd, "XCWD")) {
            if (clean(!strcmp(cmd, "CDUP") ? ".." : arg, a) < 0 || !is_dir(a)) say0("550 Failed to change directory.");
            else { strcpy(cwd, a); say0("250 Directory successfully changed."); }
        } else if (!strcmp(cmd, "PASV") || !strcmp(cmd, "EPSV")) {
            if (open_pasv() < 0) { say0("425 No passive port free."); continue; }
            dn_ifinfo(v, NETI_WORDS);
            if (!strcmp(cmd, "EPSV")) sayn("229 Entering Extended Passive Mode (|||%d|)", pasv_port);
            else {
                snprintf(ip, 20, "%d,%d,%d,%d", (v[NETI_IP] >> 24) & 255, (v[NETI_IP] >> 16) & 255, (v[NETI_IP] >> 8) & 255, v[NETI_IP] & 255);
                snprintf(a, PATHMAX, "227 Entering Passive Mode (%s,%d,%d).", ip, pasv_port >> 8, pasv_port & 255);
                says("%s", a);
            }
        } else if (!strcmp(cmd, "PORT") || !strcmp(cmd, "EPRT")) say0("502 Active mode is not here: use passive (PASV).");
        else if (!strcmp(cmd, "LIST") || !strcmp(cmd, "NLST")) {
            if (*arg == '-') { while (*arg && *arg != ' ') ++arg; while (*arg == ' ') ++arg; }   // ls's -l, -a
            if (clean(*arg ? arg : ".", a) < 0) say0("550 No such directory.");
            else list(a, !strcmp(cmd, "LIST"));
        } else if (!strcmp(cmd, "RETR")) { if (clean(arg, a) < 0) say0("550 No such file."); else retr(a); }
        else if (!strcmp(cmd, "STOR")) { if (clean(arg, a) < 0) say0("550 Permission denied."); else stor(a); }
        else if (!strcmp(cmd, "SIZE")) {
            if (clean(arg, a) < 0 || (n = size_of(a)) < 0) say0("550 Could not get file size.");
            else sayn("213 %d", n);
        } else if (!strcmp(cmd, "DELE") || !strcmp(cmd, "MKD") || !strcmp(cmd, "RMD") || !strcmp(cmd, "XMKD") || !strcmp(cmd, "XRMD")) {
            if (!writable) { say0("550 Permission denied (FTPD -w lets clients write)."); continue; }
            if (clean(arg, a) < 0) { say0("550 Permission denied."); continue; }
            dos_of(a, dpath);
            if (!strcmp(cmd, "DELE")) n = has(D_UNLINK) ? d1(D_UNLINK, (int)dpath) : -1;
            else if (cmd[strlen(cmd) - 3] == 'M') n = __c4dos_api[D_VERSION] >= 7 ? d1(D_MKDIR, (int)dpath) : -1;
            else n = __c4dos_api[D_VERSION] >= 7 ? d1(D_RMDIR, (int)dpath) : -1;
            if (n < 0) says("550 %s failed.", cmd);
            else if (cmd[strlen(cmd) - 3] == 'M') says("257 \"%s\" created", a);
            else says("250 %s ok.", cmd);
        } else says("502 %s is not here.", cmd);
    }
    if (pasv >= 0) { dn_close(pasv); pasv = -1; }
    dn_drain(c, 2000);
    dn_close(c);
}

static int usage(void) {
    printf("usage: FTPD [-p PORT] [-w] [-u USER:PASS] [-n COUNT] [-v] [DIR]\n");
    return 2;
}

int main(int argc, char **argv) {
    char *dir, *c, a[20];
    int k, port, count, l, s, peer[2], served, v[NETI_WORDS];
    port = 21; count = 0; dir = 0; writable = 0; verbose = 0; user = 0; pass = 0;
    for (k = 1; k < argc; k++) {
        if (!strcmp(argv[k], "-p") && k + 1 < argc) port = atoi(argv[++k]);
        else if (!strcmp(argv[k], "-w") || !strcasecmp(argv[k], "/W")) writable = 1;
        else if (!strcmp(argv[k], "-v") || !strcasecmp(argv[k], "/V")) verbose = 1;
        else if (!strcmp(argv[k], "-n") && k + 1 < argc) count = atoi(argv[++k]);
        else if (!strcmp(argv[k], "-u") && k + 1 < argc) {
            user = argv[++k];
            if (!(c = strchr(user, ':'))) return usage();
            *c = 0;
            pass = c + 1;
        } else if (argv[k][0] == '-' || dir) return usage();
        else dir = argv[k];
    }
    if (port <= 0 || port > 65535 || count < 0) return usage();
    if (!dn_open("FTPD")) return 1;
    // DIR as DOS names it, with its slash: "/" (the prompt's drive), "B:/", "B:/FTP/"
    if (!dir) strcpy(root, "/");
    else {
        snprintf(root, PATHMAX - 2, "%s", dir);
        for (k = 0; root[k]; k++) if (root[k] == '\\') root[k] = '/';
        k = strlen(root);
        if (k == 2 && root[1] == ':') { root[2] = '/'; root[3] = 0; }
        else if (k && root[k - 1] != '/') { root[k] = '/'; root[k + 1] = 0; }
    }
    if ((l = dn_tcp_listen(port, 1)) < 0) { printf("FTPD: cannot listen on port %d (taken?)\n", port); return 1; }
    dn_ifinfo(v, NETI_WORDS);
    printf("FTPD: serving %s on ftp://%s%s%s/, %s, %s, passive mode\n", root, dn_ipstr(v[NETI_IP], a),
           port == 21 ? "" : ":", port == 21 ? "" : (sprintf(buf, "%d", port), buf),
           user ? "logins as the -u user only" : "anyone may log in (anonymous)", writable ? "uploads allowed" : "read-only");
    for (served = 0; !count || served < count; served++) {
        s = dn_accept_until(l, peer, 0);
        if (s < 0) break;
        printf("FTPD: a session from %s:%d\n", dn_ipstr(peer[0], a), peer[1]);
        session(s);
        printf("FTPD: the session ended\n");
    }
    dn_close(l);
    return 0;
}
