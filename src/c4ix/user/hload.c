// C4IX userland: hload -- an HTTP load maker, after Apache's ab
// (docs/c4pc-network.md): N requests for one URL, C at a time, from T
// threads (docs/c4ix-threads.md), and ab's report of them.
//
//   hload [-n N] [-c C] [-t T] [-k] [-i] [-s S] [-q] [-B] URL
//                 N requests in all (1); C of them at once (1), each on
//                 a connection of its own; T threads (1, C at most), each
//                 polling its share of the C; -k: keep-alive, a
//                 connection kept for the next request when the server
//                 says it may be; -i: HEAD, not GET; -s: S seconds a
//                 request may take (30); -q: no "Completed" lines; -B:
//                 connections made by a uconnect that waits, the thread's
//                 others waiting meanwhile (to compare).
//                 URL: [http://]HOST[:PORT][/PATH]
//
// A connection is made on a socket that does not wait (usocket2): its
// uconnect says NET_INPROGRESS, and the thread polls it for POLL_OUT
// with its others. Times are the machine's milliseconds (__time).
//   Connect     from the SYN to the connection made, 0 for a kept one
//   Waiting     from the request sent to the answer's first bytes
//   Processing  from the request sent to its answer's end
//   Total       Connect + Processing
// A request fails when its connection cannot be made or written to
// (Connect, Write), when the connection ends before its answer does or
// it takes more than S seconds (Receive, Exceptions), or when its body's
// length is not the first answer's (Length): failed requests are counted,
// and only the others timed. Non-2xx answers are timed, and counted too.

#include "c4ix_user.h"
#include "c4ix_net.h"

enum {
    MAXT = 16, MAXC = 256, PERT = 64, HB = 512, RB = 4096, MAXN = 1000000,
    S_NEED = 0, S_READ = 1, S_DONE = 2, S_CONN = 3, S_WAIT = 4, CR = 13, O_NONBLOCK = 2048
};

// the options and the request
static int nreq, conc, nthr, keep, headonly, tmo, quiet, blocking;
static int hip, hport;
static char *host, *path;
static char req[600];
static int reqlen;

// shared, each word changed by one atomic
static long issued;       // requests taken by a connection (the atomics' words, as these four)
static long ndone;        // requests answered: each one's index in the records
static long doclen;       // the first 2xx answer's body length (-1 none yet)
static long srvset;       // the server's name taken (0 not yet, 1 being, 2 done)
static char srv[64];
static int *r_conn, *r_wait, *r_proc, *r_tot;   // ms, one of each per answer

// each thread's counts
static int t_conns[MAXT], t_kareq[MAXT], t_fconn[MAXT], t_fwrite[MAXT], t_frecv[MAXT],
           t_fexc[MAXT], t_flen[MAXT], t_non2xx[MAXT], t_kb[MAXT], t_b[MAXT], t_hkb[MAXT], t_hb[MAXT],
           t_nosock[MAXT];
static char t_buf[MAXT * RB];

// each connection's
static int s_fd[MAXC], s_st[MAXC], s_t0[MAXC], s_tc[MAXC], s_tw[MAXC], s_hn[MAXC], s_inb[MAXC],
           s_blen[MAXC], s_bgot[MAXC], s_ka[MAXC], s_code[MAXC], s_reqs[MAXC], s_ws[MAXC];
static char s_hdr[MAXC * HB];

static void usage() {
    ufprintf(STDERR, "usage: hload [-n N] [-c C] [-t T] [-k] [-i] [-s S] [-q] [-B] [http://]HOST[:PORT][/PATH]\n");
    uexit(2);
}

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

// the head's line that begins KEY (lower case, ':' included), case aside:
// what follows it, its spaces passed; 0 if there is none
static char *hfind(char *h, char *key) {
    char *p, *k, *q;
    p = h;
    while (*p) {
        if (*p == '\n') {
            q = p + 1; k = key;
            while (*k && lower(*q) == *k) { ++q; ++k; }
            if (!*k) { while (*q == ' ' || *q == '\t') ++q; return q; }
        }
        ++p;
    }
    return 0;
}

// does V (after the header's ':') begin WORD, case aside
static int hword(char *v, char *word) {
    while (*word && lower(*v) == *word) { ++v; ++word; }
    return !*word;
}

static void addb(int *kb, int *b, int n) {
    *b = *b + n;
    if (*b >= 1024) { *kb = *kb + (*b >> 10); *b = *b & 1023; }
}

static void endconn(int s) {
    if (s_fd[s] >= 0) uclose(s_fd[s]);
    s_fd[s] = 0 - 1;
}

// S's request sent on its connection, begun at T0: S reads its answer
static void sendreq(int k, int s, int t0) {
    // (a socket that does not wait may take less than all of it: a
    // connection's first request, or one after a whole answer, finds its
    // send ring empty, so that is a failure too)
    if (write(s_fd[s], req, reqlen) != reqlen) { endconn(s); ++t_fwrite[k]; s_st[s] = S_NEED; return; }
    s_t0[s] = t0;
    s_tw[s] = 0 - 1;
    s_hn[s] = 0;
    s_inb[s] = 0;
    s_blen[s] = 0 - 1;
    s_bgot[s] = 0;
    s_ka[s] = 0;
    s_code[s] = 0;
    ++s_reqs[s];
    s_st[s] = S_READ;
}

// S's connection made (uconnect 0), NOW: timed and counted, and its request sent
static void connected(int k, int s, int now) {
    s_reqs[s] = 0;
    ++t_conns[k];
    s_tc[s] = now - s_t0[s];
    sendreq(k, s, s_t0[s]);
}

// S needs a request: the next one, sent, or its connection begun; or none
// left, and S is done
static void start(int k, int s) {
    int fd, r, t0;
    if (__c4_fadd((long)&issued, 1) >= nreq) { endconn(s); s_st[s] = S_DONE; return; }
    t0 = __time();
    s_tc[s] = 0;
    if (s_fd[s] < 0) {
        if ((fd = blocking ? usocket(SOCK_TCP) : usocket2(SOCK_TCP, O_NONBLOCK)) < 0) {
            // the kernel's sockets all in use (NSOCK, closed ones waiting
            // out TIME_WAIT among them): the request given back, and S
            // waits (S_WAIT) while the worker polls its other connections
            // a millisecond at most -- on loopback httpd's sockets are in
            // the same table, and only reading those answers frees them;
            // 5 s of none fails it
            if (s_ws[s] == 0) s_ws[s] = t0;
            else if (t0 - s_ws[s] >= 5000) { s_ws[s] = 0; ++t_fconn[k]; return; }
            __c4_fadd((long)&issued, 0 - 1);
            ++t_nosock[k];
            s_st[s] = S_WAIT;
            return;
        }
        s_ws[s] = 0;
        s_t0[s] = t0;
        r = uconnect(fd, hip, hport);
        // the SYN sent: the worker polls for POLL_OUT, the connection made
        if (r == NET_INPROGRESS) { s_fd[s] = fd; s_st[s] = S_CONN; return; }
        if (r < 0) { uclose(fd); ++t_fconn[k]; return; }
        s_fd[s] = fd;
        connected(k, s, __time());
        return;
    }
    ++t_kareq[k];
    sendreq(k, s, t0);
}

// S's handshake has an answer (POLL_OUT, POLL_ERR): made, or failed
static void connecting(int k, int s, int now) {
    int r;
    r = uconnect(s_fd[s], hip, hport);
    if (r == NET_INPROGRESS) return;
    if (r < 0) { endconn(s); ++t_fconn[k]; s_st[s] = S_NEED; return; }
    connected(k, s, now);
}

// S's answer is whole: timed and counted, and S ready for the next request
static void finish(int k, int s, int now) {
    int i, old, tot, step;
    tot = now - s_t0[s];
    i = __c4_fadd((long)&ndone, 1);
    if (i < nreq) {
        r_conn[i] = s_tc[s];
        r_wait[i] = s_tw[s] - s_tc[s];
        r_proc[i] = tot - s_tc[s];
        r_tot[i] = tot;
    }
    if (s_code[s] >= 200 && s_code[s] < 300) {
        old = __c4_cas((long)&doclen, 0 - 1, s_bgot[s]);
        if (old >= 0 && old != s_bgot[s]) ++t_flen[k];
    }
    else ++t_non2xx[k];
    if (!quiet && nreq >= 100) {
        step = nreq / 10;
        if ((i + 1) % step == 0 && i + 1 < nreq) ufprintf(STDERR, "Completed %d requests\n", i + 1);
    }
    if (!(keep && s_ka[s] && s_blen[s] >= 0)) endconn(s);
    s_st[s] = S_NEED;
}

// the head is in: its code, length, keep-alive and server
static void parsehead(int s) {
    char *h, *v, *d;
    int n;
    h = s_hdr + s * HB;
    if (ustarts(h, "HTTP/")) {
        v = h + 5;
        while (*v && *v != ' ') ++v;
        while (*v == ' ') ++v;
        s_code[s] = uatoi(v);
    }
    if ((v = hfind(h, "content-length:"))) s_blen[s] = uatoi(v);
    if ((v = hfind(h, "connection:"))) s_ka[s] = hword(v, "keep-alive");
    if (headonly) s_blen[s] = 0;
    if (srvset == 0 && __c4_cas((long)&srvset, 0, 1) == 0) {
        d = srv; n = 0;
        if ((v = hfind(h, "server:"))) while (*v && *v != CR && *v != '\n' && n < 63) { *d++ = *v++; ++n; }
        *d = 0;
        srvset = 2;
    }
}

// S's socket has bytes, or its end (poll said EV)
static void readsome(int k, int s, int now, int ev) {
    char *b, *h;
    int n, i, c, hn;
    b = t_buf + k * RB;
    n = uread(s_fd[s], b, RB);
    // nothing (a socket that does not wait), or, with POLL_ERR, a reset
    if (n < 0) { if (ev & POLL_ERR) { endconn(s); ++t_frecv[k]; s_st[s] = S_NEED; } return; }
    if (n == 0) {
        // the end: an answer without a length is whole; any other is short
        if (s_inb[s] && s_blen[s] < 0) { s_blen[s] = s_bgot[s]; s_ka[s] = 0; finish(k, s, now); endconn(s); return; }
        endconn(s);
        ++t_frecv[k];
        s_st[s] = S_NEED;
        return;
    }
    if (s_tw[s] < 0) s_tw[s] = now - s_t0[s];
    addb(&t_kb[k], &t_b[k], n);
    i = 0;
    if (!s_inb[s]) {
        h = s_hdr + s * HB;
        hn = s_hn[s];
        while (i < n && !s_inb[s]) {
            c = b[i];
            ++i;
            if (hn >= HB - 1) { endconn(s); ++t_fexc[k]; s_st[s] = S_NEED; return; }
            h[hn] = c;
            ++hn;
            if (c == '\n' && hn >= 2 && (h[hn - 2] == '\n' || (hn >= 3 && h[hn - 2] == CR && h[hn - 3] == '\n'))) {
                h[hn] = 0;
                s_inb[s] = 1;
                parsehead(s);
            }
        }
        s_hn[s] = hn;
    }
    if (s_inb[s]) {
        s_bgot[s] = s_bgot[s] + n - i;
        addb(&t_hkb[k], &t_hb[k], n - i);
        if (s_blen[s] >= 0 && s_bgot[s] >= s_blen[s]) finish(k, s, now);
    }
}

// thread K: its share of the connections, until every request is taken and answered
static int worker(int k) {
    long p[PERT * 3];
    int who[PERT];
    int lo, hi, s, n, i, ev, now, waiting;
    lo = k * conc / nthr;
    hi = (k + 1) * conc / nthr;
    s = lo;
    while (s < hi) { s_fd[s] = 0 - 1; s_st[s] = S_NEED; s_ws[s] = 0; ++s; }
    while (1) {
        n = 0;
        waiting = 0;
        s = lo;
        while (s < hi) {
            if (s_st[s] == S_WAIT) s_st[s] = S_NEED;
            while (s_st[s] == S_NEED) start(k, s);
            if (s_st[s] == S_WAIT) ++waiting;
            if (s_st[s] == S_READ || s_st[s] == S_CONN) {
                p[n * 3] = s_fd[s]; p[n * 3 + 1] = s_st[s] == S_READ ? POLL_IN : POLL_OUT; p[n * 3 + 2] = 0;
                who[n] = s; ++n;
            }
            ++s;
        }
        if (n == 0 && !waiting) return 0;
        if (n == 0) { umsleep(1); continue; }
        if (upoll(p, n, waiting ? 1 : 1000) < 0) { ufprintf(STDERR, "hload: poll failed\n"); return 1; }
        now = __time();
        i = 0;
        while (i < n) {
            s = who[i];
            ev = p[i * 3 + 2];
            if (s_st[s] == S_CONN) {
                if (ev & (POLL_OUT | POLL_HUP | POLL_ERR)) connecting(k, s, now);
                if (s_st[s] == S_CONN && now - s_t0[s] >= tmo) { endconn(s); ++t_fconn[k]; s_st[s] = S_NEED; }
            }
            else if (ev & (POLL_IN | POLL_HUP | POLL_ERR)) readsome(k, s, now, ev);
            if (s_st[s] == S_READ && now - s_t0[s] >= tmo) { endconn(s); ++t_fexc[k]; s_st[s] = S_NEED; }
            ++i;
        }
    }
    return 0;
}

// --- the report ---

// A/B with DEC decimals (A >= 0, B > 0, B * 10 within an int)
static void pfix(int a, int b, int dec) {
    int q, r;
    q = a / b;
    r = a % b;
    uprintf("%d", q);
    if (dec > 0) uprintf(".");
    while (dec > 0) { r = r * 10; uprintf("%d", r / b); r = r % b; --dec; }
}

static void sortint(int *a, int n) {
    int start, end, root, child, t;
    // a heap sort: no recursion, n log n
    start = n / 2;
    while (start > 0) {
        --start;
        root = start;
        while ((child = 2 * root + 1) < n) {
            if (child + 1 < n && a[child] < a[child + 1]) ++child;
            if (a[root] >= a[child]) break;
            t = a[root]; a[root] = a[child]; a[child] = t;
            root = child;
        }
    }
    end = n;
    while (end > 1) {
        --end;
        t = a[0]; a[0] = a[end]; a[end] = t;
        root = 0;
        while ((child = 2 * root + 1) < end) {
            if (child + 1 < end && a[child] < a[child + 1]) ++child;
            if (a[root] >= a[child]) break;
            t = a[root]; a[root] = a[child]; a[child] = t;
            root = child;
        }
    }
}

static int isqrt(int v) {
    int r, b;
    r = 0;
    b = 1 << 30;
    while (b > v) b = b >> 2;
    while (b) {
        if (v >= r + b) { v = v - r - b; r = (r >> 1) + b; }
        else r = r >> 1;
        b = b >> 2;
    }
    return r;
}

// one line of "Connection Times": min, mean, sd, median, max of A's N (sorted after)
static void timesline(char *name, int *a, int n) {
    int i, sumq, sumr, mean, d, vq, vr, sd10;
    sumq = 0; sumr = 0;
    i = 0;
    while (i < n) { sumq = sumq + a[i] / n; sumr = sumr + a[i] % n; if (sumr >= n) { sumq = sumq + sumr / n; sumr = sumr % n; } ++i; }
    mean = sumq + (2 * sumr >= n);
    vq = 0; vr = 0;
    i = 0;
    while (i < n) {
        d = a[i] - mean;
        if (d < 0) d = 0 - d;
        if (d > 46000) d = 46000;
        d = d * d;
        vq = vq + d / n; vr = vr + d % n;
        if (vr >= n) { vq = vq + vr / n; vr = vr % n; }
        ++i;
    }
    sd10 = vq < 21000000 ? isqrt(vq * 100) : isqrt(vq) * 10;
    sortint(a, n);
    uprintf("%-12s%6d %5d %5d.%d %6d %7d\n", name, a[0], mean, sd10 / 10, sd10 % 10, a[n / 2], a[n - 1]);
}

static int sum(int *v) { int i, t; i = 0; t = 0; while (i < nthr) { t = t + v[i]; ++i; } return t; }

// KB's and B's across the threads, as KB and bytes left over
static void sumkb(int *kb, int *b, int *okb, int *ob) {
    int i, x, y;
    x = 0; y = 0; i = 0;
    while (i < nthr) { x = x + kb[i]; y = y + b[i]; ++i; }
    *okb = x + (y >> 10);
    *ob = y & 1023;
}

static void bytesline(char *name, int kb, int b) {
    // under 2 GB as bytes; more as KB
    if (kb < 2000000) uprintf("%-24s%d bytes\n", name, kb * 1024 + b);
    else uprintf("%-24s%d KB\n", name, kb);
}

static void report(int ms) {
    int done, failed, kb, b, hkb, hb, n, i, pc, conns, kareq, fl;
    int pcts[9];
    done = ndone < nreq ? ndone : nreq;
    if (ms < 1) ms = 1;
    conns = sum(t_conns);
    kareq = sum(t_kareq);
    fl = sum(t_flen);
    failed = sum(t_fconn) + sum(t_fwrite) + sum(t_frecv) + sum(t_fexc) + fl;
    sumkb(t_kb, t_b, &kb, &b);
    sumkb(t_hkb, t_hb, &hkb, &hb);
    uprintf("\n");
    uprintf("%-24s%s\n", "Server Software:", srv[0] ? srv : "(none)");
    uprintf("%-24s%s\n", "Server Hostname:", host);
    uprintf("%-24s%d\n", "Server Port:", hport);
    uprintf("\n");
    uprintf("%-24s%s\n", "Document Path:", path);
    uprintf("%-24s%d bytes\n", "Document Length:", doclen < 0 ? 0 : doclen);
    uprintf("\n");
    uprintf("%-24s%d\n", "Concurrency Level:", conc);
    uprintf("%-24s%d\n", "Threads:", nthr);
    uprintf("%-24s", "Time taken for tests:"); pfix(ms, 1000, 3); uprintf(" seconds\n");
    uprintf("%-24s%d\n", "Complete requests:", done);
    uprintf("%-24s%d\n", "Failed requests:", failed);
    if (failed)
        uprintf("   (Connect: %d, Write: %d, Receive: %d, Length: %d, Exceptions: %d)\n",
                sum(t_fconn), sum(t_fwrite), sum(t_frecv), fl, sum(t_fexc));
    if (sum(t_non2xx)) uprintf("%-24s%d\n", "Non-2xx responses:", sum(t_non2xx));
    uprintf("%-24s%d\n", "Connections made:", conns);
    if (sum(t_nosock)) uprintf("%-24s%d (none free)\n", "Waits for a socket:", sum(t_nosock));
    if (keep) uprintf("%-24s%d\n", "Keep-Alive requests:", kareq);
    bytesline("Total transferred:", kb, b);
    bytesline("HTML transferred:", hkb, hb);
    if (done == 0) { uprintf("\nno request was answered\n"); return; }
    // done is at most MAXN, so done * 1000 fits; ms * conc does for 8000 s
    uprintf("%-24s", "Requests per second:"); pfix(done * 1000, ms, 2); uprintf(" [#/sec] (mean)\n");
    uprintf("%-24s", "Time per request:");
    if (ms < 8000000) pfix(ms * conc, done, 3); else uprintf("%d", ms / done * conc);
    uprintf(" [ms] (mean)\n");
    uprintf("%-24s", "Time per request:"); pfix(ms, done, 3); uprintf(" [ms] (mean, across all concurrent requests)\n");
    uprintf("%-24s", "Transfer rate:");
    if (kb < 2000000) pfix(kb * 1000 + b * 1000 / 1024, ms, 2); else pfix(kb, ms / 1000 + 1, 2);
    uprintf(" [Kbytes/sec] received\n");
    uprintf("\nConnection Times (ms)\n");
    uprintf("              min  mean[+/-sd] median   max\n");
    timesline("Connect:", r_conn, done);
    timesline("Processing:", r_proc, done);
    timesline("Waiting:", r_wait, done);
    timesline("Total:", r_tot, done);
    // r_tot is sorted now
    uprintf("\nPercentage of the requests served within a certain time (ms)\n");
    pcts[0] = 50; pcts[1] = 66; pcts[2] = 75; pcts[3] = 80; pcts[4] = 90; pcts[5] = 95; pcts[6] = 98; pcts[7] = 99; pcts[8] = 100;
    i = 0;
    while (i < 9) {
        pc = pcts[i];
        n = done * pc / 100;
        if (n >= done) n = done - 1;
        if (pc < 100) uprintf("  %d%%  %6d\n", pc, r_tot[n]);
        else uprintf(" %d%%  %6d (longest request)\n", pc, r_tot[done - 1]);
        ++i;
    }
}

// URL: [http://]HOST[:PORT][/PATH], into host, hport and path
static int parseurl(char *u) {
    char *p, *h;
    int n, k;
    if (ustarts(u, "http://")) u = u + 7;
    else if (ustarts(u, "https://")) { ufprintf(STDERR, "hload: no TLS in C4IX yet\n"); return 0; }
    n = 0;
    while (u[n] && u[n] != ':' && u[n] != '/') ++n;
    if (!n) return 0;
    h = (char *)malloc(n + 1);
    k = 0;
    while (k < n) { h[k] = u[k]; ++k; }
    h[n] = 0;
    host = h;
    p = u + n;
    hport = 80;
    if (*p == ':') { ++p; hport = uatoi(p); while (*p >= '0' && *p <= '9') ++p; }
    if (hport <= 0 || hport > 65535) return 0;
    path = *p == '/' ? p : "/";
    return 1;
}

static char *cat(char *p, char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
// cat for the request's head: each \n as HTTP's CR LF. c4lc's own escapes
// (without -conforming) make '\r' a 10, as c4cc's did, so a CR is written as 13
static char *hcat(char *p, char *s) {
    while (*s) { if (*s == 10) *p++ = CR; *p++ = *s++; }
    *p = 0;
    return p;
}

int main(int argc, char **argv) {
    int k, t0, ms, ids[MAXT];
    char *url, *p, *a;
    nreq = 1; conc = 1; nthr = 1; keep = 0; headonly = 0; tmo = 30; quiet = 0; blocking = 0;
    url = 0;
    k = 1;
    while (k < argc) {
        a = argv[k];
        if (!ustrcmp(a, "-k")) keep = 1;
        else if (!ustrcmp(a, "-i")) headonly = 1;
        else if (!ustrcmp(a, "-q")) quiet = 1;
        else if (!ustrcmp(a, "-B")) blocking = 1;
        else if ((!ustrcmp(a, "-n") || !ustrcmp(a, "-c") || !ustrcmp(a, "-t") || !ustrcmp(a, "-s")) && k + 1 < argc) {
            ++k;
            if (a[1] == 'n') nreq = uatoi(argv[k]);
            else if (a[1] == 'c') conc = uatoi(argv[k]);
            else if (a[1] == 't') nthr = uatoi(argv[k]);
            else tmo = uatoi(argv[k]);
        }
        else if (a[0] == '-' || url) usage();
        else url = a;
        ++k;
    }
    if (!url || !parseurl(url)) usage();
    if (nreq < 1 || nreq > MAXN) { ufprintf(STDERR, "hload: -n is 1 to %d\n", MAXN); return 2; }
    if (conc < 1 || conc > MAXC) { ufprintf(STDERR, "hload: -c is 1 to %d\n", MAXC); return 2; }
    if (conc > nreq) conc = nreq;
    if (nthr < 1 || nthr > MAXT) { ufprintf(STDERR, "hload: -t is 1 to %d\n", MAXT); return 2; }
    if (nthr > conc) nthr = conc;
    if ((conc + nthr - 1) / nthr > PERT) { ufprintf(STDERR, "hload: %d connections a thread at most: -t %d or more\n", PERT, (conc + PERT - 1) / PERT); return 2; }
    if (tmo < 1) tmo = 1;
    tmo = tmo * 1000;
    if (!(hip = uresolve(host))) { ufprintf(STDERR, "hload: %s: unknown host\n", host); return 1; }
    p = cat(req, headonly ? "HEAD " : "GET ");
    if (ustrlen(path) > 400) { ufprintf(STDERR, "hload: the path is too long\n"); return 2; }
    p = cat(p, path);
    p = hcat(p, " HTTP/1.0\nHost: ");
    p = cat(p, host);
    p = hcat(p, "\nUser-Agent: hload\nAccept: */*\n");
    if (keep) p = hcat(p, "Connection: keep-alive\n");
    p = hcat(p, "\n");
    reqlen = p - req;
    r_conn = (int *)malloc(nreq * sizeof(int));
    r_wait = (int *)malloc(nreq * sizeof(int));
    r_proc = (int *)malloc(nreq * sizeof(int));
    r_tot = (int *)malloc(nreq * sizeof(int));
    if (!r_conn || !r_wait || !r_proc || !r_tot) { ufprintf(STDERR, "hload: no memory for %d requests' times\n", nreq); return 1; }
    issued = 0; ndone = 0; doclen = 0 - 1; srvset = 0; srv[0] = 0;
    k = 0;
    while (k < nthr) {
        t_conns[k] = 0; t_kareq[k] = 0; t_fconn[k] = 0; t_fwrite[k] = 0; t_frecv[k] = 0; t_fexc[k] = 0;
        t_flen[k] = 0; t_non2xx[k] = 0; t_kb[k] = 0; t_b[k] = 0; t_hkb[k] = 0; t_hb[k] = 0; t_nosock[k] = 0;
        ++k;
    }
    if (!quiet) ufprintf(STDERR, "Benchmarking %s (be patient)\n", host);
    t0 = __time();
    k = 1;
    while (k < nthr) {
        if ((ids[k] = uthread_create((long)worker, k, 0)) < 0) { ufprintf(STDERR, "hload: cannot start thread %d\n", k); return 1; }
        ++k;
    }
    worker(0);
    k = 1;
    while (k < nthr) { uthread_join(ids[k], 0); ++k; }
    ms = __time() - t0;
    if (!quiet) ufprintf(STDERR, "Finished %d requests\n", ndone < nreq ? ndone : nreq);
    report(ms);
    return 0;
}
