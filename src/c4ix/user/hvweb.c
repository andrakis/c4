// C4IX userland: hvweb -- the hypervisor on the web (plan-hvweb W1,
// docs/c4pc-hvweb.md): an HTTP server in the control machine (VM 0) for a
// browser on the LAN, behind a password.
//
//   hvweb on [-p PORT]        serve now and at every boot (its line in /etc/rc);
//                             a password made the first time
//   hvweb off                 stop it, and not at boot
//   hvweb [status]            on or off, running or not, the port, the password
//   hvweb password [-]        a new password (8 characters made, or -: a line
//                             of 8 to 64 read from standard input, never in
//                             argv where ps shows it): every session ends
//   hvweb allow [-|ADDR[/N]...]  who may connect: anyone (-), or only these
//   hvweb -d                  serve in the background (the boot script's line)
//   hvweb -f                  serve, in the foreground
//   hvweb screen ID [-k [-n]] machine ID's screen as SCREEN packs it for the view
//                             (0: VM 0's own), unpacked and checked against
//                             THUMB; -k: what changed since the last ask; -n:
//                             into a buffer not touched first (its pages not
//                             there yet: hv.c's probe, test-c4pc-screen)
//
// Two halves (plan-hvweb section 4.4). hvweb -f starts as root: it takes
// the port, makes a socketpair, adds `vm forward tcp PORT 0:PORT` (the PC's
// router in NAT; refused, and not needed, when VM 0 is bridged), and starts
// the web half, `hvweb -W LISTEN PAIR`. The web half is nobody (65534) before
// it reads a byte from the network: it parses HTTP, keeps the sessions,
// limits logins and serves the pages. It asks the root half, over the pair,
// for what nobody may do: a password checked against /etc/hvweb.conf's hash
// (root's alone), and a line in /var/log/hvweb.log. The root half never
// parses HTTP. When either ends, the other sees the pair closed and ends.
// The root half checks every vm verb and its arguments again, but it takes
// the web half's word that a session asked: whoever runs code as the web
// half (a hole in its HTTP) can drive VM 0's keys and the vm verbs the page
// may, so the web half is root-equivalent and nobody only limits the files
// and the window it can reach (docs/c4pc-hvweb.md, "What the split buys").
//
// The password: 8 characters from 32 that cannot be misread (40 bits),
// kept as a SHA-512 crypt hash in /etc/hvweb.conf (0600) and in plain text
// in /etc/hvweb/password (0600), which `hvweb status` shows. Never on the
// console or in c4pc's log.
//
// A login (POST /login, password=...) that works sets a session cookie,
// hv=<128 random bits>, HttpOnly, SameSite=Strict (and Secure when the
// conf's proxy says the browser came over https). Every request needs a
// live session: without one, a 302 to /login, or a 401 for /api/. Sessions
// are kept in the web half's memory, 16 at most, 12 h from the last
// request and 7 days at most; POST /logout ends one, a new password or a
// restart ends them all. An address gets 5 failed logins, then waits 1 s,
// 2 s, 4 s ... up to 15 min (a 429 and Retry-After); a login that works
// clears it. One password check at a time, 4 a second at most. A request's
// head must be whole within 10 s of its connect, an address may have 4 heads
// coming at once, and 3 of the 16 connections are kept from heads still
// coming (the oldest is closed for a new one), so slow clients cannot hold
// them all. A POST whose
// Origin is not its Host (or the conf's origin) is refused (403), as is an
// address not in the conf's allow lines.
//
// /etc/hvweb.conf, a line each:
//   port N               8080 if none
//   password HASH        $6$... (hvweb password writes it)
//   allow A.B.C.D[/N]    who may connect (any address when there is none)
//   proxy A.B.C.D        nginx in front: its X-Forwarded-For and -Proto believed
//   proxy-only           with proxy: only the proxy may connect, and allow is
//                        for the browsers' forwarded addresses alone
//   origin URL           the browser's origin behind the proxy (https://hv.example)
//
// The page: /usr/share/hvweb's files when it has them, else the small
// pages here (W1; the machines and the view come in W3 and W5).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <signal.h>
#include "../include/logclean.h"   // /api/log: a console's bytes as text to read, as Machines' Log shows it
#include <grp.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <time.h>
#include <crypt.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/random.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#ifdef HVWEB_HOST
// test-hvweb-host: built with gcc on Linux, its files under $HVWEB_ROOT, as
// the user running it: the window is never there, and the drop to nobody
// only said (src/c4pc/tests/test-hvweb.py drives it there before QEMU)
static long __c4ix_sys(int num, long a, long b, long c) { return -1; }
#else
long __c4ix_sys(int num, long a, long b, long c);
#endif

#ifdef HVWEB_HOST
#define HOSTED 1
#else
#define HOSTED 0
#endif

enum {
    PORT = 8080, NCONN = 16, RQMAX = 8192, BODYMAX = 2048, NSESS = 16, NRATE = 64, NALLOW = 16,
    IDLE_MS = 10000, SESS_IDLE = 12 * 3600, SESS_MAX = 7 * 24 * 3600, FAILS_FREE = 5, DELAY_MAX = 900,
    CHECK_GAP_MS = 250, FILEMAX = 1048576, PWLEN = 8, NOBODY = 65534, K_IOPERM = 244,
    ST_FREE = 0, ST_READ = 1, ST_CHECK = 2, ST_WRITE = 3, ST_WS = 4, ST_MLIST = 5, ST_JOB = 6,
    WS_IN = 4096, WS_MSG = 1024, WS_GAP_MS = 50,
    HEAD_MS = 10000, RESERVE = 3, PER_IP = 4, WS_OUTMAX = 524288, PWMIN = 8
};
static int head_ms = HEAD_MS;     // HVWEB_HEAD_MS in the Linux build (test-hvweb.py's slow heads)

static char *me = "hvweb";
static char *CONF = "/etc/hvweb.conf";
static char *PWDIR = "/etc/hvweb";
static char *PWFILE = "/etc/hvweb/password";
static char *RC = "/etc/rc";
static char *PIDF = "/etc/hvweb/hvweb.pid";   // "PID PORT": root's folder (0700), not /tmp
static char *BIN = "/bin/hvweb";
static char *LOGF = "/var/log/hvweb.log";
static char *LOGD = "/var/log";
static char *SHARE = "/usr/share/hvweb";
#ifdef HVWEB_HOST
static char hp[9][300];
static char *under(int k, char *path) {
    char *r;
    r = getenv("HVWEB_ROOT");
    snprintf(hp[k], sizeof hp[k], "%s%s", r ? r : "/tmp/hvweb-host", path);
    return hp[k];
}
static void host_paths() {
    CONF = under(0, CONF); PWDIR = under(1, PWDIR); PWFILE = under(2, PWFILE); RC = under(3, RC);
    PIDF = under(4, PIDF); LOGF = under(5, LOGF); LOGD = under(6, LOGD); SHARE = under(7, SHARE);
    if (getenv("HVWEB_BIN")) BIN = getenv("HVWEB_BIN");
    if (getenv("HVWEB_HEAD_MS")) head_ms = atoi(getenv("HVWEB_HEAD_MS"));
}
#endif
// 32 characters, none to misread: no 0 or O, no 1 or I (and no lower case l)
static char *ALPHA = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";

// ---- small things -----------------------------------------------------------

static long long now_ms() {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
static long long now_s() { return now_ms() / 1000; }

static int starts(char *s, char *p) { return strncmp(s, p, strlen(p)) == 0; }

// a whole file into a buffer of MAX (its end 0): its length, or -1
static int slurp(char *path, char *buf, int max) {
    int fd, n, k;
    if ((fd = open(path, O_RDONLY)) < 0) return -1;
    n = 0;
    while (n < max - 1 && (k = read(fd, buf + n, max - 1 - n)) > 0) n = n + k;
    close(fd);
    buf[n] = 0;
    return n;
}
// PATH's folders made where missing (a system booted with --no-store may
// have no /etc or /var yet)
static void mkparents(char *path) {
    char b[300];
    int k;
    snprintf(b, sizeof b, "%s", path);
    for (k = 1; b[k]; ++k) {
        if (b[k] != '/') continue;
        b[k] = 0;
        mkdir(b, 0755);
        b[k] = '/';
    }
}
// LEN bytes of BUF as PATH, mode MODE (written whole, then renamed over)
static int spew(char *path, char *buf, int len, int mode) {
    char tmp[300];
    int fd;
    mkparents(path);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    unlink(tmp);
    // made here, now: a link or a file put there meanwhile is refused, not followed
    if ((fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, mode)) < 0) return -1;
    if (write(fd, buf, len) != len) { close(fd); unlink(tmp); return -1; }
    close(fd);
    chmod(tmp, mode);
    if (rename(tmp, path) < 0) { unlink(tmp); return -1; }
    return 0;
}
static int is_file(char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

// a program run and waited for: its exit status, or -1
static int run(char *path, char **av) {
    int pid, st;
    pid = vfork();
    if (pid < 0) return -1;
    if (pid == 0) { execve(path, av, environ); _exit(127); }
    if (waitpid(pid, &st, 0) < 0) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}
// a program started and not waited for: its task id, or -1
static int start_bg(char *path, char **av) {
    int pid;
    pid = vfork();
    if (pid < 0) return -1;
    if (pid == 0) { execve(path, av, environ); _exit(127); }
    return pid;
}

static void hexof(unsigned char *b, int n, char *out) {
    int k;
    for (k = 0; k < n; ++k) { out[2 * k] = "0123456789abcdef"[b[k] >> 4]; out[2 * k + 1] = "0123456789abcdef"[b[k] & 15]; }
    out[2 * n] = 0;
}
static int hexval(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// ---- the conf -----------------------------------------------------------------

static int c_port;
static char c_hash[160];
static unsigned c_allow[NALLOW], c_mask[NALLOW];
static int c_nallow;
static unsigned c_proxy;
static int c_proxyonly;           // proxy-only: nobody but the proxy connects
static char c_origin[128];
static char c_text[4096];

// "A.B.C.D" at P: the address in host order in *IP, past it, or 0
static char *ip_scan(char *p, unsigned *ip) {
    unsigned v, d;
    int k;
    v = 0;
    for (k = 0; k < 4; ++k) {
        if (*p < '0' || *p > '9') return 0;
        d = 0;
        while (*p >= '0' && *p <= '9') { d = d * 10 + (*p - '0'); ++p; if (d > 255) return 0; }
        v = (v << 8) | d;
        if (k < 3) { if (*p != '.') return 0; ++p; }
    }
    *ip = v;
    return p;
}
static void ip_str(unsigned ip, char *out) {
    snprintf(out, 16, "%d.%d.%d.%d", (int)(ip >> 24) & 255, (int)(ip >> 16) & 255, (int)(ip >> 8) & 255, (int)ip & 255);
}
// "A.B.C.D[/N]" whole: 0, the address and mask set; -1 if it is not one
static int net_scan(char *p, unsigned *ip, unsigned *mask) {
    int n;
    if (!(p = ip_scan(p, ip))) return -1;
    n = 32;
    if (*p == '/') { ++p; n = atoi(p); while (*p >= '0' && *p <= '9') ++p; if (n < 0 || n > 32) return -1; }
    if (*p && *p != ' ' && *p != '\n') return -1;
    *mask = n == 0 ? 0 : (unsigned)0xffffffff << (32 - n);
    *ip = *ip & *mask;
    return 0;
}

// the conf read again (0: none there, its defaults)
static void conf_read() {
    char *p, *q, *v;
    int len;
    c_port = PORT; c_hash[0] = 0; c_nallow = 0; c_proxy = 0; c_proxyonly = 0; c_origin[0] = 0;
    if ((len = slurp(CONF, c_text, sizeof c_text)) < 0) { c_text[0] = 0; return; }
    p = c_text;
    while (*p) {
        q = p;
        while (*q && *q != '\n') ++q;
        v = p;
        while (v < q && *v != ' ') ++v;
        while (v < q && *v == ' ') ++v;
        if (starts(p, "port ")) c_port = atoi(v);
        else if (starts(p, "password ") && q - v < (int)sizeof c_hash) { memcpy(c_hash, v, q - v); c_hash[q - v] = 0; }
        else if (starts(p, "allow ") && c_nallow < NALLOW) { if (net_scan(v, &c_allow[c_nallow], &c_mask[c_nallow]) == 0) ++c_nallow; }
        else if (starts(p, "proxy ")) { if (!ip_scan(v, &c_proxy)) c_proxy = 0; }
        else if (q - p == 10 && starts(p, "proxy-only")) c_proxyonly = 1;
        else if (starts(p, "origin ") && q - v < (int)sizeof c_origin) { memcpy(c_origin, v, q - v); c_origin[q - v] = 0; }
        p = *q ? q + 1 : q;
    }
    if (c_port <= 0 || c_port > 65535) c_port = PORT;
}
// the conf written again: its lines whose key is KEY taken out, then LINES
// (each ending in a newline) added; 0 or -1
static int conf_set(char *key, char *lines) {
    char out[4600], *p, *q, *o;
    int n;
    n = slurp(CONF, c_text, sizeof c_text);
    if (n < 0) {
        strcpy(c_text, "# /etc/hvweb.conf: the web interface's settings (hvweb, docs/c4pc-hvweb.md).\n"
                       "# hvweb password and hvweb allow write their lines; port, proxy and origin are yours.\n");
    }
    o = out;
    p = c_text;
    n = strlen(key);
    while (*p) {
        q = p;
        while (*q && *q != '\n') ++q;
        if (!(strncmp(p, key, n) == 0 && (p[n] == ' ' || p + n == q))) {
            memcpy(o, p, q - p); o = o + (q - p); *o++ = '\n';
        }
        p = *q ? q + 1 : q;
    }
    n = strlen(lines);
    if (o - out + n >= (int)sizeof out) return -1;
    memcpy(o, lines, n); o = o + n;
    *o = 0;
    if (spew(CONF, out, o - out, 0600) < 0) { fprintf(stderr, "%s: cannot write %s\n", me, CONF); return -1; }
    return 0;
}

// ---- the password ---------------------------------------------------------------

static int make_password(char *out) {
    unsigned char r[PWLEN];
    int k;
    if (getrandom(r, PWLEN, 0) != PWLEN) return -1;
    for (k = 0; k < PWLEN; ++k) out[k] = ALPHA[r[k] & 31];
    out[PWLEN] = 0;
    return 0;
}
// WORD hashed and kept: the conf's hash, the plain file; 0 or -1
static int set_password(char *word) {
    static char *SALT = "./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    unsigned char r[16];
    char salt[48], line[200], *h;
    int k;
    if (getrandom(r, 16, 0) != 16) { fprintf(stderr, "%s: no random numbers\n", me); return -1; }
    strcpy(salt, "$6$rounds=5000$");
    for (k = 0; k < 16; ++k) salt[15 + k] = SALT[r[k] & 63];
    salt[31] = '$'; salt[32] = 0;
    if (!(h = crypt(word, salt)) || h[0] != '$') { fprintf(stderr, "%s: crypt failed\n", me); return -1; }
    snprintf(line, sizeof line, "password %s\n", h);
    if (conf_set("password", line) < 0) return -1;
    mkparents(PWFILE);
    chmod(PWDIR, 0700);
    snprintf(line, sizeof line, "%s\n", word);
    if (spew(PWFILE, line, strlen(line), 0600) < 0) { fprintf(stderr, "%s: cannot write %s\n", me, PWFILE); return -1; }
    return 0;
}
static int plain_password(char *out, int max) {
    int n;
    if ((n = slurp(PWFILE, out, max)) <= 0) { out[0] = 0; return -1; }
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r')) out[--n] = 0;
    return 0;
}

// ---- the hypervisor's window (the root's alone) -------------------------------------------

#ifndef HVWEB_HOST
enum { R_A0 = 0x564, R_A1 = 0x568, R_A2 = 0x56c, R_A3 = 0x570, R_CMD = 0x574, R_RES = 0x578,
       C_STATE = 9, C_INFO = 10, C_THUMB = 16, C_LOG = 17, C_HOST = 21, C_INPUT = 33, C_SCREEN = 38 };
// a command in one store: a record of it, its address to CMD -- nothing
// comes between, as between the registers' five stores a task preempted
// may find another's call (c4ix/include/hvcall.h, whose copy this is:
// hvweb is built on libc's headers); by the registers where the
// hypervisor takes no records (an older one: the answer word unwritten)
static int hv_records;                  // 0 not known yet, 1 records, 2 the registers
static int hv(int c, long a0, long a1, long a2, long a3) {
    long rec[6];
    if (hv_records != 2) {
        rec[0] = c; rec[1] = a0; rec[2] = a1; rec[3] = a2; rec[4] = a3; rec[5] = -1234567890;
        *(long *)R_CMD = ((long)rec >> 2) | (1 << 31);
        if (hv_records == 1 || rec[5] != -1234567890) { hv_records = 1; return rec[5]; }
        hv_records = 2;
    }
    *(long *)R_A0 = a0; *(long *)R_A1 = a1; *(long *)R_A2 = a2; *(long *)R_A3 = a3;
    *(long *)R_CMD = c;
    return *(long *)R_RES;
}
static unsigned g16(unsigned char *p) { return p[0] | p[1] << 8; }
static unsigned g32(unsigned char *p) { return g16(p) | g16(p + 2) << 16; }

// a SCREEN message applied to SCR (W x H): the tiles in it, the kinds
// counted, the rows and columns they were at; -1 if it is not well formed
static int unpack(unsigned char *m, int len, int *scr, int w, int h, int *kinds, int *box) {
    int pos, n, t, x, y, tw, th, kind, i, j, k, np, nc, ix, l, bits, rowb, b;
    int pal[16];
    pos = 16;
    n = g16(m + 12);
    for (t = 0; t < n; t++) {
        if (pos + 7 > len) return -1;
        x = g16(m + pos); y = g16(m + pos + 2); tw = m[pos + 4]; th = m[pos + 5]; kind = m[pos + 6];
        pos = pos + 7;
        if (tw < 1 || th < 1 || tw > 16 || th > 16 || x + tw > w || y + th > h || kind > 3) return -1;
        if (x < box[0]) box[0] = x;
        if (y < box[1]) box[1] = y;
        if (x + tw > box[2]) box[2] = x + tw;
        if (y + th > box[3]) box[3] = y + th;
        kinds[kind]++;
        np = tw * th;
        if (kind == 0) {
            for (j = 0; j < th; j++) for (i = 0; i < tw; i++) scr[(y + j) * w + x + i] = m[pos] << 16 | m[pos + 1] << 8 | m[pos + 2];
            pos = pos + 3;
        } else if (kind == 3) {
            for (k = 0; k < np; k++) { scr[(y + k / tw) * w + x + k % tw] = m[pos] << 16 | m[pos + 1] << 8 | m[pos + 2]; pos = pos + 3; }
        } else {
            nc = m[pos++];
            if (nc < 2 || nc > 16) return -1;
            for (k = 0; k < nc; k++) { pal[k] = m[pos] << 16 | m[pos + 1] << 8 | m[pos + 2]; pos = pos + 3; }
            if (kind == 2) {
                k = 0;
                while (k < np) {
                    ix = m[pos] & 15; l = (m[pos] >> 4) + 1;
                    ++pos;
                    if (ix >= nc || k + l > np) return -1;
                    while (l > 0) { scr[(y + k / tw) * w + x + k % tw] = pal[ix]; ++k; --l; }
                }
            } else {
                bits = nc <= 2 ? 1 : nc <= 4 ? 2 : 4;
                rowb = (tw * bits + 7) / 8;
                for (j = 0; j < th; j++) {
                    for (i = 0; i < tw; i++) {
                        b = i * bits;
                        ix = (m[pos + (b >> 3)] >> (8 - bits - (b & 7))) & ((1 << bits) - 1);
                        if (ix >= nc) return -1;
                        scr[(y + j) * w + x + i] = pal[ix];
                    }
                    pos = pos + rowb;
                }
            }
        }
        if (pos > len) return -1;
    }
    return pos == len ? n : -1;
}

// hvweb screen ID [-k]: what SCREEN gives of machine ID (0 VM 0's own
// display), unpacked here: its tiles, kinds and bytes, the screen they make
// against THUMB's 160 x 120 of it, and a second ask at once (nothing new).
// -k: what changed since the last ask, where (plan-hvweb W2, test-c4pc-screen)
static int screen_cmd(int id, int keep, int touch) {
    unsigned char *m;
    int *scr;
    long *th;
    int n, w, h, asks, tiles, bytes, kinds[4], box[4], k, x, y, good, flags, first;
    long long t0;
    m = malloc(1 << 20);
    th = malloc(160 * 120 * sizeof(long));
    if (!m || !th) { fprintf(stderr, "%s: no memory\n", me); return 1; }
    // their pages there before SCREEN writes into them (else C4IX maps them and the
    // ask runs twice: hv.c then sends the screen anew)
    if (touch) { memset(m, 0, 1 << 20); memset(th, 0, 160 * 120 * sizeof(long)); }
    __c4ix_sys(K_IOPERM, 2, 0, 0);
    scr = 0; w = h = 0; asks = tiles = bytes = flags = 0;
    for (k = 0; k < 4; k++) kinds[k] = 0;
    box[0] = box[1] = 1 << 20; box[2] = box[3] = 0;
    t0 = now_ms();
    first = 1;
    while (1) {
        n = hv(C_SCREEN, id, 3 | (first && !keep ? 0x100 : 0), (long)m, 1 << 20);
        first = 0;
        if (n < 16 || g32(m) != 0x31535648) { fprintf(stderr, "%s: screen %d: no screen (%d)\n", me, id, n); return 1; }
        if (!scr) {
            w = g16(m + 4); h = g16(m + 6);
            if (!(scr = calloc(w * h, sizeof(int)))) { fprintf(stderr, "%s: no memory\n", me); return 1; }
        }
        k = unpack(m, n, scr, w, h, kinds, box);
        if (k < 0) { fprintf(stderr, "%s: screen %d: a message not well formed (ask %d)\n", me, id, asks + 1); return 1; }
        tiles = tiles + k; bytes = bytes + n; flags = flags | m[14]; ++asks;
        if (!(m[14] & 1) || asks >= 1000) break;
    }
    if (keep) {
        if (tiles) printf("%s: screen %d since: %d tiles, x %d-%d, y %d-%d, %d bytes", me, id, tiles, box[0], box[2], box[1], box[3], bytes);
        else printf("%s: screen %d since: 0 tiles, %d bytes", me, id, bytes);
        printf(" (%dx%d%s, frame %u%s)\n", w, h, flags & 2 ? " text" : "", g32(m + 8), flags & 4 ? ", anew" : "");
        return 0;
    }
    printf("%s: screen %d: %dx%d%s, frame %u: %d tiles (solid %d, palette %d, runs %d, raw %d), %d bytes in %d asks, %d ms%s\n",
           me, id, w, h, flags & 2 ? " (text)" : "", g32(m + 8), tiles, kinds[0], kinds[1], kinds[2], kinds[3], bytes, asks,
           (int)(now_ms() - t0), flags & 4 ? ", anew" : "");
    if (hv(C_THUMB, id, (long)th, 160, 120) < 0) printf("%s: screen %d: no thumbnail\n", me, id);
    else {
        good = 0;
        for (y = 0; y < 120; y++)
            for (x = 0; x < 160; x++)
                if ((th[y * 160 + x] & 0xffffff) == (scr[(y * h / 120) * w + x * w / 160] & 0xffffff)) ++good;
        printf("%s: screen %d: the thumbnail and the tiles agree at %d of 19200 pixels\n", me, id, good);
    }
    n = hv(C_SCREEN, id, 3, (long)m, 1 << 20);
    printf("%s: screen %d again: %d tiles, %d bytes\n", me, id, n >= 16 ? (int)g16(m + 12) : -1, n);
    return 0;
}
#else
static int screen_cmd(int id, int keep, int touch) { fprintf(stderr, "%s: no hypervisor here\n", me); return 1; }
enum { C_STATE = 9, C_INFO = 10, C_LOG = 17, C_HOST = 21, C_INPUT = 33, C_SCREEN = 38 };
static int hv(int c, long a0, long a1, long a2, long a3) { return -1; }
static unsigned g16(unsigned char *p) { return p[0] | p[1] << 8; }
#endif

// ---- the root half -----------------------------------------------------------------

static void logline(char *text) {
    char b[400];
    int fd, n;
    time_t t;
    struct tm *tm;
    t = time(0);
    tm = gmtime(&t);
    n = snprintf(b, sizeof b, "%04d-%02d-%02d %02d:%02d:%02d %s\n", tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday,
                 tm->tm_hour, tm->tm_min, tm->tm_sec, text);
    mkparents(LOGF);
    if ((fd = open(LOGF, O_WRONLY | O_CREAT | O_APPEND, 0640)) < 0) return;
    write(fd, b, n);
    close(fd);
}

// the machines, for the page (M): [{"id":0,"name":"control","state":"running"},...]
static char *STATES[] = { "free", "made", "running", "halted", "paused" };
static char r_info[3072];
static void machines_json(char *out, int max) {
    int id, st, o, k;
    char name[40], *p;
    o = snprintf(out, max, "[{\"id\":0,\"name\":\"control\",\"state\":\"running\"}");
    for (id = 1; id < 8; id++) {
        st = hv(C_STATE, id, 0, 0, 0);
        if (st <= 0 || st > 4) continue;
        strcpy(name, "?");
        if (hv(C_INFO, id, (long)r_info, sizeof r_info, 0) >= 0) {
            r_info[sizeof r_info - 1] = 0;
            p = r_info;
            while (*p && strncmp(p, "name ", 5)) { while (*p && *p != '\n') ++p; if (*p) ++p; }
            if (*p) {
                p = p + 5; k = 0;
                // a name as vm checks it: letters, digits, - and _
                while (*p && *p != '\n' && k < 32) { if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' || *p == '_') name[k++] = *p; ++p; }
                name[k] = 0;
            }
        }
        if (o < max - 100) o = o + snprintf(out + o, max - o, ",{\"id\":%d,\"name\":\"%s\",\"state\":\"%s\"}", id, name, STATES[st]);
    }
    snprintf(out + o, max - o, "]");
}

// ---- the admin pages' work (plan-hvweb W5), the root half's ----
// vm's verbs the page may run, and what each argument may be: a machine's
// name, a number, a word of vm's own, a network, a forward, a file under /vm,
// or (keys and send) a line of text. Anything else is refused, whatever the
// web half says: the root half checks it all again.
static int is_name(char *a) {
    int k;
    for (k = 0; a[k]; k++) if (!((a[k] >= 'a' && a[k] <= 'z') || (a[k] >= 'A' && a[k] <= 'Z') || (a[k] >= '0' && a[k] <= '9') || a[k] == '-' || a[k] == '_')) return 0;
    return k > 0 && k < 32;
}
static int is_num(char *a) {
    int k;
    for (k = 0; a[k]; k++) if (a[k] < '0' || a[k] > '9') return 0;
    return k > 0 && k < 10;
}
// what vm net and network take: nat, lan, A.B.C.D/N[,GW[,DNS]], ID:PORT, ...
// (a '/' only as a network's /N: never ..)
static int is_word(char *a) {
    int k;
    for (k = 0; a[k]; k++) if (!((a[k] >= 'a' && a[k] <= 'z') || (a[k] >= 'A' && a[k] <= 'Z') || (a[k] >= '0' && a[k] <= '9') || a[k] == '-' || a[k] == '_' || a[k] == '.' || a[k] == '/' || a[k] == ',' || a[k] == '=' || a[k] == ':')) return 0;
    return k > 0 && k < 64 && a[0] != '-' && a[0] != '/' && !strstr(a, "..");
}
// what vm create takes after NAME MB [DISK_MB]: a system's name (c4ix-text),
// key=value (cpus=2, net=lab), autostart, or an ISO under /vm. No other path:
// a relative one (etc/hvweb/password) would be any file root can read, as a
// guest's CD. A word with a '.' must be key=value (a file's name has one)
static int is_create_word(char *a) {
    if (!is_word(a) || (strchr(a, '/') && !starts(a, "net="))) return 0;
    return !strchr(a, '.') || (strchr(a, '=') && strchr(a, '=') < strchr(a, '.'));
}
static int is_vmfile(char *a) {
    return starts(a, "/vm/") && !strstr(a, "..") && strlen(a) < 120 && is_word(a + 1);
}
static int is_text(char *a) {
    int k;
    for (k = 0; a[k]; k++) if ((unsigned char)a[k] < 32 || (unsigned char)a[k] > 126) return 0;
    return k > 0 && k <= 200;
}
static int vm_ok(int n, char **a) {
    int k;
    char *v;
    if (n < 1) return 0;
    v = a[0];
    if (!strcmp(v, "list")) return n == 1;
    if (!strcmp(v, "up") || !strcmp(v, "start") || !strcmp(v, "pause") || !strcmp(v, "resume") || !strcmp(v, "info"))
        return n == 2 && is_name(a[1]);
    if (!strcmp(v, "stop")) return (n == 2 || (n == 3 && !strcmp(a[2], "-f"))) && is_name(a[1]);
    if (!strcmp(v, "delete")) return n == 2 && is_name(a[1]);
    if (!strcmp(v, "rename")) return n == 3 && is_name(a[1]) && is_name(a[2]);
    if (!strcmp(v, "keys") || !strcmp(v, "send")) return n == 3 && is_name(a[1]) && is_text(a[2]);
    if (!strcmp(v, "create")) {
        // NAME MB, then DISK_MB (left out: vm create's default, 2048 MB sparse) and the words
        if (n < 3 || n > 10 || !is_name(a[1]) || !is_num(a[2])) return 0;
        for (k = 3; k < n; k++) if (!(k == 3 && is_num(a[k])) && !is_create_word(a[k]) && !is_vmfile(a[k])) return 0;
        return 1;
    }
    if (!strcmp(v, "net")) return n == 1 || (n == 3 && is_name(a[1]) && is_word(a[2]));
    if (!strcmp(v, "network")) {
        if (n == 1) return 1;
        if ((!strcmp(a[1], "add") || !strcmp(a[1], "set")) && n >= 3 && n <= 5 && is_name(a[2])) {
            for (k = 3; k < n; k++) if (!is_word(a[k])) return 0;
            return 1;
        }
        return n == 3 && !strcmp(a[1], "del") && is_name(a[2]);
    }
    if (!strcmp(v, "forward")) {
        if (n == 1) return 1;
        if (n == 4 && !strcmp(a[1], "-d")) return (!strcmp(a[2], "tcp") || !strcmp(a[2], "udp")) && is_num(a[3]);
        return n == 4 && (!strcmp(a[1], "tcp") || !strcmp(a[1], "udp")) && is_num(a[2]) && is_word(a[3]) && strchr(a[3], ':');
    }
    if (!strcmp(v, "mkdisk")) return (n == 3 || (n == 4 && !strcmp(a[3], "--sparse"))) && is_vmfile(a[1]) && is_num(a[2]);
    if (!strcmp(v, "mkswap")) return n == 3 && is_vmfile(a[1]) && is_num(a[2]);
    if (!strcmp(v, "cdrom")) return n == 3 && is_name(a[1]) && (is_vmfile(a[2]) || !strcmp(a[2], "pc") || !strcmp(a[2], "none"));
    if (!strcmp(v, "place")) return (n == 2 && (!strcmp(a[1], "auto") || !strcmp(a[1], "off"))) || (n == 3 && is_name(a[1]) && is_num(a[2]));
    return 0;
}

// the jobs: vm run for the page, its output kept (16 KB), answered when it ends
enum { NJOB = 4, JOBOUT = 16384, JOB_S = 300 };
struct job { int pid, fd, id, n, cut; long long t0; char *out; };
static struct job jobs[NJOB];
static void job_answer(int sp, int id, int status, char *text, int n) {
    char h[48];
    snprintf(h, sizeof h, "J %d %d %d\n", id, status, n);
    write(sp, h, strlen(h));
    if (n > 0) write(sp, text, n);
}
static void job_start(int sp, int id, int n, char **a) {
    char *av[14];
    int k, j, p[2], pid;
    for (j = 0; j < NJOB && jobs[j].pid; j++) {}
    if (j == NJOB) { job_answer(sp, id, 503, "vm: four jobs running already\n", 30); return; }
    // vm's own words: list is plain vm; delete is asked nothing (the page asked)
    av[0] = "vm";
    k = 1;
    if (strcmp(a[0], "list")) for (k = 0; k < n; k++) av[k + 1] = a[k];
    else k = 0;
    k = k + 1;
    if (!strcmp(a[0], "delete")) av[k++] = "-y";
    av[k] = 0;
    if (pipe(p) < 0) { job_answer(sp, id, 500, "no pipe\n", 8); return; }
    fcntl(p[0], F_SETFD, FD_CLOEXEC);
    pid = vfork();
    if (pid == 0) {
        dup2(p[1], 1); dup2(p[1], 2); close(p[1]);
        close(0); open("/dev/null", O_RDONLY);
        execve("/bin/vm", av, environ);
        _exit(127);
    }
    close(p[1]);
    if (pid < 0) { close(p[0]); job_answer(sp, id, 500, "no task\n", 8); return; }
    fcntl(p[0], F_SETFL, O_NONBLOCK);
    jobs[j].pid = pid; jobs[j].fd = p[0]; jobs[j].id = id; jobs[j].n = 0; jobs[j].t0 = now_ms();
    jobs[j].out = malloc(JOBOUT + 8); jobs[j].cut = 0;
}
// a job's output, or its end
static void job_read(int sp, int j) {
    char b[4096];
    int k, st;
    k = read(jobs[j].fd, b, sizeof b);
    if (k > 0) {
        // what fits kept, the rest dropped (and said, at its end)
        if (jobs[j].n + k > JOBOUT) { k = JOBOUT - jobs[j].n; jobs[j].cut = 1; }
        if (jobs[j].out && k > 0) { memcpy(jobs[j].out + jobs[j].n, b, k); jobs[j].n = jobs[j].n + k; }
        return;
    }
    if (k < 0 && (errno == EAGAIN || errno == EINTR)) return;
    close(jobs[j].fd);
    st = -1;
    if (waitpid(jobs[j].pid, &st, 0) == jobs[j].pid) st = WIFEXITED(st) ? WEXITSTATUS(st) : 128;
    if (jobs[j].out && jobs[j].cut) { memcpy(jobs[j].out + jobs[j].n, "(cut)\n", 6); jobs[j].n = jobs[j].n + 6; }
    job_answer(sp, jobs[j].id, st, jobs[j].out ? jobs[j].out : "", jobs[j].out ? jobs[j].n : 0);
    if (jobs[j].out) free(jobs[j].out);
    memset(&jobs[j], 0, sizeof jobs[j]);
}
// a job past its time: stopped (its end then answered as any)
static void job_watch() {
    int j;
    long long t;
    t = now_ms();
    for (j = 0; j < NJOB; j++) if (jobs[j].pid && t - jobs[j].t0 > JOB_S * 1000) { kill(jobs[j].pid, 9); jobs[j].t0 = t; }
}
// W ID NAME KEY VALUE: a key of /vm/NAME/vm.cfg, as Machines' Hardware and Options write them
static void cfg_write(int sp, int id, char *name, char *key, char *value) {
    char path[96], cfg[4096], out[4400], *p, *q, *o;
    int n, done, kl;
    // disk: an image under /vm (the page's New disk image makes one first, vm mkdisk)
    if (!is_name(name) || !(((!strcmp(key, "mb") || !strcmp(key, "cpus") || !strcmp(key, "swap")) && is_num(value)) ||
        ((!strcmp(key, "mmu") || !strcmp(key, "autostart")) && (!strcmp(value, "yes") || !strcmp(value, "no"))) ||
        (!strcmp(key, "disk") && is_vmfile(value)))) {
        job_answer(sp, id, 400, "not a setting\n", 14); return;
    }
    if (!strcmp(key, "mb") && (atoi(value) < 16 || atoi(value) > 1024)) { job_answer(sp, id, 400, "mb: 16 to 1024\n", 15); return; }
    if (!strcmp(key, "cpus") && (atoi(value) < 1 || atoi(value) > 8)) { job_answer(sp, id, 400, "cpus: 1 to 8\n", 13); return; }
    snprintf(path, sizeof path, "/vm/%s/vm.cfg", name);
    if ((n = slurp(path, cfg, sizeof cfg)) < 0) { job_answer(sp, id, 404, "no such machine\n", 16); return; }
    if (n >= (int)sizeof cfg - 1) { job_answer(sp, id, 400, "vm.cfg too long for the page: vm set it\n", 40); return; }
    kl = strlen(key); done = 0; o = out; p = cfg;
    while (*p) {
        q = p;
        while (*q && *q != '\n') ++q;
        if (!done && !strncmp(p, key, kl) && p[kl] == ' ') { o = o + sprintf(o, "%s %s\n", key, value); done = 1; }
        else { memcpy(o, p, q - p); o = o + (q - p); *o++ = '\n'; }
        p = *q ? q + 1 : q;
    }
    if (!done) o = o + sprintf(o, "%s %s\n", key, value);
    if (spew(path, out, o - out, 0644) < 0) { job_answer(sp, id, 500, "cannot write vm.cfg\n", 20); return; }
    snprintf(cfg, sizeof cfg, "%s: %s %s, from its next start\n", name, key, value);
    job_answer(sp, id, 0, cfg, strlen(cfg));
}
// R ID info N | host | log WHICH MAX: the window's text, as Machines reads it
static char *r_text;
static void read_window(int sp, int id, char *what, int a, int b) {
    int n;
    if (!r_text && !(r_text = malloc(32770))) { job_answer(sp, id, 500, "no memory\n", 10); return; }
    n = -1;
    if (!strcmp(what, "info") && a >= 0 && a < 8) n = hv(C_INFO, a, (long)r_text, 32768, 0);
    else if (!strcmp(what, "host")) n = hv(C_HOST, (long)r_text, 32768, 0, 0);
    else if (!strcmp(what, "log") && a >= 0 && a <= 9) n = hv(C_LOG, (long)r_text, b > 1 && b <= 32768 ? b + 1 : 8193, a, 0);
    if (n < 0) { job_answer(sp, id, 404, "nothing there\n", 14); return; }
    r_text[32768] = 0;
    if (!strcmp(what, "log")) logclean(r_text);
    job_answer(sp, id, 0, r_text, strlen(r_text));
}

// the root half's answer to one line from the web half
static char r_line[4096];
static int r_n;
static unsigned char *r_screen;
enum { RSCREEN = 262144, NVIEWERS = 3 };
static void root_line(int sp, char *l) {
    char id[24], pw[80], out[2400], *p, *h;
    int k, n, a, b, ok, slot, vid, kind;
    long long t0;
    if (l[0] == 'L' && l[1] == ' ') { logline(l + 2); return; }
    // S SLOT ID ANEW [TEXT]: viewer SLOT's message of machine ID's screen: "S SLOT N\n",
    // then its N bytes; TEXT 1: a text screen as its cells (SCREEN's text form, W8)
    if (l[0] == 'S' && l[1] == ' ') {
        slot = (int)strtol(l + 2, &p, 10); vid = (int)strtol(p, &p, 10); a = (int)strtol(p, &p, 10); b = (int)strtol(p, 0, 10);
        n = -1;
        if (slot >= 0 && slot < NVIEWERS && vid >= 0 && vid < 8) {
            if (!r_screen && (r_screen = malloc(RSCREEN))) memset(r_screen, 0, RSCREEN);   // its pages there (hv.c)
            if (r_screen) n = hv(C_SCREEN, vid, slot | (a ? 0x100 : 0) | (b == 1 ? 0x200 : 0), (long)r_screen, RSCREEN);
        }
        if (n < 16 || n > RSCREEN) n = -1;
        snprintf(out, sizeof out, "S %d %d\n", slot, n);
        write(sp, out, strlen(out));
        if (n > 0) write(sp, r_screen, n);
        return;
    }
    // I ID KIND A2 A3: INPUT, a key or the mouse in the view of machine ID
    if (l[0] == 'I' && l[1] == ' ') {
        vid = (int)strtol(l + 2, &p, 10); kind = (int)strtol(p, &p, 10);
        a = (int)strtoul(p, &p, 10); b = (int)strtoul(p, 0, 10);
        if (vid >= 0 && vid < 8 && kind >= 1 && kind <= 6) hv(C_INPUT, vid, kind, a, b);
        return;
    }
    // V ID N HEX...: vm's verb and its arguments, each as hex; refused unless vm_ok
    if (l[0] == 'V' && l[1] == ' ') {
        static char args[16][201];
        char *av[16];
        int j, i, c;
        a = (int)strtol(l + 2, &p, 10); n = (int)strtol(p, &p, 10);
        if (n < 1 || n > 16) { job_answer(sp, a, 400, "vm: no such verb for the page\n", 30); return; }
        for (j = 0; j < n; j++) {
            while (*p == ' ') ++p;
            i = 0;
            while (p[0] && p[1] && p[0] != ' ' && i < 200) {
                c = hexval(p[0]) * 16 + hexval(p[1]);
                if (hexval(p[0]) < 0 || hexval(p[1]) < 0) break;
                args[j][i++] = (char)c; p = p + 2;
            }
            args[j][i] = 0;
            av[j] = args[j];
        }
        if (!vm_ok(n, av)) { job_answer(sp, a, 400, "vm: not a verb the page may run, or not its arguments\n", 54); return; }
        job_start(sp, a, n, av);
        return;
    }
    // R ID WHAT A B: the window's text (INFO, HOST, LOG)
    if (l[0] == 'R' && l[1] == ' ') {
        char what[8];
        a = (int)strtol(l + 2, &p, 10);
        while (*p == ' ') ++p;
        k = 0; while (*p && *p != ' ' && k < 7) what[k++] = *p++;
        what[k] = 0;
        n = (int)strtol(p, &p, 10); b = (int)strtol(p, 0, 10);
        read_window(sp, a, what, n, b);
        return;
    }
    // W ID NAME KEY VALUE: a vm.cfg setting
    if (l[0] == 'W' && l[1] == ' ') {
        char nm[40], ky[16], vl[128];
        a = (int)strtol(l + 2, &p, 10);
        nm[0] = ky[0] = vl[0] = 0;
        sscanf(p, " %39s %15s %127s", nm, ky, vl);
        cfg_write(sp, a, nm, ky, vl);
        return;
    }
    // M: the machines
    if (l[0] == 'M') {
        out[0] = 'M'; out[1] = ' ';
        machines_json(out + 2, sizeof out - 4);
        strcat(out, "\n");
        write(sp, out, strlen(out));
        return;
    }
    if (l[0] != 'C' || l[1] != ' ') return;
    // C ID HEX: the password, as hex
    p = l + 2;
    k = 0;
    while (*p && *p != ' ' && k < 20) id[k++] = *p++;
    id[k] = 0;
    if (*p == ' ') ++p;
    n = 0;
    while (p[0] && p[1] && n < (int)sizeof pw - 1) {
        a = hexval(p[0]); b = hexval(p[1]);
        if (a < 0 || b < 0) break;
        pw[n++] = a * 16 + b;
        p = p + 2;
    }
    pw[n] = 0;
    conf_read();
    t0 = now_ms();
    ok = 0;
    if (c_hash[0] == '$' && n > 0 && (h = crypt(pw, c_hash)) && strcmp(h, c_hash) == 0) ok = 1;
    memset(pw, 0, sizeof pw);
    snprintf(out, sizeof out, "C %s %d %d\n", id, ok, (int)(now_ms() - t0));
    write(sp, out, strlen(out));
}

// the web half, as nobody: hvweb -W LISTEN PAIR
static int start_web(int lfd, int sp) {
    char a1[12], a2[12], *av[5];
    snprintf(a1, sizeof a1, "%d", lfd);
    snprintf(a2, sizeof a2, "%d", sp);
    av[0] = "hvweb"; av[1] = "-W"; av[2] = a1; av[3] = a2; av[4] = 0;
    return start_bg(BIN, av);
}

static int serve_root() {
    struct sockaddr_in sa;
    struct pollfd pf[1 + NJOB];
    char buf[512], pt[12], fwd[16], *av[7];
    int lfd, sv[2], one, web, k, i, st, np, jw[1 + NJOB];
    if (!HOSTED && geteuid() != 0) { fprintf(stderr, "%s: only root may serve (it takes the port, and checks the password)\n", me); return 1; }
    conf_read();
    // the first start with no password (c4si's boot line, hvweb -d): one made now
    if (!c_hash[0]) {
        char pw[16];
        if (make_password(pw) == 0 && set_password(pw) == 0) logline("a password made (hvweb status shows it)");
        memset(pw, 0, sizeof pw);
        conf_read();
    }
    if ((lfd = socket(AF_INET, SOCK_STREAM, 0)) < 0) { fprintf(stderr, "%s: no socket (no network in this kernel?)\n", me); return 1; }
    one = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(c_port);
    sa.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(lfd, (struct sockaddr *)&sa, sizeof sa) < 0) { fprintf(stderr, "%s: port %d is taken\n", me, c_port); return 1; }
    if (listen(lfd, 16) < 0) { fprintf(stderr, "%s: cannot listen on %d\n", me, c_port); return 1; }
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0) { fprintf(stderr, "%s: no socketpair\n", me); return 1; }
    // the root half's end is its own: the web half, holding it too, would
    // never see the pair closed
    fcntl(sv[0], F_SETFD, FD_CLOEXEC);
    // in NAT, the PC's port to VM 0's (refused when VM 0 is bridged, or there
    // is no hypervisor: then nothing is needed, or nothing can be done)
    snprintf(pt, sizeof pt, "%d", c_port);
    snprintf(fwd, sizeof fwd, "0:%d", c_port);
    av[0] = "vm"; av[1] = "forward"; av[2] = "tcp"; av[3] = pt; av[4] = fwd; av[5] = 0;
    if (is_file("/bin/vm")) run("/bin/vm", av);
    // (hvweb off, or a new port, takes it away again: stop(), from the pid file's port)
    if ((web = start_web(lfd, sv[1])) < 0) { fprintf(stderr, "%s: cannot start the web half\n", me); return 1; }
    close(lfd);
    close(sv[1]);
    // what of the conf the web half needs, which nobody may read itself:
    // A IP MASK (allow), P IP (proxy), Q (proxy-only), O ORIGIN; then R, ready
    for (i = 0; i < c_nallow; ++i) { snprintf(buf, sizeof buf, "A %u %u\n", c_allow[i], c_mask[i]); write(sv[0], buf, strlen(buf)); }
    if (c_proxy) { snprintf(buf, sizeof buf, "P %u\n", c_proxy); write(sv[0], buf, strlen(buf)); }
    if (c_proxy && c_proxyonly) write(sv[0], "Q\n", 2);
    if (c_origin[0]) { snprintf(buf, sizeof buf, "O %s\n", c_origin); write(sv[0], buf, strlen(buf)); }
    write(sv[0], "R\n", 2);
    // the window, for the root half alone (W2 on uses it); the web half was
    // started before, so has nothing of it to inherit
    k = __c4ix_sys(K_IOPERM, 2, 0, 0);
    snprintf(buf, sizeof buf, "started: port %d, root half task %d%s, web half task %d", c_port, (int)getpid(),
             k < 0 ? " (no window: no hypervisor?)" : "", web);
    logline(buf);
    r_n = 0;
    while (1) {
        pf[0].fd = sv[0]; pf[0].events = POLLIN; pf[0].revents = 0;
        np = 1;
        for (i = 0; i < NJOB; i++) if (jobs[i].pid) { pf[np].fd = jobs[i].fd; pf[np].events = POLLIN; pf[np].revents = 0; jw[np] = i; ++np; }
        if (poll(pf, np, np > 1 ? 1000 : 5000) < 0 && errno != EINTR) break;
        if (waitpid(web, &st, WNOHANG) == web) { logline("the web half ended: stopping"); break; }
        for (i = 1; i < np; i++) if (pf[i].revents) job_read(sv[0], jw[i]);
        job_watch();
        if (!(pf[0].revents & (POLLIN | POLLHUP | POLLERR))) continue;
        k = read(sv[0], buf, sizeof buf);
        if (k <= 0) { logline("the web half closed the pair: stopping"); break; }
        for (i = 0; i < k; ++i) {
            if (buf[i] == '\n') { r_line[r_n] = 0; root_line(sv[0], r_line); r_n = 0; }
            else if (r_n < (int)sizeof r_line - 1) r_line[r_n++] = buf[i];
        }
    }
    kill(web, 15);
    return 0;
}

// ---- the web half ----------------------------------------------------------------

struct conn {
    int fd, state, n, body, need, on, oo, serial, https, cap;
    unsigned ip;
    long long t, t0;               // the last byte's time; the connect's (the head's deadline)
    char *in, *out;
    // a view's WebSocket (ST_WS): its viewer slot and machine, whether the
    // browser has taken the last frame, a frame asked of the root half, the
    // next ask to start anew; its input as it comes; its session's token
    int slot, vid, acked, pending, anew, closing, wn, noscr, text;
    long long tick;
    char tok[33];
};
static struct conn cs[NCONN];
static int serial;

struct sess { char tok[33]; long long made, last; };
static struct sess ss[NSESS];

struct rate { unsigned ip; int fails; long long until; };   // until: now_ms()'s
static struct rate rs[NRATE];

static int sp;                // the pair, to the root half
static char w_line[2600];
static int w_n;
static int checking;          // the serial of the connection whose check is out, or 0
static long long last_check;

static void tell_root(char *l) { write(sp, l, strlen(l)); }
static void wlog(char *text) {
    char b[300];
    snprintf(b, sizeof b, "L %s\n", text);
    tell_root(b);
}

static void conn_close(int k) {
    if (cs[k].fd >= 0) close(cs[k].fd);
    if (cs[k].in) free(cs[k].in);
    if (cs[k].out) free(cs[k].out);
    memset(&cs[k], 0, sizeof cs[k]);
    cs[k].fd = -1;
    cs[k].state = ST_FREE;
}

// LEN bytes more for connection K to write (its WebSocket's frames)
static int out_add(int k, char *data, int len) {
    char *o;
    if (cs[k].oo == cs[k].on) cs[k].oo = cs[k].on = 0;
    // a browser that never reads: closed, not grown without end
    if (cs[k].on - cs[k].oo + len > WS_OUTMAX) return -1;
    if (cs[k].on + len > cs[k].cap) {
        if (!(o = realloc(cs[k].out, cs[k].on + len + 4096))) return -1;
        cs[k].out = o; cs[k].cap = cs[k].on + len + 4096;
    }
    memcpy(cs[k].out + cs[k].on, data, len);
    cs[k].on = cs[k].on + len;
    return 0;
}
// a WebSocket frame of OP (1 text, 2 binary, 8 close, 10 pong) to K
static void ws_send(int k, int op, char *data, int len) {
    char h[10];
    int hl;
    h[0] = (char)(0x80 | op);
    if (len < 126) { h[1] = (char)len; hl = 2; }
    else if (len < 65536) { h[1] = 126; h[2] = (char)(len >> 8); h[3] = (char)len; hl = 4; }
    else { h[1] = 127; h[2] = h[3] = h[4] = h[5] = 0; h[6] = (char)(len >> 24); h[7] = (char)(len >> 16); h[8] = (char)(len >> 8); h[9] = (char)len; hl = 10; }
    // no room: what was waiting dropped, and the view closed (serve_web)
    if (out_add(k, h, hl) < 0 || (len && out_add(k, data, len) < 0)) { cs[k].oo = cs[k].on = 0; cs[k].closing = 1; }
}

// an answer: STATUS's line, the extra head lines HEAD (each ending in \r\n,
// or ""), a body of LEN bytes of TYPE; the connection then writes it
static void answer(int k, char *status, char *head, char *type, char *body, int len) {
    int hl;
    char *o;
    o = malloc(512 + strlen(head) + len);
    if (!o) { conn_close(k); return; }
    hl = sprintf(o, "HTTP/1.0 %s\r\nServer: hvweb\r\nConnection: close\r\nCache-Control: no-store\r\n"
                    "X-Frame-Options: DENY\r\nX-Content-Type-Options: nosniff\r\n%sContent-Type: %s\r\nContent-Length: %d\r\n\r\n",
                 status, head, type, len);
    if (len) memcpy(o + hl, body, len);
    if (cs[k].out) free(cs[k].out);
    cs[k].out = o; cs[k].on = hl + len; cs[k].oo = 0; cs[k].cap = hl + len;
    cs[k].state = ST_WRITE;
    // its 10 s to be written from now: a job's answer comes minutes after the request
    cs[k].t = now_ms();
}
static void answer_text(int k, char *status, char *head, char *text) { answer(k, status, head, "text/plain; charset=utf-8", text, strlen(text)); }
static void answer_json(int k, char *status, char *json) { answer(k, status, "", "application/json", json, strlen(json)); }
static void redirect(int k, char *to, char *cookie) {
    char head[300];
    snprintf(head, sizeof head, "Location: %s\r\n%s", to, cookie);
    answer_text(k, "302 Found", head, "");
}

// ---- SHA-1 and base64, for the WebSocket's handshake (RFC 6455 4.2.2) ----

// (32 bits kept by hand: c4lc's unsigned is the machine's word, 64 bits at 64)
#define M32(v) ((v) & 0xffffffffu)
static unsigned rol(unsigned v, int n) { v = M32(v); return M32((v << n) | (v >> (32 - n))); }
static void sha1(unsigned char *msg, int len, unsigned char *out) {
    unsigned h[5], w[80], a, b, c, d, e, f, k, t;
    unsigned char blk[64];
    int i, j, n, total;
    h[0] = 0x67452301; h[1] = 0xefcdab89; h[2] = 0x98badcfe; h[3] = 0x10325476; h[4] = 0xc3d2e1f0;
    total = ((len + 8) / 64 + 1) * 64;
    for (n = 0; n < total; n = n + 64) {
        for (i = 0; i < 64; i++) {
            j = n + i;
            if (j < len) blk[i] = msg[j];
            else if (j == len) blk[i] = 0x80;
            else if (j >= total - 4) blk[i] = (unsigned char)(((unsigned)len * 8) >> (8 * (total - 1 - j)));
            else blk[i] = 0;
        }
        for (i = 0; i < 16; i++) w[i] = M32((unsigned)blk[4 * i] << 24 | (unsigned)blk[4 * i + 1] << 16 | (unsigned)blk[4 * i + 2] << 8 | blk[4 * i + 3]);
        for (i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        a = h[0]; b = h[1]; c = h[2]; d = h[3]; e = h[4];
        for (i = 0; i < 80; i++) {
            if (i < 20) { f = (b & c) | (M32(~b) & d); k = 0x5a827999; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ed9eba1; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8f1bbcdc; }
            else { f = b ^ c ^ d; k = 0xca62c1d6; }
            t = M32(rol(a, 5) + f + e + k + w[i]);
            e = d; d = c; c = rol(b, 30); b = a; a = t;
        }
        h[0] = M32(h[0] + a); h[1] = M32(h[1] + b); h[2] = M32(h[2] + c); h[3] = M32(h[3] + d); h[4] = M32(h[4] + e);
    }
    for (i = 0; i < 5; i++) { out[4 * i] = (unsigned char)(h[i] >> 24); out[4 * i + 1] = (unsigned char)(h[i] >> 16); out[4 * i + 2] = (unsigned char)(h[i] >> 8); out[4 * i + 3] = (unsigned char)h[i]; }
}
static void base64(unsigned char *in, int n, char *out) {
    static char *B = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    int i, o;
    unsigned v;
    o = 0;
    for (i = 0; i < n; i = i + 3) {
        v = (unsigned)in[i] << 16 | (i + 1 < n ? (unsigned)in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
        out[o++] = B[(v >> 18) & 63]; out[o++] = B[(v >> 12) & 63];
        out[o++] = i + 1 < n ? B[(v >> 6) & 63] : '=';
        out[o++] = i + 2 < n ? B[v & 63] : '=';
    }
    out[o] = 0;
}

// ---- the page's own files, built in (tools/hvweb-www.py makes hvweb-www.h
// from src/c4ix/user/hvweb/: www_names, www_data, www_lens) ----
#include "hvweb-www.h"

// ---- the pages (until /usr/share/hvweb has its own) ----

static char *STYLE =
    "<style>body{background:#1b1f27;color:#d8dee9;font:15px system-ui,sans-serif;margin:0;display:flex;"
    "align-items:center;justify-content:center;min-height:100vh}form,main{background:#262c38;padding:28px 32px;"
    "border-radius:8px;min-width:300px}h1{font-size:18px;margin:0 0 18px}input{font:inherit;padding:8px;width:100%;"
    "box-sizing:border-box;background:#11151c;color:#eceff4;border:1px solid #3b4252;border-radius:4px}"
    "button{font:inherit;margin-top:14px;padding:8px 18px;background:#5e81ac;color:#fff;border:0;border-radius:4px;"
    "cursor:pointer}.e{color:#ebcb8b;margin:10px 0 0}</style>";

static void page_login(int k, char *status, char *msg) {
    char b[3000];
    snprintf(b, sizeof b, "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>c4pc: log in</title>"
             "<meta name=\"viewport\" content=\"width=device-width\">%s</head><body>"
             "<form method=\"post\" action=\"/login\"><h1>c4pc hypervisor</h1>"
             "<label>Password<br><input type=\"password\" name=\"password\" autofocus autocomplete=\"current-password\"></label>"
             "%s%s%s<button>Log in</button><p style=\"font-size:12px;color:#8a93a6\">hvweb status, on the control machine, shows it</p></form></body></html>",
             STYLE, msg[0] ? "<p class=\"e\">" : "", msg, msg[0] ? "</p>" : "");
    answer(k, status, "", "text/html; charset=utf-8", b, strlen(b));
}
static void page_home(int k) {
    char b[2000];
    snprintf(b, sizeof b, "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>c4pc</title>%s</head><body><main>"
             "<h1>c4pc hypervisor</h1><p>Logged in. The machines, their screens and the rest come here.</p>"
             "<form method=\"post\" action=\"/logout\" style=\"padding:0\"><button>Log out</button></form></main></body></html>", STYLE);
    answer(k, "200 OK", "", "text/html; charset=utf-8", b, strlen(b));
}

static char *type_of(char *path) {
    char *e;
    e = strrchr(path, '.');
    if (!e) return "application/octet-stream";
    if (!strcmp(e, ".html")) return "text/html; charset=utf-8";
    if (!strcmp(e, ".js")) return "text/javascript; charset=utf-8";
    if (!strcmp(e, ".css")) return "text/css; charset=utf-8";
    if (!strcmp(e, ".png")) return "image/png";
    if (!strcmp(e, ".svg")) return "image/svg+xml";
    if (!strcmp(e, ".json")) return "application/json";
    if (!strcmp(e, ".txt")) return "text/plain; charset=utf-8";
    return "application/octet-stream";
}
// /usr/share/hvweb's file for PATH: 1 answered, 0 none
static int page_file(int k, char *path) {
    char full[300], *b;
    struct stat st;
    int n;
    if (strstr(path, "..") || strlen(path) > 200) return 0;
    snprintf(full, sizeof full, "%s%s", SHARE, !strcmp(path, "/") ? "/index.html" : path);
    if (stat(full, &st) < 0 || !S_ISREG(st.st_mode) || st.st_size > FILEMAX) return 0;
    if (!(b = malloc(st.st_size + 1))) return 0;
    if ((n = slurp(full, b, st.st_size + 1)) < 0) { free(b); return 0; }
    answer(k, "200 OK", "", type_of(full), b, n);
    free(b);
    return 1;
}

// ---- sessions and the limits ----

// two tokens of 32: every byte looked at, whatever the first that differs
static int tok_eq(char *a, char *b) {
    int k, d;
    d = 0;
    for (k = 0; k < 32; ++k) d = d | (a[k] ^ b[k]);
    return d == 0;
}
static int sess_find(char *tok) {
    int k;
    long long t;
    t = now_s();
    for (k = 0; k < NSESS; ++k) {
        if (!ss[k].tok[0]) continue;
        if (t - ss[k].last > SESS_IDLE || t - ss[k].made > SESS_MAX) { memset(&ss[k], 0, sizeof ss[k]); continue; }
        if (strlen(tok) == 32 && tok_eq(ss[k].tok, tok)) { ss[k].last = t; return k; }
    }
    return -1;
}
static int sess_new() {
    unsigned char r[16];
    int k, old;
    long long t;
    t = now_s();
    old = 0;
    for (k = 0; k < NSESS; ++k) {
        if (ss[k].tok[0] && (t - ss[k].last > SESS_IDLE || t - ss[k].made > SESS_MAX)) memset(&ss[k], 0, sizeof ss[k]);
        if (!ss[k].tok[0]) break;
        if (ss[k].last < ss[old].last) old = k;
    }
    if (k == NSESS) k = old;              // full: the one idle longest goes
    if (getrandom(r, 16, 0) != 16) return -1;
    hexof(r, 16, ss[k].tok);
    ss[k].made = t; ss[k].last = t;
    return k;
}
static int sess_count() {
    int k, n;
    n = 0;
    for (k = 0; k < NSESS; ++k) if (ss[k].tok[0]) ++n;
    return n;
}

static struct rate *rate_of(unsigned ip, int make) {
    int k, old;
    old = 0;
    for (k = 0; k < NRATE; ++k) {
        if (rs[k].ip == ip && (rs[k].fails || rs[k].until)) return &rs[k];
        if (rs[k].until < rs[old].until) old = k;
    }
    if (!make) return 0;
    for (k = 0; k < NRATE; ++k) if (!rs[k].fails && !rs[k].until) break;
    if (k == NRATE) k = old;
    rs[k].ip = ip; rs[k].fails = 0; rs[k].until = 0;
    return &rs[k];
}

static int allowed(unsigned ip) {
    int k;
    if (!c_nallow) return 1;
    for (k = 0; k < c_nallow; ++k) if ((ip & c_mask[k]) == c_allow[k]) return 1;
    return 0;
}

// ---- a request ----

// the value of head line NAME (case not minded) in the request, into OUT
// (MAX): 1 there, 0 not
static int header(char *rq, char *name, char *out, int max) {
    char *p, *q;
    int n, k;
    n = strlen(name);
    p = strchr(rq, '\n');
    while (p && p[1]) {
        ++p;
        if (*p == '\r' || *p == '\n') break;
        if (strncasecmp(p, name, n) == 0 && p[n] == ':') {
            q = p + n + 1;
            while (*q == ' ' || *q == '\t') ++q;
            k = 0;
            while (*q && *q != '\r' && *q != '\n' && k < max - 1) out[k++] = *q++;
            while (k > 0 && (out[k - 1] == ' ' || out[k - 1] == '\t')) --k;
            out[k] = 0;
            return 1;
        }
        p = strchr(p, '\n');
    }
    out[0] = 0;
    return 0;
}
// the session cookie's value (hv=...) into TOK (33): 1 there
static int cookie_tok(char *rq, char *tok) {
    char c[600], *p;
    int k;
    tok[0] = 0;
    if (!header(rq, "Cookie", c, sizeof c)) return 0;
    p = c;
    while (*p) {
        while (*p == ' ' || *p == ';') ++p;
        if (starts(p, "hv=")) {
            p = p + 3;
            k = 0;
            while (k < 32 && hexval(*p) >= 0) tok[k++] = *p++;
            tok[k] = 0;
            return k == 32;
        }
        while (*p && *p != ';') ++p;
    }
    return 0;
}
// form field NAME of BODY (urlencoded) decoded into OUT (MAX): 1 there
static int form_field(char *body, char *name, char *out, int max) {
    char *p;
    int n, k, a, b;
    n = strlen(name);
    p = body;
    while (*p) {
        if (strncmp(p, name, n) == 0 && p[n] == '=') {
            p = p + n + 1;
            k = 0;
            while (*p && *p != '&' && k < max - 1) {
                if (*p == '+') { out[k++] = ' '; ++p; }
                else if (*p == '%' && (a = hexval(p[1])) >= 0 && (b = hexval(p[2])) >= 0) { out[k++] = a * 16 + b; p = p + 3; }
                else out[k++] = *p++;
            }
            out[k] = 0;
            return 1;
        }
        while (*p && *p != '&') ++p;
        if (*p) ++p;
    }
    out[0] = 0;
    return 0;
}

// a POST's Origin, if it has one, is its own page's: 1 fine
static int origin_ok(char *rq, int https) {
    char o[200], h[200], want[220];
    if (!header(rq, "Origin", o, sizeof o)) return 1;       // curl and scripts send none; browsers always do
    if (c_origin[0] && !strcmp(o, c_origin)) return 1;
    header(rq, "Host", h, sizeof h);
    snprintf(want, sizeof want, "%s://%s", https ? "https" : "http", h);
    return h[0] && !strcmp(o, want);
}

static void ask_check(int k);

static void login(int k, char *body) {
    char pw[80], hex[170], b[64];
    struct rate *r;
    long long t;
    r = rate_of(cs[k].ip, 0);
    t = now_ms();
    if (r && r->until > t) {
        snprintf(b, sizeof b, "Retry-After: %d\r\n", (int)((r->until - t + 999) / 1000));
        answer_text(k, "429 Too Many Requests", b, "too many failed logins from here: wait, then try again\n");
        return;
    }
    if (!form_field(body, "password", pw, sizeof pw) || !pw[0] || strlen(pw) > 64) {
        page_login(k, "401 Unauthorized", "Wrong password.");
        return;
    }
    hexof((unsigned char *)pw, strlen(pw), hex);
    memset(pw, 0, sizeof pw);
    // kept on the connection until the root half can take it
    free(cs[k].in);
    cs[k].in = strdup(hex);
    cs[k].state = ST_CHECK;
    ask_check(k);
}
// the next check out to the root half, if none is and the gap has passed
static void ask_check(int k) {
    char l[220];
    if (checking || now_ms() - last_check < CHECK_GAP_MS) return;
    if (k < 0) {
        for (k = 0; k < NCONN; ++k) if (cs[k].state == ST_CHECK) break;
        if (k == NCONN) return;
    }
    checking = cs[k].serial;
    last_check = now_ms();
    snprintf(l, sizeof l, "C %d %s\n", cs[k].serial, cs[k].in);
    tell_root(l);
}
// the root half's answer: C SERIAL OK MS
static void checked(char *l) {
    char ip[16], msg[120], ck[200];
    int k, ser, ok, s, ms;
    struct rate *r;
    long long t, d;
    ser = atoi(l + 2);
    l = strchr(l + 2, ' ');
    ok = l ? atoi(l + 1) : 0;
    ms = l && (l = strchr(l + 1, ' ')) ? atoi(l + 1) : 0;
    if (ser == checking) checking = 0;
    for (k = 0; k < NCONN; ++k) if (cs[k].state == ST_CHECK && cs[k].serial == ser) break;
    if (k == NCONN) return;                                   // gone meanwhile
    ip_str(cs[k].ip, ip);
    if (ok) {
        if ((r = rate_of(cs[k].ip, 0))) { r->fails = 0; r->until = 0; }
        if ((s = sess_new()) < 0) { answer_text(k, "500 Internal Server Error", "", "no random numbers\n"); return; }
        snprintf(ck, sizeof ck, "Set-Cookie: hv=%s; HttpOnly; SameSite=Strict; Path=/%s\r\n", ss[s].tok, cs[k].https ? "; Secure" : "");
        snprintf(msg, sizeof msg, "login from %s (the check %d ms)", ip, ms);
        wlog(msg);
        redirect(k, "/", ck);
        return;
    }
    r = rate_of(cs[k].ip, 1);
    r->fails = r->fails + 1;
    t = now_ms();
    if (r->fails >= FAILS_FREE) {
        d = r->fails - FAILS_FREE;
        d = d >= 10 ? DELAY_MAX : (1 << d);
        if (d > DELAY_MAX) d = DELAY_MAX;
        r->until = t + d * 1000;          // ms: a wait in whole seconds could end at once
    }
    snprintf(msg, sizeof msg, "login failed from %s (%d; the check %d ms)", ip, r->fails, ms);
    wlog(msg);
    page_login(k, "401 Unauthorized", "Wrong password.");
}

// ---- the view's WebSocket (plan-hvweb W3) ----

// a built-in file for PATH: 1 answered
static int page_www(int k, char *path) {
    int i;
    for (i = 0; www_names[i]; i++)
        if (!strcmp(www_names[i], path)) { answer(k, "200 OK", "", type_of(www_names[i]), www_data[i], www_lens[i]); return 1; }
    return 0;
}

// the viewer slots: a WebSocket each, 3 at most (SCREEN's viewer 3 is hvweb screen's)
static int slot_free() {
    int sl, k, used;
    for (sl = 0; sl < 3; sl++) {
        used = 0;
        for (k = 0; k < NCONN; k++) if (cs[k].state == ST_WS && cs[k].slot == sl) used = 1;
        if (!used) return sl;
    }
    return -1;
}

// GET /ws?id=N, Upgrade: websocket: the view of machine N
static void ws_open(int k, char *rq, char *tok) {
    char key[64], acc[80], up[32], kg[128], *q, head[300];
    unsigned char dig[20];
    int vid, sl, text;
    q = strstr(rq, "id=");
    vid = q && q < strchr(rq, '\n') ? atoi(q + 3) : -1;
    if (vid < 0 || vid > 7) { answer_text(k, "400 Bad Request", "", "/ws?id=MACHINE\n"); return; }
    // text=1 on the request line: a text screen as its cells (W8). Read now:
    // the request's buffer is the WebSocket's input's below
    q = strstr(rq, "text=1");
    text = vid > 0 && q && q < strchr(rq, '\n');
    if (!header(rq, "Upgrade", up, sizeof up) || strcasecmp(up, "websocket") || !header(rq, "Sec-WebSocket-Key", key, sizeof key) || strlen(key) > 40) {
        answer_text(k, "400 Bad Request", "", "a WebSocket, please\n"); return;
    }
    if ((sl = slot_free()) < 0) { answer_text(k, "503 Service Unavailable", "", "three views at once already\n"); return; }
    snprintf(kg, sizeof kg, "%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11", key);
    sha1((unsigned char *)kg, strlen(kg), dig);
    base64(dig, 20, acc);
    snprintf(head, sizeof head, "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n", acc);
    free(cs[k].in);
    cs[k].in = malloc(WS_IN);
    cs[k].wn = 0;
    cs[k].on = cs[k].oo = 0;
    if (!cs[k].in || out_add(k, head, strlen(head)) < 0) { conn_close(k); return; }
    cs[k].state = ST_WS;
    cs[k].slot = sl; cs[k].vid = vid; cs[k].acked = 1; cs[k].pending = 0; cs[k].anew = 1; cs[k].closing = 0;
    cs[k].tick = 0; cs[k].noscr = 0;
    cs[k].text = text;
    strcpy(cs[k].tok, tok);
}

static unsigned u16le(unsigned char *p) { return p[0] | p[1] << 8; }
// a message from the view: a key, the mouse, focus, or "taken" (the last frame drawn)
static void ws_input(int k, unsigned char *p, int len) {
    char l[96];
    int t;
    t = len > 0 ? p[0] : 0;
    l[0] = 0;
    if ((t == 1 || t == 2) && len >= 8)            // key down/up: code u16, mods u8, char u32
        snprintf(l, sizeof l, "I %d %d %u %u\n", cs[k].vid, t, u16le(p + 1) | (unsigned)(p[3] & 0xff) << 16,
                 u16le(p + 4) | u16le(p + 6) << 16);
    else if (t == 3 && len >= 6)                    // the mouse at x u16, y u16, buttons u8
        snprintf(l, sizeof l, "I %d 3 %u %u\n", cs[k].vid, u16le(p + 1) | u16le(p + 3) << 16, (unsigned)(p[5] & 7));
    else if (t == 4 && len >= 3)                    // the wheel: direction s8, buttons u8
        snprintf(l, sizeof l, "I %d 4 %d %u\n", cs[k].vid, p[1] < 128 ? (p[1] ? 1 : 0) : -1, (unsigned)(p[2] & 7));
    else if (t == 5 && len >= 6)                    // the locked mouse's motion: dx s16, dy s16, buttons u8
        snprintf(l, sizeof l, "I %d 5 %u %u\n", cs[k].vid, u16le(p + 1) | u16le(p + 3) << 16, (unsigned)(p[5] & 7));
    else if (t == 6 && len >= 2)                    // the view has the keys, or not
        snprintf(l, sizeof l, "I %d 6 %d 0\n", cs[k].vid, p[1] ? 1 : 0);
    else if (t == 7) cs[k].acked = 1;               // the last frame drawn
    else if (t == 8) { cs[k].anew = 1; cs[k].acked = 1; }   // everything again, please
    if (l[0]) tell_root(l);
}
// bytes from a view: its frames, each masked (a browser's always are)
static void ws_readable(int k) {
    unsigned char *b, *pl;
    int n, op, len, hl, i;
    n = read(cs[k].fd, cs[k].in + cs[k].wn, WS_IN - cs[k].wn);
    if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) { conn_close(k); return; }
    if (n < 0) return;
    cs[k].wn = cs[k].wn + n;
    b = (unsigned char *)cs[k].in;
    while (cs[k].wn >= 2) {
        op = b[0] & 15;
        len = b[1] & 127;
        hl = 2;
        if (!(b[1] & 128) || len == 127) { conn_close(k); return; }       // unmasked, or too long
        if (len == 126) { if (cs[k].wn < 4) return; len = b[2] << 8 | b[3]; hl = 4; }
        if (len > WS_MSG) { conn_close(k); return; }
        if (cs[k].wn < hl + 4 + len) return;
        pl = b + hl + 4;
        for (i = 0; i < len; i++) pl[i] = pl[i] ^ b[hl + (i & 3)];
        if (op == 8) { ws_send(k, 8, 0, 0); cs[k].closing = 1; }
        else if (op == 9) { if (cs[k].oo >= cs[k].on) ws_send(k, 10, (char *)pl, len); }   // a pong only when nothing waits
        else if (op == 2) ws_input(k, pl, len);
        n = hl + 4 + len;
        memmove(b, b + n, cs[k].wn - n);
        cs[k].wn = cs[k].wn - n;
    }
}
// viewer SLOT's message from the root half (N bytes; N < 0: no screen there)
static void delivered(int slot, unsigned char *m, int n) {
    int k;
    for (k = 0; k < NCONN; k++) if (cs[k].state == ST_WS && cs[k].slot == slot && cs[k].pending) break;
    if (k == NCONN) return;
    cs[k].pending = 0;
    cs[k].tick = now_ms();
    if (n < 16) {
        // nothing to see (stopped, or halted): said once, asked again each second
        if (!cs[k].noscr) ws_send(k, 1, "{\"screen\":false}", 16);
        cs[k].noscr = 1;
        cs[k].tick = cs[k].tick + 950;
        return;
    }
    if (cs[k].noscr) { cs[k].noscr = 0; cs[k].anew = 1; }
    if (g16(m + 12) || (m[14] & 4) || (m[14] & 8)) { ws_send(k, 2, (char *)m, n); cs[k].acked = 0; }
}
// each view's next ask, when the last frame has been drawn and sent, 20 a second at most
static void ws_ticks() {
    char l[48];
    int k;
    long long t;
    t = now_ms();
    for (k = 0; k < NCONN; k++) {
        if (cs[k].state != ST_WS || cs[k].closing) continue;
        // a session ended (logout, a new password): its views close
        if (t - cs[k].t > 1000) {
            cs[k].t = t;
            if (sess_find(cs[k].tok) < 0) { ws_send(k, 8, 0, 0); cs[k].closing = 1; continue; }
        }
        if (!cs[k].acked || cs[k].pending || cs[k].oo < cs[k].on || t - cs[k].tick < WS_GAP_MS) continue;
        snprintf(l, sizeof l, "S %d %d %d %d\n", cs[k].slot, cs[k].vid, cs[k].anew, cs[k].text);
        tell_root(l);
        cs[k].pending = 1;
        cs[k].anew = 0;
    }
}

// ---- the admin pages' API (plan-hvweb W5): what the root half runs or reads ----

// the string value of KEY in the JSON object at P into OUT (MAX): 1 there.
// Strings only, with \" \\ \/ \n \t and \u00XX; nothing in them below 32
static char *json_str(char *p, char *out, int max) {
    int k, c;
    if (*p != '"') return 0;
    ++p; k = 0;
    while (*p && *p != '"') {
        c = *p++;
        if (c == '\\') {
            c = *p++;
            if (c == 'n') c = 10; else if (c == 't') c = 9; else if (c == 'u') {
                if (hexval(p[0]) != 0 || hexval(p[1]) != 0 || hexval(p[2]) < 0 || hexval(p[3]) < 0) return 0;
                c = hexval(p[2]) * 16 + hexval(p[3]); p = p + 4;
            } else if (c != '"' && c != '\\' && c != '/') return 0;
        }
        if ((unsigned char)c < 32 && c != 9) return 0;
        if (k >= max - 1) return 0;
        out[k++] = (char)c;
    }
    if (*p != '"') return 0;
    out[k] = 0;
    return p + 1;
}
static int json_get(char *body, char *key, char *out, int max) {
    char want[40], *p;
    snprintf(want, sizeof want, "\"%s\"", key);
    if (!(p = strstr(body, want))) return 0;
    p = p + strlen(want);
    while (*p == ' ' || *p == ':') ++p;
    return json_str(p, out, max) != 0;
}
// TEXT (N bytes) as a JSON string, into a buffer made for it
static char *json_quote(char *text, int n) {
    char *o, *q;
    int k;
    if (!(o = malloc(n * 6 + 3))) return 0;
    q = o; *q++ = '"';
    for (k = 0; k < n; k++) {
        unsigned c = (unsigned char)text[k];
        if (c == '"' || c == '\\') { *q++ = '\\'; *q++ = (char)c; }
        else if (c == 10) { *q++ = '\\'; *q++ = 'n'; }
        else if (c < 32 || c > 126) q = q + sprintf(q, "\\u%04x", c);
        else *q++ = (char)c;
    }
    *q++ = '"'; *q = 0;
    return o;
}
// the connection waiting for job ID (its serial) gets {"status":S,"output":"..."}
static void job_got(int id, int status, char *text, int n) {
    int k;
    char *q, *b;
    for (k = 0; k < NCONN; k++) if (cs[k].state == ST_JOB && cs[k].serial == id) break;
    if (k == NCONN) return;
    q = json_quote(text, n);
    b = q ? malloc(strlen(q) + 48) : 0;
    if (!b) { if (q) free(q); conn_close(k); return; }
    sprintf(b, "{\"status\":%d,\"output\":%s}\n", status, q);
    answer_json(k, status == 400 ? "400 Bad Request" : status == 404 ? "404 Not Found" : status == 503 ? "503 Service Unavailable" : "200 OK", b);
    free(q); free(b);
}
// POST /api/vm, {"args":["create","web","64","0","c4ix-text"]}: V to the root half
static void api_vm(int k, char *body) {
    char a[201], *p, *l, *o;
    int n;
    p = strstr(body, "\"args\"");
    if (!p || !(p = strchr(p, '['))) { answer_json(k, "400 Bad Request", "{\"error\":\"{\\\"args\\\":[...]}\"}\n"); return; }
    if (!(l = malloc(16 * 420 + 64))) { conn_close(k); return; }
    o = l + sprintf(l, "V %d ", cs[k].serial);
    o = o + 3;                                  // room for N, written after
    n = 0;
    ++p;
    while (1) {
        while (*p == ' ' || *p == ',' || *p == 10 || *p == 13 || *p == 9) ++p;
        if (*p == ']') break;
        if (n == 16 || !(p = json_str(p, a, sizeof a)) || !a[0]) { free(l); answer_json(k, "400 Bad Request", "{\"error\":\"args: up to 16 strings of 200 characters\"}\n"); return; }
        *o++ = ' ';
        hexof((unsigned char *)a, strlen(a), o);
        o = o + strlen(o);
        ++n;
    }
    if (!n) { free(l); answer_json(k, "400 Bad Request", "{\"error\":\"no verb\"}\n"); return; }
    *o++ = '\n'; *o = 0;
    // N in its place, two digits
    p = strchr(l + 2, ' ') + 1;
    p[0] = (char)('0' + n / 10); p[1] = (char)('0' + n % 10); p[2] = ' ';
    cs[k].state = ST_JOB;
    tell_root(l);
    free(l);
}
// POST /api/set, {"name":"web","key":"mb","value":"128"}: W to the root half
static void api_set(int k, char *body) {
    char nm[40], ky[16], vl[128], l[220];     // vl: a disk image's path too (New disk image)
    if (!json_get(body, "name", nm, sizeof nm) || !json_get(body, "key", ky, sizeof ky) || !json_get(body, "value", vl, sizeof vl) ||
        strchr(nm, ' ') || strchr(ky, ' ') || strchr(vl, ' ') || !nm[0] || !ky[0] || !vl[0]) {
        answer_json(k, "400 Bad Request", "{\"error\":\"{\\\"name\\\":..., \\\"key\\\":..., \\\"value\\\":...}\"}\n"); return;
    }
    snprintf(l, sizeof l, "W %d %s %s %s\n", cs[k].serial, nm, ky, vl);
    cs[k].state = ST_JOB;
    tell_root(l);
}
// GET /api/info?id=N, /api/host, /api/log?which=N&max=M: R to the root half
static int qnum(char *rq, char *name, int def) {
    char want[24], *p, *e;
    e = strchr(rq, ' ');
    e = e ? strchr(e + 1, ' ') : 0;            // the request line's path ends at its second space
    snprintf(want, sizeof want, "%s=", name);
    p = strstr(rq, want);
    if (!p || (e && p > e)) return def;
    if (p > rq && p[-1] != '?' && p[-1] != '&') return def;
    return atoi(p + strlen(want));
}
static void api_read(int k, char *what, int a, int b) {
    char l[80];
    snprintf(l, sizeof l, "R %d %s %d %d\n", cs[k].serial, what, a, b);
    cs[k].state = ST_JOB;
    tell_root(l);
}

// the request in cs[k].in, whole: answered
static void request(int k) {
    char *rq, *body, *q, path[256], tok[34], m[16], fw[64], pr[40], j[200];
    int n, i, post, get;
    unsigned ip;
    rq = cs[k].in;
    body = rq + cs[k].body;
    n = 0;
    while (rq[n] && rq[n] != ' ' && n < 15) { m[n] = rq[n]; ++n; }
    m[n] = 0;
    post = !strcmp(m, "POST");
    get = !strcmp(m, "GET") || !strcmp(m, "HEAD");
    q = rq + n;
    while (*q == ' ') ++q;
    i = 0;
    while (*q && *q != ' ' && *q != '?' && *q != '\r' && *q != '\n' && i < (int)sizeof path - 1) path[i++] = *q++;
    path[i] = 0;
    // behind the proxy: the browser's address and whether it came over https
    if (c_proxy && cs[k].ip == c_proxy) {
        if (header(rq, "X-Forwarded-For", fw, sizeof fw)) {
            i = strlen(fw);
            while (i > 0 && fw[i - 1] != ',' && fw[i - 1] != ' ') --i;   // the last, the proxy's own
            if (ip_scan(fw + i, &ip)) cs[k].ip = ip;
        }
        if (header(rq, "X-Forwarded-Proto", pr, sizeof pr) && !strcmp(pr, "https")) cs[k].https = 1;
        if (!allowed(cs[k].ip)) { answer_text(k, "403 Forbidden", "", "not from here\n"); return; }
    }
    if (!get && !post) { answer_text(k, "405 Method Not Allowed", "Allow: GET, HEAD, POST\r\n", "GET, HEAD or POST\n"); return; }
    if (post && !origin_ok(rq, cs[k].https)) { wlog("a POST from another site's page refused"); answer_text(k, "403 Forbidden", "", "not from this page\n"); return; }
    if (!strcmp(path, "/login")) {
        if (post) { login(k, body); return; }
        page_login(k, "200 OK", "");
        return;
    }
    cookie_tok(rq, tok);
    i = tok[0] ? sess_find(tok) : -1;
    if (i < 0) {
        if (starts(path, "/api/") || !strcmp(path, "/ws")) { answer_json(k, "401 Unauthorized", "{\"error\":\"log in first\"}\n"); return; }
        redirect(k, "/login", "");
        return;
    }
    if (!strcmp(path, "/logout")) {
        if (!post) { answer_text(k, "405 Method Not Allowed", "Allow: POST\r\n", "POST /logout\n"); return; }
        memset(&ss[i], 0, sizeof ss[i]);
        redirect(k, "/login", "Set-Cookie: hv=; HttpOnly; SameSite=Strict; Path=/; Max-Age=0\r\n");
        return;
    }
    if (!strcmp(path, "/ws")) {
        // a WebSocket has no CORS of its own: its Origin must be this page's
        if (!header(rq, "Origin", fw, sizeof fw) || !origin_ok(rq, cs[k].https)) { wlog("a view from another site's page refused"); answer_text(k, "403 Forbidden", "", "not from this page\n"); return; }
        ws_open(k, rq, tok);
        return;
    }
    if (!strcmp(path, "/api/machines")) {
        cs[k].state = ST_MLIST;
        tell_root("M\n");
        return;
    }
    if (!strcmp(path, "/api/vm") || !strcmp(path, "/api/set")) {
        if (!post) { answer_text(k, "405 Method Not Allowed", "Allow: POST\r\n", "POST, JSON\n"); return; }
        // JSON alone: a plain form (another site's page can send one) is refused
        if (!header(rq, "Content-Type", pr, sizeof pr) || strncmp(pr, "application/json", 16)) { answer_json(k, "415 Unsupported Media Type", "{\"error\":\"application/json, please\"}\n"); return; }
        if (path[5] == 'v') api_vm(k, body); else api_set(k, body);
        return;
    }
    if (!strcmp(path, "/api/info")) { api_read(k, "info", qnum(rq, "id", 0), 0); return; }
    if (!strcmp(path, "/api/host")) { api_read(k, "host", 0, 0); return; }
    if (!strcmp(path, "/api/log")) { api_read(k, "log", qnum(rq, "which", 0), qnum(rq, "max", 8192)); return; }
    if (!strcmp(path, "/api/session")) {
        snprintf(j, sizeof j, "{\"ok\":true,\"sessions\":%d,\"https\":%s}\n", sess_count(), cs[k].https ? "true" : "false");
        answer_json(k, "200 OK", j);
        return;
    }
    if (starts(path, "/api/")) { answer_json(k, "404 Not Found", "{\"error\":\"no such call\"}\n"); return; }
    if (!get) { answer_text(k, "405 Method Not Allowed", "Allow: GET\r\n", "GET\n"); return; }
    // /view?id=N is the home page with N chosen (2026-12-27: the machines and
    // the one chosen's screen side by side, as Machines; view.js reads the id),
    // from /usr/share/hvweb as from the built-in pages
    if (!strcmp(path, "/view")) strcpy(path, "/index.html");
    if (page_file(k, path)) return;
    if (!strcmp(path, "/")) strcpy(path, "/index.html");
    if (page_www(k, path)) return;
    if (!strcmp(path, "/index.html")) { page_home(k); return; }
    answer_text(k, "404 Not Found", "", "not found\n");
}

// bytes arrived on connection K: the request whole yet?
static void readable(int k) {
    int n, i, cl;
    char v[24];
    n = read(cs[k].fd, cs[k].in + cs[k].n, RQMAX - 1 - cs[k].n);
    if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) { conn_close(k); return; }
    if (n < 0) return;
    cs[k].n = cs[k].n + n;
    cs[k].in[cs[k].n] = 0;
    cs[k].t = now_ms();
    if (!cs[k].body) {
        for (i = 0; i + 1 < cs[k].n; ++i) {
            if (cs[k].in[i] == '\n' && (cs[k].in[i + 1] == '\n' || (cs[k].in[i + 1] == '\r' && i + 2 < cs[k].n && cs[k].in[i + 2] == '\n'))) break;
        }
        if (i + 1 >= cs[k].n) {
            if (cs[k].n >= RQMAX - 1) answer_text(k, "431 Request Header Fields Too Large", "", "too long\n");
            return;
        }
        cs[k].body = i + (cs[k].in[i + 1] == '\n' ? 2 : 3);
        cl = 0;
        if (header(cs[k].in, "Content-Length", v, sizeof v)) cl = atoi(v);
        if (cl < 0 || cl > BODYMAX || cs[k].body + cl > RQMAX - 1) { answer_text(k, "413 Payload Too Large", "", "too long\n"); return; }
        cs[k].need = cs[k].body + cl;
    }
    if (cs[k].n < cs[k].need) return;
    cs[k].in[cs[k].need] = 0;
    // the head's end marked: the body after it is its own string
    cs[k].in[cs[k].body - 1] = 0;
    request(k);
}

static void writable(int k) {
    int n;
    n = write(cs[k].fd, cs[k].out + cs[k].oo, cs[k].on - cs[k].oo);
    if (n < 0 && errno != EAGAIN && errno != EINTR) { conn_close(k); return; }
    if (n > 0) { cs[k].oo = cs[k].oo + n; if (cs[k].state != ST_WS) cs[k].t = now_ms(); }
    // a view's frames drained: it stays open, unless it is closing
    if (cs[k].oo >= cs[k].on && (cs[k].state != ST_WS || cs[k].closing)) conn_close(k);
}

static void accept_one(int lfd) {
    struct sockaddr_in sa;
    socklen_t sl;
    int fd, k;
    unsigned ip;
    char ips[16], msg[64];
    char *why;
    sl = sizeof sa;
    if ((fd = accept4(lfd, (struct sockaddr *)&sa, &sl, SOCK_NONBLOCK)) < 0) return;
    ip = ntohl(sa.sin_addr.s_addr);
    // proxy-only: the proxy alone connects, and allow is for its browsers
    // (request()); else allow's addresses and the proxy
    if (c_proxyonly && c_proxy) why = ip != c_proxy ? "not the proxy" : 0;
    else why = !allowed(ip) && ip != c_proxy ? "not in allow" : 0;
    if (why) {
        ip_str(ip, ips);
        snprintf(msg, sizeof msg, "refused %s (%s)", ips, why);
        wlog(msg);
        { char *t = "HTTP/1.0 403 Forbidden\r\nConnection: close\r\nContent-Length: 14\r\n\r\nnot from here\n"; write(fd, t, strlen(t)); }
        close(fd);
        return;
    }
    // heads still coming: 4 an address (not the proxy's: every browser is it),
    // and 13 in all, the oldest closed for this one; the other 3 connections
    // are for requests whole (a session's views, jobs and answers)
    {
        int reading, mine, old;
        reading = mine = 0; old = -1;
        for (k = 0; k < NCONN; ++k) {
            if (cs[k].state != ST_READ) continue;
            ++reading;
            if (cs[k].ip == ip) ++mine;
            if (old < 0 || cs[k].t0 < cs[old].t0) old = k;
        }
        if (mine >= PER_IP && ip != c_proxy) {
            { char *t = "HTTP/1.0 503 Service Unavailable\r\nConnection: close\r\nContent-Length: 5\r\n\r\nbusy\n"; write(fd, t, strlen(t)); }
            close(fd);
            return;
        }
        if (reading >= NCONN - RESERVE && old >= 0) conn_close(old);
    }
    for (k = 0; k < NCONN; ++k) if (cs[k].state == ST_FREE) break;
    if (k == NCONN) {
        { char *t = "HTTP/1.0 503 Service Unavailable\r\nConnection: close\r\nContent-Length: 5\r\n\r\nbusy\n"; write(fd, t, strlen(t)); }
        close(fd);
        return;
    }
    memset(&cs[k], 0, sizeof cs[k]);
    cs[k].fd = fd;
    cs[k].ip = ip;
    cs[k].state = ST_READ;
    cs[k].t = cs[k].t0 = now_ms();
    cs[k].serial = ++serial;
    if (!(cs[k].in = malloc(RQMAX))) { conn_close(k); return; }
    cs[k].in[0] = 0;
}

// nobody now: no group but nogroup; 0 or -1
static int drop() {
    int g[1];
    if (HOSTED) return 0;
    g[0] = NOBODY;
    if (setgroups(1, g) < 0 || setresgid(NOBODY, NOBODY, NOBODY) < 0 || setresuid(NOBODY, NOBODY, NOBODY) < 0) return -1;
    if (getuid() != NOBODY || geteuid() != NOBODY || getgid() != NOBODY) return -1;
    return 0;
}

// a line of the root half's: a check's answer, or before R the conf's
static int w_ready;
static unsigned char *b_buf;     // a frame (S) or a job's output (J) from the root half, as it comes
static int b_slot, b_need, b_got, b_job, b_status;
// the machines for /api/machines: the connection asking longest gets them
static void machines_got(char *json) {
    int k, best;
    char *b;
    best = -1;
    for (k = 0; k < NCONN; k++) if (cs[k].state == ST_MLIST && (best < 0 || cs[k].serial < cs[best].serial)) best = k;
    if (best < 0) return;
    b = malloc(strlen(json) + 2);
    if (!b) { conn_close(best); return; }
    strcpy(b, json); strcat(b, "\n");
    answer_json(best, "200 OK", b);
    free(b);
}
static void web_line(char *l) {
    char *p;
    int slot, n;
    if (l[0] == 'C' && l[1] == ' ') { checked(l); return; }
    if (l[0] == 'S' && l[1] == ' ') {
        slot = (int)strtol(l + 2, &p, 10); n = (int)strtol(p, 0, 10);
        if (n <= 0) { delivered(slot, 0, -1); return; }
        // its N bytes come next (no memory: they are read and dropped, so the lines after stay lines)
        b_buf = malloc(n);
        b_slot = slot; b_need = n; b_got = 0;
        return;
    }
    if (l[0] == 'M' && l[1] == ' ') { machines_got(l + 2); return; }
    // J ID STATUS N, then N bytes: a job's end (b_job: the bytes are its output)
    if (l[0] == 'J' && l[1] == ' ') {
        b_job = (int)strtol(l + 2, &p, 10); b_status = (int)strtol(p, &p, 10); n = (int)strtol(p, 0, 10);
        if (n <= 0) { job_got(b_job, b_status, "", 0); b_job = 0; return; }
        b_buf = malloc(n);
        b_slot = -1; b_need = n; b_got = 0;
        return;
    }
    if (l[0] == 'A' && l[1] == ' ' && c_nallow < NALLOW) {
        c_allow[c_nallow] = (unsigned)strtoul(l + 2, &p, 10);
        c_mask[c_nallow] = (unsigned)strtoul(p, 0, 10);
        ++c_nallow;
    } else if (l[0] == 'P' && l[1] == ' ') c_proxy = (unsigned)strtoul(l + 2, 0, 10);
    else if (l[0] == 'Q') c_proxyonly = 1;
    else if (l[0] == 'O' && l[1] == ' ') { strncpy(c_origin, l + 2, sizeof c_origin - 1); c_origin[sizeof c_origin - 1] = 0; }
    else if (l[0] == 'R') w_ready = 1;
}
// the root half's bytes: 0, or -1 when it has gone
static char r_buf[65536];
static int from_root() {
    int k, n, c;
    k = read(sp, r_buf, sizeof r_buf);
    if (k <= 0) return -1;
    n = 0;
    while (n < k) {
        if (b_need) {
            // a frame's bytes, after its S line
            c = k - n < b_need - b_got ? k - n : b_need - b_got;
            if (b_buf) memcpy(b_buf + b_got, r_buf + n, c);
            b_got = b_got + c; n = n + c;
            if (b_got == b_need) {
                b_need = 0;
                if (b_job) { job_got(b_job, b_status, b_buf ? (char *)b_buf : "", b_buf ? b_got : 0); b_job = 0; }
                else if (b_buf) delivered(b_slot, b_buf, b_got);
                else delivered(b_slot, 0, -1);
                if (b_buf) { free(b_buf); b_buf = 0; }
            }
            continue;
        }
        if (r_buf[n] == '\n') { w_line[w_n] = 0; web_line(w_line); w_n = 0; }
        else if (w_n < (int)sizeof w_line - 1) w_line[w_n++] = r_buf[n];
        ++n;
    }
    return 0;
}

static int serve_web(int lfd, int pair) {
    struct pollfd pf[NCONN + 2];
    int who[NCONN + 2], n, k, i, views;
    long long t;
    char msg[120];
    sp = pair;
    // nobody, before a byte from the network is read
    if (drop() < 0) { tell_root("L the web half could not become nobody: stopping\n"); return 1; }
    if (__c4ix_sys(K_IOPERM, 2, 0, 0) >= 0) { wlog("the web half (nobody) could reach the window: stopping"); return 1; }
    snprintf(msg, sizeof msg, "the web half: task %d, user %d, the window refused (as it should be)", (int)getpid(), HOSTED ? NOBODY : (int)geteuid());
    wlog(msg);
    // the conf's defaults, then what the root half says of it, before any connection
    c_port = PORT; c_hash[0] = 0; c_nallow = 0; c_proxy = 0; c_proxyonly = 0; c_origin[0] = 0;
    while (!w_ready) if (from_root() < 0) return 1;
    for (k = 0; k < NCONN; ++k) { cs[k].fd = -1; cs[k].state = ST_FREE; }
    views = 0;
    while (1) {
        n = 0;
        pf[n].fd = sp; pf[n].events = POLLIN; pf[n].revents = 0; who[n] = -2; ++n;
        pf[n].fd = lfd; pf[n].events = POLLIN; pf[n].revents = 0; who[n] = -1; ++n;
        for (k = 0; k < NCONN; ++k) {
            if (cs[k].state == ST_READ) { pf[n].fd = cs[k].fd; pf[n].events = POLLIN; pf[n].revents = 0; who[n] = k; ++n; }
            else if (cs[k].state == ST_WRITE) { pf[n].fd = cs[k].fd; pf[n].events = POLLOUT; pf[n].revents = 0; who[n] = k; ++n; }
            else if (cs[k].state == ST_WS) {
                pf[n].fd = cs[k].fd; pf[n].events = POLLIN | (cs[k].oo < cs[k].on ? POLLOUT : 0); pf[n].revents = 0; who[n] = k; ++n;
                views = 1;
            }
            // waiting for the root half: nothing read, but a hang-up noticed
            else if (cs[k].state == ST_JOB || cs[k].state == ST_MLIST || cs[k].state == ST_CHECK) {
                pf[n].fd = cs[k].fd; pf[n].events = 0; pf[n].revents = 0; who[n] = k; ++n;
            }
        }
        // a view's asks come each 50 ms: the poll wakes for them
        if (poll(pf, n, views ? 20 : 250) < 0 && errno != EINTR) return 1;
        views = 0;
        for (i = 0; i < n; ++i) {
            if (!pf[i].revents) continue;
            if (who[i] == -2) {
                if (from_root() < 0) return 0;                // the root half ended
                break;                                        // the table may have changed
            }
            if (who[i] == -1) { accept_one(lfd); continue; }
            k = who[i];
            if (cs[k].state == ST_READ) readable(k);
            else if (cs[k].state == ST_WRITE) writable(k);
            else if (cs[k].state == ST_WS) {
                if (pf[i].revents & (POLLERR | POLLHUP | POLLNVAL)) { conn_close(k); continue; }
                if (pf[i].revents & POLLIN) ws_readable(k);
                if (cs[k].state == ST_WS && (pf[i].revents & POLLOUT)) writable(k);
            }
            else if ((cs[k].state == ST_JOB || cs[k].state == ST_MLIST || cs[k].state == ST_CHECK) &&
                     (pf[i].revents & (POLLERR | POLLHUP | POLLNVAL))) conn_close(k);
        }
        ask_check(-1);
        ws_ticks();
        t = now_ms();
        for (k = 0; k < NCONN; ++k)
            if (((cs[k].state == ST_READ || cs[k].state == ST_WRITE || cs[k].state == ST_MLIST) && t - cs[k].t > IDLE_MS) ||
                (cs[k].state == ST_READ && t - cs[k].t0 > head_ms) ||
                // a view closing: its last bytes gone, or not taken in 10 s
                (cs[k].state == ST_WS && cs[k].closing && (cs[k].oo >= cs[k].on || t - cs[k].t > IDLE_MS)) ||
                (cs[k].state == ST_JOB && t - cs[k].t > 310000)) conn_close(k);
    }
}

// ---- on, off, and whether it is ------------------------------------------------------

static int alive(int pid) { return pid > 0 && kill(pid, 0) == 0; }
// task PID is hvweb's root half: /proc/PID/cmdline is hvweb -f
static int is_hvweb(int pid) {
    char path[40], b[256], *base;
    int n;
    snprintf(path, sizeof path, "/proc/%d/cmdline", pid);
    if ((n = slurp(path, b, sizeof b)) <= 0) return 0;
    base = strrchr(b, '/');
    base = base ? base + 1 : b;
    n = strlen(b) + 1;
    return starts(base, "hvweb") && !strcmp(b + n, "-f");
}
// the pid file (root's, in /etc/hvweb): the task and the port it forwarded;
// a task that is not hvweb's is never taken for it
static int pid_port;
static int running() {
    char b[48];
    int fd, n, pid;
    pid_port = 0;
    if ((fd = open(PIDF, O_RDONLY | O_NOFOLLOW)) < 0) return 0;
    n = read(fd, b, sizeof b - 1);
    close(fd);
    if (n <= 0) return 0;
    b[n] = 0;
    pid = atoi(b);
    if (strchr(b, ' ')) pid_port = atoi(strchr(b, ' ') + 1);
    return alive(pid) && is_hvweb(pid) ? pid : 0;
}
static int start() {
    char *av[3], b[32];
    int pid;
    conf_read();
    av[0] = "hvweb"; av[1] = "-f"; av[2] = 0;
    if ((pid = start_bg(BIN, av)) < 0) { fprintf(stderr, "%s: cannot start %s\n", me, BIN); return 0; }
    snprintf(b, sizeof b, "%d %d\n", pid, c_port);
    mkparents(PIDF);
    mkdir(PWDIR, 0700);
    chmod(PWDIR, 0700);
    spew(PIDF, b, strlen(b), 0600);
    return pid;
}
// the PC's port PORT to VM 0's, taken away (hvweb -f made it)
static void unforward(int port) {
    char pt[12], *av[6];
    if (port <= 0 || !is_file("/bin/vm")) return;
    snprintf(pt, sizeof pt, "%d", port);
    av[0] = "vm"; av[1] = "forward"; av[2] = "-d"; av[3] = "tcp"; av[4] = pt; av[5] = 0;
    run("/bin/vm", av);
}
static int stop() {
    int pid, k;
    if (!(pid = running())) { unlink(PIDF); return 0; }
    kill(pid, 15);
    for (k = 0; k < 100 && alive(pid); ++k) usleep(50000);
    if (alive(pid)) kill(pid, 9);
    unlink(PIDF);
    unforward(pid_port);
    return pid;
}

// the boot script's hvweb line: 1 there
static int rc_on() {
    char b[4096], *p;
    if (slurp(RC, b, sizeof b) <= 0) return 0;
    p = b;
    while (*p) {
        if (starts(p, "hvweb ")) return 1;
        while (*p && *p != '\n') ++p;
        if (*p) ++p;
    }
    return 0;
}
// the boot script with its hvweb line out, and LINE in if not 0 (c4exporter's way)
static int rc_write(char *line) {
    char b[4096], out[4400], *p, *q, *o;
    int n, other;
    n = slurp(RC, b, sizeof b);
    if (n < 0 && !line) return 0;
    if (n <= 0) strcpy(b, "# /etc/rc: the boot script. sh runs it at every boot, once the system's\n"
                          "# files are there (persist.c, init.c). sshd on, c4exporter on and hvweb on add\n"
                          "# their lines, off takes them out.\n");
    o = out;
    other = 0;
    p = b;
    while (*p) {
        q = p;
        while (*q && *q != '\n') ++q;
        if (!starts(p, "hvweb ")) {
            memcpy(o, p, q - p); o = o + (q - p); *o++ = '\n';
            if (q > p && *p != '#') ++other;
        }
        p = *q ? q + 1 : q;
    }
    if (line) { n = strlen(line); memcpy(o, line, n); o = o + n; *o++ = '\n'; ++other; }
    *o = 0;
    if (!other) { unlink(RC); return 0; }
    if (spew(RC, out, o - out, 0755) < 0) { fprintf(stderr, "%s: cannot write %s\n", me, RC); return -1; }
    return 0;
}
static void keep() {
    char *av[2];
    av[0] = "sync"; av[1] = 0;
    if (is_file("/bin/sync")) run("/bin/sync", av); else sync();
}

static int status() {
    char pw[80];
    int pid, k;
    conf_read();
    printf("%s: %s at boot\n", me, rc_on() ? "on" : "off");
    if ((pid = running())) printf("%s: running, task %d, port %d\n", me, pid, c_port);
    else printf("%s: not running (port %d when it is)\n", me, c_port);
    if (!HOSTED && geteuid() != 0) printf("%s: the password is root's to see\n", me);
    else if (plain_password(pw, sizeof pw) == 0) printf("%s: password %s\n", me, pw);
    else printf("%s: no password yet (hvweb on makes one)\n", me);
    if (!c_nallow) printf("%s: allow: any address\n", me);
    else {
        printf("%s: allow:", me);
        for (k = 0; k < c_nallow; ++k) {
            char a[16]; int b;
            ip_str(c_allow[k], a);
            for (b = 0; b < 32 && (c_mask[k] << b) & 0x80000000; ++b) {}
            printf(" %s/%d", a, b);
        }
        printf("\n");
    }
    return 0;
}

static int usage() {
    fprintf(stderr, "usage: hvweb on [-p PORT]          the web interface now and at every boot\n");
    fprintf(stderr, "       hvweb off                   stopped, and not at boot\n");
    fprintf(stderr, "       hvweb [status]              whether it is on, its port and password\n");
    fprintf(stderr, "       hvweb password [-]          a new password (-: read from standard input); every session ends\n");
    fprintf(stderr, "       hvweb allow [-|ADDR[/N]...] who may connect: anyone, or only these\n");
    fprintf(stderr, "       hvweb -d | -f               serve, in the background or the foreground\n");
    fprintf(stderr, "       hvweb screen ID [-k [-n]]   machine ID's screen as the view gets it (0 this one's)\n");
    return 2;
}

static int root_only(char *what) {
    if (HOSTED || geteuid() == 0) return 1;
    fprintf(stderr, "%s: only root may %s\n", me, what);
    return 0;
}

// a running server started again, so it reads the conf and ends its sessions
static void restart_if_running(char *why) {
    int pid;
    if (!running()) return;
    stop();
    usleep(200000);
    if ((pid = start())) printf("%s: started again (%s), task %d\n", me, why, pid);
}

int main(int argc, char **argv) {
    char pw[80], line[64], b[200];
    int pid, k;
    unsigned ip, mask;
    // a browser that goes before its answer is written is an EPIPE to
    // drop, never the end of the server (SIGPIPE's default since
    // c4pc-sigdfl)
    signal(SIGPIPE, SIG_IGN);
#ifdef HVWEB_HOST
    host_paths();
#endif
    if (argc == 4 && !strcmp(argv[1], "-W")) return serve_web(atoi(argv[2]), atoi(argv[3]));
    if (argc == 1 || (argc == 2 && !strcmp(argv[1], "status"))) return status();
    if (!strcmp(argv[1], "-f")) return serve_root();
    if (!strcmp(argv[1], "-d")) {
        if ((pid = running())) { fprintf(stderr, "%s: already running, task %d\n", me, pid); return 0; }
        if (!root_only("serve")) return 1;
        if (!(pid = start())) return 1;
        conf_read();
        printf("%s: http on port %d, task %d (password: hvweb status)\n", me, c_port, pid);
        return 0;
    }
    if (!strcmp(argv[1], "on")) {
        if (!root_only("turn it on")) return 1;
        k = 2;
        if (argc == 4 && !strcmp(argv[2], "-p") && atoi(argv[3]) > 0 && atoi(argv[3]) < 65536) {
            snprintf(b, sizeof b, "port %d\n", atoi(argv[3]));
            if (conf_set("port", b) < 0) return 1;
            k = 4;
        }
        if (k != argc) return usage();
        conf_read();
        if (!c_hash[0]) {
            if (make_password(pw) < 0 || set_password(pw) < 0) { fprintf(stderr, "%s: no password made\n", me); return 1; }
            memset(pw, 0, sizeof pw);
            printf("%s: a password made: hvweb status shows it\n", me);
        }
        strcpy(line, "hvweb -d");
        if (rc_write(line) < 0) return 1;
        stop();
        if (!(pid = start())) return 1;
        usleep(500000);
        if (!alive(pid)) { fprintf(stderr, "%s: the server stopped at once (port %d taken? no network? see %s)\n", me, c_port, LOGF); return 1; }
        keep();
        printf("%s: on: http on port %d (task %d), and at every boot (password: hvweb status)\n", me, c_port, pid);
        return 0;
    }
    if (!strcmp(argv[1], "off")) {
        if (!root_only("turn it off")) return 1;
        pid = stop();
        if (rc_on()) { rc_write(0); keep(); }
        printf("%s: off%s; not started at boot\n", me, pid ? " (stopped)" : "");
        return 0;
    }
    if (!strcmp(argv[1], "password")) {
        if (!root_only("set the password")) return 1;
        if (argc == 3 && !strcmp(argv[2], "-")) {
            // a line of standard input (echo WORD | hvweb password -): not argv, which ps shows
            k = 0;
            while (k < (int)sizeof pw - 1 && read(0, pw + k, 1) == 1 && pw[k] != '\n') ++k;
            pw[k] = 0;
            while (k > 0 && pw[k - 1] == '\r') pw[--k] = 0;
            if (k < PWMIN || k > 64) { memset(pw, 0, sizeof pw); fprintf(stderr, "%s: a password of %d to 64 characters, a line on standard input\n", me, PWMIN); return 1; }
        } else if (argc == 3) {
            fprintf(stderr, "%s: the password on standard input, not here (ps shows argv): echo WORD | hvweb password -\n", me);
            return 1;
        } else if (argc != 2) return usage();
        else if (make_password(pw) < 0) { fprintf(stderr, "%s: no random numbers\n", me); return 1; }
        if (set_password(pw) < 0) return 1;
        memset(pw, 0, sizeof pw);
        keep();
        printf("%s: a new password (hvweb status shows it)\n", me);
        restart_if_running("every session ended");
        return 0;
    }
    if (!strcmp(argv[1], "screen") && (argc == 3 || (argc >= 4 && argc <= 5 && !strcmp(argv[3], "-k") && (argc == 4 || !strcmp(argv[4], "-n"))))) {
        if (!root_only("read a screen")) return 1;
        return screen_cmd(atoi(argv[2]), argc >= 4, argc != 5);
    }
    if (!strcmp(argv[1], "allow")) {
        if (!root_only("say who may connect")) return 1;
        if (argc == 2) return status();
        b[0] = 0;
        if (!(argc == 3 && !strcmp(argv[2], "-"))) {
            for (k = 2; k < argc; ++k) {
                if (net_scan(argv[k], &ip, &mask) < 0) { fprintf(stderr, "%s: not an address: %s\n", me, argv[k]); return 1; }
                if (strlen(b) + strlen(argv[k]) + 8 >= sizeof b) return usage();
                strcat(b, "allow "); strcat(b, argv[k]); strcat(b, "\n");
            }
        }
        if (conf_set("allow", b) < 0) return 1;
        keep();
        printf("%s: %s\n", me, b[0] ? "allowed only the addresses given" : "any address allowed");
        restart_if_running("the allow lines read");
        return 0;
    }
    return usage();
}
