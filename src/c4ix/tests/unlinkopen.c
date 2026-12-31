// unlinkopen.c -- unlink of a file that is open (test-c4ix-unlinkopen.sh): its
// name goes at once, and the file stays for those that have it open until
// the last of them closes it, as POSIX has it. It was EBUSY, so PostgreSQL's
// postmaster, ending, could not unlink its pid file while pg_ctl had it open
// to look: the file stayed after the server had gone, and pg_ctl said
// "server does not shut down" (plan-cepg P5). In DIR (each argument; /tmp
// first): a file of its own unlinked while open, read and written after, a
// new file by the same name beside it; 200 KB, unlinked open and read back
// whole; and a file another task has open, unlinked by this one.
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/wait.h>

char big[204800];
char back[204800];

void check(char *dir) {
    char p[160], b[64];
    int fd, fd2, n, r, e, i, pid, st, a[2], c[2];
    struct stat s;
    char ch;
    sprintf(p, "%s/uo.pid", dir);
    unlink(p);
    fd = open(p, O_CREAT | O_TRUNC | O_RDWR, 0644);
    write(fd, "12345\n", 6);
    r = unlink(p); e = errno;
    printf("unlinkopen %s: unlink of an open file %d (errno %d)\n", dir, r, r ? e : 0);
    r = access(p, F_OK); e = errno;
    printf("unlinkopen %s: its name gone %d\n", dir, r != 0 && e == ENOENT);
    lseek(fd, 0, SEEK_SET);
    n = read(fd, b, 63); b[n > 0 ? n : 0] = 0;
    printf("unlinkopen %s: read after %d [%s]\n", dir, n, n == 6 ? "12345" : "?");
    write(fd, "more\n", 5);
    fstat(fd, &s);
    printf("unlinkopen %s: written after, size %d\n", dir, (int)s.st_size);
    fd2 = open(p, O_CREAT | O_EXCL | O_RDWR, 0644);
    write(fd2, "new\n", 4);
    printf("unlinkopen %s: a new file by its name %d\n", dir, fd2 >= 0);
    lseek(fd, 0, SEEK_SET);
    n = read(fd, b, 63);
    printf("unlinkopen %s: the old one its own %d\n", dir, n == 11 && !memcmp(b, "12345\nmore\n", 11));
    close(fd); close(fd2);
    fd = open(p, O_RDONLY);
    n = read(fd, b, 63);
    close(fd);
    printf("unlinkopen %s: the new one's bytes %d\n", dir, n == 4 && !memcmp(b, "new\n", 4));
    unlink(p);
    // 200 KB: on a disk, blocks of its own past what one write keeps in RAM
    for (i = 0; i < 204800; i++) big[i] = 'a' + (i * 7 + i / 4096) % 26;
    fd = open(p, O_CREAT | O_TRUNC | O_RDWR, 0644);
    write(fd, big, 204800);
    close(fd);
    fd = open(p, O_RDONLY);
    r = unlink(p);
    n = 0;
    while ((r == 0) && (i = read(fd, back + n, 204800 - n)) > 0) n = n + i;
    close(fd);
    printf("unlinkopen %s: 200 KB unlinked open, read back %d\n", dir, r == 0 && n == 204800 && !memcmp(big, back, 204800));
    // another task has it open (pg_ctl), this one unlinks it (the postmaster)
    fd = open(p, O_CREAT | O_TRUNC | O_RDWR, 0644);
    write(fd, "4242\n", 5);
    close(fd);
    pipe(a); pipe(c);
    if ((pid = fork()) == 0) {
        close(a[0]); close(c[1]);
        fd = open(p, O_RDONLY);
        write(a[1], "o", 1);
        read(c[0], &ch, 1);
        n = read(fd, b, 63);
        _exit(fd >= 0 && n == 5 && !memcmp(b, "4242\n", 5) ? 0 : 1);
    }
    close(a[1]); close(c[0]);
    read(a[0], &ch, 1);
    r = unlink(p); e = errno;
    i = access(p, F_OK);
    write(c[1], "u", 1);
    waitpid(pid, &st, 0);
    printf("unlinkopen %s: unlinked while another task has it open %d (errno %d), gone %d, its reader read it %d\n",
           dir, r, r ? e : 0, i != 0, WIFEXITED(st) && WEXITSTATUS(st) == 0);
}

int main(int argc, char **argv) {
    int i;
    setvbuf(stdout, 0, _IONBF, 0);
    printf("unlinkopen: a word of %d bytes\n", (int)sizeof(long));
    check("/tmp");
    for (i = 1; i < argc; i++) check(argv[i]);
    printf("unlinkopen: done\n");
    return 0;
}
