// credtest -- who a C4IX task is (plan-users.md U1): its real, effective and
// saved user and group ids and its supplementary groups, the kernel's
// (SYS_CRED), as libc's getuid, setuid, setresuid, setreuid, setgroups and
// the rest read and change them. Root may set any; anyone else only ids it
// already has. A child gets its parent's and keeps them across exec; a
// vfork child's change is its own; a thread's is its whole process's. ps's
// record (SYS_TASKINFO) says the real and effective user. Its output is
// compared with credtest.txt (libjs/tests/test-libjs.sh, with the MMU and
// without; src/c4pc/tests/test-c4pc.sh), and every line says what it checks.
// Children are this program again, by vfork and execv or by spawn, so it
// runs the same without the MMU:
//
//   credtest              the test, started as root
//   credtest show TAG     prints its ids, tagged TAG
//   credtest drop         a non-root user's limits, and spawn's inheritance
//   credtest hold N       user 1000 for N seconds, to see in ps (by hand)

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/wait.h>

int __c4ix_sys(int num, int a, int b, int c);
int spawn(char *path, int argc, char **argv);
int uwait(int id);

char *self = "/bin/credtest";
enum { KS_TASKINFO = 214, TI_WORDS = 24, TI_UID = 22, TI_EUID = 23 };

static char *err() {
    if (errno == EPERM) return "EPERM";
    if (errno == EINVAL) return "EINVAL";
    return "another error";
}

// what a call gave: 0, or -1 and its errno
static void said(char *what, int r) {
    if (r < 0) printf("%s: -1 %s\n", what, err());
    else printf("%s: %d\n", what, r);
}

// this task's record in SYS_TASKINFO's table: its real and effective user
static void record(char *tag) {
    int out[TI_WORDS];
    int i, me;
    me = getpid();
    i = 0;
    while (__c4ix_sys(KS_TASKINFO, i, (int)out, 0) > 0) {
        if (out[0] == me) { printf("%s: ps record: uid %d euid %d\n", tag, out[TI_UID], out[TI_EUID]); return; }
        ++i;
    }
    printf("%s: ps record: not found\n", tag);
}

static int show(char *tag) {
    int r, e, s, g[40], n, k;
    getresuid(&r, &e, &s);
    printf("%s: uid %d %d %d (getuid %d, geteuid %d)\n", tag, r, e, s, getuid(), geteuid());
    getresgid(&r, &e, &s);
    printf("%s: gid %d %d %d (getgid %d, getegid %d)\n", tag, r, e, s, getgid(), getegid());
    n = getgroups(40, g);
    printf("%s: %d groups:", tag, n);
    k = 0;
    while (k < n) { printf(" %d", g[k]); ++k; }
    printf("\n");
    record(tag);
    return 0;
}

// this program again, as ARGV says, by vfork and execv; FIX first changes
// the child's ids (0: none). Its exit code
static int child(char **argv, int fix) {
    int pid, st;
    fflush(stdout);
    pid = vfork();
    if (pid == 0) {
        if (fix == 1) { setresgid(100, 100, 100); setresuid(1000, 1000, 1000); }
        execv(self, argv);
        _exit(99);
    }
    if (pid < 0) { printf("vfork: %s\n", strerror(errno)); return -1; }
    if (waitpid(pid, &st, 0) != pid) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
}

// a non-root user (euid 1000, its saved id still 0): what it may and may not do
static int drop() {
    char *av[4];
    int g[1], id;
    printf("drop: started as root\n");
    said("drop: setresuid(1000, 1000, 0), root sets any", setresuid(1000, 1000, 0));
    show("drop");
    said("drop: setuid(0), not root: the effective id back to the saved 0", setuid(0));
    show("drop back");
    said("drop: seteuid(1000) as root", seteuid(1000));
    said("drop: setresuid(-1, -1, 1000), the saved id given up", setresuid(0 - 1, 0 - 1, 1000));
    show("dropped");
    said("drop: seteuid(0), no id of its own is 0", seteuid(0));
    said("drop: setuid(0)", setuid(0));
    said("drop: setresuid(2000, -1, -1)", setresuid(2000, 0 - 1, 0 - 1));
    said("drop: setreuid(2000, -1)", setreuid(2000, 0 - 1));
    said("drop: setreuid(-1, 1000), its own", setreuid(0 - 1, 1000));
    said("drop: setresgid(7, -1, -1)", setresgid(7, 0 - 1, 0 - 1));
    said("drop: setegid(0), its own group", setegid(0));
    g[0] = 0;
    said("drop: setgroups(1, {0}), root's only", setgroups(1, g));
    said("drop: setuid(1000), its own", setuid(1000));
    // a spawned child (SYS_SPAWN) is the same user
    av[0] = "credtest"; av[1] = "show"; av[2] = "spawned"; av[3] = 0;
    fflush(stdout);
    if ((id = spawn(self, 3, av)) < 0) printf("drop: spawn failed\n");
    else printf("drop: spawned child's exit: %d\n", uwait(id));
    return 0;
}

static int thread_euid;
static void *thread_main(void *arg) {
    thread_euid = geteuid();
    said("thread: seteuid(500)", seteuid(500));
    return 0;
}

int main(int argc, char **argv) {
    char *av[4];
    int g[40], n, k;
    pthread_t th;
    if (argc > 2 && !strcmp(argv[1], "show")) return show(argv[2]);
    if (argc > 1 && !strcmp(argv[1], "drop")) return drop();
    if (argc > 2 && !strcmp(argv[1], "hold")) {
        setresuid(1000, 1000, 1000);
        sleep(atoi(argv[2]));
        return 0;
    }

    printf("credtest: start\n");
    show("root");

    // the supplementary groups: root's to set, 32 at most
    g[0] = 10; g[1] = 100; g[2] = 5;
    said("setgroups(3, {10, 100, 5})", setgroups(3, g));
    said("getgroups(0, 0): how many", getgroups(0, 0));
    said("getgroups(2, buf): too few for 3", getgroups(2, g));
    k = 0;
    while (k < 40) { g[k] = k; ++k; }
    said("setgroups(33, ...): more than 32", setgroups(33, g));
    said("setgroups(-1, ...)", setgroups(0 - 1, g));
    n = getgroups(40, g);
    printf("groups kept: %d:", n);
    k = 0;
    while (k < n) { printf(" %d", g[k]); ++k; }
    printf("\n");
    said("setresuid(-2, -1, -1): no such id", setresuid(0 - 2, 0 - 1, 0 - 1));

    // a vfork child's own setuid, then exec: the child is 1000 and keeps the
    // groups; the parent is still root
    av[0] = "credtest"; av[1] = "show"; av[2] = "child"; av[3] = 0;
    printf("vfork child, setresgid(100...) and setresuid(1000...), exec: exit %d\n", child(av, 1));
    show("parent after");

    // a thread's seteuid is its process's
    thread_euid = 0 - 1;
    if (pthread_create(&th, 0, thread_main, 0) != 0) printf("thread: pthread_create failed\n");
    else {
        pthread_join(th, 0);
        printf("thread saw euid %d; its process now has euid %d\n", thread_euid, geteuid());
        said("seteuid(0), the saved id", seteuid(0));
    }

    // a non-root user's limits, in a child
    av[0] = "credtest"; av[1] = "drop"; av[2] = 0;
    printf("drop child: exit %d\n", child(av, 0));
    show("root at the end");
    printf("credtest: done\n");
    return 0;
}
