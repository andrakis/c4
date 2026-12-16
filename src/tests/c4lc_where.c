// c4lc_where.c -- where c4lc's and c4fc's messages say an error is (E1,
// C9 and C10; c4lc-where.sh): in a header two deep, in this file, in a
// function, and in a source gcc -E has been through
#include "c4lc_where.h"
struct where_pt { int x; } wp;
#ifdef BADMAIN
int bad_main = ;
#endif
int main(void) {
#ifdef BADGEN
    nosuch(1);
#endif
#ifdef BADMEM
    return wp.y;
#endif
    return where_ok;
}
#ifdef BADNUM
int bad_num = 3des_tab;
#endif
#ifdef BADNUMIF
#if 1 + 3des
#endif
#endif
