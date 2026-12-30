// locale.h -- the one locale C4IX's libc has, "C" (or "POSIX", its other
// name): a character is a byte (wchar.c), and numbers, money, times and
// messages are as C says. setlocale takes "C", "POSIX" and "" (the
// environment's choice, which is "C" here whatever LANG says) and
// refuses the rest, as glibc does a locale it lacks. Characters are
// narrow until UTF-8 comes (the editors' plan, decision 6). wchar.c.

#ifndef __C4IX_LOCALE_H
#define __C4IX_LOCALE_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "libc.h"

// glibc's numbers
#define LC_CTYPE    0
#define LC_NUMERIC  1
#define LC_TIME     2
#define LC_COLLATE  3
#define LC_MONETARY 4
#define LC_MESSAGES 5
#define LC_ALL      6
// newlocale's masks, glibc's
#define LC_CTYPE_MASK    (1 << LC_CTYPE)
#define LC_NUMERIC_MASK  (1 << LC_NUMERIC)
#define LC_TIME_MASK     (1 << LC_TIME)
#define LC_COLLATE_MASK  (1 << LC_COLLATE)
#define LC_MONETARY_MASK (1 << LC_MONETARY)
#define LC_MESSAGES_MASK (1 << LC_MESSAGES)
#define LC_ALL_MASK      63

// "C", or 0 for a locale there is not (or a category there is not: EINVAL).
// LOCALE 0 asks which it is: "C"
char *setlocale(int category, const char *locale);

// the C locale's numbers and money: "." and the rest empty, CHAR_MAX
// for the counts (none given), as glibc's struct lconv has them
struct lconv {
    char *decimal_point;
    char *thousands_sep;
    char *grouping;
    char *int_curr_symbol;
    char *currency_symbol;
    char *mon_decimal_point;
    char *mon_thousands_sep;
    char *mon_grouping;
    char *positive_sign;
    char *negative_sign;
    char int_frac_digits;
    char frac_digits;
    char p_cs_precedes;
    char p_sep_by_space;
    char n_cs_precedes;
    char n_sep_by_space;
    char p_sign_posn;
    char n_sign_posn;
    char int_p_cs_precedes;
    char int_p_sep_by_space;
    char int_n_cs_precedes;
    char int_n_sep_by_space;
    char int_p_sign_posn;
    char int_n_sign_posn;
};
struct lconv *localeconv();

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
