// ftpdcore.c -- FTPD's server, a step at a time (plan-c4dos-net.md N4 and
// N5): what the FTPD program (ftpd.c) and grin's FTP Server window (nftpd.c)
// both run. C4DOS's files over FTP, one session at a time, passive mode
// only; anonymous and read-only unless told otherwise (the user's D4). Its
// paths never go above DIR, nor name another drive (clean()).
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
static int writable, verbose, ctl = -1, pasv = -1, pasv_port, pasv_next, logged, quit, idle_at;
static struct dn_rd rd;
static void (*logfn)(char *);
static char logline[PATHMAX + 80];

static int d1(int slot, int a) { return ((int (*)(int))__c4dos_api[slot])(a); }
static int d3(int slot, int a, int b, int c) { return ((int (*)(int, int, int))__c4dos_api[slot])(a, b, c); }
static int has(int slot) { return __c4dos_api && __c4dos_api[D_VERSION] >= 2 && __c4dos_api[slot]; }

// a reply line: TEXT, or FMT with a number or a string
static int say0(char *text) {
    int n;
    n = snprintf(reply, LINE - 2, "%s", text);
    if (n >= LINE - 2) n = LINE - 3;
    if (verbose && logfn) { snprintf(logline, sizeof logline, "FTPD: > %s", reply); logfn(logline); }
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

// ---- the session, a step at a time ------------------------------------------------
//
// Nothing below waits. ftpd_poll takes the next step: a session accepted,
// a command line that has come in whole answered, or a piece of a transfer
// moved. A transfer's data connection is accepted when the client makes it
// (10 s at most), and the listing, the file or the upload goes a piece a
// call. The DOS FTPD calls it in a loop with a nap; grin's FTP Server window
// from a timer.

enum { X_NONE, X_ACCEPT, X_SENDBUF, X_SENDFILE, X_RECV, X_DRAIN };
enum { LISTMAX = 16384 };
static int listener = -1, sessions, xfer, xdata = -1, xfd = -1, xwant, xdeadline, xpos, xlen, xtotal, xt0, xstor;
static char xname[PATHMAX], listbuf[LISTMAX];

static void logs(char *fmt, char *a, int n, int t) {
    snprintf(logline, sizeof logline, fmt, a, n, t);
    if (logfn) logfn(logline);
}

static int is_dir(char *a) {
    int fd;
    if (!strcmp(a, "/")) return 1;
    snprintf(dpath, PATHMAX, "%s%s/c4dos.dir", root, a + 1);
    if ((fd = d1(D_OPEN, (int)dpath)) < 0) return 0;
    d1(D_RCLOSE, fd);
    return 1;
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

// a listing of the absolute directory A into listbuf (LONG as ls -l has
// it, else names): its length, or -1 (no such directory)
static int list_make(char *a, int lng) {
    int fd, n, k, i, isdir, len, m;
    char *e, *p, *name;
    char name1[300];
    snprintf(dpath, PATHMAX, "%s%s%sc4dos.dir", root, a + 1, a[1] ? "/" : "");
    if ((fd = d1(D_OPEN, (int)dpath)) < 0 && strcmp(a, "/")) return -1;
    len = 0;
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
                if (strcasecmp(name1, "c4dos.dir") && len < LISTMAX - 400) {
                    if (lng) m = snprintf(listbuf + len, 400, "%s 1 dos dos %8d Jan  1  2026 %s\r\n", isdir ? "drwxr-xr-x" : "-rw-r--r--", 0, name1);
                    else m = snprintf(listbuf + len, 400, "%s\r\n", name1);
                    len = len + m;
                }
            }
            p = e;
            while (*p == '\n' || *p == '\r') ++p;
        }
    }
    // at DIR's root, if DIR is the prompt's drive's root: what the RAM disk holds
    if (!strcmp(a, "/") && !strcmp(root, "/") && has(D_COUNT)) {
        k = d1(D_COUNT, 0);
        for (i = 0; i < k && len < LISTMAX - 400; i++) {
            name = (char *)d1(D_ENTNAME, i);
            if (!name || strchr(name, '/') || strchr(name, '\\')) continue;
            if (lng) m = snprintf(listbuf + len, 400, "-rw-r--r-- 1 dos dos %8d Jan  1  2026 %s\r\n", d1(D_ENTSIZE, i), name);
            else m = snprintf(listbuf + len, 400, "%s\r\n", name);
            len = len + m;
        }
    }
    return len;
}

// a transfer begun, its data connection to come: KIND what it then does
static void xfer_begin(int kind, char *preliminary) {
    if (pasv < 0) { say0("425 Use PASV first."); if (xfd >= 0) { d1(kind == X_RECV ? D_CLOSE : D_RCLOSE, xfd); xfd = -1; } return; }
    say0(preliminary);
    xfer = X_ACCEPT;
    xwant = kind;
    xdeadline = dn_now() + 10000;
    xtotal = 0;
    xpos = 0;
    xt0 = dn_now();
}
static void xfer_end(char *final) {
    if (xdata >= 0) { dn_close(xdata); xdata = -1; }
    if (pasv >= 0) { dn_close(pasv); pasv = -1; }
    if (xfd >= 0) { d1(xstor ? D_CLOSE : D_RCLOSE, xfd); xfd = -1; }
    xfer = X_NONE;
    if (final) say0(final);
}

// a piece of the transfer: 1 if anything moved
static int xfer_step(void) {
    int s, n, st[NETST_WORDS];
    if (xfer == X_ACCEPT) {
        s = dn_accept(pasv, 0);
        if (s == NET_AGAIN) {
            if (dn_now() - xdeadline >= 0) { xfer_end("425 No data connection."); return 1; }
            return 0;
        }
        dn_close(pasv);
        pasv = -1;
        if (s < 0) { xfer_end("425 No data connection."); return 1; }
        xdata = s;
        xfer = xwant;
        return 1;
    }
    if (xfer == X_SENDBUF || xfer == X_SENDFILE) {
        if (xfer == X_SENDFILE && xpos == xlen) {
            xlen = d3(D_READ, xfd, (int)buf, BUF);
            xpos = 0;
            if (xlen <= 0) { xlen = 0; dn_shutdown(xdata); xfer = X_DRAIN; return 1; }
        }
        n = dn_send(xdata, (xfer == X_SENDBUF ? listbuf : buf) + xpos, xlen - xpos);
        if (n < 0) { xfer_end("426 The data connection went."); return 1; }
        xpos = xpos + n;
        xtotal = xtotal + n;
        if (xfer == X_SENDBUF && xpos == xlen) { dn_shutdown(xdata); xfer = X_DRAIN; }
        return n > 0;
    }
    if (xfer == X_RECV) {
        n = dn_recv(xdata, buf, BUF);
        if (n == NET_AGAIN) return 0;
        if (n > 0) {
            if (d3(D_WRITE, xfd, (int)buf, n) != n) { xfer_end("451 Cannot write (the disk is full?)."); return 1; }
            xtotal = xtotal + n;
            return 1;
        }
        d1(D_CLOSE, xfd); xfd = -1;
        logs("FTPD: received %s, %d bytes in %d ms", xname, xtotal, dn_now() - xt0);
        xfer_end("226 Transfer complete.");
        return 1;
    }
    if (xfer == X_DRAIN) {
        if (dn_state(xdata, st) == 0 && st[NETST_OUT] > 0 && st[NETST_STATE] >= NETT_EST && dn_now() - xt0 < 60000) return 0;
        if (xwant == X_SENDFILE) logs("FTPD: sent %s, %d bytes in %d ms", xname, xtotal, dn_now() - xt0);
        xfer_end(xwant == X_SENDBUF ? "226 Directory send OK." : "226 Transfer complete.");
        return 1;
    }
    return 0;
}

static void command(char *l) {
    char *cmd, *arg, a[PATHMAX], ip[20];
    int v[NETI_WORDS], n;
    if (verbose) { snprintf(logline, sizeof logline, "FTPD: < %s", strncasecmp(l, "PASS", 4) ? l : "PASS ..."); if (logfn) logfn(logline); }
    arg = arg_of(l);
    cmd = l;
    if (!strcmp(cmd, "USER")) {
        if (user && strcmp(arg, user)) { say0("530 Login incorrect."); return; }
        say0("331 Please specify the password.");
    } else if (!strcmp(cmd, "PASS")) {
        if (pass && strcmp(arg, pass)) { say0("530 Login incorrect."); return; }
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
        if (open_pasv() < 0) { say0("425 No passive port free."); return; }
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
        if (clean(*arg ? arg : ".", a) < 0 || (xlen = list_make(a, !strcmp(cmd, "LIST"))) < 0) { say0("550 No such directory."); return; }
        xstor = 0;
        xfer_begin(X_SENDBUF, "150 Here comes the directory listing.");
    } else if (!strcmp(cmd, "RETR")) {
        if (clean(arg, a) < 0 || (xfd = d1(D_OPEN, (int)dos_of(a, dpath))) < 0) { xfd = -1; say0("550 No such file."); return; }
        strcpy(xname, a);
        xstor = 0; xlen = 0;
        xfer_begin(X_SENDFILE, "150 Opening BINARY mode data connection.");
    } else if (!strcmp(cmd, "STOR")) {
        if (!writable) { say0("550 Permission denied (FTPD -w lets clients write)."); return; }
        if (!has(D_CREATE)) { say0("550 Nowhere to write (no RAM disk, no home drive)."); return; }
        if (clean(arg, a) < 0) { say0("550 Permission denied."); return; }
        if ((xfd = d1(D_CREATE, (int)dos_of(a, dpath))) < 0) { xfd = -1; say0("550 Cannot create the file."); return; }
        strcpy(xname, a);
        xstor = 1;
        xfer_begin(X_RECV, "150 Ok to send data.");
    } else if (!strcmp(cmd, "SIZE")) {
        if (clean(arg, a) < 0 || (n = size_of(a)) < 0) say0("550 Could not get file size.");
        else sayn("213 %d", n);
    } else if (!strcmp(cmd, "DELE") || !strcmp(cmd, "MKD") || !strcmp(cmd, "RMD") || !strcmp(cmd, "XMKD") || !strcmp(cmd, "XRMD")) {
        if (!writable) { say0("550 Permission denied (FTPD -w lets clients write)."); return; }
        if (clean(arg, a) < 0) { say0("550 Permission denied."); return; }
        dos_of(a, dpath);
        if (!strcmp(cmd, "DELE")) n = has(D_UNLINK) ? d1(D_UNLINK, (int)dpath) : -1;
        else if (cmd[strlen(cmd) - 3] == 'M') n = __c4dos_api[D_VERSION] >= 7 ? d1(D_MKDIR, (int)dpath) : -1;
        else n = __c4dos_api[D_VERSION] >= 7 ? d1(D_RMDIR, (int)dpath) : -1;
        if (n < 0) says("550 %s failed.", cmd);
        else if (cmd[strlen(cmd) - 3] == 'M') says("257 \"%s\" created", a);
        else says("250 %s ok.", cmd);
    } else says("502 %s is not here.", cmd);
}

static void session_end(void) {
    if (xfer != X_NONE) xfer_end(0);
    if (pasv >= 0) { dn_close(pasv); pasv = -1; }
    dn_close(ctl);
    ctl = -1;
    ++sessions;
    logs("FTPD: the session ended%s", "", 0, 0);
}

// ---- what the FTPD program and grin's window call ----------------------------------

// serving DIR (0: the prompt's drive's root) on PORT: 0, or -1 (the port taken)
int ftpd_start(int port, char *dir, int w, char *u, char *p, int v, void (*log)(char *)) {
    int k;
    writable = w; user = u; pass = p; verbose = v; logfn = log;
    if (!dir || !*dir) strcpy(root, "/");
    else {
        snprintf(root, PATHMAX - 2, "%s", dir);
        for (k = 0; root[k]; k++) if (root[k] == '\\') root[k] = '/';
        k = strlen(root);
        if (k == 2 && root[1] == ':') { root[2] = '/'; root[3] = 0; }
        else if (k && root[k - 1] != '/') { root[k] = '/'; root[k + 1] = 0; }
    }
    sessions = 0; ctl = -1; xfer = X_NONE;
    if ((listener = dn_tcp_listen(port, 1)) < 0) return -1;
    return 0;
}
char *ftpd_root(void) { return root; }
int ftpd_sessions(void) { return sessions; }
int ftpd_busy(void) { return ctl >= 0; }

// the next step: 1 if one was taken (call again soon), 0 if there was nothing to do
int ftpd_poll(void) {
    int s, n, peer[2];
    char a[20];
    if (listener < 0) return 0;
    if (ctl < 0) {
        if ((s = dn_accept(listener, peer)) < 0) return 0;
        ctl = s;
        strcpy(cwd, "/");
        logged = 0; quit = 0;
        dn_rd_init(&rd, s);
        snprintf(logline, sizeof logline, "FTPD: a session from %s:%d", dn_ipstr(peer[0], a), peer[1]);
        if (logfn) logfn(logline);
        say0("220 C4DOS FTPD ready.");
        idle_at = dn_now();
        return 1;
    }
    if (xfer != X_NONE) return xfer_step();
    if (quit) { dn_drain(ctl, 2000); session_end(); return 1; }
    n = dn_rd_poll(&rd, line, LINE);
    if (n == NET_AGAIN) {
        if (dn_now() - idle_at >= 300000) { say0("421 Timeout."); session_end(); return 1; }
        return 0;
    }
    if (n == -3) { say0("500 The line is too long."); return 1; }
    if (n < 0) { session_end(); return 1; }
    idle_at = dn_now();
    command(line);
    return 1;
}

// all of it closed: the session, a transfer, the listener
void ftpd_stop(void) {
    if (ctl >= 0) session_end();
    if (listener >= 0) { dn_close(listener); listener = -1; }
}
