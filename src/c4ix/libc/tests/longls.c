// longls.c -- each directory named, listed through libc's dirent: readdir's
// entries ("R TYPE LENGTH NAME") and then scandir's, sorted by alphasort
// ("S LENGTH NAME"). Names come whole, up to NAME_MAX (plan-longnames M2);
// test-c4ix-longnames.sh runs it on a disk of Linux's long names and in
// the RAM, beside a Busybox built before M2 against the same libc.
// "+cwd": the working directory by getcwd ("W LENGTH PATH"), listed by that
// whole path; "@LINK": readlink's target ("L LENGTH TARGET", or "L errno
// N") -- paths up to PATH_MAX (M3). And as programs built before M2 list:
// "-o DIR" by the kernel's SYS_READDIR, 64 bytes a name ("O KIND LENGTH
// NAME"), "-O DIR" by libc's readdir as those programs call it, its old
// 64-byte dirent ("Q TYPE LENGTH NAME").
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <dirent.h>

static void list(char *path) {
    DIR *d;
    struct dirent *e, **v;
    int k, n;
    printf("D %s\n", path);
    if (!(d = opendir(path))) { printf("longls: %s: cannot open it\n", path); return; }
    while ((e = readdir(d))) printf("R %d %d %s\n", e->d_type, (int)strlen(e->d_name), e->d_name);
    closedir(d);
    n = scandir(path, &v, 0, (int)alphasort);
    if (n < 0) { printf("longls: %s: scandir failed\n", path); return; }
    k = 0;
    while (k < n) {
        printf("S %d %s\n", (int)strlen(v[k]->d_name), v[k]->d_name);
        free((char *)v[k]);
        ++k;
    }
    free((char *)v);
}

int ureaddir(char *path, int index, char *name);   // libc's sys.h: SYS_READDIR
static void list_old(char *path) {
    char name[64];
    int i, k;
    printf("D %s\n", path);
    i = 0;
    while ((k = ureaddir(path, i | 0x40000000, name)) >= 0) { printf("O %d %d %s\n", k, (int)strlen(name), name); ++i; }
}
static void list_old64(char *path);

int main(int argc, char **argv) {
    char buf[PATH_MAX];
    int i, n;
    printf("longls: NAME_MAX %d PATH_MAX %d\n", NAME_MAX, PATH_MAX);
    for (i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "+cwd")) {
            if (!getcwd(buf, PATH_MAX)) { printf("W errno %d\n", errno); continue; }
            printf("W %d %s\n", (int)strlen(buf), buf);
            list(buf);
        } else if (argv[i][0] == '@') {
            if ((n = readlink(argv[i] + 1, buf, PATH_MAX - 1)) < 0) { printf("L errno %d\n", errno); continue; }
            buf[n] = 0;
            printf("L %d %s\n", n, buf);
        } else if (!strcmp(argv[i], "-o") && i + 1 < argc) list_old(argv[++i]);
        else if (!strcmp(argv[i], "-O") && i + 1 < argc) list_old64(argv[++i]);
        else list(argv[i]);
    }
    printf("longls: done\n");
    return 0;
}

// libc's readdir by its old name, the one a program built before M2 binds
// in /lib/libc.c4s, with the dirent it was built for
#undef readdir
struct __dirent64 { char d_name[64]; int d_type; ino_t d_ino; };
struct __dirent64 *readdir(DIR *d);
static void list_old64(char *path) {
    DIR *d;
    struct __dirent64 *e;
    printf("D %s\n", path);
    if (!(d = opendir(path))) { printf("longls: %s: cannot open it\n", path); return; }
    while ((e = readdir(d))) printf("Q %d %d %s\n", e->d_type, (int)strlen(e->d_name), e->d_name);
    closedir(d);
}
