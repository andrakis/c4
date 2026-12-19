// C4IX userland: httpd -- a small web server (docs/c4pc-network.md): a
// directory's files over HTTP/1.0, GET and HEAD.
//
//   httpd [-p PORT] [-q] [-d] [-n COUNT] [DIR]
//                                 DIR (/var/www if not given) on PORT (80);
//                                 -q: no line per request on stdout;
//                                 -d: in the background (a copy of it
//                                 started, and this one done);
//                                 -n: COUNT answers, then done
//
// Started by root, as port 80 wants, it is nobody (65534) once it has the
// port: what it serves is what anyone on the machine may read, whatever DIR
// is and whatever a request makes of it. Never a file of root's alone.
//
// One task, its connections at once: upoll waits for whichever has
// something -- a connection to take, a request's bytes, room to send --
// and each connection's socket does not wait (uaccept4's C4IX_O_NONBLOCK).
// A directory is its index.html if it has one, else a list of it. A
// connection is closed once its answer is sent (Connection: close), or
// after 10 s with nothing; NC at once, a 503 for more. A request ends at
// its empty line, or at the client's end (FIN):
// `echo "GET / HTTP/1.0" | nc host 80` is a request.
//
// Keep-alive: a request that asks for it (Connection: keep-alive, or
// HTTP/1.1 without Connection: close) whose answer has a length is
// answered with Connection: keep-alive, and its connection kept for the
// next request; bytes after a request's head (a pipelined request) are
// kept for it. A list of a directory has no length, so it closes.

#include "c4ix_user.h"
#include "c4ix_net.h"

enum {
    NC = 63, NPOLL = 64, RQ = 1024, OB = 2048, PATHMAX = 256, IDLE = 10000, RETRY = 100,
    C_FREE = 0, C_READ = 1, C_SEND = 2, CR = 13,
    O_NONBLOCK = 2048
};

static char *root;
static int quiet;
static int lfd;
static int c_fd[NC], c_st[NC], c_rn[NC], c_ff[NC], c_dir[NC], c_di[NC], c_on[NC], c_oo[NC], c_last[NC], c_ip[NC];
static int c_eof[NC];              // the answer's last bytes are in the buffer
static int c_ka[NC];               // the connection is kept after this answer
static int c_hend[NC];             // where the request's head ends in c_rq
static int c_nans[NC];             // answers on this connection
static char c_rq[NC * RQ];         // the request as it comes
static char c_ob[NC * OB];         // what is to be sent
static char c_path[NC * PATHMAX];  // a directory being listed
static int served;
static int full;                   // no fd for another connection: the listener let be until one goes
static int cap;                    // connections at once: two fds each of those free at the start

static char *cat(char *p, char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *catn(char *p, int v) { char b[12]; return cat(p, uitoa(v, b)); }
// cat for a head: each \n as HTTP's CR LF. c4lc's own escapes (without
// -conforming) make '\r' a 10, as c4cc's did, so a CR is written as 13
static char *hcat(char *p, char *s) {
    while (*s) { if (*s == 10) *p++ = CR; *p++ = *s++; }
    *p = 0;
    return p;
}

static int ends(char *s, char *suf) {
    int a, b;
    a = ustrlen(s); b = ustrlen(suf);
    return a >= b && !ustrcmp(s + a - b, suf);
}

static char *ctype(char *path) {
    if (ends(path, ".html") || ends(path, ".htm")) return "text/html";
    if (ends(path, ".txt") || ends(path, ".c") || ends(path, ".h") || ends(path, ".md") || ends(path, ".sh")) return "text/plain";
    if (ends(path, ".css")) return "text/css";
    if (ends(path, ".js") || ends(path, ".mjs")) return "text/javascript";
    if (ends(path, ".json")) return "application/json";
    if (ends(path, ".png")) return "image/png";
    if (ends(path, ".jpg") || ends(path, ".jpeg")) return "image/jpeg";
    if (ends(path, ".gif")) return "image/gif";
    if (ends(path, ".svg")) return "image/svg+xml";
    return "application/octet-stream";
}

static int hexv(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 0 - 1;
}

// the request's path (to a space, ?, or its end) decoded into OUT, MAX at
// most; 0 if it is not one we serve (not from /, a .. in it, too long)
static int urlpath(char *s, char *out, int max) {
    char *o;
    int a, b, n;
    o = out; n = 0;
    if (*s != '/') return 0;
    while (*s && *s != ' ' && *s != '?' && *s != CR && *s != '\n') {
        if (n + 1 >= max) return 0;
        if (*s == '%' && (a = hexv(s[1])) >= 0 && (b = hexv(s[2])) >= 0) { *o++ = a * 16 + b; s = s + 3; }
        else *o++ = *s++;
        ++n;
    }
    *o = 0;
    o = out;
    while (*o) {
        if (o[0] == '.' && o[1] == '.' && (o == out || o[-1] == '/') && (o[2] == '/' || !o[2])) return 0;
        ++o;
    }
    return 1;
}

static void closeconn(int k) {
    if (c_ff[k] >= 0) uclose(c_ff[k]);
    uclose(c_fd[k]);
    c_st[k] = C_FREE;
    full = 0;
}

// the head of an answer into K's buffer: CODE, its words, a type and a length (-1: none)
static char *head(int k, int code, char *words, char *type, int len) {
    char *p;
    p = cat(c_ob + k * OB, "HTTP/1.0 ");
    p = catn(p, code);
    p = cat(p, " ");
    p = cat(p, words);
    if (len < 0) c_ka[k] = 0;
    p = hcat(p, "\nServer: c4ix-httpd\nConnection: ");
    p = cat(p, c_ka[k] ? "keep-alive" : "close");
    p = hcat(p, "\nContent-Type: ");
    p = cat(p, type);
    if (len >= 0) { p = hcat(p, "\nContent-Length: "); p = catn(p, len); }
    p = hcat(p, "\n\n");
    return p;
}

// an answer with a short page of its own
static void fail(int k, int code, char *words, int body) {
    char *p, *s;
    char page[160];
    s = cat(page, "<html><body><h1>");
    s = catn(s, code);
    s = cat(s, " ");
    s = cat(s, words);
    s = cat(s, "</h1></body></html>\n");
    p = head(k, code, words, "text/html", ustrlen(page));
    if (body) p = cat(p, page);
    c_on[k] = p - (c_ob + k * OB);
    c_oo[k] = 0;
    c_eof[k] = 1;
}

static void logline(int k, char *m, char *path, int code) {
    char a[20];
    if (quiet) return;
    uprintf("%s %s %s %d\n", uipstr(c_ip[k], a), m, path, code);
}

// a request in K's buffer: its answer begun
static void answer(int k) {
    char path[PATHMAX], file[PATHMAX * 2], *r, *p, *m;
    int st[4], body, n;
    r = c_rq + k * RQ;
    c_st[k] = C_SEND;
    c_ff[k] = 0 - 1;
    c_dir[k] = 0;
    body = 1;
    ++served;
    ++c_nans[k];
    if (ustarts(r, "GET ")) { m = "GET"; r = r + 4; }
    else if (ustarts(r, "HEAD ")) { m = "HEAD"; r = r + 5; body = 0; }
    else { c_ka[k] = 0; fail(k, 501, "Not Implemented", 1); logline(k, "?", "-", 501); return; }
    if (!urlpath(r, path, PATHMAX)) { c_ka[k] = 0; fail(k, 400, "Bad Request", body); logline(k, m, "-", 400); return; }
    n = upathjoin(file, sizeof file, root, path + 1);
    if (n < 0 || ustat(file, st) < 0) { fail(k, 404, "Not Found", body); logline(k, m, path, 404); return; }
    if (st[0] == 1 && !ends(path, "/")) {
        // a directory named without its /: there, so that its links are its own
        p = hcat(c_ob + k * OB, "HTTP/1.0 301 Moved Permanently\nServer: c4ix-httpd\nConnection: ");
        p = cat(p, c_ka[k] ? "keep-alive" : "close");
        p = hcat(p, "\nLocation: ");
        p = cat(p, path);
        p = hcat(p, "/\nContent-Length: 0\n\n");
        c_on[k] = p - (c_ob + k * OB);
        c_oo[k] = 0;
        c_eof[k] = 1;
        logline(k, m, path, 301);
        return;
    }
    if (st[0] == 1) {
        // a directory: its index.html, or a list of it
        p = file + ustrlen(file);
        if (p > file && p[-1] != '/') { *p++ = '/'; *p = 0; }
        ustrcat(file, "index.html");
        if (ustat(file, st) < 0 || st[0] != 2) {
            *p = 0;
            ustrcpy(c_path + k * PATHMAX, file);
            p = head(k, 200, "OK", "text/html", 0 - 1);
            if (body) {
                p = cat(p, "<html><head><title>");
                p = cat(p, path);
                p = cat(p, "</title></head><body><h1>");
                p = cat(p, path);
                p = cat(p, "</h1><ul>\n");
                c_dir[k] = 1;
                c_di[k] = 0;
            }
            c_on[k] = p - (c_ob + k * OB);
            c_oo[k] = 0;
            c_eof[k] = !body;
            logline(k, m, path, 200);
            return;
        }
    }
    if (st[0] != 2 || (c_ff[k] = uopen(file, 0)) < 0) { c_ff[k] = 0 - 1; fail(k, 403, "Forbidden", body); logline(k, m, path, 403); return; }
    p = head(k, 200, "OK", ctype(file), st[1]);
    c_on[k] = p - (c_ob + k * OB);
    c_oo[k] = 0;
    c_eof[k] = !body;
    logline(k, m, path, 200);
}

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

// has the head H a line KEY (lower case, ':' included) whose value
// begins VAL, case aside
static int hdrval(char *h, char *key, char *val) {
    char *p, *k, *q;
    p = h;
    while (*p) {
        if (*p == '\n') {
            q = p + 1; k = key;
            while (*k && lower(*q) == *k) { ++q; ++k; }
            if (!*k) {
                while (*q == ' ' || *q == '\t') ++q;
                k = val;
                while (*k && lower(*q) == *k) { ++q; ++k; }
                if (!*k) return 1;
            }
        }
        ++p;
    }
    return 0;
}

// does the request R (its head END bytes) ask to keep its connection
static int wantka(char *r, int end) {
    int save, ka, i;
    save = r[end];
    r[end] = 0;
    ka = hdrval(r, "connection:", "keep-alive");
    if (!ka && !hdrval(r, "connection:", "close")) {
        // HTTP/1.1 keeps it unless it says not to
        i = 0;
        while (r[i] && r[i] != '\n') ++i;
        while (i > 0 && (r[i - 1] == CR || r[i - 1] == '\n')) --i;
        ka = i >= 8 && !ustrncmp(r + i - 8, "HTTP/1.1", 8);
    }
    r[end] = save;
    return ka;
}

static void scanreq(int k, int eof);

// K's answer is all sent: its connection kept for the next request (and
// what came after this one's head, a pipelined request, kept for it), or closed
static void answered(int k) {
    char *r;
    int rest, i, h;
    if (!c_ka[k]) { closeconn(k); return; }
    if (c_ff[k] >= 0) { uclose(c_ff[k]); full = 0; }
    c_ff[k] = 0 - 1;
    c_st[k] = C_READ;
    c_dir[k] = 0; c_eof[k] = 0; c_on[k] = 0; c_oo[k] = 0;
    r = c_rq + k * RQ;
    h = c_hend[k];
    rest = c_rn[k] - h;
    if (rest < 0) rest = 0;
    i = 0;
    while (i < rest) { r[i] = r[h + i]; ++i; }
    c_rn[k] = rest;
    r[rest] = 0;
    if (rest) scanreq(k, 0);
}

// K's buffer sent: more of its answer into it, or the end
static void refill(int k) {
    char name[64], *b, *p, *dir;
    int n, d, room;
    b = c_ob + k * OB;
    c_on[k] = 0;
    c_oo[k] = 0;
    if (c_eof[k]) { answered(k); return; }
    if (c_ff[k] >= 0) {
        n = uread(c_ff[k], b, OB);
        if (n <= 0) { answered(k); return; }
        c_on[k] = n;
        return;
    }
    if (c_dir[k]) {
        // a list's next lines, each an entry; then its end
        dir = c_path + k * PATHMAX;
        p = b;
        room = 1;
        while (room) {
            d = ureaddir(dir, c_di[k], name);
            if (d < 0) {
                p = cat(p, "</ul></body></html>\n");
                c_eof[k] = 1;
                room = 0;
            } else {
                ++c_di[k];
                p = cat(p, "<li><a href=\"");
                p = cat(p, name);
                if (d == 1) p = cat(p, "/");
                p = cat(p, "\">");
                p = cat(p, name);
                if (d == 1) p = cat(p, "/");
                p = cat(p, "</a></li>\n");
                if (p - b > OB - 200) room = 0;
            }
        }
        c_on[k] = p - b;
        return;
    }
    answered(k);
}

// a new connection: a slot for it, or a 503. None taken (no fd free, the
// kernel's EMFILE, or no file for it, ENFILE: the connection left on the
// queue, the listener still ready): FULL until a connection or a file is
// closed, or with none open, a while (the loop's sleep). Asked again at
// once, accept would fail at once, over and over
static void take() {
    int k, fd, ip, port;
    char *p, busy[96];
    if ((fd = uaccept4(lfd, &ip, &port, O_NONBLOCK)) < 0) { full = 1; return; }
    k = 0;
    while (k < NC && c_st[k] != C_FREE) ++k;
    if (k == NC) {
        p = hcat(busy, "HTTP/1.0 503 Service Unavailable\nConnection: close\nContent-Length: 0\n\n");
        write(fd, busy, p - busy);
        uclose(fd);
        return;
    }
    c_fd[k] = fd;
    c_st[k] = C_READ;
    c_rn[k] = 0;
    c_ff[k] = 0 - 1;
    c_ip[k] = ip;
    c_ka[k] = 0;
    c_eof[k] = 0;
    c_hend[k] = 0;
    c_nans[k] = 0;
    c_last[k] = __time();
}

// K's buffer holds a request's head, or the client's end (EOF) came: answered
static void scanreq(int k, int eof) {
    char *r;
    int i, end;
    r = c_rq + k * RQ;
    // the empty line that ends the head: \r\n\r\n, or \n\n
    end = 0 - 1;
    i = 0;
    while (end < 0 && i + 1 < c_rn[k]) {
        if (r[i] == '\n') {
            if (r[i + 1] == '\n') end = i + 2;
            else if (r[i + 1] == CR && r[i + 2] == '\n') end = i + 3;
        }
        ++i;
    }
    if (end < 0 && !eof) {
        if (c_rn[k] >= RQ - 1) { c_ka[k] = 0; fail(k, 413, "Request Too Large", 1); c_st[k] = C_SEND; }
        return;
    }
    if (end < 0) end = c_rn[k];
    c_hend[k] = end;
    c_ka[k] = !eof && wantka(r, end);
    answer(k);
}

// K's socket has bytes, or its end: the request's
static void readreq(int k) {
    char *r;
    int n;
    r = c_rq + k * RQ;
    n = uread(c_fd[k], r + c_rn[k], RQ - 1 - c_rn[k]);
    if (n < 0) return;                         // nothing after all
    if (n == 0 && c_rn[k] == 0) { closeconn(k); return; }
    c_rn[k] = c_rn[k] + n;
    r[c_rn[k]] = 0;
    scanreq(k, n == 0);
}

// K's socket has room: what its buffer holds, as much as goes
static void sendsome(int k) {
    int n;
    if (c_oo[k] >= c_on[k]) refill(k);
    if (c_st[k] == C_FREE || c_on[k] == 0) return;
    n = write(c_fd[k], c_ob + k * OB + c_oo[k], c_on[k] - c_oo[k]);
    if (n < 0) { closeconn(k); return; }
    c_oo[k] = c_oo[k] + n;
    if (c_oo[k] >= c_on[k] && c_eof[k]) answered(k);
}

// root no more: nobody, with no group but nogroup
int __c4ix_sys(int num, int a, int b, int c);      // libc4ix: any call
static int drop() {
    int id[3], g[1];
    if (ugeteuid()) return 1;
    g[0] = 65534;
    id[0] = 65534; id[1] = 65534; id[2] = 65534;
    return __c4ix_sys(SYS_CRED, CR_SETGROUPS, (int)g, 1) == 0 && __c4ix_sys(SYS_CRED, CR_SETRESGID, (int)id, 0) == 0 &&
           __c4ix_sys(SYS_CRED, CR_SETRESUID, (int)id, 0) == 0 && ugeteuid() == 65534;
}

static void usage() {
    ufprintf(STDERR, "usage: httpd [-p PORT] [-q] [-d] [-n COUNT] [DIR]\n");
    uexit(2);
}

int main(int argc, char **argv) {
    int p[NPOLL * 3], who[NPOLL];
    char *cargv[12];
    int port, k, n, i, st[4], now, ev, bg, limit, busy;
    port = 80; root = "/var/www"; quiet = 0; bg = 0; limit = 0;
    // the arguments, and the same but -d for the copy -d starts
    cargv[0] = "httpd";
    n = 1;
    k = 1;
    while (k < argc) {
        if (!ustrcmp(argv[k], "-d")) bg = 1;
        else {
            if (n < 11) { cargv[n] = argv[k]; ++n; }
            if ((!ustrcmp(argv[k], "-p") || !ustrcmp(argv[k], "-n")) && k + 1 < argc) {
                if (argv[k][1] == 'p') port = uatoi(argv[k + 1]); else limit = uatoi(argv[k + 1]);
                ++k;
                if (n < 11) { cargv[n] = argv[k]; ++n; }
            }
            else if (!ustrcmp(argv[k], "-q")) quiet = 1;
            else if (argv[k][0] == '-') usage();
            else root = argv[k];
        }
        ++k;
    }
    if (port <= 0 || port > 65535) usage();
    if (ustat(root, st) < 0 || st[0] != 1) { ufprintf(STDERR, "httpd: %s is not a directory\n", root); return 1; }
    if (bg) {
        cargv[n] = 0;
        if ((k = spawn("/bin/httpd", n, cargv)) < 0) { ufprintf(STDERR, "httpd: cannot start /bin/httpd\n"); return 1; }
        ufprintf(STDERR, "httpd: in the background, task %d\n", k);
        return 0;
    }
    if ((lfd = usocket(SOCK_TCP)) < 0) { ufprintf(STDERR, "httpd: no socket (no network in this kernel?)\n"); return 1; }
    if (ubind(lfd, port) < 0) { ufprintf(STDERR, "httpd: port %d is taken\n", port); return 1; }
    if (ulisten(lfd, 32) < 0) { ufprintf(STDERR, "httpd: cannot listen on %d\n", port); return 1; }
    if (!drop()) { ufprintf(STDERR, "httpd: cannot stop being root\n"); return 1; }
    ufprintf(STDERR, "httpd: serving %s on TCP port %d\n", root, port);
    // its connections at once: two fds each, its socket's and its file's,
    // of those free now. One more, and a connection taken with the last fd
    // could not open its file: a 403. Those past it wait on the queue
    n = 0;
    while (n < NPOLL && (who[n] = udup(lfd)) >= 0) ++n;
    cap = n / 2;
    while (n > 0) { --n; uclose(who[n]); }
    if (cap > NC) cap = NC;
    if (cap < 1) cap = 1;
    k = 0;
    while (k < NC) { c_st[k] = C_FREE; ++k; }
    while (1) {
        // the listener, and each connection: its request's bytes, or room to send
        p[0] = lfd; p[1] = POLL_IN; p[2] = 0;
        n = 1;
        now = __time();
        k = 0;
        while (k < NC) {
            if (c_st[k] != C_FREE && now - c_last[k] >= IDLE) closeconn(k);
            if (c_st[k] != C_FREE) {
                p[n * 3] = c_fd[k];
                p[n * 3 + 1] = c_st[k] == C_READ ? POLL_IN : POLL_OUT;
                p[n * 3 + 2] = 0;
                who[n] = k;
                ++n;
            }
            ++k;
        }
        // CAP connections, or no fd for another: the listener let be while
        // a connection is open, whose going asks again. With none open,
        // nothing of its own will free one: asked again after a sleep
        if (full && n == 1) { full = 0; umsleep(RETRY); continue; }
        if ((full || n - 1 >= cap) && n > 1) p[1] = 0;
        if (upoll(p, n, n > 1 ? 1000 : 0 - 1) < 0) { ufprintf(STDERR, "httpd: poll failed\n"); return 1; }
        now = __time();
        i = 1;
        while (i < n) {
            k = who[i];
            ev = p[i * 3 + 2];
            if (ev) c_last[k] = now;
            if (ev & (POLL_ERR | POLL_NVAL)) closeconn(k);
            else if (c_st[k] == C_READ && (ev & (POLL_IN | POLL_HUP))) readreq(k);
            else if (c_st[k] == C_SEND && (ev & POLL_OUT)) sendsome(k);
            else if (c_st[k] == C_SEND && (ev & POLL_HUP)) closeconn(k);
            ++i;
        }
        // -n: its answers given, and sent, it is done; a kept connection
        // with no request in it is not waited for
        if (limit > 0 && served >= limit) {
            k = 0;
            while (k < NC) { if (c_st[k] == C_READ && c_rn[k] == 0 && c_nans[k] > 0) closeconn(k); ++k; }
        }
        busy = 0; k = 0; while (k < NC) { if (c_st[k] != C_FREE) busy = 1; ++k; }
        if (limit > 0 && served >= limit && !busy) { uclose(lfd); return 0; }
        if (p[1] && (p[2] & POLL_IN)) take();
    }
    return 0;
}
