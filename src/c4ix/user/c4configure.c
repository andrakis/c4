// C4IX userland: c4configure -- a package's ./configure, run as C4IX runs
// one (configure-investigation.md, step 4).
//
//   c4configure [ARG...]     ./configure ARG..., under ash
//
// - config.guess and config.sub: a package's own know no C4IX, and its
//   configure stops ("unable to guess system type"). Each found, here or a
//   directory down (build-aux, config, ...), is made /usr/share/misc's,
//   which know it: c4m32-unknown-c4ix and c4m64-unknown-c4ix, the machine
//   uname -m says. As distributions do.
// - CONFIG_SHELL and SHELL are /bin/ash: configure runs its helpers
//   (config.guess, config.status, libtool) with $SHELL, and /bin/sh is
//   C4IX's own shell, which is no POSIX one.
// - PATH has /usr/busybox/mmu/bin and /usr/busybox/bin first, the tools a
//   configure script calls (sed, awk, expr, ...): only while it runs.
// - CC is c99, cc driven as gcc is, unless CC is set.
// - CONFIG_SITE is /usr/share/misc/config.site, unless it is set: what
//   configure's own probes get wrong on C4IX (that the calls libc.h
//   renames at 32 bits are there: plan-buildtools.md T1).
// - --disable-dependency-tracking first, where the script knows it and
//   no ARG names it: automake's tracking needs GNU make, which C4IX has
//   not, and config.status stops at its depfiles step without it.
//
// Then ash ./configure ARG..., its status configure's (128 + N for a
// signal N), with a stack of CFG_STACK bytes: a task's 256 KB was too few
// for ash running a big configure (MySQL 5.1's config.status, its long
// here-documents, overran it: study-mariadb.md, gap T6). ash runs in a
// vfork child, whose exec takes the stack its parent asked for (sys.c).
// The MMU's: ash forks.
#include "c4ix_user.h"

enum { PATHW = 512, NENV = 256, CFG_STACK = 4194304 };

static char *MISC = "/usr/share/misc/";

static char *cat3(char *a, char *b, char *c) {
    char *p;
    p = (char *)ualloc(ustrlen(a) + ustrlen(b) + ustrlen(c) + 1);
    ustrcpy(p, a); ustrcat(p, b); ustrcat(p, c);
    return p;
}

// all of file P, *len its size; 0 if it cannot be read
static char *slurp(char *p, int *len) {
    long st[4];
    int fd, k, n;
    char *b;
    if (ustat(p, st) < 0 || st[0] != 2) return 0;
    if ((fd = uopen(p, O_RD)) < 0) return 0;
    if (!(b = (char *)ualloc(st[1] + 1))) { uclose(fd); return 0; }
    k = 0;
    while (k < st[1] && (n = uread(fd, b + k, st[1] - k)) > 0) k = k + n;
    uclose(fd);
    *len = k;
    return b;
}

// P, a package's NAME (config.guess or config.sub), made C4IX's own copy
static void refresh(char *p, char *name) {
    long st[4];
    int n, m, fd, k, w;
    char *ours, *theirs;
    if (ustat(p, st) < 0 || st[0] != 2) return;
    if (!(ours = slurp(cat3(MISC, name, ""), &n))) {
        ufprintf(STDERR, "c4configure: %s%s is not there: %s left as it is\n", MISC, name, p);
        return;
    }
    theirs = slurp(p, &m);
    if (theirs && m == n) {
        k = 0;
        while (k < n && ours[k] == theirs[k]) ++k;
        if (k == n) return;                 // C4IX's already
    }
    if ((fd = uopen3(p, O_WR | O_CREATE | O_TRUNCATE, 493)) < 0) {
        ufprintf(STDERR, "c4configure: cannot write %s\n", p);
        return;
    }
    k = 0;
    while (k < n && (w = write(fd, ours + k, n - k)) > 0) k = k + w;
    uclose(fd);
    uchmod(p, 493);
    uprintf("c4configure: %s: C4IX's\n", p);
}

static void refresh2(char *dir) {
    refresh(cat3(dir, "/", "config.guess"), "config.guess");
    refresh(cat3(dir, "/", "config.sub"), "config.sub");
}

// whether S (N bytes) holds W
static int has(char *s, int n, char *w) {
    int i, j, m;
    m = ustrlen(w);
    i = 0;
    while (i + m <= n) {
        j = 0;
        while (j < m && s[i + j] == w[j]) ++j;
        if (j == m) return 1;
        ++i;
    }
    return 0;
}

// NAME=... in e
static int isvar(char *e, char *name) {
    int n;
    n = ustrlen(name);
    return !ustrncmp(e, name, n) && e[n] == '=';
}

int main(int argc, char **argv) {
    long st[4];
    int i, k, r, n, dt, pid;
    long ws[2];
    char name[PATHW], **env, **old, **av, *path, *cc, *s;
    int site;

    if (ustat("configure", st) < 0 || st[0] != 2) {
        ufprintf(STDERR, "c4configure: no ./configure here\n");
        return 1;
    }
    refresh2(".");
    i = 0;
    while ((r = udirent(".", i, name)) >= 0) {
        if (r == 1 && name[0] != '.') refresh2(name);
        ++i;
    }

    // the environment: this one's, but for what is set here
    old = uenviron();
    env = (char **)ualloc(NENV * sizeof(char *));
    path = "/bin";
    cc = 0;
    site = 0;
    k = 0;
    while (old && *old && k < NENV - 7) {
        if (isvar(*old, "CONFIG_SITE")) site = 1;
        if (isvar(*old, "PATH")) path = *old + 5;
        else if (isvar(*old, "CC")) { cc = *old; env[k] = *old; ++k; }
        else if (!isvar(*old, "SHELL") && !isvar(*old, "CONFIG_SHELL")) { env[k] = *old; ++k; }
        ++old;
    }
    env[k] = cat3("PATH=/usr/busybox/mmu/bin:/usr/busybox/bin:", path, ""); ++k;
    env[k] = "CONFIG_SHELL=/bin/ash"; ++k;
    env[k] = "SHELL=/bin/ash"; ++k;
    if (!cc) { env[k] = "CC=c99"; ++k; }
    if (!site && ustat("/usr/share/misc/config.site", st) == 0) { env[k] = "CONFIG_SITE=/usr/share/misc/config.site"; ++k; }
    env[k] = 0;

    // --disable-dependency-tracking, where configure has it and ARG... not
    dt = (s = slurp("configure", &n)) && has(s, n, "disable-dependency-tracking");
    i = 1;
    while (dt && i < argc) { if (has(argv[i], ustrlen(argv[i]), "dependency-tracking")) dt = 0; ++i; }
    av = (char **)ualloc((argc + 4) * sizeof(char *));
    av[0] = "ash";
    av[1] = "./configure";
    k = 2;
    if (dt) { av[k] = "--disable-dependency-tracking"; ++k; }
    i = 1;
    while (i < argc) { av[k] = argv[i]; ++k; ++i; }
    av[k] = 0;
    if (ustack(CFG_STACK) < 0 || (pid = vfork()) < 0) {
        // no bigger stack, or no vfork: ash in this task, with its stack
        uexecve("/bin/ash", av, env);
        ufprintf(STDERR, "c4configure: cannot run /bin/ash (it needs the MMU)\n");
        return 1;
    }
    if (pid == 0) {
        uexecve("/bin/ash", av, env);
        ufprintf(STDERR, "c4configure: cannot run /bin/ash (it needs the MMU)\n");
        uexit(127);
    }
    ws[0] = 0; ws[1] = 0;
    if (uwaitpid(pid, ws, 0) < 0) return 1;
    return ws[1] ? 128 + ws[1] : ws[0];
}
