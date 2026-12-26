// longls.c -- each directory named, listed through libc's dirent: readdir's
// entries ("R TYPE LENGTH NAME") and then scandir's, sorted by alphasort
// ("S LENGTH NAME"). Names come whole, up to NAME_MAX (plan-longnames M2);
// test-c4ix-longnames.sh runs it on a disk of Linux's long names and in
// the RAM, beside a Busybox built before M2 against the same libc.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>

int main(int argc, char **argv) {
    DIR *d;
    struct dirent *e, **v;
    int i, k, n;
    printf("longls: NAME_MAX %d\n", NAME_MAX);
    for (i = 1; i < argc; ++i) {
        printf("D %s\n", argv[i]);
        if (!(d = opendir(argv[i]))) { printf("longls: %s: cannot open it\n", argv[i]); continue; }
        while ((e = readdir(d))) printf("R %d %d %s\n", e->d_type, (int)strlen(e->d_name), e->d_name);
        closedir(d);
        n = scandir(argv[i], &v, 0, (int)alphasort);
        if (n < 0) { printf("longls: %s: scandir failed\n", argv[i]); continue; }
        k = 0;
        while (k < n) {
            printf("S %d %s\n", (int)strlen(v[k]->d_name), v[k]->d_name);
            free((char *)v[k]);
            ++k;
        }
        free((char *)v);
    }
    printf("longls: done\n");
    return 0;
}
