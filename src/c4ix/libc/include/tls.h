// tls.h -- C4IX's TLS client (docs/c4ix-tls.md): OpenBSD libtls's API,
// the part a client needs, over BearSSL (third_party/bearssl).
//
// A client:
//     struct tls_config *c = tls_config_new();
//     struct tls *t = tls_client();
//     tls_configure(t, c);
//     if (tls_connect(t, "example.com", "443") < 0) puts(tls_error(t));
//     tls_write(t, req, len); n = tls_read(t, buf, sizeof buf);
//     tls_close(t); tls_free(t); tls_config_free(c);
//
// What is checked, always unless a tls_config_insecure_* turns it off:
//   - the chain, up to a root in /etc/ssl/certs/ca-certificates.crt (or
//     tls_config_set_ca_file's file), plus every /etc/ssl/certs/local/*.pem;
//   - the name: the host given to tls_connect, as a DNS name in the
//     certificate (wildcards in the leftmost label, RFC 6125);
//   - the dates, against the machine's date (clock_gettime). A machine with
//     no date, or one before TLS_DATE_FLOOR (the CA bundle's date), has
//     none: the connection is refused unless tls_config_insecure_noverifytime.
// TLS 1.2 only: ECDHE (X25519, P-256, P-384) with ChaCha20-Poly1305 or
// AES-GCM, server keys RSA or ECDSA. No client certificates.
//
// Random numbers come from getrandom(). /proc/random saying "none" refuses
// every connection; "weak" is used, with one warning on stderr.
//
// A second connection to a host this process connected to before resumes
// its session (no public-key work): tls_conn_session_resumed says so.
#ifndef C4IX_TLS_H
#define C4IX_TLS_H
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif

#include <stddef.h>
#include <sys/types.h>

#define TLS_API 20141031

#define TLS_PROTOCOL_TLSv1_2 (1 << 3)
#define TLS_PROTOCOLS_ALL TLS_PROTOCOL_TLSv1_2
#define TLS_PROTOCOLS_DEFAULT TLS_PROTOCOL_TLSv1_2

#define TLS_WANT_POLLIN  -2
#define TLS_WANT_POLLOUT -3

// the CA bundle (and libtls's name for it)
#ifdef TLS_C4DOS
#define TLS_CA_CERT_FILE "\\NET\\CACERTS.CRT"    // C4DOS (docs/c4dos-net.md)
#else
#define TLS_CA_CERT_FILE "/etc/ssl/certs/ca-certificates.crt"
#endif
#define TLS_CA_LOCAL_DIR "/etc/ssl/certs/local"

struct tls;
struct tls_config;

int tls_init(void);

struct tls_config *tls_config_new(void);
void tls_config_free(struct tls_config *c);
const char *tls_config_error(struct tls_config *c);
int tls_config_set_ca_file(struct tls_config *c, const char *path);
int tls_config_set_ca_mem(struct tls_config *c, const unsigned char *pem, size_t len);
int tls_config_set_protocols(struct tls_config *c, unsigned int protocols);
void tls_config_insecure_noverifycert(struct tls_config *c);
void tls_config_insecure_noverifyname(struct tls_config *c);
void tls_config_insecure_noverifytime(struct tls_config *c);
void tls_config_verify(struct tls_config *c);

struct tls *tls_client(void);
int tls_configure(struct tls *t, struct tls_config *c);
void tls_reset(struct tls *t);
void tls_free(struct tls *t);

int tls_connect(struct tls *t, const char *host, const char *port);
int tls_connect_servername(struct tls *t, const char *host, const char *port, const char *servername);
int tls_connect_socket(struct tls *t, int fd, const char *servername);
int tls_handshake(struct tls *t);
ssize_t tls_read(struct tls *t, void *buf, size_t len);
ssize_t tls_write(struct tls *t, const void *buf, size_t len);
int tls_close(struct tls *t);

const char *tls_error(struct tls *t);
const char *tls_conn_version(struct tls *t);
const char *tls_conn_cipher(struct tls *t);
int tls_conn_session_resumed(struct tls *t);
// "SHA256:" and 64 hex digits: the leaf certificate's SHA-256
const char *tls_peer_cert_hash(struct tls *t);

// C4IX's own: why the last connection's certificate was refused, as one
// word (expired, not-yet-valid, wrong-host, unknown-issuer, bad-signature,
// no-date, bad-certificate), or 0 when it wasn't
const char *tls_cert_refusal(struct tls *t);

// C4IX's own, for a program that runs BearSSL's engine itself (curl's
// vtls/bearssl.c, ports/curl): libtls's choices on a client context of the
// program's own, so that it has what tls_connect has -- C4IX's accelerated
// primitives, the roots read as tls_config says and decoded only when a
// certificate names one, the checks of the chain, the name and the dates,
// TLS 1.2 with libtls's suites, and X25519 first among the curves.
//   x = calloc(1, tls_c4_x509_size());   // kept as long as cc
//   if (tls_c4_client_setup(&cc, x, cfg, 0, buf, sizeof buf) < 0)
//       puts(tls_config_error(cfg));
//   ... the program's own settings (ALPN, a session) ...
//   br_ssl_client_reset(&cc, host, resume); tls_c4_client_started(&cc);
//   ... the engine run by the program ...
//   tls_c4_refusal(x, br_ssl_engine_last_error(&cc.eng));   // why, or 0
//   tls_c4_x509_free(x); free(x);
// FLAGS turn checks off for this context alone, as tls_config_insecure_*
// does for every one of its config's.
#define TLS_C4_NOVERIFYCERT 1
#define TLS_C4_NOVERIFYNAME 2
#define TLS_C4_NOVERIFYTIME 4
#ifdef BR_BEARSSL_H__
struct tls_c4_x509;
size_t tls_c4_x509_size(void);
int tls_c4_client_setup(br_ssl_client_context *cc, struct tls_c4_x509 *x, struct tls_config *c,
                        int flags, unsigned char *buf, size_t len);
void tls_c4_client_started(br_ssl_client_context *cc);
const char *tls_c4_refusal(struct tls_c4_x509 *x, int err);
void tls_c4_x509_free(struct tls_c4_x509 *x);
#endif

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
