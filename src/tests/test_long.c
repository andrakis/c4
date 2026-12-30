// tests/test_long.c: c4cc's long (plan-lp64 L8b). c4cc's types are int,
// char and pointers to them, an int being the machine's word; long is that
// word too, and so is long int: one type, spelled as the libraries spell a
// word (window.h, gui.h). Every place c4cc takes a type is here: a global,
// a function's result and parameters, locals, casts and sizeof. Nothing
// printed depends on long's width, so the expected output is gcc's too
// (gcc -m64 or -m32).

#include <stdio.h>
#include <stdlib.h>

long g;
long int gi;
long *gp;
static long sg;
int plain;

long twice(long v) { return v + v; }
long int add(long int a, int b) { return a + b; }
long *cell(long *p, long i) { return p + i; }
int mixed(int a, long b, char c, long int *d) { return a + (int)b + c + (int)*d; }

int main (int argc, char **argv) {
    long a, *b;
    long int c;
    int i;
    char *s;
    long **pp;

    g = 21; gi = 2; sg = 5; plain = 1;
    printf("twice %d\n", (int)twice(g));
    printf("add %d\n", (int)add(g, (int)gi));
    b = (long *)malloc(4 * sizeof(long));
    i = 0;
    while (i < 4) { b[i] = i * 10; i = i + 1; }
    gp = cell(b, 2);
    printf("cell %d %d\n", (int)*gp, (int)(gp - b));
    pp = &gp;
    printf("deref %d\n", (int)**pp);
    s = "word";
    a = (long)s;
    printf("cast %c\n", *(char *)(a + 1));
    printf("sizes %d %d %d %d\n", sizeof(long) == sizeof(char *), sizeof(long int) == sizeof(long),
           sizeof(long *) == sizeof(int *), sizeof(long) >= sizeof(int));
    c = (long int)(0 - 3);
    printf("neg %d\n", (int)c);
    c = 30;
    printf("mixed %d\n", mixed(1, 2, 3, &c));
    printf("static %d\n", (int)(sg + plain));
    free((char *)b);
    return 0;
}
