// C4IX userland: the names of users and groups, by number (plan-users.md
// U4): /etc/passwd and /etc/group, read once each. For ls -l, ps and top.
// Include after c4ix_user.h.
#ifndef C4IX_PW_H
#define C4IX_PW_H

enum { PW_TEXT = 4096, PW_NAME = 32 };
static char pw_text[2 * PW_TEXT];     // passwd's, then group's
static int pw_read[2];
static char pw_name[PW_NAME];

// the name of user ID (GROUP 0) or of group ID (1), or its number where
// neither file has one: in a buffer the next call uses again
static char *pw_nameof(int id, int group) {
    char *t, *p, *q;
    int k;
    t = pw_text + (group ? PW_TEXT : 0);
    if (!pw_read[group]) {
        pw_read[group] = 1;
        if (uslurp(group ? "/etc/group" : "/etc/passwd", t, PW_TEXT) < 0) t[0] = 0;
    }
    p = t;
    while (*p) {
        // NAME:PASSWORD:ID:...
        q = p;
        k = 0;
        while (*q && *q != 10 && k < 2) { if (*q == ':') ++k; ++q; }
        if (k == 2 && *q >= '0' && *q <= '9' && uatoi(q) == id) {
            k = 0;
            while (p[k] && p[k] != ':' && k < PW_NAME - 1) { pw_name[k] = p[k]; ++k; }
            pw_name[k] = 0;
            if (k) return pw_name;
        }
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    return id ? uitoa(id, pw_name) : "root";
}
#endif
