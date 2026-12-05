// lib_a.c -- a -fpic library's calls through global function
// pointers (docs/busybox-port.md section 9, O1), with lib_b.c the
// library and main.c the program that uses it (src/tests/picfp/picfp.sh).
// In -fpic code a global's address is its offset plus __c4_dbase; a call
// through a global once took the bare offset for the address of the
// pointer, and jumped wherever the word there said (4, in net.c's case).

int (*picfp_g)(int);            // this unit's, set by the program
int (*picfp_e)(int);            // called from lib_b.c, as an extern
static int (*picfp_s)(int);     // static, pointing into the library
int (*picfp_t[2])(int);         // an array of them: a call through an expression

static int twice(int x) { return x * 2; }

int picfp_set(int (*f)(int)) {
    picfp_g = f;
    picfp_e = f;
    picfp_s = twice;
    picfp_t[0] = twice;
    picfp_t[1] = f;
    return 0;
}

int picfp_call_g(int x) { return picfp_g(x); }
int picfp_call_s(int x) { return picfp_s(x) + 1; }
int picfp_call_t(int x) { return picfp_t[0](x) + picfp_t[1](x); }
// a call through a global as an argument of another
int picfp_call_gg(int x) { return picfp_g(picfp_s(x)); }
