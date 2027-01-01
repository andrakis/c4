// C4IX userland: httpd -- a small web server (docs/c4pc-network.md): a
// directory's files over HTTP/1.0, GET and HEAD.
//
//   httpd [-p PORT] [-q] [-d] [-n COUNT] [-A PREFIX=UPSTREAM]... [-Q N] [DIR]
//                                 DIR (/var/www if not given) on PORT (80);
//                                 -q: no line per request on stdout;
//                                 -d: in the background (a copy of it
//                                 started, and this one done);
//                                 -n: COUNT answers, then done;
//                                 -A: PREFIX's requests to an upstream
//                                 (below); -Q: N of them waiting at most
//
// Started by root, as port 80 wants, it is www (80; nobody, 65534, where
// /etc/passwd has no www) once it has the port (plan-nonroot.md NR1): what
// it serves is what anyone on the machine may read, whatever DIR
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
//
// Upstreams (docs/codeengine.md): a request whose path begins PREFIX (or
// is PREFIX without its last /) is passed on as a CE1 line, "GET
// /api/funcs?image=3" and a newline, to a program that answers it with
// "STATUS LENGTH [TYPE]", a newline, then LENGTH bytes (TYPE
// application/json if not given), and is then ready for the next:
//   -A PREFIX=pipe:PROG[,ARG...][*N]   N copies of PROG (1), each reading
//                       requests on its standard input and answering on its
//                       standard output; started now, and again when one
//                       ends (at once, if it ran a second or more)
//   -A PREFIX=tcp:HOST:PORT[*N]        N connections to HOST:PORT (1), each
//                       made when a request wants it and kept; one that will
//                       not connect is let be for 5 s
// An upstream takes one request at a time, the oldest waiting. Up to -Q
// (32) wait for each PREFIX, a 503 past that. GET only (405). None that
// can be reached: 502; no answer begun in 5 s: 504, the upstream let go
// (a pipe's child killed, and started again). These are JSON,
// {"error": "..."}. An upstream's answer has a length, so the client's
// connection may be kept. Each upstream takes two fds, so two fewer for
// connections: "N connections at once" says how many.

#include "c4ix_user.h"
#include "c4ix_net.h"

enum {
    NC = 63, NPOLL = 64, RQ = 1024, OB = 2048, PATHMAX = C4IX_PATH_MAX, IDLE = 10000, RETRY = 100,
    C_FREE = 0, C_READ = 1, C_SEND = 2, CR = 13,
    C_WAIT = 3,      // for an upstream
    C_UPHEAD = 4,    // passed on: its answer's head awaited
    C_UPBODY = 5,    // the rest of its answer awaited
    O_NONBLOCK = 2048,
    NR = 4, NU = 8, NAV = 8, UB = 128, UPTIME = 5000, RESTART = 1000, DEADSKIP = 5000, QDEF = 32,
    U_DOWN = 0, U_CONN = 1, U_IDLE = 2, U_BUSY = 3, SIGKILL = 9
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
static int c_u[NC];                // the upstream answering it, or -1
static int c_rt[NC];               // the route it waits for
static int c_seq[NC];              // its place in the queue
static int c_wt[NC];               // when it began to wait
static int seq;

// -A's routes, and their upstreams (r_u0[r] to r_u0[r] + r_n[r] - 1)
static int nr, nu, qmax;
static char *r_pre[NR], *r_spec[NR];
static int r_plen[NR], r_tcp[NR], r_ip[NR], r_port[NR], r_n[NR], r_u0[NR], r_argc[NR];
static char *r_av[NR * NAV];
static int u_r[NU], u_st[NU], u_w[NU], u_rd[NU], u_pid[NU], u_k[NU], u_t[NU], u_born[NU], u_left[NU], u_hn[NU], u_tried[NU];
static char u_hb[NU * UB];         // an answer's head as it comes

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

static void updown(int u);
static void closeconn(int k) {
    if (c_u[k] >= 0) { updown(c_u[k]); c_u[k] = 0 - 1; }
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

// ---- upstreams (-A) ----

// K's request's target (its path and query, as they came) into OUT
static char *target(int k, char *out, int max) {
    char *s, *o;
    s = c_rq + k * RQ;
    while (*s && *s != ' ') ++s;
    while (*s == ' ') ++s;
    o = out;
    while (*s && *s != ' ' && *s != CR && *s != '\n' && o - out < max - 1) *o++ = *s++;
    *o = 0;
    return out;
}

// the route whose PREFIX begins path S (or is S and a /), or -1
static int route(char *s) {
    int r, n;
    r = 0;
    while (r < nr) {
        n = r_plen[r];
        if (!ustrncmp(s, r_pre[r], n)) return r;
        if (n > 1 && r_pre[r][n - 1] == '/' && !ustrncmp(s, r_pre[r], n - 1) && (s[n - 1] == ' ' || s[n - 1] == '?' || s[n - 1] == CR || s[n - 1] == '\n' || !s[n - 1])) return r;
        ++r;
    }
    return 0 - 1;
}

static char *words(int code) {
    if (code == 200) return "OK";
    if (code == 201) return "Created";
    if (code == 204) return "No Content";
    if (code == 400) return "Bad Request";
    if (code == 403) return "Forbidden";
    if (code == 404) return "Not Found";
    if (code == 405) return "Method Not Allowed";
    if (code == 500) return "Internal Server Error";
    if (code == 502) return "Bad Gateway";
    if (code == 503) return "Service Unavailable";
    if (code == 504) return "Gateway Timeout";
    return "Status";
}

// an answer of our own for a routed request: {"error": MSG}
static void jfail(int k, int code, char *msg) {
    char *p, body[160], t[PATHMAX];
    p = cat(body, "{\"error\":\"");
    p = cat(p, msg);
    p = cat(p, "\"}");
    p = head(k, code, words(code), "application/json", ustrlen(body));
    p = cat(p, body);
    c_on[k] = p - (c_ob + k * OB);
    c_oo[k] = 0;
    c_eof[k] = 1;
    c_st[k] = C_SEND;
    logline(k, "GET", target(k, t, PATHMAX), code);
}

// upstream U let go: its fds closed, its child killed (and waited for)
static void updown(int u) {
    long st[2];
    if (u_w[u] >= 0) uclose(u_w[u]);
    if (u_rd[u] >= 0 && u_rd[u] != u_w[u]) uclose(u_rd[u]);
    u_w[u] = 0 - 1; u_rd[u] = 0 - 1;
    if (u_pid[u] > 0) { ukill(u_pid[u], SIGKILL); uwaitpid(u_pid[u], st, 0); }
    u_pid[u] = 0 - 1;
    u_st[u] = U_DOWN;
    u_k[u] = 0 - 1;
    u_t[u] = __time();
    full = 0;
}

// a pipe upstream's child started, its standard input and output ours
static void upstart(int u) {
    int r;
    long a[2], b[2];
    int s0, s1;
    r = u_r[u];
    u_born[u] = __time();
    u_t[u] = u_born[u];
    if (upipe(a) < 0) return;
    if (upipe(b) < 0) { uclose(a[0]); uclose(a[1]); return; }
    ucloexec(a[1], 1); ucloexec(b[0], 1);
    s0 = udup(0); s1 = udup(1);
    if (s0 >= 0) ucloexec(s0, 1);
    if (s1 >= 0) ucloexec(s1, 1);
    udup2(a[0], 0); udup2(b[1], 1);
    uclose(a[0]); uclose(b[1]);
    u_pid[u] = spawn(r_av[r * NAV], r_argc[r], r_av + r * NAV);
    if (s0 >= 0) { udup2(s0, 0); uclose(s0); } else uclose(0);
    if (s1 >= 0) { udup2(s1, 1); uclose(s1); } else uclose(1);
    if (u_pid[u] < 0) { uclose(a[1]); uclose(b[0]); u_pid[u] = 0 - 1; return; }
    u_w[u] = a[1]; u_rd[u] = b[0];
    u_st[u] = U_IDLE;
}

// a TCP upstream's connection begun: made (idle), making it, or not (down)
static void upconnect(int u) {
    int r, fd, e;
    r = u_r[u];
    u_tried[u] = 1;
    u_t[u] = __time();
    if ((fd = usocket2(SOCK_TCP, O_NONBLOCK)) < 0) return;
    ucloexec(fd, 1);
    u_w[u] = fd; u_rd[u] = fd;
    e = uconnect(fd, r_ip[r], r_port[r]);
    if (e == 0) u_st[u] = U_IDLE;
    else if (e == NET_INPROGRESS) u_st[u] = U_CONN;
    else updown(u);
}

// K's request to upstream U, as a CE1 line: 0, or -1 (U let go)
static int sendup(int u, int k) {
    char line[RQ + 8], *p;
    int n;
    p = cat(line, "GET ");
    target(k, p, RQ);
    p = p + ustrlen(p);
    *p++ = '\n';
    n = p - line;
    if (write(u_w[u], line, n) != n) { updown(u); return 0 - 1; }
    u_st[u] = U_BUSY; u_k[u] = k; u_t[u] = __time(); u_hn[u] = 0; u_left[u] = 0;
    c_u[k] = u; c_st[k] = C_UPHEAD; c_last[k] = u_t[u];
    return 0;
}

// pipe children started again, and waiting requests given upstreams
static void dispatch() {
    int r, u, k, best, now, alive, free_;
    now = __time();
    u = 0;
    while (u < nu) {
        if (u_st[u] == U_DOWN && !r_tcp[u_r[u]] && now - u_born[u] >= RESTART) upstart(u);
        ++u;
    }
    r = 0;
    while (r < nr) {
        while (1) {
            best = 0 - 1;
            k = 0;
            while (k < NC) {
                if (c_st[k] == C_WAIT && c_rt[k] == r && (best < 0 || c_seq[k] < c_seq[best])) best = k;
                ++k;
            }
            if (best < 0) break;
            free_ = 0 - 1; alive = 0;
            u = r_u0[r];
            while (u < r_u0[r] + r_n[r]) {
                if (u_st[u] == U_IDLE && free_ < 0) free_ = u;
                if (u_st[u] != U_DOWN) alive = 1;
                ++u;
            }
            u = r_u0[r];
            while (r_tcp[r] && free_ < 0 && u < r_u0[r] + r_n[r]) {
                if (u_st[u] == U_DOWN && (!u_tried[u] || now - u_t[u] >= DEADSKIP)) {
                    upconnect(u);
                    if (u_st[u] == U_IDLE) free_ = u;
                    if (u_st[u] != U_DOWN) alive = 1;
                }
                ++u;
            }
            if (free_ >= 0) { sendup(free_, best); continue; }
            if (!alive) { jfail(best, 502, "the upstream cannot be reached"); continue; }
            break;
        }
        ++r;
    }
}

// upstream U done with its answer: ready for the next
static void upidle(int u, int k) {
    u_st[u] = U_IDLE;
    u_k[u] = 0 - 1;
    c_u[k] = 0 - 1;
    c_eof[k] = 1;
}

// K's upstream has bytes, or its end: the answer's head, and its HTTP head begun
static void uphead(int k) {
    char *h, *p, *q, type[64], t[PATHMAX];
    int u, n, i, st, len, extra;
    u = c_u[k];
    h = u_hb + u * UB;
    n = uread(u_rd[u], h + u_hn[u], UB - 1 - u_hn[u]);
    if (n < 0) return;
    if (n == 0) { c_u[k] = 0 - 1; updown(u); jfail(k, 502, "the upstream ended"); return; }
    u_hn[u] = u_hn[u] + n;
    i = 0;
    while (i < u_hn[u] && h[i] != '\n') ++i;
    if (i == u_hn[u] && u_hn[u] < UB - 1) return;
    // STATUS LENGTH [TYPE]
    st = 0 - 1; len = 0 - 1;
    if (i < u_hn[u] && i >= 5 && h[3] == ' ' && h[0] >= '1' && h[0] <= '5' && h[1] >= '0' && h[1] <= '9' && h[2] >= '0' && h[2] <= '9') {
        st = (h[0] - '0') * 100 + (h[1] - '0') * 10 + h[2] - '0';
        p = h + 4; len = 0;
        if (*p < '0' || *p > '9') len = 0 - 1;
        while (len >= 0 && *p >= '0' && *p <= '9' && len < 100000000) { len = len * 10 + *p - '0'; ++p; }
        q = type;
        ustrcpy(q, "application/json");
        if (*p == ' ') {
            ++p;
            while (p < h + i && *p != CR && *p > ' ' && q < type + 63) *q++ = *p++;
            *q = 0;
            if (q == type) ustrcpy(type, "application/json");
        }
        else if (*p != '\n' && *p != CR) len = 0 - 1;
    }
    extra = u_hn[u] - (i + 1);
    if (st < 0 || len < 0 || extra > len) { c_u[k] = 0 - 1; updown(u); jfail(k, 502, "the upstream's answer is not CE1"); return; }
    p = head(k, st, words(st), type, len);
    n = 0;
    while (n < extra) { p[n] = h[i + 1 + n]; ++n; }
    c_on[k] = p + extra - (c_ob + k * OB);
    c_oo[k] = 0;
    c_eof[k] = 0;
    c_st[k] = C_SEND;
    u_left[u] = len - extra;
    if (!u_left[u]) upidle(u, k);
    logline(k, "GET", target(k, t, PATHMAX), st);
}

// K's upstream has more of its answer: into K's buffer, to send
static void upbody(int k) {
    int u, n;
    u = c_u[k];
    n = u_left[u] < OB ? u_left[u] : OB;
    n = uread(u_rd[u], c_ob + k * OB, n);
    if (n < 0) return;
    if (n == 0) { closeconn(k); return; }
    c_on[k] = n;
    c_oo[k] = 0;
    u_left[u] = u_left[u] - n;
    u_t[u] = __time();
    c_st[k] = C_SEND;
    if (!u_left[u]) upidle(u, k);
}

// ---- the routes, from -A PREFIX=SPEC: 1, or 0 (not one) ----
static char r_buf[NR * 256];
static int addroute(char *arg) {
    char *a, *e, *s, *c;
    int r, n, k;
    if (nr == NR || ustrlen(arg) >= 256) return 0;
    a = r_buf + nr * 256;
    ustrcpy(a, arg);
    e = a;
    while (*e && *e != '=') ++e;
    if (*e != '=' || e == a || *a != '/') return 0;
    r = nr;
    *e = 0;
    r_pre[r] = a; r_plen[r] = ustrlen(a); r_spec[r] = arg + (e - a) + 1;
    s = e + 1;
    // *N at the end
    n = 1;
    c = s + ustrlen(s);
    while (c > s && c[-1] >= '0' && c[-1] <= '9') --c;
    if (c > s && c[-1] == '*' && *c) { n = uatoi(c); c[-1] = 0; }
    if (n < 1 || nu + n > NU) return 0;
    if (ustarts(s, "pipe:")) {
        r_tcp[r] = 0;
        s = s + 5;
        k = 0;
        while (*s && k < NAV - 1) {
            r_av[r * NAV + k] = s;
            ++k;
            while (*s && *s != ',') ++s;
            if (*s == ',') { *s = 0; ++s; }
        }
        r_av[r * NAV + k] = 0;
        r_argc[r] = k;
        if (!k || *r_av[r * NAV] != '/') return 0;
    }
    else if (ustarts(s, "tcp:")) {
        r_tcp[r] = 1;
        s = s + 4;
        c = s;
        while (*c && *c != ':') ++c;
        if (*c != ':') return 0;
        *c = 0;
        r_port[r] = uatoi(c + 1);
        if (r_port[r] <= 0 || r_port[r] > 65535) return 0;
        if (!(r_ip[r] = uresolve(s))) { ufprintf(STDERR, "httpd: %s: no such host\n", s); return 0; }
        *c = ':';
    }
    else return 0;
    r_n[r] = n; r_u0[r] = nu;
    k = 0;
    while (k < n) {
        u_r[nu] = r; u_st[nu] = U_DOWN; u_w[nu] = 0 - 1; u_rd[nu] = 0 - 1; u_pid[nu] = 0 - 1;
        u_k[nu] = 0 - 1; u_born[nu] = 0 - RESTART; u_tried[nu] = 0;
        ++nu; ++k;
    }
    ++nr;
    return 1;
}

// a request in K's buffer: its answer begun
static void answer(int k) {
    char path[PATHMAX], file[PATHMAX * 2], *r, *p, *m;
    long st[4];
    int body, n;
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
    if ((n = route(r)) >= 0) {
        // an upstream's: in the queue for one, or not
        if (!body) { fail(k, 405, "Method Not Allowed", 0); logline(k, m, "-", 405); return; }
        st[0] = 0; st[1] = 0;
        while (st[1] < NC) { if (c_st[st[1]] == C_WAIT && c_rt[st[1]] == n) ++st[0]; ++st[1]; }
        if (st[0] >= qmax) { jfail(k, 503, "too many requests waiting"); return; }
        c_st[k] = C_WAIT; c_rt[k] = n; c_seq[k] = ++seq; c_wt[k] = __time();
        dispatch();
        return;
    }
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
    ucloexec(c_ff[k], 1);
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
    char name[UNAME_BUF], *b, *p, *dir;
    int n, d, room;
    b = c_ob + k * OB;
    c_on[k] = 0;
    c_oo[k] = 0;
    if (c_eof[k]) { answered(k); return; }
    if (c_u[k] >= 0) { c_st[k] = C_UPBODY; return; }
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
            d = udirent(dir, c_di[k], name);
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
    ucloexec(fd, 1);
    c_fd[k] = fd;
    c_st[k] = C_READ;
    c_u[k] = 0 - 1;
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

// root no more: www (plan-nonroot.md NR1), or nobody, with no group but
// nogroup, where /etc/passwd has no www (a system's /etc from before NR1,
// kept by its upgrades)
long __c4ix_sys(int num, long a, long b, long c);   // libc4ix: any call
static int drop() {
    long id[3], g[1];
    if (ugeteuid()) return 1;
    if (udropto("www") == 0) return 1;
    g[0] = 65534;
    id[0] = 65534; id[1] = 65534; id[2] = 65534;
    return __c4ix_sys(SYS_CRED, CR_SETGROUPS, (long)g, 1) == 0 && __c4ix_sys(SYS_CRED, CR_SETRESGID, (long)id, 0) == 0 &&
           __c4ix_sys(SYS_CRED, CR_SETRESUID, (long)id, 0) == 0 && ugeteuid() == 65534;
}

static void usage() {
    ufprintf(STDERR, "usage: httpd [-p PORT] [-q] [-d] [-n COUNT] [-A PREFIX=pipe:PROG[,ARG...][*N]|PREFIX=tcp:HOST:PORT[*N]]... [-Q N] [DIR]\n");
    uexit(2);
}

int main(int argc, char **argv) {
    long p[POLL_MAX * 3];
    int who[POLL_MAX];
    char *cargv[24];
    int port, k, n, i;
    long st[4];
    int now, ev, bg, limit, busy, nconn, u;
    port = 80; root = "/var/www"; quiet = 0; bg = 0; limit = 0; qmax = QDEF;
    // the arguments, and the same but -d for the copy -d starts
    cargv[0] = "httpd";
    n = 1;
    k = 1;
    while (k < argc) {
        if (!ustrcmp(argv[k], "-d")) bg = 1;
        else {
            if (n < 23) { cargv[n] = argv[k]; ++n; }
            if ((!ustrcmp(argv[k], "-p") || !ustrcmp(argv[k], "-n") || !ustrcmp(argv[k], "-A") || !ustrcmp(argv[k], "-Q")) && k + 1 < argc) {
                if (n < 23) { cargv[n] = argv[k + 1]; ++n; }
                if (argv[k][1] == 'p') port = uatoi(argv[k + 1]);
                else if (argv[k][1] == 'n') limit = uatoi(argv[k + 1]);
                else if (argv[k][1] == 'Q') qmax = uatoi(argv[k + 1]);
                else if (!addroute(argv[k + 1])) { ufprintf(STDERR, "httpd: -A %s: not PREFIX=pipe:/PROG[,ARG...][*N] or PREFIX=tcp:HOST:PORT[*N]\n", argv[k + 1]); return 2; }
                ++k;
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
    ucloexec(lfd, 1);
    if (!drop()) { ufprintf(STDERR, "httpd: cannot stop being root\n"); return 1; }
    // its connections at once: two fds each, its socket's and its file's,
    // of those free now, less two for each upstream. One more, and a
    // connection taken with the last fd could not open its file: a 403.
    // Those past it wait on the queue
    n = 0;
    while (n < NPOLL && (who[n] = udup(lfd)) >= 0) ++n;
    cap = (n - 2 * nu) / 2;
    while (n > 0) { --n; uclose(who[n]); }
    if (cap > NC) cap = NC;
    if (cap < 1) cap = 1;
    ufprintf(STDERR, "httpd: serving %s on TCP port %d, %d connections at once\n", root, port, cap);
    k = 0;
    while (k < nr) { ufprintf(STDERR, "httpd: %s to %s\n", r_pre[k], r_spec[k]); ++k; }
    k = 0;
    while (k < NC) { c_st[k] = C_FREE; c_u[k] = 0 - 1; ++k; }
    dispatch();
    while (1) {
        now = __time();
        // what has waited too long: for an upstream, or for its answer
        k = 0;
        while (k < NC) {
            if (c_st[k] == C_WAIT && now - c_wt[k] >= UPTIME) jfail(k, 504, "no upstream was free in time");
            else if (c_st[k] == C_UPHEAD && now - u_t[c_u[k]] >= UPTIME) { u = c_u[k]; c_u[k] = 0 - 1; updown(u); jfail(k, 504, "the upstream did not answer in time"); }
            else if (c_st[k] == C_UPBODY && now - u_t[c_u[k]] >= UPTIME) closeconn(k);
            ++k;
        }
        dispatch();
        // the listener, each connection (its request's bytes, room to
        // send, or its upstream's answer), and each upstream not answering
        // one (being connected, or idle: its end)
        p[0] = lfd; p[1] = POLL_IN; p[2] = 0;
        n = 1;
        nconn = 0;
        k = 0;
        while (k < NC) {
            if (c_st[k] != C_FREE && c_st[k] != C_WAIT && now - c_last[k] >= IDLE) closeconn(k);
            if (c_st[k] != C_FREE) ++nconn;
            if (c_st[k] != C_FREE && c_st[k] != C_WAIT && n < POLL_MAX) {
                if (c_st[k] == C_UPHEAD || c_st[k] == C_UPBODY) { p[n * 3] = u_rd[c_u[k]]; p[n * 3 + 1] = POLL_IN; }
                else { p[n * 3] = c_fd[k]; p[n * 3 + 1] = c_st[k] == C_READ ? POLL_IN : POLL_OUT; }
                p[n * 3 + 2] = 0;
                who[n] = k;
                ++n;
            }
            ++k;
        }
        u = 0;
        while (u < nu) {
            if ((u_st[u] == U_CONN || u_st[u] == U_IDLE) && n < POLL_MAX) {
                p[n * 3] = u_rd[u];
                p[n * 3 + 1] = u_st[u] == U_CONN ? POLL_OUT : POLL_IN;
                p[n * 3 + 2] = 0;
                who[n] = NC + u;
                ++n;
            }
            ++u;
        }
        // CAP connections, or no fd for another: the listener let be while
        // a connection is open, whose going asks again. With none open,
        // nothing of its own will free one: asked again after a sleep
        if (full && nconn == 0) { full = 0; umsleep(RETRY); continue; }
        if ((full || nconn >= cap) && nconn > 0) p[1] = 0;
        if (upoll(p, n, n > 1 || nu > 0 ? 1000 : 0 - 1) < 0) { ufprintf(STDERR, "httpd: poll failed\n"); return 1; }
        now = __time();
        i = 1;
        while (i < n) {
            k = who[i];
            ev = p[i * 3 + 2];
            if (k >= NC) {
                // an upstream: connected, or not; idle, and ended
                u = k - NC;
                if (ev && u_st[u] == U_CONN) {
                    if (uconnect(u_rd[u], r_ip[u_r[u]], r_port[u_r[u]]) == 0) u_st[u] = U_IDLE; else updown(u);
                }
                else if (ev && u_st[u] == U_IDLE) { updown(u); u_tried[u] = 0; }
            }
            else if (c_st[k] == C_UPHEAD || c_st[k] == C_UPBODY) {
                if (ev) c_last[k] = now;
                if (ev & (POLL_ERR | POLL_NVAL)) {
                    if (c_st[k] == C_UPHEAD) { u = c_u[k]; c_u[k] = 0 - 1; updown(u); jfail(k, 502, "the upstream's connection broke"); }
                    else closeconn(k);
                }
                else if (ev & (POLL_IN | POLL_HUP)) { if (c_st[k] == C_UPHEAD) uphead(k); else upbody(k); }
            }
            else {
                if (ev) c_last[k] = now;
                if (ev & (POLL_ERR | POLL_NVAL)) closeconn(k);
                else if (c_st[k] == C_READ && (ev & (POLL_IN | POLL_HUP))) readreq(k);
                else if (c_st[k] == C_SEND && (ev & POLL_OUT)) sendsome(k);
                else if (c_st[k] == C_SEND && (ev & POLL_HUP)) closeconn(k);
            }
            ++i;
        }
        dispatch();
        // -n: its answers given, and sent, it is done; a kept connection
        // with no request in it is not waited for
        if (limit > 0 && served >= limit) {
            k = 0;
            while (k < NC) { if (c_st[k] == C_READ && c_rn[k] == 0 && c_nans[k] > 0) closeconn(k); ++k; }
        }
        busy = 0; k = 0; while (k < NC) { if (c_st[k] != C_FREE) busy = 1; ++k; }
        if (limit > 0 && served >= limit && !busy) {
            uclose(lfd);
            u = 0; while (u < nu) { updown(u); ++u; }
            return 0;
        }
        if (p[1] && (p[2] & POLL_IN)) take();
    }
    return 0;
}
