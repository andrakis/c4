// ftp.c -- FTP: a file transfer client, as DOS's and Windows' ftp were
// (plan-c4dos-net.md 3.6). Passive mode only, which works through NAT.
//
//   FTP [-s:FILE] [-r:SECONDS] [-n] [-v] [HOST [PORT]]
//
// Commands, typed at "ftp>" or one a line in FILE (-s:):
//   open HOST [PORT]     connect, then the name and password are asked
//                        (with -n, not: use user)
//   user NAME [PASS]     log in
//   ls [PATH], dir [PATH]  the names, or the long listing
//   cd PATH, cdup, pwd   the server's directory
//   lcd [PATH]           DOS's directory, here
//   get REMOTE [LOCAL]   a file here (to the RAM disk or the home drive)
//   put LOCAL [REMOTE]   a file there
//   delete NAME, mkdir NAME, rmdir NAME, size NAME
//   binary, ascii        what is asked for (every file goes as it is)
//   cksum LOCAL          a local file's POSIX cksum (cksum(1)'s)
//   quote CMD [ARGS]     a command to the server as it is (literal too)
//   close, bye (quit), help
// -r:SECONDS keeps trying a connection that is refused (nobody listening
// yet: a server about to start), once a second, for SECONDS.
// Exits 0, or 1 when a command failed (the last one, or any with -s:).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dosnet.h"
#include "dosnetc.h"

extern int *__c4dos_api;
enum { D_VERSION = 5, D_CHDIR = 31, D_GETCWD = 32 };
enum { LINE = 600, BUF = 4096, WAIT = 30000 };

static char line[LINE], cmdline[LINE], rbuf[LINE], buf[BUF];
static int ctl = -1, server_ip, verbose, failed, nologin, retry;
static struct dn_rd rd;
static FILE *script;

// the server's reply: its code, the last line in rbuf (shown); -1 none
static int reply(void) {
    int n, code;
    code = -1;
    while (1) {
        n = dn_rd_line(&rd, rbuf, LINE, dn_now() + WAIT);
        if (n < 0) { printf("ftp: the server is gone\n"); dn_close(ctl); ctl = -1; return -1; }
        printf("%s\n", rbuf);
        if (n >= 4 && rbuf[0] >= '1' && rbuf[0] <= '5' && rbuf[3] == ' ') { code = atoi(rbuf); break; }
    }
    return code;
}
static int send_cmd(char *c, char *a) {
    int n;
    if (ctl < 0) { printf("Not connected.\n"); return -1; }
    n = snprintf(cmdline, LINE, a ? "%s %s\r\n" : "%s\r\n", c, a);
    if (verbose) printf("---> %s %s\n", c, !strcmp(c, "PASS") ? "..." : (a ? a : ""));
    if (dn_send_all(ctl, cmdline, n) < 0) { printf("ftp: the connection is gone\n"); return -1; }
    return reply();
}

// a passive data connection, from the server's 227 reply: the socket, or -1
static int data(void) {
    int code, h1, h2, h3, h4, p1, p2, ip, s;
    char *p;
    if ((code = send_cmd("PASV", 0)) != 227) return -1;
    p = strchr(rbuf, '(');
    if (!p || sscanf(p + 1, "%d,%d,%d,%d,%d,%d", &h1, &h2, &h3, &h4, &p1, &p2) != 6) { printf("ftp: a PASV reply I do not follow\n"); return -1; }
    ip = (h1 << 24 | h2 << 16 | h3 << 8 | h4) & 0xffffffff;
    if (!ip) ip = server_ip;
    s = dn_connect(ip, (p1 << 8) | p2, WAIT);
    if (s < 0) { printf("ftp: no data connection to the server\n"); return -1; }
    return s;
}

static int input(char *prompt, char *out, int max) {
    int n;
    if (!script) { printf("%s", prompt); fflush(stdout); }
    if (!fgets(out, max, script ? script : stdin)) return -1;
    n = strlen(out);
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r')) out[--n] = 0;
    if (script && verbose) printf("%s%s\n", prompt, out);
    return n;
}

static int login(char *name, char *pw) {
    char u[100], p[100];
    int code;
    if (!name) { if (input("User: ", u, 100) < 0) return -1; name = u; }
    code = send_cmd("USER", name);
    if (code == 331) {
        if (!pw) { if (input("Password: ", p, 100) < 0) return -1; pw = p; }
        code = send_cmd("PASS", pw);
    }
    if (code != 230) { printf("Login failed.\n"); return -1; }
    return 0;
}

static int do_open(char *host, char *port) {
    int ip, s, k;
    char a[20];
    if (ctl >= 0) { printf("Already connected; close first.\n"); return -1; }
    if (!(ip = dn_resolve(host))) { printf("Unknown host %s.\n", host); return -1; }
    s = dn_connect(ip, port ? atoi(port) : 21, WAIT);
    // -r: a refused connection tried again, once a second
    for (k = 0; s == NET_REFUSED && k < retry; k++) { dn_sleep(1000); s = dn_connect(ip, port ? atoi(port) : 21, WAIT); }
    if (s == NET_REFUSED) { printf("ftp: connect: refused\n"); return -1; }
    if (s < 0) { printf("ftp: connect: %s\n", s == NET_TIMEDOUT ? "timed out" : "no route"); return -1; }
    printf("Connected to %s.\n", dn_ipstr(ip, a));
    ctl = s;
    server_ip = ip;
    dn_rd_init(&rd, s);
    if (reply() != 220) return -1;
    if (!nologin) return login(0, 0);
    return 0;
}

static int listing(char *how, char *path) {
    int s, n, code;
    if ((s = data()) < 0) return -1;
    code = send_cmd(how, path);
    if (code != 150 && code != 125) { dn_close(s); return -1; }
    while ((n = dn_recv_until(s, buf, BUF, dn_now() + WAIT)) > 0) fwrite(buf, 1, n, stdout);
    dn_close(s);
    return reply() == 226 ? 0 : -1;
}

static int get(char *remote, char *local) {
    int s, n, code, total, t0, t;
    FILE *f;
    if (send_cmd("TYPE", "I") != 200) return -1;
    if ((s = data()) < 0) return -1;
    code = send_cmd("RETR", remote);
    if (code != 150 && code != 125) { dn_close(s); return -1; }
    if (!(f = fopen(local, "wb"))) { printf("ftp: cannot write %s (a RAM disk or a home drive: CONFIG.SYS)\n", local); dn_close(s); reply(); return -1; }
    total = 0;
    t0 = dn_now();
    while ((n = dn_recv_until(s, buf, BUF, dn_now() + WAIT)) > 0) {
        if ((int)fwrite(buf, 1, n, f) != n) { printf("ftp: cannot write %s (full?)\n", local); total = -1; break; }
        total = total + n;
    }
    fclose(f);
    dn_close(s);
    t = dn_now() - t0;
    code = reply();
    if (total < 0 || code != 226) return -1;
    printf("ftp: %d bytes received in %d ms (%d KB/s)\n", total, t, t > 0 ? total / t : 0);
    return 0;
}

static int put(char *local, char *remote) {
    int s, n, code, total, t0, t;
    FILE *f;
    if (!(f = fopen(local, "rb"))) { printf("%s: no such file\n", local); return -1; }
    if (send_cmd("TYPE", "I") != 200) { fclose(f); return -1; }
    if ((s = data()) < 0) { fclose(f); return -1; }
    code = send_cmd("STOR", remote);
    if (code != 150 && code != 125) { fclose(f); dn_close(s); return -1; }
    total = 0;
    t0 = dn_now();
    while ((n = fread(buf, 1, BUF, f)) > 0) {
        if (dn_send_all(s, buf, n) < 0) break;
        total = total + n;
    }
    fclose(f);
    dn_shutdown(s);
    dn_drain(s, WAIT);
    dn_close(s);
    t = dn_now() - t0;
    if (reply() != 226) return -1;
    printf("ftp: %d bytes sent in %d ms (%d KB/s)\n", total, t, t > 0 ? total / t : 0);
    return 0;
}

static char *word(char **p) {
    char *w;
    while (**p == ' ' || **p == 9) ++*p;
    if (!**p) return 0;
    w = *p;
    while (**p && **p != ' ' && **p != 9) ++*p;
    if (**p) { **p = 0; ++*p; }
    return w;
}

static void help(void) {
    printf("Commands: open user ls dir cd cdup pwd lcd get put delete mkdir rmdir size binary ascii cksum quote close bye help\n");
}

// one command line; 1 to end
static int run(char *l) {
    char *p, *c, *a, *b, *nm;
    int r, sum, len;
    p = l;
    if (!(c = word(&p))) return 0;
    if (!strcasecmp(c, "quote") || !strcasecmp(c, "literal")) {
        // the rest of the line to the server as it is
        while (*p == ' ') ++p;
        if (!*p) { printf("usage: quote COMMAND [ARGS]\n"); failed = 1; return 0; }
        if (send_cmd(p, 0) >= 400) failed = 1;
        return 0;
    }
    a = word(&p);
    b = word(&p);
    r = 0;
    if (!strcasecmp(c, "bye") || !strcasecmp(c, "quit")) {
        if (ctl >= 0) { send_cmd("QUIT", 0); dn_close(ctl); ctl = -1; }
        return 1;
    } else if (!strcasecmp(c, "open")) { if (!a) { printf("usage: open HOST [PORT]\n"); r = -1; } else r = do_open(a, b); }
    else if (!strcasecmp(c, "close") || !strcasecmp(c, "disconnect")) { if (ctl >= 0) { send_cmd("QUIT", 0); dn_close(ctl); ctl = -1; } }
    else if (!strcasecmp(c, "user")) r = a ? login(a, b) : -1;
    else if (!strcasecmp(c, "ls")) r = listing("NLST", a);
    else if (!strcasecmp(c, "dir")) r = listing("LIST", a);
    else if (!strcasecmp(c, "cd")) r = a && send_cmd("CWD", a) == 250 ? 0 : -1;
    else if (!strcasecmp(c, "cdup")) r = send_cmd("CDUP", 0) == 250 ? 0 : -1;
    else if (!strcasecmp(c, "pwd")) r = send_cmd("PWD", 0) == 257 ? 0 : -1;
    else if (!strcasecmp(c, "binary") || !strcasecmp(c, "bin")) r = send_cmd("TYPE", "I") == 200 ? 0 : -1;
    else if (!strcasecmp(c, "ascii")) r = send_cmd("TYPE", "A") == 200 ? 0 : -1;
    else if (!strcasecmp(c, "get") || !strcasecmp(c, "recv")) {
        if (!a) { printf("usage: get REMOTE [LOCAL]\n"); r = -1; }
        else {
            nm = b;
            if (!nm) { nm = a + strlen(a); while (nm > a && nm[-1] != '/') --nm; }
            r = get(a, nm);
        }
    } else if (!strcasecmp(c, "put") || !strcasecmp(c, "send")) { if (!a) { printf("usage: put LOCAL [REMOTE]\n"); r = -1; } else r = put(a, b ? b : a); }
    else if (!strcasecmp(c, "delete")) r = a && send_cmd("DELE", a) == 250 ? 0 : -1;
    else if (!strcasecmp(c, "mkdir")) r = a && send_cmd("MKD", a) == 257 ? 0 : -1;
    else if (!strcasecmp(c, "rmdir")) r = a && send_cmd("RMD", a) == 250 ? 0 : -1;
    else if (!strcasecmp(c, "size")) r = a && send_cmd("SIZE", a) == 213 ? 0 : -1;
    else if (!strcasecmp(c, "lcd")) {
        if (a && __c4dos_api[D_VERSION] >= 7) r = ((int (*)(char *))__c4dos_api[D_CHDIR])(a);
        if (__c4dos_api[D_VERSION] >= 7) printf("Local directory now %s\n", ((char *(*)(int))__c4dos_api[D_GETCWD])(-1));
    } else if (!strcasecmp(c, "cksum")) {
        if (!a || dn_cksum_file(a, &sum, &len) < 0) { printf("cksum: %s: no such file\n", a ? a : "(none)"); r = -1; }
        else printf("cksum %08x %d %s\n", sum, len, a);
    } else if (!strcasecmp(c, "help") || !strcmp(c, "?")) help();
    else { printf("Invalid command: %s\n", c); r = -1; }
    if (r < 0) failed = 1;
    return 0;
}

int main(int argc, char **argv) {
    char *host, *port;
    int k;
    host = 0; port = 0; script = 0; verbose = 0; nologin = 0; failed = 0;
    for (k = 1; k < argc; k++) {
        if (!strncasecmp(argv[k], "-s:", 3) || !strncasecmp(argv[k], "/s:", 3)) {
            if (!(script = fopen(argv[k] + 3, "r"))) { printf("ftp: cannot open %s\n", argv[k] + 3); return 1; }
        } else if (!strncasecmp(argv[k], "-r:", 3) || !strncasecmp(argv[k], "/r:", 3)) retry = atoi(argv[k] + 3);
        else if (!strcmp(argv[k], "-n") || !strcasecmp(argv[k], "/N")) nologin = 1;
        else if (!strcmp(argv[k], "-v") || !strcasecmp(argv[k], "/V")) verbose = 1;
        else if (argv[k][0] == '-') { printf("usage: FTP [-s:FILE] [-r:SECONDS] [-n] [-v] [HOST [PORT]]\n"); return 2; }
        else if (!host) host = argv[k];
        else port = argv[k];
    }
    if (!dn_open("FTP")) return 1;
    if (host && do_open(host, port) < 0) failed = 1;
    while (input("ftp> ", line, LINE) >= 0) if (run(line)) break;
    if (ctl >= 0) { send_cmd("QUIT", 0); dn_close(ctl); }
    if (script) fclose(script);
    return failed ? 1 : 0;
}
