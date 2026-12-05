// main.c -- the program that uses lib_a.c's -fpic library
// (src/tests/picfp/picfp.sh): it hands the library a function of its own, and
// the library calls back through global function pointers.

#include <stdio.h>

int picfp_set(int (*f)(int));
int picfp_call_g(int x);
int picfp_call_s(int x);
int picfp_call_t(int x);
int picfp_call_gg(int x);
int picfp_call_e(int x);

static int add3(int x) { return x + 3; }

int main() {
    picfp_set(add3);
    // 4+3, 5*2+1, 6*2 + 6+3, (7*2)+3, 8+3+100
    printf("picfp: g %d s %d t %d gg %d e %d\n",
        picfp_call_g(4), picfp_call_s(5), picfp_call_t(6), picfp_call_gg(7), picfp_call_e(8));
    return 0;
}
