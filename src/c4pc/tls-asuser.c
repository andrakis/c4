// tls-asuser.c UID PROGRAM [ARG...]: PROGRAM, from /bin, run as UID with a
// group of the same number and no others, for test-tls: /etc/ssl/certs is
// for everyone to read, not only root (docs/c4ix-tls.md)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv) {
    char path[128];
    int uid;
    if (argc < 3) { printf("usage: asuser UID PROGRAM [ARG...]\n"); return 2; }
    uid = atoi(argv[1]);
    if (setgroups(0, 0) < 0 || setgid(uid) < 0 || setuid(uid) < 0) { perror("asuser"); return 2; }
    printf("asuser: uid %d euid %d\n", (int)getuid(), (int)geteuid());
    fflush(stdout);
    snprintf(path, sizeof path, "/bin/%s", argv[2]);
    execv(path, argv + 2);
    perror(path);
    return 127;
}
