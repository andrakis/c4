//
// C4IX VFS: vnodes, open file descriptions, per-task fd tables.
//
// Three layers, because that is what dup2 and pipes need:
//
//   vnode   the thing itself -- console, RAM file, host file, pipe
//   file    an open description: flags plus the seek position
//   fd      an index in a per-task table, pointing at a description
//
// dup2 points two fds at ONE description, so they share a position;
// two separate opens of the same file get two descriptions and two
// positions. Spawning clones the table (bumping description refs),
// which is what makes redirection work without fork: set fd 1 up,
// spawn, put fd 1 back.
//
// RAM files are the only writable storage: this VM has no write()
// syscall, so host files stay read-only. That is not a limitation
// worth fighting -- the RAM filesystem is where a shell's `>` will
// point in X4.
//

#include "c4ix.h"

// A note on locking. Kernel TASKS (init, boot) run kernel code with
// preemption enabled, while user tasks reach this file from inside
// the trap handler, where interrupts are already off. So every entry
// point below that mutates shared state -- reference counts above
// all -- brackets itself with sched_lock. Without it a preemption
// between "--refs" and the test that follows can free a description
// another task still holds, and the corruption surfaces much later
// as a task resuming with a garbage program counter. sched_lock is
// nestable and skips the hardware entirely inside the handler, so
// this is close to free on the syscall path.

static struct sl4b_cache *vn_cache;
static struct sl4b_cache *file_cache;
static struct vnode *rootdir;      // "/" -- the RAM filesystem's root
static struct vnode *console;      // the one console vnode
static int vfs_ino;                // the last vnode number given out (stat's st_ino)

static void vfs_namecpy(char *dst, char *src) {
    int i;
    i = 0;
    while (src[i] && i < VN_NAME_MAX - 1) { dst[i] = src[i]; ++i; }
    dst[i] = 0;
}

// A vnode's name (plan-longnames M1): NAME points at the vnode's own SNAME
// when the name fits there (VN_SNAME, its 0 too: nearly every name, 15
// bytes or fewer), else at a block of its own, exactly its length, up to
// VN_NAME_MAX - 1 (255, ext2's and Linux's). Readers read vn->name as
// they always have; only these set it, and vn_free frees it.
//
// LEN bytes of S, or all of S with LEN < 0. PRE, when not 0, is a block of
// LEN + 1 bytes got for it already: rename gets it before the disk has
// the new name, so that nothing can fail after. 0, or -1 with no memory,
// the old name kept.
static int vn_setname2(struct vnode *vn, char *s, int len, char *pre) {
    char *p, *old;
    int i;
    if (len < 0) { len = 0; while (s[len]) ++len; }
    if (len > VN_NAME_MAX - 1) len = VN_NAME_MAX - 1;
    if (len < VN_SNAME) { p = vn->sname; if (pre) free(pre); }
    else if (pre) p = pre;
    else if (!(p = vfs_malloc(len + 1))) return 0 - 1;
    old = vn->name;
    i = 0;
    while (i < len) { p[i] = s[i]; ++i; }
    p[len] = 0;
    vn->name = p;
    if (old && old != vn->sname && old != p) free(old);
    return 0;
}
static int vn_setname(struct vnode *vn, char *s, int len) { return vn_setname2(vn, s, len, 0); }
// L's name given to VN, L about to go: its block, not a copy
static void vn_takename(struct vnode *vn, struct vnode *l) {
    if (vn->name && vn->name != vn->sname) free(vn->name);
    if (l->name != l->sname) { vn->name = l->name; l->name = l->sname; }
    else { memcpy(vn->sname, l->sname, VN_SNAME); vn->name = vn->sname; }
}
// a vnode gone: its name's block too
static void vn_free(struct vnode *vn) {
    if (vn->name && vn->name != vn->sname) free(vn->name);
    sl4b_free(vn_cache, (char *)vn);
}

static int vfs_nameeq(char *a, char *b) {
    int i;
    i = 0;
    while (a[i] && b[i]) {
        if (a[i] != b[i]) return 0;
        ++i;
    }
    return a[i] == b[i];
}

static int vn_grow(struct vnode *vn, int need);
static void vn_detach(struct vnode *vn);
static void vn_free_file(struct vnode *vn);
static void vn_orphan_gone(struct vnode *vn);

// The errnos the VFS says, negated (libc.h's numbers, which are Linux's):
// a rename's, a walk's (vfs_walk3), a symbolic link's
enum { VE_PERM = 1, VE_NOENT = 2, VE_EXIST = 17, VE_BUSY = 16, VE_XDEV = 18, VE_NOTDIR = 20, VE_ISDIR = 21,
       VE_INVAL = 22, VE_NOSPC = 28, VE_ROFS = 30, VE_RANGE = 34, VE_NAMETOOLONG = 36, VE_NOTEMPTY = 39,
       VE_LOOP = 40, VE_ACCES = 13, VE_NOMEM = 12 };

// ---- /proc/uptime ----
//
// The clock, as a file: Linux's format, which is what c4m.c reads from
// its host when plain c4 runs it (c4_time_host) -- so `c4 c4m.c`, and
// innerbench -c with it, has a clock here as it has on Linux. Two
// numbers, seconds with two decimals. The first is how long the kernel
// has been up. The second is Linux's idle time summed over its CPUs;
// here it is the same clock in tenths of a second, because that is how
// c4m's default reading takes it (the integer part times 100 is
// milliseconds). `c4m -a` reads the first number instead, and oisc4
// the first with its fraction, so every reader's clock runs at the
// right speed. The bytes are made when the file is read from its start
// (vfs_read), stat'd or fetched whole (vfs_getdata), so two reads a
// second apart see two times.
static int vfs_boot_ms;            // __time() when the VFS came up

// WHOLE.CC into P; the length
static int vfs_fmt(char *p, int whole, int cents) {
    char d[16];
    int n, i;
    n = 0;
    d[n] = '0' + whole % 10; ++n; whole = whole / 10;
    while (whole) { d[n] = '0' + whole % 10; ++n; whole = whole / 10; }
    i = 0;
    while (n) { --n; p[i] = d[n]; ++i; }
    p[i] = '.';
    p[i + 1] = '0' + cents / 10;
    p[i + 2] = '0' + cents % 10;
    return i + 3;
}

static int vfs_dec(char *p, int v);
static int vfs_heapinfo;        // the host says how much of the heap is in use (C4IX_HEAP_USED)

static int vfs_kv(char *p, int n, char *name, int v);

// RAM files' bytes under D, and how many: c[0], c[1] those written and not
// the host's too (persist has not saved them, or they are /tmp's)
static void vfs_ramuse(struct vnode *d, int *c) {
    struct vnode *vn;
    vn = d->child;
    while (vn) {
        if (vn->type == VN_DIR) vfs_ramuse(vn, c);
        else if (vn->type == VN_RAMFILE && vn->data && !vn->backed) { c[0] = c[0] + vn->cap; c[1] = c[1] + 1; }
        vn = vn->next;
    }
}

enum { VFS_MOUNTS = 4 };            // disks mounted at once (vfs_mount)
static int vfs_mounts_text(char *out, int max);
static int vfs_puts(char *p, int n, char *s) { while (*s) { p[n] = *s; ++n; ++s; } return n; }
// ... with each ~ a tab: c4lc, without -conforming, makes \t a backspace
// (8), which /proc's lines in Linux's forms must not have
static int proc_putt(char *p, int n, char *s) { while (*s) { p[n] = *s == '~' ? 9 : *s; ++n; ++s; } return n; }
// /proc/version's image id: the kernel's code, as the host loaded it,
// folded into 32 bits (FNV-1a over its words), with the word size; made
// at the first read, since it reads the whole image. The same kernel on
// the same host gives the same id. 0 where the host does not say where
// the image is (boot.c).
static int vfs_imgid;
static int vfs_imgkb;
static void vfs_imgsum() {
    int *w, *e, h;
    if (vfs_imgkb || !host_has(C4IX_I_C4MJS)) return;
    w = (int *)*(int *)C4IX_IMG_CODE;
    e = (int *)*(int *)C4IX_IMG_DATA;
    if (!w || e <= w) return;
    vfs_imgkb = (*(int *)C4IX_IMG_END - *(int *)C4IX_IMG_CODE + 1023) / 1024;
    h = -2128831035;                      // FNV's offset basis, 0x811c9dc5
    h = (h ^ (int)sizeof(int)) * 16777619 & 0xffffffffL;
    while (w < e) {
        h = (h ^ (*w & 0xffffffffL)) * 16777619 & 0xffffffffL;
        ++w;
    }
    vfs_imgid = h;
}
static int vfs_hex8(char *p, int v) {
    int i, d;
    i = 0;
    while (i < 8) {
        d = (v >> (28 - 4 * i)) & 15;
        p[i] = d < 10 ? '0' + d : 'a' + d - 10;
        ++i;
    }
    return 8;
}

static void vfs_proc(struct vnode *vn) {
    int ms, n, size, k, r[2], c[12];
    // a process's own (F8): /proc/N/stat, status, cmdline
    if (vn->procx >= PX_STAT && vn->procx <= PX_CMDLINE) { proc_pid_text(vn); return; }
    if (vn->procx == PX_MAPS) { proc_maps_text(vn); return; }
    // /proc/net/dev: the network's counts, Linux's form (net.c)
    if (vn->name[0] == 'd' && vn->name[1] == 'e' && vn->name[2] == 'v' && !vn->name[3]) {
        if (!vn_grow(vn, NET_DEV_MAX)) return;
        vn->size = net_dev_text(vn->data);
        return;
    }
    // /proc/kmsg: the kernel log (console.c), as dmesg prints it
    if (vn->name[0] == 'k') {
        if (!vn_grow(vn, KLOG_MAX + 1)) return;
        vn->size = klog_copy(vn->data);
        return;
    }
    // /proc/stat: each CPU's cycles, user, system and idle, and its naps;
    // context switches; the tasks by state (sched.c, docs/c4ix-metrics.md)
    if (vn->name[0] == 's') {
        if (!vn_grow(vn, SCHED_STAT_MAX)) return;
        vn->size = sched_stat_text(vn->data);
        return;
    }
    // /proc/loadavg: Linux's, the load over 1, 5 and 15 minutes (sched.c)
    if (vn->name[0] == 'l') {
        if (!vn_grow(vn, SCHED_LOADAVG_MAX)) return;
        vn->size = sched_loadavg_text(vn->data);
        return;
    }
    // /proc/diskstats: each disk's reads and writes since boot (blk.c)
    if (vn->name[0] == 'd' && vn->name[5] == 't') {
        if (!vn_grow(vn, BLK_STAT_MAX)) return;
        vn->size = blk_stat_text(vn->data);
        return;
    }
    // /proc/version: what this kernel is. First a line as Linux's says it,
    // "C4IX version 1.1.0 (64-bit, 302 calls)", then "name value" a line:
    // C4IX, its release (1, as since 2026-12-17, which setup, the desktop's
    // installer, c4exporter and the tests read), its word size, its image's
    // size and id (vfs_imgsum), its version (C4IX_VERSION: libc's uname -r)
    // and its system calls (what pkg and sh compare, older ones too)
    if (vn->name[0] == 'v') {
        if (!vn_grow(vn, 256)) return;
        vfs_imgsum();
        n = vfs_puts(vn->data, 0, "C4IX version " C4IX_VERSION " (");
        n = n + vfs_dec(vn->data + n, (int)sizeof(int) * 8);
        n = vfs_puts(vn->data, n, "-bit, ");
        n = n + vfs_dec(vn->data + n, SYS_TOP);
        n = vfs_puts(vn->data, n, " calls)\n");
        n = vfs_puts(vn->data, n, "sysname C4IX\nrelease 1\nbits ");
        n = n + vfs_dec(vn->data + n, (int)sizeof(int) * 8);
        n = vfs_puts(vn->data, n, "\nimage ");
        n = n + vfs_dec(vn->data + n, vfs_imgkb);
        vn->data[n++] = ' ';
        n = n + vfs_hex8(vn->data + n, vfs_imgid);
        n = vfs_puts(vn->data, n, "\nversion " C4IX_VERSION);
        // one past its last system call (SYS_TOP): what pkg holds a newer
        // system's packages to (pkg.c, hold_back)
        n = vfs_puts(vn->data, n, "\ncalls ");
        n = n + vfs_dec(vn->data + n, SYS_TOP);
        // the program that is the machine, and its version where it says
        // one (host.c host_program): "host c4pc 1.1.0"; none on native c4m
        if (host_program()) {
            n = vfs_puts(vn->data, n, "\nhost ");
            n = vfs_puts(vn->data, n, host_program());
        }
        vn->data[n++] = '\n';
        vn->data[n] = 0;
        vn->size = n;
        return;
    }
    // /proc/meminfo: where memory is, in KB, "name value" a line (free
    // prints it): the heap, its use, what is free and the biggest block
    // of that; RAM files written and not saved, and how many; files kept
    // from the host as a cache, and how many; files' bytes left on the
    // host; and under the MMU the heap's blocks of single frames, every
    // block of frames, how many, the frames in use in them and the blocks
    // less than an eighth in use (mmu_counts), and swap: its slots, the pages out
    // and in since boot, the tasks load control holds, the pages moved in memory;
    // and under the MMU, of the reading process's own space, the addresses left
    // to hand out and the longest run of them (space, spacerun: mmu_room)
    // /proc/diskinfo: what each disk is, as the machine says, "hd0 primary
    // master, QEMU HARDDISK" a line ("hd0" alone where it says nothing):
    // the installer's list of disks (blk.c, blk_model)
    if (vn->name[0] == 'd' && vn->name[4] == 'i') {
        size = blk_count();
        if (!vn_grow(vn, size * 80 + 1)) return;
        n = 0; ms = 0;
        while (ms < size) {
            blk_name(ms, vn->data + n);
            while (vn->data[n]) ++n;
            vn->data[n++] = ' ';
            k = blk_model(ms, vn->data + n, 72);
            if (k > 0) n = n + k; else --n;
            vn->data[n++] = '\n';
            ++ms;
        }
        vn->data[n] = 0;
        vn->size = n;
        return;
    }
    // /proc/disks: the block devices, "hd0 SECTORS rw" a line, and each
    // partition after its disk, "hd0p1 SECTORS rw START TYPE" (blk.c)
    if (vn->name[0] == 'd') {
        size = blk_count();
        if (!vn_grow(vn, size * 5 * 48 + 1)) return;
        n = 0; ms = 0;
        while (ms < size * 5) {
            k = ms % 5 ? blk_part(ms / 5, ms % 5) : ms / 5;
            if (blk_valid(k)) {
                blk_name(k, vn->data + n);
                while (vn->data[n]) ++n;
                vn->data[n++] = ' ';
                n = n + vfs_dec(vn->data + n, blk_sectors(k));
                if (blk_flags(k) & 1) { memcpy(vn->data + n, " ro", 3); } else { memcpy(vn->data + n, " rw", 3); }
                n = n + 3;
                if (ms % 5) {
                    vn->data[n++] = ' ';
                    n = n + vfs_dec(vn->data + n, blk_start(k));
                    vn->data[n++] = ' ';
                    n = n + vfs_dec(vn->data + n, blk_type(k));
                }
                vn->data[n++] = '\n';
            }
            ++ms;
        }
        vn->size = n;
        return;
    }
    // /proc/mounts: the disks mounted, "hd0 /mnt/disk ext2 rw" a line
    if (vn->name[0] == 'm' && vn->name[1] == 'o') {
        n = vfs_mounts_text(0, 0);
        if (!vn_grow(vn, n + 1)) return;
        vn->size = vfs_mounts_text(vn->data, n);
        return;
    }
    if (vn->name[0] == 'm') {
        if (!vn_grow(vn, 768)) return;
        r[0] = 0; r[1] = 0;
        vfs_ramuse(rootdir, r);
        mmu_counts(c);
        // the heap, where the host says (libjs); plain c4m leaves the
        // words unset, and reading them there brought c4m down
        n = 0;
        if (vfs_heapinfo) {
            size = *(int *)C4IX_HEAP_END - *(int *)C4IX_HEAP_BASE;
            n = vfs_kv(vn->data, n, "heap ", size / 1024);
            n = vfs_kv(vn->data, n, "used ", *(int *)C4IX_HEAP_USED / 1024);
            n = vfs_kv(vn->data, n, "free ", (size - *(int *)C4IX_HEAP_USED) / 1024);
        }
        if (c[5] >= 0) n = vfs_kv(vn->data, n, "largest ", c[5] / 1024);
        n = vfs_kv(vn->data, n, "files ", r[0] / 1024);
        n = vfs_kv(vn->data, n, "nfiles ", r[1]);
        n = vfs_kv(vn->data, n, "cached ", vfs_cachedbytes / 1024);
        n = vfs_kv(vn->data, n, "ncached ", vfs_ncached);
        n = vfs_kv(vn->data, n, "lazy ", vfs_lazybytes / 1024);
        if (mmu_on) {
            n = vfs_kv(vn->data, n, "frames ", c[0] / 1024);
            n = vfs_kv(vn->data, n, "blocks ", c[6] / 1024);
            n = vfs_kv(vn->data, n, "nblocks ", c[7]);
            n = vfs_kv(vn->data, n, "inuse ", c[8] / 1024);
            n = vfs_kv(vn->data, n, "sparse ", c[9] / 1024);
            if ((k = mmu_room(&ms)) >= 0) {
                n = vfs_kv(vn->data, n, "space ", k);
                n = vfs_kv(vn->data, n, "spacerun ", ms);
            }
        }
        if (c[1] > 0) {
            n = vfs_kv(vn->data, n, "swap ", c[1] * 4);
            n = vfs_kv(vn->data, n, "swapfree ", c[2] * 4);
            n = vfs_kv(vn->data, n, "swapouts ", c[3]);
            n = vfs_kv(vn->data, n, "swapins ", c[4]);
            n = vfs_kv(vn->data, n, "held ", c[10]);
            n = vfs_kv(vn->data, n, "moves ", c[11]);
        }
        if (mmu_on) {
            n = vfs_kv(vn->data, n, "mapdrops ", mm_drops);
            n = vfs_kv(vn->data, n, "mapreads ", mm_reads);
            n = vfs_kv(vn->data, n, "faultdrops ", mm_faultdrops);
        }
        n = vfs_kv(vn->data, n, "spilled ", sl4b_spilled());
        n = vfs_kv(vn->data, n, "rqlost ", sched_rqlost);
        vn->data[n] = 0;
        vn->size = n;
        return;
    }
    // /proc/cpuinfo: a block a processor, as Linux's: its number, the
    // machine (c4m, its word size, libjs's or a native one) and what the
    // host gives (host_info's bits, by name)
    if (vn->name[0] == 'c' && vn->name[1] == 'p') {
        k = host_info();
        if (!vn_grow(vn, (smp_ncpu > 0 ? smp_ncpu : 1) * 320 + 64)) return;
        n = 0; size = 0;
        while (size < (smp_ncpu > 0 ? smp_ncpu : 1)) {
            n = proc_putt(vn->data, n, "processor~: ");
            n = n + vfs_dec(vn->data + n, size);
            n = proc_putt(vn->data, n, "\nmodel name~: c4m");
            if (host_program()) {
                n = vfs_puts(vn->data, n, " (");
                n = vfs_puts(vn->data, n, host_program());
                n = vfs_puts(vn->data, n, ")");
            }
            n = vfs_puts(vn->data, n, ", ");
            n = n + vfs_dec(vn->data + n, (int)sizeof(int) * 8);
            n = proc_putt(vn->data, n, "-bit words\nword size~: ");
            n = n + vfs_dec(vn->data + n, (int)sizeof(int) * 8);
            n = proc_putt(vn->data, n, "\nprocessors~: ");
            n = n + vfs_dec(vn->data + n, smp_ncpu > 0 ? smp_ncpu : 1);
            n = proc_putt(vn->data, n, "\nflags~~:");
            if (k & C4IX_I_HRT) n = vfs_puts(vn->data, n, " hrt");
            if (k & C4IX_I_SIG) n = vfs_puts(vn->data, n, " signals");
            if (k & C4IX_I_FLT) n = vfs_puts(vn->data, n, " float");
            if (k & C4IX_I_FPU) n = vfs_puts(vn->data, n, " fpu");
            if (k & C4IX_I_PROT) n = vfs_puts(vn->data, n, " protected");
            if (k & C4IX_I_SMP) n = vfs_puts(vn->data, n, (k & C4IX_I_PAR) ? " smp threads" : " smp");
            if (k & C4IX_I_MMU) n = vfs_puts(vn->data, n, " mmu");
            if (k & C4IX_I_LM) n = vfs_puts(vn->data, n, " lm");
            if (mmu_compat) n = vfs_puts(vn->data, n, " compat32");   // 32-bit programs run here (plan-compat32)
            if (k & C4IX_I_BLK) n = vfs_puts(vn->data, n, " disks");
            n = vfs_puts(vn->data, n, "\n\n");
            ++size;
        }
        vn->data[n] = 0;
        vn->size = n;
        return;
    }
    if (!vn_grow(vn, 128)) return;
    // /proc/cache: what files' bytes are where (the cache, below): files
    // still on the host and their bytes, files read in and kept and their
    // bytes, and how many times one was dropped since boot
    if (vn->name[0] == 'c') {
        n = 0;
        memcpy(vn->data, "lazy ", 5); n = 5;
        n = n + vfs_dec(vn->data + n, vfs_nlazy); vn->data[n++] = ' ';
        n = n + vfs_dec(vn->data + n, vfs_lazybytes);
        memcpy(vn->data + n, "\ncached ", 8); n = n + 8;
        n = n + vfs_dec(vn->data + n, vfs_ncached); vn->data[n++] = ' ';
        n = n + vfs_dec(vn->data + n, vfs_cachedbytes);
        memcpy(vn->data + n, "\ndropped ", 9); n = n + 9;
        n = n + vfs_dec(vn->data + n, vfs_dropped);
        vn->data[n++] = '\n';
        vn->data[n] = 0;
        vn->size = n;
        return;
    }
    // /proc/random: where the kernel's random numbers come from (sys.c,
    // docs/c4ix-tls.md): "strong", a cryptographic source (the page's
    // crypto, the host's getrandom, RDSEED or RDRAND); "weak", one that is
    // not (a PC's TSC); "none". sshd on refuses all but strong
    // (docs/c4ix-ssh.md, S3): a host key made from the others can be guessed.
    if (vn->name[0] == 'r') {
        k = rng_source();
        n = vfs_puts(vn->data, 0, k == 2 ? "strong\n" : k == 1 ? "weak\n" : "none\n");
        vn->data[n] = 0;
        vn->size = n;
        return;
    }
    ms = __time() - vfs_boot_ms;
    if (ms < 0) ms = 0;
    n = vfs_fmt(vn->data, ms / 1000, ms % 1000 / 10);
    vn->data[n] = ' '; ++n;
    n = n + vfs_fmt(vn->data + n, ms / 100, ms % 100);
    vn->data[n] = '\n'; ++n;
    vn->data[n] = 0;
    vn->size = n;
}

static void vfs_cache_init();
// /proc and /dev: the kernel's, which a rename neither moves nor fills
static struct vnode *vfs_procdir;
static struct vnode *vfs_devdir;

void vfs_init() {
    struct vnode *vn;
    con_init();
    vn_cache = sl4b_cache_create("vnode", sizeof(struct vnode), 8);
    file_cache = sl4b_cache_create("file", sizeof(struct file), 16);
    console = (struct vnode *)sl4b_alloc(vn_cache);
    console->type = VN_CONSOLE;
    console->refs = 1;
    console->name = console->sname;
    vn_setname(console, "console", -1);

    rootdir = (struct vnode *)sl4b_alloc(vn_cache);
    rootdir->type = VN_DIR;
    rootdir->refs = 1;
    rootdir->parent = rootdir;        // ".." at the root is the root
    rootdir->name = rootdir->sname;
    vn_setname(rootdir, "/", -1);
    console->ino = 1;
    rootdir->ino = 2;
    vfs_ino = 2;

    // /tmp exists from boot, for scratch files (init's demo, cc's
    // objects, the IDE's one-file build). The whole tree is writable,
    // so there is no /ram as C4KE and C4DOS have. Intermediate
    // directories are NOT created implicitly -- open() does not do
    // that in any Unix -- so this one is made here rather than
    // silently conjured on first use. Everyone's, sticky (01777, U2): a
    // file in it is its owner's alone to remove or rename
    if ((vn = vfs_mkdir("/tmp"))) vn->mode = 1023 | 4096;
    // /tmp/.doas: doas's timestamps (persist, plan-nonroot.md NR5), root's
    // and 0700, made here before any user could make something of theirs
    // at that name in a directory everyone writes (doas refuses one that
    // is not root's own 0700 directory, and does not follow a link)
    if ((vn = vfs_mkdir("/tmp/.doas"))) vn->mode = 448 | 4096;
    // /dev/null: reads end at once, writes go nowhere (VN_NULL)
    vfs_devdir = vfs_mkdir("/dev");
    if ((vn = vfs_ramfile("/dev/null"))) vn->type = VN_NULL;
    // /dev/urandom and /dev/random: the kernel's random bytes, both never
    // waiting (Linux's since 5.6), as sys.c's generator is keyed at once
    if ((vn = vfs_ramfile("/dev/urandom"))) vn->type = VN_RANDOM;
    if ((vn = vfs_ramfile("/dev/random"))) vn->type = VN_RANDOM;
    // /dev/zero and /dev/full; /dev/stdin, /dev/stdout and /dev/stderr, the
    // task's own fds opened again, and /dev/fd, whose N sys_open knows (F5)
    if ((vn = vfs_ramfile("/dev/zero"))) vn->type = VN_ZERO;
    if ((vn = vfs_ramfile("/dev/full"))) vn->type = VN_FULL;
    if ((vn = vfs_ramfile("/dev/stdin"))) { vn->type = VN_FDREF; vn->host = 0; }
    if ((vn = vfs_ramfile("/dev/stdout"))) { vn->type = VN_FDREF; vn->host = 1; }
    if ((vn = vfs_ramfile("/dev/stderr"))) { vn->type = VN_FDREF; vn->host = 2; }
    vfs_mkdir("/dev/fd");
    // pseudo-terminals (console.c, "terminals"): /dev/ptmx makes a pair,
    // whose slave is /dev/pts/N, made as N is first used
    if ((vn = vfs_ramfile("/dev/ptmx"))) vn->type = VN_PTMX;
    vfs_mkdir("/dev/pts");
    // /proc/uptime, the clock (vfs_proc)
    vfs_boot_ms = __time();
    vfs_procdir = vfs_mkdir("/proc");
    if ((vn = vfs_ramfile("/proc/uptime"))) vn->type = VN_PROC;
    // /proc/kmsg: the kernel log, which dmesg prints (console.c)
    if ((vn = vfs_ramfile("/proc/kmsg"))) vn->type = VN_PROC;
    // /proc/cache: files on the host and in RAM (the cache, below)
    if ((vn = vfs_ramfile("/proc/cache"))) vn->type = VN_PROC;
    // /proc/meminfo: where memory is, which free prints (vfs_proc)
    if ((vn = vfs_ramfile("/proc/meminfo"))) vn->type = VN_PROC;
    // /proc/cpuinfo: the processors, the machine's word (vfs_proc)
    if ((vn = vfs_ramfile("/proc/cpuinfo"))) vn->type = VN_PROC;
    // /proc/mounts: the disks mounted (vfs_mount)
    if ((vn = vfs_ramfile("/proc/mounts"))) vn->type = VN_PROC;
    // /proc/disks: the block devices (blk.c)
    if ((vn = vfs_ramfile("/proc/disks"))) vn->type = VN_PROC;
    // /proc/diskinfo: what each disk is (blk.c, blk_model)
    if ((vn = vfs_ramfile("/proc/diskinfo"))) vn->type = VN_PROC;
    // /proc/random: strong, weak or none, the random numbers' source (vfs_proc)
    if ((vn = vfs_ramfile("/proc/random"))) vn->type = VN_PROC;
    // the numbers c4exporter serves (docs/c4ix-metrics.md): the CPUs'
    // time, the load, the disks' reads and writes, the kernel (vfs_proc)
    if ((vn = vfs_ramfile("/proc/stat"))) vn->type = VN_PROC;
    if ((vn = vfs_ramfile("/proc/loadavg"))) vn->type = VN_PROC;
    if ((vn = vfs_ramfile("/proc/diskstats"))) vn->type = VN_PROC;
    if ((vn = vfs_ramfile("/proc/version"))) vn->type = VN_PROC;
    vfs_mkdir("/proc/net");                 // vfs_ramfile makes only the leaf
    if ((vn = vfs_ramfile("/proc/net/dev"))) vn->type = VN_PROC;
    vfs_cache_init();
    // /var/log/kernel: the console, logged (console.c)
    con_logopen();
    klog("vfs: / and /tmp in RAM, /proc/uptime and /proc/kmsg made when read, /var/log/kernel\n");
}

// What the boot left on the host (SYS_LAZYFILE): files, and their bytes
int vfs_nlazy, vfs_lazybytes;

// /var/log/kernel, made at boot. The kernel holds a reference, so it
// cannot be unlinked from under the console.
struct vnode *vfs_klog() {
    struct vnode *vn;
    vfs_mkdir("/var");
    vfs_mkdir("/var/log");
    if ((vn = vfs_ramfile("/var/log/kernel"))) ++vn->refs;
    return vn;
}

int vfs_logc(struct vnode *vn, int c, int max) {
    if (vn->size >= max || !vn_grow(vn, vn->size + 1)) return 0;
    vn->data[vn->size] = c;
    ++vn->size;
    return 1;
}

struct vnode *vfs_root() { return rootdir; }

// The task's "/": the directory chroot made its root, or the system's.
// Absolute paths start there, ".." stops there, getcwd counts from there
struct vnode *vfs_troot() {
    struct task *t;
    if (!(t = sched_current())) return rootdir;
    t = FDT(t);
    return t->root ? t->root : rootdir;
}

int vfs_isdir(struct vnode *vn) {
    if (!vn) return 0;
    return vn->type == VN_DIR;
}

// The task's working directory, defaulting to the root for anything
// that has not set one (the boot task, or a task created before the
// VFS was up).
struct vnode *vfs_cwd() {
    struct task *t;
    if (!(t = sched_current())) return rootdir;
    t = FDT(t);
    if (!t->cwd) t->cwd = rootdir;
    return t->cwd;
}

// ---- path resolution ----
//
// One component at a time, which is the whole point of having
// directories: "." and ".." mean something, and a name is only ever
// matched against the entries of one directory.

static void vfs_dirfill(struct vnode *dir);

// NAME (LEN bytes) among DIR's entries as they are, not filled first
static struct vnode *vfs_child_plain(struct vnode *dir, char *name, int len) {
    struct vnode *vn;
    int i;
    vn = dir->child;
    while (vn) {
        i = 0;
        while (i < len) {
            if (vn->name[i] != name[i]) { i = -1; break; }
            ++i;
        }
        if (i == len) { if (!vn->name[len]) return vn; }
        vn = vn->next;
    }
    return 0;
}
static void proc_fill(struct vnode *dir);
static int proc_live(struct vnode *vn);
static void proc_link_fill(struct vnode *vn);
static int proc_linkok(struct task *c, struct vnode *vn);
static void proc_pid_text(struct vnode *vn);
static void proc_maps_text(struct vnode *vn);
// A program that lists a directory asks for its files in the same order, and
// a search of its entries from the first, each time, is the square of them:
// half of what it cost mc to open 1,000. So a search of some length leaves
// where it ended, and the next one in that directory starts there and comes
// round to the first. The same for an entry by number (vfs_direntry), which
// is good while the first entry is the one it was (new ones go in front).
// An entry taken out ends both (vn_detach, e2_forget); /proc's have neither.
enum { VFS_HINT_MIN = 16 };
static struct vnode *hint_dir, *hint_vn;                    // vfs_child's
static struct vnode *list_dir, *list_first, *list_vn;       // vfs_direntry's
static int list_at, list_max;
static struct vnode *vfs_child(struct vnode *dir, char *name, int len) {
    struct vnode *vn, *from;
    int i, n;
    if (!vfs_isdir(dir)) return 0;
    vfs_dirfill(dir);
    from = dir == hint_dir ? hint_vn : 0;
    vn = from ? from : dir->child;
    n = 0;
    while (vn) {
        if (vn->name[0] == name[0]) {
            i = 0;
            while (i < len) {
                if (vn->name[i] != name[i]) { i = -1; break; }
                ++i;
            }
            if (i == len) {
                if (!vn->name[len]) {
                    if ((from || n > VFS_HINT_MIN) && !vn->procx) { hint_dir = dir; hint_vn = vn; }
                    return vn;
                }
            }
        }
        ++n;
        if (!(vn = vn->next) && from) { vn = dir->child; from = 0; n = VFS_HINT_MIN; }
    }
    return 0;
}

static struct vnode *vn_alloc(int type);

// What a directory entry names: a link's file, or the entry itself.
static struct vnode *vn_res(struct vnode *vn) {
    if (vn && vn->type == VN_LINK) return vn->target;
    return vn;
}

static struct vnode *vfs_walk3(char *path, int create, int mkdir, int follow, int *err);

// ---- permissions (plan-users.md U2; docs/c4ix-users.md) ----
//
// One check for every way in: the walk (a directory searched, an entry
// made), open, exec and the calls that change a file. Root, euid 0, may
// read and write anything and search any directory, and run anything with
// an x bit -- or any C4R program: C4IX's tools make their output with no
// mode, or fopen's 0666, and nothing gives it x after, as Linux's linkers
// do -- or any file with no mode of its own, as before modes were kept
// (Busybox's shell runs a script exec says ENOEXEC of). Anyone else is the file's owner, else in its group (effective or
// supplementary), else other, Unix's order: the first that fits decides.
// The kernel's own tasks are root; so is a walk vfs_kernel is set for
// (console.c making /dev/pts/N for whoever opened /dev/ptmx).
static int vn_is_program(struct vnode *vn);
int vfs_kernel;
static int vfs_real;          // access(2)'s: the real ids, not the effective
static int vfs_werr;          // why the last walk failed: a VE_*, 0 if it did not

int vfs_walkerr() { return vfs_werr; }

static struct task *vfs_cred() {
    struct task *t;
    if (vfs_kernel || !(t = sched_current())) return 0;
    return CRED(t);
}
static int cred_uid(struct task *c) { return !c ? 0 : vfs_real ? c->ruid : c->euid; }
static int cred_ingroup(struct task *c, int gid) {
    int i;
    if ((vfs_real ? c->rgid : c->egid) == gid) return 1;
    i = 0;
    while (i < c->ngroups) { if (c->groups[i] == gid) return 1; ++i; }
    return 0;
}
// VN's twelve mode bits: its own, or the ones stat makes up (vn_stat)
int vn_perm(struct vnode *vn) {
    if (vn->type == VN_LINK && vn->target) vn = vn->target;
    if (vn->mode && vn->type != VN_SYMLINK) return vn->mode & 4095;
    if (vn->type == VN_DIR) return 493;                          // 0755
    if (vn->type == VN_RAMFILE) return vn_is_program(vn) ? 493 : 420;   // 0755, 0644
    if (vn->type == VN_SYMLINK) return 511;                      // 0777
    if (vn->type == VN_PROC) return 292;                         // 0444
    return 438;                                                  // 0666: pipes, terminals
}
static void proc_own(struct vnode *vn);
// a C4R program on a disk, not read in yet, by its first bytes there:
// vn_is_program, which a listing asks of every file, does not read the disk
static int vn_is_e2prog(struct vnode *vn) {
    char s[4];
    if (vn->type != VN_RAMFILE || !vn->lazy || !vn->e2 || vn->size < 13) return 0;
    return ext2_read(vn->e2, vn->e2ino, s, 0, 3) == 3 && s[0] == 'C' && s[1] == '4' && s[2] == 'R';
}
static int cred_may(struct task *c, struct vnode *vn, int want) {
    int m;
    want = want & 7;
    if (vn->type == VN_LINK && vn->target) vn = vn->target;
    if (vn->procx) proc_own(vn);
    // root's first, and its mode only for x: a RAM file's made-up mode
    // looks at its bytes (vn_is_program), a read of the host's for each of
    // the root archive's files opened
    if (!cred_uid(c)) {
        if (!(want & ACC_X) || vn->type == VN_DIR || !vn->mode) return 1;
        return (vn_perm(vn) & 73) || vn_is_program(vn) || vn_is_e2prog(vn);   // 0111
    }
    m = vn_perm(vn);
    if (cred_uid(c) == vn->uid) m = m >> 6;
    else if (cred_ingroup(c, vn->gid)) m = m >> 3;
    return (m & want) == want;
}
int vfs_may(struct vnode *vn, int want) { return cred_may(vfs_cred(), vn, want); }
// may the task change VN's mode, owner or times as only its owner may
int vfs_owns(struct vnode *vn) {
    struct task *c;
    c = vfs_cred();
    if (vn->type == VN_LINK && vn->target) vn = vn->target;
    return !cred_uid(c) || cred_uid(c) == vn->uid;
}
// may the task take VN's entry out of DIR (unlink, rmdir, a rename's either
// end): w and x on DIR, and in a sticky directory (01000, /tmp) only the
// entry's owner, the directory's or root. 0, VE_ACCES or VE_PERM
static int vfs_maydel(struct vnode *dir, struct vnode *vn) {
    struct task *c;
    c = vfs_cred();
    if (!cred_uid(c)) return 0;
    if (!cred_may(c, dir, ACC_W | ACC_X)) return VE_ACCES;
    if ((vn_perm(dir) & 512) && cred_uid(c) != vn_res(vn)->uid && cred_uid(c) != dir->uid) return VE_PERM;
    return 0;
}
// A setuid or setgid file written to, cut, or given to another owner,
// loses setuid, and setgid where its group may run it (without, setgid is
// Linux's mandatory locking mark, and stays), as Linux's do
static void vn_killsuid(struct vnode *vn) {
    int m, n;
    if (vn->type != VN_RAMFILE) return;
    m = vn_perm(vn);
    n = m & ~2048;
    if (n & 8) n = n & ~1024;
    if (n == m) return;
    if (vn->e2) { ext2_chmod(vn->e2, vn->e2ino, n); ext2_commit(vn->e2); }
    vn->mode = n | 4096;
}
// VN, an entry found, opened with SYS_OPEN's FLAGS: 0, or -13 (EACCES)
int vfs_open_ok(struct vnode *vn, int flags) {
    int want;
    want = (flags & 3) == C4IX_O_RDONLY ? ACC_R : (flags & 3) == C4IX_O_WRONLY ? ACC_W : ACC_R | ACC_W;
    if (flags & C4IX_O_TRUNC) want = want | ACC_W;
    return vfs_may(vn, want) ? 0 : 0 - VE_ACCES;
}
// access(2) (SYS_ACCESS): may the task have WANT (ACC_R, ACC_W, ACC_X; 0,
// only that it is there) of what PATH names, every directory on the way
// searched, as its real ids -- or its effective ones, with ACC_EFFECTIVE.
// A write to a read-only disk is EROFS. 0, or -errno
int vfs_access(char *path, int want) {
    struct vnode *vn;
    int e;
    sched_lock();
    vfs_real = !(want & ACC_EFFECTIVE);
    vn = vn_res(vfs_walk3(path, 0, 0, 1, &e));
    if (vn && (want & 7) && !vfs_may(vn, want & 7)) { vn = 0; e = VE_ACCES; }
    if (vn && (want & ACC_W) && vn->e2 && ext2_ro(vn->e2)) { vn = 0; e = VE_ROFS; }
    vfs_real = 0;
    sched_unlock();
    return vn ? 0 : 0 - e;
}

// Walk PATH. When CREATE is set the final component is made as a
// file (or as a directory when MKDIR is set); intermediate
// components must already exist either way. A hard link at the end is
// followed to its file, and a symbolic link anywhere to what it names.
// vfs_walk2 is the walk that stops at the entry: a symbolic link at the
// end is not followed (lstat, readlink, unlink, rename).
static struct vnode *vfs_walk(char *path, int create, int mkdir) {
    return vn_res(vfs_walk3(path, create, mkdir, 1, 0));
}
static struct vnode *vfs_walk2(char *path, int create, int mkdir) {
    return vfs_walk3(path, create, mkdir, 0, 0);
}

// Symbolic links one walk follows at most: Linux's limit (ELOOP past it)
enum { VFS_MAXLINKS = 40 };

static int vfs_e2_nomake;         // vfs_link's walk: the disk's entry is ext2_link's
static int vfs_cmode = 0 - 1;     // the next create's mode (F3: vfs_ramfile_mode), -1 none
// The walk itself. A symbolic link met on the way -- always in the middle,
// at the end when FOLLOW is set -- is replaced by its target and the walk
// goes on from there: from the task's "/" for a target that starts with
// '/', else from the link's own directory. The rest of the path, after the
// link, is kept behind the target in a buffer of two halves the walk takes
// turns writing, made the first time a link is met. *ERR, if not 0, gets
// a VE_* when the walk fails: ENOENT, ENOTDIR, ELOOP, ENAMETOOLONG.
static struct vnode *vfs_walk3(char *path, int create, int mkdir, int follow, int *err) {
    struct vnode *dir, *vn, *top, *r;
    struct task *c;
    char *buf, *nb;
    int i, start, len, ino, links, tl, rl, e, k, chk, md, sg;

    // a path of PATH_MAX bytes or more, its 0 too, names nothing: what the
    // MMU's copy of a call's path refuses (sys.c UPATH_MAX), refused where
    // a task's path is read in place too (plan-longnames M3)
    k = 0;
    while (path[k]) {
        if (++k >= PATH_MAX) { vfs_werr = VE_NAMETOOLONG; if (err) *err = VE_NAMETOOLONG; return 0; }
    }
    // checked (U2): x on every directory looked in, w too on the one an
    // entry is made in. Root is never refused either, so its walk skips them
    c = vfs_cred();
    chk = cred_uid(c) != 0;
    top = vfs_troot();
    dir = (path[0] == '/') ? top : vfs_cwd();
    i = 0;
    if (path[0] == '/') ++i;
    buf = 0; links = 0; r = 0; e = VE_NOENT;

    while (1) {
        if (!path[i]) { r = dir; break; }         // "/" or "." etc.
        start = i;
        while (path[i]) { if (path[i] == '/') break; ++i; }
        len = i - start;
        while (path[i] == '/') ++i;              // collapse separators

        if (!len) continue;                       // trailing or doubled '/'
        if (len == 1) { if (path[start] == '.') continue; }
        if (chk && vfs_isdir(dir) && !cred_may(c, dir, ACC_X)) { e = VE_ACCES; break; }
        if (len == 2) {
            if (path[start] == '.') {
                // not above the task's root (chroot), nor the system's
                if (path[start + 1] == '.') { if (dir != top && dir->parent) dir = dir->parent; continue; }
            }
        }
        // a name longer than a vnode holds (VN_NAME_MAX, its 0 too) names
        // nothing and is made as nothing: ENAMETOOLONG, as Linux says past
        // NAME_MAX. It was cut to fit when made, and the cut name never
        // matched the whole one again, so a second create made a second file
        if (len >= VN_NAME_MAX) { e = VE_NAMETOOLONG; break; }
        // a name in something that is not a directory names nothing
        if (!vfs_isdir(dir)) { e = VE_NOTDIR; break; }

        vn = vfs_child(dir, path + start, len);
        if (!vn) {
            // only the LAST component may be created
            if (!create || path[i]) break;
            if (chk && !cred_may(c, dir, ACC_W)) { e = VE_ACCES; break; }
            if (!(vn = vn_alloc(mkdir ? VN_DIR : VN_RAMFILE))) { e = VE_NOSPC; break; }
            if (vn_setname(vn, path + start, len) < 0) { vn_free(vn); e = VE_NOSPC; break; }
            // its mode: the one asked for (F3), else 0644 or 0755 on a disk
            // and made up by stat in the RAM; its owner and group, the task's
            // -- in a setgid directory, the directory's group, and a
            // directory made there setgid too (U2, as Unix's)
            md = vfs_cmode >= 0 ? vfs_cmode : mkdir ? 493 : 420;
            sg = vn_perm(dir) & 1024;
            if (sg && mkdir) md = md | 1024;
            if (vfs_cmode >= 0 || (sg && mkdir)) vn->mode = md | 4096;
            vn->uid = task_fsuid(sched_current());
            vn->gid = sg ? dir->gid : task_fsgid(sched_current());
            if (dir->e2 && !vfs_e2_nomake) {
                // on the disk first: refused there (full, read-only), not made
                if (mkdir) ino = ext2_mkdir(dir->e2, dir->e2ino, vn->name, md);
                else ino = ext2_create(dir->e2, dir->e2ino, vn->name, md);
                if (!ino) { vn_free(vn); e = VE_NOSPC; break; }
                if (vn->uid || vn->gid) ext2_chown(dir->e2, ino, vn->uid, vn->gid);
                ext2_commit(dir->e2);
                vn->e2 = dir->e2; vn->e2ino = ino;
                vn->mode = md | 4096;
            }
            vn->parent = dir;
            vn->next = dir->child;
            dir->child = vn;
            r = vn;
            break;
        }
        if (vn->type == VN_SYMLINK && (path[i] || follow)) {
            // /proc's links (F8) say what they name now, to whoever may know (U3)
            if (vn->procx) {
                if (chk && !proc_linkok(c, vn)) { e = VE_ACCES; break; }
                proc_link_fill(vn);
            }
            // the link's target, then what was left after it
            if (++links > VFS_MAXLINKS) { e = VE_LOOP; break; }
            tl = vn->size;
            // an empty target names nothing; a disk's link to more than PATH_MAX
            // holds (one Linux made: its targets go to 4095) is too long
            if (tl <= 0 || !vn->data) { if (vn->e2 && vn->e2size >= PATH_MAX) e = VE_NAMETOOLONG; break; }
            rl = 0;
            while (path[i + rl]) ++rl;
            if (tl + 1 + rl >= PATH_MAX) { e = VE_NAMETOOLONG; break; }
            if (!buf && !(buf = vfs_malloc(2 * PATH_MAX))) { e = VE_NOSPC; break; }
            nb = path == buf ? buf + PATH_MAX : buf;
            memcpy(nb, vn->data, tl);
            k = tl;
            if (rl) { nb[k] = '/'; memcpy(nb + k + 1, path + i, rl); k = k + 1 + rl; }
            nb[k] = 0;
            path = nb;
            i = 0;
            if (path[0] == '/') { dir = top; ++i; }
            continue;
        }
        if (!path[i]) { r = vn; break; }          // last component
        dir = vn;                                 // descend
    }
    if (buf) free(buf);
    vfs_werr = r ? 0 : e;
    if (!r && err) *err = e;
    return r;
}

// PATH's entry, a symbolic link at its end not followed (O_EXCL's look)
struct vnode *vfs_lookup2(char *path) {
    return vfs_walk3(path, 0, 0, 0, 0);
}
// why PATH names nothing: VE_NOENT, VE_LOOP ...; 0 if it names something
int vfs_lookup_err(char *path) {
    int e;
    if (vfs_walk3(path, 0, 0, 1, &e)) return 0;
    return e;
}

static struct vnode *vn_alloc(int type) {
    struct vnode *vn;
    if (!(vn = (struct vnode *)sl4b_alloc(vn_cache))) return 0;
    vn->type = type;
    vn->refs = 0;
    vn->name = vn->sname;             // "" until named (vn_setname); a pipe's stays so
    vfs_ino = vfs_ino + 1;
    vn->ino = vfs_ino;
    vn->ranext = 0 - 1;
    vfs_touch(vn);
    return vn;
}

// Modification order. Not a clock -- this machine's clocks differ by
// host, and some hosts have none -- but a counter every create and
// every write takes the next value of. That orders any two changes,
// which is all a build tool needs to know which file is stale.
static int vfs_clock;

static void vn_unback(struct vnode *vn);

// the date, seconds since 1970 UTC: 0 on a machine with none (sys.c k_wall)
static int vfs_now() {
    int ms;
    return k_wall(&ms);
}

// The image's date (SYS_CLOCK 3, docs/c4ix-files.md): seconds since 1970
// when what the system's files hold last changed. vfsload gives it at boot,
// from the root archive's NAME.date (build-images.sh, disk64.sh). stat
// gives it as the times of a file that has none of its own (wsec 0: a
// host's lazy file, one written on a machine with no date), which read as
// 1970 before. 0 none: stat says 0, and libc the order of changes, as
// before. Set once (the first call that is taken wins), by root only, and
// never later than a day past the date where the machine has one.
int vfs_imgdate;
static int vfs_imgset;
int vfs_setimgdate(int euid, int s) {
    int now, r;
    if (euid != 0 || s < 0) return 0 - 1;
    now = vfs_now();
    if (now && s > now + 86400) return 0 - 1;
    r = 0 - 1;
    sched_lock();
    if (!vfs_imgset) { vfs_imgset = 1; vfs_imgdate = s; r = 0; }
    sched_unlock();
    if (!r) klog("vfs: the image's date is %d s\n", s);
    return r;
}

void vfs_touch(struct vnode *vn) {
    vfs_clock = vfs_clock + 1;
    vn->mtime = vfs_clock;
    vn->wsec = vfs_now();
    vn->csec = vn->wsec;
    if (vn->e2 && vn->type == VN_RAMFILE) vn->e2dirty = 1;
    // what it holds now is its own, not the host's
    if (vn->backed) vn_unback(vn);
    vn->sig = 0;
}

// ---- the cache: files whose bytes are the host's too ----
//
// A lazy file read in is kept (vfs_fill), but its bytes are still the
// host's: such a file is on this list, most recently used at the head,
// and when memory is short (vfs_trim) or an allocation finds none
// (vfs_malloc), files are dropped from its tail -- their bytes freed and
// the files lazy again, to be read from the host when next wanted. A
// file that changes leaves the list for good (vfs_touch). The root
// archive's files are such files where there is a drive to keep its tar
// (persist.c): they cost RAM only while in use.
enum { VFS_KEEP = 65536 };      // a lazy file this big or smaller is kept once read
int vfs_spans;                  // the host reads "NAME@OFF+LEN" (libjs; devices.js diskOpen)
static struct vnode *vfs_chead; // most recently used
struct vnode *vfs_ctail;
int vfs_ncached, vfs_cachedbytes, vfs_dropped;

// libjs announces both (C4IX_I_C4MJS). Native c4m reads whole files and
// says nothing of its heap: there a file is read in whole on first use,
// and dropped only when an allocation finds no memory.
static void vfs_cache_init() {
    vfs_spans = host_has(C4IX_I_C4MJS);
    vfs_heapinfo = vfs_spans;
}

static int vn_cached(struct vnode *vn) {
    return vn->cprev || vfs_chead == vn;
}

static void cache_out(struct vnode *vn) {
    if (!vn_cached(vn)) return;
    if (vn->cprev) vn->cprev->cnext = vn->cnext; else vfs_chead = vn->cnext;
    if (vn->cnext) vn->cnext->cprev = vn->cprev; else vfs_ctail = vn->cprev;
    vn->cnext = 0;
    vn->cprev = 0;
    --vfs_ncached;
    vfs_cachedbytes = vfs_cachedbytes - vn->cap;
}

static void cache_in(struct vnode *vn) {
    vn->cprev = 0;
    vn->cnext = vfs_chead;
    if (vfs_chead) vfs_chead->cprev = vn; else vfs_ctail = vn;
    vfs_chead = vn;
    ++vfs_ncached;
    vfs_cachedbytes = vfs_cachedbytes + vn->cap;
}

// it was used: to the head
static void cache_use(struct vnode *vn) {
    if (!vn_cached(vn) || vfs_chead == vn) return;
    cache_out(vn);
    cache_in(vn);
}

static void vn_unback(struct vnode *vn) {
    cache_out(vn);
    vn->backed = 0;
}

// its bytes freed: lazy again. A disk's file is then as long as e2size
// says (VN_END), which nothing kept while it was the RAM's: size was. Left
// at what it was when the disk was listed, 0 for a file made since, every
// file written and then dropped read as empty (a program: "not a .c4r",
// the Raspberry Pi's after a big package, 2026-12-16), or as short as it
// had been, and an append to it (e2_write_through) wrote over its start
static void vn_drop(struct vnode *vn) {
    cache_out(vn);
    if (vn->e2) vn->e2size = vn->size;
    free(vn->data);
    vn->data = 0;
    vn->cap = 0;
    vn->lazy = 1;
    ++vfs_nlazy;
    vfs_lazybytes = vfs_lazybytes + vn->size;
    ++vfs_dropped;
}

// no longer lazy: its bytes are in RAM, or it was emptied
static void vn_unlazy(struct vnode *vn) {
    if (!vn->lazy) return;
    vn->lazy = 0;
    --vfs_nlazy;
    vfs_lazybytes = vfs_lazybytes - vn->size;
}

static int vfs_ra_free();
static int wb_flush_vn(struct vnode *vn);
static int wb_flush_all();
static void wb_commit();
static int wb_free();
static int vfs_short() {
    int used, size;
    if (!vfs_heapinfo) return 0;
    used = *(int *)C4IX_HEAP_USED;
    size = *(int *)C4IX_HEAP_END - *(int *)C4IX_HEAP_BASE;
    return used > size / 8 * 7;
}

// May the cache let VN go? Not while it is open for writing, or held.
static int vn_droppable(struct vnode *vn) {
    return !vn->held && !vn->writers;
}

int vfs_reclaim(int want) {
    struct vnode *vn, *p;
    int freed;
    sched_lock();
    freed = vfs_ra_free() + wb_free();
    sched_unlock();
    if (!vfs_ctail) return freed;
    sched_lock();
    vn = vfs_ctail;
    while (vn && freed < want) {
        p = vn->cprev;
        if (vn_droppable(vn)) { freed = freed + vn->cap; vn_drop(vn); }
        vn = p;
    }
    sched_unlock();
    return freed;
}

int vfs_trim_slow() {
    struct vnode *vn, *p;
    if (!vfs_short()) return 0;
    sched_lock();
    vfs_ra_free();
    vn = vfs_ctail;
    while (vn && vfs_short()) {
        p = vn->cprev;
        if (vn_droppable(vn)) vn_drop(vn);
        vn = p;
    }
    sched_unlock();
}

// A disk's file bigger than VFS_KEEP is read where it is, at every read
// (above). A program's file was read whole from the disk at each exec: at
// 64 bits 26 MB for vim, 13 MB for mc, 1.6 MB for each Busybox command,
// every one a polled command or more on a Hyper-V disk (plan-editors-speed,
// item 2). Such a file, up to VFS_PROG_KEEP, is kept in RAM as a small one
// is, where twice its size can be had now without letting anything else
// go: the cache's files are dropped as before when memory is wanted
// (vfs_reclaim, the oldest first), and the file is read from the disk again
// after that. A file of up to VFS_READ_KEEP read from its start (a script:
// netrw's 470 KB) the same. Under the VFS's lock.
enum { VFS_PROG_KEEP = 33554432, VFS_READ_KEEP = 1048576 };
void vfs_keep_big(struct vnode *vn, int max) {
    char *p;
    if (!vn || !vn->lazy || !vn->e2 || vn->size <= VFS_KEEP || vn->size > max) return;
    if (vn->writers || vn->mmaps || vfs_short()) return;
    if (!C4OFF_SMALL(vn->e2size) || C4OFF_LO(vn->e2size) != vn->size) return;
    if (!(p = (char *)malloc(vn->size * 2 + 2))) return;
    free(p);
    vfs_fill(vn);
}

char *vfs_malloc(int n) {
    char *p;
    vfs_trim();
    while (!(p = (char *)malloc(n))) {
        if (!vfs_reclaim(n)) return mmu_kalloc(n);
    }
    return p;
}

// Growable storage for RAM files and pipes. c4m's realloc opcode is
// the known-broken one, so this is malloc + copy + free by hand. A
// file grown is about to change: it leaves the cache.
//
// Up to VN_STEP the buffer doubles. Past it, it is made a quarter bigger
// than asked (in 64 KB), and when even that is not there in one piece,
// exactly what was asked: the old buffer is held while the new one is
// filled, and doubling asked for one block twice the file's size. A
// second 44 MB file, or a cp of one, stopped at 32 MB ("no room") with
// two thirds of the memory free (2026-12-09, duke3d.grp over FTP).
//
// A file's first buffer is just what its first write asks for (64 bytes
// at least): a file written whole in one write, as an archive's are
// (archive.c arc_untar), is its size and no more, and one written a
// piece at a time doubles from there. Doubled from 64 bytes, the root
// archive's 1,920 files, 29,997 KB, held 38,374 KB, and vn_trim at their
// close gives back only 64 KB or more: 8 MB of test-c4ix-swap's 48 MB
// machine was slack, and on two CPUs the heap's biggest block came within
// 50 KB of c4sc's 1,445 KB of code (cc "out of memory loading /bin/c4sc").
enum { VN_STEP = 1048576, VN_ROUND = 65535 };

// A buffer of CAP bytes for what is in OLD, as far from it as the heap has
// room: where OLD is a big one, the new one goes below it, or else to the
// heap's top (mmu_mhigh). The heap gives the lowest place that fits, and a
// file grown through buffers each just above the last left its old one's hole
// below and the rest of the free memory above, neither enough for the next: a
// third 44 MB file stopped at 41 MB, needing 51.5 in one piece, with 88 MB
// free in pieces of 37.5 and less (test-c4pc-ftp's winscp.bin, 451). Below
// and above in turn, the two buffers are at the free memory's two ends, and
// it takes no more than the two of them.
static char *vn_far(char *old, int cap) {
    char *nd;
    nd = vfs_malloc(cap);
    if (!nd || !old || cap <= VN_STEP || nd < old) return nd;
    free(nd);
    if ((nd = (char *)mmu_mhigh(cap))) return nd;
    return vfs_malloc(cap);
}

static int vn_grow(struct vnode *vn, int need) {
    char *nd;
    int cap;

    if (vn->cap >= need) return 1;
    // more than the whole heap: no room, at once, not after the file cache
    // is dropped and pages put out looking for it (vfs_malloc, mmu_kalloc)
    if (vfs_heapinfo && need > *(int *)C4IX_HEAP_END - *(int *)C4IX_HEAP_BASE) return 0;
    if (vn->backed) vn_unback(vn);
    cap = vn->cap ? vn->cap : 64;
    if (!vn->cap) { if (cap < need) cap = need; }
    else if (need <= VN_STEP) { while (cap < need) cap = cap * 2; }
    else if (need < 1073741824) cap = (need + need / 4 + VN_ROUND) & ~VN_ROUND;
    else cap = need;
    nd = vn_far(vn->data, cap);
    if (!nd && need > VN_STEP && cap > need) { cap = need; nd = vn_far(vn->data, cap); }
    if (!nd) return 0;
    memset(nd, 0, cap);
    if (vn->size) memcpy(nd, vn->data, vn->size);
    if (vn->data) free(vn->data);
    vn->data = nd;
    vn->cap = cap;
    return 1;
}

// A RAM file's buffer given back down to its bytes and a page past them,
// once its last writer has closed it and nobody else has it open
// (file_unref). A buffer grows by doubling (vn_grow), so a file written
// a piece at a time could hold nearly twice its size for as long as it
// was there (one written whole in one write is its size already): the
// tree unpacked into RAM held 38 MB for 27 MB of files, and the kernel's
// own image in /build, past 1 MB since its terminals (docs/c4ix-ssh.md,
// S1), a buffer of 2 MB -- the 2 MB test-c4ix-swap's machine went short
// of. Only where it gives back VN_TRIM_MIN or more; the page left over is
// for an append, which then need not double it straight away. Not a disk's
// file (its blocks are what SYS_FMAP and the hypervisor's C_BOOTMAP name),
// one in the cache (backed: vfs_reclaim's), one whose bytes a caller has
// in place (held: vfs_getdata), nor without the MMU, where C4KE's
// VFS_GET hands a program the bytes in place for good, with no mark on the
// file that says so.
//
// A big one ends at the heap's bottom, with the kernel's other long-lived
// blocks: where its last buffer was there, by way of the top (vn_far), so
// that what it gives back is one piece with the rest of the free memory.
enum { VN_TRIM_MIN = 65536 };
static void vn_trim(struct vnode *vn) {
    char *nd, *lo;
    int cap;
    if (!mmu_on || vn->type != VN_RAMFILE || vn->lazy || vn->e2 || vn->backed || vn->held || !vn->data) return;
    cap = (vn->size / 4096 + 1) * 4096;
    if (vn->cap - cap < VN_TRIM_MIN) return;
    if (!(nd = vn_far(vn->data, cap))) return;
    memcpy(nd, vn->data, vn->size);
    memset(nd + vn->size, 0, cap - vn->size);
    free(vn->data);
    if (cap > VN_STEP && nd > vn->data && (lo = vfs_malloc(cap))) {
        if (lo < nd) { memcpy(lo, nd, cap); free(nd); nd = lo; }
        else free(lo);
    }
    vn->data = nd;
    vn->cap = cap;
}

static void vn_release(struct vnode *vn) {
    --vn->refs;
    if (vn->refs > 0) return;
    // a pty's side closed: /dev/pts/N stays, a master goes (console.c)
    if (vn->type == VN_PTS) { tty_closed(vn); return; }
    if (vn->type == VN_PTM) tty_closed(vn);
    if (vn->type == VN_PTMX) return;
    if (vn->type == VN_HOSTFILE) { close(vn->host); }
    if (vn->type == VN_SOCK) net_close(vn->host);
    // RAM files and directories outlive their descriptors: they ARE
    // the filesystem. A disk's file kept nameless for a name the disk has
    // (vn_unlink_mem) goes at its last close, written back already
    // (file_unref): that name, listed, makes a vnode of its own. One with
    // no name left anywhere (an orphan: vn_unlink_mem) goes, its disk's
    // inode with it, unless its bytes are still held
    if (vn->type == VN_RAMFILE) {
        if (vn->orphan) { if (!vn->held) vn_orphan_gone(vn); return; }
        if (!vn->parent && vn->e2ix && !vn->held && !vn->e2dirty) vn_free_file(vn);
        return;
    }
    if (vn->type == VN_PROC) return;
    if (vn->type == VN_DIR) return;
    if (vn->type == VN_CONSOLE) return;
    // So does anything else a directory lists, whatever its type: /dev/null
    // and /dev/urandom were freed at their last close while /dev still
    // listed them, and the slot came back as the next file made, in two
    // directories' lists at once. Dropbear's key, made after it read
    // /dev/urandom, closed /tmp's list on itself, and the next walk of /tmp
    // spun with the interrupts off (dropbearkey -t stopped the machine).
    // What goes is what has no name: a pipe, a socket, a host descriptor, a
    // pty's master (vn_alloc's, parent 0).
    if (vn->parent) return;
    // a FIFO's pipe: the FIFO opens a new one next time (F6)
    if (vn->type == VN_PIPE && vn->target) vn->target->target = 0;
    if (vn->data) free(vn->data);
    vn_free(vn);
}

struct vnode *vfs_lookup(char *path) {
    return vfs_walk(path, 0, 0);
}

struct vnode *vfs_ramfile(char *path) {
    struct vnode *vn;
    sched_lock();
    vn = vfs_walk(path, 1, 0);
    sched_unlock();
    return vn;
}
// ... made with MODE's twelve bits (the umask off already: SYS_OPEN's), if
// it is not there yet (F3)
struct vnode *vfs_ramfile_mode(char *path, int mode) {
    struct vnode *vn;
    sched_lock();
    vfs_cmode = mode & 4095;
    vn = vfs_walk(path, 1, 0);
    vfs_cmode = 0 - 1;
    sched_unlock();
    return vn;
}

// A RAM file whose bytes stay on the host until something needs them.
// vfsload makes these at boot instead of copying every file in its
// manifest: on a host that fetches files over a network (libjs in a
// browser) that is the difference between a boot that downloads the
// whole disk and one that downloads what it runs. The size is known
// now, so stat and ls are right before anything is read. HOST may be a
// span of a host file, "NAME@OFF+LEN" (vfs_spans): persist.c makes the
// root archive's files so, each its bytes in the tar kept on drive 1.
// It is a change, as writing the file would be: it takes the next
// modification stamp, so files made in a tar's order are ordered as
// unpacking them was.
static int vfs_lazydir(char *path, char *host);

int vfs_lazyfile(char *path, char *host, int size) {
    struct vnode *vn;
    char *h;
    int n;
    if (size < 0) return vfs_lazydir(path, host);
    sched_lock();
    if (!(vn = vfs_walk(path, 1, 0)) || vn->type != VN_RAMFILE) { sched_unlock(); return -1; }
    n = 0; while (host[n]) ++n;
    if (!(h = vfs_malloc(n + 1))) { sched_unlock(); return -1; }
    memcpy(h, host, n + 1);
    if (vn->hostname) free(vn->hostname);
    vn->hostname = h;
    vfs_touch(vn);
    // the host's bytes: when they changed is not known here (persist sets
    // it again, from its tar, where it was kept: vfs_utime)
    vn->wsec = 0; vn->csec = 0; vn->asec = 0;
    vn_unlazy(vn);
    if (vn->data) { free(vn->data); vn->data = 0; vn->cap = 0; }
    vn->size = size;
    vn->lazy = 1;
    vn->backed = 1;
    ++vfs_nlazy;
    vfs_lazybytes = vfs_lazybytes + size;
    sched_unlock();
    return 0;
}

// ---- directories whose entries are the host's ----
//
// A host directory: PATH holds whatever the host has under the name
// prefix HOST ("games/doom/"), but none of it is made until something
// first looks in it -- a lookup through it, a listing, an rmdir. Then
// the host's HOST.c4ix-dir (build-images.sh writes one in every such
// directory) says what is there, a line each: "SIZE NAME" a file, made a
// lazy file of the host's HOST + NAME, and "d NAME" a directory, made a
// host directory of HOST + NAME + "/" in its turn. vfsload makes one of
// each hostdir(PREFIX) in its manifest (SYS_LAZYFILE with a size of
// -1), where it made a lazy file of every host file under PREFIX at
// every boot: the games' sources and data were three thousand of them,
// four seconds of the boot. An entry the directory already has is left
// as it is, and a directory of the manifest's that the host has too gets
// the host's entries the same way, when it is first looked in.
//
// What is made is stamped 0, not a change: persist (which stats such a
// directory as device 3 and does not go in) saves only what is stamped
// after its epoch there. A directory waiting to be listed is one with a
// hostname, which is its prefix; once listed it has none.
static int vfs_lazydir(char *path, char *host) {
    struct vnode *vn;
    char *h;
    int n;
    sched_lock();
    if (!(vn = vfs_walk(path, 0, 0))) vn = vfs_walk(path, 1, 1);
    if (!vn || vn->type != VN_DIR || vn == rootdir) { sched_unlock(); return -1; }
    n = 0; while (host[n]) ++n;
    if (!n || host[n - 1] != '/' || !(h = vfs_malloc(n + 1))) { sched_unlock(); return -1; }
    memcpy(h, host, n + 1);
    if (vn->hostname) free(vn->hostname);
    vn->hostname = h;
    sched_unlock();
    return 0;
}

// One entry the listing names, NAME (LEN bytes) in DIR, whose host
// prefix is PFX (PL bytes): a lazy file of SIZE bytes, or with ISDIR a
// host directory. 0 when there was no memory for it.
static int vfs_dirent_make(struct vnode *dir, char *pfx, int pl, char *name, int len, int isdir, int size) {
    struct vnode *vn;
    char *h;
    if ((vn = vfs_child(dir, name, len))) {
        // the manifest's directory: the host's entries join it when it is looked in
        if (isdir && vn->type == VN_DIR && !vn->hostname) {
            if (!(h = vfs_malloc(pl + len + 2))) return 0;
            memcpy(h, pfx, pl); memcpy(h + pl, name, len); h[pl + len] = '/'; h[pl + len + 1] = 0;
            vn->hostname = h;
        }
        return 1;
    }
    if (!(h = vfs_malloc(pl + len + 2))) return 0;
    memcpy(h, pfx, pl); memcpy(h + pl, name, len);
    h[pl + len] = isdir ? '/' : 0; h[pl + len + 1] = 0;
    if (!(vn = vn_alloc(isdir ? VN_DIR : VN_RAMFILE))) { free(h); return 0; }
    if (vn_setname(vn, name, len) < 0) { vn_free(vn); free(h); return 0; }
    vn->parent = dir;
    vn->next = dir->child;
    dir->child = vn;
    vn->mtime = 0;
    vn->wsec = 0; vn->csec = 0; vn->asec = 0;   // a host's: not known
    vn->hostname = h;
    if (!isdir) {
        vn->size = size;
        vn->lazy = 1;
        vn->backed = 1;
        ++vfs_nlazy;
        vfs_lazybytes = vfs_lazybytes + size;
    }
    return 1;
}

static void vfs_dirlist(struct vnode *dir);
static void e2_dirlist(struct vnode *dir);

// (lookups take no lock, and this changes the tree)
static void vfs_dirfill(struct vnode *dir) {
    if (dir && (dir == vfs_procdir || dir->procx == PX_FDDIR)) { proc_fill(dir); return; }
    if (!dir || dir->type != VN_DIR || (!dir->hostname && !dir->e2unlisted)) return;
    sched_lock();
    if (dir->e2unlisted) e2_dirlist(dir);
    else if (dir->hostname) vfs_dirlist(dir);
    sched_unlock();
}

// ---- a disk's directories and files (ext2.c; docs/c4ix-ext2.md 3) ----
//
// A mounted directory and everything under it is backed by the disk: a
// directory's entries are made from its ext2 entries when it is first
// looked in, each file lazy until it is read (then read in whole and
// kept as a cache, or a big one read a range at a time), as a host's
// are. What changes is RAM's until its last writer closes it, and then
// the disk's again: the file rewritten (e2_flush). Making and removing go
// to the disk at once. Stamped 0 as a host's files are: older than
// anything made since the boot.
//
// One vnode an inode. A file the disk gives two names (a hard link made
// before the boot, or by another system) was two vnodes until 2026-12-25,
// one an entry, each with its own size and bytes: a file grown or cut by
// one name kept its old size by the other, and what a writer of one held
// in RAM (up to E2_SPILL, till its close) the other read as the disk's
// old bytes. Now a file the disk says has more than one name goes into
// an index by its disk and inode when it is listed (e2_backed), and each
// of its other names, as its directory is listed, is a link to it
// (VN_LINK, as link() makes one: e2_dirlist), so every name has the one
// size, the one RAM copy, write-back, read-ahead window, write-behind run,
// shared map and lock. The file's own entry, its first name listed, is
// the vnode itself; unlinking it moves the vnode into a link's place
// (vn_unlink_mem), as for a RAM file's links. A name unlinked while its
// file is open, with no other name listed yet but one on the disk (in a
// directory nobody has looked in), leaves the vnode nameless and in the
// index: the name listed next takes it back, and at its last close, with
// no name listed, it goes (vn_release). Directories have one name; FIFOs
// and symbolic links the disk gives two are still two vnodes, with
// nothing in RAM for one to keep from the other.
enum { E2_NIX = 64 };       // the index's chains (a power of 2)
static struct vnode *e2_ixh[E2_NIX];
static struct vnode *e2_ixfind(struct e2fs *fs, int ino) {
    struct vnode *vn;
    vn = e2_ixh[ino & (E2_NIX - 1)];
    while (vn && (vn->e2 != fs || vn->e2ino != ino)) vn = vn->e2ixnext;
    return vn;
}
static void e2_ixadd(struct vnode *vn) {
    int h;
    if (vn->e2ix) return;
    h = vn->e2ino & (E2_NIX - 1);
    vn->e2ixnext = e2_ixh[h];
    e2_ixh[h] = vn;
    vn->e2ix = 1;
}
static void e2_ixdel(struct vnode *vn) {
    struct vnode *p;
    int h;
    if (!vn->e2ix) return;
    vn->e2ix = 0;
    h = vn->e2ino & (E2_NIX - 1);
    if (e2_ixh[h] == vn) { e2_ixh[h] = vn->e2ixnext; vn->e2ixnext = 0; return; }
    p = e2_ixh[h];
    while (p && p->e2ixnext != vn) p = p->e2ixnext;
    if (p) p->e2ixnext = vn->e2ixnext;
    vn->e2ixnext = 0;
}
// how many names the disk has for VN's inode: 0 when it has none (or it
// is no disk's)
static int e2_names(struct vnode *vn) {
    int st[8];
    vn = vn_res(vn);
    if (!vn || !vn->e2 || ext2_stat(vn->e2, vn->e2ino, st) < 0 || !st[0]) return 0;
    return st[2];
}
// May VN, a disk's file with no name listed, stay nameless for its others
// on the disk? While it is open or held, or has what the disk could not
// take yet (e2dirty)
static int e2_keep_nameless(struct vnode *vn) {
    return vn->e2ix && (vn->refs > 0 || vn->held || vn->e2dirty) && e2_names(vn) > 0;
}
// FS's nameless files let go of, and the index's entries for FS (an
// unmount: the tree's own vnodes go in e2_forget)
static void e2_ixforget(struct e2fs *fs) {
    struct vnode *vn, *nx;
    int h;
    for (h = 0; h < E2_NIX; h++) {
        vn = e2_ixh[h];
        while (vn) {
            nx = vn->e2ixnext;
            if (vn->e2 == fs) {
                e2_ixdel(vn);
                // an orphan's inode freed now: its unmount did not wait for it
                if (vn->orphan) ext2_orphan_drop(fs, vn->e2ino);
                if (!vn->parent) vn_free_file(vn);
            }
            vn = nx;
        }
    }
}
static int e2_flush(struct vnode *vn);
// FS's nameless files written back (sync, an unmount): how many could not be
static int e2_ixflush(struct e2fs *fs) {
    struct vnode *vn;
    int h, bad;
    bad = 0;
    for (h = 0; h < E2_NIX; h++)
        for (vn = e2_ixh[h]; vn; vn = vn->e2ixnext)
            if (vn->e2 == fs && !vn->parent && vn->e2dirty && e2_flush(vn) < 0) ++bad;
    return bad;
}
// is any of FS's nameless files open (an unmount waits for it)
static int e2_ixbusy(struct e2fs *fs) {
    struct vnode *vn;
    int h;
    for (h = 0; h < E2_NIX; h++)
        for (vn = e2_ixh[h]; vn; vn = vn->e2ixnext)
            if (vn->e2 == fs && !vn->parent && (vn->refs > 0 || vn->held)) return 1;
    return 0;
}
static void e2_backed(struct vnode *vn, struct e2fs *fs, int ino) {
    int st[8];
    vn->e2 = fs;
    vn->e2ino = ino;
    vn->mtime = 0;
    vn->wsec = 0; vn->csec = 0; vn->asec = 0;
    if (ext2_stat(fs, ino, st) < 0) return;
    vn->mode = (st[0] & 4095) | 4096;     // its own: even 0000
    // its times, the inode's
    vn->wsec = st[5]; vn->asec = st[6]; vn->csec = st[7];
    vn->uid = st[3]; vn->gid = st[4];
    if (vn->type == VN_DIR) { vn->e2unlisted = 1; return; }
    // a FIFO (F6): a name, with nothing on the disk to read
    if ((st[0] & 61440) == 4096) { vn->type = VN_FIFO; vn->size = 0; return; }
    // a symbolic link: its target, read now (a fast one's is in its inode)
    if ((st[0] & 61440) == 40960) {
        vn->type = VN_SYMLINK;
        vn->mode = 0;
        vn->e2size = st[1];              // its target's length: past PATH_MAX, ENAMETOOLONG (vfs_readlink)
        if (st[1] > 0 && st[1] < PATH_MAX && (vn->data = vfs_malloc(st[1]))) {
            if (ext2_read(fs, ino, vn->data, 0, st[1]) == st[1]) { vn->size = st[1]; vn->cap = st[1]; }
            else { free(vn->data); vn->data = 0; }
        }
        return;
    }
    // its whole size, and what a word holds of it (2 GB less a byte, on a
    // 32-bit build): a bigger one is read where it is, a range at a time
    vn->e2size = ext2_size(fs, ino);
    vn->size = C4OFF_WORD(vn->e2size);
    vn->lazy = 1;
    vn->backed = 1;
    ++vfs_nlazy;
    vfs_lazybytes = vfs_lazybytes + st[1];
    // more names than this one: the others find it (e2_dirlist)
    if (st[2] > 1) e2_ixadd(vn);
}
static void e2_dirlist(struct vnode *dir) {
    char name[VN_NAME_MAX];
    struct vnode *vn, *t;
    int pos, ino, isdir, n, had, toolong;
    dir->e2unlisted = 0;
    had = dir->child != 0;          // (the disk has each name once)
    toolong = 0;
    pos = 0;
    while (ext2_dir_next(dir->e2, dir->e2ino, &pos, name, &ino, &isdir)) {
        // a name longer than a vnode holds (ext2_dir_next gives it as ""):
        // not listed. Cut to fit, two such names were one, and neither
        // could be removed or renamed by the cut name. Said once a directory
        if (!name[0]) {
            if (!toolong) klog("ext2: directory inode %d has a name longer than %d bytes: not listed\n", dir->e2ino, VN_NAME_MAX - 1);
            toolong = 1;
            continue;
        }
        if (vfs_nameeq(name, ".") || vfs_nameeq(name, "..")) continue;
        n = 0; while (name[n]) ++n;
        if (had && vfs_child(dir, name, n)) continue;
        // another name of a file listed already: a link to its vnode, or,
        // one with no name left listed, the vnode itself again
        if (!isdir && (t = e2_ixfind(dir->e2, ino))) {
            if (!t->parent) { vn = t; if (vn_setname(vn, name, n) < 0) return; }
            else {
                if (!(vn = vn_alloc(VN_LINK))) return;
                if (vn_setname(vn, name, n) < 0) { vn_free(vn); return; }
                vn->e2 = dir->e2;
                vn->target = t;
                vn->lnext = t->links;
                t->links = vn;
                ++t->nlinks;
            }
            vn->parent = dir;
            vn->next = dir->child;
            dir->child = vn;
            continue;
        }
        if (!(vn = vn_alloc(isdir ? VN_DIR : VN_RAMFILE))) return;
        if (vn_setname(vn, name, n) < 0) { vn_free(vn); return; }
        vn->parent = dir;
        vn->next = dir->child;
        dir->child = vn;
        e2_backed(vn, dir->e2, ino);
    }
}
// a disk's file written back: its bytes the disk's again, and a cache
static int e2_flush(struct vnode *vn) {
    if (!vn->e2 || !vn->e2dirty || vn->type != VN_RAMFILE || vn->lazy) return 0;
    // an orphan's bytes are nobody's after it closes: RAM keeps what changed
    // (not backed, so not dropped) till then, and the disk is not written
    if (vn->orphan) return 0;
    if (ext2_write(vn->e2, vn->e2ino, vn->data, vn->size) < 0) {
        klog("ext2: %s: could not be written back to the disk\n", vn->name);
        return 0 - 1;
    }
    vn->e2dirty = 0;
    ext2_commit(vn->e2);
    if (!vn->backed && vn_droppable(vn)) { vn->backed = 1; cache_in(vn); }
    return 0;
}
// every changed file under DIR written back; how many could not be
static int e2_flush_tree(struct vnode *dir) {
    struct vnode *vn;
    int bad;
    bad = 0;
    vn = dir->child;
    while (vn) {
        if (vn->type == VN_DIR) bad = bad + e2_flush_tree(vn);
        else if (vn->e2dirty && e2_flush(vn) < 0) ++bad;
        vn = vn->next;
    }
    return bad;
}

static void vfs_dirlist(struct vnode *dir) {
    char *pfx, *buf, *nb, *p, *e;
    char host[PATH_MAX];
    int fd, n, got, cap, pl, size, isdir, nl;
    pfx = dir->hostname;
    dir->hostname = 0;      // listed from here on, however this goes
    pl = 0; while (pfx[pl]) ++pl;
    if (pl + 10 > PATH_MAX) { free(pfx); return; }
    memcpy(host, pfx, pl); memcpy(host + pl, ".c4ix-dir", 10);
    if ((fd = open(host, 0)) < 0) { free(pfx); return; }
    cap = 4096; got = 0;
    if (!(buf = vfs_malloc(cap))) { close(fd); free(pfx); return; }
    while ((n = read(fd, buf + got, cap - 1 - got)) > 0) {
        got = got + n;
        if (got < cap - 1) continue;
        if (!(nb = vfs_malloc(cap * 2))) break;
        memcpy(nb, buf, got);
        free(buf);
        buf = nb;
        cap = cap * 2;
    }
    close(fd);
    buf[got] = 0;
    p = buf;
    while (*p) {
        e = p;
        while (*e && *e != 10) ++e;
        isdir = 0; size = 0;
        if (*p == 'd') { isdir = 1; ++p; }
        else while (*p >= '0' && *p <= '9') { size = size * 10 + *p - '0'; ++p; }
        if (*p == ' ') ++p;
        // (the length first: c4lc and c4fc order pl + (e - p) differently)
        nl = e - p;
        if (nl > 0 && nl < VN_NAME_MAX && pl + nl + 2 < PATH_MAX &&
            !vfs_dirent_make(dir, pfx, pl, p, nl, isdir, size)) break;
        p = *e ? e + 1 : e;
    }
    free(buf);
    free(pfx);
}

// PATH, saved (persist.c), is the host's again at HOST, its span of the
// snapshot just written: unless it has changed since STAMP, whose bytes
// are newer than the saved ones. It did not change, so its stamp stays
// (persist -d would see a change at every save otherwise). Read from
// there when wanted, as a file of the kept system is: a big one's bytes
// freed now, a small one's kept in the cache, to go when memory is short;
// while it is open to write or held, the cache keeps it (vn_droppable).
int vfs_relazy(char *path, char *host, int stamp) {
    struct vnode *vn;
    char *h;
    int n;
    sched_lock();
    if (!(vn = vfs_walk(path, 0, 0)) || vn->type != VN_RAMFILE || vn->mtime != stamp) { sched_unlock(); return -1; }
    n = 0; while (host[n]) ++n;
    // (taking the memory may drop it from the cache: lazy, as below)
    if (!(h = vfs_malloc(n + 1))) { sched_unlock(); return -1; }
    memcpy(h, host, n + 1);
    if (vn->hostname) free(vn->hostname);
    vn->hostname = h;
    vn->backed = 1;
    if (!vn->lazy) {
        if (vn->size > VFS_KEEP && vn_droppable(vn)) {
            cache_out(vn);
            free(vn->data);
            vn->data = 0;
            vn->cap = 0;
            vn->lazy = 1;
            ++vfs_nlazy;
            vfs_lazybytes = vfs_lazybytes + vn->size;
        } else if (!vn_cached(vn)) cache_in(vn);
    }
    sched_unlock();
    return 0;
}

// P from N gets "NAME V\n" (V not below 0); where it ends
static int vfs_kv(char *p, int n, char *name, int v) {
    while (*name) p[n++] = *name++;
    n = n + vfs_dec(p + n, v < 0 ? 0 : v);
    p[n++] = '\n';
    return n;
}

// P gets V in decimal; its length
static int vfs_dec(char *p, int v) {
    char d[12];
    int n, i;
    n = 0;
    d[n++] = '0' + v % 10; v = v / 10;
    while (v > 0) { d[n++] = '0' + v % 10; v = v / 10; }
    i = 0;
    while (n) p[i++] = d[--n];
    p[i] = 0;
    return i;
}

// Is this host name a span, NAME@OFF+LEN? Where its '@' is, or -1.
static int vfs_span_at(char *h) {
    int n, i, plus;
    n = 0; while (h[n]) ++n;
    i = n - 1; plus = -1;
    while (i > 0 && ((h[i] >= '0' && h[i] <= '9') || (h[i] == '+' && plus < 0))) {
        if (h[i] == '+') plus = i;
        --i;
    }
    if (i > 0 && h[i] == '@' && plus > i + 1 && plus < n - 1) return i;
    return -1;
}

// LEN bytes of VN's host bytes from POS into BUF, through a span; the
// count, or -1. A span's own offset is added to POS.
static int vfs_span_read(struct vnode *vn, char *buf, int pos, int len) {
    char name[PATH_MAX + 32];
    int at, off, i, k, fd, got, n;
    at = vfs_span_at(vn->hostname);
    off = 0;
    if (at >= 0) {
        i = at + 1;
        while (vn->hostname[i] != '+') { off = off * 10 + vn->hostname[i] - '0'; ++i; }
    } else { at = 0; while (vn->hostname[at]) ++at; }
    if (at >= PATH_MAX) return -1;
    memcpy(name, vn->hostname, at);
    k = at;
    name[k++] = '@';
    k = k + vfs_dec(name + k, off + pos);
    name[k++] = '+';
    vfs_dec(name + k, len);
    if ((fd = open(name, 0)) < 0) return -1;
    got = 0;
    while (got < len && (n = read(fd, buf + got, len - got)) > 0) got = got + n;
    close(fd);
    return got;
}

// Read a lazy file's bytes in from the host, and keep them: it is an
// ordinary RAM file from now on, and a cached one (above) while it does
// not change. A host file that has gone leaves it empty. With no memory
// for it, even once the cache has given up what it can, it stays lazy,
// and 0; so does a disk's file that the disk could not read whole, which
// taken as what did come, or as empty, the next write would have put on
// the disk in place of the rest.
int vfs_fill(struct vnode *vn) {
    int fd, n, size, got;
    char *nd;
    if (!vn || !vn->lazy) return 1;
    if (vn->e2) wb_flush_vn(vn);     // what waits to be written (write-behind), on the disk first
    size = vn->size;
    if (vn->e2 && vn->e2size > size) return 0;    // more than a word's worth: never in RAM whole
    if (!(nd = vfs_malloc(size + 1))) return 0;
    if (vn->e2) {
        got = ext2_read(vn->e2, vn->e2ino, nd, 0, size);
        if (got != size) { free(nd); return 0; }
        nd[got] = 0;
        vn_unlazy(vn);
        vn->data = nd; vn->cap = size + 1;
        if (vn->backed) cache_in(vn);
        return 1;
    }
    if ((fd = open(vn->hostname, 0)) < 0) {
        free(nd);
        vn_unlazy(vn);
        vn->size = 0;
        return 0;
    }
    got = 0;
    while (got < size && (n = read(fd, nd + got, size - got)) > 0) got = got + n;
    close(fd);
    nd[got] = 0;
    vn_unlazy(vn);
    vn->data = nd;
    vn->cap = size + 1;
    vn->size = got;
    if (vn->backed) cache_in(vn);
    return 1;
}

// ---- read-ahead (plan-fastdisk D3) ----
//
// A disk's file not in RAM was read from the disk at each read(): busybox's
// 4 KB reads of a 16 MB file, 4,096 disk commands. A read shorter than
// VFS_RA that starts at the file's start, or where its last read ended,
// now reads VFS_RA bytes from there at once into a window, and it and the
// reads after it are served from that until they pass its end. The windows
// are the machine's, VFS_NRA of them, the least recently used taken for a
// new one: files read side by side, or one by two readers, keep a window
// each. A window is known by its vnode and the vnode's number (ino: never
// given again), so one whose vnode went is never another file's; it holds
// while the file is still the disk's (lazy) and has not changed since it
// was read (mtime, which every change moves: a write through to the disk,
// a truncate, a file made the RAM's and written), and is dropped when it
// has. It is the inode's too: whenever ext2 writes an inode's bytes
// (ext2_pwrite, ext2_write: vfs_e2_wrote), every window of that inode
// goes, whichever name it was read by (two names of one file are one
// vnode since 2026-12-25: e2_dirlist; its other ways of writing still
// move mtime). Files and places under 2 GB (ints); none when memory is short
// (vfs_short), and vfs_reclaim and vfs_trim_slow let them all go, but the
// one being read into.
enum { VFS_RA = 131072, VFS_NRA = 4 };
static struct vnode *ra_vn[VFS_NRA];
static struct e2fs *ra_fs[VFS_NRA];     // the inode's disk and number (ra_eino)
static int ra_eino[VFS_NRA];
static int ra_ino[VFS_NRA], ra_mt[VFS_NRA], ra_pos[VFS_NRA], ra_len[VFS_NRA], ra_use[VFS_NRA];
static char *ra_buf[VFS_NRA];
static int ra_clock, ra_filling = 0 - 1, ra_spoilt;   // ra_spoilt: the inode being read into was written meanwhile
static void ra_drop(int i) {
    if (ra_buf[i]) free(ra_buf[i]);
    ra_buf[i] = 0;
    ra_vn[i] = 0;
}
// inode INO of FS written (ext2.c, as it writes it): its windows dropped,
// whatever name they were read by
void vfs_e2_wrote(struct e2fs *fs, int ino) {
    int i;
    for (i = 0; i < VFS_NRA; i++) if (ra_buf[i] && ra_vn[i] && ra_fs[i] == fs && ra_eino[i] == ino) ra_drop(i);
    if (ra_filling >= 0 && ra_fs[ra_filling] == fs && ra_eino[ra_filling] == ino) ra_spoilt = 1;
}
// every window let go but the one being read into: the bytes freed
static int vfs_ra_free() {
    int i, n;
    n = 0;
    for (i = 0; i < VFS_NRA; i++) if (ra_buf[i] && i != ra_filling) { ra_drop(i); n = n + VFS_RA; }
    return n;
}
// what a window of VN has at P, up to N bytes, into BUF: the count, 0 none
static int ra_take(struct vnode *vn, char *buf, int p, int n) {
    int i, k;
    for (i = 0; i < VFS_NRA; i++) {
        if (!ra_buf[i] || ra_vn[i] != vn || ra_ino[i] != vn->ino || ra_fs[i] != vn->e2 || ra_eino[i] != vn->e2ino) continue;
        if (ra_mt[i] != vn->mtime) { ra_drop(i); continue; }
        if (p < ra_pos[i] || p >= ra_pos[i] + ra_len[i]) continue;
        k = ra_pos[i] + ra_len[i] - p;
        if (k > n) k = n;
        memcpy(buf, ra_buf[i] + (p - ra_pos[i]), k);
        ra_clock = ra_clock + 1;
        ra_use[i] = ra_clock;
        return k;
    }
    return 0;
}
// a window of VN read from P's 4 KB (to E, the file's end): 1 when it has P,
// 0 when there is none (no memory, or the disk refused: read as before)
static int ra_fill(struct vnode *vn, int p, int e) {
    int i, w, p0, k, r;
    if (vfs_short()) return 0;
    w = 0;
    for (i = 0; i < VFS_NRA; i++) {
        if (!ra_buf[i]) { w = i; break; }
        if (ra_use[i] < ra_use[w]) w = i;
    }
    ra_vn[w] = 0;
    if (!ra_buf[w] && !(ra_buf[w] = vfs_malloc(VFS_RA))) return 0;
    p0 = p - p % 4096;
    k = e - p0 < VFS_RA ? e - p0 : VFS_RA;
    // known by its inode and mtime before the read: a write while the disk
    // reads (another task's, by either name) spoils it
    ra_fs[w] = vn->e2;
    ra_eino[w] = vn->e2ino;
    ra_mt[w] = vn->mtime;
    ra_spoilt = 0;
    ra_filling = w;
    r = ext2_read32(vn->e2, vn->e2ino, ra_buf[w], p0, k);
    ra_filling = 0 - 1;
    if (r <= p - p0 || ra_spoilt) { ra_drop(w); return 0; }
    ra_vn[w] = vn;
    ra_ino[w] = vn->ino;
    ra_pos[w] = p0;
    ra_len[w] = r;
    ra_clock = ra_clock + 1;
    ra_use[w] = ra_clock;
    return 1;
}
// ext2_read32's N bytes of VN at P (inside the file, which ends at E), by
// way of the windows: the count, or what ext2_read32 says went wrong
static int vfs_raread(struct vnode *vn, char *buf, int p, int n, int e) {
    int done, r;
    done = 0;
    while (done < n) {
        r = ra_take(vn, buf + done, p + done, n - done);
        if (r > 0) { done = done + r; vn->ranext = p + done; continue; }
        if (n - done < VFS_RA && (p + done == 0 || p + done == vn->ranext) && ra_fill(vn, p + done, e)) continue;
        r = ext2_read32(vn->e2, vn->e2ino, buf + done, p + done, n - done);
        if (r < 0) return done ? done : r;
        done = done + r;
        break;
    }
    vn->ranext = p + done;
    return done;
}

// LEN bytes of a RAM file from POS, into BUF: from RAM, or from the host
// where it is still there and the host reads spans. Fewer at the end;
// -1 when they cannot be had, and vfs_preaderr() why: ENOMEM or EIO.
static int vfs_prerr;
int vfs_preaderr() { return vfs_prerr; }
int vfs_pread(struct vnode *vn, char *buf, c4off pos, int len) {
    int n, p, e;
    if (len < 0) return -1;
    sched_lock();
    vfs_prerr = 5;
    // what waits to be written (write-behind) on the disk first
    if (vn->lazy && vn->e2 && wb_flush_vn(vn) < 0) { sched_unlock(); return -1; }
    // a disk's file and a place under 2 GB: in ints (C4OFF_SMALL)
    if (vn->lazy && vn->e2 && C4OFF_SMALL(pos) && C4OFF_SMALL(vn->e2size)) {
        p = C4OFF_LO(pos);
        e = C4OFF_LO(vn->e2size);
        n = p >= e ? 0 : e - p < len ? e - p : len;
        if (n > 0) n = vfs_raread(vn, buf, p, n, e);
        if (n < 0) { if (n == 0 - VE_NOMEM) vfs_prerr = VE_NOMEM; n = 0 - 1; }
        sched_unlock();
        return n;
    }
    if (pos < 0) { sched_unlock(); return -1; }
    // a disk's file (ext2) to its whole size, past 2 GB with C4IX_LFS
    if (pos >= VN_END(vn)) { sched_unlock(); return 0; }
    n = len;
    if (VN_END(vn) - pos < n) n = (int)(VN_END(vn) - pos);
    if (n <= 0) { sched_unlock(); return 0; }
    if (vn->lazy && vn->e2) {
        n = ext2_read(vn->e2, vn->e2ino, buf, pos, n);
        if (n < 0) { if (n == 0 - VE_NOMEM) vfs_prerr = VE_NOMEM; n = 0 - 1; }
    }
    else if (vn->lazy && vfs_spans) n = vfs_span_read(vn, buf, (int)pos, n);
    else if (vn->lazy && !vfs_fill(vn)) n = -1;
    else {
        if (pos >= vn->size) n = 0;                  // a host file that went
        else if (n > vn->size - (int)pos) n = vn->size - (int)pos;
        if (n > 0) memcpy(buf, vn->data + (int)pos, n);
        cache_use(vn);
    }
    sched_unlock();
    return n;
}

// What a path is, for a file browser: out[0] is 1 for a directory, 2 for
// a RAM file, 3 for anything else (the console, a pipe); out[1] is the
// size in bytes of a RAM file. -1 when there is no such entry.
// Is this file a program? A loaded file by its C4R signature; a lazy
// one by the host name behind it, so asking never fetches the file (a
// file browser asks for a whole folder at a time) -- except a span of a
// host file (the root archive's, in the tar kept on drive 1), which is
// in the host's memory already: its first three bytes, once.
static int vn_is_program(struct vnode *vn) {
    char s[4];
    int n;
    if (vn->type != VN_RAMFILE) return 0;
    if (vn->lazy && vfs_spans && vfs_span_at(vn->hostname) >= 0) {
        if (!vn->sig) vn->sig = vn->size >= 13 && vfs_span_read(vn, s, 0, 3) == 3 && s[0] == 'C' && s[1] == '4' && s[2] == 'R' ? 2 : 1;
        return vn->sig == 2;
    }
    if (vn->lazy) {
        n = 0;
        while (vn->hostname[n]) ++n;
        return n > 4 && vn->hostname[n - 4] == '.' && vn->hostname[n - 3] == 'c' &&
               vn->hostname[n - 2] == '4' && vn->hostname[n - 1] == 'r';
    }
    return vn->size >= 13 && vn->data[0] == 'C' && vn->data[1] == '4' && vn->data[2] == 'R';
}

// The first N words of the ST_* record (c4ix.h): out[0] 1 dir, 2 file,
// 3 other; out[1] bytes; out[2] 1 for a program; out[3] mtime; then the
// number, the names, a mode and a device. N is 4 for the callers from
// before there were more. The modes are made up -- there are no owners
// or permissions -- but say what ls and cp need: directories and
// programs are 0755, files 0644, the console and pipes 0666.
void vn_stat(struct vnode *vn, int *out, int n) {
    int st[ST_WORDS];
    int i, w;
    c4off sz;
    if (vn->procx) proc_own(vn);
    if (vn->type == VN_PROC) {
        // a file to anything that asks, read-only, as long as it is now
        vfs_proc(vn);
        st[ST_TYPE] = 2; st[ST_SIZE] = vn->size; st[ST_PROG] = 0; st[ST_MTIME] = vn->mtime;
        st[ST_INO] = vn->ino; st[ST_NLINK] = 1; st[ST_MODE] = 32768 | vn_perm(vn); st[ST_DEV] = 1;   // S_IFREG|0444, or /proc/N's own
        st[ST_SIZE_LO] = vn->size; st[ST_SIZE_HI] = 0;
        // made as it is read: now, as Linux's /proc says
        st[ST_WTIME] = vfs_now(); st[ST_ATIME] = st[ST_WTIME]; st[ST_CTIME] = st[ST_WTIME];
        st[ST_UID] = vn->uid; st[ST_GID] = vn->gid;
        if (n <= 0) n = 4;
        if (n > ST_WORDS) n = ST_WORDS;
        i = 0;
        while (i < n) { out[i] = st[i]; ++i; }
        return;
    }
    st[ST_TYPE] = vn->type == VN_DIR ? 1 : vn->type == VN_RAMFILE ? 2 : vn->type == VN_SYMLINK ? 4 : 3;
    st[ST_SIZE] = vn->type == VN_RAMFILE || vn->type == VN_SYMLINK ? vn->size : 0;
    // the size whole, two words of 32 bits: a disk's file past 2 GB
    sz = vn->type == VN_RAMFILE ? VN_END(vn) : vn->type == VN_SYMLINK ? (c4off)vn->size : 0;
#ifdef C4IX_LFS
    st[ST_SIZE_LO] = (int)(sz & 0xFFFFFFFFll); st[ST_SIZE_HI] = (int)(sz >> 32);
#else
    st[ST_SIZE_LO] = sz; st[ST_SIZE_HI] = 0;
#endif
    st[ST_PROG] = vn_is_program(vn);
    st[ST_MTIME] = vn->mtime;
    // its times; where it has none of its own, the image's (vfs_imgdate)
    w = vn->wsec ? vn->wsec : vfs_imgdate;
    st[ST_WTIME] = w; st[ST_ATIME] = vn->asec ? vn->asec : w; st[ST_CTIME] = vn->csec ? vn->csec : w;
    st[ST_UID] = vn->uid; st[ST_GID] = vn->gid;
    st[ST_INO] = vn->ino;
    st[ST_NLINK] = 1 + vn->nlinks;
    // a disk's file: its names on the disk, listed or not
    if (vn->type == VN_RAMFILE && vn->e2 && (i = e2_names(vn)) > 0) st[ST_NLINK] = i;
    if (vn->orphan) st[ST_NLINK] = 0;      // open with no name (fstat)
    st[ST_MODE] = vn->type == VN_DIR ? 16877 : vn->type == VN_RAMFILE ? (st[ST_PROG] ? 33261 : 33188)
                : vn->type == VN_SYMLINK ? 41471 : vn->spair ? 49590
                : vn->type == VN_PIPE || vn->type == VN_FIFO ? 4534 : 8630;   // S_IFDIR|0755, S_IFREG|0755 or 0644, S_IFLNK|0777, S_IFIFO|0666, S_IFCHR|0666
    st[ST_DEV] = (vn->type == VN_DIR && vn->hostname) ? 3
               : (vn->type == VN_RAMFILE || vn->type == VN_DIR || vn->type == VN_SYMLINK || vn->type == VN_FIFO) ? 1 : vn->type == VN_HOSTFILE ? 2 : 0;
    if (vn->e2) st[ST_DEV] = 4;
    // a mode of its own (a disk's file's, or chmod's): its bits, with the type's
    if (vn->mode && vn->type != VN_SYMLINK) st[ST_MODE] = (st[ST_MODE] & 61440) | (vn->mode & 4095);
    if (n <= 0) n = 4;
    if (n > ST_WORDS) n = ST_WORDS;
    i = 0;
    while (i < n) { out[i] = st[i]; ++i; }
}

int vfs_stat(char *path, int *out, int n) {
    struct vnode *vn;
    sched_lock();
    if (!(vn = vfs_walk(path, 0, 0))) { sched_unlock(); return -1; }
    vn_stat(vn, out, n);
    sched_unlock();
    return 0;
}

// ---- locks (F7, docs/c4ix-files.md) ----
//
// Advisory, as Unix's are: they stop only another lock, never a read or a
// write. Two kinds, apart as on Linux: fcntl's record locks, a range of a
// file each, owned by the process (its file table's task) and let go when
// it closes any descriptor of the file; and flock's, the whole file, owned
// by the open description and let go when its last descriptor closes. A
// read lock shares with other read locks; a write lock with nothing. One
// list for the machine: a lock is rare. A wait (F_SETLKW, flock without
// LOCK_NB) is a nap and the syscall again; EDEADLK where the owner in the
// way is itself waiting for this task.
struct vlock {
    struct vnode *vn;
    int owner;             // a process's id (fcntl), or its description (flock)
    int kind;              // 0 fcntl, 1 flock
    int wr;                // a write lock
    c4off start, end;      // fcntl's range, END past its last byte; -1 to the end
    struct vlock *next;
};
static struct vlock *vlocks;

// do [S1, E1) and [S2, E2) meet (-1: to the end)
static int lk_meet(c4off s1, c4off e1, c4off s2, c4off e2) {
    return (e1 < 0 || s2 < e1) && (e2 < 0 || s1 < e2);
}
// the first lock in the way of OWNER's of KIND, WR, [S, E) on VN; 0 none
static struct vlock *lk_conflict(struct vnode *vn, int owner, int kind, int wr, c4off s, c4off e) {
    struct vlock *l;
    l = vlocks;
    while (l) {
        if (l->vn == vn && l->kind == kind && l->owner != owner && (wr || l->wr) && lk_meet(s, e, l->start, l->end)) return l;
        l = l->next;
    }
    return 0;
}
// OWNER's KIND locks on VN over [S, E) taken away, what lies outside kept
// (a lock cut in two where it is taken from its middle)
static void lk_clear(struct vnode *vn, int owner, int kind, c4off s, c4off e) {
    struct vlock *l, **pp, *n;
    pp = &vlocks;
    while ((l = *pp)) {
        if (l->vn != vn || l->owner != owner || l->kind != kind || !lk_meet(s, e, l->start, l->end)) { pp = &l->next; continue; }
        // a piece after E stays
        if (e >= 0 && (l->end < 0 || l->end > e) && (n = (struct vlock *)vfs_malloc(sizeof(struct vlock)))) {
            n->vn = vn; n->owner = owner; n->kind = kind; n->wr = l->wr; n->start = e; n->end = l->end;
            n->next = l->next; l->next = n;
        }
        // a piece before S stays
        if (l->start < s) { l->end = s; pp = &l->next; continue; }
        *pp = l->next;
        free((char *)l);
    }
}
static int lk_add(struct vnode *vn, int owner, int kind, int wr, c4off s, c4off e) {
    struct vlock *l;
    if (!(l = (struct vlock *)vfs_malloc(sizeof(struct vlock)))) return 0 - 12;
    l->vn = vn; l->owner = owner; l->kind = kind; l->wr = wr; l->start = s; l->end = e;
    l->next = vlocks; vlocks = l;
    return 0;
}
// in the way of T: wait (a nap, and the syscall again), or EDEADLK where
// the lock's owner, a process, is waiting for T itself
static int lk_wait(struct task *t, struct vlock *in) {
    struct task *o;
    if (in->kind == 0 && (o = task_get(in->owner)) && o->lkwait == FDT(t)->id) return 0 - 35;
    t->lkwait = in->kind == 0 ? in->owner : 0 - 1;
    return sys_nap(20);
}

// fcntl's F_GETLK (5), F_SETLK (6), F_SETLKW (7) on F for task T: W {type,
// 0, start, length, pid}. 0, or -errno
int vfs_lock(struct task *t, struct file *f, int cmd, int *w) {
    struct vlock *in;
    c4off s, e;
    int owner, r;
    if (w[0] < 0 || w[0] > 2 || w[2] < 0 || w[3] < 0) return 0 - 22;
    s = w[2];
    e = w[3] ? s + w[3] : 0 - 1;
    owner = FDT(t)->id;
    sched_lock();
    if (cmd == 5) {
        in = w[0] == 2 ? 0 : lk_conflict(f->vn, owner, 0, w[0] == 1, s, e);
        if (in) { w[0] = in->wr ? 1 : 0; w[2] = (int)in->start; w[3] = in->end < 0 ? 0 : (int)(in->end - in->start); w[4] = in->owner; }
        else w[0] = 2;
        sched_unlock();
        return 0;
    }
    if (w[0] == 2) { lk_clear(f->vn, owner, 0, s, e); t->lkwait = 0; sched_unlock(); return 0; }
    // read locks want a description open to read, write locks one to write (EBADF)
    if ((w[0] == 1 && (f->flags & 3) == C4IX_O_RDONLY) || (w[0] == 0 && (f->flags & 3) == C4IX_O_WRONLY)) { sched_unlock(); return 0 - 9; }
    if ((in = lk_conflict(f->vn, owner, 0, w[0] == 1, s, e))) {
        sched_unlock();
        if (cmd == 6) return 0 - 11;           // EAGAIN
        return lk_wait(t, in);
    }
    lk_clear(f->vn, owner, 0, s, e);
    r = lk_add(f->vn, owner, 0, w[0] == 1, s, e);
    t->lkwait = 0;
    sched_unlock();
    return r;
}
// flock's OP on F for task T: LOCK_SH 1, LOCK_EX 2, LOCK_UN 8, LOCK_NB 4. 0, or -errno
int vfs_flock(struct task *t, struct file *f, int op) {
    struct vlock *in;
    int how, r;
    how = op & ~4;
    if (how != 1 && how != 2 && how != 8) return 0 - 22;
    sched_lock();
    lk_clear(f->vn, (int)f, 1, 0, 0 - 1);
    if (how == 8) { sched_unlock(); return 0; }
    if ((in = lk_conflict(f->vn, (int)f, 1, how == 2, 0, 0 - 1))) {
        sched_unlock();
        if (op & 4) return 0 - 11;
        return lk_wait(t, in);
    }
    r = lk_add(f->vn, (int)f, 1, how == 2, 0, 0 - 1);
    t->lkwait = 0;
    sched_unlock();
    return r;
}
// T's record locks on VN let go: a close of any of its descriptors of VN
void vfs_unlock_task(struct task *t, struct vnode *vn) {
    if (!vlocks) return;
    sched_lock();
    lk_clear(vn, FDT(t)->id, 0, 0, 0 - 1);
    sched_unlock();
}
// a description's flock lock let go, its last descriptor closed
static void lk_file_gone(struct file *f) {
    if (vlocks) lk_clear(f->vn, (int)f, 1, 0, 0 - 1);
}

// ---- /proc/N (F8, docs/c4ix-files.md) ----
//
// A directory for each process (not each thread: a thread is its leader's),
// /proc/N, made when /proc is looked in (proc_fill) and let go once its
// process has ended and nothing is in it; /proc/self, a link to the
// caller's. Each holds stat, status and cmdline, made as they are read in
// Linux's forms (proc_pid_text), as Busybox's ps and top read them; exe and
// cwd, links to its program and its working directory; and fd/, a link for
// each fd it has open, made as fd/ is looked in. A link's target is made
// each time it is followed (proc_link_fill).

//
// Whose they are (plan-users.md U3): N's user's, 0555 and 0444, and what its
// links name -- its program, its directory, what its fds are open on -- is
// that user's to see alone (fd/ is 0500), as on Linux. A process that is
// more than its user -- a setuid program's, or one with two user ids -- is
// root's, and a setuid one's whole directory closed (0500, 0400): nobody
// looks into su. Set as they are looked at, as ids change (proc_own).
static struct task *proc_task(int id);
static void proc_own(struct vnode *vn) {
    struct task *t;
    int px, shut;
    px = vn->procx;
    if (px < PX_PIDDIR || (px > PX_FD && px != PX_MAPS) || !(t = proc_task(vn->host))) return;
    shut = (t->tflags & TF_NODUMP) != 0;
    vn->uid = shut || t->ruid != t->euid ? 0 : t->ruid;
    vn->gid = shut || t->ruid != t->euid ? 0 : t->rgid;
    if (px == PX_FDDIR) vn->mode = 320 | 4096;                               // 0500
    else if (px == PX_PIDDIR) vn->mode = (shut ? 320 : 365) | 4096;          // 0500, 0555
    else if (px <= PX_CMDLINE || px == PX_MAPS) vn->mode = (shut ? 256 : 292) | 4096;   // 0400, 0444
}
// may C (0: the kernel) know what VN, one of /proc's links, names
static int proc_linkok(struct task *c, struct vnode *vn) {
    if (!cred_uid(c) || vn->procx == PX_SELF) return 1;
    proc_own(vn);
    return cred_uid(c) == vn->uid;
}
// ... of T's, which the running task asks of by /proc/N/exe (sys.c sys_exe)
int vfs_procok(struct task *t) {
    struct task *c;
    c = vfs_cred();
    t = CRED(t);
    return !cred_uid(c) || (!(t->tflags & TF_NODUMP) && t->ruid == t->euid && t->ruid == cred_uid(c));
}

static struct vnode *proc_mk(struct vnode *dir, char *name, int type, int px, int pid) {
    struct vnode *vn;
    if (!(vn = vn_alloc(type))) return 0;
    if (vn_setname(vn, name, -1) < 0) { vn_free(vn); return 0; }
    vn->procx = px;
    vn->host = pid;
    vn->parent = dir;
    vn->next = dir->child;
    dir->child = vn;
    return vn;
}
// the process ID's task (a leader), or 0: ended, or a thread
static struct task *proc_task(int id) {
    struct task *t;
    if (!(t = task_get(id)) || t->state == TS_ZOMBIE || (t->tflags & TF_THREAD)) return 0;
    return t;
}
// is VN, one of /proc's, still something: its process there, its fd open
static int proc_live(struct vnode *vn) {
    struct task *t;
    if (vn->procx == PX_SELF) return 1;
    if (!(t = proc_task(vn->host))) return 0;
    if (vn->procx == PX_FD) return fd_get(t, vn->rpos) != 0;
    return 1;
}
static void proc_dec(char *s, int v) {
    char t[16];
    int n, i;
    n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0) { t[n++] = '0' + v % 10; v = v / 10; }
    i = 0;
    while (n > 0) s[i++] = t[--n];
    s[i] = 0;
}
// a subtree let go: what it holds first
static void proc_free(struct vnode *vn) {
    struct vnode *c, *nx;
    c = vn->child;
    while (c) { nx = c->next; proc_free(c); c = nx; }
    if (vn->data) free(vn->data);
    vn_free(vn);
}
// is anything in VN's subtree open, or a task's working directory
static int proc_busy(struct vnode *vn) {
    struct vnode *c;
    struct task *t;
    if (vn->refs > 0) return 1;
    t = task_head;
    while (t) { if (t->cwd == vn) return 1; t = t->next; }
    c = vn->child;
    while (c) { if (proc_busy(c)) return 1; c = c->next; }
    return 0;
}
// a /proc directory's numbered entries (the processes', or the fds')
// first, ascending, as Linux lists them, then the rest as they were:
// proc_mk puts each new one first
static int proc_key(struct vnode *vn) { return vn->procx == PX_FD ? vn->rpos : vn->host; }
static void proc_order(struct vnode *dir) {
    struct vnode *nums, *rest, **rt, *vn, *nx, **pp;
    nums = 0; rest = 0; rt = &rest;
    vn = dir->child;
    while (vn) {
        nx = vn->next;
        if (vn->procx == PX_PIDDIR || vn->procx == PX_FD) {
            pp = &nums;
            while (*pp && proc_key(*pp) < proc_key(vn)) pp = &(*pp)->next;
            vn->next = *pp; *pp = vn;
        } else { vn->next = 0; *rt = vn; rt = &vn->next; }
        vn = nx;
    }
    pp = &nums;
    while (*pp) pp = &(*pp)->next;
    *pp = rest;
    dir->child = nums;
}
// /proc looked in: the ended processes' directories let go, the new ones'
// made; /proc/N/fd: an entry for each fd open that has none
static void proc_fill(struct vnode *dir) {
    struct vnode *vn, **pp, *d;
    struct task *t, *o;
    char nm[16];
    int fd;
    sched_lock();
    if (dir->procx == PX_FDDIR) {
        if ((o = proc_task(dir->host))) {
            fd = 0;
            while (fd < FD_MAX) {
                if (fd_get(o, fd)) {
                    proc_dec(nm, fd);
                    vn = dir->child;
                    while (vn && !(vn->procx == PX_FD && vn->rpos == fd)) vn = vn->next;
                    if (!vn && (vn = proc_mk(dir, nm, VN_SYMLINK, PX_FD, dir->host))) vn->rpos = fd;
                }
                ++fd;
            }
            proc_order(dir);
        }
        sched_unlock();
        return;
    }
    // the ended ones' let go, where nothing is in them
    pp = &dir->child;
    while ((vn = *pp)) {
        if (vn->procx == PX_PIDDIR && !proc_task(vn->host) && !proc_busy(vn)) { *pp = vn->next; proc_free(vn); continue; }
        pp = &vn->next;
    }
    if (!vfs_child_plain(dir, "self", 4)) proc_mk(dir, "self", VN_SYMLINK, PX_SELF, 0);
    // a directory for each process that has none
    t = task_head;
    while (t) {
        if (t->state != TS_ZOMBIE && !(t->tflags & TF_THREAD)) {
            vn = dir->child;
            while (vn && !(vn->procx == PX_PIDDIR && vn->host == t->id)) vn = vn->next;
            if (!vn) {
                proc_dec(nm, t->id);
                if ((d = proc_mk(dir, nm, VN_DIR, PX_PIDDIR, t->id))) {
                    proc_mk(d, "stat", VN_PROC, PX_STAT, t->id);
                    proc_mk(d, "status", VN_PROC, PX_STATUS, t->id);
                    proc_mk(d, "cmdline", VN_PROC, PX_CMDLINE, t->id);
                    proc_mk(d, "maps", VN_PROC, PX_MAPS, t->id);
                    proc_mk(d, "exe", VN_SYMLINK, PX_EXE, t->id);
                    proc_mk(d, "cwd", VN_SYMLINK, PX_CWD, t->id);
                    proc_mk(d, "fd", VN_DIR, PX_FDDIR, t->id);
                }
            }
        }
        t = t->next;
    }
    proc_order(dir);
    sched_unlock();
}
// a /proc link's target, now: into its data (size 0: it names nothing now)
static void proc_link_fill(struct vnode *vn) {
    struct task *t;
    struct file *f;
    char buf[PATH_MAX], tmp[24];
    char *e;
    int n;
    n = 0;
    buf[0] = 0;
    if (vn->procx == PX_SELF) {
        if ((t = sched_current())) { proc_dec(buf, FDT(t)->id); n = 0; while (buf[n]) ++n; }
    } else if ((t = proc_task(vn->host))) {
        if (vn->procx == PX_EXE) {
            proc_dec(tmp, vn->host);
            vfs_namecpy(buf, "/proc/");
            n = 6; e = tmp; while (*e) buf[n++] = *e++;
            e = "/exe"; while (*e) buf[n++] = *e++;
            buf[n] = 0;
            e = sys_exe(buf);
            n = 0;
            if (e) while (e[n] && n < PATH_MAX - 1) { buf[n] = e[n]; ++n; }
        } else if (vn->procx == PX_CWD) {
            n = vfs_vnpath(t->cwd ? t->cwd : rootdir, buf, PATH_MAX);
        } else if (vn->procx == PX_FD && (f = fd_get(t, vn->rpos))) {
            // a named file's path; else what Linux says of a pipe, socket, terminal
            if ((n = vfs_vnpath(f->vn->parent || f->vn == rootdir ? f->vn : 0, buf, PATH_MAX)) < 0) {
                e = f->vn->spair || f->vn->type == VN_SOCK ? "socket:[" : f->vn->type == VN_PIPE ? "pipe:[" : "anon_inode:[";
                if (f->vn->type == VN_CONSOLE) e = "/dev/console";
                n = 0; while (*e) buf[n++] = *e++;
                if (f->vn->type != VN_CONSOLE) { proc_dec(tmp, f->vn->ino); e = tmp; while (*e) buf[n++] = *e++; buf[n++] = ']'; }
                buf[n] = 0;
            }
        }
    }
    if (n < 0) n = 0;
    if (vn->cap < n + 1) {
        if (vn->data) free(vn->data);
        vn->cap = 0;
        if (!(vn->data = vfs_malloc(PATH_MAX))) { vn->size = 0; return; }
        vn->cap = PATH_MAX;
    }
    memcpy(vn->data, buf, n);
    vn->size = n;
}
// one character of Linux's state letters for T: R running or ready, S
// asleep (a pipe, the clock, a child), D a vfork parent, Z ended
static int proc_state(struct task *t) {
    if (t->state == TS_RUNNING || t->state == TS_READY) return 'R';
    if (t->state == TS_ZOMBIE) return 'Z';
    if (t->state == TS_VFORK) return 'D';
    return 'S';
}
// /proc/N/maps: its maps (mmap.c), in Linux's form
static void proc_maps_text(struct vnode *vn) {
    struct task *t;
    int n, k;
    vn->size = 0;
    if (!(t = proc_task(vn->host))) return;
    k = 1024;
    while (vn_grow(vn, k)) {
        if ((n = mm_maps_text(t, vn->data, k)) <= k) { vn->size = n; return; }
        k = n;
    }
}
// the text of /proc/N/stat, status or cmdline, in Linux's forms
static void proc_pid_text(struct vnode *vn) {
    struct task *t, *u;
    char *d, *s;
    long long cyc;
    int n, ticks_u, ticks_k, threads, mem, cpms, k;
    vn->size = 0;
    if (!(t = proc_task(vn->host)) || !vn_grow(vn, 1024)) return;
    d = vn->data;
    cpms = klog_cpms > 0 ? klog_cpms : 0;
    // clock ticks (100 a second) from cycles, where the machine knows its pace
    cyc = t->ucycles + t->uacc;
    ticks_u = cpms ? (int)(cyc / ((long long)cpms * 10)) : 0;
    cyc = t->kcycles + t->kacc;
    ticks_k = cpms ? (int)(cyc / ((long long)cpms * 10)) : 0;
    threads = 1;
    u = task_head;
    while (u) { if ((u->tflags & TF_THREAD) && u->vfparent == t) ++threads; u = u->next; }
    mem = task_mem(t);
    n = 0;
    if (vn->procx == PX_CMDLINE) {
        // its argv, a 0 after each (the kernel keeps it joined by spaces)
        s = t->cmdline ? (char *)t->cmdline : t->name;
        while (s[n] && n < 1022) { d[n] = s[n] == ' ' ? 0 : s[n]; ++n; }
        d[n++] = 0;
        vn->size = n;
        return;
    }
    if (vn->procx == PX_STATUS) {
        n = proc_putt(d, n, "Name:~"); n = vfs_puts(d, n, t->name);
        n = proc_putt(d, n, "\nState:~"); d[n++] = proc_state(t);
        n = proc_putt(d, n, "\nTgid:~"); n = n + vfs_dec(d + n, t->id);
        n = proc_putt(d, n, "\nPid:~"); n = n + vfs_dec(d + n, t->id);
        n = proc_putt(d, n, "\nPPid:~"); n = n + vfs_dec(d + n, t->parent > 0 ? t->parent : 0);
        // real, effective, saved, and the one files are checked with
        n = proc_putt(d, n, "\nUid:~"); n = n + vfs_dec(d + n, t->ruid);
        n = proc_putt(d, n, "~"); n = n + vfs_dec(d + n, t->euid);
        n = proc_putt(d, n, "~"); n = n + vfs_dec(d + n, t->suid);
        n = proc_putt(d, n, "~"); n = n + vfs_dec(d + n, t->euid);
        n = proc_putt(d, n, "\nGid:~"); n = n + vfs_dec(d + n, t->rgid);
        n = proc_putt(d, n, "~"); n = n + vfs_dec(d + n, t->egid);
        n = proc_putt(d, n, "~"); n = n + vfs_dec(d + n, t->sgid);
        n = proc_putt(d, n, "~"); n = n + vfs_dec(d + n, t->egid);
        n = proc_putt(d, n, "\nVmSize:~");
        n = n + vfs_dec(d + n, mem / 1024);
        n = proc_putt(d, n, " kB\nVmRSS:~"); n = n + vfs_dec(d + n, mem / 1024);
        n = proc_putt(d, n, " kB\nThreads:~"); n = n + vfs_dec(d + n, threads);
        d[n++] = 10;
        vn->size = n;
        return;
    }
    // stat: pid (comm) state ppid pgrp session tty tpgid flags minflt cminflt
    // majflt cmajflt utime stime cutime cstime priority nice threads
    // itrealvalue starttime vsize rss, then the rest 0
    n = n + vfs_dec(d + n, t->id);
    n = vfs_puts(d, n, " (");
    n = vfs_puts(d, n, t->name);
    n = vfs_puts(d, n, ") ");
    d[n++] = proc_state(t);
    d[n++] = ' '; n = n + vfs_dec(d + n, t->parent > 0 ? t->parent : 0);
    d[n++] = ' '; n = n + vfs_dec(d + n, t->pgid);
    d[n++] = ' '; n = n + vfs_dec(d + n, t->sid);
    n = vfs_puts(d, n, " 0 0 0 0 0 0 0 ");
    n = n + vfs_dec(d + n, ticks_u);
    d[n++] = ' '; n = n + vfs_dec(d + n, ticks_k);
    n = vfs_puts(d, n, " 0 0 20 ");
    if (t->nice < 0) { d[n++] = '-'; n = n + vfs_dec(d + n, 0 - t->nice); } else n = n + vfs_dec(d + n, t->nice);
    d[n++] = ' '; n = n + vfs_dec(d + n, threads);
    n = vfs_puts(d, n, " 0 ");
    n = n + vfs_dec(d + n, (t->born - vfs_boot_ms) / 10 > 0 ? (t->born - vfs_boot_ms) / 10 : 0);
    d[n++] = ' '; n = n + vfs_dec(d + n, mem);
    d[n++] = ' '; n = n + vfs_dec(d + n, (mem + 4095) / 4096);
    k = 0;
    while (k < 20) { n = vfs_puts(d, n, " 0"); ++k; }
    d[n++] = 10;
    vn->size = n;
}

// ---- FIFOs (F6, docs/c4ix-files.md) ----
//
// A VN_FIFO is a name. Its opens share one pipe (vfs_pipe's) while any of
// them is open: made by the first, let go with the last description
// (vn_release), and the next open makes another, as a FIFO's bytes do not
// outlast its opens. A reader's open returns at once, and its reads wait
// until a writer has opened (fifow; vfs_readable), then see the end when
// the writers have all gone. A writer's open waits for a reader, a nap at a
// time (sys_nap: the syscall again), or with O_NONBLOCK says ENXIO.

// PATH made a FIFO with MODE's permission bits (the umask off already): on
// a disk, the disk's first. 0, or -errno
int vfs_mkfifo(char *path, int mode) {
    struct vnode *vn, *d;
    int ino, e;
    sched_lock();
    if (vfs_walk3(path, 0, 0, 0, 0)) { sched_unlock(); return 0 - VE_EXIST; }
    vfs_e2_nomake = 1;
    vn = vfs_walk3(path, 1, 0, 0, &e);
    vfs_e2_nomake = 0;
    if (!vn) { sched_unlock(); return 0 - e; }
    d = vn->parent;
    e = 0;
    if (d == vfs_procdir || d == vfs_devdir) e = VE_PERM;
    else if (d->e2) {
        if ((ino = ext2_mkfifo(d->e2, d->e2ino, vn->name, mode))) { vn->e2 = d->e2; vn->e2ino = ino; }
        else e = ext2_ro(d->e2) ? VE_ROFS : VE_NOSPC;
        ext2_commit(d->e2);
    }
    if (e) {
        vn_detach(vn);
        vn_free(vn);
        sched_unlock();
        return 0 - e;
    }
    vn->type = VN_FIFO;
    vn->mode = (mode & 4095) | 4096;
    sched_unlock();
    return 0;
}

// FV opened by T with FLAGS: an fd on its pipe; -6 (ENXIO) for a writer
// with O_NONBLOCK and no reader; or a writer's nap (sys_nap) until one opens
int vfs_fifo_open(struct task *t, struct vnode *fv, int flags) {
    struct vnode *p;
    int fd;
    sched_lock();
    if (!(p = fv->target)) {
        if (!(p = vfs_pipe())) { sched_unlock(); return 0 - 1; }
        p->target = fv;
        fv->target = p;
    }
    if ((flags & 3) != C4IX_O_RDONLY) {
        if (p->refs - p->writers <= 0) {
            // no reader: a pipe no open holds yet goes, and the writer waits
            if (!p->refs) { fv->target = 0; vn_free(p); }
            sched_unlock();
            if (flags & C4IX_O_NONBLOCK) return 0 - 6;
            return sys_nap(20);
        }
        p->fifow = 1;
        sched_pipewake(p);
    }
    fd = fd_open_vnode(t, p, flags & (3 | C4IX_O_NONBLOCK | C4IX_O_APPEND));
    sched_unlock();
    return fd;
}

// ---- symbolic links (docs/c4ix-files.md) ----
//
// A VN_SYMLINK holds its target, a path, as a RAM file holds its bytes
// (data, size). The walk follows it (vfs_walk3). On a disk it is the
// disk's too, a fast or slow ext2 symlink (ext2_symlink), and a disk's
// links are read in whole when their directory is listed (e2_backed).

// PATH's entry itself, a link not followed: lstat's record
int vfs_lstat(char *path, int *out, int n) {
    struct vnode *vn;
    sched_lock();
    if (!(vn = vn_res(vfs_walk3(path, 0, 0, 0, 0)))) { sched_unlock(); return -1; }
    vn_stat(vn, out, n);
    sched_unlock();
    return 0;
}

// PATH, which must not be there, made a symbolic link to TARGET: on a disk,
// the disk's first. 0, or -errno
int vfs_symlink(char *target, char *path) {
    struct vnode *vn, *d;
    int tl, ino, e;
    tl = 0;
    while (target[tl]) ++tl;
    if (!tl) return 0 - VE_NOENT;
    if (tl >= PATH_MAX) return 0 - VE_NAMETOOLONG;
    sched_lock();
    if (vfs_walk3(path, 0, 0, 0, 0)) { sched_unlock(); return 0 - VE_EXIST; }
    vfs_e2_nomake = 1;
    vn = vfs_walk3(path, 1, 0, 0, &e);
    vfs_e2_nomake = 0;
    if (!vn) { sched_unlock(); return 0 - e; }
    d = vn->parent;
    e = 0;
    if (d == vfs_procdir || d == vfs_devdir) e = VE_PERM;
    else if (!(vn->data = vfs_malloc(tl))) e = VE_NOSPC;
    else {
        memcpy(vn->data, target, tl);
        vn->size = tl;
        vn->cap = tl;
        if (d->e2) {
            if ((ino = ext2_symlink(d->e2, d->e2ino, vn->name, target, tl))) { vn->e2 = d->e2; vn->e2ino = ino; }
            else e = ext2_ro(d->e2) ? VE_ROFS : VE_NOSPC;
            ext2_commit(d->e2);
        }
    }
    if (e) {
        vn_detach(vn);
        if (vn->data) free(vn->data);
        vn_free(vn);
        sched_unlock();
        return 0 - e;
    }
    vn->type = VN_SYMLINK;
    sched_unlock();
    return 0;
}

// the target of the link PATH names, LEN bytes at most, no 0 after: how
// many, or -errno (EINVAL: not a link)
int vfs_readlink(char *path, char *buf, int len) {
    struct vnode *vn;
    int n, e;
    sched_lock();
    if (!(vn = vfs_walk3(path, 0, 0, 0, &e))) { sched_unlock(); return 0 - e; }
    if (vn->type != VN_SYMLINK) { sched_unlock(); return 0 - VE_INVAL; }
    if (vn->procx) {
        if (!proc_linkok(vfs_cred(), vn)) { sched_unlock(); return 0 - VE_ACCES; }
        proc_link_fill(vn);
    }
    if (vn->size <= 0) { sched_unlock(); return 0 - (vn->e2 && vn->e2size >= PATH_MAX ? VE_NAMETOOLONG : VE_NOENT); }
    n = vn->size < len ? vn->size : len;
    memcpy(buf, vn->data, n);
    sched_unlock();
    return n;
}

// The path from the task's "/" of what PATH names, every link followed and
// every "." and ".." gone (realpath), into BUF, LEN bytes with the 0: its
// length, or -errno (ERANGE: BUF is too small). Its names are counted up to
// the root first, then written from the end back.
int vfs_realpath(char *path, char *buf, int len) {
    struct vnode *vn;
    int e;
    sched_lock();
    if (!(vn = vfs_walk3(path, 0, 0, 1, &e))) { sched_unlock(); return 0 - e; }
    e = vfs_vnpath(vn, buf, len);
    sched_unlock();
    return e;
}
// ... of VN, an entry in the tree: its names up to the task's "/" (F4:
// SYS_FDPATH, what an fd is open on). -ENOENT for one with no name (a pipe,
// a socket, a file removed), -ERANGE where BUF is too small
int vfs_vnpath(struct vnode *vn, char *buf, int len) {
    struct vnode *p, *top;
    int k, j, n, depth;
    sched_lock();
    if (!vn) { sched_unlock(); return 0 - VE_NOENT; }
    top = vfs_troot();
    k = 0; depth = 0;
    p = vn;
    while (p != rootdir && p != top) {
        if (!p->parent || p->parent == p || ++depth > PATH_MAX) { sched_unlock(); return 0 - VE_NOENT; }
        n = 0;
        while (p->name[n]) ++n;
        k = k + 1 + n;
        p = p->parent;
    }
    if (!k) {
        if (len < 2) { sched_unlock(); return 0 - VE_RANGE; }
        buf[0] = '/'; buf[1] = 0;
        sched_unlock();
        return 1;
    }
    if (k + 1 > len) { sched_unlock(); return 0 - VE_RANGE; }
    buf[k] = 0;
    j = k;
    p = vn;
    while (p != rootdir && p != top) {
        n = 0;
        while (p->name[n]) ++n;
        j = j - n;
        memcpy(buf + j, p->name, n);
        --j;
        buf[j] = '/';
        p = p->parent;
    }
    sched_unlock();
    return k;
}

// ---- links and truncation ----

// A second name, NEWPATH, for the RAM file PATH: a VN_LINK entry in
// NEWPATH's directory. Only files: a directory with two parents would
// make ".." mean two things. NEWPATH must not exist. 0, or -errno: ENOENT
// (or the walk's), EEXIST, EPERM not a RAM file or not the caller's to
// link, EACCES, EXDEV another disk, -1 the disk refused
//
// Not the caller's: a file of someone else's may be linked only where the
// caller may read and write it, and never a setuid one or a setgid one its
// group may run (Linux's protected_hardlinks): nobody links /etc/shadow, or
// su, into /tmp to keep it after root changes or removes it.
int vfs_link(char *path, char *newpath) {
    struct vnode *vn, *l;
    struct task *c;
    int e, m;
    sched_lock();
    if (!(vn = vn_res(vfs_walk3(path, 0, 0, 1, &e)))) { sched_unlock(); return 0 - e; }
    if (vn->type != VN_RAMFILE) { sched_unlock(); return 0 - VE_PERM; }
    if (vfs_walk2(newpath, 0, 0)) { sched_unlock(); return 0 - VE_EXIST; }
    c = vfs_cred();
    m = cred_uid(c) ? vn_perm(vn) : 0;
    if (cred_uid(c) && cred_uid(c) != vn->uid &&
        ((m & 2048) || (m & 1032) == 1032 || !cred_may(c, vn, ACC_R | ACC_W))) { sched_unlock(); return 0 - VE_PERM; }
    vfs_e2_nomake = 1;
    l = vfs_walk3(newpath, 1, 0, 0, &e);
    vfs_e2_nomake = 0;
    if (!l) { sched_unlock(); return 0 - e; }   // its directory is not there, or not the caller's to write
    if (l->parent->e2 || vn->e2) {
        // on a disk, a link is the disk's: the same filesystem's only
        if (l->parent->e2 != vn->e2 || ext2_link(vn->e2, l->parent->e2ino, l->name, vn->e2ino) < 0) {
            e = l->parent->e2 != vn->e2 ? VE_XDEV : 1;
            vn_detach(l);
            vn_free(l);
            sched_unlock();
            return 0 - e;
        }
        l->e2 = vn->e2;
        ext2_commit(vn->e2);
    }
    l->type = VN_LINK;
    l->target = vn;
    l->lnext = vn->links;
    vn->links = l;
    ++vn->nlinks;
    sched_unlock();
    return 0;
}

// LEN bytes: what was past it goes, and a file grown gets zeros
int vfs_truncate(struct vnode *vn, int len) {
    if (!vn || vn->type != VN_RAMFILE || len < 0) return -1;
    sched_lock();
    if ((vn->mode & 3072) && cred_uid(vfs_cred())) vn_killsuid(vn);
    if (vn->e2) wb_flush_vn(vn);
    // emptied: the host's bytes are not wanted
    if (vn->lazy && !len) { vn_unlazy(vn); vn->size = 0; }
    if (vn->lazy && !vfs_fill(vn)) { sched_unlock(); return -1; }
    if (len > vn->size) {
        if (!vn_grow(vn, len)) { sched_unlock(); return -1; }
        memset(vn->data + vn->size, 0, len - vn->size);
    }
    vn->size = len;
    vfs_touch(vn);
    sched_unlock();
    // its shared maps: what they had past LEN reads as zeros (mmap.c)
    if (vn->mmaps) mm_truncated(vn, len);
    return 0;
}

// Take VN out of its directory's list
static void vn_detach(struct vnode *vn) {
    struct vnode *p, *q;
    hint_dir = list_dir = 0;
    p = vn->parent;
    if (p->child == vn) p->child = vn->next;
    else {
        q = p->child;
        while (q && q->next != vn) q = q->next;
        if (q) q->next = vn->next;
    }
    vn->next = 0;
}

// ---- C4KE's kernel RAM filesystem, over this one ----
//
// C4KE's compilers (c4cc, c4rlink, c4sp's c4lc) write what they build
// with OP_VFS_PUT and read with OP_VFS_GET, because the VM has no write
// opcode. C4KE's table is flat; here a name is a path, so a bare name
// lands in the task's working directory, which is where C4KE's flat
// names meant it. GET hands back the kernel's own bytes, NUL-terminated
// after the end, as C4KE's does: one address space, so the task reads
// them in place.

int vfs_put(char *path, char *buf, int len) {
    struct vnode *vn;
    if (len < 0) return -1;
    sched_lock();
    vn = vfs_walk(path, 1, 0);
    // (one that was there: the task's to write, as open's -- U2)
    if (!vn || vn->type != VN_RAMFILE || !vfs_may(vn, ACC_W)) { sched_unlock(); return -1; }
    if ((vn->mode & 3072) && cred_uid(vfs_cred())) vn_killsuid(vn);
    if (vn->e2) wb_flush_vn(vn);
    vn_unlazy(vn);
    vn->size = 0;
    if (!vn_grow(vn, len + 1)) { sched_unlock(); return -1; }
    memcpy(vn->data, buf, len);
    vn->data[len] = 0;
    vn->size = len;
    vfs_touch(vn);
    if (vn->e2) e2_flush(vn);     // no descriptor to close: the disk's now
    sched_unlock();
    return 0;
}

char *vfs_getdata(char *path, int *plen, struct vnode **hold) {
    struct vnode *vn;
    sched_lock();
    vn = vfs_walk(path, 0, 0);
    if (vn && vn->type == VN_PROC) vfs_proc(vn);
    else if (!vn || vn->type != VN_RAMFILE) { sched_unlock(); return 0; }
    if (vn->lazy && !vfs_fill(vn)) { sched_unlock(); return 0; }
    if (!vn_grow(vn, vn->size + 1)) { sched_unlock(); return 0; }
    vn->data[vn->size] = 0;
    if (plen) *plen = vn->size;
    // the caller reads them in place: not dropped while it does, or ever
    if (hold) { ++vn->held; *hold = vn; cache_use(vn); }
    else if (vn->backed) vn_unback(vn);
    sched_unlock();
    return vn->data;
}

void vfs_unhold(struct vnode *vn) {
    if (!vn) return;
    sched_lock();
    --vn->held;
    // an orphan, or a disk's file kept nameless only for this (vn_unlink_mem): it goes
    if (!vn->held && !vn->refs && vn->orphan) vn_orphan_gone(vn);
    else if (!vn->held && !vn->refs && !vn->parent && vn->e2ix && !vn->e2dirty) vn_free_file(vn);
    sched_unlock();
}

// The files (not folders) of the working directory, for COUNT and NAME.
static int vn_isfile(struct vnode *vn) {
    return vn->type == VN_RAMFILE || vn->type == VN_PROC;
}

static struct vnode *vfs_nth_file(int i) {
    struct vnode *vn;
    vfs_dirfill(vfs_cwd());
    vn = vfs_cwd()->child;
    while (vn) {
        if (vn_isfile(vn_res(vn))) { if (!i) return vn; --i; }
        vn = vn->next;
    }
    return 0;
}

int vfs_nfiles() {
    struct vnode *vn;
    int n;
    n = 0;
    vfs_dirfill(vfs_cwd());
    vn = vfs_cwd()->child;
    while (vn) { if (vn_isfile(vn_res(vn))) ++n; vn = vn->next; }
    return n;
}

char *vfs_fname(int i) {
    struct vnode *vn;
    if (i < 0 || !(vn = vfs_nth_file(i))) return 0;
    return vn->name;
}

// Take an entry out of its directory. A directory must be empty and not
// open. A file's last name may go while it is open: the file stays, an
// orphan with no name, till its last close (POSIX's unlink; a rename over
// it the same). A removed file's storage is freed; a removed
// directory's vnode is not, because some task may still have it as its
// working directory -- it lives on, detached, and costs one small struct.
//
// A name of a file that has others (SYS_LINK) goes, and the file stays.
// A link entry is simply dropped. The file's own entry, its first name,
// is the vnode itself, so the file moves into its first link's place and
// takes that link's name; open descriptors, which point at the vnode,
// never notice.

// May VN's entry go (an unlink, or a rename over it): 0, or an errno. A
// directory must be empty and not open; a file's may go open (vn_orphaning). A
// disk's mount point is unmounted, not removed, and a RAM entry in a
// disk's directory (/tmp and /proc on a disk's /) is not the disk's to
// remove.
static int vn_unlinkable(struct vnode *vn) {
    if (vn == rootdir || !vn->parent) return VE_BUSY;
    if (vn->type == VN_DIR) { vfs_dirfill(vn); if (vn->child) return VE_NOTEMPTY; }
    if (vn->type != VN_DIR && vn->type != VN_RAMFILE && vn->type != VN_LINK && vn->type != VN_SYMLINK && vn->type != VN_FIFO) return VE_PERM;
    if (vn->e2 != vn->parent->e2 || (vn->e2 && vn->e2ino == 2)) return VE_BUSY;
    if (vn->type == VN_DIR && vn->refs > 0) return VE_BUSY;
    return 0;
}

// is VN, a file, in use: open, or its bytes held in place (vfs_getdata)
static int vn_inuse(struct vnode *vn) { return vn->refs > 0 || vn->held; }
// would its entry's going leave VN an orphan: a file's last name, in use.
// (A disk's file with another name the disk has, in a directory nobody
// has listed yet, is kept nameless for that name instead: e2_keep_nameless)
static int vn_orphaning(struct vnode *vn) {
    return vn->type == VN_RAMFILE && !vn->nlinks && vn_inuse(vn) && !(vn->e2 && e2_names(vn) > 1);
}
// VN nameless, in use: kept till its last close, in the disk's index
// where it has one, so that an unmount waits for it (e2_ixbusy)
static void vn_orphan(struct vnode *vn) {
    vn->parent = 0;
    vn->next = 0;
    vn->orphan = 1;
    if (vn->e2) e2_ixadd(vn);
}
// an orphan's last close: its disk's inode freed -- what waits to be
// written to it first, as its blocks may be the next file's -- then it
static void vn_orphan_gone(struct vnode *vn) {
    if (vn->e2) {
        wb_flush_vn(vn);
        ext2_orphan_drop(vn->e2, vn->e2ino);
        ext2_commit(vn->e2);
    }
    vn_free_file(vn);
}

// VN's entry out of the tree, the disk's done already (vn_unlinkable said yes)
static void vn_unlink_mem(struct vnode *vn) {
    struct vnode *l;
    struct task *t;
    if (vn->type == VN_LINK) {
        vn_detach(vn);
        l = vn->target;
        if (l->links == vn) l->links = vn->lnext;
        else {
            l = l->links;
            while (l->lnext != vn) l = l->lnext;
            l->lnext = vn->lnext;
        }
        --vn->target->nlinks;
        vn_free(vn);
        return;
    }
    if (vn->nlinks) {
        l = vn->links;
        vn->links = l->lnext;
        --vn->nlinks;
        vn_detach(vn);
        vn_detach(l);
        vn_takename(vn, l);
        vn->parent = l->parent;
        vn->next = vn->parent->child;
        vn->parent->child = vn;
        vn_free(l);
        return;
    }
    vn_detach(vn);
    if (vn->type == VN_SYMLINK) {
        if (vn->data) free(vn->data);
        vn_free(vn);
    } else if (vn->type == VN_FIFO) {
        // its pipe, if open, lives on until its last description closes
        if (vn->target) vn->target->target = 0;
        vn_free(vn);
    } else if (vn->type == VN_RAMFILE) {
        // a disk's file with a name the disk has and no directory has
        // listed: kept, nameless, while open, for that name (e2_dirlist)
        if (e2_keep_nameless(vn)) { vn->parent = 0; vn->next = 0; return; }
        // open or held with no name left: an orphan (POSIX's unlink)
        if (vn_inuse(vn)) { vn_orphan(vn); return; }
        vn_free_file(vn);
    } else if (vn->type == VN_DIR) {
        // an empty directory goes too, unless a task is still in it: its cwd
        // is a pointer, with no count (it stays, with no name, until reboot)
        t = task_head;
        while (t && t->cwd != vn) t = t->next;
        if (!t) { if (vn->hostname) free(vn->hostname); vn->hostname = 0; vn_free(vn); }
    }
}

// a file's vnode and bytes freed: it has no name left (vn_unlink_mem), or
// was a disk's kept nameless (e2_ixforget, vn_release)
static void vn_free_file(struct vnode *vn) {
    e2_ixdel(vn);
    cache_out(vn);
    vn_unlazy(vn);
    if (vn->data) free(vn->data);
    if (vn->hostname) free(vn->hostname);
    vn_free(vn);
}

// PATH's entry gone (unlink, rmdir): 0, or -errno -- the walk's (ENOENT,
// EACCES ...), EACCES or EPERM (U2: vfs_maydel), EBUSY, ENOTEMPTY; -1 too
// where the disk refuses
int vfs_unlink(char *path) {
    struct vnode *vn;
    int e;
    sched_lock();
    if (!(vn = vfs_walk3(path, 0, 0, 0, &e))) { sched_unlock(); return 0 - e; }
    if ((vn->parent && (e = vfs_maydel(vn->parent, vn))) || (e = vn_unlinkable(vn))) { sched_unlock(); return 0 - e; }
    // an entry on a disk goes from the disk first; a file open with no
    // other name keeps its inode, an orphan (ext2_orphan), as RAM keeps it
    if (vn->parent->e2) {
        wb_flush_vn(vn_res(vn));     // what waits for it, before its inode goes
        if ((vn_orphaning(vn) ? ext2_orphan(vn->parent->e2, vn->parent->e2ino, vn->name)
                              : ext2_unlink(vn->parent->e2, vn->parent->e2ino, vn->name)) < 0) { sched_unlock(); return -1; }
        ext2_commit(vn->parent->e2);
        // the file's last name: what RAM has of it is no longer the disk's
        if (vn->type == VN_RAMFILE && !vn->nlinks && !e2_names(vn)) vn->e2dirty = 0;
    }
    vn_unlink_mem(vn);
    sched_unlock();
    return 0;
}

// PATH's entry moved to NEWPATH, rename(2)'s way: anywhere on its own
// filesystem -- the RAM's, or one disk's -- under a new name, and what
// NEWPATH names already goes (a file, or an empty directory; not one that
// is open). A NEWPATH with no '/' is a new name in PATH's own directory,
// as the call was before it moved things (Files' Rename passes one); libc
// writes a bare name of the working directory's as "./NAME". 0, or an
// errno negated: EXDEV to another filesystem or across a mount (mv copies
// then), EINVAL a directory into itself, ENOTEMPTY, EISDIR, ENOTDIR, EBUSY
// a mount point, the root or an open target. A link moves, not its file.
int vfs_rename(char *path, char *newpath) {
    char dpath[PATH_MAX];
    struct vnode *vn, *d, *t, *p;
    struct e2fs *fs;
    char *name, *pre;
    int n, k, nl, slash, bare, r;
    n = 0; bare = 1;
    while (newpath[n]) { if (newpath[n] == '/') bare = 0; ++n; }
    if (!n) return 0 - VE_NOENT;
    if (n >= PATH_MAX) return 0 - VE_NAMETOOLONG;
    memcpy(dpath, newpath, n + 1);
    // "DIR/": DIR itself, which must then be a directory
    slash = 0;
    while (n > 1 && dpath[n - 1] == '/') { --n; slash = 1; }
    dpath[n] = 0;
    k = n;
    while (k > 0 && dpath[k - 1] != '/') --k;
    name = dpath + k;
    nl = n - k;
    if (!nl) return 0 - VE_BUSY;                  // "/"
    if (nl >= VN_NAME_MAX) return 0 - VE_NAMETOOLONG;
    if (name[0] == '.' && (nl == 1 || (nl == 2 && name[1] == '.'))) return 0 - VE_INVAL;
    sched_lock();
    vn = vfs_walk2(path, 0, 0);
    r = 0;
    if (!vn) r = vfs_werr ? vfs_werr : VE_NOENT;
    else if (vn == rootdir || vn == vfs_troot() || !vn->parent || vn == vfs_procdir || vn == vfs_devdir) r = VE_BUSY;
    else if (vn->type != VN_RAMFILE && vn->type != VN_DIR && vn->type != VN_LINK && vn->type != VN_SYMLINK && vn->type != VN_FIFO) r = VE_PERM;
    else if (slash && vn->type != VN_DIR) r = VE_NOTDIR;
    if (r) { sched_unlock(); return 0 - r; }
    // NEWPATH's directory
    if (bare) d = vn->parent;
    else if (!k) d = vfs_cwd();                   // "NAME/"
    else if (k == 1) d = vfs_walk("/", 0, 0);     // "/NAME": the task's /
    else { dpath[k - 1] = 0; d = vfs_walk(dpath, 0, 0); }
    if (!d) r = vfs_werr ? vfs_werr : VE_NOENT;
    else if (d->type != VN_DIR) r = VE_NOTDIR;
    else if (d == vfs_procdir || d == vfs_devdir) r = VE_PERM;
    // the caller's to move (U2): out of its directory as unlink's rule
    // has it, into one it may write; a directory to a new parent, its own
    // ".." changes, so it must be writable too
    if (!r) r = vfs_maydel(vn->parent, vn);
    if (!r && (!vfs_may(d, ACC_W | ACC_X) || (vn->type == VN_DIR && d != vn->parent && !vfs_may(vn, ACC_W)))) r = VE_ACCES;
    // a directory not into itself, nor anything under it
    if (!r && vn->type == VN_DIR) {
        p = d;
        while (p) {
            if (p == vn) { r = VE_INVAL; break; }
            if (p == rootdir || p->parent == p) break;
            p = p->parent;
        }
    }
    // the same filesystem: a mount point, or a RAM entry in a disk's
    // directory, is none of its directory's to move
    fs = 0;
    if (!r) {
        fs = vn->parent->e2;
        if (vn->e2 != fs || (vn->e2 && vn->e2ino == 2)) r = VE_BUSY;
        else if (d->e2 != fs) r = VE_XDEV;
    }
    if (r) { sched_unlock(); return 0 - r; }
    t = vfs_child(d, name, nl);
    if (t) {
        // two names of one file: nothing to do (rename(2) does nothing)
        if (t == vn || vn_res(t) == vn_res(vn) ||
            (fs && vn_res(t)->e2 == fs && vn_res(t)->e2ino == vn_res(vn)->e2ino)) { sched_unlock(); return 0; }
        if (vn->type == VN_DIR) { if (t->type != VN_DIR) r = VE_NOTDIR; }
        else if (t->type == VN_DIR) r = VE_ISDIR;
        if (!r) r = vfs_maydel(d, t);           // a sticky directory's entry, its owner's
        // (open, or its bytes held: kept, an orphan, till its last close)
        if (!r) r = vn_unlinkable(t);
        if (r) { sched_unlock(); return 0 - r; }
    }
    // the new name's block, when it needs one, got before anything moves
    pre = 0;
    if (nl >= VN_SNAME && !(pre = vfs_malloc(nl + 1))) { sched_unlock(); return 0 - VE_NOSPC; }
    if (fs) {
        // the disk's first: it moves a directory's ".." and the link counts
        if (t) wb_flush_vn(vn_res(t));
        if (ext2_rename2(fs, vn->parent->e2ino, vn->name, d->e2ino, name, t && vn_orphaning(t)) < 0) {
            ext2_commit(fs);
            if (pre) free(pre);
            sched_unlock();
            return 0 - (ext2_ro(fs) ? VE_ROFS : VE_NOSPC);
        }
        ext2_commit(fs);
        if (t && t->type == VN_RAMFILE && !t->nlinks && !e2_names(t)) t->e2dirty = 0;
    }
    if (t) vn_unlink_mem(t);
    vn_detach(vn);
    vn_setname2(vn, name, nl, pre);
    vn->parent = d;
    vn->next = d->child;
    d->child = vn;
    sched_unlock();
    return 0;
}

struct vnode *vfs_mkdir(char *path) {
    struct vnode *vn;
    sched_lock();
    if ((vn = vfs_walk2(path, 0, 0))) { sched_unlock(); return 0; }  // exists (a link too, followed or not)
    vn = vfs_walk(path, 1, 1);
    sched_unlock();
    return vn;
}

// a directory made with MODE (F3: SYS_MKDIR's, the umask off already)
struct vnode *vfs_mkdir_mode(char *path, int mode) {
    struct vnode *vn;
    sched_lock();
    vfs_cmode = mode & 4095;
    vn = vfs_mkdir(path);
    vfs_cmode = 0 - 1;
    sched_unlock();
    return vn;
}

// the working directory PATH: 0, or -1 (not there, not a directory), -13
// (EACCES: it, or a directory on the way, may not be searched)
int vfs_chdir(char *path) {
    struct vnode *vn;
    struct task *t;
    if (!(vn = vfs_lookup(path))) return vfs_werr == VE_ACCES ? 0 - VE_ACCES : -1;
    if (!vfs_isdir(vn)) return -1;
    if (!vfs_may(vn, ACC_X)) return 0 - VE_ACCES;
    if (!(t = sched_current())) return -1;
    FDT(t)->cwd = vn;
    return 0;
}

// The directory PATH names the task's "/" (SYS_CHROOT), for it and what it
// starts. Its cwd is left where it is, as chroot(2) leaves it: chdir("/")
// after, or ".." can still reach what is above. The system's root is no
// root: 0 again. Root's alone (U2): -1 (EPERM) for anyone else
int vfs_chroot(char *path) {
    struct vnode *vn;
    struct task *t;
    if (cred_uid(vfs_cred())) return -1;
    if (!(vn = vfs_lookup(path)) || !vfs_isdir(vn)) return -1;
    if (!(t = sched_current())) return -1;
    FDT(t)->root = vn == rootdir ? 0 : vn;
    return 0;
}

// ---- mounting a disk (docs/c4ix-ext2.md 3) ----

static struct vnode *vfs_mpt[VFS_MOUNTS];   // each mount's directory
static struct e2fs *vfs_mfs[VFS_MOUNTS];
static int vfs_mnosuid[VFS_MOUNTS];        // ... mounted nosuid (U2)

// block device DEV's ext2 filesystem at PATH, an empty directory (made if
// there is none): 0, or -1. RO 1 read-only; 2 nosuid, its setuid and
// setgid bits doing nothing at exec (U2)
int vfs_mount(int dev, char *path, int ro) { return vfs_mount_sub(dev, 0, path, ro); }
int vfs_nosuid(struct e2fs *fs) {
    int i;
    i = 0;
    while (i < VFS_MOUNTS) { if (vfs_mpt[i] && vfs_mfs[i] == fs) return vfs_mnosuid[i]; ++i; }
    return 0;
}

// / on a disk (init --root hd0p1; docs/c4ix-install.md): the root
// directory backed by DEV's ext2 as a mounted directory is, listed when
// first looked in. What the RAM has there already -- /proc, /tmp -- stays
// in front, a disk's entry of the same name unseen; anything made at the
// top otherwise is the disk's. Unmounted only at shutdown. 0, or -1
//
// /var is the disk's too, made there if it has none (a disk that cannot be
// written without one: the RAM's, as /tmp): /var/www, /var/lib. But /var/log
// in it stays the RAM's, with the console's log from before the disk was
// there: this boot's logs, which nothing trims. The whole of /var was the
// RAM's until 2026-12-17, and what was put there gone at the next boot.
static void root_var(struct e2fs *fs) {
    int st[8], ino;
    struct vnode *var;
    if (!(var = vfs_child_plain(rootdir, "var", 3)) || var->type != VN_DIR || var->e2) return;
    if ((ino = ext2_lookup(fs, 2, "var")) <= 0) {
        if (ext2_ro(fs) || (ino = ext2_mkdir(fs, 2, "var", 493)) <= 0) return;
        ext2_commit(fs);
    }
    if (ext2_stat(fs, ino, st) < 0 || ((st[0] >> 12) & 15) != 4) return;
    e2_backed(var, fs, ino);
}
int vfs_rootdev = 0 - 1;
int vfs_mount_root(int dev) {
    struct e2fs *fs;
    int i;
    sched_lock();
    i = 0;
    while (i < VFS_MOUNTS && vfs_mpt[i]) ++i;
    if (i == VFS_MOUNTS || rootdir->e2 || !(fs = ext2_mount(dev, 0))) { sched_unlock(); return 0 - 1; }
    rootdir->e2 = fs;
    rootdir->e2ino = 2;
    rootdir->e2unlisted = 1;
    vfs_mpt[i] = rootdir;
    vfs_mfs[i] = fs;
    vfs_rootdev = dev;
    root_var(fs);
    klog("ext2: %s mounted on /%s\n", blk_nm(dev), ext2_ro(fs) ? ", read-only" : "");
    sched_unlock();
    return 0;
}
// ... SUB, a directory on it (0: its root), there instead: --home hd0p1
// is the disk's /home at /home (init.c). A host's directory with nothing
// in it may be mounted over (the boot disk's empty home/, where there
// are no uploads).
int vfs_mount_sub(int dev, char *sub, char *path, int ro) {
    int st8[8];
    struct vnode *dir;
    struct e2fs *fs;
    int i, ino, st[6], nosuid;
    nosuid = (ro & 2) != 0;
    ro = ro & 1;
    sched_lock();
    i = 0;
    while (i < VFS_MOUNTS && vfs_mpt[i]) ++i;
    if (i == VFS_MOUNTS) { sched_unlock(); return 0 - 1; }
    if (!(dir = vfs_walk(path, 0, 0))) dir = vfs_walk(path, 1, 1);
    if (!dir || dir->type != VN_DIR || dir == rootdir || dir->e2) { sched_unlock(); return 0 - 1; }
    vfs_dirfill(dir);
    if (dir->child) { sched_unlock(); return 0 - 1; }
    if (!(fs = ext2_mount(dev, ro))) { sched_unlock(); return 0 - 1; }
    ino = 2;
    if (sub && sub[0]) {
        while (*sub == '/') ++sub;
        if ((ino = ext2_lookup(fs, 2, sub)) <= 0 || ext2_stat(fs, ino, st8) < 0 || ((st8[0] >> 12) & 15) != 4) {
            klog("ext2: %s has no directory /%s\n", blk_nm(dev), sub);
            ext2_umount(fs);
            sched_unlock();
            return 0 - 1;
        }
    }
    if (dir->hostname) { free(dir->hostname); dir->hostname = 0; }
    dir->e2 = fs;
    dir->e2ino = ino;
    dir->e2unlisted = 1;
    vfs_mpt[i] = dir;
    vfs_mfs[i] = fs;
    vfs_mnosuid[i] = nosuid;
    klog("ext2: %s%s%s mounted on %s%s%s\n", blk_nm(dev), sub ? ":/" : "", sub ? sub : "", path, ext2_ro(fs) ? ", read-only" : "", nosuid ? ", nosuid" : "");
    sched_unlock();
    return 0;
}

// is anything under DIR open, or a task's working directory
static int e2_busy(struct vnode *dir) {
    struct vnode *vn;
    struct task *t;
    t = task_head;
    while (t) { if (t->cwd == dir) return 1; t = t->next; }
    vn = dir->child;
    while (vn) {
        if (vn->refs > 0 || vn->held) return 1;
        if (vn->type == VN_DIR && e2_busy(vn)) return 1;
        vn = vn->next;
    }
    return 0;
}
// DIR's entries let go (their files written back already)
static void e2_forget(struct vnode *dir) {
    struct vnode *vn, *nx;
    hint_dir = list_dir = 0;
    vn = dir->child;
    while (vn) {
        nx = vn->next;
        if (vn->type == VN_DIR) e2_forget(vn);
        if (vn->type == VN_RAMFILE) { cache_out(vn); vn_unlazy(vn); if (vn->data) free(vn->data); }
        if (vn->type == VN_SYMLINK && vn->data) free(vn->data);
        if (vn->hostname) free(vn->hostname);
        vn_free(vn);
        vn = nx;
    }
    dir->child = 0;
}
// the disk mounted at PATH: what changed written back, its entries let
// go, the filesystem marked clean. 0, or -1 (not a mount, or busy)
int vfs_umount(char *path) {
    struct vnode *dir;
    int i;
    sched_lock();
    dir = vfs_walk(path, 0, 0);
    i = 0;
    while (i < VFS_MOUNTS && (!vfs_mpt[i] || vfs_mpt[i] != dir)) ++i;
    // / is the shutdown's to let go (vfs_umount_all)
    if (i == VFS_MOUNTS || dir == rootdir || e2_busy(dir) || e2_ixbusy(vfs_mfs[i])) { sched_unlock(); return 0 - 1; }
    // files the disk could not take (it is full): kept, and the mount with
    // them, until there is room or they are removed -- not dropped unsaid
    wb_flush_all();
    if (e2_flush_tree(dir) + e2_ixflush(vfs_mfs[i])) { sched_unlock(); return 0 - 2; }
    e2_ixforget(vfs_mfs[i]);      // (before the tree's vnodes go)
    e2_forget(dir);
    ext2_umount(vfs_mfs[i]);
    dir->e2 = 0; dir->e2ino = 0; dir->e2unlisted = 0;
    vfs_mpt[i] = 0; vfs_mfs[i] = 0;
    sched_unlock();
    return 0;
}
// mount I's line of /proc/mounts, "hd0 /mnt/disk ext2 rw\n", into OUT;
// its length, and with OUT 0 only that. Its path is the directories from
// the root down to it, however deep and long their names
static int vfs_mount_line(int i, char *out) {
    char dev[8];
    struct vnode *vn;
    int n, k, pl, dl, at, depth;
    blk_name(ext2_dev(vfs_mfs[i]), dev);
    dl = 0; while (dev[dl]) ++dl;
    pl = 0; depth = 0;
    vn = vfs_mpt[i];
    while (vn && vn != rootdir && vn->parent != vn && depth < 100000) {
        k = 0; while (vn->name[k]) ++k;
        pl = pl + 1 + k;
        vn = vn->parent;
        ++depth;
    }
    n = dl + 1 + (pl ? pl : 1) + 8 + (vfs_mnosuid[i] ? 7 : 0) + 1;
    if (!out) return n;
    memcpy(out, dev, dl);
    out[dl] = ' ';
    if (!pl) out[dl + 1] = '/';                  // / itself (--root)
    // the path written from its end back to the root
    at = dl + 1 + pl;
    vn = vfs_mpt[i];
    while (pl && at > dl + 1) {
        k = 0; while (vn->name[k]) ++k;
        at = at - k;
        memcpy(out + at, vn->name, k);
        out[--at] = '/';
        vn = vn->parent;
    }
    at = dl + 1 + (pl ? pl : 1);
    memcpy(out + at, " ext2 ", 6); at = at + 6;
    if (ext2_ro(vfs_mfs[i])) memcpy(out + at, "ro", 2); else memcpy(out + at, "rw", 2);
    at = at + 2;
    if (vfs_mnosuid[i]) { memcpy(out + at, ",nosuid", 7); at = at + 7; }
    out[at++] = '\n';
    return at;
}
// what is mounted, for /proc/mounts: a line each (vfs_mount_line), into
// OUT, which holds MAX bytes: what fits, and how many bytes that is. With
// OUT 0, how many bytes the whole of it needs
static int vfs_mounts_text(char *out, int max) {
    int i, n, l;
    n = 0;
    i = 0;
    while (i < VFS_MOUNTS) {
        if (vfs_mpt[i]) {
            l = vfs_mount_line(i, 0);
            if (out) { if (n + l > max) break; vfs_mount_line(i, out + n); }
            n = n + l;
        }
        ++i;
    }
    return n;
}
// at shutdown: every disk's changes written, and each marked clean
void vfs_umount_all() {
    int i;
    sched_lock();
    i = 0;
    while (i < VFS_MOUNTS) {
        if (vfs_mpt[i]) {
            wb_flush_all();
            e2_flush_tree(vfs_mpt[i]);
            e2_ixflush(vfs_mfs[i]);
            ext2_umount(vfs_mfs[i]);
            vfs_mpt[i]->e2unlisted = 0;
            vfs_mpt[i] = 0; vfs_mfs[i] = 0;
        }
        ++i;
    }
    sched_unlock();
}

// the counts of the disk PATH is on: ext2_statfs's six, then the device
int vfs_statfs(char *path, int *out) {
    struct vnode *vn;
    sched_lock();
    if (!(vn = vfs_walk(path, 0, 0)) || !vn->e2) { sched_unlock(); return 0 - 1; }
    ext2_statfs(vn->e2, out);
    out[6] = ext2_dev(vn->e2);
    sched_unlock();
    return 0;
}
// everything changed on every disk written back, and each disk's
// superblock and cache: how many files could not be, or -1 where a disk's
// flush failed (plan-spflush fix 4: fsync's EIO)
int vfs_sync() {
    int i, bad, fl;
    // what the maps changed, written to their files first (mmap.c)
    bad = mm_sync() ? 1 : 0;
    sched_lock();
    if (wb_flush_all() < 0) bad = bad + 1;
    wb_commit();
    vfs_wb_due = 0;
    i = 0; fl = 0;
    while (i < VFS_MOUNTS) {
        if (vfs_mpt[i]) { bad = bad + e2_flush_tree(vfs_mpt[i]) + e2_ixflush(vfs_mfs[i]); if (ext2_sync(vfs_mfs[i]) < 0) fl = 1; }
        ++i;
    }
    // and every disk's cache, for what was written to it raw (SYS_BLKIO)
    i = 0;
    while (i < blk_count()) { if (blk_flush(i) < 0) fl = 1; ++i; }
    sched_unlock();
    return fl ? 0 - 1 : bad;
}
// PATH's permission bits made MODE's (and the disk's, on one): 0, -1, or
// -13 where the walk may not search a directory (U2)
int vfs_chmod(char *path, int mode) {
    struct vnode *vn;
    sched_lock();
    if (!(vn = vfs_walk(path, 0, 0))) { sched_unlock(); return vfs_werr == VE_ACCES ? 0 - VE_ACCES : 0 - 1; }
    mode = vfs_chmod_vn(vn, mode);
    sched_unlock();
    return mode;
}
// ... VN's: fchmod's (F3), as chmod's below. 0, or -1. Its owner's, or
// root's (U2: EPERM); an owner not in the file's group cannot make it
// setgid, the bit is dropped, as Linux drops it
int vfs_chmod_vn(struct vnode *vn, int mode) {
    struct task *c;
    sched_lock();
    if (vn->type == VN_PROC || vn->type == VN_SYMLINK || !vfs_owns(vn)) { sched_unlock(); return 0 - 1; }
    c = vfs_cred();
    if (cred_uid(c) && vn->type != VN_DIR && !cred_ingroup(c, vn->gid)) mode = mode & ~1024;
    if (vn->e2 && ext2_chmod(vn->e2, vn->e2ino, mode) < 0) { ext2_commit(vn->e2); sched_unlock(); return 0 - 1; }
    if (vn->e2) ext2_commit(vn->e2);
    vn->mode = (mode & 4095) | 4096;    // 4096: a mode of its own, even 0000
    vn->csec = vfs_now();
    sched_unlock();
    return 0;
}

// The owner and group of the file PATH names (a symbolic link itself with
// NOFOLLOW), or of VN: UID and GID, -1 leaving one; its change time now; on
// a disk, its inode's too. A change in the order of changes, as utime's.
// 0, or -errno.
//
// Who may (U2, Linux's rules): root, anything. The owner, the group to one
// it is in (effective or supplementary), the owner given as itself; nobody
// else anything (EPERM). A file given (not a directory) loses setuid, and
// setgid where its group may run it, whoever gives it, as on Linux.
int vfs_chown(struct vnode *vn, char *path, int uid, int gid, int nofollow) {
    struct task *c;
    int e, u;
    sched_lock();
    if (!vn && !(vn = vn_res(vfs_walk3(path, 0, 0, nofollow ? 0 : 1, &e)))) { sched_unlock(); return 0 - e; }
    if (vn->type == VN_PROC) { sched_unlock(); return 0 - VE_PERM; }
    c = vfs_cred();
    if ((u = cred_uid(c)) &&
        ((uid != 0 - 1 && (u != vn->uid || uid != vn->uid)) ||
         (gid != 0 - 1 && (u != vn->uid || (gid != vn->gid && !cred_ingroup(c, gid)))))) { sched_unlock(); return 0 - VE_PERM; }
    if ((uid != 0 - 1 || gid != 0 - 1) && (vn->mode & 3072)) vn_killsuid(vn);
    if (vn->e2 && ext2_chown(vn->e2, vn->e2ino, uid, gid) < 0) {
        ext2_commit(vn->e2);
        sched_unlock();
        return 0 - (ext2_ro(vn->e2) ? VE_ROFS : VE_NOSPC);
    }
    if (vn->e2) ext2_commit(vn->e2);
    if (uid != 0 - 1) vn->uid = uid;
    if (gid != 0 - 1) vn->gid = gid;
    vn->csec = vfs_now();
    vfs_clock = vfs_clock + 1;
    vn->mtime = vfs_clock;
    sched_unlock();
    return 0;
}

// The times of the file PATH names (a symbolic link itself with NOFOLLOW),
// or of VN: TV's four words, the access time and how to take it (UT_SET,
// UT_NOW, UT_OMIT), then the modification time and how; its change time
// now. On a disk, its inode's too. A change in the order of changes (its
// ST_MTIME), so persist keeps it and b4ke sees it. 0, or -errno
int vfs_utime(struct vnode *vn, char *path, int *tv, int nofollow) {
    int now, a, m, e;
    sched_lock();
    if (!vn && !(vn = vn_res(vfs_walk3(path, 0, 0, nofollow ? 0 : 1, &e)))) { sched_unlock(); return 0 - e; }
    if (vn->type == VN_PROC || tv[1] < 0 || tv[1] > 2 || tv[3] < 0 || tv[3] > 2) { sched_unlock(); return 0 - VE_INVAL; }
    // a time given, its owner's or root's (EPERM); "now", anyone who may
    // write it too (EACCES), as touch needs (U2)
    if (!vfs_owns(vn)) {
        if (!tv[1] || !tv[3]) { sched_unlock(); return 0 - VE_PERM; }
        if (!vfs_may(vn, ACC_W)) { sched_unlock(); return 0 - VE_ACCES; }
    }
    now = vfs_now();
    a = tv[1] == 1 ? now : tv[1] == 2 ? 0 - 1 : tv[0];
    m = tv[3] == 1 ? now : tv[3] == 2 ? 0 - 1 : tv[2];
    if (vn->e2 && ext2_utime(vn->e2, vn->e2ino, a, m) < 0) {
        ext2_commit(vn->e2);
        sched_unlock();
        return 0 - (ext2_ro(vn->e2) ? VE_ROFS : VE_NOSPC);
    }
    if (vn->e2) ext2_commit(vn->e2);
    if (a != 0 - 1) vn->asec = a;
    if (m != 0 - 1) vn->wsec = m;
    vn->csec = now;
    vfs_clock = vfs_clock + 1;
    vn->mtime = vfs_clock;
    sched_unlock();
    return 0;
}

// does VN's name fit MAX bytes, its 0 too
static int vn_fits(struct vnode *vn, int max) {
    int n;
    if (vn->name == vn->sname && max >= VN_SNAME) return 1;
    n = 0;
    while (vn->name[n]) ++n;
    return n < max;
}

// Entry INDEX of DIR, its name into NAME, which holds MAX bytes: the
// entries whose names fit are numbered, the others are not there (the
// old SYS_READDIR's 64 bytes, VN_OLDNAME: a program built for it sees a
// directory without its long names, never a name cut short; plan-longnames
// D2). Returns 1 if there was one, 0 past the end. *ISDIR: 1 a directory,
// 2 a symbolic link (whatever it names), else 0
int vfs_direntry(struct vnode *dir, int index, char *name, int *isdir, int max) {
    struct vnode *vn;
    int i;
    if (!vfs_isdir(dir)) return 0;
    sched_lock();
    vfs_dirfill(dir);
    vn = dir->child;
    i = 0;
    if (dir == list_dir && vn == list_first && max == list_max && index >= list_at) { vn = list_vn; i = list_at; }
    while (vn) {
        // /proc's: a process gone, an fd closed (F8), not listed
        if (vn->procx && !proc_live(vn)) { vn = vn->next; continue; }
        if (!vn_fits(vn, max)) { vn = vn->next; continue; }
        if (i == index) {
            vfs_namecpy(name, vn->name);
            *isdir = vn->type == VN_SYMLINK ? 2 : vfs_isdir(vn_res(vn));
            if (!vn->procx) { list_dir = dir; list_first = dir->child; list_vn = vn; list_at = i; list_max = max; }
            sched_unlock();
            return 1;
        }
        ++i;
        vn = vn->next;
    }
    sched_unlock();
    return 0;
}

// DIR's entries from number INDEX into BUF (LEN bytes), as many as fit,
// each a byte of its kind (0 a file, 1 a directory, 2 a symbolic link,
// whatever it names), its whole name and a 0 (SYS_READDIR2, plan-longnames
// M2: names up to 255 bytes, a call for many). Their number; 0 past the
// end; -ENOTDIR; -ENAMETOOLONG when BUF holds not even the next. The
// entries are numbered as vfs_direntry numbers them for a buffer that
// holds any name, and its cache of the last one serves both.
int vfs_direntries(struct vnode *dir, int index, char *buf, int len) {
    struct vnode *vn;
    int i, at, n, got;
    if (!vfs_isdir(dir)) return 0 - VE_NOTDIR;
    sched_lock();
    vfs_dirfill(dir);
    vn = dir->child;
    i = 0;
    if (dir == list_dir && vn == list_first && list_max == VN_NAME_MAX && index >= list_at) { vn = list_vn; i = list_at; }
    at = 0; got = 0;
    while (vn) {
        if (vn->procx && !proc_live(vn)) { vn = vn->next; continue; }
        if (i >= index) {
            n = 0;
            while (vn->name[n]) ++n;
            if (at + n + 2 > len) break;
            buf[at] = vn->type == VN_SYMLINK ? 2 : vfs_isdir(vn_res(vn));
            memcpy(buf + at + 1, vn->name, n);
            buf[at + 1 + n] = 0;
            at = at + n + 2;
            ++got;
            if (!vn->procx) { list_dir = dir; list_first = dir->child; list_vn = vn; list_at = i; list_max = VN_NAME_MAX; }
        }
        ++i;
        vn = vn->next;
    }
    sched_unlock();
    if (!got && vn) return 0 - VE_NAMETOOLONG;
    return got;
}

struct vnode *vfs_pipe() {
    return vn_alloc(VN_PIPE);
}

// a socket's vnode (net.c's slot S)
struct vnode *vfs_socket(int s) {
    struct vnode *vn;
    if ((vn = vn_alloc(VN_SOCK))) vn->host = s;
    return vn;
}

// Wrap an already-open host descriptor. Read-only by nature: the VM
// has no write() syscall to offer.
struct vnode *vn_hostfile(int host) {
    struct vnode *vn;
    if (!(vn = vn_alloc(VN_HOSTFILE))) return 0;
    vn->host = host;
    vn_setname(vn, "host", -1);
    return vn;
}

// ---- a pipe's bytes ----
//
// A pipe holds PIPE_CAP bytes at most (c4ix.h), Linux's 64 KB. A writer
// ahead of its reader waits for room (sys.c: sys_pipesteps, sys_pipewrite,
// sys_outroom), or with O_NONBLOCK is told EAGAIN; with no reader left it is
// told EPIPE. A write of PIPE_ATOM bytes (PIPE_BUF) or fewer goes in whole or
// not at all, so two writers' lines do not mix; a bigger one goes in as room
// comes. Until 2026-12-23 a pipe grew with every write: a writer that outran
// its reader -- mmaptest bigrace's 48 MB map, a cat into a slow filter --
// filled a 32 MB machine, and then its write failed.
//
// The bytes are a ring. Its cap is a power of two, grown by doubling as the
// bytes need it (most pipes carry a line or two), and they are laid out from
// the start again as it grows. rpos is where the next read starts and size
// where the next write goes, each modulo cap, and size - rpos is what it
// holds; both go back to 0 when it is drained, and down by cap when rpos
// passes it, so that size > rpos still says there is something to read
// (vfs_readable, SYS_AVAIL, sched_pipesready).
//
// A writer that waits is on the pipe's list, as a reader is, with block_pos
// PIPE_WRITER. It runs again once PIPE_ATOM of room has come or the last
// reader has gone (vfs_pipeok): the read or discard that makes the room, and
// the last reader's close, wake the list, as a write wakes it for readers.
// Every writer waits only with less than PIPE_ATOM of room, so that crossing
// is the one wake it needs, and the watch (sched_tick) sees no other.

// its readers: its descriptions not open for write (file_alloc)
int vfs_pipereaders(struct vnode *vn) { return vn->refs > vn->writers; }
int vfs_piperoom(struct vnode *vn) {
    int r;
    r = PIPE_CAP - (vn->size - vn->rpos);
    return r > 0 ? r : 0;
}
int vfs_pipeok(struct vnode *vn) { return !vfs_pipereaders(vn) || vfs_piperoom(vn) >= PIPE_ATOM; }

// room in VN's ring for N bytes more: 1, or 0 with no memory for it
static int pipe_fit(struct vnode *vn, int n) {
    char *nd;
    int held, cap, at, k;
    held = vn->size - vn->rpos;
    if (held + n <= vn->cap) return 1;
    if (n > 1073741824 - held) return 0;
    cap = vn->cap ? vn->cap : 256;
    while (cap < held + n) cap = cap * 2;
    if (!(nd = vfs_malloc(cap))) return 0;
    if (held) {
        at = vn->rpos & (vn->cap - 1);
        k = vn->cap - at;
        if (k > held) k = held;
        memcpy(nd, vn->data + at, k);
        if (held > k) memcpy(nd + k, vn->data, held - k);
    }
    if (vn->data) free(vn->data);
    vn->data = nd;
    vn->cap = cap;
    vn->rpos = 0;
    vn->size = held;
    return 1;
}

// LEN bytes of BUF into pipe VN, under the lock: as many as there is room for
// under PIPE_CAP, and all of them or none when they are PIPE_ATOM or fewer;
// with OVER all of them, whatever it holds (a host opcode's: sys.c,
// sys_pipewrite). The bytes taken: 0 none, for want of room (the caller
// waits, or says EAGAIN); -1 no reader left (EPIPE), or no memory
static int lk_pipeput(struct vnode *vn, char *buf, int len, int over) {
    int room, at, k;
    if (!vfs_pipereaders(vn)) return 0 - 1;
    if (len <= 0) return 0;
    if (!over) {
        room = vfs_piperoom(vn);
        if (len <= PIPE_ATOM ? room < len : !room) return 0;
        if (len > room) len = room;
    }
    if (!pipe_fit(vn, len)) return 0 - 1;
    at = vn->size & (vn->cap - 1);
    k = vn->cap - at;
    if (k > len) k = len;
    memcpy(vn->data + at, buf, k);
    if (len > k) memcpy(vn->data, buf + k, len - k);
    vn->size = vn->size + len;
    sched_wake = 1;
    sched_pipewake(vn);
    return len;
}

int vfs_pipewrite(struct file *f, char *buf, int len, int over) {
    int r;
    if (!vfs_fmay(f, 1)) return 0 - 1;
    sched_lock();
    // a socketpair's end shut for writing (SP_SHUT): EPIPE, as Linux says
    r = f->vn->spair && !f->wvn ? 0 - 1 : lk_pipeput(F_WVN(f), buf, len, over);
    sched_unlock();
    return r;
}

// ---- reading and writing through a description ----

// A pipe read blocks when the buffer is drained and a writer is
// still around; once the last writer closes, the same emptiness
// means end of file instead.
//
// The console answers the same question, which is what lets a task
// waiting for a keystroke park in TS_BLOCKED like any other blocked
// reader instead of stopping the machine inside a host read.
int vfs_readable(struct vnode *vn, int pos) {
    if (vn->type == VN_CONSOLE) return con_poll();
    if (vn->type == VN_PTM || vn->type == VN_PTS) return tty_readable(vn, pos);
    // a socket: a datagram waiting, or the deadline POS (net.c, SYS_RECVFROM) passed
    if (vn->type == VN_SOCK) return net_readable(vn->host) || (pos && __time() - pos >= 0);
    if (vn->type != VN_PIPE) return 1;
    // a writer waiting for room (sys.c): PIPE_ATOM of it, or nobody to read
    if (pos == PIPE_WRITER) return vfs_pipeok(vn);
    if (vn->size > vn->rpos) return 1;
    // a FIFO's pipe that no writer has opened yet: its reader waits (F6)
    if (vn->target && !vn->fifow) return 0;
    return vn->writers == 0;
}

// What SYS_POLL asks of an open file: POLL_IN when a read would not wait,
// POLL_OUT when a write would not (a pipe: PIPE_ATOM of room), POLL_HUP
// a pipe with no writers left or a connection over. A file, or a device
// but the console, is always both.
int vfs_pollev(struct file *f) {
    struct vnode *vn;
    int r;
    vn = f->vn;
    if (vn->type == VN_SOCK) return net_pollev(vn->host);
    if (vn->type == VN_CONSOLE) return (con_poll() ? POLL_IN : 0) | POLL_OUT;
    if (vn->type == VN_PTM || vn->type == VN_PTS) return tty_pollev(f);
    if (vn->type != VN_PIPE) return POLL_IN | POLL_OUT;
    // a socketpair's end: in from its pipe, out to its peer's. Nothing more
    // to come is POLL_IN (the read says end of file); POLL_HUP is both ways
    // over, as Linux has it: the peer gone, or both ends shut for writing.
    // Shut for writing, out is POLL_OUT alone (a write then says EPIPE)
    if (vn->spair) {
        r = vn->size > vn->rpos ? POLL_IN : 0;
        if (!vn->writers) r = r | POLL_IN;
        if (!vn->writers && (!f->wvn || !vfs_pipereaders(f->wvn))) r = r | POLL_HUP;
        if (!f->wvn) return r | POLL_OUT;
        if (!vfs_pipereaders(f->wvn)) return r | POLL_OUT | POLL_ERR;
        return vfs_piperoom(f->wvn) >= PIPE_ATOM ? r | POLL_OUT : r;
    }
    // the write end: POLL_ERR too once no reader is left, as Linux has it
    // (a program feeding a child's stdin learns so that the child has gone).
    // Its readers are its descriptions not open for write: only file_alloc
    // and vn_release count a pipe's refs.
    if ((f->flags & 3) != C4IX_O_RDONLY) {
        if (!vfs_pipereaders(vn)) return POLL_OUT | POLL_ERR;
        return vfs_piperoom(vn) >= PIPE_ATOM ? POLL_OUT : 0;
    }
    r = vn->size > vn->rpos ? POLL_IN : 0;
    if (!vn->writers && !(vn->target && !vn->fifow)) r = r | POLL_HUP;
    return r;
}

// May F be read, or written (WR)? What it was opened for says, whatever it
// is open on and whoever asks, root too. vfs_read, vfs_aread and vfs_write
// ask, which every read and write there is ends in; sys_read and sys_write
// ask first, as they may wait before they get there. A refusal is the -1 a
// descriptor not open gets: EBADF to libc (net.c, __libc_io_errno).
int vfs_fmay(struct file *f, int wr) { return (f->flags & 3) != (wr ? C4IX_O_RDONLY : C4IX_O_WRONLY); }

int vfs_read(struct file *f, char *buf, int len) {
    struct vnode *vn;
    int n, i, p, at, k, was;

    if (!vfs_fmay(f, 0)) return -1;
    // its shared maps' changes, written to it first (mmap.c)
    if (f->vn->mmaps) mm_reading(f->vn, f->pos, len);
    sched_lock();
    vn = f->vn;
    if (vn->type == VN_CONSOLE) { sched_unlock(); return con_read(buf, len); }
    if (vn->type == VN_HOSTFILE) { sched_unlock(); return read(vn->host, buf, len); }
    if (vn->type == VN_SOCK) { sched_unlock(); return net_read(vn->host, buf, len); }
    if (vn->type == VN_PTM || vn->type == VN_PTS) { n = tty_take(vn, buf, len); sched_unlock(); return n; }

    if (vn->type == VN_PIPE) {
        n = vn->size - vn->rpos;
        if (n <= 0) { sched_unlock(); return 0; }   // caller checked readable
        if (n > len) n = len;
        was = vfs_piperoom(vn);
        at = vn->rpos & (vn->cap - 1);
        k = vn->cap - at;
        if (k > n) k = n;
        memcpy(buf, vn->data + at, k);
        if (n > k) memcpy(buf + k, vn->data, n - k);
        vn->rpos = vn->rpos + n;
        if (vn->rpos == vn->size) {
            vn->rpos = 0;
            vn->size = 0;
            // a ring grown past PIPE_CAP by a host opcode's output, given back
            if (vn->cap > PIPE_CAP) { free(vn->data); vn->data = 0; vn->cap = 0; }
        } else if (vn->rpos >= vn->cap) {
            vn->rpos = vn->rpos - vn->cap;
            vn->size = vn->size - vn->cap;
        }
        // room come for a writer waiting: it runs again, and a poll looks
        if (was < PIPE_ATOM && vfs_piperoom(vn) >= PIPE_ATOM) sched_pipewake(vn);
        sched_unlock();
        return n;
    }

    if (vn->type == VN_NULL) { sched_unlock(); return 0; }
    if (vn->type == VN_RANDOM) { sched_unlock(); return rng_read(buf, len); }
    if (vn->type == VN_ZERO || vn->type == VN_FULL) { sched_unlock(); memset(buf, 0, len); return len; }
    // RAM file: read from the description's own position. /proc/uptime
    // is one too, made again whenever it is read from the start.
    if (vn->type == VN_PROC && C4OFF_SMALL(f->pos) && !C4OFF_LO(f->pos)) vfs_proc(vn);
    // a file read from its start was read now (atime; not each read after,
    // and on a disk not written there unless something else is)
    if (vn->type == VN_RAMFILE && C4OFF_SMALL(f->pos) && !C4OFF_LO(f->pos)) vn->asec = vfs_now();
    // Still on the host: a small file is read in and kept, while there
    // is room; a big one -- a game's data -- is read where it is, a span
    // at a time, and never takes the RAM
    if (vn->lazy && (!(vfs_spans || vn->e2) || (vn->size <= VFS_KEEP && !vfs_short()))) {
        if (!vfs_fill(vn) && !(vfs_spans || vn->e2)) { sched_unlock(); return -1; }
    }
    // a disk's file of up to 1 MB read from its start: kept while there is room
    if (vn->lazy && vn->e2 && C4OFF_SMALL(f->pos) && !C4OFF_LO(f->pos)) vfs_keep_big(vn, VFS_READ_KEEP);
    if (vn->lazy) {
        n = vfs_pread(vn, buf, f->pos, len);
        if (n > 0) C4OFF_ADD(f->pos, n);
        sched_unlock();
        return n;
    }
    if (f->pos >= vn->size) { sched_unlock(); return 0; }
    p = (int)f->pos;
    n = vn->size - p;
    if (n > len) n = len;
    memcpy(buf, vn->data + p, n);
    f->pos = p + n;
    cache_use(vn);
    sched_unlock();
    return n;
}

// ---- a disk's big files: written where they are ----
//
// A disk's file is the RAM's while it is written (above), and the disk's
// again when its last writer closes it: right for most files, but one
// bigger than the memory cannot be held, and one of tens of MB costs that
// much while it is (install's copies: Quake's 18 MB pak0.pak did not fit
// a 128 MB machine). So a file grown past E2_SPILL in RAM is written out
// and let go of there (e2_spill), and a disk's file not in RAM -- still on
// the disk, or let go of so -- is written to the disk at once, a range at
// a time (e2_write_through, ext2_pwrite). Reading it is as reading any
// disk's file not in RAM: from the disk, a range at a time.
enum { E2_SPILL = 1048576 };
int vfs_nocommit;

int vfs_on_disk(struct file *f) { return f->vn->type == VN_RAMFILE && f->vn->e2 != 0; }
int vfs_from_device(struct file *f) { return f->vn->type == VN_RAMFILE && f->vn->lazy; }
int vfs_aread_ok(struct file *f) {
    struct vnode *vn;
    vn = f->vn;
    return vn->type == VN_RAMFILE && vn->lazy && vn->e2 && vn->size > VFS_KEEP;
}
int vfs_aread(struct file *f, char *buf, int len, int *slot) {
    struct vnode *vn;
    int n;
    *slot = 0 - 1;
    if (!vfs_fmay(f, 0)) return -1;
    if (f->vn->mmaps) mm_reading(f->vn, f->pos, len);
    sched_lock();
    vn = f->vn;
    if (!vn->lazy || !vn->e2 || f->pos >= VN_END(vn)) { sched_unlock(); return 0; }
    if (wb_flush_vn(vn) < 0) { sched_unlock(); return -1; }
    n = ext2_aread(vn->e2, vn->e2ino, buf, f->pos, len, slot);
    if (n > 0) C4OFF_ADD(f->pos, n);
    sched_unlock();
    return n;
}
void vfs_commit_file(struct file *f) {
    sched_lock();
    if (f->vn->e2) ext2_commit(f->vn->e2);
    sched_unlock();
}

// VN's LEN bytes at F's position, on the disk: the count, or -1
// ---- write-behind (plan-fastdisk D4) ----
//
// A disk's file not in RAM was written to the disk at each write(), and
// its metadata (inode, bitmaps, group descriptors, indirect blocks)
// committed after each: busybox's 4 KB writes of 16 MB, 19,000 commands.
// A write shorter than VFS_WB is now held in a run of the file's bytes,
// and the runs that follow on from it (or land inside it) join it. A run
// goes to the disk (wb_out) when it is full or a write lands elsewhere in
// its file, when anything reads the file (vfs_pread, vfs_aread, vfs_fill),
// asks for its holes or makes its blocks (SYS_FHOLE: vfs_hole_run,
// SYS_FALLOC: vfs_falloc -- a block whose bytes wait is no hole, and the
// hypervisor's bytes in a falloc'd one are not written over later), grows it
// (vfs_grow64),
// when the file is truncated, rewritten whole, unlinked or renamed over,
// at its last writer's close, at sync, an unmount and the shutdown, and
// within VFS_WB_MS of the first byte that waits (the user's 5 s,
// 2026-12-24): vfs_wb_due, which the idle loop naps to (sched.c) and each
// syscall looks at (sys.c). The metadata of what runs wrote is committed
// at the close, sync, or the 5 s; a run written for room or for a reader
// leaves it to them (wb_owed). Writes of VFS_WB or more, and a write's
// steps (ext2_awrite), go to the disk as they did, this file's run first.
// A held write's blocks are the run's before the write returns: each run
// counts the blocks its bytes may need made (wb_need: those the disk does
// not have, a hole inside the file as much as past its end, ext2_hole_run;
// with room for indirect blocks, wb_res), and balloc and ext2_room leave
// what the runs count to them (vfs_wb_held). A write the free blocks less
// that cannot cover is not held: it goes through as before, and a full
// disk is its own ENOSPC, not a later write-out's kprintf. Nor is a write
// held when memory is short. VFS_NWB
// runs for the machine, the least recently used written out for a new
// one; each known by its disk and inode, which is what ext2 writes. Since
// one vnode is an inode (e2_backed, 2026-12-25) every name of a file is
// that one vnode, and the vnode alone would find its run as well; the
// inode is kept as the key all the same, the run named as ext2 names
// what it writes. Places under 2 GB.
enum { VFS_WB = 131072, VFS_NWB = 4, VFS_WB_MS = 5000 };
static struct vnode *wb_vn[VFS_NWB];     // set while the run has bytes: its file's vnode (found by wb_fs, wb_eino)
static struct e2fs *wb_fs[VFS_NWB];      // the run's disk and inode
static int wb_eino[VFS_NWB];
static int wb_ino[VFS_NWB], wb_pos[VFS_NWB], wb_len[VFS_NWB], wb_use[VFS_NWB];
static char *wb_buf[VFS_NWB];
static int wb_need[VFS_NWB];             // the data blocks the run's bytes may need made
static int wb_clock, wb_owed, wb_writing = 0 - 1;
int vfs_wb_due;                 // the ms by which what waits must be on the disk; 0: nothing waits
// what a run of NEED data blocks keeps back: those, and its indirect
// blocks, generously (one a block's worth of block numbers, and three)
static int wb_res(struct e2fs *fs, int need) {
    int st[6];
    if (need <= 0) return 0;
    ext2_statfs(fs, st);
    return need + need / (st[0] / 4) + 3;
}
// the blocks the runs on FS keep back, all but the one being written
// out (it is making them now): ext2.c's balloc and ext2_room leave them
int vfs_wb_held(struct e2fs *fs) {
    int i, n;
    n = 0;
    for (i = 0; i < VFS_NWB; i++)
        if (wb_vn[i] && wb_fs[i] == fs && i != wb_writing) n = n + wb_res(fs, wb_need[i]);
    return n;
}
// the data blocks LEN bytes at P of VN's file may need made: those of
// its blocks the disk does not have. -1 where the disk cannot say
static int wb_blocks(struct vnode *vn, int p, int len) {
    int st[6], bs, l, b1, h, n;
    ext2_statfs(vn->e2, st);
    bs = st[0];
    l = p / bs;
    b1 = (p + len - 1) / bs;
    n = 0;
    while (l <= b1) {
        h = ext2_hole_run(vn->e2, vn->e2ino, l, b1 - l + 1);
        if (h < 0) return 0 - 1;
        if (h > 0) { n = n + h; l = l + h; } else l = l + 1;
    }
    return n;
}
// could a run on VN's disk keep back NEED data blocks, the run I (-1:
// none) not counted as it is now: 1 or 0
static int wb_fits(struct vnode *vn, int i, int need) {
    int st[6], held;
    ext2_statfs(vn->e2, st);
    held = vfs_wb_held(vn->e2);
    if (i >= 0 && wb_vn[i]) held = held - wb_res(vn->e2, wb_need[i]);
    return held + wb_res(vn->e2, need) <= st[2];
}
static int wb_slot(struct vnode *vn) {
    int i;
    for (i = 0; i < VFS_NWB; i++) if (wb_vn[i] && wb_fs[i] == vn->e2 && wb_eino[i] == vn->e2ino) return i;
    return 0 - 1;
}
// run I to the disk, its metadata left for the commit: 0, or -1
static int wb_out(int i) {
    int n, len, had;
    had = wb_vn[i] != 0;
    len = wb_len[i];
    if (i == wb_writing) return 0;                  // (being written: never twice)
    if (!had || len <= 0) { wb_vn[i] = 0; wb_len[i] = 0; wb_need[i] = 0; return 0; }
    // the run still counted while it writes, but by nobody else's balloc:
    // wb_writing leaves it out of vfs_wb_held, so its blocks are its own
    wb_writing = i;
    n = ext2_pwrite(wb_fs[i], wb_eino[i], wb_buf[i], wb_pos[i], len);
    wb_writing = 0 - 1;
    wb_vn[i] = 0;
    wb_len[i] = 0;
    wb_need[i] = 0;
    wb_owed = 1;
    if (n != len) { kprintf("c4ix: a file's delayed write failed (inode %d)\n", wb_eino[i]); return 0 - 1; }
    return 0;
}
static int wb_flush_vn(struct vnode *vn) {
    int i;
    if ((i = wb_slot(vn)) < 0) return 0;
    return wb_out(i);
}
static int wb_flush_all() {
    int i, bad;
    bad = 0;
    for (i = 0; i < VFS_NWB; i++) if (wb_vn[i] && wb_out(i) < 0) bad = 1;
    return bad ? 0 - 1 : 0;
}
// what the runs wrote, committed on every disk
static void wb_commit() {
    int i;
    if (!wb_owed) return;
    wb_owed = 0;
    for (i = 0; i < VFS_MOUNTS; i++) if (vfs_mfs[i]) ext2_commit_now(vfs_mfs[i]);
}
// the runs' buffers not in use, given back (memory short: vfs_reclaim)
static int wb_free() {
    int i, n;
    n = 0;
    for (i = 0; i < VFS_NWB; i++)
        if (wb_buf[i] && !wb_vn[i] && i != wb_writing) { free(wb_buf[i]); wb_buf[i] = 0; n = n + VFS_WB; }
    return n;
}
// ext2's commits that wait (ext2.c, E2_COMMIT_MS), made: their time is up
void vfs_e2_tick() {
    sched_lock();
    ext2_commit_owed();
    sched_unlock();
}
// everything waiting, to the disk now and committed: the 5 s are up
void vfs_wb_tick() {
    sched_lock();
    wb_flush_all();
    wb_commit();
    vfs_wb_due = 0;
    sched_unlock();
}
// LEN bytes of BUF at POS of VN held in a run: 1 held, 0 not (written as
// before), -1 where this file's run could not be written out for it
static int wb_put(struct vnode *vn, c4off pos, char *buf, int len) {
    int i, w, p, k;
    if (ext2_awrite || len <= 0 || len >= VFS_WB || !C4OFF_SMALL(pos) || C4OFF_LO(pos) > 0x7FFFFFFF - VFS_WB) return 0;
    p = C4OFF_LO(pos);
    i = wb_slot(vn);
    if (i >= 0 && p >= wb_pos[i] && p <= wb_pos[i] + wb_len[i] && p + len - wb_pos[i] <= VFS_WB) {
        // the blocks it may need, from the disk: those under the run's
        // bytes are counted again (the run's count already has them), more
        // than it needs, never less
        if ((k = wb_blocks(vn, p, len)) < 0 || !wb_fits(vn, i, wb_need[i] + k)) return 0;
        wb_need[i] = wb_need[i] + k;
        memcpy(wb_buf[i] + (p - wb_pos[i]), buf, len);
        if (p + len - wb_pos[i] > wb_len[i]) wb_len[i] = p + len - wb_pos[i];
    } else {
        if (i >= 0 && wb_out(i) < 0) return 0 - 1;
        if (vfs_short()) return 0;
        w = 0;
        for (i = 0; i < VFS_NWB; i++) {
            if (!wb_vn[i]) { w = i; break; }
            if (wb_use[i] < wb_use[w]) w = i;
        }
        if (wb_vn[w]) wb_out(w);
        // the file's own run out first (above), so the disk says it all
        if ((k = wb_blocks(vn, p, len)) < 0 || !wb_fits(vn, 0 - 1, k)) return 0;
        if (!wb_buf[w] && !(wb_buf[w] = vfs_malloc(VFS_WB))) return 0;
        memcpy(wb_buf[w], buf, len);
        wb_need[w] = k;
        wb_vn[w] = vn;
        wb_ino[w] = vn->ino;
        wb_fs[w] = vn->e2;
        wb_eino[w] = vn->e2ino;
        wb_pos[w] = p;
        wb_len[w] = len;
        i = w;
    }
    wb_clock = wb_clock + 1;
    wb_use[i] = wb_clock;
    if (!vfs_wb_due) { vfs_wb_due = __time() + VFS_WB_MS; if (!vfs_wb_due) vfs_wb_due = 1; }
    return 1;
}

static int e2_write_through(struct vnode *vn, struct file *f, char *buf, int len) {
    int n, old, held;
    if (f->flags & C4IX_O_APPEND) f->pos = vn->e2size;
    // (a run holds places under 2 GB, far inside the longest file: EFBIG
    // comes only from the write as it was)
    held = wb_put(vn, f->pos, buf, len);
    if (held < 0) return 0 - 1;
    if (held) n = len;
    else {
        if (wb_flush_vn(vn) < 0) return 0 - 1;
        n = ext2_pwrite(vn->e2, vn->e2ino, buf, f->pos, len);
    }
    if (n < 0) return n == 0 - 27 ? n : 0 - 1;       // EFBIG: past the longest file the disk maps
    C4OFF_ADD(f->pos, n);
    if (C4OFF_SMALL(f->pos) && C4OFF_SMALL(vn->e2size) ? C4OFF_LO(f->pos) > C4OFF_LO(vn->e2size) : f->pos > vn->e2size) {
        old = vn->size;
        vn->e2size = f->pos;
        vn->size = C4OFF_WORD(vn->e2size);
        vfs_lazybytes = vfs_lazybytes + vn->size - old;
    }
    vfs_clock = vfs_clock + 1;
    vn->mtime = vfs_clock;
    vn->wsec = vfs_now();
    vn->csec = vn->wsec;
    vn->sig = 0;
    if (!held && !vfs_nocommit) ext2_commit(vn->e2);
    return n;
}
// VN, a disk's file in RAM, written to the disk and its RAM let go of:
// the disk's from now on. 0, or -1 (it stays the RAM's)
static int e2_spill(struct vnode *vn) {
    if (!vn->e2 || vn->lazy) return 0;
    if (ext2_write(vn->e2, vn->e2ino, vn->data, vn->size) < 0) return 0 - 1;
    ext2_commit(vn->e2);
    vn->e2dirty = 0;
    vn->e2size = vn->size;
    vn->backed = 1;
    vn_drop(vn);
    return 0;
}

// VN, a disk's file, made SIZE long where that is more, with no block
// written: a hole to there (SYS_FTRUNC64; plan-2gb A5, vm create's sparse
// images). One in RAM is the disk's first (e2_spill). 0, or -1
int vfs_grow64(struct vnode *vn, c4off size) {
    int r, old;
    if (!vn || vn->type != VN_RAMFILE || !vn->e2 || vn->mmaps || size < 0) return 0 - 1;
    sched_lock();
    if (!vn->lazy && e2_spill(vn) < 0) { sched_unlock(); return 0 - 1; }
    if (wb_flush_vn(vn) < 0) { sched_unlock(); return 0 - 1; }     // what waits (write-behind) first
    r = 0;
    if (size > vn->e2size && (r = ext2_grow(vn->e2, vn->e2ino, size)) == 0) {
        old = vn->size;
        vn->e2size = size;
        vn->size = C4OFF_WORD(vn->e2size);
        vfs_lazybytes = vfs_lazybytes + vn->size - old;
        vfs_clock = vfs_clock + 1;
        vn->mtime = vfs_clock;
        vn->wsec = vfs_now();
        vn->csec = vn->wsec;
        ext2_commit(vn->e2);
    }
    sched_unlock();
    return r;
}

// blocks FIRST to FIRST + N - 1 of VN, a disk's file whose bytes are the
// disk's, made where it has none and not written (SYS_FALLOC, root's:
// ext2_falloc). How many, or -1, -28 when the disk is full
int vfs_falloc(struct vnode *vn, int first, int n) {
    int r;
    if (!vn || vn->type != VN_RAMFILE || !vn->e2 || !vn->lazy || vn->mmaps) return 0 - 1;
    sched_lock();
    // not committed here: vm's helper syncs once the hypervisor has written
    // the blocks, so the disk has the data before the map that shows it
    // what waits (write-behind), on the disk first: written later, it
    // would go over what the hypervisor puts in the blocks made here
    if (wb_flush_vn(vn) < 0) { sched_unlock(); return 0 - 1; }
    r = ext2_falloc(vn->e2, vn->e2ino, first, n);
    sched_unlock();
    return r;
}
// how many of VN's file blocks from LBN are a hole, MAX at most (SYS_FHOLE:
// ext2_hole_run), what waits to be written (write-behind) on the disk
// first: a block whose bytes wait is not a hole. -1 for no disk's file
int vfs_hole_run(struct vnode *vn, int lbn, int max) {
    int r;
    if (!vn || !vn->e2) return 0 - 1;
    sched_lock();
    if (wb_flush_vn(vn) < 0) { sched_unlock(); return 0 - 1; }
    r = ext2_hole_run(vn->e2, vn->e2ino, lbn, max);
    sched_unlock();
    return r;
}

// blocks FIRST to FIRST + N - 1 of VN, a disk's file whose bytes are the
// disk's, freed: a hole (SYS_FPUNCH, root's: ext2_punch; vm's helper gives
// back what a sparse image's guest discarded, plan-trim). What waits for
// the file (its write-behind run) goes to the disk first: written after,
// it would make the blocks again; and with the run go the blocks it kept
// back (wb_out clears its wb_need), so the free count the other runs are
// measured against is the disk's. Its read-ahead windows go. Committed:
// the inode, bitmaps and counts on the disk before the call returns. 0, or
// -1
int vfs_punch(struct vnode *vn, int first, int n) {
    int r;
    if (!vn || vn->type != VN_RAMFILE || !vn->e2 || !vn->lazy || vn->mmaps) return 0 - 1;
    sched_lock();
    if (wb_flush_vn(vn) < 0) { sched_unlock(); return 0 - 1; }
    r = ext2_punch(vn->e2, vn->e2ino, first, n);
    vfs_e2_wrote(vn->e2, vn->e2ino);
    if (ext2_commit_now(vn->e2) < 0) r = 0 - 1;
    sched_unlock();
    return r;
}
// FS's free blocks given back to its disk, or every disk's (FS 0), MODE as
// SYS_FSTRIM's (c4ix.h): the blocks sent, or -1 where none takes discards
int vfs_fstrim(struct e2fs *fs, int mode) {
    int i, r, n, any;
    n = 0; any = 0;
    sched_lock();
    for (i = 0; i < VFS_MOUNTS; i++) {
        if (!vfs_mpt[i] || (fs && vfs_mfs[i] != fs)) continue;
        r = mode ? ext2_trim_online(vfs_mfs[i], mode == 2) : ext2_trim(vfs_mfs[i]);
        if (r >= 0) { any = 1; n = n + r; }
    }
    sched_unlock();
    return any ? n : 0 - 1;
}

static int vfs_write1(struct file *f, char *buf, int len);
// ... and what was written put into the file's shared maps too (mmap.c):
// they read what read() would. F's position is past what it wrote, in a
// file at its end too (O_APPEND)
int vfs_write(struct file *f, char *buf, int len) {
    int n;
    n = vfs_write1(f, buf, len);
    if (n > 0 && f->vn->mmaps) mm_wrote(f->vn, f->pos - n, buf, n);
    return n;
}
static int vfs_write1(struct file *f, char *buf, int len) {
    struct vnode *vn;
    int i, end;

    if (!vfs_fmay(f, 1)) return -1;
    sched_lock();
    vn = f->vn;
    if (vn->type == VN_CONSOLE) {
        con_write_task(buf, len);
        sched_unlock();
        return len;
    }
    if (vn->type == VN_HOSTFILE) { sched_unlock(); return -1; }  // no write()
    if (vn->type == VN_SOCK) { sched_unlock(); return net_write(vn->host, buf, len); }   // TCP's (sys_write waits for room)
    if (vn->type == VN_PTM || vn->type == VN_PTS) { i = tty_write(vn, buf, len); sched_unlock(); return i; }
    if (vn->type == VN_DIR || vn->type == VN_PROC) { sched_unlock(); return -1; }
    if (vn->type == VN_NULL || vn->type == VN_RANDOM || vn->type == VN_ZERO) { sched_unlock(); return len; }
    if (vn->type == VN_FULL) { sched_unlock(); return -1; }   // no room, ever: libc's ENOSPC

    // a pipe: what there is room for (0: none), without waiting (sys.c waits);
    // a socketpair's end writes its peer's pipe, and one shut, nothing
    if (vn->spair) { i = f->wvn ? lk_pipeput(f->wvn, buf, len, 0) : 0 - 1; sched_unlock(); return i; }
    if (vn->type == VN_PIPE) { i = lk_pipeput(vn, buf, len, 0); sched_unlock(); return i; }

    // a setuid program written by anyone but root is not one any more (U2)
    if ((vn->mode & 3072) && cred_uid(vfs_cred())) vn_killsuid(vn);
    // A disk's file not in RAM is written where it is (e2_write_through)
    if (vn->e2 && vn->lazy) { i = e2_write_through(vn, f, buf, len); sched_unlock(); return i; }
    // RAM file: write at the description's position, extending as
    // needed, or at the end for O_APPEND.
    if (vn->lazy && !vfs_fill(vn)) { sched_unlock(); return -1; }
    if (vn->backed) vn_unback(vn);
    if (f->flags & C4IX_O_APPEND) f->pos = vn->size;
    // a RAM file's bytes are a word's worth at most (lseek64 can go past
    // 2 GB on a 32-bit build)
    if (sizeof(int) == 4 && f->pos > 0x7FFFFFFF - len) { sched_unlock(); return -1; }
    i = (int)f->pos;
    end = i + len;
    // a disk's file past E2_SPILL: the disk's from here on. Where it cannot
    // be written out (the disk is full) the write fails: held on in RAM, it
    // would fail again at the close, and only the log would know
    if (vn->e2 && end > E2_SPILL) {
        i = e2_spill(vn) < 0 ? 0 - 1 : e2_write_through(vn, f, buf, len);
        sched_unlock();
        return i;
    }
    // one held in RAM grows only as far as the disk has room for it
    if (vn->e2 && end > vn->size && !ext2_room(vn->e2, vn->e2ino, end)) { sched_unlock(); return -1; }
    if (!vn_grow(vn, end)) {
        // no piece of memory that big for it (a big root archive in a small
        // PC: a 946 KB file, pkg's, failed so in 25 MB free, 2026-12-23): a
        // disk's file is the disk's from here on, as past E2_SPILL
        if (vn->e2) i = e2_spill(vn) < 0 ? 0 - 1 : e2_write_through(vn, f, buf, len);
        else i = 0 - 1;
        sched_unlock();
        return i;
    }
    // past the end (lseek): the gap reads as zeros, whatever a truncate left in the buffer
    if (i > vn->size) memset(vn->data + vn->size, 0, i - vn->size);
    memcpy(vn->data + i, buf, len);
    vfs_touch(vn);
    f->pos = end;
    if (end > vn->size) vn->size = end;
    sched_unlock();
    return len;
}

// Bytes currently stored in a RAM file, or -1 if there is no such file.
int vfs_size(char *name) {
    struct vnode *vn;
    if (!(vn = vfs_lookup(name))) return -1;
    return vn->size;
}

// Kernel-side convenience: print a RAM file's contents to the
// console, used by init to show that redirection captured something.
void vfs_dump(char *name) {
    struct vnode *vn;
    int i;
    if (!(vn = vfs_lookup(name))) { kprintf("(no such ram file: %s)\n", name); return; }
    if (vn->lazy && !vfs_fill(vn)) { kprintf("(cannot read: %s)\n", name); return; }
    i = 0;
    while (i < vn->size) { kputc(vn->data[i]); ++i; }
}

// ---- open file descriptions ----

static struct file *file_alloc(struct vnode *vn, int flags) {
    struct file *f;
    if (!(f = (struct file *)sl4b_alloc(file_cache))) return 0;
    sched_lock();
    f->vn = vn;
    f->flags = flags;
    f->pos = 0;
    f->refs = 1;
    f->wvn = 0;
    ++vn->refs;
    // a pipe's readers see end of file once there are none; a cached
    // file is not dropped while there are any
    if ((flags & 3) != C4IX_O_RDONLY) ++vn->writers;
    sched_unlock();
    return f;
}

// the description's last reference gone: 0, or -1 when its file, a
// disk's, could not be written back (the disk full): it stays in RAM,
// changed, for a sync or umount to try again
static void lk_file_gone(struct file *f);
static void lk_pairwgone(struct file *f);
static int file_unref(struct file *f) {
    int r;
    r = 0;
    sched_lock();
    --f->refs;
    if (f->refs > 0) { sched_unlock(); return 0; }
    lk_file_gone(f);           // its flock lock (F7)
    if (f->wvn) lk_pairwgone(f);   // a socketpair's end: its write side first
    if ((f->flags & 3) != C4IX_O_RDONLY && !(f->vn->spair)) {
        --f->vn->writers;
        sched_wake = 1;
        if (!f->vn->writers && f->vn->type == VN_PIPE) sched_pipewake(f->vn);
        if (!f->vn->writers && f->vn->e2dirty) r = e2_flush(f->vn);   // on a disk: written back
        // ... and what waits for it (write-behind), with its metadata
        if (!f->vn->writers && f->vn->e2) { if (wb_flush_vn(f->vn) < 0) r = 0 - 1; wb_commit(); }
        // ... and in RAM, what its buffer holds past it given back, when
        // this was the last description of it (vn_trim)
        if (!f->vn->writers && f->vn->refs == 1) vn_trim(f->vn);
    }
    // a pipe's last reader gone: its writers waiting for room run again, to
    // be told EPIPE, and those polling look again and see POLL_ERR
    else if (f->vn->type == VN_PIPE && f->vn->refs == f->vn->writers + 1) sched_pipewake(f->vn);
    vn_release(f->vn);
    sl4b_free(file_cache, (char *)f);
    sched_unlock();
    return r;
}

// descriptions the kernel holds itself, not in a task's table: a map's file
// (mmap.c), and the one it writes back through
struct file *vfs_fopen(struct vnode *vn, int flags) { return file_alloc(vn, flags); }
void vfs_fref(struct file *f) { sched_lock(); ++f->refs; sched_unlock(); }
int vfs_fclose(struct file *f) { return file_unref(f); }

// ---- per-task descriptor tables ----

struct file *fd_get(struct task *t, int fd) {
    if (fd < 0 || fd >= FD_MAX) return 0;
    return (struct file *)FDT(t)->fds[fd];
}

int fd_install(struct task *t, struct file *f) {
    int fd;
    t = FDT(t);
    sched_lock();
    fd = 0;
    while (fd < FD_MAX) {
        if (!t->fds[fd]) {
            t->fds[fd] = (int)f;
            if (fd >= t->fdtop) t->fdtop = fd + 1;
            sched_unlock();
            return fd;
        }
        ++fd;
    }
    sched_unlock();
    return -1;
}

int fd_open_vnode(struct task *t, struct vnode *vn, int flags) {
    struct file *f;
    int fd;
    if (!(f = file_alloc(vn, flags))) return -1;
    if ((fd = fd_install(t, f)) < 0) { file_unref(f); return -1; }
    return fd;
}

// ---- a socketpair ----
//
// Two pipes, one each way (SYS_SOCKPAIR): end A reads P1 and writes P2, end
// B reads P2 and writes P1. Each end is one description, O_RDWR to
// vfs_fmay, that holds its own pipe as a reader holds it (refs alone) and
// its peer's as a writer does (refs and writers: f->wvn). So a pipe's
// readers and end of file need nothing new: B's last close is P1's last
// writer gone, and A reads end of file; A's last close is P2's reader gone,
// and B's writes say EPIPE. Reads are a pipe's, writes go to F_WVN (sys.c
// waits for room on it), poll looks at both (vfs_pollev). SP_SHUT drops the
// write side alone, shutdown(SHUT_WR)'s: the peer reads end of file, and
// this end still reads. A pipe of a pair is spair, which stat makes
// S_IFSOCK and /proc/N/fd socket:[N]. What a pipe does a pair does: 64 KB
// each way (PIPE_CAP), PIPE_ATOM whole, O_NONBLOCK's EAGAIN, FIONREAD.
// No names, no datagrams, no fds passed: libc's socketpair is AF_UNIX
// SOCK_STREAM alone (plan-socketpair).

// F's write side let go, under the lock: its peer's pipe held as a writer no more
static void lk_pairwgone(struct file *f) {
    struct vnode *w;
    w = f->wvn;
    f->wvn = 0;
    --w->writers;
    sched_wake = 1;
    if (!w->writers) sched_pipewake(w);      // its reader sees end of file
    vn_release(w);
}

// an end: a description reading R, writing W
static struct file *pair_end(struct vnode *r, struct vnode *w, int nb) {
    struct file *f;
    if (!(f = file_alloc(r, C4IX_O_RDONLY | nb))) return 0;
    sched_lock();
    f->flags = C4IX_O_RDWR | nb;
    f->wvn = w;
    ++w->refs;
    ++w->writers;
    sched_unlock();
    return f;
}

int vfs_sockpair(struct task *t, int *fds, int flags) {
    struct vnode *p1, *p2;
    struct file *a, *b;
    int fa, fb, nb;
    nb = flags & C4IX_O_NONBLOCK;
    if (!(p1 = vfs_pipe())) return -1;
    if (!(p2 = vfs_pipe())) { sched_lock(); ++p1->refs; vn_release(p1); sched_unlock(); return -1; }
    p1->spair = 1;
    p2->spair = 1;
    a = pair_end(p1, p2, nb);
    b = a ? pair_end(p2, p1, nb) : 0;
    if (!b) {
        if (a) file_unref(a);
        else { sched_lock(); ++p1->refs; vn_release(p1); sched_unlock(); }
        sched_lock(); ++p2->refs; vn_release(p2); sched_unlock();
        return -1;
    }
    if ((fa = fd_install(t, a)) < 0) { file_unref(a); file_unref(b); return -1; }
    if ((fb = fd_install(t, b)) < 0) { fd_close(t, fa); file_unref(b); return -1; }
    if (flags & C4IX_O_CLOEXEC) { FDT(t)->fdcloexec[fa] = 1; FDT(t)->fdcloexec[fb] = 1; }
    fds[0] = fa;
    fds[1] = fb;
    return 0;
}

// shutdown(SHUT_WR) of a pair's end: 0, or -1 for no pair's end. Shut
// already is no error, as on Linux
int vfs_sockshut(struct file *f) {
    if (!f->vn->spair) return -1;
    sched_lock();
    if (f->wvn) lk_pairwgone(f);
    sched_unlock();
    return 0;
}

// 1 if T has an fd free, else 0 (SYS_ACCEPT's, before it takes a connection)
int fd_room(struct task *t) {
    int fd;
    t = FDT(t);
    fd = 0;
    while (fd < FD_MAX && t->fds[fd]) ++fd;
    return fd < FD_MAX;
}

// socket S (net.c) as T's next fd, or -23 (ENFILE) with no vnode or
// description for it, -24 (EMFILE) with no fd free. Not given one, S is as
// it was, not closed: SYS_ACCEPT puts its connection back on the queue
int fd_open_sock(struct task *t, int s, int flags) {
    struct vnode *vn;
    struct file *f;
    int fd;
    if (!(vn = vfs_socket(s))) return 0 - 23;
    if (!(f = file_alloc(vn, flags))) {
        vn->host = 0 - 1;            // its going closes no socket
        sched_lock();
        ++vn->refs;
        vn_release(vn);
        sched_unlock();
        return 0 - 23;
    }
    if ((fd = fd_install(t, f)) < 0) {
        f->vn->host = 0 - 1;
        file_unref(f);
        return 0 - 24;
    }
    return fd;
}

int fd_close(struct task *t, int fd) {
    struct file *f;
    int r;
    t = FDT(t);
    sched_lock();
    if (!(f = fd_get(t, fd))) { sched_unlock(); return -1; }
    t->fds[fd] = 0;
    t->fdcloexec[fd] = 0;
    vfs_unlock_task(t, f->vn);   // its record locks on the file (F7: POSIX's any close)
    r = file_unref(f);      // -1: closed, but its disk could not take it
    sched_unlock();
    return r;
}

// Point newfd at oldfd's description: same flags, same position.
int fd_dup2(struct task *t, int oldfd, int newfd) {
    struct file *f;
    sched_lock();
    if (!(f = fd_get(t, oldfd))) { sched_unlock(); return -1; }
    if (newfd < 0 || newfd >= FD_MAX) { sched_unlock(); return -1; }
    if (oldfd == newfd) { sched_unlock(); return newfd; }
    if (t->fds[newfd]) fd_close(t, newfd);
    ++f->refs;
    t->fds[newfd] = (int)f;
    if (newfd >= t->fdtop) t->fdtop = newfd + 1;
    t->fdcloexec[newfd] = 0;          // a dup is inherited unless asked otherwise
    sched_unlock();
    return newfd;
}

// The same across two tasks: TO's newfd is FROM's oldfd's description
// (SYS_FDGIVE). Counted before what newfd was is closed, which may be it.
int fd_give(struct task *from, int oldfd, struct task *to, int newfd) {
    struct file *f;
    from = FDT(from);
    to = FDT(to);
    sched_lock();
    if (!(f = fd_get(from, oldfd)) || newfd < 0 || newfd >= FD_MAX) { sched_unlock(); return -1; }
    ++f->refs;
    if (to->fds[newfd]) fd_close(to, newfd);
    to->fds[newfd] = (int)f;
    if (newfd >= to->fdtop) to->fdtop = newfd + 1;
    to->fdcloexec[newfd] = 0;
    sched_unlock();
    return newfd;
}

// 0, 1 and 2, each for both, as a terminal's are on any Unix: a program may
// write its prompt to fd 0, or read its keys from fd 2
void fd_init_console(struct task *t) {
    fd_open_vnode(t, console, C4IX_O_RDWR);
    fd_open_vnode(t, console, C4IX_O_RDWR);
    fd_open_vnode(t, console, C4IX_O_RDWR);
}

// Inherit the parent's table -- descriptions are shared, not copied,
// so a redirected fd 1 stays redirected in the child. A descriptor the
// parent marked close-on-spawn (SYS_CLOEXEC) is left out: the desktop
// keeps its end of each terminal's pipes that way, so no shell holds the
// write end of its own stdin (it would never see end of file) or any
// other terminal's pipes.
void fd_clone(struct task *dst, struct task *src) {
    struct file *f;
    int fd;
    src = FDT(src);
    sched_lock();
    fd = 0;
    while (fd < FD_MAX) {
        if ((f = fd_get(src, fd)) && !src->fdcloexec[fd]) {
            ++f->refs;
            dst->fds[fd] = (int)f;
            dst->fdtop = fd + 1;
        }
        ++fd;
    }
    sched_unlock();
}

// vfork: the child has every descriptor the parent has, close-on-exec
// ones too, and with the same marks; its execve closes them.
void fd_clone_all(struct task *dst, struct task *src) {
    struct file *f;
    int fd;
    src = FDT(src);
    sched_lock();
    fd = 0;
    while (fd < FD_MAX) {
        if ((f = fd_get(src, fd))) {
            ++f->refs;
            dst->fds[fd] = (int)f;
            dst->fdtop = fd + 1;
            dst->fdcloexec[fd] = src->fdcloexec[fd];
        }
        ++fd;
    }
    sched_unlock();
}

void fd_close_on_exec(struct task *t) {
    int fd;
    t = FDT(t);
    sched_lock();
    fd = 0;
    while (fd < FD_MAX) {
        if (t->fds[fd] && t->fdcloexec[fd]) fd_close(t, fd);
        ++fd;
    }
    sched_unlock();
}

void fd_closeall(struct task *t) {
    int fd;
    if (t->tflags & TF_THREAD) return;    // its leader's, closed with the leader
    sched_lock();
    fd = 0;
    while (fd < FD_MAX) {
        if (t->fds[fd]) fd_close(t, fd);
        ++fd;
    }
    sched_unlock();
}
