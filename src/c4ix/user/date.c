// C4IX userland: date -- the date and time, in UTC (C4IX keeps no time zone)
//
//   date        Tue Dec  8 04:12:33 UTC 2026
//   date +%s    the seconds since 1970
//
// The date is the host's, through the machine's world window (docs/c4ix-tls.md,
// TLS0): libjs's page and node, c4pc-host, and the PC's clock on c4pc. A machine
// without one says so.

#include "c4ix_user.h"

static char *days[7] = { "Thu", "Fri", "Sat", "Sun", "Mon", "Tue", "Wed" };
static char *months[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };

int main(int argc, char **argv) {
    int ts[2], s, d, sec, z, era, doe, yoe, y, doy, mp, day, mon;

    if (argc > 2 || (argc == 2 && ustrcmp(argv[1], "+%s") && ustrcmp(argv[1], "-u"))) {
        ufprintf(STDERR, "usage: date [-u | +%%s]\n");
        return 1;
    }
    if (uclock(0, ts) < 0) { ufprintf(STDERR, "date: this machine has no date\n"); return 1; }
    s = ts[0];
    if (argc == 2 && !ustrcmp(argv[1], "+%s")) { uprintf("%d\n", s); return 0; }
    // seconds to the calendar (H. Hinnant's civil_from_days), unsigned
    // seconds to 2106
    d = (int)((unsigned)s / 86400);
    sec = (int)((unsigned)s % 86400);
    z = d + 719468;
    era = z / 146097;
    doe = z - era * 146097;
    yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    y = yoe + era * 400;
    doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    mp = (5 * doy + 2) / 153;
    day = doy - (153 * mp + 2) / 5 + 1;
    mon = mp < 10 ? mp + 3 : mp - 9;
    if (mon <= 2) ++y;
    uprintf("%s %s %2d %02d:%02d:%02d UTC %d\n", days[d % 7], months[mon - 1], day,
            sec / 3600, sec / 60 % 60, sec % 60, y);
    return 0;
}
