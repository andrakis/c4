// fetch.c -- C4IX's HTTP client over http and https (fetch.h,
// docs/c4ix-tls.md): /bin/fetch and pkg link it with tls.c.
#include <errno.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/time.h>
#include "tls.h"
#include "fetch.h"

enum { LINEMAX = 8192, URLMAX = 8192, RBUF = 4096, HEADMAX = 100 };

struct fetch {
    int fd;
    struct tls *tls;
    int status;
    long length;                // Content-Length, -1 when none
    long left;                  // of the body (by length or chunk), -1 up to the close
    int chunked, chunkend, eof;
    char url[URLMAX];
    char info[160];
    unsigned char rb[RBUF];
    int rpos, rlen;
    int timeout;
};

// the parts of a URL
struct url {
    int https;
    char host[256];
    char port[8];
    char path[URLMAX];
};

static int failure;
static const char *refusal;
// one TLS configuration for the process: the anchors are read once
static struct tls_config *cfg;
static int cfg_insecure = -1, cfg_notime = -1;
static char cfg_ca[256];

int fetch_failure(void) { return failure; }
const char *fetch_refusal(void) { return refusal; }
int fetch_status(struct fetch *f) { return f->status; }
long fetch_length(struct fetch *f) { return f->length; }
const char *fetch_url(struct fetch *f) { return f->url; }
const char *fetch_tls_info(struct fetch *f) { return f->tls ? f->info : 0; }

static void *fail(int kind, char *err, int errlen, const char *a, const char *b) {
    failure = kind;
    if (err) snprintf(err, errlen, "%s%s", a, b ? b : "");
    return 0;
}

static int parse_url(const char *s, struct url *u) {
    const char *h, *e, *p;
    size_t n;

    memset(u, 0, sizeof *u);
    if (strncmp(s, "http://", 7) == 0) { h = s + 7; strcpy(u->port, "80"); }
    else if (strncmp(s, "https://", 8) == 0) { h = s + 8; u->https = 1; strcpy(u->port, "443"); }
    else return -1;
    e = h + strcspn(h, "/?#");
    p = memchr(h, ':', e - h);
    n = (p ? p : e) - h;
    if (n == 0 || n >= sizeof u->host) return -1;
    memcpy(u->host, h, n);
    if (p) {
        n = e - p - 1;
        if (n == 0 || n >= sizeof u->port) return -1;
        memcpy(u->port, p + 1, n);
    }
    if (*e == 0 || *e == '#') strcpy(u->path, "/");
    else {
        int at = *e == '?';             // "host?q" asks for "/?q"
        n = strcspn(e, "#");
        if (n + 2 >= sizeof u->path) return -1;
        if (at) u->path[0] = '/';
        memcpy(u->path + at, e, n);
    }
    return 0;
}

// ---------------------------------------------------------- transport

static ssize_t raw_read(struct fetch *f, void *buf, size_t len) {
    ssize_t n;
    if (f->tls) {
        n = tls_read(f->tls, buf, len);
        if (n == TLS_WANT_POLLIN || n == TLS_WANT_POLLOUT) { errno = ETIMEDOUT; return -1; }
        return n;
    }
    n = read(f->fd, buf, len);
    if (n < 0 && errno == EAGAIN) errno = ETIMEDOUT;
    return n;
}

static int raw_write(struct fetch *f, const char *buf, size_t len) {
    while (len > 0) {
        ssize_t n = f->tls ? tls_write(f->tls, buf, len) : write(f->fd, buf, len);
        if (n <= 0) return -1;
        buf += n;
        len -= n;
    }
    return 0;
}

// one buffered byte, -1 at the end or an error
static int getbyte(struct fetch *f) {
    if (f->rpos == f->rlen) {
        ssize_t n = raw_read(f, f->rb, RBUF);
        if (n <= 0) return -1;
        f->rpos = 0;
        f->rlen = n;
    }
    return f->rb[f->rpos++];
}

// a line without its CR LF: its length, or -1 (the end, or too long)
static int getline_(struct fetch *f, char *line, int max) {
    int n = 0, c;
    while ((c = getbyte(f)) >= 0) {
        if (c == '\n') {
            if (n > 0 && line[n - 1] == '\r') n--;
            line[n] = 0;
            return n;
        }
        if (n >= max - 1) return -1;
        line[n++] = c;
    }
    return -1;
}

static void disconnect(struct fetch *f) {
    if (f->tls) { tls_close(f->tls); tls_free(f->tls); f->tls = 0; }
    if (f->fd >= 0) { close(f->fd); f->fd = -1; }
}

static struct tls_config *config(const struct fetch_opts *o, char *err, int errlen) {
    const char *ca = o->ca_file ? o->ca_file : "";
    if (cfg && cfg_insecure == o->insecure && cfg_notime == o->notime && strcmp(cfg_ca, ca) == 0)
        return cfg;
    if (cfg) tls_config_free(cfg);
    cfg = tls_config_new();
    if (!cfg) return fail(FETCH_NET, err, errlen, "out of memory", 0);
    if (o->ca_file) tls_config_set_ca_file(cfg, o->ca_file);
    if (o->insecure) {
        tls_config_insecure_noverifycert(cfg);
        tls_config_insecure_noverifyname(cfg);
    }
    if (o->notime || o->insecure) tls_config_insecure_noverifytime(cfg);
    cfg_insecure = o->insecure;
    cfg_notime = o->notime;
    snprintf(cfg_ca, sizeof cfg_ca, "%s", ca);
    return cfg;
}

static int dial(struct fetch *f, struct url *u, const struct fetch_opts *o, char *err, int errlen) {
    struct addrinfo hints, *res, *ai;
    struct timeval tv;
    struct tls_config *c;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(u->host, u->port, &hints, &res) != 0) {
        fail(FETCH_NET, err, errlen, "can't find host ", u->host);
        return -1;
    }
    f->fd = -1;
    for (ai = res; ai; ai = ai->ai_next) {
        f->fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (f->fd < 0) continue;
        if (connect(f->fd, ai->ai_addr, ai->ai_addrlen) == 0) break;
        close(f->fd);
        f->fd = -1;
    }
    freeaddrinfo(res);
    if (f->fd < 0) {
        failure = FETCH_NET;
        snprintf(err, errlen, "can't connect to %s port %s: %s", u->host, u->port, strerror(errno));
        return -1;
    }
    tv.tv_sec = f->timeout;
    tv.tv_usec = 0;
    setsockopt(f->fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(f->fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    if (!u->https) return 0;

    if (!(c = config(o, err, errlen))) return -1;
    if (!(f->tls = tls_client()) || tls_configure(f->tls, c) < 0 ||
        tls_connect_socket(f->tls, f->fd, u->host) < 0 || tls_handshake(f->tls) < 0) {
        refusal = f->tls ? tls_cert_refusal(f->tls) : 0;
        failure = refusal ? FETCH_CERT : FETCH_NET;
        snprintf(err, errlen, "%s", f->tls && tls_error(f->tls) ? tls_error(f->tls) : "tls: out of memory");
        if (!refusal && f->tls && !tls_error(f->tls) && c && tls_config_error(c))
            snprintf(err, errlen, "%s", tls_config_error(c));
        disconnect(f);
        return -1;
    }
    snprintf(f->info, sizeof f->info, "%s %s %s%s", tls_conn_version(f->tls), tls_conn_cipher(f->tls),
             tls_peer_cert_hash(f->tls) ? tls_peer_cert_hash(f->tls) : "-",
             tls_conn_session_resumed(f->tls) ? " resumed" : "");
    return 0;
}

static int header_is(const char *line, const char *name) {
    size_t n = strlen(name);
    return strncasecmp(line, name, n) == 0 && line[n] == ':';
}

static const char *header_value(const char *line) {
    const char *v = strchr(line, ':') + 1;
    while (*v == ' ' || *v == '\t') v++;
    return v;
}

// LOC against the URL BASE, into OUT
static int resolve(const char *base, const char *loc, char *out, int max) {
    const char *p;
    int n;
    if (strncmp(loc, "http://", 7) == 0 || strncmp(loc, "https://", 8) == 0) n = snprintf(out, max, "%s", loc);
    else if (loc[0] == '/' && loc[1] == '/') {          // scheme-relative
        p = strchr(base, ':');
        n = snprintf(out, max, "%.*s:%s", (int)(p - base), base, loc);
    } else {
        p = strstr(base, "://") + 3;
        p += strcspn(p, "/?#");                         // the end of the host
        if (loc[0] == '/') n = snprintf(out, max, "%.*s%s", (int)(p - base), base, loc);
        else {
            const char *q = base + strcspn(base, "?#"), *slash = q;
            while (slash > p && slash[-1] != '/') slash--;
            if (slash == p) n = snprintf(out, max, "%.*s/%s", (int)(p - base), base, loc);
            else n = snprintf(out, max, "%.*s%s", (int)(slash - base), base, loc);
        }
    }
    return n > 0 && n < max ? 0 : -1;
}

struct fetch *fetch_open(const char *url, const struct fetch_opts *o, char *err, int errlen) {
    struct fetch *f;
    struct url u;
    char *line = 0, *location = 0;
    int redirects = 0, max = o->max_redirects == 0 ? 5 : o->max_redirects < 0 ? 0 : o->max_redirects;
    int i, n;

    failure = FETCH_OK;
    refusal = 0;
    if (!(f = calloc(1, sizeof *f)) || !(line = malloc(LINEMAX)) || !(location = malloc(URLMAX))) {
        free(f); free(line);
        return fail(FETCH_NET, err, errlen, "out of memory", 0);
    }
    f->fd = -1;
    f->timeout = o->timeout > 0 ? o->timeout : 60;
    if (strlen(url) >= URLMAX) { fail(FETCH_USAGE, err, errlen, "URL too long", 0); goto bad; }
    strcpy(f->url, url);
    for (;;) {
        if (parse_url(f->url, &u) < 0) { fail(FETCH_USAGE, err, errlen, "not an http:// or https:// URL: ", f->url); goto bad; }
        if (dial(f, &u, o, err, errlen) < 0) goto bad;
        // the request
        n = snprintf(line, LINEMAX, "GET %s HTTP/1.1\r\nHost: %s%s%s\r\nUser-Agent: c4ix-fetch/1\r\n"
                     "Accept-Encoding: identity\r\nConnection: close\r\n", u.path, u.host,
                     strcmp(u.port, u.https ? "443" : "80") ? ":" : "", strcmp(u.port, u.https ? "443" : "80") ? u.port : "");
        for (i = 0; i < o->nheaders && n < LINEMAX - 4; i++)
            n += snprintf(line + n, LINEMAX - n, "%s\r\n", o->headers[i]);
        if (n >= LINEMAX - 3) { fail(FETCH_USAGE, err, errlen, "request too long", 0); goto bad; }
        strcpy(line + n, "\r\n");
        if (raw_write(f, line, n + 2) < 0) { fail(FETCH_NET, err, errlen, "can't send the request to ", u.host); goto bad; }
        // the answer's head
        if (getline_(f, line, LINEMAX) < 0 || strncmp(line, "HTTP/1.", 7) != 0 || strlen(line) < 12) {
            fail(FETCH_NET, err, errlen, "no HTTP answer from ", u.host);
            goto bad;
        }
        f->status = atoi(line + 9);
        f->length = -1;
        f->chunked = 0;
        location[0] = 0;
        for (i = 0;; i++) {
            if (i > HEADMAX || getline_(f, line, LINEMAX) < 0) { fail(FETCH_NET, err, errlen, "bad HTTP header from ", u.host); goto bad; }
            if (line[0] == 0) break;
            if (header_is(line, "Content-Length")) f->length = atol(header_value(line));
            else if (header_is(line, "Transfer-Encoding") && strstr(header_value(line), "chunked")) f->chunked = 1;
            else if (header_is(line, "Location")) snprintf(location, URLMAX, "%s", header_value(line));
        }
        if ((f->status == 301 || f->status == 302 || f->status == 303 || f->status == 307 || f->status == 308) && location[0]) {
            if (redirects++ >= max) { fail(FETCH_HTTP, err, errlen, "too many redirects, at ", f->url); goto bad; }
            disconnect(f);
            f->rpos = f->rlen = 0;
            if (resolve(f->url, location, line, LINEMAX) < 0 || strlen(line) >= URLMAX) {
                fail(FETCH_HTTP, err, errlen, "bad redirect: ", location);
                goto bad;
            }
            strcpy(f->url, line);
            continue;
        }
        break;
    }
    if ((f->status < 200 || f->status > 299) && !o->keep_errors) {
        failure = FETCH_HTTP;
        snprintf(err, errlen, "%s: HTTP %d", f->url, f->status);
        goto bad;
    }
    f->left = f->chunked ? 0 : f->length;
    free(line);
    free(location);
    return f;
bad:
    disconnect(f);
    free(f);
    free(line);
    free(location);
    return 0;
}

ssize_t fetch_read(struct fetch *f, void *buf, size_t len) {
    unsigned char *p = buf;
    size_t got = 0;

    if (f->eof) return 0;
    while (got < len) {
        size_t want;
        ssize_t n;
        if (f->chunked && f->left == 0) {
            char line[64];
            if (f->chunkend && getline_(f, line, sizeof line) < 0) { failure = FETCH_NET; return -1; }
            if (getline_(f, line, sizeof line) < 0) { failure = FETCH_NET; return -1; }
            f->left = strtol(line, 0, 16);
            f->chunkend = 1;
            if (f->left == 0) {        // the last chunk: its trailer lines, then done
                while (getline_(f, line, sizeof line) > 0) ;
                f->eof = 1;
                break;
            }
        }
        if (f->left == 0) { f->eof = 1; break; }
        want = len - got;
        if (f->left > 0 && (size_t)f->left < want) want = f->left;
        if (f->rpos < f->rlen) {
            n = f->rlen - f->rpos;
            if ((size_t)n > want) n = want;
            memcpy(p + got, f->rb + f->rpos, n);
            f->rpos += n;
        } else {
            n = raw_read(f, p + got, want);
            if (n < 0) { failure = FETCH_NET; return -1; }
            if (n == 0) {
                if (f->left > 0 || f->chunked) { failure = FETCH_NET; return -1; }   // cut short
                f->eof = 1;
                break;
            }
        }
        got += n;
        if (f->left > 0) f->left -= n;
        if (got > 0 && f->rpos == f->rlen && !f->chunked) break;   // hand over what came
    }
    return got;
}

void fetch_close(struct fetch *f) {
    if (!f) return;
    disconnect(f);
    free(f);
}
