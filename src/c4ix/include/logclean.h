// logclean.h -- a console's bytes as a log to read: Machines' Log tab and
// hvweb's /api/log show a machine's console as the hypervisor keeps it
// (C_LOG: its last 16 KB, raw, as `vm ssh` and attach replay it into a
// terminal, where its control codes are wanted). Shown as text they were
// not: tdoom's colours and cursor moves came out as "[38;5;235m[48;5;234m"
// and its UTF-8 half blocks as Latin-1 pairs (2026-12-27). So, before it is
// shown, the text is cleaned where it lies:
//   - ESC sequences go: CSI (ESC [ ... a letter), OSC (ESC ] ... BEL or
//     ESC \), a character set's (ESC ( B) and the rest of ESC and a byte
//   - a program's own screen is not a log: what is printed between its
//     going to the alternate screen (CSI ?1049h, ?1047h, ?47h) or hiding the
//     cursor (?25l), as full-screen programs do, and its coming back
//     (?1049l, ?1047l, ?47l, ?25h, or ESC c) becomes one line saying so
//   - CR alone takes the line back to its start (a progress line, its last
//     state kept); backspace takes a character back; other control bytes go
//   - UTF-8 becomes Latin-1 where Latin-1 has the character (both readers
//     show Latin-1: the desktop's font, hvweb's \u00XX), box drawing +, -
//     and |, blocks and shades #, anything else ?; a byte that is not UTF-8
//     is ? too
// Static, in one header for the desktop (machines.c), hvweb.c and the
// test (src/c4pc/tests/test-logclean.c).
#ifndef LOGCLEAN_H
#define LOGCLEAN_H

static char LC_FULL[] = "[a full-screen program ran here: its screen is Console's]";

// CSI's parameters P (N bytes) and its final byte FIN: 1 into a program's
// own screen, 2 out of it, 0 neither
static int lc_switch(char *p, int n, int fin) {
    int k, m;
    char *w;
    if (n < 3 || p[0] != '?' || (fin != 'h' && fin != 'l')) return 0;
    k = 0;
    while (k < 4) {
        w = k == 0 ? "?1049" : k == 1 ? "?1047" : k == 2 ? "?47" : "?25";
        m = 0;
        while (w[m] && m < n && p[m] == w[m]) ++m;
        if (!w[m] && m == n) return k == 3 ? (fin == 'l' ? 1 : 2) : (fin == 'h' ? 1 : 2);
        ++k;
    }
    return 0;
}
// the line saying a program had the screen, at *W, if the room the bytes
// read have left (up to R) holds it; else a newline. LINE: the line's start
static unsigned char *lc_mark(unsigned char *w, unsigned char *r, unsigned char *line) {
    int n, k;
    n = 0; while (LC_FULL[n]) ++n;
    if (r - w >= n + 2) {
        if (w > line) *w++ = 10;
        k = 0; while (k < n) { *w++ = LC_FULL[k]; ++k; }
        *w++ = 10;
    } else if (r > w && w > line) *w++ = 10;
    return w;
}
// code point CP as one Latin-1 byte
static int lc_latin1(int cp) {
    if (cp < 256) return cp;
    if (cp == 0x2500 || cp == 0x2501 || cp == 0x2550 || cp == 0x2504 || cp == 0x2508) return '-';
    if (cp == 0x2502 || cp == 0x2503 || cp == 0x2551 || cp == 0x2506 || cp == 0x250a) return '|';
    if (cp >= 0x2500 && cp < 0x2580) return '+';
    if (cp >= 0x2580 && cp < 0x25a0) return '#';
    if (cp == 0x2018 || cp == 0x2019) return 39;
    if (cp == 0x201c || cp == 0x201d) return '"';
    if (cp == 0x2013 || cp == 0x2014) return '-';
    if (cp == 0x2022) return 0xb7;
    if (cp == 0x2026) return '.';
    return '?';
}
// the text at S (NUL-ended) cleaned where it lies: its new length
static int logclean(char *s) {
    unsigned char *r, *w, *line, *q;
    int c, full, need, cp, k;
    r = (unsigned char *)s; w = r; line = r; full = 0;
    while (*r) {
        c = *r;
        if (c == 27) {
            if (!r[1]) break;
            if (r[1] == '[') {
                q = r + 2;
                while (*q && (*q < 0x40 || *q > 0x7e)) ++q;
                if (!*q) break;                       // cut off by the ring's end
                k = lc_switch((char *)r + 2, (int)(q - r - 2), *q);
                r = q + 1;
                if (k == 1 && !full) full = 1;
                else if (k == 2 && full) { full = 0; w = lc_mark(w, r, line); line = w; }
                continue;
            }
            if (r[1] == ']') {
                q = r + 2;
                while (*q && *q != 7 && !(*q == 27 && q[1] == 92)) ++q;
                if (!*q) break;
                r = *q == 7 ? q + 1 : q + 2;
                continue;
            }
            if (r[1] == '(' || r[1] == ')' || r[1] == '*' || r[1] == '+' || r[1] == '#') {
                if (!r[2]) break;
                r = r + 3;
                continue;
            }
            if (r[1] == 'c' && full) { full = 0; r = r + 2; w = lc_mark(w, r, line); line = w; continue; }
            r = r + 2;
            continue;
        }
        if (full) { ++r; continue; }                 // the program's drawing: not a log's
        if (c == 10) { *w++ = 10; ++r; line = w; continue; }
        if (c == 13) { ++r; if (*r != 10) w = line; continue; }
        if (c == 8) { if (w > line) --w; ++r; continue; }
        if (c == 9) { *w++ = 9; ++r; continue; }
        if (c < 32 || c == 127) { ++r; continue; }
        if (c < 128) { *w++ = (unsigned char)c; ++r; continue; }
        need = c >= 0xc2 && c <= 0xdf ? 1 : c >= 0xe0 && c <= 0xef ? 2 : c >= 0xf0 && c <= 0xf4 ? 3 : 0;
        cp = need == 1 ? c & 31 : need == 2 ? c & 15 : c & 7;
        k = 1;
        while (k <= need && r[k] >= 0x80 && r[k] <= 0xbf) { cp = cp * 64 + (r[k] & 63); ++k; }
        if (!need || k <= need) { *w++ = '?'; ++r; continue; }
        *w++ = (unsigned char)lc_latin1(cp);
        r = r + need + 1;
    }
    if (full) w = lc_mark(w, r, line);
    *w = 0;
    return (int)(w - (unsigned char *)s);
}
#endif
