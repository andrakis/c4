// sigtest.c -- signal() and raise() in the bare libc (bare.c), on the bare
// machine and under C4DOS. libjs/tests/test-bare-signal.mjs runs it and
// sends the signals: Ctrl+C (SIGINT) as the page's terminal does, and
// SIGTERM as cli.js does.
//
//   sigtest       raise; Ctrl+C while spinning (no libc call to wait in)
//                 and while reading the console; SIG_IGN; a second
//                 signal; a handler that exits
//   sigtest dfl   raise with SIG_DFL ends the program
//   sigtest ret   main returns with its handler still set
#include <stdio.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>

volatile int got, spins;

void on_int(int sig) { got = sig; printf("handler %d\n", sig); }
void on_term(int sig) { got = sig; }
void on_quit(int sig) { printf("quitting on %d\n", sig); exit(3); }
void on_raise(int sig) { printf("handler %d raises %d\n", sig, SIGTERM); raise(SIGTERM); printf("raised in a handler\n"); }

int main(int argc, char **argv) {
    char line[80];
    char *what;
    what = argc > 1 ? argv[1] : "all";
    if (!strcmp(what, "dfl")) {
        signal(SIGINT, on_int);
        if (signal(SIGINT, SIG_DFL) != on_int) printf("signal gave back the wrong handler\n");
        printf("raising with SIG_DFL\n");
        fflush(stdout);
        raise(SIGINT);
        printf("not ended\n");
        return 0;
    }
    if (!strcmp(what, "ret")) {
        signal(SIGINT, on_int);
        printf("returning with a handler\n");
        return 0;
    }
    signal(SIGINT, on_int);
    raise(SIGINT);
    printf("raised: %d\n", got);

    got = 0;
    printf("spinning\n");
    fflush(stdout);
    while (!got) ++spins;
    printf("caught %d while spinning\n", got);

    got = 0;
    printf("reading\n");
    fflush(stdout);
    if (fgets(line, sizeof line, stdin)) printf("read %s", line);
    printf("caught %d while reading\n", got);

    // one at a time: a signal raised in a handler runs after it
    signal(SIGINT, on_raise);
    signal(SIGTERM, on_term);
    got = 0;
    raise(SIGINT);
    printf("after the handler: %d\n", got);

    got = 0;
    signal(SIGINT, SIG_IGN);
    printf("ignoring\n");
    fflush(stdout);
    while (!got) ++spins;
    printf("SIGINT ignored, then %d\n", got);

    signal(SIGINT, on_quit);
    printf("quit on Ctrl+C\n");
    fflush(stdout);
    while (1) ++spins;
    return 0;
}
