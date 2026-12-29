// ctorprio.c -- test-libc-prio: libc's own constructors run at priority 100,
// before a program's (65535, or any it gives in 101-65535), so a program's
// constructor finds stdout and environ made in a static link too; and libc's
// destructor goes last (docs/c4lc-design.md 13.3; study-gcc-2, G2)
#include <stdio.h>
#include <stdlib.h>
static void __attribute__((constructor)) later(void) {
    printf("constructor: stdout %s\n", stdout ? "ready" : "missing");
}
static void __attribute__((constructor (200))) first(void) {
    printf("constructor 200: environ %s\n", environ ? "ready" : "missing");
}
static void __attribute__((destructor)) last(void) {
    printf("destructor\n");
}
int main() {
    printf("main\n");
    return 0;
}
