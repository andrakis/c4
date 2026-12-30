// C4IX userland: sntp -- the date from the network (SNTP, RFC 4330;
// docs/c4ix-files.md, F2).
//
//   sntp [-s] [SERVER[:PORT]]   ask SERVER the time, and say it and how far
//                               this machine's date is from it; -s sets the
//                               date from it
//   sntp -t NTPSECONDS [-s]     as if a server had answered NTPSECONDS
//                               (NTP's seconds since 1900, mod 2^32): no
//                               network; a check of the date's arithmetic
//   sntp -b                     at boot (init runs it on a machine with a
//                               network): quietly, as -s, from /etc/ntp.conf's
//                               server, where the machine has no date or the
//                               conf says always; tried again for 30 s while
//                               the network comes up
//   sntp -p SECONDS [SERVER[:PORT]]
//                               as -s, quietly, now and then every SECONDS
//                               (10 to 86400), in a task of its own that goes
//                               on after this one (and the shell or the SSH
//                               session it ran from) ends: a clock that
//                               drifts, or lost the time a VM was saved, set
//                               right again (sntp -p 3600 in /etc/rc)
//   sntp -P SECONDS [SERVER[:PORT]]
//                               the same in this task, in the foreground
//
// SERVER is /etc/ntp.conf's "server NAME[:PORT]" line where there is one,
// else pool.ntp.org; the port 123. A line "always" in /etc/ntp.conf has -b
// set the date on a machine that has one too (its host's clock may be
// wrong: a PC's RTC kept in local time, a VM's that drifted). One request,
// SNTP's client mode, three tries of 2 s; the answer's time is taken half
// the round trip later than it says.

#include "c4ix_user.h"
#include "c4ix_net.h"

enum { NTP_PORT = 123, TRIES = 3, WAIT_MS = 2000, RETRY_MS = 2000, BOOT_MS = 30000, PERIOD_MIN = 10, PERIOD_MAX = 86400 };
// NTP counts from 1900: 2208988800 s before 1970. Unsigned, as sec is: the
// difference ntp_unix takes wraps at 32 bits (a long here would not, and
// at 64 bits went below 0 from 2036 on)
#define NTP_1970 0x83AA7E80u

// the Unix time of NTP's seconds SEC (RFC 4330 section 3). The difference,
// unsigned, counts on through NTP's era 1 (from 2036-02-07, SEC's top bit
// clear) to 2106. Held in a long it stays positive past 2038 at 64 bits,
// where an int made of it would take its sign from bit 31 (c4lc-design
// 14.27); at 32 bits the word is the clock's, which ends in 2038.
static long ntp_unix(unsigned sec) {
    long s;
    s = sec - NTP_1970;
    return s;
}

static char server[128];
static int always;

static unsigned be32(char *p) {
    return ((unsigned)(p[0] & 255) << 24) | ((p[1] & 255) << 16) | ((p[2] & 255) << 8) | (p[3] & 255);
}

// /etc/ntp.conf: "server NAME[:PORT]" and "always", a line each; # a comment
static void read_conf() {
    char buf[1024];
    char *p, *e, *w;
    int fd, n, k;
    ustrcpy(server, "pool.ntp.org");
    if ((fd = uopen("/etc/ntp.conf", O_RD)) < 0) return;
    n = uread(fd, buf, 1023);
    uclose(fd);
    if (n <= 0) return;
    buf[n] = 0;
    p = buf;
    while (*p) {
        e = p;
        while (*e && *e != 10) ++e;
        if (*e) *e++ = 0;
        while (*p == ' ' || *p == 9) ++p;
        if (!ustrncmp(p, "server", 6) && (p[6] == ' ' || p[6] == 9)) {
            w = p + 6;
            while (*w == ' ' || *w == 9) ++w;
            k = 0;
            while (w[k] && w[k] != ' ' && w[k] != 9 && w[k] != 13 && k < 127) { server[k] = w[k]; ++k; }
            if (k) server[k] = 0;
        } else if (!ustrncmp(p, "always", 6)) always = 1;
        p = e;
    }
}

// the calendar's text of S into OUT: "2026-12-13 05:12:33 UTC"
static void say_date(char *what, long s) {
    int f[7];
    ucivil(s, f);
    uprintf("%s%d-%02d-%02d %02d:%02d:%02d UTC", what, f[0], f[1], f[2], f[3], f[4], f[5]);
}

// one ask of the server (or, with T, NTPSECONDS GIVEN as its answer): said,
// or with SET the date set from it; QUIET says nothing of a failure.
// 0, or 1 when there was no answer (no network, no DNS, none in time) or
// the date could not be set
static int once(int t, unsigned given, int set, int quiet) {
    char pkt[48], name[128], ipt[20];
    unsigned sec, frac;
    long s, now;
    int port, ip, fd, n, t0, t1, rip, rport, ms, tries, k;
    long ts[2];
    int nms;
    if (t) {
        ustrcpy(name, "-t"); ip = 0;
        t0 = __time(); t1 = t0;
        sec = given; frac = 0;
    } else {
        port = NTP_PORT;
        k = 0;
        while (server[k] && server[k] != ':' && k < 127) { name[k] = server[k]; ++k; }
        name[k] = 0;
        if (server[k] == ':') port = uatoi(server + k + 1);
        if (!(ip = uresolve(name))) {
            if (!quiet) ufprintf(STDERR, "sntp: %s: cannot find it (no network, or no DNS)\n", name);
            return 1;
        }
        if ((fd = usocket(SOCK_UDP)) < 0 || ubind(fd, 0) < 0) {
            if (!quiet) ufprintf(STDERR, "sntp: no socket\n");
            return 1;
        }
        tries = 0;
        n = 0 - 1;
        while (tries < TRIES) {
            ++tries;
            memset(pkt, 0, 48);
            pkt[0] = 0x23;                       // no leap warning, version 4, a client
            // our transmit time, which the server sends back as its originate:
            // how its answer is known to be to this request
            t0 = __time();
            pkt[40] = t0 >> 24; pkt[41] = t0 >> 16; pkt[42] = t0 >> 8; pkt[43] = t0;
            pkt[44] = tries;
            if (usendto(fd, pkt, 48, ip, port) != 48) continue;
            while ((n = urecvfrom(fd, pkt, 48, &rip, &rport, t0 + WAIT_MS)) >= 0) {
                if (n == 48 && rip == ip && (pkt[0] & 7) == 4 && (pkt[1] & 255) != 0 &&
                    be32(pkt + 24) == ((unsigned)t0 & 0xffffffffu) && (pkt[28] & 255) == tries) break;
                n = 0 - 1;
            }
            if (n == 48) break;
        }
        uclose(fd);
        if (n != 48) {
            if (!quiet) ufprintf(STDERR, "sntp: %s (%s): no answer\n", name, uipstr(ip, ipt));
            return 1;
        }
        t1 = __time();
        // the server's transmit time, half the round trip on
        sec = be32(pkt + 40);
        frac = be32(pkt + 44);
    }
    s = ntp_unix(sec);
    ms = (int)(((frac >> 22) * 1000) >> 10) + (t1 - t0) / 2;
    s = s + ms / 1000;
    ms = ms % 1000;
    if (set) {
        ts[0] = s; ts[1] = ms * 1000000;
        if (uclockset(ts) < 0) { if (!quiet) ufprintf(STDERR, "sntp: the date could not be set\n"); return 1; }
        if (!quiet) { say_date("sntp: the date set from ", s); uprintf(" (%s, %s)\n", name, uipstr(ip, ipt)); }
        return 0;
    }
    say_date("sntp: ", s);
    uprintf(" from %s (%s), %d ms there and back\n", name, uipstr(ip, ipt), t1 - t0);
    if (uclock(0, ts) == 0) {
        now = ts[0]; nms = ts[1] / 1000000;
        uprintf("sntp: this machine's date is %d ms %s\n", (now - s) * 1000 + nms - ms >= 0 ? (now - s) * 1000 + nms - ms : (s - now) * 1000 + ms - nms,
                (now - s) * 1000 + nms - ms >= 0 ? "ahead" : "behind");
    } else uprintf("sntp: this machine has no date (sntp -s sets it)\n");
    return 0;
}

// the date set quietly, tried again every RETRY_MS while there is no answer
// (the network still coming up: DHCP's lease, a link), for UPTO_MS at most:
// 0 set, 1 not
static int set_soon(int upto_ms) {
    int t0;
    t0 = __time();
    while (1) {
        if (once(0, 0, 1, 1) == 0) return 0;
        if (__time() - t0 + RETRY_MS > upto_ms) return 1;
        umsleep(RETRY_MS);
    }
}

int main(int argc, char **argv) {
    char *av[8], *every;
    unsigned given;
    int a, set, boot, quiet, t;
    long ts[2];
    int period, fg, pid, k;
    set = 0; boot = 0; quiet = 0; t = 0; given = 0; period = 0; fg = 0; every = 0;
    a = 1;
    while (a < argc && argv[a][0] == '-') {
        if (!ustrcmp(argv[a], "-s")) set = 1;
        else if (!ustrcmp(argv[a], "-b")) { boot = 1; set = 1; quiet = 1; }
        else if (!ustrcmp(argv[a], "-t") && a + 1 < argc) { t = 1; given = (unsigned)uatoi(argv[++a]); }
        else if ((!ustrcmp(argv[a], "-p") || !ustrcmp(argv[a], "-P")) && a + 1 < argc &&
                 uatoi(argv[a + 1]) >= PERIOD_MIN && uatoi(argv[a + 1]) <= PERIOD_MAX) {
            fg = argv[a][1] == 'P'; every = argv[++a]; period = uatoi(every); set = 1;
        } else {
            ufprintf(STDERR, "usage: sntp [-s] [SERVER[:PORT]]\n       sntp -t NTPSECONDS [-s]\n       sntp -b\n"
                             "       sntp -p|-P SECONDS [SERVER[:PORT]]   (SECONDS %d to %d; -P in the foreground)\n", PERIOD_MIN, PERIOD_MAX);
            return 2;
        }
        ++a;
    }
    read_conf();
    if (a < argc) ustrcpy(server, argv[a]);
    if (set && !boot && !uroot("sntp", "set the date")) return 1;
    // at boot: only where there is no date, unless the conf says always; the
    // network may still be coming up, so a while of tries
    if (boot) {
        if (!always && uclock(0, ts) == 0) return 0;
        return set_soon(BOOT_MS);
    }
    // every PERIOD seconds, for as long as it runs (sntp -p 3600 & in /etc/rc):
    // a clock that drifts, or lost the time a VM was saved, set right again
    // within a period. A first try that finds no network goes on trying
    if (period && !fg) {
        // -p: the same with -P in a task of its own, which nobody waits for
        av[0] = "/bin/sntp"; av[1] = "-P"; av[2] = every; k = 3;
        if (a < argc) av[k++] = argv[a];
        av[k] = 0;
        if ((pid = spawn(av[0], k, av)) < 0) { ufprintf(STDERR, "sntp: cannot start /bin/sntp -P\n"); return 1; }
        uprintf("sntp: the date every %d s from %s, task %d\n", period, server, pid);
        return 0;
    }
    if (period) {
        set_soon(BOOT_MS);
        while (1) {
            umsleep(period * 1000);
            set_soon(BOOT_MS);
        }
    }
    return once(t, given, set, quiet);
}
