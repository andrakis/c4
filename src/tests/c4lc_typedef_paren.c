// c4lc_typedef_paren.c: a typedef's name in parentheses, as NetSurf's
// utils/log.h writes one -- `typedef bool(nslog_ensure_t)(FILE *fptr);` --
// is the same as the name without them (src/tests/c4lc-decl.sh compiles
// this with -DPAREN and -DPLAIN, and the two images must be one).
#ifdef PAREN
#define NAME(n) (n)
#else
#define NAME(n) n
#endif

typedef int NAME(adder_t)(int a, int b);   // a function type
typedef int NAME(count_t);                 // a plain one
typedef adder_t *adder_p;                  // a pointer to the function type

static int add(int a, int b) { return a + b; }

int main() {
    count_t n;
    adder_p f;
    f = add;
    n = f(2, 3);
    printf("typedef (name): %d\n", n);
    return n == 5 ? 0 : 1;
}
