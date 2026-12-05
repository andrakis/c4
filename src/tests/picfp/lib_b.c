// lib_b.c -- the other unit of lib_a.c's library: a call
// through an extern global function pointer, which another unit defines.

extern int (*picfp_e)(int);

int picfp_call_e(int x) { return picfp_e(x) + 100; }
