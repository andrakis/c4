// pgwire.h -- a PostgreSQL client in a few hundred lines (plan-cepg P1):
// protocol 3.0 over TCP, trust, cleartext or MD5 authentication, the simple
// query protocol with values as text, and COPY ... FROM STDIN. cedb's -b pg
// path uses it; it needs no libpq, and is the same at either word size.
//
//   struct pgw c;  pgw_init(&c);
//   pgw_open(&c, "127.0.0.1", 5432, "cedb", "ce", "")   0, or -1 (c.err)
//   pgw_query(&c, "SELECT ...")                        0, or -1: rows in c.nr, fields in c.nf
//   pgw_val(&c, row, field)                            the value, NUL-ended; 0 for NULL
//   pgw_copyin(&c, "COPY t FROM STDIN"); pgw_copydata(&c, b, n) ...; pgw_copyend(&c)
//   pgw_copyfail(&c, "why")                          a COPY begun given up: -1, the server's error
//   pgw_close(&c)
//
// After a failure, c.fd is -1 if the connection ended (open it again), and
// still open if the server only refused the statement (ErrorResponse). The
// error is c.err: the server's severity, SQLSTATE and message, or ours.

struct pgw {
    int fd;                         // the connection, or -1
    char err[300];                  // the last error
    char tag[64];                   // the last CommandComplete's tag ("SELECT 5", "COPY 300")
    char *in; int inlen, inpos, incap;     // bytes read and not yet taken
    char *out; int outlen, outcap, lenat;  // a message being made; where its length goes
    int nf, nr;                     // the last result's fields and rows
    char *names; int namelen, namecap;     // its field names, NUL-ended, one after another
    int *cell; int cellcap;         // per row, nf: each value's offset in data, or -1 for NULL
    int *vlen;                      // ... and its length
    char *data; int dlen, dcap;     // the values, each NUL-ended
};

void pgw_init(struct pgw *c);
int pgw_open(struct pgw *c, char *host, int port, char *user, char *db, char *pass);
int pgw_query(struct pgw *c, char *sql);
char *pgw_val(struct pgw *c, int row, int field);
int pgw_len(struct pgw *c, int row, int field);
char *pgw_name(struct pgw *c, int field);
int pgw_copyin(struct pgw *c, char *sql);
int pgw_copydata(struct pgw *c, char *b, int n);
int pgw_copyend(struct pgw *c);
// a COPY begun given up (CopyFail, WHY the server's to say): -1, c.err the server's error, the
// connection still there and ready for a query (in a transaction, a ROLLBACK next)
int pgw_copyfail(struct pgw *c, char *why);
void pgw_close(struct pgw *c);
void pgw_free(struct pgw *c);
// S as a string literal, E'...', into OUT (MAX bytes): its length, or -1 if it will not fit
int pgw_quote(char *out, int max, char *s);
// a bytea's text value ("\x0a1b...") as its bytes, into OUT: how many, or -1 if it is not one
int pgw_unhex(char *hex, int n, char *out);
// MD5 of N bytes of S, as 32 hex digits and a NUL into OUT (33 bytes): MD5 authentication's
void pgw_md5hex(char *s, int n, char *out);
