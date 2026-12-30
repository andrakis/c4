// C4IX userland: date -- the date and time, in UTC (C4IX keeps no time zone)
//
//   date             Tue Dec  8 04:12:33 UTC 2026
//   date +%s         the seconds since 1970
//   date -s DATE     the date set: "@SECS", "YYYY-MM-DD", "YYYY-MM-DD HH:MM[:SS]"
//                    (sntp sets it from the network: docs/c4ix-files.md, F2)
//
// The date is the host's, through the machine's world window (docs/c4ix-tls.md,
// TLS0): libjs's page and node, c4pc-host, and the PC's clock on c4pc. A machine
// without one says so.

#include "c4ix_user.h"

static char *days[7] = { "Thu", "Fri", "Sat", "Sun", "Mon", "Tue", "Wed" };
static char *months[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };

int main(int argc, char **argv) {
    long ts[2], s;
    int f[7];

    if (argc == 3 && !ustrcmp(argv[1], "-s")) {
        if ((s = uparsedate(argv[2])) < 0) { ufprintf(STDERR, "date: %s: not a date (@SECS, YYYY-MM-DD, YYYY-MM-DD HH:MM[:SS])\n", argv[2]); return 1; }
        ts[0] = s; ts[1] = 0;
        if (!uroot("date", "set the date")) return 1;
        if (uclockset(ts) < 0) { ufprintf(STDERR, "date: the date could not be set\n"); return 1; }
        argc = 1;
    }
    if (argc > 2 || (argc == 2 && ustrcmp(argv[1], "+%s") && ustrcmp(argv[1], "-u"))) {
        ufprintf(STDERR, "usage: date [-u | +%%s | -s DATE]\n");
        return 1;
    }
    if (uclock(0, ts) < 0) { ufprintf(STDERR, "date: this machine has no date\n"); return 1; }
    s = ts[0];
    if (argc == 2 && !ustrcmp(argv[1], "+%s")) { uprintf("%ld\n", s); return 0; }
    ucivil(s, f);
    uprintf("%s %s %2d %02d:%02d:%02d UTC %d\n", days[(f[6] + 3) % 7], months[f[1] - 1], f[2],
            f[3], f[4], f[5], f[0]);
    return 0;
}
