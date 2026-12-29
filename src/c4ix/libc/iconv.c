// libiconv: iconv_open, iconv and iconv_close (iconv.h), for glib, Midnight
// Commander and vim. The encodings are UTF-8, ASCII, UTF-16, UTF-32 (UCS-4),
// UCS-2 and wchar_t's, and the 8-bit code pages musl has (Latin-1 to
// ISO-8859-16, the Windows ones, KOI8, 437, 850, 866 ...), from its tables:
// musl/codepages.h and musl/legacychars.h (musl/README). Not musl's CJK
// tables, 390 KB of source. A library of its own, compiled -conforming (the
// tables are octal escapes).
//
// It answers as glibc's does, which its callers expect: a character TO has
// not stops it with EILSEQ (musl writes '*' and goes on), so that
// g_convert_with_fallback can put its own in; with //TRANSLIT after TO's
// name it is a '?', counted in the result, and //IGNORE drops it. "UTF-16"
// and "UTF-32" read a byte order mark, and write one, then little-endian.
#include <iconv.h>
#include <errno.h>
#include <string.h>
#include <stdlib.h>

enum { E_UTF8 = 200, E_ASCII, E_WCHAR, E_16BE, E_16LE, E_32BE, E_32LE, E_2BE, E_2LE, E_16, E_32 };

// The names of those that are not tables, without '-', '_' and the like
// (name_is). A code page's entry is musl's: its names, an empty one, how many
// fours of its first characters are Unicode's own, then five bytes for each
// four of the rest, 10 bits a character, indices into legacy_chars past 255
static const struct { char *name; int e; } named[] = {
    "utf8", E_UTF8, "ascii", E_ASCII, "usascii", E_ASCII, "ansix341968", E_ASCII, "iso646us", E_ASCII, "646", E_ASCII,
    "c", E_ASCII, "posix", E_ASCII,
    "wchart", E_WCHAR, "utf16be", E_16BE, "utf16le", E_16LE, "utf16", E_16,
    "utf32be", E_32BE, "utf32le", E_32LE, "utf32", E_32, "ucs4be", E_32BE, "ucs4le", E_32LE, "ucs4", E_32BE,
    "ucs2be", E_2BE, "ucs2le", E_2LE, "ucs2", E_2LE, "iso10646ucs2", E_2LE, "iso10646ucs4", E_32BE,
    0, 0
};
static const unsigned char pages[] =
#include "musl/codepages.h"
;
static const unsigned short legacy_chars[] = {
#include "musl/legacychars.h"
};

struct cd {
    int from, to;               // E_*, or an index into pages of a code page's table
    int from0;                  // FROM as opened: E_16 and E_32 become what their mark says
    int bom;                    // TO's byte order mark is still to write
    int other;                  // //TRANSLIT 1, //IGNORE 2
};

// NAME, up to its end or a '/', is S: letters and digits only, in any case
static int name_is(char *name, char *s) {
    int c;
    while (1) {
        c = *name & 255;
        if (c >= 'A' && c <= 'Z') c = c + 32;
        if (c == '/') c = 0;
        if (c && !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) { ++name; continue; }
        if (c != (*s & 255)) return 0;
        if (!c) return 1;
        ++name;
        ++s;
    }
}

static int find_enc(char *name) {
    unsigned char *s;
    int i, hit;
    if (!*name || *name == '/') return E_ASCII;       // the locale's, C's
    i = 0;
    while (named[i].name) {
        if (name_is(name, named[i].name)) return named[i].e;
        ++i;
    }
    s = (unsigned char *)pages;
    while (*s) {
        hit = 0;
        while (*s) {
            if (name_is(name, (char *)s)) hit = 1;
            s = s + strlen((char *)s) + 1;
        }
        ++s;                                          // its count of fours
        if (hit) return 1000 + (int)(s - (unsigned char *)pages);
        s = s + 1 + (64 - *s) * 5;
    }
    return -1;
}

iconv_t iconv_open(char *to, char *from) {
    struct cd *d;
    int t, f;
    char *o;
    if ((t = find_enc(to)) < 0 || (f = find_enc(from)) < 0) { errno = EINVAL; return (iconv_t)-1; }
    if (!(d = (struct cd *)malloc(sizeof *d))) { errno = ENOMEM; return (iconv_t)-1; }
    d->from = d->from0 = f;
    d->to = t;
    d->bom = t == E_16 || t == E_32;
    d->other = 0;
    if ((o = strstr(to, "//"))) {
        if (strcasestr(o, "//translit")) d->other = 1;
        else if (strcasestr(o, "//ignore")) d->other = 2;
    }
    return (iconv_t)d;
}

int iconv_close(iconv_t cd) {
    free((char *)cd);
    return 0;
}

// code page E's character C
static unsigned int page_char(int e, unsigned int c) {
    unsigned char *m;
    unsigned int x;
    m = (unsigned char *)pages + (e - 1000) + 1;
    if (c < 4 * (unsigned int)m[-1]) return c;
    x = c - 4 * (unsigned int)m[-1];
    x = ((m[x * 5 / 4] >> (2 * x % 8)) | (m[x * 5 / 4 + 1] << (8 - 2 * x % 8))) & 1023;
    return x < 256 ? x : legacy_chars[x - 256];
}

static unsigned int get16(unsigned char *s, int be) {
    return be ? (s[0] << 8) | s[1] : (s[1] << 8) | s[0];
}
static unsigned int get32(unsigned char *s, int be) {
    return be ? (get16(s, 1) << 16) | get16(s + 2, 1) : (get16(s + 2, 0) << 16) | get16(s, 0);
}
static void put16(unsigned char *s, unsigned int c, int be) {
    s[be ? 0 : 1] = (c >> 8) & 255;
    s[be ? 1 : 0] = c & 255;
}
static void put32(unsigned char *s, unsigned int c, int be) {
    put16(s + (be ? 0 : 2), c >> 16, be);
    put16(s + (be ? 2 : 0), c & 65535, be);
}

// the next character of the N bytes at S in encoding E: how many bytes it
// took and *PC, or -1 (EILSEQ), or -2, cut short (EINVAL)
static int decode(int e, unsigned char *s, int n, unsigned int *pc) {
    unsigned int c, d;
    int l, i;
    c = s[0];
    if (e >= 1000) {
        d = page_char(e, c);
        if (!d && c) return -1;
        *pc = d;
        return 1;
    }
    switch (e) {
    case E_UTF8:
        if (c < 128) { *pc = c; return 1; }
        if (c < 0xc2 || c > 0xf4) return -1;
        l = c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
        d = c & (l == 2 ? 31 : l == 3 ? 15 : 7);
        i = 1;
        while (i < l) {
            if (i >= n) return -2;
            c = s[i];
            if ((c & 0xc0) != 0x80) return -1;
            if (i == 1 && ((d == 0 && c < (l == 3 ? 0xa0 : 0x90)) || (l == 3 && d == 13 && c >= 0xa0)
                           || (l == 4 && d == 4 && c >= 0x90))) return -1;
            d = (d << 6) | (c & 63);
            ++i;
        }
        *pc = d;
        return l;
    case E_ASCII:
        if (c >= 128) return -1;
        *pc = c;
        return 1;
    case E_WCHAR:
        if (n < (int)sizeof(wchar_t)) return -2;
        c = *(wchar_t *)s;
        if ((c >= 0xd800 && c < 0xe000) || c >= 0x110000) return -1;
        *pc = c;
        return sizeof(wchar_t);
    case E_32BE: case E_32LE:
        if (n < 4) return -2;
        c = get32(s, e == E_32BE);
        if ((c >= 0xd800 && c < 0xe000) || c >= 0x110000) return -1;
        *pc = c;
        return 4;
    }
    // 16 bits: UCS-2 and UTF-16
    if (n < 2) return -2;
    c = get16(s, e == E_16BE || e == E_2BE);
    if (c >= 0xdc00 && c < 0xe000) return -1;
    if (c >= 0xd800 && c < 0xdc00) {
        if (e == E_2BE || e == E_2LE) return -1;
        if (n < 4) return -2;
        d = get16(s + 2, e == E_16BE);
        if (d < 0xdc00 || d >= 0xe000) return -1;
        *pc = ((c - 0xd7c0) << 10) + (d - 0xdc00);
        return 4;
    }
    *pc = c;
    return 2;
}

// C in encoding E, into B (up to 8 bytes): how many, or -1, E has no C
static int encode(int e, unsigned int c, unsigned char *b) {
    unsigned int k;
    if (e >= 1000) {
        k = c;
        if (k > 255 || page_char(e, k) != c) {
            k = 4 * (unsigned int)pages[e - 1000];
            while (k < 256 && page_char(e, k) != c) ++k;
            if (k == 256) return -1;
        }
        b[0] = k;
        return 1;
    }
    switch (e) {
    case E_UTF8:
        if (c < 128) { b[0] = c; return 1; }
        if (c < 0x800) { b[0] = 0xc0 | (c >> 6); b[1] = 0x80 | (c & 63); return 2; }
        if (c < 0x10000) { b[0] = 0xe0 | (c >> 12); b[1] = 0x80 | ((c >> 6) & 63); b[2] = 0x80 | (c & 63); return 3; }
        b[0] = 0xf0 | (c >> 18); b[1] = 0x80 | ((c >> 12) & 63); b[2] = 0x80 | ((c >> 6) & 63); b[3] = 0x80 | (c & 63);
        return 4;
    case E_ASCII:
        if (c > 127) return -1;
        b[0] = c;
        return 1;
    case E_WCHAR:
        *(wchar_t *)b = c;
        return sizeof(wchar_t);
    case E_32BE: case E_32LE: case E_32:
        put32(b, c, e == E_32BE);
        return 4;
    }
    if (c >= 0x10000) {
        if (e == E_2BE || e == E_2LE) return -1;
        c = c - 0x10000;
        put16(b, 0xd800 | (c >> 10), e == E_16BE);
        put16(b + 2, 0xdc00 | (c & 0x3ff), e == E_16BE);
        return 4;
    }
    put16(b, c, e == E_16BE || e == E_2BE);
    return 2;
}

size_t iconv(iconv_t cd, char **in, size_t *inleft, char **out, size_t *outleft) {
    struct cd *d;
    unsigned char *s, b[8];
    unsigned int c;
    int n, l, k, room, lost;
    d = (struct cd *)cd;
    if (!d || (long)d == -1) { errno = EBADF; return -1; }
    if (!in || !*in) {                      // back to the start: no shifts to undo
        d->from = d->from0;
        d->bom = d->to == E_16 || d->to == E_32;
        return 0;
    }
    s = (unsigned char *)*in;
    n = *inleft;
    room = *outleft;
    lost = 0;
    while (n > 0) {
        // a byte order mark, which says which order, or neither: little-endian
        if (d->from == E_16 || d->from == E_32) {
            l = d->from == E_16 ? 2 : 4;
            if (n < l) { errno = EINVAL; return -1; }
            c = l == 2 ? get16(s, 1) : get32(s, 1);
            k = c == 0xfeff ? 1 : c == (l == 2 ? 0xfffe : 0xfffe0000U) ? 2 : 0;
            d->from = l == 2 ? (k == 1 ? E_16BE : E_16LE) : (k == 1 ? E_32BE : E_32LE);
            if (k) { s = s + l; n = n - l; *in = (char *)s; *inleft = n; }
            continue;
        }
        if (d->bom) {
            l = d->to == E_16 ? 2 : 4;
            if (room < l) { errno = E2BIG; return -1; }
            if (l == 2) put16((unsigned char *)*out, 0xfeff, 0);
            else put32((unsigned char *)*out, 0xfeff, 0);
            *out = *out + l;
            room = room - l;
            *outleft = room;
            d->bom = 0;
        }
        if ((l = decode(d->from, s, n, &c)) < 0) { errno = l == -1 ? EILSEQ : EINVAL; return -1; }
        if ((k = encode(d->to, c, b)) < 0) {
            if (!d->other) { errno = EILSEQ; return -1; }
            k = d->other == 1 ? encode(d->to, '?', b) : 0;
            ++lost;
        }
        if (k > room) { errno = E2BIG; return -1; }
        memcpy(*out, (char *)b, k);
        *out = *out + k;
        room = room - k;
        *outleft = room;
        s = s + l;
        n = n - l;
        *in = (char *)s;
        *inleft = n;
    }
    return lost;
}
