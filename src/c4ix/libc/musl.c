// libc: the rest of musl 1.2.5's that libc takes as it is (MIT,
// musl/COPYRIGHT): tsearch, tfind, tdelete, twalk and tdestroy (search.h;
// musl/tsearch*.c, with 0003-tsearch-no-features-h.patch), wcwidth and
// wcswidth (musl/wcwidth.c, after Unicode's tables in nonspacing.h and
// wide.h), and strverscmp (musl/strverscmp.c)
#define __C4IX_UNSIGNED_SIZE_T 1    // size_t as musl has it (libc.h)
#define hidden
#include <libc.h>
#include <search.h>

#include "musl/tsearch.c"
#include "musl/tfind.c"
#include "musl/tdelete.c"
#include "musl/twalk.c"
#include "musl/tdestroy.c"

// musl's wcwidth answers for every character as Unicode has it, 0 to 255
// as Latin-1. This locale (wchar.c) has 128 to 255 as characters that are
// not printable, as glibc's C locale has them, so those are its own here:
// 1 for what iswprint takes, 0 for the 0, else -1. Past 255, musl's
#define wcwidth __musl_wcwidth
#include "musl/wcwidth.c"
#undef wcwidth
int wcwidth(wchar_t wc) {
    if (wc < 0) return -1;
    if (wc <= 255) return !wc ? 0 : iswprint(wc) ? 1 : -1;
    return __musl_wcwidth(wc);
}
#include "musl/wcswidth.c"

#include "musl/strverscmp.c"
