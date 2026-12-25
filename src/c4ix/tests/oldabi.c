// oldabi.c -- test-c4ix-lfs's program for libc's 64-bit off_t (plan-2gb A4):
// a file's size by stat and by lseek to its end. Built against today's
// headers it runs and says both; built against the headers from before
// A4 (an off_t of a word) it must not link with today's libc, the C4IX
// one or the bare one, whose calls with an off_t or a struct stat have
// new names at 32 bits
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>

int main(int argc, char **argv) {
    struct stat st;
    off_t end;
    int fd;
    if (argc < 2 || stat(argv[1], &st) < 0) { printf("abi refused stat\n"); return 1; }
    if ((fd = open(argv[1], O_RDONLY)) < 0) { printf("abi refused open\n"); return 1; }
    end = lseek(fd, 0, SEEK_END);
    close(fd);
    printf("abi %lld %lld\n", (long long)st.st_size, (long long)end);
    return 0;
}
