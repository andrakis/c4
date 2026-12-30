// fetch.h -- C4IX's HTTP client, for http:// and https:// (docs/c4ix-tls.md):
// /bin/fetch and pkg use it.
//
//     struct fetch_opts o = { 0 };
//     char err[200];
//     struct fetch *f = fetch_open("https://example.com/x", &o, err, sizeof err);
//     if (!f) { puts(err); ... }          // fetch_failure() says which kind
//     while ((n = fetch_read(f, buf, sizeof buf)) > 0) ...
//     fetch_close(f);
//
// HTTP/1.1 GET with "Connection: close": a body by Content-Length, chunked,
// or up to the close. Redirects (301, 302, 303, 307, 308) are followed to
// any host, up to max_redirects (5 when 0). A status other than 2xx is an
// error, FETCH_HTTP, unless keep_errors is set.
//
// https goes through tls.h: certificates are checked unless insecure, the
// dates unless notime. One TLS configuration is kept for the process, so
// the trust anchors are read once and a second connection to a host
// resumes the session.
#ifndef C4IX_FETCH_H
#define C4IX_FETCH_H
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif

#include <stddef.h>
#include <sys/types.h>

struct fetch_opts {
    int insecure;               // no certificate checks at all
    int notime;                 // no date checks (a machine with no date)
    const char *ca_file;        // trust only these roots (0: /etc/ssl/certs)
    int max_redirects;          // 0: 5; -1: none
    const char **headers;       // extra request lines, "Name: value"
    int nheaders;
    int keep_errors;            // a 4xx/5xx answer is returned, not an error
    int timeout;                // seconds a connect or read may wait (0: 60)
};

// what went wrong, for an exit status: fetch's 1, 2, 3
enum { FETCH_OK = 0, FETCH_NET = 1, FETCH_HTTP = 2, FETCH_CERT = 3, FETCH_USAGE = 4 };

struct fetch;

struct fetch *fetch_open(const char *url, const struct fetch_opts *o, char *err, int errlen);
ssize_t fetch_read(struct fetch *f, void *buf, size_t len);  // 0 at the end, -1 an error
void fetch_close(struct fetch *f);

int fetch_failure(void);            // the last fetch_open's FETCH_*, or fetch_read's
const char *fetch_refusal(void);    // the last certificate refusal (tls_cert_refusal), or 0
int fetch_status(struct fetch *f);  // the HTTP status
long fetch_length(struct fetch *f); // Content-Length, or -1
const char *fetch_url(struct fetch *f);     // after redirects
const char *fetch_tls_info(struct fetch *f); // "TLSv1.2 CIPHER SHA256:... [resumed]", or 0 for http

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
