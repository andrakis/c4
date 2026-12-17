// randtest -- the date and the random numbers TLS needs (docs/c4ix-tls.md, TLS0):
// getrandom, getentropy, /dev/urandom and /dev/random, clock_gettime, time and
// gettimeofday. What it prints, line by line, is randtest.txt, on a machine
// with a world window (libjs, c4pc): every line says yes or a count.

#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
#include <sys/time.h>
#include <sys/random.h>

static char a[4096], b[4096], big[8192];

static char *yes(int v) { return v ? "yes" : "no"; }

// set bits among N bytes
static int bits(char *p, int n) {
    int k, c, x;
    c = 0;
    k = 0;
    while (k < n) {
        x = p[k] & 255;
        while (x) { c = c + (x & 1); x = x >> 1; }
        ++k;
    }
    return c;
}

int main() {
    int n, fd, c, r;
    struct timespec t0, t1, mono0, mono1;
    struct timeval tv;
    struct tm *tm;
    time_t now;

    memset(a, 0, sizeof(a));
    memset(b, 0, sizeof(b));
    printf("getrandom 32: %d\n", (int)getrandom(a, 32, 0));
    printf("getrandom 32 again: %d\n", (int)getrandom(b, 32, 0));
    printf("the two differ: %s\n", yes(memcmp(a, b, 32) != 0));
    printf("getrandom 4096: %d\n", (int)getrandom(a, 4096, 0));
    c = bits(a, 4096);
    // 16384 expected of 32768; 6 standard deviations is about 550
    printf("about half the bits set: %s\n", yes(c > 16384 - 600 && c < 16384 + 600));
    printf("getrandom 8192, two calls' worth: %d\n", (int)getrandom(big, 8192, GRND_NONBLOCK));
    printf("getrandom with a bad flag: %d %s\n", (int)getrandom(a, 8, 64), errno == EINVAL ? "EINVAL" : "?");
    printf("getentropy 256: %d\n", getentropy(a, 256));
    printf("getentropy 257: %d %s\n", getentropy(a, 257), errno == EIO ? "EIO" : "?");
    fd = open("/dev/urandom", O_RDONLY);
    n = fd >= 0 ? (int)read(fd, a, 64) : -1;
    printf("/dev/urandom 64: %d\n", n);
    r = fd >= 0 ? (int)read(fd, b, 64) : -1;
    printf("again, and they differ: %d %s\n", r, yes(memcmp(a, b, 64) != 0));
    // opened read-only, so a write to it is refused (-1): a descriptor must be open to write
    printf("a write to it: %d\n", fd >= 0 ? (int)write(fd, "x", 1) : -1);
    if (fd >= 0) close(fd);
    fd = open("/dev/random", O_RDONLY);
    printf("/dev/random 16: %d\n", fd >= 0 ? (int)read(fd, a, 16) : -1);
    if (fd >= 0) close(fd);
    fd = open("/dev/null", O_WRONLY);
    if (fd >= 0) close(fd);
    // Closed, they stay in /dev: files made now must not take their places
    // (they were freed while /dev listed them, and dropbearkey -t's key file
    // closed /tmp's list on itself; docs/c4ix-ssh.md)
    c = 0;
    n = 0;
    while (n < 4) {
        sprintf(big, "/tmp/randtest.%d", n);
        fd = open(big, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) { if (write(fd, "x", 1) == 1) ++c; close(fd); }
        ++n;
    }
    printf("four files made after: %d\n", c);
    fd = open("/dev/urandom", O_RDONLY);
    printf("/dev/urandom is still there: %d\n", fd >= 0 ? (int)read(fd, a, 16) : -1);
    if (fd >= 0) close(fd);
    fd = open("/dev/random", O_RDONLY);
    printf("and /dev/random: %d\n", fd >= 0 ? (int)read(fd, a, 16) : -1);
    if (fd >= 0) close(fd);
    fd = open("/dev/null", O_RDONLY);
    printf("and /dev/null, empty: %d\n", fd >= 0 ? (int)read(fd, a, 16) : -1);
    if (fd >= 0) close(fd);
    c = 0;
    n = 0;
    while (n < 4) { sprintf(big, "/tmp/randtest.%d", n); if (unlink(big) == 0) ++c; ++n; }
    printf("and the four files go: %d\n", c);

    printf("clock_gettime REALTIME: %d\n", clock_gettime(CLOCK_REALTIME, &t0));
    printf("after 2025-01-01: %s\n", yes(t0.tv_sec > 1735689600));
    printf("nanoseconds in range: %s\n", yes(t0.tv_nsec >= 0 && t0.tv_nsec < 1000000000));
    now = time(0);
    printf("time() is that date: %s\n", yes(now - t0.tv_sec >= 0 && now - t0.tv_sec <= 2));
    gettimeofday(&tv, 0);
    printf("gettimeofday is too: %s\n", yes(tv.tv_sec - t0.tv_sec >= 0 && tv.tv_sec - t0.tv_sec <= 2));
    tm = gmtime(&now);
    printf("gmtime's year after 2024: %s\n", yes(tm && tm->tm_year + 1900 > 2024));
    printf("clock_gettime MONOTONIC: %d\n", clock_gettime(CLOCK_MONOTONIC, &mono0));
    usleep(20000);
    clock_gettime(CLOCK_MONOTONIC, &mono1);
    printf("it goes forward: %s\n", yes(mono1.tv_sec * 1000 + mono1.tv_nsec / 1000000 > mono0.tv_sec * 1000 + mono0.tv_nsec / 1000000));
    clock_gettime(CLOCK_REALTIME, &t1);
    printf("so does the date: %s\n", yes(t1.tv_sec > t0.tv_sec || (t1.tv_sec == t0.tv_sec && t1.tv_nsec >= t0.tv_nsec)));
    printf("a bad clock: %d %s\n", clock_gettime(99, &t1), errno == EINVAL ? "EINVAL" : "?");
    printf("randtest: done\n");
    return 0;
}
