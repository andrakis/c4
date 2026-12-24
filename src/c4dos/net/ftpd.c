// ftpd.c -- FTPD: C4DOS's files over FTP, one session at a time
// (plan-c4dos-net.md 3.6; the user's D4: anonymous and read-only unless
// told otherwise). The server is ftpdcore.c, which grin's FTP Server window
// runs too; this is it at the prompt.
//
//   FTPD [-p PORT] [-w] [-u USER:PASS] [-n COUNT] [-v] [DIR]
//
// Serves DIR (the prompt's drive's root if not given; B: or B:\FTP name
// another) on PORT (21). Anyone may log in, as any name, and read; -u
// takes only USER with PASS. -w lets the client write: uploads (to where
// DOS writes, the RAM disk or the home drive), deletes, new folders. -n
// ends it after COUNT sessions (0, the default: it runs until the machine
// is switched off; grin's FTP Server window has a Stop). Passive mode
// only (PASV and EPSV), which works through NAT. -v says each command.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "dosnet.h"
#include "dosnetc.h"
#include "ftpdcore.h"

static void say(char *line) { printf("%s\n", line); }

static int usage(void) {
    printf("usage: FTPD [-p PORT] [-w] [-u USER:PASS] [-n COUNT] [-v] [DIR]\n");
    return 2;
}

int main(int argc, char **argv) {
    char *dir, *c, *user, *pass, a[20], n[12];
    int k, port, count, writable, verbose, v[NETI_WORDS];
    port = 21; count = 0; dir = 0; writable = 0; verbose = 0; user = 0; pass = 0;
    for (k = 1; k < argc; k++) {
        if (!strcmp(argv[k], "-p") && k + 1 < argc) port = atoi(argv[++k]);
        else if (!strcmp(argv[k], "-w") || !strcasecmp(argv[k], "/W")) writable = 1;
        else if (!strcmp(argv[k], "-v") || !strcasecmp(argv[k], "/V")) verbose = 1;
        else if (!strcmp(argv[k], "-n") && k + 1 < argc) count = atoi(argv[++k]);
        else if (!strcmp(argv[k], "-u") && k + 1 < argc) {
            user = argv[++k];
            if (!(c = strchr(user, ':'))) return usage();
            *c = 0;
            pass = c + 1;
        } else if (argv[k][0] == '-' || dir) return usage();
        else dir = argv[k];
    }
    if (port <= 0 || port > 65535 || count < 0) return usage();
    if (!dn_open("FTPD")) return 1;
    if (ftpd_start(port, dir, writable, user, pass, verbose, say) < 0) { printf("FTPD: cannot listen on port %d (taken?)\n", port); return 1; }
    dn_ifinfo(v, NETI_WORDS);
    sprintf(n, "%d", port);
    printf("FTPD: serving %s on ftp://%s%s%s/, %s, %s, passive mode\n", ftpd_root(), dn_ipstr(v[NETI_IP], a),
           port == 21 ? "" : ":", port == 21 ? "" : n,
           user ? "logins as the -u user only" : "anyone may log in (anonymous)", writable ? "uploads allowed" : "read-only");
    while (!count || ftpd_sessions() < count) {
        if (!ftpd_poll()) { dn_poll(); usleep(1000); }
    }
    ftpd_stop();
    return 0;
}
