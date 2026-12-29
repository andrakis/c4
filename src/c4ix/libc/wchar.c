// libc: wide characters in the one locale C4IX's libc has, C's: a
// character is a byte, and its wide character is its value, 0 to 255
// (MB_CUR_MAX 1). What musl's regex, fnmatch and glob call (musl/,
// docs/busybox-port.md 5): mbtowc and the rest, the classes by name
// (wctype, iswctype) and each, and the case of each.

#include "libc.h"
#include <locale.h>
#include <langinfo.h>

// ---- one byte, one character ----

// N below 0 is (size_t)-1 or so, as musl's regcomp passes it: past any
// memory here, so no limit (libc's size_t is an int)
int mbtowc(wchar_t *wc, char *s, int n) {
    if (!s) return 0;                    // no shift states
    if (!n) return -1;
    if (wc) *wc = *s & 255;
    return *s ? 1 : 0;
}
int mbrtowc(wchar_t *wc, char *s, int n, mbstate_t *ps) {
    if (!s) return 0;
    if (!n) return -2;                   // incomplete: nothing yet
    return mbtowc(wc, s, n);
}
int mblen(char *s, int n) { return mbtowc(0, s, n); }
int mbrlen(char *s, int n, mbstate_t *ps) { return mbrtowc(0, s, n, ps); }
int mbsinit(mbstate_t *ps) { return 1; }

// one wide character as bytes: those 0 to 255 are themselves, the rest
// are not in this locale (EILSEQ)
int wctomb(char *s, wchar_t wc) {
    if (!s) return 0;
    if (wc < 0 || wc > 255) { errno = EILSEQ; return -1; }
    *s = wc;
    return 1;
}
int wcrtomb(char *s, wchar_t wc, mbstate_t *ps) {
    char b[4];
    return wctomb(s ? s : b, s ? wc : 0);
}
wint_t btowc(int c) { return c == EOF ? WEOF : c & 255; }
int wctob(wint_t c) { return c >= 0 && c <= 255 ? c : EOF; }

int mbstowcs(wchar_t *ws, char *s, int n) {
    int k;
    k = 0;
    while (s[k] && (!ws || k < n)) {
        if (ws) ws[k] = s[k] & 255;
        ++k;
    }
    if (ws && k < n) ws[k] = 0;
    return k;
}
int wcstombs(char *s, wchar_t *ws, int n) {
    int k;
    k = 0;
    while (ws[k] && (!s || k < n)) {
        if (ws[k] < 0 || ws[k] > 255) { errno = EILSEQ; return -1; }
        if (s) s[k] = ws[k];
        ++k;
    }
    if (s && k < n) s[k] = 0;
    return k;
}

int wcslen(wchar_t *s) {
    int n;
    n = 0;
    while (s[n]) ++n;
    return n;
}
int wcscmp(wchar_t *a, wchar_t *b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a < *b ? -1 : *a > *b;
}
wchar_t *wcschr(wchar_t *s, wchar_t c) {
    while (*s && *s != c) ++s;
    return *s == c ? s : 0;
}
wchar_t *wcscpy(wchar_t *d, wchar_t *s) {
    wchar_t *r;
    r = d;
    while ((*d = *s)) { ++d; ++s; }
    return r;
}

// ---- the classes: ctype's, for the bytes; nothing past them ----

static int byte(wint_t c) { return c >= 0 && c <= 255; }
int iswalnum(wint_t c) { return byte(c) && isalnum(c); }
int iswalpha(wint_t c) { return byte(c) && isalpha(c); }
int iswblank(wint_t c) { return byte(c) && isblank(c); }
int iswcntrl(wint_t c) { return byte(c) && iscntrl(c); }
int iswdigit(wint_t c) { return byte(c) && isdigit(c); }
int iswgraph(wint_t c) { return byte(c) && isgraph(c); }
int iswlower(wint_t c) { return byte(c) && islower(c); }
int iswprint(wint_t c) { return byte(c) && isprint(c); }
int iswpunct(wint_t c) { return byte(c) && ispunct(c); }
int iswspace(wint_t c) { return byte(c) && isspace(c); }
int iswupper(wint_t c) { return byte(c) && isupper(c); }
int iswxdigit(wint_t c) { return byte(c) && isxdigit(c); }
wint_t towlower(wint_t c) { return byte(c) ? tolower(c) : c; }
wint_t towupper(wint_t c) { return byte(c) ? toupper(c) : c; }

// A class by its name, as [[:alpha:]] says it: 1 to 12, 0 for none
static char *wct_names[13] = { "", "alnum", "alpha", "blank", "cntrl", "digit", "graph",
                               "lower", "print", "punct", "space", "upper", "xdigit" };
wctype_t wctype(char *name) {
    int k;
    k = 1;
    while (k < 13) {
        if (!strcmp(name, wct_names[k])) return k;
        ++k;
    }
    return 0;
}
int iswctype(wint_t c, wctype_t t) {
    switch (t) {
    case 1: return iswalnum(c);
    case 2: return iswalpha(c);
    case 3: return iswblank(c);
    case 4: return iswcntrl(c);
    case 5: return iswdigit(c);
    case 6: return iswgraph(c);
    case 7: return iswlower(c);
    case 8: return iswprint(c);
    case 9: return iswpunct(c);
    case 10: return iswspace(c);
    case 11: return iswupper(c);
    case 12: return iswxdigit(c);
    }
    return 0;
}
// ... and towctrans's: "tolower" 1, "toupper" 2
wctrans_t wctrans(char *name) { return !strcmp(name, "tolower") ? 1 : !strcmp(name, "toupper") ? 2 : 0; }
wint_t towctrans(wint_t c, wctrans_t t) { return t == 1 ? towlower(c) : t == 2 ? towupper(c) : c; }

// ---- the locale: C's, the only one (locale.h, langinfo.h) ----

// "C", "POSIX" or "" (the environment's choice, which can only be "C"
// here), for any category; 0 for any other locale, which is not here
char *setlocale(int category, char *locale) {
    if (category < LC_CTYPE || category > LC_ALL) { errno = EINVAL; return 0; }
    if (locale && *locale && strcmp(locale, "C") && strcmp(locale, "POSIX")) return 0;
    return "C";
}

// locale_t (POSIX 2008): one object, the C locale, which every name this
// locale has gives; the *_l functions are the plain ones
struct __c4ix_locale { int c; };
static struct __c4ix_locale loc_c;
static int loc_isc(char *n) {
    return !n || !*n || !strcmp(n, "C") || !strcmp(n, "POSIX") || !strcmp(n, "C.UTF-8") || !strcmp(n, "C.utf8");
}
locale_t newlocale(int mask, char *name, locale_t base) {
    if (mask & ~LC_ALL_MASK) { errno = EINVAL; return 0; }
    if (!loc_isc(name)) { errno = ENOENT; return 0; }
    return &loc_c;
}
locale_t duplocale(locale_t l) { return &loc_c; }
void freelocale(locale_t l) { }
locale_t uselocale(locale_t l) { return LC_GLOBAL_LOCALE; }
int isalpha_l(int c, locale_t l) { return isalpha(c); }
int isdigit_l(int c, locale_t l) { return isdigit(c); }
int isalnum_l(int c, locale_t l) { return isalnum(c); }
int isspace_l(int c, locale_t l) { return isspace(c); }
int isupper_l(int c, locale_t l) { return isupper(c); }
int islower_l(int c, locale_t l) { return islower(c); }
int isxdigit_l(int c, locale_t l) { return isxdigit(c); }
int isprint_l(int c, locale_t l) { return isprint(c); }
int ispunct_l(int c, locale_t l) { return ispunct(c); }
int iscntrl_l(int c, locale_t l) { return iscntrl(c); }
int isgraph_l(int c, locale_t l) { return isgraph(c); }
int isblank_l(int c, locale_t l) { return isblank(c); }
int toupper_l(int c, locale_t l) { return toupper(c); }
int tolower_l(int c, locale_t l) { return tolower(c); }
int iswalnum_l(wint_t c, locale_t l) { return iswalnum(c); }
int iswalpha_l(wint_t c, locale_t l) { return iswalpha(c); }
int iswblank_l(wint_t c, locale_t l) { return iswblank(c); }
int iswcntrl_l(wint_t c, locale_t l) { return iswcntrl(c); }
int iswdigit_l(wint_t c, locale_t l) { return iswdigit(c); }
int iswgraph_l(wint_t c, locale_t l) { return iswgraph(c); }
int iswlower_l(wint_t c, locale_t l) { return iswlower(c); }
int iswprint_l(wint_t c, locale_t l) { return iswprint(c); }
int iswpunct_l(wint_t c, locale_t l) { return iswpunct(c); }
int iswspace_l(wint_t c, locale_t l) { return iswspace(c); }
int iswupper_l(wint_t c, locale_t l) { return iswupper(c); }
int iswxdigit_l(wint_t c, locale_t l) { return iswxdigit(c); }
wint_t towlower_l(wint_t c, locale_t l) { return towlower(c); }
wint_t towupper_l(wint_t c, locale_t l) { return towupper(c); }
int strcoll_l(char *a, char *b, locale_t l) { return strcoll(a, b); }
int strxfrm_l(char *d, char *s, int n, locale_t l) { return strxfrm(d, s, n); }
int wcscoll_l(wchar_t *a, wchar_t *b, locale_t l) { return wcscmp(a, b); }
int mbstowcs_l(wchar_t *ws, char *s, int n, locale_t l) { return mbstowcs(ws, s, n); }
int wcstombs_l(char *s, wchar_t *ws, int n, locale_t l) { return wcstombs(s, ws, n); }

// C's numbers and money: "." and nothing else; the counts CHAR_MAX, none
static struct lconv lc_c;
struct lconv *localeconv() {
    char *none;
    none = "";
    lc_c.decimal_point = ".";
    lc_c.thousands_sep = none; lc_c.grouping = none;
    lc_c.int_curr_symbol = none; lc_c.currency_symbol = none;
    lc_c.mon_decimal_point = none; lc_c.mon_thousands_sep = none; lc_c.mon_grouping = none;
    lc_c.positive_sign = none; lc_c.negative_sign = none;
    lc_c.int_frac_digits = CHAR_MAX; lc_c.frac_digits = CHAR_MAX;
    lc_c.p_cs_precedes = CHAR_MAX; lc_c.p_sep_by_space = CHAR_MAX;
    lc_c.n_cs_precedes = CHAR_MAX; lc_c.n_sep_by_space = CHAR_MAX;
    lc_c.p_sign_posn = CHAR_MAX; lc_c.n_sign_posn = CHAR_MAX;
    lc_c.int_p_cs_precedes = CHAR_MAX; lc_c.int_p_sep_by_space = CHAR_MAX;
    lc_c.int_n_cs_precedes = CHAR_MAX; lc_c.int_n_sep_by_space = CHAR_MAX;
    lc_c.int_p_sign_posn = CHAR_MAX; lc_c.int_n_sign_posn = CHAR_MAX;
    return &lc_c;
}

// the names, each its own string: a program may hold several at once
static char *li_abday[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
static char *li_day[7] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
static char *li_abmon[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
static char *li_mon[12] = { "January", "February", "March", "April", "May", "June", "July", "August",
                            "September", "October", "November", "December" };

// C's answer for ITEM; "" for one this library lacks
char *nl_langinfo(nl_item item) {
    if (item == CODESET) return "ANSI_X3.4-1968";
    if (item == RADIXCHAR) return ".";
    if (item >= ABDAY_1 && item <= ABDAY_7) return li_abday[item - ABDAY_1];
    if (item >= DAY_1 && item <= DAY_7) return li_day[item - DAY_1];
    if (item >= ABMON_1 && item <= ABMON_12) return li_abmon[item - ABMON_1];
    if (item >= MON_1 && item <= MON_12) return li_mon[item - MON_1];
    if (item == AM_STR) return "AM";
    if (item == PM_STR) return "PM";
    if (item == D_T_FMT) return "%a %b %e %H:%M:%S %Y";
    if (item == D_FMT) return "%m/%d/%y";
    if (item == T_FMT) return "%H:%M:%S";
    if (item == T_FMT_AMPM) return "%I:%M:%S %p";
    if (item == CRNCYSTR) return "-";
    if (item == YESEXPR) return "^[yY]";
    if (item == NOEXPR) return "^[nN]";
    return "";
}
