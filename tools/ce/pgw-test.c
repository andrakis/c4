// pgw-test.c -- test-pgwire's driver: src/c4ix/ce/pgwire.c built on this host
// (pgw-host.h: POSIX under C4IX's names), asking tools/ce/fake-pg.mjs on PORT.
// It prints a line for each step: what, the result, fields, rows, the tag,
// the error, whether still connected; values as hex. tools/ce/pgwire-test.mjs
// runs it and checks every line.
//   cc -D PGW_HOST [-D PGW_ILP64] -I tools/ce -I src/c4ix/ce tools/ce/pgw-test.c
#include "pgw-host.h"
#ifdef PGW_ILP64
#define int long
#endif
#include "../../src/c4ix/ce/pgwire.c"

static struct pgw c;
static void step(char *what, int rc) {
    printf("%s\t%ld\t%ld\t%ld\t%s\t%s\t%ld\n", what, (long)rc, (long)c.nf, (long)c.nr, c.tag, c.err, (long)(c.fd >= 0));
}
// every value of the result: row, field, its bytes in hex or N (NULL), its length
static void vals() {
    int r, f, k, n;
    char *v;
    r = 0;
    while (r < c.nr) {
        f = 0;
        while (f < c.nf) {
            v = pgw_val(&c, r, f); n = pgw_len(&c, r, f);
            printf("val\t%ld\t%ld\t", (long)r, (long)f);
            if (!v) printf("N");
            else { k = 0; while (k < n) { printf("%02x", (unsigned)(v[k] & 255)); ++k; } }
            printf("\t%ld\n", (long)n);
            ++f;
        }
        ++r;
    }
}
// a sum of every value's bytes and their lengths (for big results)
static void sums(char *what) {
    long long s, len;
    int r, f, k, n;
    char *v;
    s = 0; len = 0;
    r = 0;
    while (r < c.nr) {
        f = 0;
        while (f < c.nf) {
            v = pgw_val(&c, r, f); n = pgw_len(&c, r, f);
            if (v) { k = 0; while (k < n) { s = (s * 31 + (v[k] & 255)) % 1000000007; ++k; } }
            len = len + n;
            ++f;
        }
        ++r;
    }
    printf("sum\t%s\t%lld\t%lld\n", what, s, len);
}

int main(int argc, char **argv) {
    int port, rc, n, k;
    char buf[300], big[70001], *names;
    if (argc < 2) return 2;
    port = atol(argv[1]);
    pgw_init(&c);
    step("open", pgw_open(&c, "127.0.0.1", port, "trust", "ce", ""));
    step("one", pgw_query(&c, "SELECT 1")); vals();
    printf("name\t%s\n", pgw_name(&c, 0));
    step("rows", pgw_query(&c, "SELECT rows")); vals();
    names = pgw_name(&c, 2);
    printf("name\t%s\t%s\n", pgw_name(&c, 1), names ? names : "?");
    step("bad", pgw_query(&c, "BAD"));
    step("again", pgw_query(&c, "SELECT 1")); vals();
    step("empty", pgw_query(&c, ""));
    step("two", pgw_query(&c, "SELECT two; SELECT 1")); vals();
    step("notice", pgw_query(&c, "SELECT notice")); vals();
    step("many", pgw_query(&c, "SELECT many")); sums("many");
    step("big", pgw_query(&c, "SELECT big")); sums("big");
    // COPY: three pieces of data, the last 70,000 bytes, then the server's copy of them read back
    step("copyin", pgw_copyin(&c, "COPY t FROM STDIN"));
    step("copydata1", pgw_copydata(&c, "1\tone\n", 6));
    step("copydata2", pgw_copydata(&c, "2\ttwo's \\N\n", 11));
    k = 0; while (k < 69999) { big[k] = 'a' + k % 26; ++k; } big[69999] = '\n';
    step("copydata3", pgw_copydata(&c, big, 70000));
    step("copyend", pgw_copyend(&c));
    step("copied", pgw_query(&c, "SELECT copy")); sums("copied");
    // a COPY given up in its middle (CopyFail): the server's error, and the connection still answers
    step("copyin2", pgw_copyin(&c, "COPY t FROM STDIN"));
    step("copydata4", pgw_copydata(&c, "3\tthree\n", 8));
    step("copyfail", pgw_copyfail(&c, "image 3 cannot be read"));
    step("afterfail", pgw_query(&c, "SELECT 1")); vals();
    step("notcopy", pgw_copyin(&c, "SELECT 1"));
    step("unasked", pgw_query(&c, "COPY u FROM STDIN"));
    step("after", pgw_query(&c, "SELECT 1")); vals();
    // quoting, bytea, MD5
    pgw_quote(buf, 300, "a'b\\c d"); printf("quote\t%s\n", buf);
    printf("quote-small\t%ld\n", (long)pgw_quote(buf, 6, "abcdef"));
    n = pgw_unhex("\\x00ff41", 8, buf); printf("unhex\t%ld\t%02x%02x%02x\n", (long)n, (unsigned)(buf[0] & 255), (unsigned)(buf[1] & 255), (unsigned)(buf[2] & 255));
    printf("unhex-bad\t%ld\t%ld\n", (long)pgw_unhex("\\xz1", 4, buf), (long)pgw_unhex("00ff", 4, buf));
    pgw_md5hex("", 0, buf); printf("md5\t\t%s\n", buf);
    pgw_md5hex("abc", 3, buf); printf("md5\tabc\t%s\n", buf);
    pgw_md5hex("message digest", 14, buf); printf("md5\tmessage digest\t%s\n", buf);
    pgw_md5hex(big, 1000, buf); printf("md5\tbig1000\t%s\n", buf);
    pgw_md5hex(big, 56, buf); printf("md5\tbig56\t%s\n", buf);
    pgw_md5hex(big, 64, buf); printf("md5\tbig64\t%s\n", buf);
    // answers not well made: the connection given up, said so
    step("badrow", pgw_query(&c, "SELECT badrow"));
    step("reopen1", pgw_open(&c, "127.0.0.1", port, "trust", "ce", ""));
    step("baddesc", pgw_query(&c, "SELECT baddesc"));
    step("reopen2", pgw_open(&c, "127.0.0.1", port, "trust", "ce", ""));
    // the connection dropped by the server: said, and a query then refused
    step("drop", pgw_query(&c, "DROP"));
    step("dropped", pgw_query(&c, "SELECT 1"));
    // a server that sends its answers a few bytes at a time
    step("chunky", pgw_open(&c, "127.0.0.1", port, "trust", "chunky", ""));
    step("chunkrows", pgw_query(&c, "SELECT rows")); vals();
    step("chunkmany", pgw_query(&c, "SELECT many")); sums("chunkmany");
    // the other authentications
    step("md5ok", pgw_open(&c, "127.0.0.1", port, "md5u", "ce", "secret"));
    step("md5q", pgw_query(&c, "SELECT 1"));
    step("md5bad", pgw_open(&c, "127.0.0.1", port, "md5u", "ce", "wrong"));
    step("clear", pgw_open(&c, "127.0.0.1", port, "clear", "ce", "pw"));
    step("scram", pgw_open(&c, "127.0.0.1", port, "scram", "ce", "x"));
    step("refused", pgw_open(&c, "127.0.0.1", 1, "trust", "ce", ""));
    step("nohost", pgw_open(&c, "no.such.host", port, "trust", "ce", ""));
    rc = pgw_open(&c, "localhost", port, "trust", "ce", "");
    step("localhost", rc);
    pgw_free(&c);
    step("freed", 0);
    return 0;
}
