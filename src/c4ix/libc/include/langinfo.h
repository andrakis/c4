// langinfo.h -- what the locale says, by item: the C locale's answers
// (locale.h, wchar.c). Items are glibc's numbers, a category's in its
// top half; one this library lacks is "", as POSIX has it.

#ifndef __C4IX_LANGINFO_H
#define __C4IX_LANGINFO_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "libc.h"
#include "locale.h"

typedef int nl_item;

#define CODESET    14          // "ANSI_X3.4-1968": ASCII, as glibc's C locale names it
#define RADIXCHAR  65536       // "."
#define THOUSEP    65537       // ""
#define ABDAY_1    131072      // "Sun" ... ABDAY_7 "Sat"
#define ABDAY_2    131073
#define ABDAY_3    131074
#define ABDAY_4    131075
#define ABDAY_5    131076
#define ABDAY_6    131077
#define ABDAY_7    131078
#define DAY_1      131079      // "Sunday" ... DAY_7 "Saturday"
#define DAY_2      131080
#define DAY_3      131081
#define DAY_4      131082
#define DAY_5      131083
#define DAY_6      131084
#define DAY_7      131085
#define ABMON_1    131086      // "Jan" ... ABMON_12 "Dec"
#define ABMON_2    131087
#define ABMON_3    131088
#define ABMON_4    131089
#define ABMON_5    131090
#define ABMON_6    131091
#define ABMON_7    131092
#define ABMON_8    131093
#define ABMON_9    131094
#define ABMON_10   131095
#define ABMON_11   131096
#define ABMON_12   131097
#define MON_1      131098      // "January" ... MON_12 "December"
#define MON_2      131099
#define MON_3      131100
#define MON_4      131101
#define MON_5      131102
#define MON_6      131103
#define MON_7      131104
#define MON_8      131105
#define MON_9      131106
#define MON_10     131107
#define MON_11     131108
#define MON_12     131109
#define AM_STR     131110      // "AM"
#define PM_STR     131111      // "PM"
#define D_T_FMT    131112      // "%a %b %e %H:%M:%S %Y"
#define D_FMT      131113      // "%m/%d/%y"
#define T_FMT      131114      // "%H:%M:%S"
#define T_FMT_AMPM 131115      // "%I:%M:%S %p"
#define ERA        131116      // ""
#define CRNCYSTR   262159      // "-": no currency symbol
#define YESEXPR    327680      // "^[yY]"
#define NOEXPR     327681      // "^[nN]"

char *nl_langinfo(nl_item item);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
