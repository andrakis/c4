//
// C4IX init: the first task, and the kernel's command line.
//
// With no arguments it boots to a shell, because that is what anyone
// running this actually wants; `--demo` asks for the guided tour and
// `--help` lists the rest. init_usage() is the authority on all of
// it -- keep the two in step.
//
// The tour has three acts:
//   1. Cooperative ping/pong -- two tasks yielding explicitly. Runs
//      under sched_lock so the interleaving is pure round-robin on
//      both hosts and the output pins exactly.
//   2. Preemption proof (c4m only) -- two busy tasks that never
//      yield, each sampling the other's progress counter halfway
//      through its own loop. Only preemption can interleave them, so
//      "saw the other side mid-run" is the boolean that gets printed
//      -- no interleaving-sensitive output, the pin survives codegen
//      changes shifting cycle counts.
//   3. Spawn -- load a .c4r from the host filesystem (kernel argv[1]
//      if present), run it as a task, wait for its exit code.
//

#include "c4ix.h"

static int pp_rounds;

static int ping_task(int argc, int argv) {
    int i;
    // Masked, so the only switch is the yield: the mask is each task's
    // own (sched.c), and init's does not reach this one -- unmasked, a
    // preemption tick landing between the print and the yield reordered
    // the lines, as code anywhere moved the cycle counts.
    sched_lock();
    i = 0;
    while (i < argc) {
        kprintf("ping %d\n", i);
        sched_yield();
        ++i;
    }
    sched_unlock();
    return 100 + argc;
}

static int pong_task(int argc, int argv) {
    int i;
    // Masked, so the only switch is the yield: the mask is each task's
    // own (sched.c), and init's does not reach this one -- unmasked, a
    // preemption tick landing between the print and the yield reordered
    // the lines, as code anywhere moved the cycle counts.
    sched_lock();
    i = 0;
    while (i < argc) {
        kprintf("pong %d\n", i);
        sched_yield();
        ++i;
    }
    sched_unlock();
    return 200 + argc;
}

// busy tasks: no yields, just work and one mid-run sample of the
// other side's progress
static int busy_a_n;
static int busy_b_n;
static int busy_a_saw;
static int busy_b_saw;

enum { BUSY_SPIN = 60000 };

static int busy_a(int argc, int argv) {
    int i;
    i = 0;
    while (i < BUSY_SPIN) {
        busy_a_n = busy_a_n + 1;
        if (i == BUSY_SPIN / 2) busy_a_saw = busy_b_n;
        ++i;
    }
    return 0;
}

static int busy_b(int argc, int argv) {
    int i;
    i = 0;
    while (i < BUSY_SPIN) {
        busy_b_n = busy_b_n + 1;
        if (i == BUSY_SPIN / 2) busy_b_saw = busy_a_n;
        ++i;
    }
    return 0;
}

// ---- X3: the IO layer, doing a shell's job by hand ----

// A RAM file is ordinary storage behind the same fd calls: open it,
// write it, close it, open it again and read it back.
static void io_ramfile() {
    char buf[64];
    int fd, n;

    if ((fd = sys_open("/tmp/note", C4IX_O_WRONLY + C4IX_O_CREAT)) < 0) {
        kputs("init: cannot create /tmp/note\n");
        return;
    }
    sys_write(fd, "written to a ram file\n", 22);
    sys_close(fd);

    if ((fd = sys_open("/tmp/note", C4IX_O_RDONLY)) < 0) {
        kputs("init: cannot reopen /tmp/note\n");
        return;
    }
    n = sys_read(fd, buf, 64);
    sys_close(fd);
    kprintf("init: read %d bytes back: ", n);
    sys_write(FD_STDOUT, buf, n);
}

// Redirection, exactly as a shell does it and with no fork in sight:
// point our own fd 1 at a file, spawn, then put fd 1 back. The child
// inherits the table, so its output lands in the file -- and the
// child here is c4ix-hello.c4r, which calls printf directly and has
// never heard of C4IX. Under protected mode that printf traps and
// the kernel writes it wherever fd 1 now points.
static void io_redirect(char *prog) {
    struct task *t;
    int fd, saved;

    if ((fd = sys_open("/tmp/out", C4IX_O_WRONLY + C4IX_O_CREAT + C4IX_O_TRUNC)) < 0) {
        kputs("init: cannot create /tmp/out\n");
        return;
    }
    // Announce this BEFORE the redirection, not after. From here until
    // the child exits, everything it prints goes into the file -- so
    // if the caller's program list is short enough that something
    // interactive lands in this slot, the terminal falls silent with
    // no explanation and looks hung. It is not hung; the child is
    // waiting to be typed at, and its prompt went into /tmp/out.
    kprintf("init: running '%s' with fd 1 redirected into /tmp/out\n", prog);
    saved = sys_dup(FD_STDOUT);
    sys_dup2(fd, FD_STDOUT);
    t = task_spawn(prog, 1, 0);
    sys_dup2(saved, FD_STDOUT);      // restore before anything prints
    sys_close(saved);
    sys_close(fd);
    if (!t) { kprintf("init: spawn of '%s' failed\n", prog); return; }
    task_wait(t);

    kprintf("init: '%s' ran with fd 1 redirected; /tmp/out holds %d bytes:\n",
        prog, vfs_size("/tmp/out"));
    vfs_dump("/tmp/out");
    // Without protected mode a raw printf never reaches the kernel,
    // so there is nothing to redirect. Saying so beats an empty file
    // that looks like a bug.
    if (vfs_size("/tmp/out") == 0)
        kputs("init: (empty: this host has no protected mode, so a raw printf bypasses fd 1)\n");
}

// A pipeline: writer's fd 1 and reader's fd 0 are the two ends of
// one pipe. The reader blocks on the empty pipe until the writer
// produces -- and its read syscall is restarted, not resumed.
static void io_pipeline(char *wprog, char *rprog) {
    struct task *w, *r;
    int p[2], saved_out, saved_in;
    char *wargv[4];

    if (sys_pipe(p) < 0) { kputs("init: pipe failed\n"); return; }

    wargv[0] = wprog;
    wargv[1] = "piped";
    wargv[2] = "through";
    wargv[3] = 0;

    saved_out = sys_dup(FD_STDOUT);
    sys_dup2(p[1], FD_STDOUT);
    w = task_spawn(wprog, 3, (int)wargv);
    sys_dup2(saved_out, FD_STDOUT);
    sys_close(saved_out);

    // The write end must be gone from OUR table before the reader is
    // spawned, or the reader inherits a copy of it and then waits
    // forever for an end of file it is itself holding open. Every
    // shell has this bug once.
    sys_close(p[1]);

    saved_in = sys_dup(FD_STDIN);
    sys_dup2(p[0], FD_STDIN);
    r = task_spawn(rprog, 1, 0);
    sys_dup2(saved_in, FD_STDIN);
    sys_close(saved_in);
    sys_close(p[0]);

    if (!w || !r) { kputs("init: pipeline spawn failed\n"); return; }
    task_wait(w);
    task_wait(r);
}

// X4: hand the whole job over to a shell. init stops being the thing
// that wires up pipes and redirections by hand -- it just starts
// c4ix-sh on a script, and the shell does all of it through
// syscalls, from userland, behind protected mode.
static void init_shell(char *shell, char *script) {
    struct task *t;
    char *sargv[3];

    sargv[0] = shell;
    sargv[1] = script;
    sargv[2] = 0;

    kprintf("init: --- X4: handing off to %s %s ---\n", shell, script);
    if (!(t = task_spawn(shell, 2, (int)sargv))) {
        kprintf("init: cannot start %s\n", shell);
        return;
    }
    kprintf("init: shell exited %d after %d syscalls\n",
        task_wait(t), task_last_syscalls);
}

static void init_io(char **av, int argc) {
    kputs("init: --- X3: files, redirection, pipes ---\n");
    io_ramfile();
    if (argc > 1) io_redirect(av[1]);
    if (argc > 4) io_pipeline(av[3], av[4]);
    if (argc > 6) init_shell(av[5], av[6]);
}

// Exact match, because the options are words rather than clusters of
// letters and a prefix match would quietly accept nonsense.
// a decimal of MB, as --data-max gives it: 0 for anything else or past 64 GB
static int init_mb(char *p) {
    int n;
    n = 0;
    if (!*p) return 0;
    while (*p >= '0' && *p <= '9' && n <= 65536) { n = n * 10 + (*p - '0'); ++p; }
    return *p || n > 65536 ? 0 : n;
}

static int init_is(char *s, char *opt) {
    while (*s) {
        if (*s != *opt) return 0;
        ++s;
        ++opt;
    }
    return *opt == 0;
}

// U7: a line `login on` in /etc/c4ix.conf turns console logins on (the
// `console login on` switch writes it). Absent, unreadable or `login off`:
// off. init reads it before the console's shell, as sshd's /etc/rc line.
// plan-nonroot NR2: a line `autologin NAME` (`console autologin NAME`)
// makes the console's first login of each boot NAME's, asked nothing, and
// implies `login on`: once that session ends, the console asks (login:).
static int init_starts(char *s, char *p) {
    while (*p) { if (*s != *p) return 0; ++s; ++p; }
    return 1;
}
static char conf_buf[1024];
static int conf_n = 0 - 1;
static char *conf_text() {
    int fd;
    if (conf_n >= 0) return conf_buf;
    conf_n = 0;
    if ((fd = sys_open("/etc/c4ix.conf", C4IX_O_RDONLY)) >= 0) {
        conf_n = sys_read(fd, conf_buf, 1023);
        sys_close(fd);
        if (conf_n < 0) conf_n = 0;
    }
    conf_buf[conf_n] = 0;
    return conf_buf;
}
static int login_on() {
    char *buf;
    int n, i, bol, j;
    buf = conf_text();
    n = conf_n;
    i = 0;
    bol = 1;
    while (i < n) {
        if (bol && init_starts(buf + i, "login on")) {
            j = i + 8;
            while (buf[j] == ' ' || buf[j] == 9 || buf[j] == 13) ++j;
            if (buf[j] == 10 || buf[j] == 0) return 1;
        }
        bol = buf[i] == 10;
        ++i;
    }
    return 0;
}
// ---- a live system's person (plan-nonroot.md NR7) ----
// --live (the CD's live entries, the page): the system's person is `live`,
// uid 1000, made here at each boot where /etc has none yet -- the images and
// the packages have no live of their own, so an installed disk never gets
// one -- with no password (locked), its home /var/live (RAM, which persist
// keeps on the page), root's by doas with no password asked (as every live
// CD's user is), and `autologin live` (NR2, NR3) unless /etc/c4ix.conf names
// another. It changes nothing that is there.
static char live_buf[16384];
static int live_read(char *path) {
    int fd, n;
    if ((fd = sys_open(path, C4IX_O_RDONLY)) < 0) return 0;
    n = sys_read(fd, live_buf, 16383);
    sys_close(fd);
    if (n < 0) n = 0;
    live_buf[n] = 0;
    return n;
}
// a line of LIVE_BUF (N bytes) starts with P
static int live_has(int n, char *p) {
    int i, bol;
    i = 0; bol = 1;
    while (i < n) {
        if (bol && init_starts(live_buf + i, p)) return 1;
        bol = live_buf[i] == 10;
        ++i;
    }
    return 0;
}
static void live_put(int fd, char *s) {
    int k;
    k = 0; while (s[k]) ++k;
    sys_write(fd, s, k);
}
static void live_add(char *path, char *line, int mode) {
    int fd, k;
    if ((fd = sys_open2(path, C4IX_O_WRONLY + C4IX_O_CREAT + C4IX_O_APPEND, mode)) < 0) { kprintf("init: --live: cannot write %s\n", path); return; }
    k = 0; while (line[k]) ++k;
    sys_write(fd, line, k);
    sys_close(fd);
}
static void live_setup() {
    struct vnode *vn;
    int n, fd;
    n = live_read("/etc/passwd");
    if (!live_has(n, "live:")) {
        // uid 1000 is the live system's own: none of another there already
        if (live_has(n, "x:1000:")) { kprintf("init: --live: uid 1000 is another's here: no live user\n"); return; }
        live_add("/etc/passwd", "live:x:1000:1000:the live system:/var/live:/bin/sh\n", 420);
        live_add("/etc/shadow", "live:*:::::::\n", 384);
        live_add("/etc/group", "live:x:1000:\n", 420);
    }
    vfs_mkdir("/var");
    if ((vn = vfs_lookup("/var/live")) || (vn = vfs_mkdir("/var/live"))) {
        if (!vn->uid) { vn->uid = 1000; vn->gid = 1000; vn->mode = 448 | 4096; }
    }
    // root's by doas, no password: the first rule, before the shipped one
    n = live_read("/etc/doas.conf");
    if (!live_has(n, "permit nopass live")) {
        if ((fd = sys_open2("/etc/doas.conf", C4IX_O_WRONLY + C4IX_O_CREAT + C4IX_O_TRUNC, 384)) >= 0) {
            live_put(fd, "# the live system's person (init --live, plan-nonroot NR7)\npermit nopass live\n");
            if (n) sys_write(fd, live_buf, n);
            sys_close(fd);
        }
    }
    n = live_read("/etc/c4ix.conf");
    if (!live_has(n, "autologin ")) live_add("/etc/c4ix.conf", "autologin live\n", 420);
}

// the `autologin NAME` line's NAME (a user's name as adduser takes it: a-z,
// 0-9, _ and -, at most 32), or 0: none, `autologin off`, or not a name
static char auto_name[40];   // 33 used; a multiple of 8 so c4lc and c4fc lay out bss alike
static char *conf_autologin() {
    char *buf;
    int n, i, bol, j, k;
    buf = conf_text();
    n = conf_n;
    i = 0;
    bol = 1;
    while (i < n) {
        if (bol && init_starts(buf + i, "autologin ")) {
            j = i + 10;
            while (buf[j] == ' ' || buf[j] == 9) ++j;
            k = 0;
            while (k < 32 && ((buf[j] >= 'a' && buf[j] <= 'z') || (buf[j] >= '0' && buf[j] <= '9') || buf[j] == '_' || buf[j] == '-'))
                auto_name[k++] = buf[j++];
            auto_name[k] = 0;
            while (buf[j] == ' ' || buf[j] == 9 || buf[j] == 13) ++j;
            if (k == 0 || (buf[j] != 10 && buf[j] != 0)) return 0;
            if (init_starts(auto_name, "off") && k == 3) return 0;
            return auto_name;
        }
        bol = buf[i] == 10;
        ++i;
    }
    return 0;
}

// The demonstrations used to be what you got for asking for nothing,
// which had the common case behind the uncommon one -- and worse, the
// demonstrations take their programs POSITIONALLY, so a short list
// put whatever you named into every role in turn. Booting to a shell
// now needs no arguments at all, and the tour is behind --demo.
static void init_usage() {
    kputs("c4ix -- a small Unix-like kernel for the C4 virtual machine\n"
          "\n"
          "usage: c4ix.c4r [OPTION] [PROGRAM [ARGUMENT]...]\n"
          "\n"
          "  (no arguments)     boot to an interactive shell\n"
          "  PROGRAM [ARG]...   boot, run PROGRAM with ARGs, shut down\n"
          "  --demo IMAGE...    run the built-in demonstrations, below\n"
          "  -h, --help         print this and shut down\n"
          "  -q                 the boot's lines in the kernel log only;\n"
          "                     on libjs they are on the console too\n"
          "  -v                 the kernel log on the console as well,\n"
          "                     as the kernel writes it (dmesg reads it\n"
          "                     either way)\n"
          "\n"
          "PROGRAM is an image path as the host filesystem sees it. The\n"
          "SHELL expands a bare name to c4ix-NAME.c4r or NAME.c4r; init\n"
          "does not, so name the image in full here.\n"
          "\n"
          "--demo takes six images and uses each for a fixed role:\n"
          "  1  calls printf directly -- proves redirection reaches a\n"
          "     program that has never heard of C4IX\n"
          "  2  uses libc4ix syscalls\n"
          "  3  writer and 4 reader of a pipeline\n"
          "  5  a shell, and 6 a script for it to run\n"
          "Fewer than six still runs the stages it has arguments for,\n"
          "so a short list puts one image into several roles.\n"
          "\n"
          "  c4ix.c4r --demo c4ix-hello.c4r c4ix-uhello.c4r c4ix-echo.c4r \\\n"
          "           c4ix-wc.c4r c4ix-sh.c4r src/c4ix/user/test.sh\n"
          "\n"
          "  c4ix.c4r --desktop   the web page's boot: the root archive\n"
          "                       unpacks first, with a loading screen,\n"
          "                       then the shell runs \"desktop &\" and\n"
          "                       \"top\", as if they were typed\n"
          "  c4ix.c4r --desktop --no-top   ... and no top (c4pc's serial)\n"
          "  c4ix.c4r --root hd0p1 --single   recovery: / on the disk, a\n"
          "                       root shell on the console, and nothing\n"
          "                       else: not /etc/rc (its servers), nor the\n"
          "                       network's date (the installed disk's\n"
          "                       recovery entry: docs/c4ix-install.md)\n"
          "  c4ix.c4r --dev       the whole tree, /build too (c4ix-dev.tar,\n"
          "                       read where it is on the disk)\n"
          "  c4ix.c4r --relocheck the loader's relocation made by the host\n"
          "                       and by its C, compared at each load\n"
          "  c4ix.c4r -e CMD      the shell runs CMD first, as if it were\n"
          "                       typed (up to four, after --desktop's own\n"
          "                       if both are given)\n");
}

// The guided tour. argc/av are shifted past --demo, so av[1] is the
// first image and every stage below indexes exactly as documented.
static int init_demo(int argc, char **av) {
    struct task *a, *b;
    int ra, rb, n;

    kprintf("init: c4ix init v1 on %s\n", host_name());

    // act 1: cooperative round-robin, preemption masked for an exact
    // interleaving pin
    sched_lock();
    pp_rounds = 3;
    a = task_create("ping", (int)&ping_task, pp_rounds, 0);
    b = task_create("pong", (int)&pong_task, pp_rounds, 0);
    kprintf("init: ping id %d, pong id %d, tasks %d\n", a->id, b->id, task_count());
    ra = task_wait(a);
    rb = task_wait(b);
    kprintf("init: ping exited %d, pong exited %d\n", ra, rb);
    sched_unlock();

    // act 2: preemption, by the cycle interrupt
    a = task_create("busy_a", (int)&busy_a, 0, 0);
    b = task_create("busy_b", (int)&busy_b, 0, 0);
    ra = task_wait(a);
    rb = task_wait(b);
    kprintf("init: busy done %d %d, preempted %d %d\n",
        busy_a_n == BUSY_SPIN, busy_b_n == BUSY_SPIN,
        busy_a_saw > 0, busy_b_saw > 0);

    // act 3: spawn programs from the host filesystem. Each runs as
    // userland -- behind protected mode where the host provides it --
    // so every one of their syscalls passes through sys.c, whether
    // the program asks through libc4ix or just calls printf.
    // Kernel argv: [1] a raw-printf program, [2] a libc4ix program,
    // [3] and [4] the two halves of the X3 pipeline. The first two
    // run standalone here; the rest are driven by init_io below.
    if (argc > 1) {
        n = 1;
        while (n < argc && n < 3) {
            if ((a = task_spawn(av[n], argc - n, (int)(av + n)))) {
                kprintf("init: spawned '%s' as task %d (%s)\n", a->name, a->id,
                    a->privs == PRIV_USER ? "protected" : "unprotected");
                ra = task_wait(a);
                kprintf("init: '%s' exited %d after %d syscalls\n",
                    av[n], ra, task_last_syscalls);
            } else {
                kprintf("init: spawn of '%s' failed\n", av[n]);
            }
            ++n;
        }
        init_io(av, argc);
    }

    return 0;
}

int init_main(int argc, int argv) {
    struct task *a, *v, *rct;
    struct vnode *rcv;
    char **av;
    char *shargv[16];
    char *vav[4];
    char *cmds[4];
    char *home, *root, *au, *dau;
    int gdesk, live;
    int i, desktop, notop, devtree, single, nv, shargc, ncmd, k, vrc, hd, dm;

    av = (char **)argv;
    i = 1;
    desktop = 0;
    live = 0;
    notop = 0;
    single = 0;
    devtree = 0;
    ncmd = 0;
    home = 0;
    root = 0;

    if (i < argc) {
        if (init_is(av[i], "-h") || init_is(av[i], "--help")) {
            init_usage();
            return 0;
        }
        // Shift past the flag so the stages index from av[1] exactly
        // as the help text describes.
        if (init_is(av[i], "--demo")) return init_demo(argc - i, av + i);
        // -q and -v are the kernel's (boot.c): its log on the console
        // not even while booting, or always. (-q once meant "skip the
        // demonstrations", which are opt-in now.)
        while (i < argc && (init_is(av[i], "-q") || init_is(av[i], "-v"))) ++i;
        // --desktop (the browser's boot): the shell starts top in the
        // background on the console, then the desktop on the display,
        // as typing "top &" and "desktop" at the first prompt would
        // and in any order:
        // --home hd0p1: a disk's /home at /home once the system's files are there
        // --root hd0p1: / on the disk C4IX was installed on (c4si.c),
        //   the whole system there: nothing unpacked, nothing loaded into
        //   memory that is not in use, every change kept
        k = 1;
        while (k) {
            k = 0;
            if (i < argc && init_is(av[i], "--desktop")) { desktop = 1; ++i; k = 1; }
            // --no-top: --desktop's console without top, where no one sees
            // the console (c4pc's serial line: GRUB's entries); `top` at
            // its prompt still runs it
            else if (i < argc && init_is(av[i], "--no-top")) { notop = 1; ++i; k = 1; }
            // --dev: the whole tree, the manifest's DEV_ARCHIVES (the minimal
            // root archive and c4ix-dev.tar, /build, read where it is on the
            // disk: plan-devarch), for a build inside C4IX that starts up to
            // date (plan-minroot)
            else if (i < argc && init_is(av[i], "--dev")) { devtree = 1; ++i; k = 1; }
            // --single: recovery (an installed disk's recovery entry,
            // versions.txt): the shell on the console and nothing else --
            // no /etc/rc, so none of the servers it starts, no sntp -- for
            // a system whose boot script or a server stops it coming up
            else if (i < argc && init_is(av[i], "--single")) { single = 1; ++i; k = 1; }
            // --live (NR7): the CD's live entries, the page: the person is `live`
            else if (i < argc && init_is(av[i], "--live")) { live = 1; ++i; k = 1; }
            else if (i + 1 < argc && init_is(av[i], "--home")) { home = av[i + 1]; i = i + 2; k = 1; }
            else if (i + 1 < argc && init_is(av[i], "--root")) { root = av[i + 1]; i = i + 2; k = 1; }
            // --relocheck: the loader's relocation, made by the host (CX_RELOC),
            // made by its C too on a copy, and the two compared, each load
            // saying so on the console (loader.c reloc_run; test-c4ix-reloc)
            else if (i < argc && init_is(av[i], "--relocheck")) { loader_check = 1; ++i; k = 1; }
            // --data-max MB: one program's data at most (loader.c loader_memmax;
            // half the user window by default, 256 MB at least: plan-bigva B1)
            else if (i + 1 < argc && init_is(av[i], "--data-max")) { if ((dm = init_mb(av[i + 1])) > 0) loader_memmax = dm * 1048576; i = i + 2; k = 1; }
        }
        // -e CMD: the shell runs CMD as if it were typed (the web page's
        // "Wolfenstein 3D on C4IX" boots the console with -e "wolf3d --direct")
        while (i + 1 < argc && ncmd < 4 && init_is(av[i], "-e")) { cmds[ncmd++] = av[i + 1]; i += 2; }
    }

    // Nothing left to run: the default, and the reason the default is
    // worth having.
    if (i >= argc) {
        // Populate the VFS tree from c4ix.vfs.txt (if present on
        // disk) before the shell starts, so ls/cat show real content
        // from the first prompt. Not fatal if missing or it fails -
        // vfsload says why and the tree is simply left at defaults.
        // --desktop: vfsload waits for the root archive too, with the
        // loading screen on the display, so the desktop and top start
        // on a whole filesystem (and the console's boot lines can be read)
        vav[0] = "c4ix-vfsload.c4r";
        nv = 1;
        if (desktop) vav[nv++] = "-w";
        if (devtree) vav[nv++] = "-d";
        vav[nv] = 0;
        vrc = 0;
        if (root) {
            // the system is the disk's: no manifest, no archive to unpack
            hd = blk_parse(root);
            if (hd < 0 || vfs_mount_root(hd) < 0) {
                kprintf("init: --root %s: it could not be mounted at / (dmesg says why), so the system's files are not there.\n", root);
                kprintf("init: the boot stops here.\n");
                return 4;
            }
        } else vrc = (v = task_spawn(vav[0], nv, (int)vav)) ? task_wait(v) : 0;
        if (vrc == 3 && desktop) {
            // the system did not fit: say so and stop, rather than start
            // a desktop that falls over on what is missing
            kprintf("c4ix: out of memory: the system does not fit in this machine's memory.\n");
            kprintf("c4ix: the boot stops here. Give the machine more memory and boot again.\n");
            return 3;
        }
        if (vrc == 4 && desktop) {
            // the root archive could not be read (persist said why): no
            // desktop on a tree that is not there
            kprintf("c4ix: the root archive could not be read, so the system's files are not there.\n");
            kprintf("c4ix: the boot stops here.\n");
            return 4;
        }
        if (home) {
            hd = blk_parse(home);
            if (hd < 0 || vfs_mount_sub(hd, "home", "/home", 0) < 0)
                kprintf("init: --home %s: its /home could not be mounted at /home (dmesg says why)\n", home);
        }
        // the machine's name (sys.c), from /etc/hostname if / has it yet
        hostname_boot();
        boot_done();
        con_booted();

        shargv[0] = "c4ix-sh.c4r";
        shargv[1] = 0;
        shargc = 1;
        // The desktop in the background and top in front, not the other
        // way round: the console's foreground job is the one its Ctrl-C
        // stops, and a person at the console wants top gone and the prompt
        // back -- not the desktop gone, with top still clearing the screen
        // over every command they type.
        // And persist keeps what changes, every minute, where the page
        // gave it a drive to keep it on (persist.c says nothing if not).
        if (desktop) {
            // sh's --run LINE (-e LINE before 2026-12-26, which is POSIX's errexit now)
            shargv[1] = "--run"; shargv[2] = "persist -d 60 &";
            shargv[3] = "--run"; shargv[4] = "desktop &"; shargv[5] = "--run"; shargv[6] = "top"; shargv[7] = 0;
            shargc = notop ? 5 : 7;
        }
        for (k = 0; k < ncmd; ++k) { shargv[shargc++] = "--run"; shargv[shargc++] = cmds[k]; }
        shargv[shargc] = 0;
        // /etc/rc, the boot script (sshd on's line: docs/c4ix-ssh.md, S3),
        // in the background. persist runs it where it unpacks the system,
        // once the saved changes are there; a --root system has no persist,
        // its files all on its disk already, so it is run here.
        if (single) {
            kprintf("init: recovery (--single): a root shell on the console; /etc/rc and its servers are not run.\n");
            kprintf("init: put right what stops the boot (vi /etc/rc), then reboot.\n");
        }
        if (root && !single && !sched_halting && (rcv = vfs_lookup("/etc/rc")) && rcv->type != VN_DIR) {
            vav[0] = "c4ix-sh.c4r";
            vav[1] = "/etc/rc";
            vav[2] = 0;
            // and nobody waits for it: a task whose parent is gone, the
            // reaper frees it when it ends (task.c, task_reap_orphans),
            // not a zombie of init's for as long as the machine runs
            if (!(rct = task_spawn(vav[0], 2, (int)vav))) kprintf("init: cannot run /etc/rc\n");
            else rct->parent = 0 - 1;
        }
        // the date from the network (sntp -b; docs/c4ix-files.md, F2) on a
        // machine with a network, in the background and waited for by
        // nobody. sntp decides: it sets the date where there is none, or
        // where /etc/ntp.conf says always (a PC whose RTC keeps local time,
        // Hyper-V's), and asks /etc/ntp.conf's server; it was run only with
        // no date before 2026-12-26, so always did nothing on a PC
        if (net_up && !single && !sched_halting && (rcv = vfs_lookup("/bin/sntp")) && rcv->type != VN_DIR) {
            vav[0] = "/bin/sntp";
            vav[1] = "-b";
            vav[2] = 0;
            if ((rct = task_spawn(vav[0], 2, (int)vav))) rct->parent = 0 - 1;
        }
        // shut down while the boot went on (the power button): no shell
        if (sched_halting) return 0;
        // U7: `login on` (/etc/c4ix.conf) -> console logins. init runs
        // Busybox's login on the console and respawns it at each logout,
        // as getty does, in place of the root shell. A desktop boot's
        // display has the graphical login (NR4, below); U7's marker in /tmp,
        // which had a root console login start the desktop, is gone.
        // NR2: `autologin NAME`: the console's first login is NAME's. Not
        // root's (root's console is `console login off`), and not without
        // the MMU, where no user but root may log in (plan-users decision
        // 7): there the boot is as it would be without the line
        // NR7: a live system's person, made before /etc/c4ix.conf is read
        if (live && !single) { live_setup(); conf_n = 0 - 1; }
        au = conf_autologin();
        if (au && au[0] == 'r' && au[1] == 'o' && au[2] == 'o' && au[3] == 't' && !au[4]) {
            kprintf("init: autologin root: not done (root's console is console login off)\n");
            au = 0;
        }
        if (au && !mmu_on) {
            kprintf("init: autologin %s: this machine has no MMU, so no user but root may log in: the console is as without autologin\n", au);
            au = 0;
        }
        // NR3: a desktop boot's autologin is the display's. init starts the
        // machine's own helpers as root -- persist, which keeps the changes
        // and takes a user's save (persist.c) -- then the desktop as DAU
        // through /bin/session (the seat its, as a console login's is), and
        // on the console today's top, then logins that do not take the
        // seat (login -S): the person at the display keeps it
        // NR4: a desktop boot that logs in at all (`login on`, or
        // autologin) has the graphical login on the display: /bin/session -g
        // runs it (desktop --greeter) and each session it lets in, for good;
        // with autologin the first is DAU's, asked nothing
        dau = 0;
        if (desktop && au) { dau = au; au = 0; }
        gdesk = desktop && (dau || login_on());
        if (gdesk) {
            char *hav[8];
            int hn;
            hav[0] = "/bin/persist"; hav[1] = "-d"; hav[2] = "60"; hav[3] = 0;
            if ((rct = task_spawn(hav[0], 3, (int)hav))) rct->parent = 0 - 1;
            hav[0] = "/bin/session"; hav[1] = "-g"; hn = 2;
            if (dau) { hav[hn++] = "-a"; hav[hn++] = dau; }
            hav[hn++] = "/bin/desktop"; hav[hn] = 0;
            if ((rct = task_spawn(hav[0], hn, (int)hav))) rct->parent = 0 - 1;
            else kprintf("init: cannot start /bin/session for the display's logins\n");
            if (!notop) {
                hav[0] = "/bin/top"; hav[1] = 0;
                if ((a = task_spawn(hav[0], 1, (int)hav))) task_wait(a);
            }
        }
        if (login_on() || au || gdesk) {
            char *lav[4];
            int first;
            first = 1;
            for (;;) {
                if (sched_halting) return 0;
                // the seat back to root before each login (3.5): a user who
                // has logged out does not keep the display -- but for the
                // display's own session (NR3), whose it stays
                if (!gdesk) seat_uid = 0;
                // the first: autologin's (login -f NAME: no password asked),
                // once a boot; after it ends, login: as with login on
                lav[0] = "/bin/login";
                lav[1] = 0;
                k = 1;
                if (gdesk) { lav[1] = "-S"; lav[2] = 0; k = 2; }
                else if (first && au) { lav[1] = "-f"; lav[2] = au; lav[3] = 0; k = 3; }
                first = 0;
                if (!(a = task_spawn(lav[0], k, (int)lav))) {
                    kprintf("init: cannot start '%s'\n", lav[0]);
                    return 1;
                }
                task_wait(a);
            }
        }
        if (!(a = task_spawn(shargv[0], shargc, (int)shargv))) {
            kprintf("init: cannot start '%s'\n", shargv[0]);
            return 1;
        }
        task_wait(a);
        return 0;
    }

    hostname_boot();
    boot_done();
    con_booted();
    if (!(a = task_spawn(av[i], argc - i, (int)(av + i)))) {
        kprintf("init: spawn of '%s' failed\n", av[i]);
        return 1;
    }
    task_wait(a);
    return 0;
}
