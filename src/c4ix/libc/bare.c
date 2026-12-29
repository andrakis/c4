// bare.c -- libc's system layer (sys.h) with no C4IX under it: on the
// bare machine (libjs booting the program itself), or as a C4DOS transient.
//
// libc is built on libc4ix's syscall functions. A program linked
// statically with libc and this file instead runs where there is no
// kernel to call: what the machine does itself, it does with its own
// opcodes -- OPEN, READ and CLOS on its drives, PUTC to the console, USLP,
// EXIT -- and what it cannot, it says so (-1). Under C4DOS, which writes
// its API table into __c4dos_api when it loads the program (include/
// c4dos.h), files are written where DOS puts them (its RAM disk, or the
// home drive that DEVICE=DRIVES.SYS HOME=B: names) and read back through
// it, and exit returns to the A> prompt instead of stopping the machine.
//
// With no DOS, a file is written to drive 1 with the machine's write head
// (c4bb's DISK_W* registers), when the machine says it has them (the
// info word's C4I_DRV, asked once) and drive 1 can be written: the page
// keeps drive 1 in the browser, a store for each system, so a game's
// saves and settings outlast the page. Files are read from drive 1 first,
// then drive 0, so what was saved there is what is read.
//
// DOS's functions are called through the table as function pointers:
// c4dos.h's slot-and-stub calls are for c4cc, which has none.
//
// A file opened for reading is read whole into memory when it opens, from
// the drive or from DOS, and read and lseek work there: the machine has no
// seek, and Doom reads its WAD a lump at a time from wherever the lump is.
//
// Compiled WITHOUT -fno-builtin, as opcodes.c is, so open, read, close,
// putchar, malloc and exit here are the opcodes. Everything here is the
// subset the whole machine family has, and the write head where the
// machine announces one: directories only where they have listings
// (c4dos.dir, C4DOS's), no processes.

long *__c4dos_api;       // the loader's, under C4DOS; 0 on the bare machine
int __c4ke_exit;         // C4KE's loader's, under C4KE: the opcode that ends a task

enum {
    DOS_MAGIC_SLOT = 0, DOS_EXIT = 1, DOS_CREATE = 2, DOS_WRITE = 3, DOS_CLOSE = 4,
    DOS_VERSION = 5, DOS_OPEN = 6, DOS_READ = 7, DOS_RCLOSE = 8,
    DOS_CONWRITE = 16, DOS_CONREAD = 17, DOS_UNLINK = 18, DOS_MAGIC = 4404292,   // include/c4dos.h's
    FD_MAX = 32,
    F_MEM = 1, F_DOSW = 3, F_DRVW = 4
};
// the machine's drives (include/c4bb.h), and the info bit that says they
// are fitted: under native c4m these addresses are ordinary memory
enum {
    BB_DRIVE = 0x13c, BB_FD = 0x124, BB_WNAME = 0x178, BB_WADDR = 0x17c, BB_WLEN = 0x180,
    BB_WCLOSE = 0x184, BB_COUNT = 0x188, BB_RO = 0x18c, BB_UNLINK = 0x1cc,
    C4I_DRV = 0x40000, BB_NAME_MAX = 256    // a drive file's name (libc.h's NAME_MAX is C4IX's)
};

// a descriptor past the console's three: what it is; a file being written
// has DOS's handle, one being read its bytes, how many, and where it is
static int fd_kind[FD_MAX];
static int fd_h[FD_MAX];
static char *fd_buf[FD_MAX];
static int fd_len[FD_MAX];
static int fd_pos[FD_MAX];
static char *empty_env[1];
static int drive1_known, drive1_ok;
static char drvname[BB_NAME_MAX + 4];

static int dos() { return __c4dos_api && __c4dos_api[DOS_MAGIC_SLOT] == DOS_MAGIC; }
static int dos1(int slot, long a) {
    int (*f)(long);
    if (!__c4dos_api[slot]) return 0 - 1;
    f = (int (*)(long))__c4dos_api[slot];
    return f(a);
}
static int dos3(int slot, long a, long b, long c) {
    int (*f)(long, long, long);
    if (!__c4dos_api[slot]) return 0 - 1;
    f = (int (*)(long, long, long))__c4dos_api[slot];
    return f(a, b, c);
}
// DOS v4's console slot (a function's address), or 0 when the console is
// the machine's own
static long dos_con(int slot) {
    if (!dos() || __c4dos_api[DOS_VERSION] < 4) return 0;
    return __c4dos_api[slot];
}

// Drive 1, if there is one that can be written (asked once)
static int drive1() {
    int old;
    if (!drive1_known) {
        drive1_known = 1;
        if ((__c4_info() & C4I_DRV) && *(long *)BB_COUNT > 1) {
            old = *(long *)BB_DRIVE;
            *(long *)BB_DRIVE = 1;
            drive1_ok = !*(long *)BB_RO;
            *(long *)BB_DRIVE = old;
        }
    }
    return drive1_ok;
}

// "1:" and the name, which tells the machine the drive; 0 if too long
static char *on1(char *path) {
    int i;
    while (path[0] == '.' && path[1] == '/') path = path + 2;
    while (path[0] == '/') ++path;
    drvname[0] = '1'; drvname[1] = ':';
    i = 0;
    while (path[i]) { if (i >= BB_NAME_MAX) return 0; drvname[i + 2] = path[i]; ++i; }
    drvname[i + 2] = 0;
    return drvname;
}

static int fd_new(int kind, int h) {
    int fd;
    fd = 3;
    while (fd < FD_MAX && fd_kind[fd]) ++fd;
    if (fd == FD_MAX) return 0 - 1;
    fd_kind[fd] = kind;
    fd_h[fd] = h;
    return fd;
}

// The whole of a file, from DOS (h a handle) or the drive: its bytes, and
// their count in *n; 0 if memory runs out
static char *slurp(int fromdos, int h, int *n) {
    char *b, *nb;
    int cap, got;
    cap = 65536;
    if (!(b = (char *)malloc(cap))) return 0;
    *n = 0;
    while (1) {
        if (*n == cap) {
            if (!(nb = (char *)malloc(cap * 2))) { free(b); return 0; }
            memcpy(nb, b, *n);
            free(b);
            b = nb;
            cap = cap * 2;
        }
        got = fromdos ? dos3(DOS_READ, h, (long)(b + *n), cap - *n) : read(h, b + *n, cap - *n);
        if (got <= 0) break;
        *n = *n + got;
    }
    return b;
}

// open(2)'s flags as libc.h has them: the low two bits are the access
int uopen(char *path, int flags) {
    int h, fd, n, fromdos;
    char *b, *p1;
    // O_RDWR with neither O_CREAT nor O_TRUNC is a file that exists,
    // opened to read: as DOS games open their data (Blood its .ART files).
    // It is read as any other, and writing to it is refused (-1), as the
    // machine cannot write in place. Before, it was a new file to write.
    if ((flags & 3) == 2 && (flags & (256 | 512)) == 0) return uopen(path, 0);
    if ((flags & 3) != 0) {
        // writing: where DOS puts it, or with no DOS onto drive 1
        if (dos()) {
            if ((h = dos1(DOS_CREATE, (long)path)) < 0) return 0 - 1;
            if ((fd = fd_new(F_DOSW, h)) >= 0) fd_pos[fd] = 0;
            return fd;
        }
        if (!drive1() || !(p1 = on1(path))) return 0 - 1;
        *(long *)BB_WNAME = (long)p1;
        if ((h = *(long *)BB_WNAME) < 0) return 0 - 1;
        if ((fd = fd_new(F_DRVW, h)) < 0) { *(long *)BB_WCLOSE = h; return 0 - 1; }
        fd_pos[fd] = 0;
        return fd;
    }
    // through DOS (which looks in its RAM disk and on its home drive
    // first), or with no DOS from drive 1 and then drive 0
    fromdos = 0;
    h = 0 - 1;
    if (dos() && __c4dos_api[DOS_OPEN] && (h = dos1(DOS_OPEN, (long)path)) >= 0) fromdos = 1;
    else if (!dos() && drive1() && (p1 = on1(path)) && (h = open(p1, 0)) >= 0) fromdos = 0;
    else if ((h = open(path, 0)) < 0) return 0 - 1;
    b = slurp(fromdos, h, &n);
    if (fromdos) dos1(DOS_RCLOSE, h); else close(h);
    if (!b) return 0 - 1;
    if ((fd = fd_new(F_MEM, 0)) < 0) { free(b); return 0 - 1; }
    fd_buf[fd] = b;
    fd_len[fd] = n;
    fd_pos[fd] = 0;
    return fd;
}

// The console, fd 0 to 2: under DOS v4 it is DOS's (slots 16 and 17), so
// DOS decides where it goes -- the screen, or a window of a shell's --
// and a line typed ahead of the program is the program's. Elsewhere it
// is the machine's own, READ and PUTC.
int uread(int fd, char *buf, int len) {
    int n;
    int (*con)(char *, int);
    if (fd == 0) {
        if ((con = (int (*)(char *, int))dos_con(DOS_CONREAD))) return con(buf, len);
        return read(0, buf, len);
    }
    if (fd < 3 || fd >= FD_MAX || fd_kind[fd] != F_MEM) return 0 - 1;
    n = fd_len[fd] - fd_pos[fd];
    if (n > len) n = len;
    if (n <= 0) return 0;
    memcpy(buf, fd_buf[fd] + fd_pos[fd], n);
    fd_pos[fd] = fd_pos[fd] + n;
    return n;
}

// SYS_LSEEK64's two words (libc's lseek at 32 bits, plan-2gb A4): a
// position a word holds, through ulseek below; past it, no
long ulseek(int fd, long off, int whence);
int ulseek64(int fd, long *pos, int whence) {
    int r;
    if (pos[1] != (pos[0] < 0 ? 0 - 1 : 0)) return 0 - 1;
    if ((r = ulseek(fd, pos[0], whence)) < 0) return r;
    pos[0] = r; pos[1] = 0;
    return 0;
}
// A file being written goes one way, so lseek there only says where it
// has got to (or goes nowhere): enough for ftell, which Doom pads its
// saves by. Without it ftell said -1, every pad was a byte, and no save
// loaded back.
long ulseek(int fd, long off, int whence) {
    int at;
    if (fd >= 3 && fd < FD_MAX && (fd_kind[fd] == F_DOSW || fd_kind[fd] == F_DRVW)) {
        if ((whence == 1 || whence == 2) && off == 0) return fd_pos[fd];
        if (whence == 0 && off == fd_pos[fd]) return off;
        return 0 - 1;
    }
    if (fd < 3 || fd >= FD_MAX || fd_kind[fd] != F_MEM) return 0 - 1;
    if (whence == 0) at = off;
    else if (whence == 1) at = fd_pos[fd] + off;
    else if (whence == 2) at = fd_len[fd] + off;
    else return 0 - 1;
    if (at < 0) return 0 - 1;
    fd_pos[fd] = at;
    return at;
}

int write(int fd, char *buf, int len) {
    int i, n;
    int (*con)(char *, int);
    if (fd == 1 || fd == 2) {
        if ((con = (int (*)(char *, int))dos_con(DOS_CONWRITE))) return con(buf, len);
        i = 0;
        while (i < len) { putchar(buf[i] & 255); ++i; }
        return len;
    }
    if (fd >= 3 && fd < FD_MAX && fd_kind[fd] == F_DRVW) {
        *(long *)BB_FD = fd_h[fd];
        *(long *)BB_WADDR = (long)buf;
        *(long *)BB_WLEN = len;
        n = *(long *)BB_WLEN;
    } else if (fd >= 3 && fd < FD_MAX && fd_kind[fd] == F_DOSW) n = dos3(DOS_WRITE, fd_h[fd], (long)buf, len);
    else return 0 - 1;
    if (n > 0) fd_pos[fd] = fd_pos[fd] + n;
    return n;
}

// A file written is on its drive once it is closed, in one piece.
int uclose(int fd) {
    int r;
    if (fd < 3 || fd >= FD_MAX || !fd_kind[fd]) return 0 - 1;
    r = 0;
    if (fd_kind[fd] == F_MEM) free(fd_buf[fd]);
    else if (fd_kind[fd] == F_DRVW) { *(long *)BB_WCLOSE = fd_h[fd]; r = *(long *)BB_WCLOSE; }
    else r = dos1(DOS_CLOSE, fd_h[fd]);
    fd_kind[fd] = 0;
    return r < 0 ? 0 - 1 : 0;
}

// ---- signals: signal() and raise() ----
//
// The machine has one signal handler per number (SIGH, __c4_signal), and
// it traps into it between two instructions when a signal comes: Ctrl+C
// is SIGINT, from libjs's terminal (keys.js, the page's Ctrl+C button) and
// from cli.js's (which, with no handler, ends the run instead), and SIGTERM
// is cli.js's. So a handler here runs whatever the program is doing --
// a loop that never calls libc included -- and not only at the next read.
// signal() makes the machine's handler sig_trap while the program has a
// handler or SIG_IGN, and puts the one before back for SIG_DFL and at
// exit: under C4DOS that is DOS's (none), and a program's left there would
// be called after DOS has freed it.
//
// The program's handler does not run inside the trap: a trap holds the
// machine's interrupts until its TLEV, and C4DOS's exit leaves by setting
// bp (dos_exit), so a handler that exits -- ozdemo's does -- would leave
// them held for whatever DOS runs next (C4KE, from the ladder). sig_trap
// builds a second frame instead, as C4IX's kernel does for C4KE programs
// (src/c4ix/c4ke.c, ck_signal_deliver): its TLEV goes on into sig_tramp,
// an ordinary call, whose return lands on a TLEV that puts back what the
// signal interrupted. One handler runs at a time; one that comes meanwhile
// runs after it.
//
// Under C4KE the machine's handler is C4KE's (a task's SIGH is its own,
// c4ke_pm.c), so there signal() only records the handler, for raise.
// With SIG_DFL, SIGINT, SIGTERM and SIGKILL end the program and the rest
// do nothing, as C4IX has it (signal.h).
enum { NSIGS = 65, SIG_GAP = 256 };
int uexit(int code);
static long sig_h[NSIGS];         // the program's: 0 SIG_DFL, 1 SIG_IGN, or a function
static int sig_mine[NSIGS];       // 1 while the machine's handler for it is sig_trap
static long sig_before[NSIGS];    // the machine's handler before sig_trap
static int sig_pend[NSIGS];       // came while a handler ran
static int sig_busy;              // a handler is running
static long sig_tlev;             // a TLEV instruction, as data: where sig_tramp returns to

static void sig_run(int sig) {
    long h;
    void (*f)(int);
    h = sig_h[sig];
    if (h == 0) { if (sig == 2 || sig == 9 || sig == 15) uexit(128 + sig); }
    else if (h != 1) { f = (void (*)(int))h; f(sig); }
}
static int sig_next() {
    int s;
    s = 1;
    while (s < NSIGS && !sig_pend[s]) ++s;
    if (s == NSIGS) return 0;
    sig_pend[s] = 0;
    return s;
}
// SIG's handler, and then any that came while it ran
static void sig_loop(int sig) {
    while (sig) {
        sig_busy = 1;
        sig_run(sig);
        sig_busy = 0;
        sig = sig_next();
    }
}
// what the second frame calls: of its eight words only SIG matters
static void sig_tramp(int interval, int type, int sig, int mode, long a, long bp, long sp, long pc) {
    sig_loop(sig);
}
// the machine's handler. Its parameters are the trap's frame, and what is
// assigned to them is what the trap's TLEV resumes with (as sched.c's
// sched_trap): here sig_tramp, on a frame below this one that holds what
// the trap holds
static void sig_trap(int interval, int type, int sig, int mode, long a, long bp, long sp, long pc) {
    long *f, *h;
    if (sig < 1 || sig >= NSIGS || sig_h[sig] == 1) return;
    if (sig_busy) { sig_pend[sig] = 1; return; }
    sig_busy = 1;
    if (!sig_tlev) sig_tlev = __opcode("TLEV");
    h = (long *)&sig_tramp;
    f = (long *)&f - SIG_GAP;      // clear of this frame and the trap's
    *--f = interval;              // bp+9
    *--f = type;                  // bp+8
    *--f = sig;                   // bp+7
    *--f = mode;                  // bp+6
    *--f = a;                     // bp+5
    *--f = bp;                    // bp+4
    *--f = sp;                    // bp+3
    *--f = pc;                    // bp+2
    *--f = (long)&sig_tlev;        // bp+1: where sig_tramp's LEV lands
    --f;
    *f = (long)f;                  // bp+0, itself, as the machine's are
    bp = (long)f;
    sp = (long)(f - h[1]);        // room for sig_tramp's locals (its ENT's operand)
    pc = (long)(h + 2);           // past the ENT
}
// the machine's handlers as they were before the program's
static void sig_restore() {
    int s;
    s = 1;
    while (s < NSIGS) {
        if (sig_mine[s]) { sig_mine[s] = 0; __c4_signal(s, sig_before[s]); }
        ++s;
    }
}
// a program that returns from main never calls uexit: its image's
// destructors run, here and under C4DOS
// libc goes last (priority 100: docs/c4lc-design.md 13.3)
void __attribute__((destructor (100))) __bare_sig_fini() { sig_restore(); }

long signal(int sig, long h) {
    long old;
    if (sig < 1 || sig >= NSIGS || sig == 9 || sig == 19) return 0 - 1;   // SIG_ERR; SIGKILL and SIGSTOP are not caught
    old = sig_h[sig];
    sig_h[sig] = h;
    if (h && !sig_mine[sig] && !__c4ke_exit) {
        sig_before[sig] = (long)__c4_signal(sig, (long)&sig_trap);
        sig_mine[sig] = 1;
    } else if (!h && sig_mine[sig]) {
        sig_mine[sig] = 0;
        __c4_signal(sig, sig_before[sig]);
    }
    return old;
}
// SIG's handler, before raise returns (or after the one running, if
// raised from a handler)
int raise(int sig) {
    if (sig < 1 || sig >= NSIGS) return 0 - 1;
    if (sig_busy) sig_pend[sig] = 1;
    else sig_loop(sig);
    return 0;
}

// exit: back to DOS's prompt, the task ends under C4KE, or the machine
// stops. Signals go back to the machine's handlers first.
int uexit(int code) {
    sig_restore();
    if (dos() && __c4dos_api[DOS_EXIT]) dos1(DOS_EXIT, code);
    if (__c4ke_exit) __c4_opcode(code, __c4ke_exit);
    exit(code);
    return 0;
}

// stat: a file is there if it opens, and its size is what it reads
// A directory is one with a listing: its c4dos.dir, as C4DOS keeps one in
// each (src/c4dos/c4dos.c, "directories"), a name a line and "NAME/" for
// a directory. DOS's open finds it as it finds any file, and on the bare
// machine it is on the drive when the drive was given one (ls -p >
// c4dos.dir makes it). Where there is none there is no directory but the
// one, and no listing of it, as before. The listing's own name is not in
// it. A directory below the root is one its parent's listing names
// ("NAME/"), as C4DOS has it: the machine's drive gives a name it does not
// have from the root instead ("x/c4dos.dir" is the root's c4dos.dir when
// there is no x/, devices.js diskFind), so that a listing opens is not
// enough.
static char dir_name[BB_NAME_MAX + 16];
static char *dir_list(char *path) {
    char *s;
    int n;
    n = 0;
    while (path[n] && n < BB_NAME_MAX) { dir_name[n] = path[n]; ++n; }
    if (n == 2 && dir_name[0] == '.' && dir_name[1] == '/') n = 0;
    if (n == 1 && (dir_name[0] == '.' || dir_name[0] == '/')) n = 0;
    if (n > 0 && dir_name[n - 1] != '/') { dir_name[n] = '/'; ++n; }
    s = "c4dos.dir";
    while (*s) { dir_name[n] = *s; ++n; ++s; }
    dir_name[n] = 0;
    return dir_name;
}
static int is_listing(char *s, int n) {
    char *l;
    l = "c4dos.dir";
    if (n != 9) return 0;
    while (n > 0) { if (*s != *l) return 0; ++s; ++l; --n; }
    return 1;
}
static int xstrlen(char *s) { int n; n = 0; while (s[n]) ++n; return n; }
// 1 when dir's listing has the n bytes at name as a directory ("NAME/")
static int dir_has(char *dir, char *name, int n) {
    int fd, len, at, k, j;
    char *b;
    if ((fd = uopen(dir_list(dir), 0)) < 0) return 0;
    b = fd_buf[fd];
    len = fd_len[fd];
    at = 0;
    while (at < len) {
        k = at;
        while (k < len && b[k] != 10 && b[k] != 13) ++k;
        if (k - at == n + 1 && b[k - 1] == '/') {
            j = 0;
            while (j < n && b[at + j] == name[j]) ++j;
            if (j == n) { uclose(fd); return 1; }
        }
        at = k + 1;
    }
    uclose(fd);
    return 0;
}
// 1 when path is a directory: the root when it has a listing, any other
// when its parent is one and names it
static int dir_exists(char *path) {
    char p[BB_NAME_MAX + 4];
    int n, k, fd;
    n = 0;
    while (path[n] && n < BB_NAME_MAX) { p[n] = path[n]; ++n; }
    p[n] = 0;
    k = 0;
    while (p[k] == '/' || (p[k] == '.' && p[k + 1] == '/')) k = k + (p[k] == '/' ? 1 : 2);
    while (n > k && p[n - 1] == '/') --n;
    p[n] = 0;
    if (n == k || (n == k + 1 && p[k] == '.')) {
        if ((fd = uopen(dir_list(""), 0)) < 0) return 0;
        uclose(fd);
        return 1;
    }
    n = n - 1;
    while (n > k && p[n] != '/') --n;
    if (p[n] != '/') return dir_has("", p + k, xstrlen(p + k));
    p[n] = 0;
    return dir_exists(p + k) && dir_has(p + k, p + n + 1, xstrlen(p + n + 1));
}

int ustat2(char *path, long *out, int n) {
    int fd, size, i, type;
    type = 2;                            // a file (ST_TYPE)
    size = 0;
    if ((fd = uopen(path, 0)) >= 0) { size = fd_len[fd]; uclose(fd); }
    else if (*path && dir_exists(path)) type = 1;   // a directory
    else return 0 - 1;
    i = 0;
    while (i < n) { out[i] = 0; ++i; }
    if (n > 0) out[0] = type;
    if (n > 1) out[1] = size;            // ST_SIZE
    if (n > 8) out[8] = size;            // ST_SIZE_LO (ST_SIZE_HI 0): libc's stat reads these at 32 bits
    if (n > 6) out[6] = type == 2 ? 33188 : 16877;   // ST_MODE: S_IFREG|0644, S_IFDIR|0755, as C4IX's (vfs.c)
    if (n > 5) out[5] = type == 2 ? 1 : 2;       // ST_NLINK
    return 0;
}

// the index'th name of path's listing into name (dirent's 64 bytes): 1 for
// a directory, 0 for a file, -1 past the end or with no listing
int ureaddir(char *path, int index, char *name) {
    int fd, n, at, k, len, dir, i;
    char *b;
    index = index & 0x3FFFFFFF;          // sys.h RD_KINDS off: no links here, a 1 or a 0 as before
    if ((fd = uopen(dir_list(path), 0)) < 0) return 0 - 1;
    b = fd_buf[fd];
    n = fd_len[fd];
    at = 0;
    i = 0;
    while (at < n) {
        k = at;
        while (k < n && b[k] != 10 && b[k] != 13) ++k;
        dir = k > at && b[k - 1] == '/';
        len = k - at - dir;
        if (len > 0 && len < 64 && !is_listing(b + at, len)) {
            if (i == index) {
                memcpy(name, b + at, len);
                name[len] = 0;
                uclose(fd);
                return dir;
            }
            ++i;
        }
        at = k + 1;
    }
    uclose(fd);
    return 0 - 1;
}
// the listing's names from the index'th, packed into buf (len bytes) while
// they fit, as C4IX's SYS_READDIR2 packs them: a kind byte (1 a directory,
// 0 a file; no links here), the name, a 0. How many; 0 past the end; -2
// with no listing; -36 where buf holds not even the next
int ureaddir2(char *path, int index, char *buf, int len) {
    int fd, n, at, k, nl, dir, i, put, got;
    char *b;
    if ((fd = uopen(dir_list(path), 0)) < 0) return 0 - 2;
    b = fd_buf[fd];
    n = fd_len[fd];
    at = 0; i = 0; put = 0; got = 0;
    while (at < n) {
        k = at;
        while (k < n && b[k] != 10 && b[k] != 13) ++k;
        dir = k > at && b[k - 1] == '/';
        nl = k - at - dir;
        if (nl > 0 && nl < BB_NAME_MAX && !is_listing(b + at, nl)) {
            if (i >= index) {
                if (put + nl + 2 > len) { uclose(fd); return got ? got : 0 - 36; }
                buf[put] = dir;
                memcpy(buf + put + 1, b + at, nl);
                buf[put + 1 + nl] = 0;
                put = put + nl + 2;
                ++got;
            }
            ++i;
        }
        at = k + 1;
    }
    uclose(fd);
    return got;
}
int ustat(char *path, long *out) { return ustat2(path, out, 3); }
int ufstat(int fd, long *out, int n) {
    int i;
    if (fd < 0 || fd >= FD_MAX || (fd >= 3 && !fd_kind[fd])) return 0 - 1;
    i = 0;
    while (i < n) { out[i] = 0; ++i; }
    if (n > 0) out[0] = fd < 3 ? 3 : 2;  // the console, or a file
    if (n > 1 && fd >= 3 && fd_kind[fd] == F_MEM) out[1] = fd_len[fd];
    if (n > 1 && fd >= 3 && fd_kind[fd] != F_MEM) out[1] = fd_pos[fd];
    if (n > 8) out[8] = out[1];          // ST_SIZE_LO, as ustat2's
    return 0;
}

// sleep: under C4KE, C4KE's sleep, so the other tasks run meanwhile; the
// machine's USLP would stop all of them (it sleeps the machine)
static int ke_sleep;
int umsleep(int ms) {
    if (ms <= 0) return 0;
    if (__c4ke_exit && !ke_sleep) ke_sleep = __c4_opcode("OP_USER_SLEEP", 128);   // OP_REQUEST_SYMBOL
    if (__c4ke_exit && ke_sleep) __c4_opcode(ms, ke_sleep);
    else __c4_usleep(ms * 1000);
    return 0;
}
int ugetcwd(char *buf, int len) { if (len < 2) return 0 - 1; buf[0] = '/'; buf[1] = 0; return 1; }
int uchdir(char *path) { return (path[0] == '/' || path[0] == '.') && !path[1] ? 0 : 0 - 1; }
int getpid() { return 1; }
char **uenviron() { return empty_env; }

// a file deleted: through DOS (slot 18), or with no DOS off drive 1
int uunlink(char *path) {
    char *p1;
    if (dos()) return __c4dos_api[DOS_VERSION] >= 4 ? dos1(DOS_UNLINK, (long)path) : 0 - 1;
    if (!drive1() || !(p1 = on1(path))) return 0 - 1;
    *(long *)BB_UNLINK = (long)p1;
    return *(long *)BB_UNLINK;
}

// rename: the file copied under its new name, then the old one deleted.
// Neither DOS nor the machine has a rename of its own, and Doom saves a
// game by writing temp.dsg and renaming it over doomsav0.dsg.
int urename(char *path, char *newname) {
    int fd, out, n, bad;
    if ((fd = uopen(path, 0)) < 0) return 0 - 1;
    if ((out = uopen(newname, 1)) < 0) { uclose(fd); return 0 - 1; }
    n = fd_len[fd];
    bad = n > 0 && write(out, fd_buf[fd], n) != n;
    if (uclose(out) < 0) bad = 1;
    uclose(fd);
    if (bad) return 0 - 1;
    uunlink(path);
    return 0;
}

// what the machine has no way to do
int umkdir(char *path) { return 0 - 1; }
int udup(int fd) { return 0 - 1; }
int udup2(int oldfd, int newfd) { return 0 - 1; }
int upipe(long *fds) { return 0 - 1; }
int uexecve(char *path, char **argv, char **envp) { return 0 - 1; }
int uwaitpid(int pid, long *st, int opts) { return 0 - 1; }
int ulink(char *path, char *newpath) { return 0 - 1; }
// no symbolic links on the bare machine: a path's record is its own
int usymlink(char *target, char *path) { return 0 - 1; }       // EPERM
int ulstat2(char *path, long *out, int n) { return ustat2(path, out, n); }
int urealpath(char *path, char *buf, int len) { return 0 - 38; }   // ENOSYS
// no times kept on the bare machine: accepted, and nothing changed
int uutime(char *path, long *tv, int flags) { return 0; }
// no modes kept on the bare machine (F3): open and mkdir as they are
int uopen3(char *path, int flags, int mode) { return uopen(path, flags); }
int umkdir2(char *path, int mode) { return umkdir(path); }
// ... nor owners, so access asks only whether it is there
int ufaccess(char *path, int mode) { long st[4]; return ustat2(path, st, 4) == 0 ? 0 : 0 - 2; }
// ... nor modes and owners to change (libarc's tar sets them where it can)
int uchmod(char *path, int mode) { return 0; }
int umkfifo(char *path, int mode) { return 0 - 1; }     // no FIFOs (F6)
int uchown(char *path, int uid, int gid, int flags) { return 0; }
int uftruncate(int fd, int len) { return 0 - 1; }
int vfork() { return 0 - 1; }
int ufork() { return 0 - 38; }   // ENOSYS: no MMU

// The date and random numbers (docs/c4ix-tls.md, TLS0): the machine's
// world window, read directly where INFO announces it, as C4IX's kernel
// reads it; none (-1) where it does not. The date is read once and carried
// on by the machine's own clock, as the kernel carries it (sys.c k_wall).
// WHICH 1 is the machine's own milliseconds since the start.
enum { C4I_WORLD_B = 0x2000000, BW_SECS = 0x5a0, BW_MSECS = 0x5a4, BW_RANDOM = 0x5a8, BW_CAPS = 0x5ac };
static int bw_s0, bw_ms0, bw_t0, bw_got;
int uclock(int which, long *out) {
    int s, t, m, n, d;
    if (which == 1) { t = __time(); out[0] = t / 1000; out[1] = (t % 1000) * 1000000; return 0; }
    if (which != 0) return 0 - 1;
    if (!bw_got) {
        if (!(__c4_info() & C4I_WORLD_B) || !(*(long *)BW_CAPS & 1)) return 0 - 1;
        n = 0;
        do { s = *(long *)BW_SECS; m = *(long *)BW_MSECS; t = *(long *)BW_SECS; ++n; } while (s != t && n < 4);
        bw_t0 = __time(); bw_s0 = t; bw_ms0 = m; bw_got = 1;
    }
    d = __time() - bw_t0 + bw_ms0;
    out[0] = bw_s0 + d / 1000;
    out[1] = (d % 1000) * 1000000;
    return 0;
}
int ugetrandom(char *buf, int len) {
    int k, w;
    if (!(__c4_info() & C4I_WORLD_B) || !(*(long *)BW_CAPS & 2)) return 0 - 1;
    k = 0;
    w = 0;
    while (k < len) {
        if (!(k & 3)) w = *(long *)BW_RANDOM;
        buf[k] = (w >> (8 * (k & 3))) & 255;
        ++k;
    }
    return len;
}
