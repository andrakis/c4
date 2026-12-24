// fetch.c -- FETCH: a URL's body, over HTTP/1.1 (plan-c4dos-net.md 3.6;
// C4IX's fetch, src/c4ix/tls/fetch.c, its http half, on NET.SYS).
//
//   FETCH [-o FILE] [-q] [-I] [-v] [-w S] [--ca FILE] URL
//
// URL: http://HOST[:PORT]/PATH, or https:// (N7): TLS 1.2 by C4IX's libtls
// over BearSSL (tls.c built with -D TLS_C4DOS, dostls.c), the server's
// certificate checked against \NET\CACERTS.CRT (--ca FILE: those in FILE)
// and the date, its name against the host's (HOSTS names a test's).
// The body to the console, or to FILE (-o: the RAM disk or the home
// drive). Redirects (301, 302, 303, 307, 308) are followed, five at most;
// a chunked body is put back together. -I says the status and headers
// instead; -q nothing but errors; -v how many bytes, how fast, and their
// POSIX cksum; -w S gives up after S seconds with nothing coming (30).
// Exits 0, 1 (the network, or HTTP's 4xx and 5xx), 2 on a usage error.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tls.h"
#include "dosnet.h"
#include "dosnetc.h"
#include "dostls.h"

enum { URLMAX = 512, LINEMAX = 2048, BUF = 4096, MAXREDIR = 5 };

static char url[URLMAX], host[256], path[URLMAX], line[LINEMAX], loc[URLMAX], buf[BUF];
static struct dn_rd rd;
static int quiet, verbose, idle, secure;
static struct tls *tls;
static struct tls_config *cfg;
static char *cafile;

// the connection's end: its TLS (close_notify sent), then the socket
static void hangup(int s) {
    if (tls) { tls_close(tls); tls_free(tls); tls = 0; }
    dn_close(s);
}
// the request over the connection, its TLS's if https: 0, or -1
static int send_all(int s, char *b, int n) {
    int k;
    if (!tls) return dn_send_all(s, b, n) < 0 ? 0 - 1 : 0;
    while (n > 0) {
        tlsdos_deadline(dn_now() + idle * 1000);
        if ((k = (int)tls_write(tls, b, n)) <= 0) return 0 - 1;
        b = b + k;
        n = n - k;
    }
    return 0;
}
// TLS over socket S to host: 0, or -1 having said why
static int tls_start(int s) {
    const char *why;
    if (!cfg) {
        if (!(cfg = tls_config_new())) { printf("FETCH: out of memory\n"); return 0 - 1; }
        if (cafile) tls_config_set_ca_file(cfg, cafile);
    }
    tlsdos_deadline(dn_now() + idle * 1000);
    if (!(tls = tls_client()) || tls_configure(tls, cfg) < 0 || tls_connect_socket(tls, s, host) < 0 || tls_handshake(tls) < 0) {
        why = tls ? tls_error(tls) : 0;
        if (!why && tls_config_error(cfg)) why = tls_config_error(cfg);
        printf("FETCH: %s\n", why ? why : "tls: out of memory");
        if (tls && tls_cert_refusal(tls)) printf("FETCH: the certificate refused: %s\n", tls_cert_refusal(tls));
        return 0 - 1;
    }
    if (verbose) fprintf(stderr, "FETCH: %s %s\n", tls_conn_version(tls), tls_conn_cipher(tls));
    return 0;
}

static int usage(void) {
    printf("usage: FETCH [-o FILE] [-q] [-I] [-v] [-w SECONDS] [--ca FILE] http[s]://HOST[:PORT]/PATH\n");
    return 2;
}

// URL into host, port and path; -1 not one we take
static int parse(char *u, int *port) {
    char *h, *e, *c;
    int n;
    secure = !strncasecmp(u, "https://", 8);
    if (!secure && strncasecmp(u, "http://", 7)) return -1;
    h = u + (secure ? 8 : 7);
    e = h;
    while (*e && *e != '/' && *e != '?' && *e != '#') ++e;
    c = h;
    while (c < e && *c != ':') ++c;
    n = c - h;
    if (n <= 0 || n >= (int)sizeof host) return -1;
    memcpy(host, h, n);
    host[n] = 0;
    *port = secure ? 443 : 80;
    if (c < e) { *port = atoi(c + 1); if (*port <= 0 || *port > 65535) return -1; }
    if (!*e || *e == '#') strcpy(path, "/");
    else {
        n = 0;
        if (*e == '?') path[n++] = '/';
        while (*e && *e != '#' && n < URLMAX - 1) path[n++] = *e++;
        path[n] = 0;
    }
    return 0;
}

// LOC against the URL in url, into url (C4IX's resolve)
static int follow(char *l) {
    char *p, *slash, *q;
    char nu[URLMAX];
    int n;
    if (!strncasecmp(l, "http://", 7) || !strncasecmp(l, "https://", 8)) n = snprintf(nu, URLMAX, "%s", l);
    else {
        p = strstr(url, "://") + 3;
        while (*p && *p != '/' && *p != '?' && *p != '#') ++p;        // the host's end
        if (l[0] == '/') n = snprintf(nu, URLMAX, "%.*s%s", (int)(p - url), url, l);
        else {
            q = url;
            while (*q && *q != '?' && *q != '#') ++q;
            slash = q;
            while (slash > p && slash[-1] != '/') --slash;
            if (slash == p) n = snprintf(nu, URLMAX, "%.*s/%s", (int)(p - url), url, l);
            else n = snprintf(nu, URLMAX, "%.*s%s", (int)(slash - url), url, l);
        }
    }
    if (n <= 0 || n >= URLMAX) return -1;
    strcpy(url, nu);
    return 0;
}

static int deadline(void) { return dn_now() + idle * 1000; }

int main(int argc, char **argv) {
    char *out, a[20];
    int k, port, ip, s, status, length, chunked, heads, redirects, n, left, got, t0, t, crc, last, chunks;
    FILE *f;

    out = 0; quiet = 0; verbose = 0; heads = 0; idle = 30;
    url[0] = 0;
    for (k = 1; k < argc; k++) {
        if ((!strcmp(argv[k], "-o") || !strcasecmp(argv[k], "/O")) && k + 1 < argc) out = argv[++k];
        else if (!strcmp(argv[k], "-q") || !strcasecmp(argv[k], "/Q")) quiet = 1;
        else if (!strcmp(argv[k], "-v") || !strcasecmp(argv[k], "/V")) verbose = 1;
        else if (!strcmp(argv[k], "-I") || !strcasecmp(argv[k], "/I")) heads = 1;
        else if ((!strcmp(argv[k], "-w") || !strcasecmp(argv[k], "/W")) && k + 1 < argc) idle = atoi(argv[++k]);
        else if ((!strcmp(argv[k], "--ca") || !strcasecmp(argv[k], "/CA")) && k + 1 < argc) cafile = argv[++k];
        else if (argv[k][0] == '-' || url[0]) return usage();
        else if (strlen(argv[k]) >= URLMAX) { printf("FETCH: URL too long\n"); return 2; }
        else strcpy(url, argv[k]);
    }
    if (!url[0] || idle < 1) return usage();
    if (!dn_open("FETCH")) return 1;

    for (redirects = 0;; redirects++) {
        if (parse(url, &port) < 0) { printf("FETCH: not an http:// or https:// URL: %s\n", url); return 2; }
        if (!(ip = dn_resolve(host))) { printf("FETCH: %s: unknown host\n", host); return 1; }
        s = dn_connect(ip, port, idle * 1000);
        if (s == NET_REFUSED) { printf("FETCH: %s port %d: refused\n", host, port); return 1; }
        if (s < 0) { printf("FETCH: %s port %d: %s\n", host, port, s == NET_TIMEDOUT ? "timed out" : "no route"); return 1; }
        if (secure && tls_start(s) < 0) { hangup(s); return 1; }
        k = port != (secure ? 443 : 80);
        n = snprintf(line, LINEMAX, "GET %s HTTP/1.1\r\nHost: %s%s%s\r\nUser-Agent: c4dos-fetch/1\r\n"
                     "Accept-Encoding: identity\r\nConnection: close\r\n\r\n",
                     path, host, k ? ":" : "", k ? (sprintf(a, "%d", port), a) : "");
        if (n >= LINEMAX || send_all(s, line, n) < 0) { printf("FETCH: cannot send the request\n"); hangup(s); return 1; }
        dn_rd_init(&rd, s);
        if (tls) dn_rd_from(&rd, tlsdos_rx, tls);
        if (dn_rd_line(&rd, line, LINEMAX, deadline()) < 12 || strncmp(line, "HTTP/1.", 7)) {
            printf("FETCH: no HTTP answer from %s\n", host); hangup(s); return 1;
        }
        status = atoi(line + 9);
        if (heads) printf("%s\n", line);
        length = -1; chunked = 0; loc[0] = 0;
        for (k = 0;; k++) {
            if (k > 100 || dn_rd_line(&rd, line, LINEMAX, deadline()) < 0) { printf("FETCH: bad HTTP header from %s\n", host); hangup(s); return 1; }
            if (!line[0]) break;
            if (heads) printf("%s\n", line);
            if (!strncasecmp(line, "Content-Length:", 15)) length = atoi(line + 15);
            else if (!strncasecmp(line, "Transfer-Encoding:", 18) && strstr(line, "chunked")) chunked = 1;
            else if (!strncasecmp(line, "Location:", 9)) { n = 9; while (line[n] == ' ') ++n; snprintf(loc, URLMAX, "%s", line + n); }
        }
        if ((status == 301 || status == 302 || status == 303 || status == 307 || status == 308) && loc[0] && !heads) {
            hangup(s);
            if (redirects >= MAXREDIR) { printf("FETCH: too many redirects, at %s\n", url); return 1; }
            if (follow(loc) < 0) { printf("FETCH: a bad redirect: %s\n", loc); return 1; }
            if (verbose) fprintf(stderr, "FETCH: %d, to %s\n", status, url);
            continue;
        }
        break;
    }
    if (heads) { hangup(s); return status >= 200 && status < 400 ? 0 : 1; }
    if (status < 200 || status > 299) { printf("FETCH: %s: HTTP %d\n", url, status); hangup(s); return 1; }

    f = 0;
    if (out && !(f = fopen(out, "wb"))) { printf("FETCH: cannot write %s (a RAM disk or a home drive: CONFIG.SYS)\n", out); hangup(s); return 1; }
    dn_cksum_init(&crc);
    t0 = dn_now();
    got = 0;
    left = chunked ? 0 : length;
    chunks = 0;
    while (1) {
        if (chunked && left == 0) {
            if (chunks++ && dn_rd_line(&rd, line, 64, deadline()) < 0) break;     // the CR LF after a chunk
            if (dn_rd_line(&rd, line, 64, deadline()) < 0) { printf("FETCH: the body was cut short\n"); break; }
            left = (int)strtol(line, 0, 16);
            if (left == 0) { while (dn_rd_line(&rd, line, LINEMAX, deadline()) > 0) ; break; }
        }
        if (left == 0) break;
        n = BUF;
        if (left > 0 && left < n) n = left;
        n = dn_rd_read(&rd, buf, n, deadline());
        if (n == NET_TIMEDOUT) { printf("FETCH: nothing for %d s; given up\n", idle); break; }
        if (n <= 0) { if (left > 0 || chunked) printf("FETCH: the body was cut short (%d bytes)\n", got); break; }
        dn_cksum_add(&crc, buf, n);
        if (f) fwrite(buf, 1, n, f);
        else if (!quiet) fwrite(buf, 1, n, stdout);
        got = got + n;
        if (left > 0) left = left - n;
    }
    last = dn_now();
    hangup(s);
    if (f) fclose(f);
    fflush(stdout);
    t = last - t0;
    if (verbose) fprintf(stderr, "FETCH: %d bytes in %d ms (%d KB/s), cksum %08x %d\n", got, t, t > 0 ? got / t : 0, dn_cksum_end(&crc, got), got);
    else if (f && !quiet) printf("FETCH: %d bytes to %s\n", got, out);
    return (length >= 0 && got != length) ? 1 : 0;
}
