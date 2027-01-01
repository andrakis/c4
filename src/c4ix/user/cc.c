// C4IX userland: cc. Compiles C with c4sc -- c4lc, the optimising C
// compiler, compiled to an image -- where `c4sp c4lc.lisp` runs the same
// compiler interpreted, many times slower (docs/c4sc-design.md).
//
//   cc [-O] [-c] [-g] [-conforming] [-fno-builtin] [-fpic] [-mfuse] [-v]
//      [-stack bytes] [-I dir] [-D name[=value]] [-U name] [-l lib] [-o out] file.c...
//      (-IDIR, -DNAME and -UNAME joined, as well)
//
// c4lc's own preprocessor is always on (-P). After any -I given it
// searches /usr/include: C4IX's headers, and the repo's own beside them
// (u0.h, c4dos.h and the C versions of stdio.h and the rest), so the
// repo's programs (/usr/src/tests/mandel.c, ...) build as they are.
// Those headers ask __c4cc__ / C4CC whether they are building for the
// VM rather than natively, and cc always is, so both are defined -- as
// the Makefile does when c4lc builds them. Without -o a program is NAME.c4r in
// the working directory, NAME the first source's file name less .c; with
// -c each source becomes its own NAME.c4o.
//
// One source and no -l is a whole program, written by c4sc as c4lc
// writes one: a program that calls only c4's own library (printf, open,
// malloc, ...) needs nothing more. More sources, or -l, are compiled to
// objects in /tmp and joined by c4rlink:
//   -l c4ix          /usr/lib/libc4ix.c4l, linked in: C4IX's own calls
//   -l arc           /usr/lib/libarc.c4l (tar, gzip, crc32)
//   -l /lib/libc.c4s a shared library, loaded when the program starts
//                    (its callers are built -fno-builtin)
//
// -g gives each image a source map (c4sc's -g): which file and line each
// run of code came from, which the IDE's Code pane reads.
// -v prints each command before running it. The tools run on a task's
// default stack, 256 KB, and -stack gives more. c4sc needs a few KB of
// it: C4KE's kernel, src/c4ke/c4ke.c, peaks at 3.4 KB (2026-10-25). It
// spends about 108 bytes a struct member and 124 an else-if arm or a
// level of nesting, so only a generated source should need -stack. The
// 4 MB cc gave before was for a c4lc bug, g:resolvecode recursing once
// per instruction (fixed in 29cbac9).
//
// When the kernel stops a tool -- a stack overrun, a bad opcode -- it
// says why on the console, and a Terminal is not the console: cc
// finds that line in /var/log/kernel and says it too, rather than only that
// the source did not compile.
//
// ---- c99 ----
//
// Run as c99 (/bin/c99 is this program under that name), cc is driven as
// POSIX's c99 and gcc are, and builds against C4IX's libc
// (src/c4ix/libc), for configure scripts and the Makefiles they write:
//
//   c99 [-c|-E] [-o out] [-O[n]] [-g] [-s] [-static] [-shared] [-fpic] [-v]
//       [-I dir] [-D name[=value]] [-U name] [-L dir] [-l lib] file...
//
// - An input is known by its suffix: .c (or .i, or - for stdin) is
//   compiled; .a is an archive, ar's, whose members are linked only if they
//   define something wanted, as ld links an archive's; .c4s is a shared
//   library, loaded from /lib when the program starts; anything else (.o,
//   .c4o, .c4l) goes to c4rlink as it is. .s and .S are refused.
// - -c writes NAME.o in the working directory for each source, -E the
//   preprocessed text on stdout (c4sc's cpp mode), and otherwise the
//   inputs become a program, a.out without -o, which is always linked by
//   c4rlink against /lib/libc.c4s: a call to a function nothing defines
//   fails the link, as it does with ld. The program is made executable
//   (0755). -shared links a library instead (c4rlink -r), and only with it
//   do -fpic and -fPIC compile position-independent code: c4lc's reads
//   __c4_dbase, which only a shared library has, so a program cannot be
//   built from it. An object made -c -fPIC is an ordinary one, then, and
//   a library wants -shared given its sources. -s does nothing: a program
//   that uses libc.c4s keeps its symbols (c4rlink).
// - The headers are libc's: -I's directories, /usr/local/include if there
//   is one, then /usr/include/libc. -lNAME is libNAME.c4s (but not with
//   -static), libNAME.a or libNAME.c4l in -L's directories, /usr/local/lib,
//   /usr/lib and /lib; -lc, -lm, -lpthread, -lrt and -ldl are libc's and
//   name nothing more. A library not found fails the link.
// - Sources are compiled -conforming -fno-builtin (C's rules for
//   constants; libc's functions, not c4's), with __C4IX__, __c4ix__,
//   __unix__, __unix, __STDC__ (1) and __STDC_VERSION__ (199901L: what
//   autoconf's C99 program asks for c4lc has, VLAs and L"..." since
//   c4lc-design 14.28; not C11's _Alignas and the like) defined. Not
//   __GNUC__: c4lc has none of gcc's extensions.
// - gcc's flags that have nothing to do here are taken and ignored: -W...,
//   -w, -std=..., -ansi, -pedantic..., -pipe, -pthread, -f... (but
//   -fno-builtin, -funsigned-char and -fshort-enums), -m... (but c4lc's
//   -mfuse, -mcisc, -mfpu and -minline), -Wl,..., -MD,
//   -MMD, -MP and -MF/-MT/-MQ with theirs: no dependency file is written,
//   so automake's depcomp decides to track none. Any other flag, -M and
//   -S among them, is an error, as an unknown one is to gcc.
// - c4sc's and c4rlink's messages go to stderr: all of them when a tool
//   fails, its warnings when it does not. A compile that works says
//   nothing, as gcc's does.
// - -mlp64 (64-bit C4IX; plan-lp64 L3) compiles LP64, c4lc's 4-byte int,
//   and links LP64: -lNAME is looked for in /usr/local/lib/lp64,
//   /usr/lib/lp64 and /lib/lp64 first (after -L's directories, as gcc's
//   multilib directories), and the program loads /lib/lp64/libc.c4s.
//   c4rlink refuses a library of the other model. At 32 bits it changes
//   nothing. cc takes it too: -l NAME is /usr/lib/lp64/libNAME.c4l.
// - --version, -v alone, -dumpmachine and -print-prog-name=NAME answer as
//   gcc's do. The machine is c4m32-unknown-c4ix, or c4m64-unknown-c4ix at
//   64 bits.
#include "c4ix_user.h"

enum { MAXA = 64 };

static char *KLOG = "/var/log/kernel";

static char *flags[MAXA];        // passed to c4sc as they are
static int   nflags;
static char *srcs[MAXA];
static int   nsrc;
static char *libs[MAXA];
static int   nlib;
static int   verbose;
static int   stack;               // bytes, for each tool cc runs; 0 the default
static int   vfd = STDOUT;        // where -v says the commands: stderr for c99, as gcc
static int   lp64;                // -mlp64 at 64 bits: LP64's libraries (plan-lp64 L3)

static char *cat3(char *a, char *b, char *c) {
    char *p, *q;
    p = (char *)ualloc(ustrlen(a) + ustrlen(b) + ustrlen(c) + 1);
    q = ustrcpy(p, a);
    q = ustrcpy(q - 1, b);
    ustrcpy(q - 1, c);
    return p;
}

static int ends(char *s, char *suffix) {
    int n, m;
    n = ustrlen(s); m = ustrlen(suffix);
    return n >= m && !ustrcmp(s + n - m, suffix);
}

// A source's file name, less its directory and its .c, then ext.
static char *named(char *src, char *ext) {
    char *p, *b;
    int i, n;
    b = src;
    i = 0;
    while (src[i]) { if (src[i] == '/') b = src + i + 1; ++i; }
    n = ustrlen(b);
    if (ends(b, ".c")) n = n - 2;
    p = (char *)ualloc(n + ustrlen(ext) + 1);
    i = 0;
    while (i < n) { p[i] = b[i]; ++i; }
    ustrcpy(p + n, ext);
    return p;
}



// What the kernel said about task pid in /var/log/kernel past its first
// `from` bytes ("c4ix: task 8 (c4sc) overran its 1048576-byte stack;
// killing it"), said again here: 0 if it said nothing, 2 if it was a
// stack overrun, 1 for anything else. Only what was logged after the
// tool started counts: an older line may be about another task.
static int why(int pid, int from) {
    long st[4];
    int fd, n, k, id, said;
    char *log, *p, *q;
    if (from < 0 || ustat(KLOG, st) < 0 || st[1] <= from) return 0;
    if (!(log = (char *)ualloc(st[1] + 1))) return 0;
    if ((fd = uopen(KLOG, 0)) < 0) return 0;
    k = 0;
    while (k < st[1] && (n = uread(fd, log + k, st[1] - k)) > 0) k = k + n;
    uclose(fd);
    log[k] = 0;
    said = 0;
    p = log + from;
    while (*p) {
        q = p;
        while (*q && *q != 10) ++q;
        if (ustarts(p, "c4ix: task ")) {
            id = 0; n = 11;
            while (p[n] >= '0' && p[n] <= '9') { id = id * 10 + p[n] - '0'; ++n; }
            if (id == pid && p[n] == ' ') {
                k = *q; *q = 0;
                ufprintf(STDERR, "cc: the kernel said: %s\n", p + 6);   // less its "c4ix: "
                *q = k;
                said = 1;
                while (p < q && !ustarts(p, "overran")) ++p;
                if (p < q) said = 2;
            }
        }
        p = *q ? q + 1 : q;
    }
    return said;
}

// Runs a tool from /bin, as b4ke finds one, and answers its exit code.
static int run(char *prog, int argc, char **argv) {
    int pid, i, code, from;
    long st[4];
    from = ustat(KLOG, st) < 0 ? -1 : st[1];   // the log so far: not about this run
    if (verbose) {
        i = 0;
        while (i < argc) { ufprintf(vfd, i ? " %s" : "%s", argv[i]); ++i; }
        ufprintf(vfd, "\n");
    }
    pid = spawn(cat3("/bin/", prog, ""), argc, argv);
    if (pid == SPAWN_NOENT) pid = spawn(cat3(prog, ".c4r", ""), argc, argv);
    if (pid == SPAWN_NOENT) pid = spawn(cat3("c4ix-", prog, ".c4r"), argc, argv);
    if (pid == SPAWN_NOMEM) { ufprintf(STDERR, "cc: out of memory starting %s\n", prog); return 1; }
    if (pid == SPAWN_NOENT) { ufprintf(STDERR, "cc: cannot find %s\n", prog); return 1; }
    if (pid < 0) { ufprintf(STDERR, "cc: cannot load %s\n", prog); return 1; }
    code = uwait(pid);
    // a tool the kernel stopped: say what it said
    if (code < 0 && why(pid, from) == 2)
        ufprintf(STDERR, "cc: %s ran out of stack; -stack BYTES gives it more\n", prog);
    return code;
}

// c4sc's -C: the most cells its arena may grow to, as a number, or 0 for
// none. It is what memory has free as c4sc starts, the files' cache with
// it (the cache gives way), less an eighth of that, or 32 MB where that is
// more, for the rest: c4sc's own strings and tables, make, the shell (an
// eighth, so that a 32 or 64 MB machine keeps most of its memory for the
// compiler, as it had before there was a ceiling). Swap is not counted. Without it the arena,
// which grows to four times what is live, grew into swap until a plain
// malloc failed: perl's regcomp.c, 6 to 8 million cells live, in a 256 MB
// machine and in a 512 MB one (plan-perl P6, 2027-01-01). And no more
// than half the addresses a process has (spacekb): the arena's blocks, its
// strings and the file it reads must all fit in them. 0 when /proc/meminfo
// has no "free".
static char capnum[16];

// The addresses a process has, in KB: /proc/meminfo's "space" where the
// kernel gives it; else, at 32 bits under the MMU (a "frames" line), what
// mmu_init makes of the heap (HEAP KB): a window from the next 256 MB past
// memory to 1 GB, 256 MB at least, less the zone every space shares, a
// quarter of it and 64 MB at least (plan-procspace P4); -1 where there is
// no such limit (no MMU, user addresses physical, or 64 bits without the
// line). Since each process had a space of its own, c4sc's arena, sized
// by free memory alone, ran out of addresses before memory in a 512 MB
// machine (384 MB each): perl's regcomp.c, sv.c and POSIX.c stopped "out
// of memory copying string" and "file:read: cannot open file" (plan-perl,
// 2027-01-02), and passed in a 256 MB one, whose window is bigger
static int spacekb(int space, int heap, int frames) {
    int base, win, zone;
    if (space >= 0) return space;
    if (frames < 0 || heap < 0 || sizeof(long) != 4) return 0 - 1;
    if (heap > 1835008) return 0 - 1;        // past 0x70000000: no window
    base = (heap + 262143) / 262144 * 262144;
    if (base < 262144) base = 262144;
    win = 1048576 - base;
    if (win < 262144) win = 262144;
    zone = win / 4;
    if (zone < 65536) zone = 65536;
    return win - zone;
}

static char *cellcap() {
    char b[1024], *p, *name;
    int fd, n, got, v, fr, ca, sp, hp, fm;
    long c;
    if ((fd = uopen("/proc/meminfo", O_RD)) < 0) return 0;
    got = 0;
    while (got < 1023 && (n = uread(fd, b + got, 1023 - got)) > 0) got = got + n;
    uclose(fd);
    b[got] = 0;
    fr = ca = sp = hp = fm = 0 - 1;
    p = b;
    while (*p) {
        name = p;
        while (*p && *p != ' ') ++p;
        if (!*p) break;
        *p = 0; ++p;
        v = 0;
        while (*p >= '0' && *p <= '9') { v = v * 10 + *p - '0'; ++p; }
        while (*p && *p != '\n') ++p;
        if (*p) ++p;
        if (!ustrcmp(name, "free")) fr = v;
        else if (!ustrcmp(name, "cached")) ca = v;
        else if (!ustrcmp(name, "space")) sp = v;
        else if (!ustrcmp(name, "heap")) hp = v;
        else if (!ustrcmp(name, "frames")) fm = v;
    }
    if (fr < 0) return 0;
    // Free memory only, and a quarter of it left to the compiler's own
    // strings and code: the file cache (cached) is given back only as the
    // kernel's allocations find none, and with it counted, and an eighth
    // (at most 32 MB) left over, the arena took the rest and perl's
    // re_exec.c stopped "out of memory copying string" in a 512 MB
    // machine after six units had filled the cache (plan-perl P6, B)
    fr = fr - fr / 4;    // KB
    // and half the addresses, the other half the strings', the buffers'
    // and the program's
    if ((sp = spacekb(sp, hp, fm)) >= 0 && sp / 2 < fr) fr = sp / 2;
    // cells of four of c4sc's words, the machine's (sizeof(long): cc may be
    // LP64, c4sc is not); at least the arena's first block, 400000, and
    // at most what an int says
    c = (long)fr / (4 * (long)sizeof(long)) * 1024;
    if (c < 400000) c = 400000;
    if (c > 2147483647) c = 2147483647;
    return uitoa((int)c, capnum);
}

// c4sc compile ... src out, -c for an object.
static int compile(char *src, char *out, int obj) {
    char **av, *cap;
    int n, i;
    av = (char **)ualloc((nflags + 20) * sizeof(char *));
    n = 0;
    av[n] = "c4sc"; ++n;
    av[n] = "-c"; ++n;                // c4sp's heap, in cells: c4sc's, not cc's -c
    av[n] = "400000"; ++n;
    if ((cap = cellcap())) { av[n] = "-C"; ++n; av[n] = cap; ++n; }
    av[n] = "compile"; ++n;
    av[n] = "-P"; ++n;
    i = 0;
    while (i < nflags) { av[n] = flags[i]; ++n; ++i; }
    av[n] = "-I"; ++n;
    av[n] = "/usr/include"; ++n;
    av[n] = "-D"; ++n;
    av[n] = "C4CC=1"; ++n;
    av[n] = "-D"; ++n;
    av[n] = "__c4cc__=1"; ++n;
    if (obj) { av[n] = "-c"; ++n; }
    av[n] = src; ++n;
    av[n] = out; ++n;
    av[n] = 0;
    return run("c4sc", n, av);
}

// ---- c99 ----

enum { IN_SRC = 1, IN_FILE = 2, IN_AR = 3, IN_LIB = 4, IN_SO = 5 };

static char **gin;               // the inputs, in order: files, and -l names
static int   *gkind;             // each one's IN_*
static int    gnin;
static char **gfl;               // c4sc's flags: -I/-D/-U pairs, -O, -g, -f..., -m...
static int    gnfl;
static char **gldir;             // -L's directories
static int    gnldir;
static char **gtmp;              // files made in /tmp, removed at the end
static int    gntmp;
static int    gseq;

static int gquit(int code) {
    int k;
    k = 0;
    while (k < gntmp) { uunlink(gtmp[k]); ++k; }
    return code;
}

static int same(char *a, char *b) { return !ustrcmp(a, b); }

// a file in /tmp of this run's own: /tmp/.c99-PID-N EXT
static char *gtemp(char *ext) {
    char num[16], *p;
    p = (char *)ualloc(48 + ustrlen(ext));
    ustrcpy(p, "/tmp/.c99-");
    ustrcat(p, uitoa(getpid(), num));
    ustrcat(p, "-");
    ustrcat(p, uitoa(++gseq, num));
    ustrcat(p, ext);
    gtmp[gntmp] = p; ++gntmp;
    return p;
}

// all fd FD holds, nul-terminated; *len its size, CAP a first guess at it.
// 0 if there was not the memory
static char *slurpfd(int fd, int cap, int *len) {
    int n, k;
    char *b, *nb;
    if (!(b = (char *)ualloc(cap + 1))) return 0;
    k = 0;
    while ((n = uread(fd, b + k, cap - k)) > 0) {
        k = k + n;
        if (k == cap) {                     // stdin, or a file still growing
            if (!(nb = (char *)ualloc(cap * 2 + 1))) return 0;
            n = 0; while (n < k) { nb[n] = b[n]; ++n; }
            b = nb; cap = cap * 2;
        }
    }
    b[k] = 0;
    *len = k;
    return b;
}

// a whole file, as slurpfd; 0 if it cannot be read
static char *slurp(char *path, int *len) {
    long st[4];
    int fd;
    char *b;
    if ((fd = uopen(path, O_RD)) < 0) return 0;
    b = slurpfd(fd, ustat(path, st) < 0 || st[1] < 4096 ? 4096 : st[1] + 1, len);
    uclose(fd);
    return b;
}

static int spill(char *path, char *buf, int len) {
    int fd, n, k;
    if ((fd = uopen3(path, O_WR | O_CREATE | O_TRUNCATE, 420)) < 0) return -1;
    k = 0;
    while (k < len && (n = write(fd, buf + k, len - k)) > 0) k = k + n;
    uclose(fd);
    return k == len ? 0 : -1;
}

// runs PROG with its stdout in FILE
static int captured(char *prog, int argc, char **argv, char *file) {
    int fd, save, code;
    if ((fd = uopen3(file, O_WR | O_CREATE | O_TRUNCATE, 384)) < 0) {
        ufprintf(STDERR, "c99: cannot write %s\n", file);
        return 1;
    }
    save = udup(STDOUT);
    udup2(fd, STDOUT);
    uclose(fd);
    code = run(prog, argc, argv);
    udup2(save, STDOUT);
    uclose(save);
    return code;
}

// what a tool said in FILE, on stderr: every line when it failed, only its
// warnings when it did not; never c4sc's ";; c4lc: ..." reports, and less
// the "c4sc-host: " c4sc puts in front of c4lc's own "c4lc: ..."
static void relay(char *file, int failed) {
    int n, i, j, k, warn;
    char *b, *p;
    if (!(b = slurp(file, &n))) return;
    i = 0;
    while (i < n) {
        j = i;
        while (j < n && b[j] != 10) ++j;
        p = b + i;
        if (!ustarts(p, ";;")) {
            if (ustarts(p, "c4sc-host: ")) p = p + 11;
            warn = 0; k = p - b;
            while (k + 7 <= j && !warn) { if (!ustrncmp(b + k, "warning", 7)) warn = 1; ++k; }
            if (failed || warn) { write(STDERR, p, j - (p - b)); write(STDERR, "\n", 1); }
        }
        i = j + 1;
    }
}

static int wordbits() { return sizeof(long) * 8; }
static char *triple() { return wordbits() == 64 ? "c4m64-unknown-c4ix" : "c4m32-unknown-c4ix"; }

static int banner() {
    uprintf("c99 (C4IX: c4lc, compiled as c4sc) for %s\n", triple());
    uprintf("A gcc-style driver for C4IX's libc; c4lc has no GNU extensions.\n");
    return 0;
}

static void gflag(char *f) { gfl[gnfl] = f; ++gnfl; }
static void gflag2(char *f, char *v) { gfl[gnfl] = f; gfl[gnfl + 1] = v; gnfl = gnfl + 2; }

// c4sc's arguments for MODE (compile or cpp) on SRC, into av; their count
static int gargs(char **av, char *mode, char *src, char *out, int obj) {
    int n, i;
    long st[4];
    char *cap;
    n = 0;
    av[n] = "c4sc"; ++n;
    av[n] = "-c"; ++n;                // c4sp's heap, in cells (not c99's -c)
    av[n] = "400000"; ++n;
    if ((cap = cellcap())) { av[n] = "-C"; ++n; av[n] = cap; ++n; }
    av[n] = mode; ++n;
    if (same(mode, "compile")) { av[n] = "-P"; ++n; }
    av[n] = "-conforming"; ++n;
    av[n] = "-fno-builtin"; ++n;
    av[n] = "-D"; ++n; av[n] = "__C4IX__=1"; ++n;
    av[n] = "-D"; ++n; av[n] = "__c4ix__=1"; ++n;
    av[n] = "-D"; ++n; av[n] = "__unix__=1"; ++n;
    av[n] = "-D"; ++n; av[n] = "__unix=1"; ++n;
    av[n] = "-D"; ++n; av[n] = "__STDC__=1"; ++n;
    av[n] = "-D"; ++n; av[n] = "__STDC_VERSION__=199901L"; ++n;
    i = 0;
    while (i < gnfl) { av[n] = gfl[i]; ++n; ++i; }
    if (ustat("/usr/local/include", st) == 0 && st[0] == 1) { av[n] = "-I"; ++n; av[n] = "/usr/local/include"; ++n; }
    av[n] = "-I"; ++n;
    av[n] = "/usr/include/libc"; ++n;
    if (obj) { av[n] = "-c"; ++n; }
    av[n] = src; ++n;
    if (out) { av[n] = out; ++n; }
    av[n] = 0;
    return n;
}

static int gcompile(char *src, char *out) {
    char **av, *log;
    int n, code;
    av = (char **)ualloc((gnfl + 40) * sizeof(char *));
    n = gargs(av, "compile", src, out, 1);
    log = gtemp(".log");
    code = captured("c4sc", n, av, log);
    relay(log, code != 0);
    return code ? 1 : 0;
}

// -E: SRC preprocessed, onto fd TO
static int gcpp(char *src, int to) {
    char **av, *log, *b;
    int n, code, len;
    av = (char **)ualloc((gnfl + 40) * sizeof(char *));
    n = gargs(av, "cpp", src, 0, 0);
    log = gtemp(".i");
    code = captured("c4sc", n, av, log);
    if (code) { relay(log, 1); return 1; }
    if ((b = slurp(log, &len))) write(to, b, len);
    return 0;
}

// an archive's members, each now a file in /tmp, onto MEM from N on, to be
// linked only if wanted: their count now, or -1 if AR is not an archive
static int unpack(char *ar, char **mem, int n) {
    char *b, *h, *p;
    int len, pos, sz, d, dl, k;
    if (!(b = slurp(ar, &len))) { ufprintf(STDERR, "c99: cannot read %s\n", ar); return -1; }
    if (len < 8 || ustrncmp(b, "!<arch>\n", 8)) { ufprintf(STDERR, "c99: %s is not an archive\n", ar); return -1; }
    pos = 8;
    while (pos + 60 <= len) {
        h = b + pos;
        sz = 0; k = 48;
        while (k < 58 && h[k] >= '0' && h[k] <= '9') { sz = sz * 10 + h[k] - '0'; ++k; }
        d = pos + 60; dl = sz;
        if (d + dl > len) { ufprintf(STDERR, "c99: %s is cut short\n", ar); return -1; }
        // the symbol table (/ or /SYM64/), the long names (//), BSD's __.SYMDEF
        if ((h[0] == '/' && (h[1] == ' ' || h[1] == '/' || h[1] == 'S')) || ustarts(h, "__.SYMDEF")) ;
        else {
            if (ustarts(h, "#1/")) {               // BSD: the name first in the data
                k = 3; sz = 0;
                while (h[k] >= '0' && h[k] <= '9') { sz = sz * 10 + h[k] - '0'; ++k; }
                d = d + sz; dl = dl - sz;
            }
            p = gtemp(".o");
            if (spill(p, b + d, dl) < 0) { ufprintf(STDERR, "c99: cannot write %s\n", p); return -1; }
            mem[n] = p; ++n;
        }
        pos = d + dl + ((d + dl) & 1);     // members start on even offsets
    }
    return n;
}

// -lNAME's file, or 0; *lib 1 if it is libc's own (nothing to link)
static char *findlib(char *name, int noshared, int *libc) {
    char *dirs[6], *p, *ext[3];
    int d, e;
    long st[4];
    int nd, ns;
    *libc = 0;
    // an LP64 link's own directories first (plan-lp64 Q9: two copies of the
    // libraries while programs move), then the ILP64 ones
    ns = 0;
    if (lp64) { dirs[0] = "/usr/local/lib/lp64"; dirs[1] = "/usr/lib/lp64"; dirs[2] = "/lib/lp64"; ns = 3; }
    dirs[ns] = "/usr/local/lib"; dirs[ns + 1] = "/usr/lib"; dirs[ns + 2] = "/lib";
    ns = ns + 3;
    ext[0] = ".c4s"; ext[1] = ".a"; ext[2] = ".c4l";
    nd = gnldir + ns;
    d = 0;
    while (d < nd) {
        e = noshared ? 1 : 0;
        while (e < 3) {
            p = (char *)ualloc(ustrlen(d < gnldir ? gldir[d] : dirs[d - gnldir]) + ustrlen(name) + 12);
            ustrcpy(p, d < gnldir ? gldir[d] : dirs[d - gnldir]);
            ustrcat(p, "/lib");
            ustrcat(p, name);
            ustrcat(p, ext[e]);
            if (ustat(p, st) == 0 && st[0] == 2) return p;
            ++e;
        }
        ++d;
    }
    if (same(name, "c") || same(name, "m") || same(name, "pthread") || same(name, "rt") || same(name, "dl")) *libc = 1;
    return 0;
}

static int gmain(int argc, char **argv) {
    int i, k, n, mode, pic, noshared, shared, code, libc, nsrc, nlink, fd, len;
    char *a, *v, *out, **av, **obj, **mem, *p, *b;

    gin = (char **)ualloc((argc + 1) * sizeof(char *));
    gkind = (int *)ualloc((argc + 1) * sizeof(int));
    gfl = (char **)ualloc((2 * argc + 8) * sizeof(char *));
    gldir = (char **)ualloc((argc + 1) * sizeof(char *));
    gtmp = (char **)ualloc(4096 * sizeof(char *));
    vfd = STDERR;
    out = 0; mode = 0; pic = 0; noshared = 0; shared = 0;
    i = 1;
    while (i < argc) {
        a = argv[i];
        v = i + 1 < argc ? argv[i + 1] : 0;   // a flag's argument, when it is the next word
        if (a[0] != '-' || !a[1]) {
            gin[gnin] = a;
            if (same(a, "-") || ends(a, ".c") || ends(a, ".i")) gkind[gnin] = IN_SRC;
            else if (ends(a, ".s") || ends(a, ".S")) { ufprintf(STDERR, "c99: %s: no assembler here\n", a); return 1; }
            else if (ends(a, ".a")) gkind[gnin] = IN_AR;
            else if (ends(a, ".c4s")) gkind[gnin] = IN_SO;
            else gkind[gnin] = IN_FILE;
            ++gnin; ++i;
            continue;
        }
        k = 1;     // words this flag takes
        if (same(a, "-o")) { if (!v) goto missing; out = v; k = 2; }
        else if (same(a, "-c")) mode = 'c';
        else if (same(a, "-E")) mode = 'E';
        else if ((a[1] == 'I' || a[1] == 'D' || a[1] == 'U') && a[2]) gflag2(a[1] == 'I' ? "-I" : a[1] == 'D' ? "-D" : "-U", a + 2);
        else if (same(a, "-I") || same(a, "-D") || same(a, "-U")) { if (!v) goto missing; gflag2(a, v); k = 2; }
        else if (same(a, "-isystem") || same(a, "-idirafter") || same(a, "-iquote")) { if (!v) goto missing; gflag2("-I", v); k = 2; }
        else if (a[1] == 'L') {
            if (a[2]) gldir[gnldir] = a + 2;
            else { if (!v) goto missing; gldir[gnldir] = v; k = 2; }
            ++gnldir;
        }
        else if (a[1] == 'l') {
            if (a[2]) gin[gnin] = a + 2;
            else { if (!v) goto missing; gin[gnin] = v; k = 2; }
            gkind[gnin] = IN_LIB; ++gnin;
        }
        else if (a[1] == 'O') { if (!same(a, "-O0") && !same(a, "-Og")) gflag("-O"); }
        else if (a[1] == 'g' && (!a[2] || a[2] == 'g' || (a[2] >= '1' && a[2] <= '3') || ustarts(a, "-gdwarf"))) gflag("-g");
        else if (same(a, "-g0")) ;
        else if (same(a, "-s")) { }
        else if (same(a, "-static")) noshared = 1;
        else if (same(a, "-shared")) shared = 1;
        else if (same(a, "-v")) verbose = 1;
        else if (same(a, "--version")) return banner();
        else if (same(a, "-dumpmachine")) { uprintf("%s\n", triple()); return 0; }
        else if (ustarts(a, "-print-prog-name=")) { uprintf("%s\n", a + 17); return 0; }
        else if (same(a, "-fpic") || same(a, "-fPIC")) pic = 1;
        else if (same(a, "-fno-builtin") || same(a, "-funsigned-char") || same(a, "-fshort-enums")) gflag(a);
        else if (a[1] == 'f') ;
        else if (same(a, "-mfuse") || same(a, "-mcisc") || same(a, "-mfpu") || same(a, "-minline")) gflag(a);
        else if (same(a, "-mlp64")) { gflag(a); lp64 = wordbits() == 64; }
        else if (a[1] == 'm') ;
        else if (ustarts(a, "-Wl,")) { }
        else if (a[1] == 'W' || same(a, "-w") || same(a, "-ansi") || same(a, "-pipe") || same(a, "-pthread") ||
                 ustarts(a, "-std=") || ustarts(a, "-pedantic") || same(a, "-rdynamic") || same(a, "-conforming") || same(a, "-P")) ;
        else if (same(a, "-MD") || same(a, "-MMD") || same(a, "-MP")) ;
        else if (same(a, "-MF") || same(a, "-MT") || same(a, "-MQ")) { if (!v) goto missing; k = 2; }
        else if (same(a, "-x")) {
            if (!v) goto missing;
            if (!same(v, "c") && !same(v, "none")) { ufprintf(STDERR, "c99: -x %s: only C here\n", v); return 1; }
            k = 2;
        }
        else if (same(a, "-stack")) {
            if (!v) goto missing;
            stack = uatoi(v);
            if (stack <= 0) { ufprintf(STDERR, "c99: -stack %s\n", v); return 1; }
            k = 2;
        }
        else { ufprintf(STDERR, "c99: unknown flag %s\n", a); return 1; }
        i = i + k;
    }

    // position-independent code only for a shared library (above)
    if (pic && shared) gflag("-fpic");

    nsrc = 0; k = 0;
    while (k < gnin) { if (gkind[k] == IN_SRC) ++nsrc; ++k; }
    if (!gnin) {
        if (verbose) return banner();
        ufprintf(STDERR, "c99: no input files\n");
        return 1;
    }
    if (ustack(stack) < 0) { ufprintf(STDERR, "c99: -stack %d is more than a task may have\n", stack); return 1; }

    // - is stdin: a source in /tmp
    k = 0;
    while (k < gnin) {
        if (gkind[k] == IN_SRC && same(gin[k], "-")) {
            if (!(b = slurpfd(STDIN, 4096, &len))) { ufprintf(STDERR, "c99: out of memory reading stdin\n"); return gquit(1); }
            p = gtemp(".c");
            if (spill(p, b, len) < 0) { ufprintf(STDERR, "c99: cannot write %s\n", p); return gquit(1); }
            gin[k] = p;
        }
        ++k;
    }

    if (mode == 'E') {
        fd = STDOUT;
        if (out && (fd = uopen3(out, O_WR | O_CREATE | O_TRUNCATE, 420)) < 0) {
            ufprintf(STDERR, "c99: cannot write %s\n", out);
            return gquit(1);
        }
        code = 0; k = 0;
        while (k < gnin && !code) { if (gkind[k] == IN_SRC) code = gcpp(gin[k], fd); ++k; }
        if (out) uclose(fd);
        return gquit(code);
    }

    if (mode == 'c') {
        if (out && nsrc > 1) { ufprintf(STDERR, "c99: -c -o names one object, and there are %d sources\n", nsrc); return 1; }
        code = 0; k = 0;
        while (k < gnin && !code) {
            if (gkind[k] == IN_SRC) code = gcompile(gin[k], out ? out : named(gin[k], ".o"));
            ++k;
        }
        return gquit(code);
    }

    // a program (or with -shared a library): each source compiled to /tmp,
    // archives unpacked, -l found; then c4rlink
    obj = (char **)ualloc((gnin + 1) * sizeof(char *));
    mem = (char **)ualloc(4096 * sizeof(char *));
    av = (char **)ualloc((gnin + 4096 + 16) * sizeof(char *));
    n = 0; nlink = 0;
    k = 0;
    while (k < gnin) {
        a = gin[k];
        if (gkind[k] == IN_SRC) {
            p = gtemp(".o");
            if (gcompile(a, p)) return gquit(1);
            obj[nlink] = p; ++nlink;
        }
        else if (gkind[k] == IN_FILE) { obj[nlink] = a; ++nlink; }
        else if (gkind[k] == IN_AR) { if ((n = unpack(a, mem, n)) < 0) return gquit(1); }
        else if (gkind[k] == IN_LIB) {
            p = findlib(a, noshared, &libc);
            if (!p && !libc) { ufprintf(STDERR, "c99: cannot find -l%s\n", a); return gquit(1); }
            if (p && ends(p, ".a")) { if ((n = unpack(p, mem, n)) < 0) return gquit(1); }
            else if (p && ends(p, ".c4s")) { gin[k] = p; gkind[k] = IN_SO; }
            else if (p) { mem[n] = p; ++n; }
        }
        ++k;
    }
    i = 0;
    av[i] = "c4rlink"; ++i;
    if (shared) { av[i] = "-r"; ++i; }
    k = 0;
    while (k < nlink) { av[i] = obj[k]; ++i; ++k; }
    if (n) {
        av[i] = "--start-lib"; ++i;
        k = 0;
        while (k < n) { av[i] = mem[k]; ++i; ++k; }
        av[i] = "--end-lib"; ++i;
    }
    k = 0;
    while (k < gnin) { if (gkind[k] == IN_SO) { av[i] = "-l"; ++i; av[i] = gin[k]; ++i; } ++k; }
    if (!shared) { av[i] = "-l"; ++i; av[i] = lp64 ? "/lib/lp64/libc.c4s" : "/lib/libc.c4s"; ++i; }
    if (!out) out = "a.out";
    av[i] = "-o"; ++i;
    av[i] = out; ++i;
    av[i] = 0;
    p = gtemp(".log");
    code = captured("c4rlink", i, av, p);
    relay(p, code != 0);
    if (code) { uunlink(out); return gquit(1); }
    if (!shared) uchmod(out, 493);         // 0755
    return gquit(0);

missing:
    ufprintf(STDERR, "c99: %s needs an argument\n", a);
    return 1;
}

static int usage() {
    ufprintf(STDERR, "usage: cc [-O] [-c] [-g] [-conforming] [-fno-builtin] [-fpic] [-mfuse] [-v]\n");
    ufprintf(STDERR, "          [-stack bytes] [-I dir] [-D name[=value]] [-U name] [-l lib] [-o out] file.c...\n");
    return 2;
}

int main(int argc, char **argv) {
    int i, k, code, objonly, link, n;
    char *a, *out, **objs, **av;

    // by the name it was run as: c99 is the gcc-style driver
    a = argv[0]; k = 0;
    while (argv[0][k]) { if (argv[0][k] == '/') a = argv[0] + k + 1; ++k; }
    if (same(a, "c99") || same(a, "c99.c4r") || same(a, "c4ix-c99.c4r")) return gmain(argc, argv);

    out = 0; objonly = 0;
    i = 1;
    while (i < argc) {
        a = argv[i];
        if (!ustrcmp(a, "-o") && i + 1 < argc) { out = argv[i + 1]; i = i + 2; }
        else if ((!ustrcmp(a, "-I") || !ustrcmp(a, "-D") || !ustrcmp(a, "-U")) && i + 1 < argc && nflags + 2 < MAXA) {
            flags[nflags] = a; flags[nflags + 1] = argv[i + 1]; nflags = nflags + 2; i = i + 2;
        } else if ((a[0] == '-' && (a[1] == 'I' || a[1] == 'D' || a[1] == 'U') && a[2]) && nflags + 2 < MAXA) {
            flags[nflags] = a[1] == 'I' ? "-I" : a[1] == 'D' ? "-D" : "-U"; flags[nflags + 1] = a + 2; nflags = nflags + 2; ++i;
        } else if (!ustrcmp(a, "-l") && i + 1 < argc && nlib < MAXA) { libs[nlib] = argv[i + 1]; ++nlib; i = i + 2; }
        else if (a[0] == '-' && a[1] == 'l' && a[2] && nlib < MAXA) { libs[nlib] = a + 2; ++nlib; ++i; }
        else if (!ustrcmp(a, "-c")) { objonly = 1; ++i; }
        else if (!ustrcmp(a, "-v")) { verbose = 1; ++i; }
        else if (!ustrcmp(a, "-stack") && i + 1 < argc) {
            stack = 0; k = 0;
            while (argv[i + 1][k] >= '0' && argv[i + 1][k] <= '9') { stack = stack * 10 + argv[i + 1][k] - '0'; ++k; }
            if (!stack || argv[i + 1][k]) return usage();
            i = i + 2;
        }
        else if (!ustrcmp(a, "-P")) ++i;          // always on
        else if (a[0] == '-' && nflags < MAXA) {
            if (!ustrcmp(a, "-mlp64") && wordbits() == 64) lp64 = 1;
            flags[nflags] = a; ++nflags; ++i;
        }
        else if (a[0] != '-' && nsrc < MAXA) { srcs[nsrc] = a; ++nsrc; ++i; }
        else return usage();
    }
    if (!nsrc) return usage();
    if (objonly && out && nsrc > 1) { ufprintf(STDERR, "cc: -c -o names one object, and there are %d sources\n", nsrc); return 2; }

    link = !objonly && (nsrc > 1 || nlib > 0);
    if (!out && !objonly) out = named(srcs[0], ".c4r");
    if (ustack(stack) < 0) { ufprintf(STDERR, "cc: -stack %d is more than a task may have\n", stack); return 2; }

    if (!link) {
        k = 0;
        while (k < nsrc) {
            if (objonly) code = compile(srcs[k], out ? out : named(srcs[k], ".c4o"), 1);
            else code = compile(srcs[k], out, 0);
            if (code) { ufprintf(STDERR, "cc: %s did not compile\n", srcs[k]); return 1; }
            ++k;
        }
        return 0;
    }

    // objects in /tmp, then c4rlink: objects, libraries, -o out
    objs = (char **)ualloc(nsrc * sizeof(char *));
    code = 0;
    k = 0;
    while (k < nsrc && !code) {
        objs[k] = cat3("/tmp/.cc-", named(srcs[k], ".c4o"), "");
        if ((code = compile(srcs[k], objs[k], 1))) ufprintf(STDERR, "cc: %s did not compile\n", srcs[k]);
        ++k;
    }
    n = k;
    if (!code) {
        av = (char **)ualloc((nsrc + 2 * nlib + 5) * sizeof(char *));
        i = 0;
        av[i] = "c4rlink"; ++i;
        k = 0;
        while (k < nsrc) { av[i] = objs[k]; ++i; ++k; }
        k = 0;
        while (k < nlib) {
            a = libs[k];
            if (ends(a, ".c4s")) { av[i] = "-l"; ++i; av[i] = a; ++i; }
            else if (ends(a, ".c4l") || ends(a, ".c4o")) { av[i] = a; ++i; }
            else { av[i] = cat3(lp64 ? "/usr/lib/lp64/lib" : "/usr/lib/lib", a, ".c4l"); ++i; }
            ++k;
        }
        av[i] = "-o"; ++i;
        av[i] = out; ++i;
        av[i] = 0;
        if ((code = run("c4rlink", i, av))) ufprintf(STDERR, "cc: %s did not link\n", out);
    }
    k = 0;
    while (k < n) { uunlink(objs[k]); ++k; }
    return code ? 1 : 0;
}
