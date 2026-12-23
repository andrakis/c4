// fetch -- download over http or https (docs/c4ix-tls.md)
//
//   fetch [-o FILE | -O] [-q] [-v] [-T] [-k] [--ca FILE] [-H 'Name: value'] [-r N] [-e FILE] URL...
//     -o FILE   write there (- for stdout; the default with one URL and no -O)
//     -O        write each URL to its last path part, as wget does
//     -q        no progress or summary lines
//     -v        say the TLS version, cipher, certificate and whether the
//               session was resumed
//     -T        don't check certificate dates (a machine with no date)
//     -k        don't check certificates at all: insecure, and said so
//     --ca FILE trust only the roots in FILE
//     -H LINE   one more request header
//     -r N      follow at most N redirects (5)
//     -t S      seconds a connect or read may wait (60)
//     -e FILE   the reason a URL failed, its line without "fetch: ", also
//               written to FILE (pkg reads it: docs/c4ix-packages.md)
//
// Exit status: 0 every URL fetched; 1 a network error; 2 an HTTP error
// (a status other than 2xx, or too many redirects); 3 a certificate
// refused; 4 a usage error. With several URLs, the worst of them.
// fetch --help says all this.
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "fetch.h"

enum { MAXH = 16, BUF = 16384 };

static int quiet, verbose;
static const char *errfile;

// a failure's reason: on stderr, and with -e into its file
static void oops(const char *msg) {
    FILE *e;
    fprintf(stderr, "fetch: %s\n", msg);
    if (errfile && (e = fopen(errfile, "w"))) { fprintf(e, "%s\n", msg); fclose(e); }
}

static void usage(void) {
    fprintf(stderr, "usage: fetch [-o FILE | -O] [-q] [-v] [-T] [-k] [--ca FILE] [-H 'Name: value'] [-r N] [-t S] [-e FILE] URL...\n");
    exit(FETCH_USAGE);
}

static void help(void) {
    printf("fetch -- download over http or https\n\n"
           "usage: fetch [options] URL...\n\n"
           "  -o FILE    write to FILE (- for the terminal, as one URL alone does)\n"
           "  -O         write each URL to its last path part\n"
           "  -q         no progress or summary lines\n"
           "  -v         say the TLS version, cipher and certificate\n"
           "  -H LINE    send one more header, as 'Name: value'\n"
           "  -r N       follow at most N redirects (5)\n"
           "  -t S       wait at most S seconds to connect or read (60)\n"
           "  --ca FILE  trust only the roots in FILE\n"
           "  -e FILE    also write a failure's reason to FILE\n"
           "  -T         don't check certificates' dates\n"
           "  -k         don't check certificates at all (insecure)\n\n");
    printf("An https server's certificate must lead to a root in\n"
           "/etc/ssl/certs/ca-certificates.crt or /etc/ssl/certs/local/*.pem, name the\n"
           "host and be in date. A machine with no date refuses: set it with sntp -s,\n"
           "or use -T.\n\n"
           "Exit status: 0 all fetched, 1 a network error, 2 an HTTP error,\n"
           "3 a certificate refused, 4 a usage error.\n");
    exit(0);
}

static long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000;
}

// the URL's last path part, for -O
static const char *basename_of(const char *url, char *out, int max) {
    const char *p = strstr(url, "://"), *e, *s;
    p = p ? p + 3 : url;
    p += strcspn(p, "/?#");
    e = p + strcspn(p, "?#");
    s = e;
    while (s > p && s[-1] != '/') s--;
    if (e - s <= 0 || e - s >= max) return "index.html";
    memcpy(out, s, e - s);
    out[e - s] = 0;
    return out;
}

static int get(const char *url, const char *outname, struct fetch_opts *o) {
    char err[300], name[256], *buf;
    struct fetch *f;
    int fd, tty = isatty(2) && !quiet;
    long total = 0, t0 = now_ms(), shown = 0, ms;
    ssize_t n;

    if (o->insecure) fprintf(stderr, "fetch: -k: the certificate is NOT checked: anyone on the path could be answering\n");
    if (!(f = fetch_open(url, o, err, sizeof err))) {
        int k = fetch_failure();
        oops(err);
        if (k == FETCH_CERT && fetch_refusal() && strcmp(fetch_refusal(), "no-date") == 0)
            fprintf(stderr, "fetch: set the date (sntp -s), or use -T to skip the date checks\n");
        return k ? k : FETCH_NET;
    }
    if (verbose && fetch_tls_info(f)) fprintf(stderr, "fetch: %s\n", fetch_tls_info(f));
    if (o->insecure && fetch_tls_info(f)) fprintf(stderr, "fetch: the server's certificate: %s\n", fetch_tls_info(f));
    if (!outname) outname = basename_of(fetch_url(f), name, sizeof name);
    if (strcmp(outname, "-") == 0) fd = 1;
    else if ((fd = open(outname, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0) {
        snprintf(err, sizeof err, "can't write %s: %s", outname, strerror(errno));
        oops(err);
        fetch_close(f);
        return FETCH_NET;
    }
    if (!(buf = malloc(BUF))) { fetch_close(f); return FETCH_NET; }
    while ((n = fetch_read(f, buf, BUF)) > 0) {
        char *p = buf;
        ssize_t left = n;
        while (left > 0) {
            ssize_t w = write(fd, p, left);
            if (w <= 0) {
                snprintf(err, sizeof err, "writing %s: %s", outname, strerror(errno));
                oops(err);
                free(buf); fetch_close(f);
                if (fd != 1) close(fd);
                return FETCH_NET;
            }
            p += w;
            left -= w;
        }
        total += n;
        if (tty && total - shown >= 65536) {
            shown = total;
            if (fetch_length(f) > 0) fprintf(stderr, "\r%s: %ld / %ld KB", outname, total / 1024, fetch_length(f) / 1024);
            else fprintf(stderr, "\r%s: %ld KB", outname, total / 1024);
        }
    }
    free(buf);
    if (fd != 1) close(fd);
    if (tty && shown) fprintf(stderr, "\n");
    if (n < 0) {
        snprintf(err, sizeof err, "%.200s: the connection failed after %ld bytes", fetch_url(f), total);
        oops(err);
        fetch_close(f);
        return FETCH_NET;
    }
    ms = now_ms() - t0;
    if (!quiet) fprintf(stderr, "fetch: %s: %ld bytes in %ld.%03ld s\n", fetch_url(f), total, ms / 1000, ms % 1000);
    fetch_close(f);
    return 0;
}

int main(int argc, char **argv) {
    struct fetch_opts o;
    const char *headers[MAXH], *out = 0;
    int i, worst = 0, autoname = 0, nurl = 0;

    memset(&o, 0, sizeof o);
    o.headers = headers;
    for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        char *a = argv[i];
        if (strcmp(a, "--") == 0) { i++; break; }
        if (strcmp(a, "--help") == 0) help();
        if (strcmp(a, "-o") == 0 && i + 1 < argc) out = argv[++i];
        else if (strcmp(a, "-O") == 0) autoname = 1;
        else if (strcmp(a, "-q") == 0) quiet = 1;
        else if (strcmp(a, "-v") == 0) verbose = 1;
        else if (strcmp(a, "-T") == 0) o.notime = 1;
        else if (strcmp(a, "-k") == 0) o.insecure = 1;
        else if (strcmp(a, "--ca") == 0 && i + 1 < argc) o.ca_file = argv[++i];
        else if (strcmp(a, "-H") == 0 && i + 1 < argc && o.nheaders < MAXH) headers[o.nheaders++] = argv[++i];
        else if (strcmp(a, "-r") == 0 && i + 1 < argc) { o.max_redirects = atoi(argv[++i]); if (o.max_redirects == 0) o.max_redirects = -1; }
        else if (strcmp(a, "-t") == 0 && i + 1 < argc) o.timeout = atoi(argv[++i]);
        else if (strcmp(a, "-e") == 0 && i + 1 < argc) errfile = argv[++i];
        else usage();
    }
    nurl = argc - i;
    if (nurl < 1 || (out && autoname) || (out && nurl > 1 && strcmp(out, "-") != 0)) usage();
    if (!out && !autoname && nurl == 1) out = "-";
    for (; i < argc; i++) {
        int r = get(argv[i], autoname ? 0 : out ? out : 0, &o);
        if (r > worst) worst = r;
    }
    return worst;
}
