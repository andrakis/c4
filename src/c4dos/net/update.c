// update.c -- UPDATE: C4DOS's system from a signed repository
// (plan-c4dos-net.md N8, n8-design.md).
//
//   UPDATE /CHECK          what the repository has, and what would change
//   UPDATE                 ... and install it: started at the next boot
//   UPDATE /SOURCE URL     the repository from now on (HOME:\UPDATE.INI)
//   UPDATE /UNDO           back to the system drive's own system
//   UPDATE /BOOT           (C4DOS, at boot) the staged system checked again
//
// A repository (tools/mkdosrepo.py) is INDEX -- "serial: STAMP", then
// "c4dos MAJOR.MINOR BITS", then "file PATH SIZE SHA256" a line each --
// INDEX.sig ("ed25519 KEYID SIG", as pkg's) and the files at their paths.
// It is trusted for INDEX's signature, by a key UPDATE carries (the
// packages', src/c4ix/pkg-keys/c4pkg.pub) or one in the system drive's
// \NET\KEYS (*.PUB, "ed25519 KEYID PUB" as /etc/pkg/keys' files), and for
// each file's SHA-256 in INDEX: not for the connection, so http is enough.
// The check is the machine's accelerators' (cx_ed25519_check, cx_sha512,
// cx_sha256): where there are none, UPDATE refuses. It never skips it.
//
// Replays (as pkg's serials, plan-pkghistory.md H2): the highest serial
// taken from each repository is kept in HOME:\SYSTEM\SERIALS ("STAMP URL"
// a line); an INDEX with a lower one, or with none once one was kept, is
// refused, in pkg's words.
//
// Where it goes: the home drive (DRIVES.SYS HOME=B:), since the system
// drive may not be written (the page's is the site's). Every file of the
// new system is put in HOME:\UPDATE\ -- fetched where the running one's
// differs, copied where it is the same -- each checked against INDEX;
// only then is HOME:\SYSTEM\ replaced by it: VERSION taken away first and
// written last, so a system half moved is no system, and the boot uses
// the drive's own. At the next boot C4DOS sees a newer VERSION, runs
// UPDATE /BOOT (the system drive's: the signature and every file checked
// again) and, if it is good, starts the new C4DOS; that one reads its
// files from HOME:\SYSTEM before the system drive's (the overlay).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "tls.h"
#include "c4ix_accel.h"
#include "dosnet.h"
#include "dosnetc.h"
#include "dostls.h"
#include "updkey.h"         // UPD_KEY: "ed25519 KEYID PUB", c4pkg.pub's line (the Makefile's)

extern int *__c4dos_api;
enum { D_VERSION = 5, D_HOME = 28, D_MKDIR = 33, D_VMAJ = 41, D_VMIN = 42,
       LINE = 700, PATHW = 300, URLW = 400, MAXF = 600, CHUNK = 8192, SERIALW = 16 };
#define DEFAULT_SOURCE "https://pkgs.jaithe.dev/c4dos/"

static char me[] = "UPDATE";
static int home;                    // the home drive's letter
static char source[URLW];           // the repository's URL, with its slash
static char *index_buf;             // INDEX as fetched (or as kept)
static int index_len;
static char sigline[400];
static char ser[32];                // INDEX's serial, "" none
static int vmaj, vmin, vbits;
static int nf;
static char *fpath[MAXF];
static int fsize[MAXF];
static char fsha[MAXF * 32];        // each file's SHA-256, 32 bytes a file
static int fchanged[MAXF];
static struct tls *tls;
static struct tls_config *cfg;

static int say(char *a, char *b) { printf("%s: %s%s\n", me, a, b ? b : ""); return 1; }

// ------------------------------------------------------------ the paths

// HOME:\SUB\PATH (PATH with '/') into OUT
static char *hpath(char *out, char *sub, char *path) {
    char *o;
    o = out + sprintf(out, "%c:\\%s", home, sub);
    if (path && *path) { *o++ = '\\'; while (*path && o < out + PATHW - 1) { *o++ = *path == '/' ? '\\' : *path; ++path; } }
    *o = 0;
    return out;
}
// the running system's copy of PATH: A:\PATH, which C4DOS reads from
// HOME:\SYSTEM first when that is the running system
static char *apath(char *out, char *path) {
    char *o;
    o = out + sprintf(out, "A:\\");
    while (*path && o < out + PATHW - 1) { *o++ = *path == '/' ? '\\' : *path; ++path; }
    *o = 0;
    return out;
}
static int dmkdir(char *p) { return ((int (*)(char *))__c4dos_api[D_MKDIR])(p); }
// every directory above HOME:\SUB\PATH's file made
static void mkdirs(char *sub, char *path) {
    char p[PATHW], q[PATHW];
    int k, n;
    hpath(p, sub, 0);
    dmkdir(p);
    strcpy(q, path);
    n = strlen(q);
    for (k = 0; k < n; k++) if (q[k] == '/') { q[k] = 0; dmkdir(hpath(p, sub, q)); q[k] = '/'; }
}

// ------------------------------------------------------- SHA-256, SHA-512
// by the machine's accelerators (c4ix_accel.h): a state of eight 32-bit
// values, each a word of the program

static int s2_st[8];
static char s2_buf[64];
static int s2_n, s2_len;
static int S2_IV[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
static void s2_init() { int k; for (k = 0; k < 8; k++) s2_st[k] = S2_IV[k]; s2_n = 0; s2_len = 0; }
static void s2_add(int b, char *p, int n) {
    int k;
    s2_len = s2_len + n;
    if (s2_n) {
        k = 64 - s2_n;
        if (k > n) k = n;
        memcpy(s2_buf + s2_n, p, k);
        s2_n = s2_n + k; p = p + k; n = n - k;
        if (s2_n < 64) return;
        cx_sha256(b, s2_st, s2_buf, 1);
        s2_n = 0;
    }
    k = n / 64;
    if (k) cx_sha256(b, s2_st, p, k);
    p = p + k * 64; n = n - k * 64;
    if (n) { memcpy(s2_buf, p, n); s2_n = n; }
}
static void s2_end(int b, char *out) {
    char pad[128];
    int k, v, i;
    memset(pad, 0, 128);
    pad[0] = 128;
    k = s2_n < 56 ? 64 - s2_n : 128 - s2_n;
    v = s2_len;
    pad[k - 1] = (v << 3) & 255; pad[k - 2] = (v >> 5) & 255; pad[k - 3] = (v >> 13) & 255;
    pad[k - 4] = (v >> 21) & 255; pad[k - 5] = (v >> 29) & 7;
    s2_add(b, pad, k);
    for (i = 0; i < 8; i++) {
        out[4 * i] = (s2_st[i] >> 24) & 255; out[4 * i + 1] = (s2_st[i] >> 16) & 255;
        out[4 * i + 2] = (s2_st[i] >> 8) & 255; out[4 * i + 3] = s2_st[i] & 255;
    }
}
// a file's SHA-256 into OUT: its size, or -1 (not there)
static int sha_file(int b, char *path, char *out) {
    FILE *f;
    char *buf;
    int n, t;
    if (!(f = fopen(path, "rb"))) return 0 - 1;
    buf = malloc(CHUNK);
    s2_init();
    t = 0;
    while ((n = fread(buf, 1, CHUNK, f)) > 0) { s2_add(b, buf, n); t = t + n; }
    fclose(f);
    free(buf);
    s2_end(b, out);
    return t;
}

// From pkg.c (src/c4ix/user/pkg.c, its signatures): SHA-512 by cx_sha512,
// h mod L a bit at a time, [S]B - [h]A = R by cx_ed25519_check. RFC 8032.
static char s5_st[64];
static char s5_buf[128];
static int s5_n, s5_len;
static char S5_IV[64] = {
    0x08, 0xc9, 0xbc, 0xf3, 0x67, 0xe6, 0x09, 0x6a, 0x3b, 0xa7, 0xca, 0x84, 0x85, 0xae, 0x67, 0xbb,
    0x2b, 0xf8, 0x94, 0xfe, 0x72, 0xf3, 0x6e, 0x3c, 0xf1, 0x36, 0x1d, 0x5f, 0x3a, 0xf5, 0x4f, 0xa5,
    0xd1, 0x82, 0xe6, 0xad, 0x7f, 0x52, 0x0e, 0x51, 0x1f, 0x6c, 0x3e, 0x2b, 0x8c, 0x68, 0x05, 0x9b,
    0x6b, 0xbd, 0x41, 0xfb, 0xab, 0xd9, 0x83, 0x1f, 0x79, 0x21, 0x7e, 0x13, 0x19, 0xcd, 0xe0, 0x5b };
static void s5_init() { memcpy(s5_st, S5_IV, 64); s5_n = s5_len = 0; }
static void s5_add(int b, char *p, int n) {
    int k;
    s5_len = s5_len + n;
    if (s5_n) {
        k = 128 - s5_n;
        if (k > n) k = n;
        memcpy(s5_buf + s5_n, p, k);
        s5_n = s5_n + k; p = p + k; n = n - k;
        if (s5_n < 128) return;
        cx_sha512(b, s5_st, s5_buf, 1);
        s5_n = 0;
    }
    k = n / 128;
    if (k) cx_sha512(b, s5_st, p, k);
    p = p + k * 128; n = n - k * 128;
    if (n) { memcpy(s5_buf, p, n); s5_n = n; }
}
static void s5_end(int b, char *out) {
    char pad[256];
    int k, v, i;
    memset(pad, 0, 256);
    pad[0] = 128;
    k = s5_n < 112 ? 128 - s5_n : 256 - s5_n;
    v = s5_len;
    pad[k - 1] = (v << 3) & 255; pad[k - 2] = (v >> 5) & 255; pad[k - 3] = (v >> 13) & 255;
    pad[k - 4] = (v >> 21) & 255; pad[k - 5] = (v >> 29) & 7;
    v = s5_len;
    s5_add(b, pad, k);
    s5_len = v;
    i = 0;
    while (i < 8) { k = 0; while (k < 8) { out[8 * i + k] = s5_st[8 * i + 7 - k]; ++k; } ++i; }
}
static char ED_L[32] = {
    0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10 };
static void mod_l(char *h, char *o) {
    int r[17], l[17], i, k, c, t, ge;
    k = 0;
    while (k < 16) { l[k] = (ED_L[2 * k] & 255) | ((ED_L[2 * k + 1] & 255) << 8); r[k] = 0; ++k; }
    l[16] = 0; r[16] = 0;
    i = 511;
    while (i >= 0) {
        c = (h[i >> 3] >> (i & 7)) & 1;
        k = 0;
        while (k < 17) { t = (r[k] << 1) | c; c = (t >> 16) & 1; r[k] = t & 65535; ++k; }
        ge = 1;
        k = 16;
        while (k >= 0) { if (r[k] != l[k]) { ge = r[k] > l[k]; break; } --k; }
        if (ge) {
            c = 0;
            k = 0;
            while (k < 17) { t = r[k] - l[k] - c; c = t < 0; r[k] = t & 65535; ++k; }
        }
        --i;
    }
    k = 0;
    while (k < 16) { o[2 * k] = r[k] & 255; o[2 * k + 1] = (r[k] >> 8) & 255; ++k; }
}
static int hexval(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 0 - 1;
}
static int unhex(char *s, char *o, int n) {
    int k, a, b;
    for (k = 0; k < n; k++) {
        if ((a = hexval(s[2 * k])) < 0 || (b = hexval(s[2 * k + 1])) < 0) return 0 - 1;
        o[k] = a * 16 + b;
    }
    return 0;
}
// the next word of *P (spaces, tabs) into W: its length, 0 at the line's end
static int word(char **pp, char *w, int max) {
    char *p;
    int n;
    p = *pp;
    while (*p == ' ' || *p == '\t' || *p == '\r') ++p;
    n = 0;
    while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') { if (n < max - 1) w[n++] = *p; ++p; }
    w[n] = 0;
    *pp = p;
    return n;
}
static char *next_line(char *p) { while (*p && *p != '\n') ++p; return *p ? p + 1 : p; }
// "ed25519 KEYID PUB" lines in TEXT: KEYID's key into A, 0; -1 none
static int key_in(char *text, char *keyid, char *a) {
    char *p, w[160];
    p = text;
    while (*p) {
        if (word(&p, w, 160) && !strcmp(w, "ed25519") && word(&p, w, 160) && !strcmp(w, keyid)
            && word(&p, w, 160) == 64 && unhex(w, a, 32) == 0) return 0;
        p = next_line(p);
    }
    return 0 - 1;
}
// a whole file into a buffer of its own: 0 none
static char *slurp(char *path, int *len) {
    FILE *f;
    char *b;
    int n, cap, k;
    if (!(f = fopen(path, "rb"))) return 0;
    cap = 4096; n = 0;
    b = malloc(cap + 1);
    while ((k = fread(b + n, 1, cap - n, f)) > 0) { n = n + k; if (n == cap) { cap = cap * 2; b = realloc(b, cap + 1); } }
    fclose(f);
    b[n] = 0;
    if (len) *len = n;
    return b;
}
// KEYID's key: the one UPDATE carries, or one in A:\NET\KEYS\*.PUB
static int find_key(char *keyid, char *a) {
    char *l, *p, *t, w[160], path[PATHW];
    if (key_in(UPD_KEY, keyid, a) == 0) return 0;
    if (!(l = slurp("A:\\NET\\KEYS\\c4dos.dir", 0))) return 0 - 1;
    p = l;
    while (*p) {
        if (word(&p, w, 160) > 4 && !strcasecmp(w + strlen(w) - 4, ".PUB")) {
            sprintf(path, "A:\\NET\\KEYS\\%s", w);
            if ((t = slurp(path, 0))) { if (key_in(t, keyid, a) == 0) { free(t); free(l); return 0; } free(t); }
        }
        p = next_line(p);
    }
    free(l);
    return 0 - 1;
}
// INDEX (index_buf) against SIG (sigline): 1 good, 0 bad (said why). REPO names it
static int sig_good(char *repo) {
    char *p, w[160], keyid[80], sig[64], a[32], h[64], hr[32], out[32];
    int b, k;
    p = sigline;
    if (!word(&p, w, 160) || strcmp(w, "ed25519") || !word(&p, keyid, 80) || word(&p, w, 160) != 128 || unhex(w, sig, 64) < 0) {
        printf("%s: %s: INDEX.sig is not \"ed25519 KEYID SIGNATURE\"\n", me, repo); return 0;
    }
    if (find_key(keyid, a) < 0) { printf("%s: %s: is signed by a key UPDATE has not: %s\n", me, repo, keyid); return 0; }
    if (!(b = cx_find())) { printf("%s: %s: cannot be checked: this machine has no crypto accelerators (cx_ed25519_check), and an update is never taken unchecked\n", me, repo); return 0; }
    k = 31;
    while (k >= 0 && (sig[32 + k] & 255) == (ED_L[k] & 255)) --k;
    if (k < 0 || (sig[32 + k] & 255) > (ED_L[k] & 255)) { printf("%s: %s: INDEX.sig is not a valid signature\n", me, repo); return 0; }
    s5_init();
    s5_add(b, sig, 32);
    s5_add(b, a, 32);
    s5_add(b, index_buf, index_len);
    s5_end(b, h);
    mod_l(h, hr);
    if (cx_ed25519_check(b, out, sig + 32, hr, a) < 0 || memcmp(out, sig, 32)) {
        printf("%s: %s: INDEX's signature is wrong: the INDEX was changed, or not signed by that key\n", me, repo);
        return 0;
    }
    return 1;
}

// -------------------------------------------------------------- INDEX

// index_buf into the version and the files: 0, or -1 (said why)
static int parse_index(char *repo) {
    char *p, w[PATHW];
    int k;
    p = index_buf;
    ser[0] = 0;
    if (!strncmp(p, "serial:", 7)) { p = p + 7; word(&p, ser, 32); p = next_line(p); }
    if (!word(&p, w, PATHW) || strcmp(w, "c4dos") || !word(&p, w, PATHW) || sscanf(w, "%d.%d", &vmaj, &vmin) != 2
        || !word(&p, w, PATHW) || (vbits = atoi(w)) != (int)sizeof(int) * 8) {
        printf("%s: %s: its INDEX is not a C4DOS %d-bit system's\n", me, repo, (int)sizeof(int) * 8);
        return 0 - 1;
    }
    p = next_line(p);
    nf = 0;
    while (*p) {
        if (word(&p, w, PATHW) && !strcmp(w, "file")) {
            if (nf == MAXF || !word(&p, w, PATHW) || strstr(w, "..") || w[0] == '/') { printf("%s: %s: a bad line in INDEX\n", me, repo); return 0 - 1; }
            fpath[nf] = malloc(strlen(w) + 1);
            strcpy(fpath[nf], w);
            if (!word(&p, w, PATHW)) { printf("%s: %s: a bad line in INDEX\n", me, repo); return 0 - 1; }
            fsize[nf] = atoi(w);
            if (word(&p, w, PATHW) != 64 || unhex(w, fsha + nf * 32, 32) < 0) { printf("%s: %s: a bad line in INDEX\n", me, repo); return 0 - 1; }
            ++nf;
        }
        p = next_line(p);
    }
    return 0;
}
// the serials (plan-pkghistory.md H2): is S a serial, YYYYMMDDTHHMMSSZ
static int is_serial(char *s) {
    int k;
    if (strlen(s) != 16 || s[8] != 'T' || s[15] != 'Z') return 0;
    for (k = 0; k < 15; k++) if (k != 8 && (s[k] < '0' || s[k] > '9')) return 0;
    return 1;
}
// the serial kept for URL into SEEN, "" none
static void serial_seen(char *url, char *seen) {
    char path[PATHW], *b, *p, s[32], w[URLW];
    seen[0] = 0;
    if (!(b = slurp(hpath(path, "SYSTEM", "SERIALS"), 0))) return;
    p = b;
    while (*p) {
        if (word(&p, s, 32) && is_serial(s) && word(&p, w, URLW) && !strcmp(w, url) && strcmp(s, seen) > 0) strcpy(seen, s);
        p = next_line(p);
    }
    free(b);
}
static void serial_keep(char *url, char *serial) {
    char path[PATHW], *b, *p, s[32], w[URLW];
    FILE *f;
    b = slurp(hpath(path, "SYSTEM", "SERIALS"), 0);
    mkdirs("SYSTEM", "SERIALS");
    if (!(f = fopen(path, "wb"))) { if (b) free(b); printf("%s: %s: cannot keep its INDEX's serial in %s\n", me, url, path); return; }
    if (b) {
        p = b;
        while (*p) {
            if (word(&p, s, 32) && word(&p, w, URLW) && strcmp(w, url)) fprintf(f, "%s %s\n", s, w);
            p = next_line(p);
        }
        free(b);
    }
    fprintf(f, "%s %s\n", serial, url);
    fclose(f);
}
// INDEX's serial against the one kept for SOURCE: 1 taken, 0 refused (said why)
static int serial_ok(void) {
    char seen[32];
    serial_seen(source, seen);
    if (!ser[0]) {
        if (seen[0]) { printf("%s: %s: its INDEX has no serial, but one from %s was seen before: a replay, or a mirror behind\n", me, source, seen); return 0; }
        return 1;
    }
    if (!is_serial(ser)) { printf("%s: %s: its INDEX's serial is not a time YYYYMMDDTHHMMSSZ: %s\n", me, source, ser); return 0; }
    if (seen[0] && strcmp(ser, seen) < 0) { printf("%s: %s: its INDEX is older than one seen before (%s < %s): a replay, or a mirror behind\n", me, source, ser, seen); return 0; }
    return 1;
}

// --------------------------------------------------------------- HTTP

static char host[256], hpathq[URLW];
static int port, secure;
static struct dn_rd rd;
static int idle_ms = 30000;
static int dl() { return dn_now() + idle_ms; }
// SOURCE + NAME into host, port, path: 0, or -1
static int parse_url(char *name) {
    char u[URLW + PATHW], *h, *e, *c;
    int n;
    snprintf(u, sizeof u, "%s%s", source, name);
    secure = !strncasecmp(u, "https://", 8);
    if (!secure && strncasecmp(u, "http://", 7)) return 0 - 1;
    h = u + (secure ? 8 : 7);
    e = h;
    while (*e && *e != '/') ++e;
    c = h;
    while (c < e && *c != ':') ++c;
    n = c - h;
    if (n <= 0 || n >= (int)sizeof host) return 0 - 1;
    memcpy(host, h, n); host[n] = 0;
    port = secure ? 443 : 80;
    if (c < e) port = atoi(c + 1);
    snprintf(hpathq, URLW, "%s", *e ? e : "/");
    return 0;
}
static void hangup(int s) { if (tls) { tls_close(tls); tls_free(tls); tls = 0; } dn_close(s); }
// NAME from the repository: the connection, its body next in rd; its
// length in *len (-1 unknown). -1 having said why
static int get(char *name, int *len) {
    char line[LINE], a[16];
    int ip, s, n, status, k;
    if (parse_url(name) < 0) { printf("%s: %s: not an http:// or https:// URL\n", me, source); return 0 - 1; }
    if (!(ip = dn_resolve(host))) { printf("%s: %s: unknown host\n", me, host); return 0 - 1; }
    s = dn_connect(ip, port, idle_ms);
    if (s < 0) { printf("%s: %s port %d: %s\n", me, host, port, s == NET_REFUSED ? "refused" : s == NET_TIMEDOUT ? "timed out" : "no route"); return 0 - 1; }
    if (secure) {
        if (!cfg) cfg = tls_config_new();
        tlsdos_deadline(dl());
        if (!(tls = tls_client()) || tls_configure(tls, cfg) < 0 || tls_connect_socket(tls, s, host) < 0 || tls_handshake(tls) < 0) {
            printf("%s: %s\n", me, tls && tls_error(tls) ? tls_error(tls) : "tls: out of memory");
            hangup(s); return 0 - 1;
        }
    }
    k = port != (secure ? 443 : 80);
    n = snprintf(line, LINE, "GET %s HTTP/1.1\r\nHost: %s%s%s\r\nUser-Agent: c4dos-update/1\r\nConnection: close\r\n\r\n",
                 hpathq, host, k ? ":" : "", k ? (sprintf(a, "%d", port), a) : "");
    tlsdos_deadline(dl());
    if (tls ? tls_write(tls, line, n) != n : dn_send_all(s, line, n) < 0) { printf("%s: cannot send to %s\n", me, host); hangup(s); return 0 - 1; }
    dn_rd_init(&rd, s);
    if (tls) dn_rd_from(&rd, tlsdos_rx, tls);
    if (dn_rd_line(&rd, line, LINE, dl()) < 12 || strncmp(line, "HTTP/1.", 7)) { printf("%s: no HTTP answer from %s\n", me, host); hangup(s); return 0 - 1; }
    status = atoi(line + 9);
    *len = 0 - 1;
    while ((n = dn_rd_line(&rd, line, LINE, dl())) > 0)
        if (!strncasecmp(line, "Content-Length:", 15)) *len = atoi(line + 15);
    if (n < 0) { printf("%s: a bad HTTP header from %s\n", me, host); hangup(s); return 0 - 1; }
    if (status != 200) { printf("%s: %s%s: HTTP %d\n", me, source, name, status); hangup(s); return 0 - 1; }
    return s;
}
// NAME whole into a buffer (MAX bytes at most): 0, said why
static char *get_mem(char *name, int max, int *len) {
    char *b;
    int s, n, cl, t;
    if ((s = get(name, &cl)) < 0) return 0;
    b = malloc(max + 1);
    t = 0;
    n = 0;
    if (cl >= 0 && cl < max) max = cl;     // its length: read so far, not to a close that may be slow to come
    while (t < max && (n = dn_rd_read(&rd, b + t, max - t, dl())) > 0) t = t + n;
    hangup(s);
    // whole: Content-Length's bytes (a reset after them is no matter), or
    // with none, the connection's end
    if (cl >= 0 ? t != cl : n < 0) { free(b); printf("%s: %s%s: cut short\n", me, source, name); return 0; }
    b[t] = 0;
    *len = t;
    return b;
}

// ---------------------------------------------------------- the steps

static int home_of() {
    int h;
    if (!__c4dos_api || __c4dos_api[D_VERSION] < 9) { say("needs C4DOS 1.1", 0); return 0; }
    h = ((int (*)(void))__c4dos_api[D_HOME])();
    if (h < 0) { say("no home drive: an update is kept there (DEVICE=DRIVES.SYS HOME=B: in CONFIG.SYS)", 0); return 0; }
    home = 'A' + h;
    return 1;
}
static void read_source(void) {
    char path[PATHW], *b, *p;
    strcpy(source, DEFAULT_SOURCE);
    strcat(source, sizeof(int) == 8 ? "64/" : "32/");
    if ((b = slurp(hpath(path, "UPDATE.INI", 0), 0))) {
        p = b;
        while (*p) {
            if (!strncasecmp(p, "source=", 7)) { sscanf(p + 7, "%399s", source); break; }
            p = next_line(p);
        }
        free(b);
    }
    if (source[strlen(source) - 1] != '/') strcat(source, "/");
}
// INDEX and INDEX.sig from the repository, checked: 0, or -1 said why
static int fetch_index(void) {
    char *s;
    int n;
    if (!dn_open(me)) return 0 - 1;
    if (!(index_buf = get_mem("INDEX", 262144, &index_len))) return 0 - 1;
    if (!(s = get_mem("INDEX.sig", 399, &n))) { printf("%s: %s: has no INDEX.sig: an unsigned repository is refused\n", me, source); return 0 - 1; }
    strcpy(sigline, s);
    free(s);
    if (!sig_good(source) || parse_index(source) < 0 || !serial_ok()) return 0 - 1;
    return 0;
}
// which files differ from the running system's (A:\PATH, the overlay's
// where it is on): their count; their bytes into *bytes
static int compare(int b, int *bytes) {
    char p[PATHW], h[32];
    int k, n;
    n = 0; *bytes = 0;
    for (k = 0; k < nf; k++) {
        // the image: the running one is not a file DOS reads; always fetched unless staged the same
        if (!strncasecmp(fpath[k], "C4DOS", 5) && !strchr(fpath[k], '/')) hpath(p, "SYSTEM", fpath[k]);
        else apath(p, fpath[k]);
        fchanged[k] = sha_file(b, p, h) != fsize[k] || memcmp(h, fsha + k * 32, 32);
        if (fchanged[k]) { ++n; *bytes = *bytes + fsize[k]; }
    }
    return n;
}
static int newer(void) { return vmaj > __c4dos_api[D_VMAJ] || (vmaj == __c4dos_api[D_VMAJ] && vmin > __c4dos_api[D_VMIN]); }

static int cmd_check(int b) {
    int n, bytes, k;
    if (fetch_index() < 0) return 1;
    printf("%s: %s has C4DOS %d.%d (serial %s); this is %d.%d\n", me, source, vmaj, vmin, ser[0] ? ser : "none",
           __c4dos_api[D_VMAJ], __c4dos_api[D_VMIN]);
    if (!newer()) { say("nothing newer", 0); return 0; }
    n = compare(b, &bytes);
    printf("%s: %d of its %d files differ from this system's: %d bytes to fetch\n", me, n, nf, bytes);
    for (k = 0; k < nf; k++) if (fchanged[k]) printf("  %s\n", fpath[k]);
    return 0;
}

// HOME:\UPDATE's copy of file K: fetched (changed) or copied, then checked: 0, or -1
static int stage(int b, int k) {
    char dst[PATHW], srcp[PATHW], h[32], *buf;
    FILE *in, *out;
    int s, n, cl, t;
    mkdirs("UPDATE", fpath[k]);
    hpath(dst, "UPDATE", fpath[k]);
    if (!(out = fopen(dst, "wb"))) { printf("%s: cannot write %s\n", me, dst); return 0 - 1; }
    buf = malloc(CHUNK);
    t = 0;
    if (fchanged[k]) {
        if ((s = get(fpath[k], &cl)) < 0) { fclose(out); free(buf); return 0 - 1; }
        while ((cl < 0 || t < cl) && (n = dn_rd_read(&rd, buf, cl < 0 || cl - t > CHUNK ? CHUNK : cl - t, dl())) > 0) {
            if ((int)fwrite(buf, 1, n, out) != n) { t = 0 - 1; break; }
            t = t + n;
        }
        hangup(s);
    } else {
        apath(srcp, fpath[k]);
        if (!strncasecmp(fpath[k], "C4DOS", 5) && !strchr(fpath[k], '/')) hpath(srcp, "SYSTEM", fpath[k]);
        if ((in = fopen(srcp, "rb"))) {
            while ((n = fread(buf, 1, CHUNK, in)) > 0) { if ((int)fwrite(buf, 1, n, out) != n) { t = 0 - 1; break; } t = t + n; }
            fclose(in);
        }
    }
    free(buf);
    if (fclose(out) != 0) t = 0 - 1;
    if (t < 0) { printf("%s: cannot write %s (the home drive full?)\n", me, dst); return 0 - 1; }
    if (sha_file(b, dst, h) != fsize[k] || memcmp(h, fsha + k * 32, 32)) {
        printf("%s: %s: its SHA-256 is not INDEX's: refused, the system left as it was\n", me, fpath[k]);
        return 0 - 1;
    }
    return 0;
}
// the kept INDEX, INDEX.sig, VERSION and the files under HOME:\SUB gone
static void clear(char *sub, int keep_serials) {
    char path[PATHW], *b, *p, w[PATHW];
    if ((b = slurp(hpath(path, sub, "INDEX"), 0))) {
        p = b;
        while (*p) {
            if (word(&p, w, PATHW) && !strcmp(w, "file") && word(&p, w, PATHW)) remove(hpath(path, sub, w));
            p = next_line(p);
        }
        free(b);
    }
    remove(hpath(path, sub, "VERSION"));
    remove(hpath(path, sub, "INDEX"));
    remove(hpath(path, sub, "INDEX.SIG"));
    remove(hpath(path, sub, "SOURCE"));
    if (!keep_serials) remove(hpath(path, sub, "SERIALS"));
}
static int put_text(char *path, char *text, int n) {
    FILE *f;
    if (!(f = fopen(path, "wb"))) return 0 - 1;
    if ((int)fwrite(text, 1, n, f) != n) { fclose(f); return 0 - 1; }
    return fclose(f);
}
static int cmd_install(int b) {
    char path[PATHW], dst[PATHW], v[32];
    int n, bytes, k, t0;
    if (fetch_index() < 0) return 1;
    if (!newer()) {
        printf("%s: %s has C4DOS %d.%d, and this is %d.%d: nothing newer, nothing changed\n", me, source, vmaj, vmin,
               __c4dos_api[D_VMAJ], __c4dos_api[D_VMIN]);
        return vmaj == __c4dos_api[D_VMAJ] && vmin == __c4dos_api[D_VMIN] ? 0 : 1;
    }
    n = compare(b, &bytes);
    printf("%s: C4DOS %d.%d from %s: %d files to fetch (%d bytes), %d copied\n", me, vmaj, vmin, source, n, bytes, nf - n);
    t0 = dn_now();
    clear("UPDATE", 1);
    for (k = 0; k < nf; k++) if (stage(b, k) < 0) { clear("UPDATE", 1); return 1; }
    // all here and checked: HOME:\SYSTEM replaced. VERSION goes first and comes last
    clear("SYSTEM", 1);
    for (k = 0; k < nf; k++) {
        mkdirs("SYSTEM", fpath[k]);
        if (rename(hpath(path, "UPDATE", fpath[k]), hpath(dst, "SYSTEM", fpath[k])) < 0) {
            printf("%s: cannot move %s into place: the system is the drive's own until UPDATE runs again\n", me, fpath[k]);
            return 1;
        }
    }
    if (put_text(hpath(path, "SYSTEM", "INDEX"), index_buf, index_len) < 0 || put_text(hpath(path, "SYSTEM", "INDEX.SIG"), sigline, strlen(sigline)) < 0
        || put_text(hpath(path, "SYSTEM", "SOURCE"), source, strlen(source)) < 0) { say("cannot keep INDEX in ", hpath(path, "SYSTEM", 0)); return 1; }
    if (ser[0]) serial_keep(source, ser);
    n = sprintf(v, "%d.%d\r\n", vmaj, vmin);
    if (put_text(hpath(path, "SYSTEM", "VERSION"), v, n) < 0) { say("cannot write ", path); return 1; }
    printf("%s: C4DOS %d.%d is in %c:\\SYSTEM (%d s): it starts at the next boot\n", me, vmaj, vmin, home, (dn_now() - t0) / 1000);
    return 0;
}
// at boot (C4DOS's chain): the kept INDEX's signature, its version
// VERSION's, and every file's SHA-256, again. 0 good
static int cmd_boot(int b) {
    char path[PATHW], h[32], *s, v[32];
    int k, n;
    printf("%s: checking %c:\\SYSTEM\n", me, home);
    if (!(index_buf = slurp(hpath(path, "SYSTEM", "INDEX"), &index_len))) { say("no INDEX in ", path); return 1; }
    if (!(s = slurp(hpath(path, "SYSTEM", "INDEX.SIG"), &n)) || n > 399) { say("no INDEX.SIG in ", path); return 1; }
    strcpy(sigline, s);
    free(s);
    hpath(path, "SYSTEM", 0);
    if (!sig_good(path) || parse_index(path) < 0) return 1;
    if (!(s = slurp(hpath(path, "SYSTEM", "VERSION"), 0))) return 1;
    sprintf(v, "%d.%d", vmaj, vmin);
    k = strncmp(s, v, strlen(v));
    free(s);
    if (k) { printf("%s: VERSION is not INDEX's %s\n", me, v); return 1; }
    for (k = 0; k < nf; k++)
        if (sha_file(b, hpath(path, "SYSTEM", fpath[k]), h) != fsize[k] || memcmp(h, fsha + k * 32, 32)) {
            printf("%s: %s: not INDEX's (damaged, or changed since UPDATE checked it)\n", me, path);
            return 1;
        }
    printf("%s: C4DOS %d.%d, %d files, checked\n", me, vmaj, vmin, nf);
    return 0;
}
static int cmd_undo(void) {
    char path[PATHW];
    clear("SYSTEM", 1);
    clear("UPDATE", 1);
    printf("%s: %c:\\SYSTEM emptied (its serials kept): the drive's own system from the next boot\n", me, home);
    hpath(path, "SYSTEM", 0);
    return 0;
}
static int cmd_source(char *url) {
    char path[PATHW], t[URLW + 16];
    int n;
    if (strncasecmp(url, "http://", 7) && strncasecmp(url, "https://", 8)) { say("not an http:// or https:// URL: ", url); return 2; }
    n = sprintf(t, "source=%s\r\n", url);
    if (put_text(hpath(path, "UPDATE.INI", 0), t, n) < 0) { say("cannot write ", path); return 1; }
    printf("%s: the repository is %s from now on\n", me, url);
    return 0;
}

int main(int argc, char **argv) {
    int b, k;
    char *a;
    if (!home_of()) return 1;
    a = argc > 1 ? argv[1] : "";
    if (!strcasecmp(a, "/SOURCE") || !strcasecmp(a, "-source")) {
        if (argc > 2) return cmd_source(argv[2]);
        say("usage: UPDATE /SOURCE URL", 0);
        return 2;
    }
    if (!strcasecmp(a, "/UNDO")) return cmd_undo();
    // the check needs the accelerators: never taken unchecked
    if (!(b = cx_find())) { say("this machine has no crypto accelerators (cx_ed25519_check), so an update cannot be checked, and is not taken", 0); return 1; }
    if (!strcasecmp(a, "/BOOT")) return cmd_boot(b);
    read_source();
    for (k = 2; k < argc; k++) if (!strcasecmp(argv[k], "/W") && k + 1 < argc) idle_ms = atoi(argv[++k]) * 1000;
    if (!strcasecmp(a, "/CHECK")) return cmd_check(b);
    if (!a[0]) return cmd_install(b);
    printf("usage: UPDATE [/CHECK | /SOURCE URL | /UNDO]\n");
    return 2;
}
