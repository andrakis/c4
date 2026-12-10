/* ltc_ctr_kat.c: libtomcrypt's CTR self-test (RFC 3686's vectors), for
 * dbkat. Dropbear's tomcrypt_dropbear.h defines LTC_NO_TEST outright, and
 * ctr_test.c, alone of the self-tests dbkat runs, asks for that rather than
 * LTC_TEST: compiled here again with the macro taken away, as ctr_kat. */
#ifndef LTC_SOURCE
#define LTC_SOURCE
#endif
#include "tomcrypt.h"
#undef LTC_NO_TEST
#define ctr_test ctr_kat
#include "../libtomcrypt/src/modes/ctr/ctr_test.c"
