// getpasstest.c -- libc's getpass (posix.c), at a terminal: a password
// typed unseen, said back backwards with its length (so it is never shown
// as typed); then a second, cut short by Ctrl-C, whose SIGINT handler has
// no SA_RESTART: getpass gives 0, and read's errno was EINTR.
// libjs/tests/test-c4ix-noecho.mjs types at it.
#include <stdio.h>
#include <string.h>
#include <signal.h>
#include <errno.h>

static int caught;
static void on_int(int s) { caught = s; }

int main(int argc, char **argv) {
    struct sigaction sa;
    char back[128];
    char *p;
    int n, i;
    p = getpass("Secret: ");
    if (!p) { printf("getpass: nothing\n"); return 1; }
    n = strlen(p);
    i = 0;
    while (i < n) { back[i] = p[n - 1 - i]; ++i; }
    back[n] = 0;
    printf("getpass: %d characters, backwards %s\n", n, back);
    memset((char *)&sa, 0, sizeof(struct sigaction));
    sa.sa_handler = on_int;
    sigaction(SIGINT, &sa, 0);
    errno = 0;
    p = getpass("Again: ");
    printf("getpass: %s, SIGINT %s, errno %s\n", p ? "a password" : "none",
           caught == SIGINT ? "caught" : "not caught", errno == EINTR ? "EINTR" : "not EINTR");
    return 0;
}
