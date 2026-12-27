// blk.c -- the machine's disks, as sectors (docs/c4ix-ext2.md 1): the
// window of registers at 0x540 that libjs/blk.js and c4pc's dev.c keep
// (c4pc: the PC's IDE disks; both: --disk FILE.img). Kernel mode's alone:
// a user task's IOPM has no bit for it. ext2.c keeps its filesystem here.
//
// A command moves up to 256 sectors between a disk and memory (the
// kernel's, physical), or 2048 (1 MB) where the disk's BLK_FLAGS has
// BLK_F_RUN (c4pc's dev.c, blk.js: plan-fastdisk D5; blk_run), and is done
// when the write that starts it returns.
//
// A device is a disk or a partition of one. Devices 0 to 7 are the disks
// (hd0 ... hd7), and 8 + 4 * D + P - 1 disk D's primary partition P, 1
// to 4 in its MBR (hdDpP: hd0p1 is 8, hd1p1 12). A partition's sectors
// are numbered from its own first, and nothing reaches past its last.
// The MBRs are read when a device is first asked about, and a disk's
// again after its sector 0 is written (blk_user: c4si.c partitions).

#include "c4ix.h"

enum {
    BLK_COUNT = 0x540, BLK_SEL = 0x544, BLK_SECTORS = 0x548, BLK_FLAGS = 0x54c,
    BLK_LBA = 0x550, BLK_NSECT = 0x554, BLK_ADDR = 0x558, BLK_CMD = 0x55c,
    BLK_RUN = 256, BLK_RUN_BIG = 2048, BLK_F_RUN = 256, BLK_DISKS = 8,
    BLK_F_DISCARD = 512, BLK_DRUN = 4194304, BLK_F_FLUSHWAIT = 1024,
    BLK_FW_NAP = 10000, BLK_FW_MAX = 60000
};

static int blk_lk[2];          // the registers: one command at a time, whichever CPU
static int blk_scanned;        // the MBRs read, of this many disks
static int blk_ndisks;
static int p_start[BLK_DISKS * 4];
static int p_len[BLK_DISKS * 4];      // 0: no such partition
static int p_type[BLK_DISKS * 4];
// each disk's commands since boot, for /proc/diskstats: reads and their
// sectors, writes and theirs (counted as they are done, or started where
// they do not wait)
static int bs_rd[BLK_DISKS], bs_wr[BLK_DISKS];
static long long bs_rs[BLK_DISKS], bs_ws[BLK_DISKS];
static void bs_count(int disk, int n, int write) {
    if (disk < 0 || disk >= BLK_DISKS) return;
    if (write) { ++bs_wr[disk]; bs_ws[disk] = bs_ws[disk] + n; }
    else { ++bs_rd[disk]; bs_rs[disk] = bs_rs[disk] + n; }
}

static int disk_count() {
    int n;
    // the machine asked again where the boot found no disks: c4pc offers
    // the window once a disk is handed over (its store's, DISK_EJECT)
    if (!host_has(C4IX_I_BLK) && !(__c4_info() & C4IX_I_BLK)) return 0;
    n = *(int *)BLK_COUNT;
    return n > BLK_DISKS ? BLK_DISKS : n;
}
static int disk_reg(int disk, int reg) {
    int v;
    klock_take(blk_lk);
    *(int *)BLK_SEL = disk;
    v = *(int *)reg;
    klock_drop(blk_lk);
    return v;
}
// DISK's sectors. A sector number is a signed 32-bit int here (and the
// machine's register an i32 at either word), so a disk of 2^31 sectors or
// more, past 1 TB, reads as negative: its first 2^31 - 1 are used, and
// the boot says so (blk_banner). c4pc's disks reach 2 TB (LBA48, u32).
static int disk_sectors(int disk) {
    int v;
    v = disk_reg(disk, BLK_SECTORS);
    if (v < 0 || v > 0x7FFFFFFF) v = 0x7FFFFFFF;
    return v;
}
// N sectors at LBA of DISK, into BUF (CMD 1) or from it (CMD 2): 0, or -1
// the sectors a command may move on DISK: 256, or 2048 where its machine
// says it takes them (BLK_F_RUN), asked once
static int d_run[BLK_DISKS];
static int disk_run(int disk) {
    if (disk < 0 || disk >= BLK_DISKS) return BLK_RUN;
    if (!d_run[disk]) d_run[disk] = (disk_reg(disk, BLK_FLAGS) & BLK_F_RUN) ? BLK_RUN_BIG : BLK_RUN;
    return d_run[disk];
}
static int disk_io(int disk, int lba, int n, char *buf, int cmd) {
    int k, r, most;
    r = 0;
    most = disk_run(disk);
    while (n > 0 && !r) {
        k = n;
        if (k > most) k = most;
        klock_take(blk_lk);
        *(int *)BLK_SEL = disk;
        *(int *)BLK_LBA = lba;
        *(int *)BLK_NSECT = k;
        *(int *)BLK_ADDR = (int)buf;
        *(int *)BLK_CMD = cmd;
        r = *(int *)BLK_CMD;
        if (!r && (cmd == 1 || cmd == 2)) bs_count(disk, k, cmd == 2);    // each command (/proc/diskstats)
        klock_drop(blk_lk);
        lba = lba + k;
        n = n - k;
        buf = buf + k * 512;
    }
    return r ? 0 - 1 : 0;
}

static int le32(char *p) { return (p[0] & 255) | (p[1] & 255) << 8 | (p[2] & 255) << 16 | (p[3] & 255) << 24; }

// disk D's partitions, from its MBR: the four primaries (an extended
// one's logical partitions are not read, nor a GPT's)
static void blk_scan(int d) {
    char *mbr, *e;
    int p, s, n, size, ty;
    p = 0;
    while (p < 4) { p_len[d * 4 + p] = 0; ++p; }
    size = disk_sectors(d);
    if (!(mbr = malloc(512))) return;
    if (disk_io(d, 0, 1, mbr, 1) == 0 && (mbr[510] & 255) == 0x55 && (mbr[511] & 255) == 0xAA) {
        p = 0;
        while (p < 4) {
            e = mbr + 446 + p * 16;
            ty = e[4] & 255;
            s = le32(e + 8);
            n = le32(e + 12);
            // a type, not an extended one (5, 15) nor a GPT's guard (0xEE),
            // and inside the disk
            if (ty && ty != 5 && ty != 15 && ty != 0xEE && s > 0 && n > 0 && s + n > s && s + n <= size) {
                p_start[d * 4 + p] = s; p_len[d * 4 + p] = n; p_type[d * 4 + p] = ty;
            }
            ++p;
        }
    }
    free(mbr);
}
static void blk_scan_all() {
    int d, n;
    // again where the disks are more than when they were read: one handed
    // over (c4pc's store's, to install onto: DISK_EJECT)
    n = disk_count();
    if (blk_scanned && n == blk_ndisks) return;
    blk_scanned = 1;
    blk_ndisks = n;
    d = 0;
    while (d < n) { blk_scan(d); ++d; }
}

// a device's disk, and its partition's slot (-1: the whole disk); 0 if ID is a device
static int dev_split(int id, int *disk, int *slot) {
    if (id < 0) return 0 - 1;
    if (id < BLK_DISKS) { *disk = id; *slot = 0 - 1; if (id >= disk_count()) return 0 - 1; blk_scan_all(); return 0; }
    if (id >= BLK_DISKS + BLK_DISKS * 4) return 0 - 1;
    *disk = (id - BLK_DISKS) / 4;
    *slot = id - BLK_DISKS;
    if (*disk >= disk_count()) return 0 - 1;
    blk_scan_all();
    return p_len[*slot] > 0 ? 0 : 0 - 1;
}

int blk_count() { return disk_count(); }
// the sectors one command may move on device ID's disk (ext2.c's runs, SYS_BLKIO)
int blk_run(int id) {
    int d, s;
    if (dev_split(id, &d, &s) < 0) return BLK_RUN;
    return disk_run(d);
}
int blk_part(int disk, int p) { return BLK_DISKS + disk * 4 + p - 1; }
int blk_valid(int id) { int d, s; return dev_split(id, &d, &s) == 0; }
int blk_disk(int id) { int d, s; return dev_split(id, &d, &s) == 0 ? d : 0 - 1; }
int blk_sectors(int id) {
    int d, s;
    if (dev_split(id, &d, &s) < 0) return 0;
    return s < 0 ? disk_sectors(d) : p_len[s];
}
int blk_start(int id) {
    int d, s;
    if (dev_split(id, &d, &s) < 0 || s < 0) return 0;
    return p_start[s];
}
int blk_flags(int id) {
    int d, s;
    if (dev_split(id, &d, &s) < 0) return 0;
    return disk_reg(d, BLK_FLAGS);
}
int blk_type(int id) {
    int d, s;
    if (dev_split(id, &d, &s) < 0 || s < 0) return 0;
    return p_type[s];
}
// ID's name into OUT (8 bytes): hd0, hd0p1
char *blk_name(int id, char *out) {
    int d, p;
    if (id < BLK_DISKS) { d = id; p = 0; }
    else { d = (id - BLK_DISKS) / 4; p = (id - BLK_DISKS) % 4 + 1; }
    out[0] = 'h'; out[1] = 'd'; out[2] = '0' + d % 10;
    if (p) { out[3] = 'p'; out[4] = '0' + p; out[5] = 0; }
    else out[3] = 0;
    return out;
}
static int blk_io(int id, int lba, int n, char *buf, int cmd) {
    int d, s, len;
    if (dev_split(id, &d, &s) < 0 || n < 0 || lba < 0) return 0 - 1;
    if (s < 0) return disk_io(d, lba, n, buf, cmd);
    len = p_len[s];
    if (lba + n > len || lba + n < lba) return 0 - 1;    // a partition's writes never leave it
    return disk_io(d, p_start[s] + lba, n, buf, cmd);
}
// ---- discard (plan-trim; c4pc's dev.c BLK_CMD 4) ----
// N sectors at LBA of device ID no longer needed: a sparse guest image
// gives them back to VM 0's disk. Only where the disk's BLK_FLAGS has
// BLK_F_DISCARD (asked once a disk, as d_run): elsewhere nothing is sent
// and it is 0 -- a discard is advice. Commands of BLK_DRUN sectors (2 GB)
// at most. A partition's never leave it. Ordered as every command that
// waits is: the machine finishes what was queued before it first (dev.c's
// blk_take), and a write sent after it is after it. 0, or -1
static int d_disc[BLK_DISKS];          // 0 not asked, 1 it can, 2 it cannot
int blk_can_discard(int id) {
    int d, s;
    if (dev_split(id, &d, &s) < 0) return 0;
    if (!d_disc[d]) d_disc[d] = (disk_reg(d, BLK_FLAGS) & BLK_F_DISCARD) ? 1 : 2;
    return d_disc[d] == 1;
}
int blk_discard(int id, int lba, int n) {
    int d, s, k, r, len;
    if (n <= 0) return 0;
    if (dev_split(id, &d, &s) < 0 || lba < 0 || lba + n < lba) return 0 - 1;
    if (!blk_can_discard(id)) return 0;
    if (s >= 0) {
        len = p_len[s];
        if (lba + n > len) return 0 - 1;
        lba = p_start[s] + lba;
    } else if (lba + n > disk_sectors(d)) return 0 - 1;
    r = 0;
    while (n > 0 && !r) {
        k = n;
        if (k > BLK_DRUN) k = BLK_DRUN;
        klock_take(blk_lk);
        *(int *)BLK_SEL = d;
        *(int *)BLK_LBA = lba;
        *(int *)BLK_NSECT = k;
        *(int *)BLK_CMD = 4;
        r = *(int *)BLK_CMD;
        klock_drop(blk_lk);
        lba = lba + k;
        n = n - k;
    }
    return r ? 0 - 1 : 0;
}

int blk_read(int id, int lba, int n, char *buf) { return blk_io(id, lba, n, buf, 1); }
int blk_write(int id, int lba, int n, char *buf) { return blk_io(id, lba, n, buf, 2); }
// A disk's flush. Where its BLK_FLAGS has BLK_F_FLUSHWAIT (a sparse image
// of c4pc's hypervisor: plan-spflush fix 4) the flush may answer "not yet"
// (BLK_CMD 11: 1) -- what it was told it wrote is not all on the PC's disk
// yet: asked again every BLK_FW_NAP us, the CPU napping, for BLK_FW_MAX ms
// at most, and then -1: the sync that asked says it failed (EIO), rather
// than that the writes are safe. Nothing held is dropped by that: the
// machine keeps it and writes it when it can. Elsewhere BLK_CMD 3, as
// before. 0, or -1
static int d_fw[BLK_DISKS];            // 0 not asked, 1 BLK_F_FLUSHWAIT, 2 not
static int d_fwgave[BLK_DISKS];        // when a flush last gave up (__time), 0 never
int blk_flush(int id) {
    int r, d, s, t0, said;
    char nm[8];
    if (dev_split(id, &d, &s) < 0) return 0 - 1;
    if (!d_fw[d]) d_fw[d] = (disk_reg(d, BLK_FLAGS) & BLK_F_FLUSHWAIT) ? 1 : 2;
    t0 = __time(); said = 0;
    while (1) {
        klock_take(blk_lk);
        *(int *)BLK_SEL = d;
        *(int *)BLK_CMD = d_fw[d] == 1 ? 11 : 3;
        r = *(int *)BLK_CMD;
        klock_drop(blk_lk);
        if (r != 1) { d_fwgave[d] = 0; return r ? 0 - 1 : 0; }
        // gave up a moment ago (one sync flushes a disk more than once: its
        // file system's, then every disk's): fails at once, not another wait
        if (d_fwgave[d] && __time() - d_fwgave[d] < 2000 && __time() >= d_fwgave[d]) return 0 - 1;
        if (__time() - t0 >= BLK_FW_MAX || __time() < t0) {
            klog("blk: %s: its flush not done in %d s: the sync fails; what it wrote is kept, and written when it can be\n", blk_name(d, nm), BLK_FW_MAX / 1000);
            d_fwgave[d] = __time(); if (!d_fwgave[d]) d_fwgave[d] = 1;
            return 0 - 1;
        }
        if (!said && __time() - t0 >= 5000) { said = 1; klog("blk: %s: its flush waits on the machine's host\n", blk_name(d, nm)); }
        __c4_usleep(BLK_FW_NAP);
    }
}

// ---- commands that do not wait (c4pc: dev.c's queue) ----
//
// A command in one of BLK_ASLOTS slots (BLK_CMD 0x100 | S << 4 | 1 to
// read, 2 to write) is the kernel's to forget as the write that starts it
// returns: the PC's disk moves the sectors by DMA meanwhile, and this CPU
// and the kernel's lock go on with the rest -- where a command that waits
// polled the disk to its end, with the lock held, a quarter of vm
// mkdisk's processor. A write's sectors are copied as it starts, so its
// buffer is free again at once; a read's are in its buffer once a look
// (BLK_CMD 6, or 7, which waits first) finds its slot no longer busy.
// Every other command waits for them all (c4pc does them in order). The
// slots are the kernel's to hand out, a_owner the task each is for. A file,
// a guest's disk: done as it starts, and the same calls serve. A machine
// without them (libjs): 8 refused, blk_async 0, and the plain ways.
// Eight slots (plan-fastdisk D5): a write's steps keep eight of theirs in
// flight, which c4pc's queue makes one command where they go on from each
// other; a machine of before has four, and refuses the rest (the plain way).
enum { BLK_ASLOTS = 8, A_FREE = 0, A_BUSY = 1, A_DONE = 2, A_FAILED = 3 };
static int a_on;                // 0 not asked yet, 1 the machine has them, -1 not
static int a_state[BLK_ASLOTS];
static int a_owner[BLK_ASLOTS];
static int a_busy;              // the busy slots, a bit each

// the busy ones looked at (WAIT: once none is), those done made A_DONE or
// A_FAILED. Under blk_lk
static void a_look(int wait) {
    int r, s;
    if (!a_busy) return;
    *(int *)BLK_CMD = wait ? 7 : 6;
    r = *(int *)BLK_CMD;
    if (r < 0) return;
    s = 0;
    while (s < BLK_ASLOTS) {
        if ((a_busy >> s & 1) && !(r >> s & 1)) {
            a_state[s] = (r >> (8 + s) & 1) ? A_FAILED : A_DONE;
            a_busy = a_busy & ~(1 << s);
        }
        ++s;
    }
}
int blk_async() {
    int r;
    if (a_on) return a_on > 0;
    if (!disk_count()) return 0;          // asked again once there are disks
    klock_take(blk_lk);
    *(int *)BLK_CMD = 8;                  // what a kernel before this one left: dropped
    r = *(int *)BLK_CMD;
    klock_drop(blk_lk);
    a_on = r == 0 ? 1 : 0 - 1;
    return a_on > 0;
}
int blk_astart(int id, int lba, int n, char *buf, int write, int max) {
    int d, s, k, i, mine, me, r;
    if (a_on <= 0 && !blk_async()) return 0 - 1;
    if (n < 1 || lba < 0 || dev_split(id, &d, &s) < 0 || n > disk_run(d)) return 0 - 1;
    if (s >= 0) {
        if (lba + n > p_len[s] || lba + n < lba) return 0 - 1;    // a partition's never leave it
        lba = p_start[s] + lba;
    }
    me = (int)sched_current();
    r = 0 - 1;
    klock_take(blk_lk);
    k = 0 - 1;
    mine = 0;
    i = 0;
    while (i < BLK_ASLOTS) {
        if (a_state[i] == A_FREE) { if (k < 0) k = i; }
        else if (a_owner[i] == me) ++mine;
        ++i;
    }
    if (k >= 0 && mine < max) {
        *(int *)BLK_SEL = d;
        *(int *)BLK_LBA = lba;
        *(int *)BLK_NSECT = n;
        *(int *)BLK_ADDR = (int)buf;
        *(int *)BLK_CMD = 0x100 | k << 4 | (write ? 2 : 1);
        if (*(int *)BLK_CMD == 0) {
            a_state[k] = A_BUSY;
            a_owner[k] = me;
            a_busy = a_busy | 1 << k;
            r = k;
            bs_count(d, n, write);
        }
    }
    klock_drop(blk_lk);
    return r;
}
int blk_adone(int s, int wait) {
    int st;
    klock_take(blk_lk);
    if (a_state[s] == A_BUSY) a_look(wait);
    st = a_state[s];
    if (st != A_BUSY) { a_state[s] = A_FREE; a_owner[s] = 0; }
    klock_drop(blk_lk);
    if (st == A_BUSY) return 0;
    return st == A_DONE ? 1 : 0 - 1;
}
int blk_aheld(int t, int wait, int *failed) {
    int i, n;
    *failed = 0;
    if (a_on <= 0) return 0;
    klock_take(blk_lk);
    n = 0;
    i = 0;
    while (i < BLK_ASLOTS) { if (a_state[i] == A_BUSY && a_owner[i] == t) n = 1; ++i; }
    if (n) a_look(wait);
    n = 0;
    i = 0;
    while (i < BLK_ASLOTS) {
        if (a_state[i] != A_FREE && a_owner[i] == t) {
            if (a_state[i] == A_BUSY) ++n;
            else {
                if (a_state[i] == A_FAILED) *failed = 1;
                a_state[i] = A_FREE;
                a_owner[i] = 0;
            }
        }
        ++i;
    }
    klock_drop(blk_lk);
    return n;
}

// SYS_BLKIO: COUNT sectors at LBA of device ID to or from a user task's
// BUF (c4si.c: the MBR, the boot loader, the boot partition's files),
// through the kernel's own buffer, since a user task's address is not
// memory's. A whole disk's sector 0 written reads its partitions again,
// and is flushed to the disk at once; the rest when SYS_SYNC asks
// (vfs_sync: a disk's flush is an emulator's fdatasync, which after every
// 32 KB of install's 160 MB made it crawl). The caller checked BUF. 0, or -1
int blk_user(int id, int lba, int count, char *buf, int write) {
    char *k;
    int r, d;
    if (count < 1 || count > blk_run(id)) return 0 - 1;
    if (!(k = malloc(count * 512))) return 0 - 1;
    if (write) {
        memcpy(k, buf, count * 512);
        r = blk_write(id, lba, count, k);
        if (!r && id < BLK_DISKS && lba == 0) { blk_flush(id); blk_scan_all(); d = id; blk_scan(d); }
    } else {
        r = blk_read(id, lba, count, k);
        if (!r) memcpy(buf, k, count * 512);
    }
    free(k);
    return r;
}

// the machine's merged writes' count WHICH (0 commands, 1 the writes in
// them, 2 those that failed: c4pc's BLK_CMD 10), or -1 where it has none
static int blk_merged(int which) {
    int v;
    klock_take(blk_lk);
    *(int *)BLK_NSECT = which;
    *(int *)BLK_CMD = 10;
    v = *(int *)BLK_CMD;
    klock_drop(blk_lk);
    return v;
}
// S into P, its 0 left off: its length
static int bs_put(char *p, char *s) {
    int i;
    i = 0;
    while (s[i]) { p[i] = s[i]; ++i; }
    return i;
}
// /proc/diskstats (c4ix.h): a disk a line
static int bs_dec(char *p, long long v) {
    char d[24];
    int n, i;
    n = 0;
    d[n++] = '0' + (int)(v % 10); v = v / 10;
    while (v) { d[n++] = '0' + (int)(v % 10); v = v / 10; }
    i = 0;
    while (n) p[i++] = d[--n];
    return i;
}
int blk_stat_text(char *p) {
    int n, d, c, k, rd[BLK_DISKS], wr[BLK_DISKS];
    long long rs[BLK_DISKS], ws[BLK_DISKS];
    char nm[8];
    c = disk_count();
    klock_take(blk_lk);
    d = 0;
    while (d < c) { rd[d] = bs_rd[d]; wr[d] = bs_wr[d]; rs[d] = bs_rs[d]; ws[d] = bs_ws[d]; ++d; }
    klock_drop(blk_lk);
    n = 0;
    d = 0;
    while (d < c) {
        blk_name(d, nm);
        k = 0;
        while (nm[k]) p[n++] = nm[k++];
        p[n++] = ' ';
        n = n + bs_dec(p + n, (long long)rd[d]);
        p[n++] = ' ';
        n = n + bs_dec(p + n, rs[d]);
        p[n++] = ' ';
        n = n + bs_dec(p + n, (long long)wr[d]);
        p[n++] = ' ';
        n = n + bs_dec(p + n, ws[d]);
        p[n++] = '
';
        ++d;
    }
    // the machine's merged writes, where it has them (c4pc's BLK_CMD 10):
    // "merged COMMANDS WRITES FAILED"
    if (c && (k = blk_merged(0)) >= 0) {
        n = n + bs_put(p + n, "merged ");
        n = n + bs_dec(p + n, (long long)k);
        p[n++] = ' ';
        n = n + bs_dec(p + n, (long long)blk_merged(1));
        p[n++] = ' ';
        n = n + bs_dec(p + n, (long long)blk_merged(2));
        p[n++] = '\n';
    }
    // ... and its commands in flight together (NCQ): "ncq BESIDE MOST
    // OVERLAPS ERRORS REDONE" (started beside others, the most at once,
    // ones on a sector another in flight had: 0, the disk's queue errors,
    // the commands done again after them)
    if (c && (k = blk_merged(3)) >= 0) {
        n = n + bs_put(p + n, "ncq ");
        n = n + bs_dec(p + n, (long long)k);
        p[n++] = ' ';
        n = n + bs_dec(p + n, (long long)blk_merged(4));
        p[n++] = ' ';
        n = n + bs_dec(p + n, (long long)blk_merged(5));
        p[n++] = ' ';
        n = n + bs_dec(p + n, (long long)blk_merged(6));
        p[n++] = ' ';
        n = n + bs_dec(p + n, (long long)blk_merged(7));
        p[n++] = '\n';
    }
    p[n] = 0;
    return n;
}

// what DISK is, as the machine says (c4pc's BLK_CMD 9: ata.c's "primary
// master, QEMU HARDDISK"), into OUT (MAX bytes, with its 0): its length,
// 0 where it says nothing (libjs's disks), -1 where there is no such disk
static char blk_what[64];             // the machine writes here: the kernel's own memory
int blk_model(int disk, char *out, int max) {
    int r, k;
    if (max < 1) return 0 - 1;
    out[0] = 0;
    if (disk < 0 || disk >= disk_count()) return 0 - 1;
    klock_take(blk_lk);
    blk_what[0] = 0;
    *(int *)BLK_SEL = disk;
    *(int *)BLK_NSECT = 64;
    *(int *)BLK_ADDR = (int)blk_what;
    *(int *)BLK_CMD = 9;
    r = *(int *)BLK_CMD;
    k = 0;
    if (r > 0) while (k < max - 1 && k < 63 && blk_what[k]) { out[k] = blk_what[k]; ++k; }
    out[k] = 0;
    klock_drop(blk_lk);
    return k;
}

// the boot's account: each disk, and its partitions, a line
void blk_banner() {
    char nm[8], what[64];
    int d, p, n, id;
    n = disk_count();
    d = 0;
    while (d < n) {
        if (blk_model(d, what, 64) > 0) klog("blk: %s: %d MB%s, %s\n", blk_name(d, nm), blk_sectors(d) / 2048, (blk_flags(d) & 1) ? ", read-only" : "", what);
        else klog("blk: %s: %d MB%s\n", blk_name(d, nm), blk_sectors(d) / 2048, (blk_flags(d) & 1) ? ", read-only" : "");
        if (disk_reg(d, BLK_SECTORS) < 0 || disk_reg(d, BLK_SECTORS) > 0x7FFFFFFF)
            klog("blk: %s: bigger than 1 TB: only its first 1 TB is used\n", blk_name(d, nm));
        p = 1;
        while (p <= 4) {
            id = blk_part(d, p);
            if (blk_valid(id)) klog("blk:   %s: %d MB, type 0x%x\n", blk_name(id, nm), blk_sectors(id) / 2048, blk_type(id));
            ++p;
        }
        ++d;
    }
}

// ID's name, in a buffer of its own (a log line's: the next call's too)
char *blk_nm(int id) {
    static char nm[8];
    return blk_name(id, nm);
}
// a device by its name, hdD or hdDpP: its number, or -1
// a hex digit's value, -1 if C is none
static int bp_hex(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 0 - 1;
}
// the partition whose ext2 is S's: "UUID=" and its 32 hex digits (dashes
// anywhere), or "LABEL=" and its name (16 bytes at most): the first, in the
// disks' order, of type 0x83; -1 if none. An installed disk's menu names
// its root so (c4si.c), and boots whichever number the disk has
static char bp_sb[512];                // the kernel's own: the machine reads into it
static int blk_find_fs(char *s) {
    char want[16];
    int byuuid, n, i, k, d, p, id, hi, lo, c;
    byuuid = s[0] == 'U';
    s = s + (byuuid ? 5 : 6);
    if (byuuid) {
        k = 0;
        while (*s && k < 16) {
            if (*s == '-') { ++s; continue; }
            hi = bp_hex(s[0]); lo = s[1] ? bp_hex(s[1]) : 0 - 1;
            if (hi < 0 || lo < 0) return 0 - 1;
            want[k++] = hi * 16 + lo;
            s = s + 2;
        }
        if (k != 16 || *s) return 0 - 1;
    } else {
        k = 0;
        while (s[k] && k < 16) { want[k] = s[k]; ++k; }
        if (s[k] || !k) return 0 - 1;
        while (k < 16) want[k++] = 0;
    }
    n = disk_count();
    d = 0;
    while (d < n) {
        p = 1;
        while (p <= 4) {
            id = blk_part(d, p);
            ++p;
            if (!blk_valid(id) || blk_type(id) != 0x83) continue;
            if (blk_read(id, 2, 1, bp_sb) < 0) continue;
            if ((bp_sb[56] & 255) != 0x53 || (bp_sb[57] & 255) != 0xEF) continue;
            c = byuuid ? 104 : 120;
            i = 0;
            while (i < 16 && (bp_sb[c + i] & 255) == (want[i] & 255)) ++i;
            if (i == 16) return id;
        }
        ++d;
    }
    return 0 - 1;
}

int blk_parse(char *s) {
    int d, p;
    if ((s[0] == 'U' && s[1] == 'U' && s[2] == 'I' && s[3] == 'D' && s[4] == '=') ||
        (s[0] == 'L' && s[1] == 'A' && s[2] == 'B' && s[3] == 'E' && s[4] == 'L' && s[5] == '='))
        return blk_find_fs(s);
    if (s[0] != 'h' || s[1] != 'd' || s[2] < '0' || s[2] > '7') return 0 - 1;
    d = s[2] - '0';
    if (!s[3]) return d;
    if (s[3] != 'p' || s[4] < '1' || s[4] > '4' || s[5]) return 0 - 1;
    p = s[4] - '0';
    return blk_part(d, p);
}
