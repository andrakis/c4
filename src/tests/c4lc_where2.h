// c4lc_where2.h -- the second, where BAD's error is
#define LONG(x) \
    ((x) + \
     1)
#ifdef BAD
int bad_here = ;
#endif
#ifdef BADPP
#error stop here
#endif
