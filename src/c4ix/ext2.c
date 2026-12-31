// ext2.c -- the second extended filesystem, on a block device (blk.c):
// C4IX's own files on a disk, written as they change (docs/c4ix-ext2.md
// 2). Revision 1 as `mke2fs -t ext2` makes it: blocks of 1, 2 or 4 KB,
// block groups with their bitmaps and inode tables, direct, single,
// double and triple indirect blocks, linear directories (an htree's
// index is dropped where a directory changes, as Linux does on a kernel
// without it: its blocks are still a linear directory), fast and slow
// symlinks (read, and made: ext2_symlink). No journal (ext3), no extents (ext4): a disk
// with an incompatible feature is refused; with a read-only-compatible
// one this does not know, it mounts read-only. Extended attributes in a
// block of their own (i_file_acl: Linux's, and what mke2fs -d copies from
// the files it is given, an NFS share's system.nfs4_acl among them) are
// kept as they are, not read; when their inode goes, the block goes too,
// or its count of the inodes sharing it drops (ea_drop).
//
// Every change goes to the disk within E2_COMMIT_MS of the operation that
// made it (ext2_commit, which the VFS calls after each, waits that long so
// that the operations of a moment write their blocks once): a file's own
// blocks first, as they are written, then the bitmaps, then the rest of
// the metadata, so a block or inode is marked used before anything on the
// disk points at it. Blocks of metadata (bitmaps, inode tables,
// directories, indirect blocks) go through a small cache, kept until the
// commit (or until the cache needs the room): a 64 KB write that made 16
// blocks once wrote the bitmap, the group descriptors and the indirect
// block 16 times each, and now writes each once. The group descriptors
// are written at the commit after their counts change; the superblock's
// counts at most once a second, and at sync and unmount (e2fsck puts
// them right from the bitmaps), and it is marked not clean while
// mounted, so that a disk a machine stopped with gets e2fsck's look. A
// file's own blocks are read and written straight between the disk and
// the caller's buffer, a run of adjacent ones at a time.
//
// The VFS (vfs.c) keeps the tree: a mounted directory's vnodes carry
// their filesystem and inode number, and call here to list, read, write
// back, make and remove. Everything here runs under the VFS's lock.

#include "c4ix.h"

enum {
    E2_MAGIC = 0xEF53, E2_ROOT = 2, E2_NDIR = 12, E2_MAXFS = 4, E2_CACHE = 48,
    E2_RUN_BYTES = 1048576,    // a run's most: a block device command's (blk_run's 2048 sectors; 256 on an older machine)
    E2_INCOMPAT_FILETYPE = 2, E2_INCOMPAT_KNOWN = 2,
    E2_RO_SPARSE = 1, E2_RO_LARGE = 2, E2_RO_BTREE = 4, E2_RO_KNOWN = 7,
    E2_COMPAT_JOURNAL = 4,
    E2_INDEX_FL = 0x1000,
    S_IFMT = 0xF000, S_IFDIR = 0x4000, S_IFREG = 0x8000, S_IFLNK = 0xA000, S_IFIFO = 0x1000
};

struct e2fs {
    int dev, ro;
    int bsize, spb, ppb;       // block bytes, sectors a block, block numbers a block
    int blocks, inodes, first_data, bpg, ipg, ngroups, isize, first_ino;
    int gdt_blocks;            // blocks of group descriptors after the superblock
    int filetype;              // directory entries carry a file type
    int sparse;                // superblock backups only in groups 0, 1 and powers of 3, 5, 7
    int base_time;             // the clock: the superblock's last write, plus uptime
    char *sb;                  // the superblock, 1024 bytes
    char *gdt;                 // the group descriptors, 32 bytes each
    int sb_dirty;
    int sb_when;               // __time() of the superblock's last write
    int hint;                  // the block after the one balloc made last: where it looks first
    char *gd_dirty;            // a flag a block of group descriptors: written at the commit
    int used;
    // the blocks freed since the commit, to give back (plan-trim): runs of
    // first block and count, 0 where its disk takes no discards
    int *trim; int ntrim, trim_lost, trim_off;
    int owed;                  // a commit waits for ext2_commit_due (ext2_commit)
    int commit_now;            // ... or goes at once: the blocks freed meanwhile overflowed
};
static struct e2fs e2_mounts[E2_MAXFS];

// the cache of metadata blocks: (fs, block) -> bytes, the oldest reused
static struct e2fs *c_fs[E2_CACHE];
static int c_blk[E2_CACHE];
static int c_age[E2_CACHE];
static char *c_data[E2_CACHE];
static int c_size[E2_CACHE];   // the bytes c_data holds: a block of the biggest size it was used for
static int c_dirty[E2_CACHE];  // changed since the disk had it: written at the commit
static int c_clock;

// A commit waits E2_COMMIT_MS (plan-editors-speed, item 3), so that what
// the operations of a moment change goes to the disk once: mc closing its
// viewer is 15 calls (a file written to a temporary name and renamed, modes
// set, a lock made and removed), and each committed was 50 writes of the
// same few bitmap, inode and directory blocks, every one a polled command
// on a Hyper-V disk. ext2_commit_due is when: the idle loop naps to it and
// each syscall looks (sched.c, sys.c, vfs_e2_tick). sync, fsync, an unmount,
// the write-behind's runs and a punch commit at once (ext2_commit_now), and
// the disk between two commits is the last commit's, whole.
// A block freed meanwhile is not made again until the commit: a file's own
// blocks are written straight to the disk, and the names and inode the disk
// still has could point at it. Past E2_FREED of them, the next commit goes
// at once.
enum { E2_COMMIT_MS = 250, E2_FREED = 128, E2_RUNBLKS = 16 };
int ext2_commit_due;            // the ms by which a waiting commit is made; 0 none waits
static struct e2fs *fr_fs[E2_FREED];
static int fr_blk[E2_FREED];
static int nfreed;
static void freed_note(struct e2fs *fs, int b) {
    if (nfreed < E2_FREED) { fr_fs[nfreed] = fs; fr_blk[nfreed] = b; ++nfreed; }
    else fs->commit_now = 1;
}
static int freed_has(struct e2fs *fs, int b) {
    int i;
    i = 0;
    while (i < nfreed) { if (fr_blk[i] == b && fr_fs[i] == fs) return 1; ++i; }
    return 0;
}
static void freed_clear(struct e2fs *fs) {
    int i, j;
    i = 0; j = 0;
    while (i < nfreed) {
        if (fr_fs[i] != fs) { fr_fs[j] = fr_fs[i]; fr_blk[j] = fr_blk[i]; ++j; }
        ++i;
    }
    nfreed = j;
}

// the two slots last found, looked at before the rest: a file being
// written goes between its indirect block and the bitmap, block after
// block, and a walk of all 48 slots for each (bget, then bput) was most
// of what ext2_pwrite cost the machine, some 10K cycles a 4 KB block
static int c_hit0, c_hit1;
static int c_find(struct e2fs *fs, int b) {
    int i;
    if (c_fs[c_hit0] == fs && c_blk[c_hit0] == b) return c_hit0;
    if (c_fs[c_hit1] == fs && c_blk[c_hit1] == b) { i = c_hit1; c_hit1 = c_hit0; c_hit0 = i; return i; }
    return 0 - 1;
}
static void c_saw(int i) { if (i != c_hit0) { c_hit1 = c_hit0; c_hit0 = i; } }

static int rd16(char *p) { return (p[0] & 255) | (p[1] & 255) << 8; }
static int rd32(char *p) { return (p[0] & 255) | (p[1] & 255) << 8 | (p[2] & 255) << 16 | (p[3] & 255) << 24; }
static void wr16(char *p, int v) { p[0] = v; p[1] = v >> 8; }
static void wr32(char *p, int v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

// the date (sys.c k_wall), where the machine has one; else the disk's own
// last time carried on by the time since the mount
static int e2_now(struct e2fs *fs) {
    int ms, s;
    if ((s = k_wall(&ms))) return s;
    return fs->base_time + __time() / 1000;
}
static int e2_cmp(char *a, char *b) {
    while (*a && *a == *b) { ++a; ++b; }
    return (*a & 255) - (*b & 255);
}

// ---- blocks ----

static int bread_to(struct e2fs *fs, int b, int n, char *buf) {
    return blk_read(fs->dev, b * fs->spb, n * fs->spb, buf);
}
static int bwrite_from(struct e2fs *fs, int b, int n, char *buf) {
    if (fs->ro) return 0 - 1;
    return blk_write(fs->dev, b * fs->spb, n * fs->spb, buf);
}
// the bytes of a run on FS's disk at most, in whole blocks: one command's
// there (blk_run: 1 MB, or 128 KB on a machine of before), to E2_RUN_BYTES
static int e2_run(struct e2fs *fs) {
    int n;
    n = blk_run(fs->dev) * 512;
    if (n > E2_RUN_BYTES) n = E2_RUN_BYTES;
    n = n / fs->bsize * fs->bsize;
    return n < fs->bsize ? fs->bsize : n;
}
static int is_bitmap(struct e2fs *fs, int b);
// FS's changed bitmaps written: before any other block of it is, so that
// the disk never has a block or inode in use that its bitmap calls free
static void flush_bitmaps(struct e2fs *fs) {
    int i;
    i = 0;
    while (i < E2_CACHE) {
        if (c_fs[i] == fs && c_dirty[i] && is_bitmap(fs, c_blk[i]) && bwrite_from(fs, c_blk[i], 1, c_data[i]) >= 0) c_dirty[i] = 0;
        ++i;
    }
}
// cache slot I made free for another block: what it holds written first
// if it changed (bitmaps before anything else). 1, or 0 if the disk refused it
static int evict(int i) {
    if (c_fs[i] && c_dirty[i]) {
        if (!is_bitmap(c_fs[i], c_blk[i])) flush_bitmaps(c_fs[i]);
        if (bwrite_from(c_fs[i], c_blk[i], 1, c_data[i]) < 0) return 0;
        c_dirty[i] = 0;
    }
    return 1;
}
// block B's bytes, cached; 0 if it cannot be read
static char *bget(struct e2fs *fs, int b) {
    int i, old, clean;
    ++c_clock;
    if ((i = c_find(fs, b)) >= 0) { c_age[i] = c_clock; return c_data[i]; }
    old = 0; clean = 0 - 1;
    i = 0;
    while (i < E2_CACHE) {
        if (c_fs[i] == fs && c_blk[i] == b) { c_age[i] = c_clock; c_saw(i); return c_data[i]; }
        if (c_age[i] < c_age[old]) old = i;
        // a clean slot rather than a changed one: a commit that waits
        // keeps its blocks to write them once
        if (!(c_fs[i] && c_dirty[i]) && (clean < 0 || c_age[i] < c_age[clean])) clean = i;
        ++i;
    }
    if (clean >= 0) old = clean;
    if (!evict(old)) return 0;
    // a buffer too small for this filesystem's blocks (one an unmounted
    // disk of smaller blocks left) is made again
    if (c_data[old] && c_size[old] < fs->bsize) { free(c_data[old]); c_data[old] = 0; }
    if (!c_data[old]) { if (!(c_data[old] = vfs_malloc(fs->bsize))) return 0; c_size[old] = fs->bsize; }
    c_fs[old] = 0;
    if (bread_to(fs, b, 1, c_data[old]) < 0) return 0;
    c_fs[old] = fs; c_blk[old] = b; c_age[old] = c_clock;
    c_saw(old);
    return c_data[old];
}
// a cached block changed: written back at the commit
static int bput(struct e2fs *fs, int b) {
    int i;
    if (fs->ro) return 0 - 1;
    if ((i = c_find(fs, b)) >= 0) { c_dirty[i] = 1; return 0; }
    i = 0;
    while (i < E2_CACHE) {
        if (c_fs[i] == fs && c_blk[i] == b) { c_dirty[i] = 1; return 0; }
        ++i;
    }
    return 0 - 1;
}
// block B freed: what the cache has of it forgotten, changed or not (it
// may be a file's next, written straight to the disk)
static void bforget(struct e2fs *fs, int b) {
    int i;
    i = 0;
    while (i < E2_CACHE) {
        if (c_fs[i] == fs && c_blk[i] == b) { c_fs[i] = 0; c_age[i] = 0; c_dirty[i] = 0; }
        ++i;
    }
}
// a block that is about to be overwritten whole: cached, zeroed, not read
static char *bzero_get(struct e2fs *fs, int b) {
    int i, old, clean, found;
    ++c_clock;
    old = 0; clean = 0 - 1; found = 0;
    i = 0;
    while (i < E2_CACHE) {
        if (c_fs[i] == fs && c_blk[i] == b) { old = i; found = 1; break; }
        if (c_age[i] < c_age[old]) old = i;
        if (!(c_fs[i] && c_dirty[i]) && (clean < 0 || c_age[i] < c_age[clean])) clean = i;
        ++i;
    }
    if (!found && clean >= 0) old = clean;
    if (!(c_fs[old] == fs && c_blk[old] == b) && !evict(old)) return 0;
    c_dirty[old] = 0;
    // a buffer too small for this filesystem's blocks (one an unmounted
    // disk of smaller blocks left) is made again
    if (c_data[old] && c_size[old] < fs->bsize) { free(c_data[old]); c_data[old] = 0; }
    if (!c_data[old]) { if (!(c_data[old] = vfs_malloc(fs->bsize))) return 0; c_size[old] = fs->bsize; }
    memset(c_data[old], 0, fs->bsize);
    c_fs[old] = fs; c_blk[old] = b; c_age[old] = c_clock;
    return c_data[old];
}
static void cache_drop(struct e2fs *fs) {
    int i;
    i = 0;
    while (i < E2_CACHE) { if (c_fs[i] == fs) { c_fs[i] = 0; c_age[i] = 0; c_dirty[i] = 0; } ++i; }
}

// ---- the superblock and the group descriptors ----

static char *gd(struct e2fs *fs, int g) { return fs->gdt + g * 32; }
// group G's descriptor changed: the block of the table it is in written
// at the commit
static void gd_put(struct e2fs *fs, int g) {
    int b;
    b = g / (fs->bsize / 32);
    if (fs->gd_dirty) fs->gd_dirty[b] = 1;
    else bwrite_from(fs, fs->first_data + 1 + b, 1, fs->gdt + b * fs->bsize);
}
static int sb_write(struct e2fs *fs) {
    char *buf;
    int r;
    if (fs->ro) return 0;
    if (!(buf = vfs_malloc(1024))) return 0 - 1;
    memcpy(buf, fs->sb, 1024);
    wr32(buf + 48, e2_now(fs));                 // s_wtime
    r = blk_write(fs->dev, 2, 2, buf);
    free(buf);
    fs->sb_dirty = 0;
    fs->sb_when = __time();
    return r;
}
static void counts(struct e2fs *fs, int g, int dblocks, int dinodes, int ddirs) {
    char *d;
    d = gd(fs, g);
    wr16(d + 12, rd16(d + 12) + dblocks);
    wr16(d + 14, rd16(d + 14) + dinodes);
    wr16(d + 16, rd16(d + 16) + ddirs);
    gd_put(fs, g);
    wr32(fs->sb + 12, rd32(fs->sb + 12) + dblocks);
    wr32(fs->sb + 16, rd32(fs->sb + 16) + dinodes);
    fs->sb_dirty = 1;
}

// ---- inodes ----

// inode INO into BUF (fs->isize bytes, at most 256): 0, or -1
static int iget(struct e2fs *fs, int ino, char *buf) {
    int g, i, off, b;
    char *p;
    if (ino < 1 || ino > fs->inodes) return 0 - 1;
    g = (ino - 1) / fs->ipg;
    i = (ino - 1) % fs->ipg;
    off = i * fs->isize;
    b = rd32(gd(fs, g) + 8) + off / fs->bsize;
    if (!(p = bget(fs, b))) return 0 - 1;
    memcpy(buf, p + off % fs->bsize, fs->isize < 256 ? fs->isize : 256);
    return 0;
}
static int iput(struct e2fs *fs, int ino, char *buf) {
    int g, i, off, b;
    char *p;
    if (ino < 1 || ino > fs->inodes) return 0 - 1;
    g = (ino - 1) / fs->ipg;
    i = (ino - 1) % fs->ipg;
    off = i * fs->isize;
    b = rd32(gd(fs, g) + 8) + off / fs->bsize;
    if (!(p = bget(fs, b))) return 0 - 1;
    memcpy(p + off % fs->bsize, buf, fs->isize < 256 ? fs->isize : 256);
    return bput(fs, b);
}
static int i_mode(char *ib) { return rd16(ib); }
static int i_size(char *ib) { return rd32(ib + 4); }
// a regular file's whole size: with C4IX_LFS its high word too (large_file);
// without, one of 2 GB or more is 2 GB less a byte
static c4off i_fsize(char *ib) {
#ifdef C4IX_LFS
    if ((i_mode(ib) & S_IFMT) == S_IFREG) return ((c4off)rd32(ib + 108) << 32) | ((c4off)rd32(ib + 4) & 0xFFFFFFFFll);
    return (c4off)rd32(ib + 4) & 0xFFFFFFFFll;
#else
    if (rd32(ib + 4) < 0 || ((i_mode(ib) & S_IFMT) == S_IFREG && rd32(ib + 108))) return 0x7FFFFFFF;
    return rd32(ib + 4);
#endif
}
// the size, where it is under 2 GB (no high word, the low one not past
// 2^31 - 1), as i_fsize has it; else -1. Words alone: no long long helper
static int i_small(char *ib) {
    int lo;
    lo = rd32(ib + 4);
    if (lo < 0 || ((i_mode(ib) & S_IFMT) == S_IFREG && rd32(ib + 108))) return 0 - 1;
    return lo;
}
static int i_links(char *ib) { return rd16(ib + 26); }
// the file type a directory entry gives inode IB (filetype's: 1 a file,
// 2 a directory, 7 a symbolic link), as e2fsck checks it
static int i_ftype(char *ib) {
    int m;
    m = i_mode(ib) & S_IFMT;
    return m == S_IFDIR ? 2 : m == S_IFLNK ? 7 : m == S_IFIFO ? 5 : 1;
}
// the inode's block of extended attributes (i_file_acl), 0 for none
static int i_eablk(char *ib) { return rd32(ib + 104); }
// a fast symlink, its target in the block pointers: no blocks but its
// attribute block, if it has one (Linux's ext2_inode_is_fast_symlink)
static int fast_link(struct e2fs *fs, char *ib) {
    return (i_mode(ib) & S_IFMT) == S_IFLNK && rd32(ib + 28) == (i_eablk(ib) ? fs->spb : 0);
}

// ---- giving freed blocks back (plan-trim; blk.c blk_discard) ----
// A disk that takes discards (a sparse guest image: hv.c gives what the
// guest frees back to VM 0's disk) is told of each block bfree frees: the
// blocks are noted here as runs (E2_TRIMS, merged with the last at either
// end: a file's data and its indirect blocks are mostly one run) and sent
// at the commit, after e2_flush has written the bitmaps, inodes and group
// descriptors -- so a stop between the two never leaves an inode naming a
// block already given back. Each block is looked at in its bitmap again
// first, and only one still free is sent: a block freed and made again
// since (by this commit's operation, or the write-behind's) is never
// discarded. A full list drops the rest (trim_lost): fstrim (ext2_trim)
// gives back every free block, those too. The machine orders a discard
// after the writes queued before it, and a write sent after it after it
// (dev.c BLK_CMD 4), so no write of a block made again is undone.
enum { E2_TRIMS = 256 };
static int e2_flush(struct e2fs *fs);
static void trim_note(struct e2fs *fs, int b) {
    int *t, k;
    if (!(t = fs->trim) || fs->trim_off) return;
    k = fs->ntrim;
    if (k) {
        if (t[2 * k - 2] + t[2 * k - 1] == b) { t[2 * k - 1] = t[2 * k - 1] + 1; return; }
        if (t[2 * k - 2] == b + 1) { t[2 * k - 2] = b; t[2 * k - 1] = t[2 * k - 1] + 1; return; }
    }
    if (k == E2_TRIMS) { ++fs->trim_lost; return; }
    t[2 * k] = b; t[2 * k + 1] = 1;
    fs->ntrim = k + 1;
}
// is block B free in its group's bitmap: 1, 0, or 0 when it cannot be read
static int b_isfree(struct e2fs *fs, int b) {
    int n;
    char *bm;
    n = (b - fs->first_data) % fs->bpg;
    if (!(bm = bget(fs, rd32(gd(fs, (b - fs->first_data) / fs->bpg))))) return 0;
    return !(bm[n >> 3] & (1 << (n & 7)));
}
// N blocks from B given back to the disk: the blocks sent
static int trim_blocks(struct e2fs *fs, int b, int n) {
    if (n <= 0 || blk_discard(fs->dev, b * fs->spb, n * fs->spb) < 0) return 0;
    return n;
}
// the runs noted, sent: each block still free (above). The blocks sent
static int trim_send(struct e2fs *fs) {
    int k, b, end, s, sent, *t;
    sent = 0;
    t = fs->trim;
    k = 0;
    while (t && k < fs->ntrim) {
        b = t[2 * k]; end = b + t[2 * k + 1];
        if (b < fs->first_data) b = fs->first_data;
        if (end > fs->blocks) end = fs->blocks;
        while (b < end) {
            s = b;
            while (b < end && b_isfree(fs, b)) ++b;
            sent = sent + trim_blocks(fs, s, b - s);
            while (b < end && !b_isfree(fs, b)) ++b;
        }
        ++k;
    }
    fs->ntrim = 0;
    return sent;
}
// every free block of FS given back (SYS_FSTRIM: fstrim), group by group
// from the bitmaps, the noted runs first: the blocks sent, or -1 (a disk
// that takes no discards, or a read-only mount)
int ext2_trim(struct e2fs *fs) {
    int g, n, nb, s, sent, b0, base;
    char *bm;
    if (fs->ro || !fs->trim) return 0 - 1;
    if (e2_flush(fs) < 0) return 0 - 1;
    sent = trim_send(fs);
    fs->trim_lost = 0;
    g = 0;
    while (g < fs->ngroups) {
        b0 = rd32(gd(fs, g));
        base = fs->first_data + g * fs->bpg;
        nb = fs->blocks - base;
        if (nb > fs->bpg) nb = fs->bpg;
        // (nothing below changes the cache: the bitmap's copy stays)
        if ((bm = bget(fs, b0))) {
            n = 0;
            while (n < nb) {
                if ((bm[n >> 3] & 255) == 255 && !(n & 7)) { n = n + 8; continue; }
                if (bm[n >> 3] & (1 << (n & 7))) { ++n; continue; }
                s = n;
                while (n < nb && !(bm[n >> 3] & (1 << (n & 7)))) ++n;
                sent = sent + trim_blocks(fs, base + s, n - s);
            }
        }
        ++g;
    }
    return sent;
}
// freed blocks given back as they are freed (ON 1, as mounted) or not
// (0: fstrim alone; tests): 0, or -1 where its disk takes none
int ext2_trim_online(struct e2fs *fs, int on) {
    if (!fs->trim) return 0 - 1;
    if (!on) fs->ntrim = 0;
    fs->trim_off = !on;
    return 0;
}

// ---- allocation ----

// a free block, near group GOAL; marked used. 0 when there is none
static int balloc(struct e2fs *fs, int goal) {
    int g, k, n, bit, byte, b0, nb, from, h, wrapped, pass, skipped, g0;
    char *bm;
    // the blocks the write-behind's runs keep back are theirs: a write
    // they held has been told it is done (vfs.c, vfs_wb_held)
    if (rd32(fs->sb + 12) <= vfs_wb_held(fs)) return 0;
    // the group of the block after the last one made, where it has room
    // (a file being written: its next block beside its last), else GOAL's
    h = fs->hint - fs->first_data;
    if (h >= 0 && fs->hint < fs->blocks && rd16(gd(fs, h / fs->bpg) + 12)) goal = h / fs->bpg;
    g0 = goal;
    pass = 0; skipped = 0;
  while (1) {
    goal = g0;
    k = 0;
    while (k < fs->ngroups) {
        g = (goal + k) % fs->ngroups;
        ++k;
        if (rd16(gd(fs, g) + 12) == 0) continue;
        b0 = rd32(gd(fs, g));
        if (!(bm = bget(fs, b0))) continue;
        nb = fs->blocks - fs->first_data - g * fs->bpg;
        if (nb > fs->bpg) nb = fs->bpg;
        // from the hint, if it is in this group, to the end, then from the start
        from = h >= 0 && h / fs->bpg == g ? h % fs->bpg : 0;
        n = from; wrapped = 0;
        while (!wrapped || n < from) {
            if (n >= nb) { if (wrapped || !from) break; wrapped = 1; n = 0; continue; }
            byte = bm[n >> 3] & 255;
            if (byte == 255) { n = (n | 7) + 1; continue; }
            bit = 1 << (n & 7);
            // freed since the commit: the disk may still have it in a file
            if (!(byte & bit) && !pass && nfreed && freed_has(fs, fs->first_data + g * fs->bpg + n)) { ++skipped; ++n; continue; }
            if (!(byte & bit)) {
                bm[n >> 3] = byte | bit;
                bput(fs, b0);
                counts(fs, g, 0 - 1, 0, 0);
                fs->hint = fs->first_data + g * fs->bpg + n + 1;
                return fs->first_data + g * fs->bpg + n;
            }
            ++n;
        }
    }
    // nothing free but what was freed since the commit: that, then
    if (!pass && skipped) { pass = 1; continue; }
    return 0;
  }
}
static void bfree(struct e2fs *fs, int b) {
    int g, n, b0;
    char *bm;
    if (b < fs->first_data || b >= fs->blocks) return;
    g = (b - fs->first_data) / fs->bpg;
    n = (b - fs->first_data) % fs->bpg;
    b0 = rd32(gd(fs, g));
    if (!(bm = bget(fs, b0))) return;
    if (!(bm[n >> 3] & (1 << (n & 7)))) return;
    bm[n >> 3] = bm[n >> 3] & ~(1 << (n & 7));
    bput(fs, b0);
    counts(fs, g, 1, 0, 0);
    bforget(fs, b);
    trim_note(fs, b);
    freed_note(fs, b);
}
// a free inode, in group GOAL or after it; marked used. 0 when there is none
static int ialloc(struct e2fs *fs, int goal, int isdir) {
    int g, k, n, b0, byte, bit;
    char *bm;
    k = 0;
    while (k < fs->ngroups) {
        g = (goal + k) % fs->ngroups;
        ++k;
        if (rd16(gd(fs, g) + 14) == 0) continue;
        b0 = rd32(gd(fs, g) + 4);
        if (!(bm = bget(fs, b0))) continue;
        n = 0;
        while (n < fs->ipg) {
            byte = bm[n >> 3] & 255;
            bit = 1 << (n & 7);
            if (!(byte & bit) && g * fs->ipg + n + 1 >= fs->first_ino) {
                bm[n >> 3] = byte | bit;
                bput(fs, b0);
                counts(fs, g, 0, 0 - 1, isdir);
                return g * fs->ipg + n + 1;
            }
            ++n;
        }
    }
    return 0;
}
static void ifree(struct e2fs *fs, int ino, int isdir) {
    int g, n, b0;
    char *bm;
    vfs_e2_wrote(fs, ino);     // its number may come back (ext2_create): read-ahead of it dropped
    g = (ino - 1) / fs->ipg;
    n = (ino - 1) % fs->ipg;
    b0 = rd32(gd(fs, g) + 4);
    if (!(bm = bget(fs, b0))) return;
    bm[n >> 3] = bm[n >> 3] & ~(1 << (n & 7));
    bput(fs, b0);
    counts(fs, g, 0, 1, isdir ? 0 - 1 : 0);
}

// ---- a file's blocks ----

// the block an indirect block's slot I names, made where ALLOC and there
// is none (a new indirect block zeroed); 0 for none. IB: the inode, whose
// block count a made block adds to
static int slot(struct e2fs *fs, int blk, int i, int alloc, int goal, char *ib, int zero) {
    char *p;
    int b;
    if (!(p = bget(fs, blk))) return 0;
    b = rd32(p + i * 4);
    if (b || !alloc) return b;
    if (!(b = balloc(fs, goal))) return 0;
    if (zero) { if (!bzero_get(fs, b) || bput(fs, b) < 0) return 0; }
    if (!(p = bget(fs, blk))) return 0;
    wr32(p + i * 4, b);
    bput(fs, blk);
    wr32(ib + 28, rd32(ib + 28) + fs->spb);
    return b;
}
// one past the last file block a file's blocks can map: E2_NDIR direct,
// then one, two and three levels of indirect blocks -- 16843020 at 1 KB
// blocks (16 GB), 1074791436 at 4 KB (4 TB); an int holds it for blocks up
// to 4 KB, and past that it is what an int holds
static int e2_maxblk(struct e2fs *fs) {
    int p;
    p = fs->ppb;
    if (p > 1024) return 0x7FFFFFFF;
    return E2_NDIR + p + p * p + p * p * p;
}
// file block LBN's place on the disk: made where ALLOC and there is none
// (the inode IB changed then: the caller writes it). 0 for a hole, and for
// a block no file can have (below 0, or e2_maxblk or past)
static int bmap(struct e2fs *fs, int ino, char *ib, int lbn, int alloc) {
    int b, ppb, goal, top, idx;
    if (lbn < 0 || lbn >= e2_maxblk(fs)) return 0;
    ppb = fs->ppb;
    goal = (ino - 1) / fs->ipg;
    if (lbn < E2_NDIR) {
        b = rd32(ib + 40 + lbn * 4);
        if (b || !alloc) return b;
        if (!(b = balloc(fs, goal))) return 0;
        wr32(ib + 40 + lbn * 4, b);
        wr32(ib + 28, rd32(ib + 28) + fs->spb);
        return b;
    }
    lbn = lbn - E2_NDIR;
    if (lbn < ppb) { top = 12; idx = 1; }
    else if (lbn - ppb < ppb * ppb) { lbn = lbn - ppb; top = 13; idx = 2; }
    else { lbn = lbn - ppb - ppb * ppb; top = 14; idx = 3; }
    b = rd32(ib + 40 + top * 4);
    if (!b) {
        if (!alloc) return 0;
        if (!(b = balloc(fs, goal))) return 0;
        if (!bzero_get(fs, b) || bput(fs, b) < 0) return 0;
        wr32(ib + 40 + top * 4, b);
        wr32(ib + 28, rd32(ib + 28) + fs->spb);
    }
    if (idx == 3) { b = slot(fs, b, lbn / (ppb * ppb), alloc, goal, ib, 1); if (!b) return 0; lbn = lbn % (ppb * ppb); }
    if (idx >= 2) { b = slot(fs, b, lbn / ppb, alloc, goal, ib, 1); if (!b) return 0; lbn = lbn % ppb; }
    return slot(fs, b, lbn, alloc, goal, ib, 0);
}
// every block below BLK (an indirect block of LEVEL, 1 single) whose file
// block is FROM or past and before TO, freed (a truncation's TO: the end;
// a punch's, its range's: ext2_punch); BASE: the first file block it maps.
// 1 when BLK is now empty, and freed too
static int free_tree(struct e2fs *fs, int blk, int level, int base, int from, int to, char *ib) {
    char *p;
    int i, b, span, empty, ppb, lo;
    ppb = fs->ppb;
    span = 1;
    i = 1;
    while (i < level) { span = span * ppb; ++i; }
    empty = 1;
    i = 0;
    while (i < ppb) {
        if (!(p = bget(fs, blk))) return 0;
        b = rd32(p + i * 4);
        lo = base + i * span;
        if (b) {
            if (lo + span <= from || lo >= to) empty = 0;     // wholly before or after: kept
            else if (level == 1 || free_tree(fs, b, level - 1, lo, from, to, ib)) {
                if (level == 1) { bfree(fs, b); wr32(ib + 28, rd32(ib + 28) - fs->spb); }
                if (!(p = bget(fs, blk))) return 0;
                wr32(p + i * 4, 0);
                bput(fs, blk);          // now: a later bget may take the cache's copy
            } else empty = 0;
        }
        ++i;
    }
    if (empty) { bfree(fs, blk); wr32(ib + 28, rd32(ib + 28) - fs->spb); }
    return empty;
}
// the inode's blocks from file block FROM on, freed
static void trunc_blocks(struct e2fs *fs, char *ib, int from) {
    int i, ppb, b;
    ppb = fs->ppb;
    i = from;
    while (i < E2_NDIR) {
        b = rd32(ib + 40 + i * 4);
        if (b) { bfree(fs, b); wr32(ib + 28, rd32(ib + 28) - fs->spb); wr32(ib + 40 + i * 4, 0); }
        ++i;
    }
    if ((b = rd32(ib + 88)) && free_tree(fs, b, 1, E2_NDIR, from, 0x7FFFFFFF, ib)) wr32(ib + 88, 0);
    if ((b = rd32(ib + 92)) && free_tree(fs, b, 2, E2_NDIR + ppb, from, 0x7FFFFFFF, ib)) wr32(ib + 92, 0);
    if ((b = rd32(ib + 96)) && free_tree(fs, b, 3, E2_NDIR + ppb + ppb * ppb, from, 0x7FFFFFFF, ib)) wr32(ib + 96, 0);
}
// file blocks LBN to LBN + N - 1 of inode INO freed, a hole now, and its
// indirect blocks left with none: its size as it was (SYS_FPUNCH: a
// sparse guest image's blocks its guest gave back, vm's helper: plan-trim).
// 0, or -1
int ext2_punch(struct e2fs *fs, int ino, int lbn, int n) {
    char ib[256];
    int i, b, to, ppb, d2, d3;
    if (fs->ro || lbn < 0 || n < 1 || lbn + n < lbn) return 0 - 1;
    if (iget(fs, ino, ib) < 0) return 0 - 1;
    // a fast symlink's blocks are its text, a device's none
    if ((i_mode(ib) & S_IFMT) != S_IFREG) return 0 - 1;
    to = lbn + n;
    if (to > e2_maxblk(fs)) to = e2_maxblk(fs);
    ppb = fs->ppb;
    d2 = E2_NDIR + ppb;
    d3 = d2 + ppb * ppb;
    i = lbn;
    while (i < E2_NDIR && i < to) {
        b = rd32(ib + 40 + i * 4);
        if (b) { bfree(fs, b); wr32(ib + 28, rd32(ib + 28) - fs->spb); wr32(ib + 40 + i * 4, 0); }
        ++i;
    }
    if (to > E2_NDIR && lbn < d2 && (b = rd32(ib + 88)) && free_tree(fs, b, 1, E2_NDIR, lbn, to, ib)) wr32(ib + 88, 0);
    if (to > d2 && lbn < d3 && (b = rd32(ib + 92)) && free_tree(fs, b, 2, d2, lbn, to, ib)) wr32(ib + 92, 0);
    if (to > d3 && (b = rd32(ib + 96)) && free_tree(fs, b, 3, d3, lbn, to, ib)) wr32(ib + 96, 0);
    wr32(ib + 16, e2_now(fs));                  // mtime
    wr32(ib + 12, e2_now(fs));                  // ctime
    return iput(fs, ino, ib) < 0 ? 0 - 1 : 0;
}

// ---- reading and writing a file's bytes ----

static int ext2_read_blocks(struct e2fs *fs, int ino, char *ib, char *buf, int lbn0, int off0, int len);
// LEN bytes of inode INO from POS into BUF; the count, -1 where the disk
// refused, or -12 (ENOMEM) with no memory to read it through (ext2_read_blocks)
int ext2_read(struct e2fs *fs, int ino, char *buf, c4off pos, int len) {
    char ib[256];
    c4off size;
    // a place under 2 GB: in ints (C4OFF_SMALL), no long long passed on
    if (C4OFF_SMALL(pos)) return ext2_read32(fs, ino, buf, C4OFF_LO(pos), len);
    // past it: the file's size and the place in 64 bits
    if (iget(fs, ino, ib) < 0) return 0 - 1;
    size = i_fsize(ib);
    if (pos >= size) return 0;
    if (len > size - pos) len = (int)(size - pos);
    return ext2_read_blocks(fs, ino, ib, buf, (int)(pos / fs->bsize), (int)(pos % fs->bsize), len);
}
// ext2_read at POS, an int: a file's place under 2 GB (vfs_pread's, and
// ext2_read's there), its sizes in ints where the file is under 2 GB too
int ext2_read32(struct e2fs *fs, int ino, char *buf, int pos, int len) {
    char ib[256];
    c4off size;
    int s;
    if (iget(fs, ino, ib) < 0) return 0 - 1;
    if ((s = i_small(ib)) >= 0) {
        if (pos >= s) return 0;
        if (len > s - pos) len = s - pos;
        if (fast_link(fs, ib) && s < 60) { memcpy(buf, ib + 40 + pos, len); return len; }
    } else {
        size = i_fsize(ib);
        if (len > size - pos) len = (int)(size - pos);
    }
    return ext2_read_blocks(fs, ino, ib, buf, pos / fs->bsize, pos % fs->bsize, len);
}
// LEN bytes (all inside the file) from block LBN0's byte OFF0 into BUF.
// BUF may be a user task's (a read, under the MMU: its address is not
// memory's), so the disk is read into the kernel's own buffer, a run of up
// to a command's worth at a time (e2_run: 1 MB, 128 KB on a machine of
// before), and copied from there. That buffer is what LEN
// needs, to e2_run's, or less where the kernel has not so much in one piece
// -- half, and half again, down to one block, as ext2_pwrite's. It was
// 128 KB for every read: a map's page, 4 KB read at its fault (mmap.c
// mm_pgfill), went unread for want of 128 KB in one run when swap was full
// (test-c4ix-mmapswap, 64 bits, 2 processors, 2026-12-24), and the map had
// zeros there. The count, -1 where the disk refused, or -12 (ENOMEM)
static int ext2_read_blocks(struct e2fs *fs, int ino, char *ib, char *buf, int lbn0, int off0, int len) {
    char *blk;
    int done, lbn, off, n, b, run, b0, cap;
    if (len <= 0) return 0;
    cap = e2_run(fs);
    if (len < cap) cap = (len + fs->bsize - 1) / fs->bsize * fs->bsize;
    if (cap < fs->bsize) cap = fs->bsize;
    while (!(blk = vfs_malloc(cap))) {
        if (cap <= fs->bsize) return 0 - 12;
        cap = cap / 2;
        if (cap < fs->bsize) cap = fs->bsize;
    }
    done = 0;
    while (done < len) {
        lbn = lbn0 + (off0 + done) / fs->bsize;
        off = (off0 + done) % fs->bsize;
        b = bmap(fs, ino, ib, lbn, 0);
        n = fs->bsize - off;
        if (n > len - done) n = len - done;
        if (!b) { memset(buf + done, 0, n); done = done + n; continue; }
        if (off == 0 && n == fs->bsize) {
            // whole blocks: a run of adjacent ones, read at once
            run = 1;
            b0 = b;
            while (run < cap / fs->bsize && done + (run + 1) * fs->bsize <= len && bmap(fs, ino, ib, lbn + run, 0) == b0 + run) ++run;
            if (bread_to(fs, b0, run, blk) < 0) { free(blk); return 0 - 1; }
            memcpy(buf + done, blk, run * fs->bsize);
            done = done + run * fs->bsize;
            continue;
        }
        if (bread_to(fs, b, 1, blk) < 0) { free(blk); return 0 - 1; }
        memcpy(buf + done, blk + off, n);
        done = done + n;
    }
    free(blk);
    return done;
}

// The next of inode INO's bytes at POS, up to LEN (to E2_RUN_BYTES), into
// BUF, the kernel's: a run of whole blocks side by side on the disk,
// started as a command that does not wait (blk_astart: *SLOT its slot,
// the bytes there once it is done), or what is not one -- a part of a
// block, a hole, a run no slot was free for -- read now (*SLOT -1). A run
// a call, however short, and the count of it; 0 at the end, -1 if the
// disk refused (a write's steps: sys.c sys_rsteps)
int ext2_aread(struct e2fs *fs, int ino, char *buf, c4off pos, int len, int *slot) {
    char ib[256];
    c4off size;
    int lbn, off, b, n, run, i, p, s;
    *slot = 0 - 1;
    if (iget(fs, ino, ib) < 0) return 0 - 1;
    if ((i_mode(ib) & S_IFMT) == S_IFLNK) return ext2_read(fs, ino, buf, pos, len);
    if (C4OFF_SMALL(pos) && (s = i_small(ib)) >= 0) {
        p = C4OFF_LO(pos);
        if (p >= s) return 0;
        if (len > s - p) len = s - p;
        lbn = p / fs->bsize;
        off = p % fs->bsize;
    } else {
        size = i_fsize(ib);
        if (pos >= size) return 0;
        if (len > size - pos) len = (int)(size - pos);
        lbn = (int)(pos / fs->bsize);
        off = (int)(pos % fs->bsize);
    }
    if (len > e2_run(fs)) len = e2_run(fs);
    b = bmap(fs, ino, ib, lbn, 0);
    n = fs->bsize - off;
    if (n > len) n = len;
    if (!b) { memset(buf, 0, n); return n; }
    if (off || n < fs->bsize) {
        // a part of a block: the block, its part moved down to the start
        if (bread_to(fs, b, 1, buf) < 0) return 0 - 1;
        i = 0;
        while (off && i < n) { buf[i] = buf[off + i]; ++i; }
        return n;
    }
    run = 1;
    while (run < len / fs->bsize && bmap(fs, ino, ib, lbn + run, 0) == b + run) ++run;
    *slot = blk_astart(fs->dev, b * fs->spb, run * fs->spb, buf, 0, 2);
    if (*slot < 0 && bread_to(fs, b, run, buf) < 0) return 0 - 1;
    return run * fs->bsize;
}

// ext2_pwrite's runs of whole blocks as commands that do not wait, eight of
// the writer's at a time (blk_astart; c4pc merges those that go on from
// each other: plan-fastdisk D5), their sectors copied as they start:
// set by a write's steps (sys.c), whose last waits for them
int ext2_awrite;

// LEN bytes of BUF at POS of inode INO, on the disk, and nowhere else (a
// file too big for the RAM: vfs.c's write-through): its blocks made where
// there were none -- a part of one the rest zeros -- and its size grown to
// the end of them if that is past it. BUF may be a user task's (under the
// MMU, not memory's), so the disk is written from the kernel's own buffer,
// a run of adjacent blocks at a time, a command's worth at most (e2_run:
// 1 MB, 128 KB on a machine of before). That buffer is what LEN needs, to
// that (a 4 KB write took 128 KB for it), or
// less where the kernel has not so much in one piece -- half, and half
// again, down to one block -- as with a big root archive in a small PC
// (384 MB, 25 of it free): a write of a MB stepped at 128 KB (sys.c) failed
// at its second step, and pkg's unpack with it (2026-12-23). The count, or -1.
int ext2_pwrite(struct e2fs *fs, int ino, char *buf, c4off pos, int len) {
    char ib[256];
    char *blk;
    c4off end;
    int done, lbn, off, n, b, run, b0, had, cap, small, lbn0, off0, s;
    vfs_e2_wrote(fs, ino);     // what vfs.c's read-ahead has of it, dropped
    if (fs->ro || len < 0 || pos < 0) return 0 - 1;
    // past the longest file its blocks can map: EFBIG, nothing written
    if (len > 0 && (pos + len - 1) / fs->bsize >= e2_maxblk(fs)) return 0 - 27;
    if (iget(fs, ino, ib) < 0) return 0 - 1;
    cap = e2_run(fs);
    if (len < cap) cap = (len + fs->bsize - 1) / fs->bsize * fs->bsize;
    if (cap < fs->bsize) cap = fs->bsize;
    while (!(blk = vfs_malloc(cap))) {
        if (cap <= fs->bsize) return 0 - 1;
        cap = cap / 2;
        if (cap < fs->bsize) cap = fs->bsize;
    }
    // the first block and the offset in it: from the position's words where
    // it is under 2 GB (C4OFF_SMALL), else from its 64 bits
    small = C4OFF_SMALL(pos) && C4OFF_LO(pos) <= 0x7FFFFFFF - len;
    if (small) { lbn0 = C4OFF_LO(pos) / fs->bsize; off0 = C4OFF_LO(pos) % fs->bsize; }
    else { lbn0 = (int)(pos / fs->bsize); off0 = (int)(pos % fs->bsize); }
    done = 0;
    while (done < len) {
        lbn = lbn0 + (off0 + done) / fs->bsize;
        off = (off0 + done) % fs->bsize;
        n = fs->bsize - off;
        if (n > len - done) n = len - done;
        if (off == 0 && n == fs->bsize) {
            // whole blocks: a run of them, where the disk has them side by side
            if (!(b0 = bmap(fs, ino, ib, lbn, 1))) break;
            run = 1;
            while (run < cap / fs->bsize && done + (run + 1) * fs->bsize <= len && bmap(fs, ino, ib, lbn + run, 1) == b0 + run) ++run;
            memcpy(blk, buf + done, run * fs->bsize);
            if (!(ext2_awrite && !fs->ro && blk_astart(fs->dev, b0 * fs->spb, run * fs->spb, blk, 1, 8) >= 0) &&
                bwrite_from(fs, b0, run, blk) < 0) break;
            done = done + run * fs->bsize;
            continue;
        }
        // part of a block: what it had, or zeros where it is new
        had = bmap(fs, ino, ib, lbn, 0);
        if (!(b = had ? had : bmap(fs, ino, ib, lbn, 1))) break;
        if (had) { if (bread_to(fs, b, 1, blk) < 0) break; }
        else memset(blk, 0, fs->bsize);
        memcpy(blk + off, buf + done, n);
        if (bwrite_from(fs, b, 1, blk) < 0) break;
        done = done + n;
    }
    free(blk);
    // the size grown: in ints where both are under 2 GB
    if (small && (s = i_small(ib)) >= 0) {
        if (C4OFF_LO(pos) + done > s) { wr32(ib + 4, C4OFF_LO(pos) + done); wr32(ib + 108, 0); }
    } else if ((end = pos + done) > i_fsize(ib)) {
#ifdef C4IX_LFS
        wr32(ib + 4, (int)(end & 0xFFFFFFFFll));
        wr32(ib + 108, (int)(end >> 32));
#else
        wr32(ib + 4, end);
        wr32(ib + 108, 0);
#endif
    }
    wr32(ib + 16, e2_now(fs));                  // mtime
    wr32(ib + 12, e2_now(fs));                  // ctime
    if (iput(fs, ino, ib) < 0) return 0 - 1;
    if (!done && len) return 0 - 1;             // full, or the disk refused
    return done;
}

// inode INO's bytes made BUF's LEN: its blocks written (made, where it
// grew), its blocks past the end freed, its size and mtime set. 0, or -1
int ext2_write(struct e2fs *fs, int ino, char *buf, int len) {
    char ib[256];
    char *tail;
    int nb, lbn, b, run, b0, rest;
    vfs_e2_wrote(fs, ino);     // what vfs.c's read-ahead has of it, dropped
    if (fs->ro) return 0 - 1;
    if (iget(fs, ino, ib) < 0) return 0 - 1;
    nb = (len + fs->bsize - 1) / fs->bsize;
    lbn = 0;
    while (lbn < nb) {
        if (!(b = bmap(fs, ino, ib, lbn, 1))) { iput(fs, ino, ib); return 0 - 1; }
        rest = len - lbn * fs->bsize;
        if (rest >= fs->bsize) {
            run = 1;
            b0 = b;
            while (run < 64 && lbn + run < nb && (len - (lbn + run) * fs->bsize) >= fs->bsize) {
                if (bmap(fs, ino, ib, lbn + run, 1) != b0 + run) break;
                ++run;
            }
            if (bwrite_from(fs, b0, run, buf + lbn * fs->bsize) < 0) { iput(fs, ino, ib); return 0 - 1; }
            lbn = lbn + run;
            continue;
        }
        // the last, part of a block: the rest of it zeros
        if (!(tail = vfs_malloc(fs->bsize))) { iput(fs, ino, ib); return 0 - 1; }
        memset(tail, 0, fs->bsize);
        memcpy(tail, buf + lbn * fs->bsize, rest);
        b = bwrite_from(fs, b, 1, tail);
        free(tail);
        if (b < 0) { iput(fs, ino, ib); return 0 - 1; }
        ++lbn;
    }
    trunc_blocks(fs, ib, nb);
    wr32(ib + 4, len);
    wr32(ib + 108, 0);                          // the size's high word (large_file)
    wr32(ib + 16, e2_now(fs));                  // mtime
    wr32(ib + 12, e2_now(fs));                  // ctime
    return iput(fs, ino, ib);
}

// ---- directories ----

// the next entry of directory DIR from *POS (bytes into it): its name,
// inode and whether it is a directory; 1, or 0 at the end. . and .. too
int ext2_dir_next(struct e2fs *fs, int dir, int *pos, char *name, int *ino, int *isdir) {
    char ib[256], cb[256];
    char *p;
    int size, lbn, off, b, rl, nl, e, t;
    if (iget(fs, dir, ib) < 0) return 0;
    size = i_size(ib);
    while (*pos < size) {
        lbn = *pos / fs->bsize;
        off = *pos % fs->bsize;
        if (!(b = bmap(fs, dir, ib, lbn, 0)) || !(p = bget(fs, b))) { *pos = (lbn + 1) * fs->bsize; continue; }
        e = rd32(p + off);
        rl = rd16(p + off + 4);
        nl = p[off + 6] & 255;
        t = p[off + 7] & 255;
        if (rl < 8 || off + rl > fs->bsize) { *pos = (lbn + 1) * fs->bsize; continue; }
        *pos = *pos + rl;
        if (!e || nl == 0) continue;
        // a name longer than NAME (VN_NAME_MAX, its 0 too) holds: given as
        // "", an entry that is there (dir_empty) but matches no name
        // (ext2_lookup), and that e2_dirlist leaves out. Cut to fit, two
        // long names were one, and the cut name matched neither on the disk
        if (nl > VN_NAME_MAX - 1) nl = 0;
        memcpy(name, p + off + 8, nl);
        name[nl] = 0;
        *ino = e;
        if (fs->filetype && t) *isdir = t == 2;
        else { if (iget(fs, e, cb) < 0) *isdir = 0; else *isdir = (i_mode(cb) & S_IFMT) == S_IFDIR; }
        return 1;
    }
    return 0;
}

static int name_len(char *s) { int n; n = 0; while (s[n]) ++n; return n; }
static int same(char *p, int nl, char *name) {
    int i;
    if (name_len(name) != nl) return 0;
    i = 0;
    while (i < nl) { if (p[i] != name[i]) return 0; ++i; }
    return 1;
}
// NAME in directory DIR: its inode, or 0
int ext2_lookup(struct e2fs *fs, int dir, char *name) {
    char n[VN_NAME_MAX];
    int pos, ino, isdir;
    pos = 0;
    while (ext2_dir_next(fs, dir, &pos, n, &ino, &isdir)) if (!e2_cmp(n, name)) return ino;
    return 0;
}

// an htree's index dropped: the directory is linear from now (its blocks
// already are; e2fsck -D can index it again)
static void unindex(char *ib) {
    int f;
    f = rd32(ib + 32);
    if (f & E2_INDEX_FL) wr32(ib + 32, f & ~E2_INDEX_FL);
}
// an entry NAME -> INO (of type FT) added to directory DIR: in a block with
// room, else in a new one at its end. 0, or -1
static int dir_add(struct e2fs *fs, int dir, char *name, int ino, int ft) {
    char ib[256];
    char *p;
    int size, lbn, off, b, rl, nl, need, have, e, nb;
    nl = name_len(name);
    if (nl < 1 || nl > 255) return 0 - 1;
    need = (8 + nl + 3) & ~3;
    if (iget(fs, dir, ib) < 0) return 0 - 1;
    unindex(ib);
    size = i_size(ib);
    lbn = 0;
    while (lbn * fs->bsize < size) {
        if ((b = bmap(fs, dir, ib, lbn, 0)) && (p = bget(fs, b))) {
            off = 0;
            while (off < fs->bsize) {
                e = rd32(p + off);
                rl = rd16(p + off + 4);
                if (rl < 8 || off + rl > fs->bsize) break;
                have = e ? (8 + (p[off + 6] & 255) + 3) & ~3 : 0;
                if (rl - have >= need) {
                    if (have) { wr16(p + off + 4, have); off = off + have; rl = rl - have; }
                    wr32(p + off, ino);
                    wr16(p + off + 4, rl);
                    p[off + 6] = nl;
                    p[off + 7] = fs->filetype ? ft : 0;
                    memcpy(p + off + 8, name, nl);
                    bput(fs, b);
                    wr32(ib + 16, e2_now(fs)); wr32(ib + 12, e2_now(fs));
                    return iput(fs, dir, ib);
                }
                off = off + rl;
            }
        }
        ++lbn;
    }
    // a new block
    if (!(b = bmap(fs, dir, ib, lbn, 1))) return 0 - 1;
    if (!(p = bzero_get(fs, b))) return 0 - 1;
    wr32(p, ino);
    wr16(p + 4, fs->bsize);
    p[6] = nl;
    p[7] = fs->filetype ? ft : 0;
    memcpy(p + 8, name, nl);
    if (bput(fs, b) < 0) return 0 - 1;
    nb = (lbn + 1) * fs->bsize;
    wr32(ib + 4, nb);
    wr32(ib + 16, e2_now(fs)); wr32(ib + 12, e2_now(fs));
    return iput(fs, dir, ib);
}
// NAME's entry in directory DIR removed: its inode, or 0
static int dir_remove(struct e2fs *fs, int dir, char *name) {
    char ib[256];
    char *p;
    int size, lbn, off, prev, b, rl, e, nl;
    if (iget(fs, dir, ib) < 0) return 0;
    size = i_size(ib);
    lbn = 0;
    while (lbn * fs->bsize < size) {
        if ((b = bmap(fs, dir, ib, lbn, 0)) && (p = bget(fs, b))) {
            off = 0; prev = 0 - 1;
            while (off < fs->bsize) {
                e = rd32(p + off);
                rl = rd16(p + off + 4);
                nl = p[off + 6] & 255;
                if (rl < 8 || off + rl > fs->bsize) break;
                if (e && same(p + off + 8, nl, name)) {
                    if (prev >= 0) wr16(p + prev + 4, rd16(p + prev + 4) + rl);
                    else wr32(p + off, 0);
                    bput(fs, b);
                    unindex(ib);
                    wr32(ib + 16, e2_now(fs)); wr32(ib + 12, e2_now(fs));
                    iput(fs, dir, ib);
                    return e;
                }
                prev = off;
                off = off + rl;
            }
        }
        ++lbn;
    }
    return 0;
}
// does directory DIR hold anything but . and ..
static int dir_empty(struct e2fs *fs, int dir) {
    char n[VN_NAME_MAX];
    int pos, ino, isdir;
    pos = 0;
    while (ext2_dir_next(fs, dir, &pos, n, &ino, &isdir))
        if (e2_cmp(n, ".") && e2_cmp(n, "..")) return 0;
    return 1;
}
// a directory's ".." made DIR
static void set_dotdot(struct e2fs *fs, int ino, int dir) {
    char ib[256];
    char *p;
    int b, off, rl;
    if (iget(fs, ino, ib) < 0 || !(b = bmap(fs, ino, ib, 0, 0)) || !(p = bget(fs, b))) return;
    off = 0;
    while (off < fs->bsize) {
        rl = rd16(p + off + 4);
        if (rl < 8) return;
        if ((p[off + 6] & 255) == 2 && p[off + 8] == '.' && p[off + 9] == '.') { wr32(p + off, dir); bput(fs, b); return; }
        off = off + rl;
    }
}
static int links_add(struct e2fs *fs, int ino, int d) {
    char ib[256];
    if (iget(fs, ino, ib) < 0) return 0 - 1;
    wr16(ib + 26, i_links(ib) + d);
    wr32(ib + 12, e2_now(fs));
    return iput(fs, ino, ib);
}

// ---- making and removing ----

static void inode_init(struct e2fs *fs, char *ib, int mode, int links) {
    int t;
    memset(ib, 0, 256);
    t = e2_now(fs);
    wr16(ib, mode);
    wr32(ib + 8, t); wr32(ib + 12, t); wr32(ib + 16, t);
    wr16(ib + 26, links);
    if (fs->isize > 128) wr16(ib + 128, 32);    // i_extra_isize: the fields ext4 adds, there and zero
}
// a file NAME made in DIR, with MODE's permission bits: its inode, or 0
int ext2_create(struct e2fs *fs, int dir, char *name, int mode) {
    char ib[256];
    int ino;
    if (fs->ro || ext2_lookup(fs, dir, name)) return 0;
    if (!(ino = ialloc(fs, (dir - 1) / fs->ipg, 0))) return 0;
    inode_init(fs, ib, S_IFREG | (mode & 4095), 1);
    if (iput(fs, ino, ib) < 0 || dir_add(fs, dir, name, ino, 1) < 0) { ifree(fs, ino, 0); return 0; }
    return ino;
}
// a directory NAME made in DIR: its inode, or 0
int ext2_mkdir(struct e2fs *fs, int dir, char *name, int mode) {
    char ib[256];
    char *p;
    int ino, b, g;
    if (fs->ro || ext2_lookup(fs, dir, name)) return 0;
    // a group of its own, the one with the most inodes free: directories spread
    g = 0; b = 0;
    while (b < fs->ngroups) { if (rd16(gd(fs, b) + 14) > rd16(gd(fs, g) + 14)) g = b; ++b; }
    if (!(ino = ialloc(fs, g, 1))) return 0;
    inode_init(fs, ib, S_IFDIR | (mode & 4095), 2);
    if (!(b = bmap(fs, ino, ib, 0, 1)) || !(p = bzero_get(fs, b))) { ifree(fs, ino, 1); return 0; }
    wr32(p, ino); wr16(p + 4, 12); p[6] = 1; p[7] = fs->filetype ? 2 : 0; p[8] = '.';
    wr32(p + 12, dir); wr16(p + 16, fs->bsize - 12); p[18] = 2; p[19] = fs->filetype ? 2 : 0; p[20] = '.'; p[21] = '.';
    bput(fs, b);
    wr32(ib + 4, fs->bsize);
    if (iput(fs, ino, ib) < 0 || dir_add(fs, dir, name, ino, 2) < 0) return 0;
    links_add(fs, dir, 1);
    return ino;
}
static void inode_drop(struct e2fs *fs, int ino);
// a FIFO NAME made in DIR, with MODE's permission bits (F6): an inode with
// no blocks, file type 5. Its inode, or 0
int ext2_mkfifo(struct e2fs *fs, int dir, char *name, int mode) {
    char ib[256];
    int ino;
    if (fs->ro || ext2_lookup(fs, dir, name)) return 0;
    if (!(ino = ialloc(fs, (dir - 1) / fs->ipg, 0))) return 0;
    inode_init(fs, ib, S_IFIFO | (mode & 4095), 1);
    if (iput(fs, ino, ib) < 0 || dir_add(fs, dir, name, ino, 5) < 0) { ifree(fs, ino, 0); return 0; }
    return ino;
}
// a symbolic link NAME made in DIR, to the LEN bytes of TARGET: a fast one
// under 60 bytes, the target in the block pointers (as Linux makes it),
// else a block of its own. Its inode, or 0
int ext2_symlink(struct e2fs *fs, int dir, char *name, char *target, int len) {
    char ib[256];
    char *p;
    int ino, b;
    if (fs->ro || len < 1 || len >= fs->bsize || ext2_lookup(fs, dir, name)) return 0;
    if (!(ino = ialloc(fs, (dir - 1) / fs->ipg, 0))) return 0;
    inode_init(fs, ib, S_IFLNK | 511, 1);
    wr32(ib + 4, len);
    if (len < 60) memcpy(ib + 40, target, len);
    else {
        if (!(b = bmap(fs, ino, ib, 0, 1)) || !(p = bzero_get(fs, b))) {
            if (b) bfree(fs, b);
            ifree(fs, ino, 0);
            return 0;
        }
        memcpy(p, target, len);
        bput(fs, b);
    }
    if (iput(fs, ino, ib) < 0 || dir_add(fs, dir, name, ino, 7) < 0) { inode_drop(fs, ino); return 0; }
    return ino;
}
// inode IB's attribute block let go, as the inode goes: freed, or where
// other inodes share it (the same attributes), its count of them one less
// (Linux's ext2_xattr_delete_inode). A block that is not one (no magic
// 0xEA020000) is left alone: it may be another file's
static void ea_drop(struct e2fs *fs, char *ib) {
    char *p;
    int b, refs;
    if (!(b = i_eablk(ib)) || b < fs->first_data || b >= fs->blocks) return;
    if (!(p = bget(fs, b)) || rd16(p) != 0 || rd16(p + 2) != 0xEA02) return;
    refs = rd32(p + 4);
    if (refs > 1) { wr32(p + 4, refs - 1); bput(fs, b); }
    else bfree(fs, b);
    wr32(ib + 104, 0);
    wr32(ib + 28, rd32(ib + 28) - fs->spb);
}
// an inode whose last link went: its blocks, its attributes' and itself freed
static void inode_drop(struct e2fs *fs, int ino) {
    char ib[256];
    int isdir;
    if (iget(fs, ino, ib) < 0) return;
    isdir = (i_mode(ib) & S_IFMT) == S_IFDIR;
    if (!(fast_link(fs, ib) && i_size(ib) < 60)) trunc_blocks(fs, ib, 0);
    ea_drop(fs, ib);
    wr16(ib + 26, 0);
    wr32(ib + 20, e2_now(fs));                  // dtime
    iput(fs, ino, ib);
    ifree(fs, ino, isdir);
}
// NAME removed from DIR: a file's link, or an empty directory. 0, or -1
int ext2_unlink(struct e2fs *fs, int dir, char *name) {
    char ib[256];
    int ino, isdir;
    if (fs->ro || !e2_cmp(name, ".") || !e2_cmp(name, "..")) return 0 - 1;
    if (!(ino = ext2_lookup(fs, dir, name)) || iget(fs, ino, ib) < 0) return 0 - 1;
    isdir = (i_mode(ib) & S_IFMT) == S_IFDIR;
    if (isdir && !dir_empty(fs, ino)) return 0 - 1;
    if (!dir_remove(fs, dir, name)) return 0 - 1;
    if (isdir) { inode_drop(fs, ino); links_add(fs, dir, 0 - 1); return 0; }
    if (i_links(ib) <= 1) inode_drop(fs, ino);
    else links_add(fs, ino, 0 - 1);
    return 0;
}
// ---- files open with no name ----
//
// A file's last name removed while it is still open (unlink, a rename
// over it: POSIX keeps the file till its last close) leaves its inode
// with no links and its blocks where they are, on the superblock's list
// of orphans as ext3 keeps it: s_last_orphan the first, each one's dtime
// the next. At the last close the VFS frees it (ext2_orphan_drop). What
// the list still holds at a mount is freed then (orphans_free): a machine
// stopped before, or an unmount with one still open; after a stop the
// check (e2_check) frees what has no links and was on no list
static int sb_orphans(struct e2fs *fs) { return rd32(fs->sb + 232); }
static void sb_orphans_set(struct e2fs *fs, int ino) { wr32(fs->sb + 232, ino); fs->sb_dirty = 1; }
// NAME's entry removed from DIR, its file (not a directory) kept: a link
// fewer where it has others, else on the orphan list. 0, or -1
int ext2_orphan(struct e2fs *fs, int dir, char *name) {
    char ib[256];
    int ino;
    if (fs->ro || !e2_cmp(name, ".") || !e2_cmp(name, "..")) return 0 - 1;
    if (!(ino = ext2_lookup(fs, dir, name)) || iget(fs, ino, ib) < 0) return 0 - 1;
    if ((i_mode(ib) & S_IFMT) == S_IFDIR) return 0 - 1;
    if (!dir_remove(fs, dir, name)) return 0 - 1;
    if (i_links(ib) > 1) return links_add(fs, ino, 0 - 1);
    wr16(ib + 26, 0);
    wr32(ib + 12, e2_now(fs));                  // ctime
    wr32(ib + 20, sb_orphans(fs));              // dtime: the list's next
    if (iput(fs, ino, ib) < 0) return 0 - 1;
    sb_orphans_set(fs, ino);
    return 0;
}
// orphan INO's last close: off the list, and freed as an unlinked file is
void ext2_orphan_drop(struct e2fs *fs, int ino) {
    char ib[256], pb[256];
    int p, nx, n;
    if (fs->ro || iget(fs, ino, ib) < 0 || !i_mode(ib) || i_links(ib)) return;
    nx = rd32(ib + 20);
    if (sb_orphans(fs) == ino) sb_orphans_set(fs, nx);
    else {
        p = sb_orphans(fs); n = 0;
        while (p && n < fs->inodes && iget(fs, p, pb) >= 0) {
            if (rd32(pb + 20) == ino) { wr32(pb + 20, nx); iput(fs, p, pb); break; }
            p = rd32(pb + 20);
            ++n;
        }
    }
    inode_drop(fs, ino);
}
// a clean mount's orphans, left by an unmount that did not wait: freed
static void orphans_free(struct e2fs *fs) {
    char ib[256];
    int ino, n;
    n = 0;
    while ((ino = sb_orphans(fs)) && n < fs->inodes) {
        // not an orphan (a list someone else broke): the rest left to e2fsck
        if (ino < fs->first_ino || iget(fs, ino, ib) < 0 || !i_mode(ib) || i_links(ib)) break;
        sb_orphans_set(fs, rd32(ib + 20));
        inode_drop(fs, ino);
        ++n;
    }
    if (sb_orphans(fs)) sb_orphans_set(fs, 0);
    if (n) klog("ext2: %s: %d files left open with no name freed\n", blk_nm(fs->dev), n);
    if (fs->sb_dirty) e2_flush(fs);
}

// a second name NAME in DIR for inode INO (not a directory). 0, or -1
int ext2_link(struct e2fs *fs, int dir, char *name, int ino) {
    char ib[256];
    if (fs->ro || ext2_lookup(fs, dir, name) || iget(fs, ino, ib) < 0) return 0 - 1;
    if (dir_add(fs, dir, name, ino, i_ftype(ib)) < 0) return 0 - 1;
    return links_add(fs, ino, 1);
}
// OLDNAME in OLDDIR named NEWNAME in NEWDIR; one there already (a file,
// or an empty directory) goes. 0, or -1
int ext2_rename(struct e2fs *fs, int olddir, char *oldname, int newdir, char *newname) {
    return ext2_rename2(fs, olddir, oldname, newdir, newname, 0);
}
// ... with KEEP, the file NEWNAME named kept, open, as ext2_orphan keeps one
int ext2_rename2(struct e2fs *fs, int olddir, char *oldname, int newdir, char *newname, int keep) {
    char ib[256];
    int ino, isdir, t;
    if (fs->ro || !(ino = ext2_lookup(fs, olddir, oldname)) || iget(fs, ino, ib) < 0) return 0 - 1;
    isdir = (i_mode(ib) & S_IFMT) == S_IFDIR;
    if ((t = ext2_lookup(fs, newdir, newname))) {
        if (t == ino) return 0;
        if ((keep ? ext2_orphan(fs, newdir, newname) : ext2_unlink(fs, newdir, newname)) < 0) return 0 - 1;
    }
    if (dir_add(fs, newdir, newname, ino, i_ftype(ib)) < 0) return 0 - 1;
    dir_remove(fs, olddir, oldname);
    if (isdir && olddir != newdir) {
        set_dotdot(fs, ino, newdir);
        links_add(fs, olddir, 0 - 1);
        links_add(fs, newdir, 1);
    }
    return 0;
}
// inode INO's permission bits made MODE's
int ext2_chmod(struct e2fs *fs, int ino, int mode) {
    char ib[256];
    if (fs->ro || iget(fs, ino, ib) < 0) return 0 - 1;
    wr16(ib, (i_mode(ib) & S_IFMT) | (mode & 4095));
    wr32(ib + 12, e2_now(fs));
    return iput(fs, ino, ib);
}
// what stat says of inode INO: out[0] mode, [1] size, [2] links, [3] uid,
// [4] gid, [5] mtime, [6] atime, [7] ctime. 0, or -1
// a file's whole size (i_fsize): -1 if its inode cannot be read
c4off ext2_size(struct e2fs *fs, int ino) {
    char ib[256];
    if (iget(fs, ino, ib) < 0) return 0 - 1;
    return i_fsize(ib);
}
int ext2_stat(struct e2fs *fs, int ino, int *out) {
    char ib[256];
    if (iget(fs, ino, ib) < 0) return 0 - 1;
    out[0] = i_mode(ib); out[1] = C4OFF_WORD(i_fsize(ib)); out[2] = i_links(ib);
    // uid and gid, their high halves too (Linux's osd2, l_i_uid_high and l_i_gid_high)
    out[3] = rd16(ib + 2) | (rd16(ib + 120) << 16); out[4] = rd16(ib + 24) | (rd16(ib + 122) << 16);
    out[5] = rd32(ib + 16);
    out[6] = rd32(ib + 8); out[7] = rd32(ib + 12);
    return 0;
}
// inode INO's owner and group set (-1 leaves one), their high halves too;
// its change time now: chown. 0, or -1
int ext2_chown(struct e2fs *fs, int ino, int uid, int gid) {
    char ib[256];
    if (fs->ro || iget(fs, ino, ib) < 0) return 0 - 1;
    if (uid != 0 - 1) { wr16(ib + 2, uid); wr16(ib + 120, uid >> 16); }
    if (gid != 0 - 1) { wr16(ib + 24, gid); wr16(ib + 122, gid >> 16); }
    wr32(ib + 12, e2_now(fs));
    return iput(fs, ino, ib);
}
// inode INO's access and modification times set (-1 leaves one), its
// change time now: utime. 0, or -1
int ext2_utime(struct e2fs *fs, int ino, int atime, int mtime) {
    char ib[256];
    if (fs->ro || iget(fs, ino, ib) < 0) return 0 - 1;
    if (atime != 0 - 1) wr32(ib + 8, atime);
    if (mtime != 0 - 1) wr32(ib + 16, mtime);
    wr32(ib + 12, e2_now(fs));
    return iput(fs, ino, ib);
}
// the filesystem's counts: out[0] block size, [1] blocks, [2] free, [3]
// inodes, [4] free, [5] read-only
// could inode INO be BYTES long: the blocks it would need then, its
// indirect ones counted generously, less those it has (ext2_write reuses
// them), against the disk's free ones. 1 or 0. vfs.c asks before a disk's
// file held in RAM grows, so that a full disk refuses the write instead
// of the write-back failing at the close, with nobody told
int ext2_room(struct e2fs *fs, int ino, int bytes) {
    char ib[256];
    int n, need, have;
    if (fs->ro || bytes < 0 || iget(fs, ino, ib) < 0) return 0;
    n = (bytes + fs->bsize - 1) / fs->bsize;
    need = n;
    if (n > E2_NDIR) need = need + 2 * (n / (fs->bsize / 4)) + 3;
    have = rd32(ib + 28) / fs->spb - (i_eablk(ib) ? 1 : 0);
    // what the write-behind's runs keep back is not free (vfs.c, vfs_wb_held)
    return need - have <= rd32(fs->sb + 12) - vfs_wb_held(fs);
}
void ext2_statfs(struct e2fs *fs, int *out) {
    out[0] = fs->bsize; out[1] = fs->blocks; out[2] = rd32(fs->sb + 12);
    out[3] = fs->inodes; out[4] = rd32(fs->sb + 16); out[5] = fs->ro;
}
char *ext2_label(struct e2fs *fs) { return fs->sb + 120; }
int ext2_dev(struct e2fs *fs) { return fs->dev; }

// inode INO's size made SIZE where that is more, and no block made or
// written: a hole to there (a sparse guest image, vm create's: plan-2gb
// A5). 0, or -1
int ext2_grow(struct e2fs *fs, int ino, c4off size) {
    char ib[256];
    if (fs->ro || size < 0) return 0 - 1;
    if (iget(fs, ino, ib) < 0) return 0 - 1;
    if (size <= i_fsize(ib)) return 0;
    // no longer than its blocks can map: EFBIG
    if ((size + fs->bsize - 1) / fs->bsize > e2_maxblk(fs)) return 0 - 27;
#ifdef C4IX_LFS
    wr32(ib + 4, (int)(size & 0xFFFFFFFFll));
    wr32(ib + 108, (int)(size >> 32));
#else
    wr32(ib + 4, size);
    wr32(ib + 108, 0);
#endif
    wr32(ib + 16, e2_now(fs));                  // mtime
    wr32(ib + 12, e2_now(fs));                  // ctime
    return iput(fs, ino, ib) < 0 ? 0 - 1 : 0;
}

// how far the hole at file block L goes at least, from what IB's tree
// has: to the end of the indirect block that is missing, where one is;
// else 1 (L is a hole in an indirect block that is there, or a direct one)
static int hole_span(struct e2fs *fs, char *ib, int l) {
    int ppb, b, i;
    char *p;
    ppb = fs->ppb;
    if (l < E2_NDIR) return 1;
    l = l - E2_NDIR;
    if (l < ppb) return rd32(ib + 40 + 12 * 4) ? 1 : ppb - l;
    l = l - ppb;
    if (l < ppb * ppb) {
        if (!(b = rd32(ib + 40 + 13 * 4))) return ppb * ppb - l;
        if (!(p = bget(fs, b))) return 1;
        return rd32(p + (l / ppb) * 4) ? 1 : ppb - l % ppb;
    }
    l = l - ppb * ppb;
    if (!(b = rd32(ib + 40 + 14 * 4))) return 1 << 30;   // the rest of the file, as much as an int says
    if (!(p = bget(fs, b))) return 1;
    i = l / (ppb * ppb);
    if (!(b = rd32(p + i * 4))) return ppb * ppb - l % (ppb * ppb);
    if (!(p = bget(fs, b))) return 1;
    return rd32(p + ((l / ppb) % ppb) * 4) ? 1 : ppb - l % ppb;
}
// how many of inode INO's file blocks from LBN are a hole, one after
// another, MAX at most (0: LBN is there; SYS_FHOLE), or -1
int ext2_hole_run(struct e2fs *fs, int ino, int lbn, int max) {
    char ib[256];
    int n, s;
    if (lbn < 0 || max < 1) return 0 - 1;
    if (iget(fs, ino, ib) < 0) return 0 - 1;
    n = 0;
    while (n < max && !bmap(fs, ino, ib, lbn + n, 0)) {
        s = hole_span(fs, ib, lbn + n);
        if (s > max - n) s = max - n;
        n = n + s;
    }
    return n;
}

// file blocks LBN to LBN + N - 1 of inode INO made where it has none, and
// their bytes NOT written: what the disk had stays in them until the
// caller writes them (the hypervisor, the MB of a sparse guest image a
// guest wrote into: plan-2gb A5). A data block is never in the cache
// here (bmap zeroes only an indirect block), so nothing of the cache's is
// written over them later. Inside the file's size only. How many are
// there now (N), or -1, or -28 (ENOSPC) when the disk filled first
int ext2_falloc(struct e2fs *fs, int ino, int lbn, int n) {
    char ib[256];
    char *z;
    c4off nb;
    int k, b, nf, i, fresh[64];
    if (fs->ro || lbn < 0 || n < 1) return 0 - 1;
    if (iget(fs, ino, ib) < 0) return 0 - 1;
    nb = (i_fsize(ib) + fs->bsize - 1) / fs->bsize;
    if ((c4off)lbn + n > nb) return 0 - 1;
    if (n > 64) return 0 - 1;                   // (the hypervisor's piece: 64 at 1 KB blocks, 16 at 4 KB)
    k = 0; nf = 0;
    while (k < n) {
        if (!(b = bmap(fs, ino, ib, lbn + k, 0))) {
            if (!(b = bmap(fs, ino, ib, lbn + k, 1))) break;
            fresh[nf] = b; ++nf;
        }
        ++k;
    }
    // the disk filled part-way: what this call made is zeroed on the disk
    // (not in the cache, which never has them), so none of it shows what
    // the blocks held before if the caller never writes them
    if (k < n && nf && (z = vfs_malloc(fs->bsize))) {
        memset(z, 0, fs->bsize);
        i = 0;
        while (i < nf) { blk_write(fs->dev, fresh[i] * fs->spb, fs->spb, z); ++i; }
        free(z);
    }
    if (iput(fs, ino, ib) < 0) return 0 - 1;
    return k < n ? 0 - 28 : n;
}
// the filesystem block of INO's LBNth, 0 for a hole or past its end, -1 if
// INO cannot be read; *SPB its sectors a block (sys.c SYS_FMAP)
int ext2_fmap(struct e2fs *fs, int ino, int lbn, int *spb) {
    char ib[256];
    *spb = fs->spb;
    if (lbn < 0 || iget(fs, ino, ib) < 0) return 0 - 1;
    return bmap(fs, ino, ib, lbn, 0);
}
// the block whose slots map file block LBN, and the slot in it: 0 for the
// inode's own (*I its direct slot), -1 for none (a hole of indirect blocks)
static int fleaf(struct e2fs *fs, char *ib, int lbn, int *i) {
    int ppb, b, top, idx;
    ppb = fs->ppb;
    if (lbn < E2_NDIR) { *i = lbn; return 0; }
    lbn = lbn - E2_NDIR;
    if (lbn < ppb) { top = 12; idx = 1; }
    else if (lbn - ppb < ppb * ppb) { lbn = lbn - ppb; top = 13; idx = 2; }
    else { lbn = lbn - ppb - ppb * ppb; top = 14; idx = 3; }
    b = rd32(ib + 40 + top * 4);
    if (!b) return 0 - 1;
    if (idx == 3) { b = slot(fs, b, lbn / (ppb * ppb), 0, 0, ib, 0); if (!b) return 0 - 1; lbn = lbn % (ppb * ppb); }
    if (idx >= 2) { b = slot(fs, b, lbn / ppb, 0, 0, ib, 0); if (!b) return 0 - 1; lbn = lbn % ppb; }
    *i = lbn;
    return b;
}
// ext2_fmap's block, and in *RUN how many file blocks from LBN (MAX at
// most) lie one after another on the disk from it: each leaf's slots read
// in a row, a leaf at a time, so a disk image's map is a call a run, not
// a bmap a block (vm's extents: 577,000 calls for a 2 GB image and its
// swap took a minute at VM 0's pace, 2026-12-06)
int ext2_fmap_run(struct e2fs *fs, int ino, int lbn, int max, int *spb, int *run) {
    char ib[256], *p;
    int b, n, lf, i;
    *spb = fs->spb;
    *run = 0;
    if (lbn < 0 || iget(fs, ino, ib) < 0) return 0 - 1;
    if (!(b = bmap(fs, ino, ib, lbn, 0))) return 0;
    n = 1;
    while (n < max) {
        if ((lf = fleaf(fs, ib, lbn + n, &i)) < 0) break;
        if (!lf) {
            if (rd32(ib + 40 + i * 4) != b + n) break;
            ++n;
            continue;
        }
        if (!(p = bget(fs, lf))) break;
        while (n < max && i < fs->ppb && rd32(p + i * 4) == b + n) { ++n; ++i; }
        if (n < max && i < fs->ppb) break;
    }
    *run = n;
    return b;
}
int ext2_ro(struct e2fs *fs) { return fs->ro; }

// ---- mounting ----

// DEV's ext2 filesystem, mounted (read-only where RO, or where it has a
// feature that wants it): the filesystem, or 0 with why in the log
// do devices A and B share sectors: the same one, or a disk and a partition of it
static int e2_overlap(int a, int b) {
    if (a == b) return 1;
    if (a < 8 && blk_disk(b) == a) return 1;
    if (b < 8 && blk_disk(a) == b) return 1;
    return 0;
}


// ---- the check: a disk not unmounted cleanly, at its mount ----
//
// What e2fsck -p does without asking, so that a machine stopped part way
// (the power cut, a VM stopped, c4pc's guests stopped at once) leaves a
// disk that adds up again before it is used:
//   1. every inode in use (a mode, links, no deletion time) and the blocks
//      it reaches, through its indirect blocks, marked; a pointer past the
//      disk cleared; a block two inodes claim counted (said, not mended)
//   2. every directory's entries: one naming a free inode removed; the
//      references to each inode counted ("." and ".." among them)
//   3. the bitmaps and every group's and the superblock's counts made what
//      1 found: blocks leaked freed, blocks in use marked
//   4. an inode in use that no entry names put in /lost+found as #INO;
//      then each inode's link count its references
// Said on the console, as the boot goes (kprintf). Not done: a directory's
// own structure mended, a block two inodes claim given to one.
static int has_super(int g);
static int e2_flush(struct e2fs *fs);
static char *ck_bm;            // the blocks found in use, a bit each
static char *ck_st;            // each inode: 0 free, 1 a file, 2 a directory, 3 reserved
static char *ck_ref;           // each inode's references, two bytes
static char *ck_lvl[4];        // an indirect block of each level, read
static int ck_dup, ck_bad, ck_ents, ck_quiet;

static int ck_get(int i) { return (ck_ref[2 * i] & 255) | (ck_ref[2 * i + 1] & 255) << 8; }
static void ck_set(int i, int v) { if (v > 65535) v = 65535; ck_ref[2 * i] = v; ck_ref[2 * i + 1] = v >> 8; }
static void ck_mark(int b) {
    if (ck_bm[b >> 3] & (1 << (b & 7))) { if (!ck_quiet) ++ck_dup; return; }
    ck_bm[b >> 3] = ck_bm[b >> 3] | (1 << (b & 7));
}
static int ck_valid(struct e2fs *fs, int b) { return b >= fs->first_data && b < fs->blocks; }
// indirect block B of LEVEL (1 single), and the blocks under it, marked;
// a pointer past the disk cleared
static void ck_walk(struct e2fs *fs, int b, int level) {
    char *p;
    int k, c, ch;
    ck_mark(b);
    p = ck_lvl[level];
    if (bread_to(fs, b, 1, p) < 0) return;
    ch = 0; k = 0;
    while (k < fs->ppb) {
        c = rd32(p + 4 * k);
        if (c) {
            if (!ck_valid(fs, c)) { wr32(p + 4 * k, 0); ++ck_bad; ch = 1; }
            else if (level > 1) ck_walk(fs, c, level - 1);     // (its buffer is the level below's)
            else ck_mark(c);
        }
        ++k;
    }
    if (ch && !fs->ro) bwrite_from(fs, b, 1, p);
}
// the references to each inode counted from every directory's entries; an
// entry naming an inode not in use removed
static void ck_count(struct e2fs *fs) {
    char ib[256];
    char *p;
    int ino, nb, lbn, b, off, e, rl;
    memset(ck_ref, 0, 2 * (fs->inodes + 1));
    ino = 1;
    while (ino <= fs->inodes) {
        if (ck_st[ino] == 2 && iget(fs, ino, ib) >= 0) {
            nb = (i_size(ib) + fs->bsize - 1) / fs->bsize;
            lbn = 0;
            while (lbn < nb) {
                if ((b = bmap(fs, ino, ib, lbn, 0)) && (p = bget(fs, b))) {
                    off = 0;
                    while (off + 8 <= fs->bsize) {
                        e = rd32(p + off); rl = rd16(p + off + 4);
                        if (rl < 8 || (rl & 3) || off + rl > fs->bsize) break;    // a broken block: the rest left
                        if (e) {
                            if (e > fs->inodes || !ck_st[e]) { wr32(p + off, 0); bput(fs, b); ++ck_ents; }
                            else ck_set(e, ck_get(e) + 1);
                        }
                        off = off + rl;
                    }
                }
                ++lbn;
            }
        }
        ++ino;
    }
}
static void ck_num(char *to, int v) {
    char t[12];
    int n, k;
    n = 0;
    if (!v) t[n++] = '0';
    while (v) { t[n++] = '0' + v % 10; v = v / 10; }
    k = 0;
    while (n) { to[k] = t[--n]; ++k; }
    to[k] = 0;
}
static void ck_free() {
    int k;
    if (ck_bm) free(ck_bm);
    if (ck_st) free(ck_st);
    if (ck_ref) free(ck_ref);
    k = 1; while (k < 4) { if (ck_lvl[k]) free(ck_lvl[k]); ck_lvl[k] = 0; ++k; }
    ck_bm = 0; ck_st = 0; ck_ref = 0;
}
static void e2_check(struct e2fs *fs) {
    char ib[256], name[16];
    char *bm;
    int ino, mode, used, k, b, g, base, nb, rsv, itb, fb, fi, dirs, tfb, tfi, on, old, nfixb, nfixi, lf, orph, links, ft;
    kprintf("ext2: %s was not unmounted cleanly: checking it...\n", blk_nm(fs->dev));
    ck_bm = vfs_malloc(fs->blocks / 8 + 1);
    ck_st = vfs_malloc(fs->inodes + 1);
    ck_ref = vfs_malloc(2 * (fs->inodes + 1));
    ck_lvl[1] = vfs_malloc(fs->bsize); ck_lvl[2] = vfs_malloc(fs->bsize); ck_lvl[3] = vfs_malloc(fs->bsize);
    if (!ck_bm || !ck_st || !ck_ref || !ck_lvl[1] || !ck_lvl[2] || !ck_lvl[3]) {
        kprintf("ext2: %s: no memory to check it: e2fsck it when you can\n", blk_nm(fs->dev));
        ck_free();
        return;
    }
    memset(ck_bm, 0, fs->blocks / 8 + 1);
    memset(ck_st, 0, fs->inodes + 1);
    ck_dup = 0; ck_bad = 0; ck_ents = 0; ck_quiet = 0;
    // the groups' own blocks: the superblock and descriptors (and those
    // kept for growing: resize_inode), the bitmaps, the inode tables
    b = 0; while (b < fs->first_data) { ck_mark(b); ++b; }
    rsv = (rd32(fs->sb + 92) & 0x10) ? rd16(fs->sb + 206) : 0;
    itb = (fs->ipg * fs->isize + fs->bsize - 1) / fs->bsize;
    g = 0;
    while (g < fs->ngroups) {
        base = fs->first_data + g * fs->bpg;
        if (!fs->sparse || has_super(g)) { k = 0; while (k < 1 + fs->gdt_blocks + rsv && base + k < fs->blocks) { ck_mark(base + k); ++k; } }
        ck_mark(rd32(gd(fs, g))); ck_mark(rd32(gd(fs, g) + 4));
        k = 0; while (k < itb) { ck_mark(rd32(gd(fs, g) + 8) + k); ++k; }
        ++g;
    }
    // 1: the inodes, and their blocks
    kprintf("ext2: %s: 1, the inodes (%d) and their blocks\n", blk_nm(fs->dev), fs->inodes);
    ino = 1;
    while (ino <= fs->inodes) {
        if (iget(fs, ino, ib) < 0) { ++ino; continue; }
        mode = i_mode(ib);
        used = mode && i_links(ib) > 0 && !rd32(ib + 20);
        // a file with no links freed here (an orphan on no list): its
        // dtime, or e2fsck finds a deleted inode with none
        if (mode && !i_links(ib) && !rd32(ib + 20) && ino >= fs->first_ino) { wr32(ib + 20, e2_now(fs)); iput(fs, ino, ib); }
        if (ino < fs->first_ino && ino != E2_ROOT) { ck_st[ino] = 3; if (ino != 7) used = 0; }
        else if (used) ck_st[ino] = (mode & S_IFMT) == S_IFDIR ? 2 : 1;
        // its attribute block: marked once, however many inodes share it
        if (used && (b = i_eablk(ib)) && ck_valid(fs, b)) ck_bm[b >> 3] = ck_bm[b >> 3] | (1 << (b & 7));
        if (used && !fast_link(fs, ib)) {
            ck_quiet = ino == 7;                 // resize_inode's blocks are the groups' kept ones
            on = 0; k = 0;
            while (k < 15) {
                b = rd32(ib + 40 + 4 * k);
                if (b) {
                    if (!ck_valid(fs, b)) { wr32(ib + 40 + 4 * k, 0); ++ck_bad; on = 1; }
                    else if (k < E2_NDIR) ck_mark(b);
                    else ck_walk(fs, b, k - 11);
                }
                ++k;
            }
            if (on && !fs->ro) iput(fs, ino, ib);
            ck_quiet = 0;
        }
        ++ino;
    }
    // 2: the directories' entries
    kprintf("ext2: %s: 2, the directories\n", blk_nm(fs->dev));
    ck_count(fs);
    // 3: the bitmaps and the counts, as found
    kprintf("ext2: %s: 3, the bitmaps and counts\n", blk_nm(fs->dev));
    nfixb = 0; nfixi = 0; tfb = 0; tfi = 0;
    g = 0;
    while (g < fs->ngroups) {
        base = fs->first_data + g * fs->bpg;
        nb = fs->blocks - base; if (nb > fs->bpg) nb = fs->bpg;
        fb = 0; fi = 0; dirs = 0;
        if ((bm = bget(fs, rd32(gd(fs, g))))) {
            on = 0; k = 0;
            while (k < nb) {
                b = base + k;
                if (ck_bm[b >> 3] & (1 << (b & 7))) { if (!(bm[k >> 3] & (1 << (k & 7)))) { bm[k >> 3] = bm[k >> 3] | (1 << (k & 7)); ++nfixb; on = 1; } }
                else { ++fb; if (bm[k >> 3] & (1 << (k & 7))) { bm[k >> 3] = bm[k >> 3] & ~(1 << (k & 7)); ++nfixb; on = 1; } }
                ++k;
            }
            if (on) bput(fs, rd32(gd(fs, g)));
        }
        if ((bm = bget(fs, rd32(gd(fs, g) + 4)))) {
            on = 0; k = 0;
            while (k < fs->ipg) {
                ino = g * fs->ipg + k + 1;
                old = bm[k >> 3] & (1 << (k & 7));
                if (ck_st[ino] == 2) ++dirs;
                if (ck_st[ino]) { if (!old) { bm[k >> 3] = bm[k >> 3] | (1 << (k & 7)); ++nfixi; on = 1; } }
                else { ++fi; if (old) { bm[k >> 3] = bm[k >> 3] & ~(1 << (k & 7)); ++nfixi; on = 1; } }
                ++k;
            }
            if (on) bput(fs, rd32(gd(fs, g) + 4));
        }
        if (rd16(gd(fs, g) + 12) != fb || rd16(gd(fs, g) + 14) != fi || rd16(gd(fs, g) + 16) != dirs) {
            wr16(gd(fs, g) + 12, fb); wr16(gd(fs, g) + 14, fi); wr16(gd(fs, g) + 16, dirs);
            gd_put(fs, g);
        }
        tfb = tfb + fb; tfi = tfi + fi;
        ++g;
    }
    wr32(fs->sb + 12, tfb); wr32(fs->sb + 16, tfi);
    fs->sb_dirty = 1;
    e2_flush(fs);
    // 4: what no entry names, into lost+found; the link counts
    kprintf("ext2: %s: 4, lost files and link counts\n", blk_nm(fs->dev));
    lf = ext2_lookup(fs, E2_ROOT, "lost+found");
    if (lf && ck_st[lf] != 2) lf = 0;
    orph = 0;
    ino = fs->first_ino;
    while (ino <= fs->inodes) {
        if ((ck_st[ino] == 1 || ck_st[ino] == 2) && !ck_get(ino) && ino != lf) {
            if (!lf && (lf = ext2_mkdir(fs, E2_ROOT, "lost+found", 448))) ck_st[lf] = 2;
            if (lf && iget(fs, ino, ib) >= 0) {
                mode = i_mode(ib) & S_IFMT;
                ft = mode == S_IFDIR ? 2 : mode == S_IFLNK ? 7 : 1;
                name[0] = '#'; ck_num(name + 1, ino);
                if (dir_add(fs, lf, name, ino, ft) >= 0) { if (mode == S_IFDIR) set_dotdot(fs, ino, lf); ++orph; }
            }
        }
        ++ino;
    }
    if (orph) ck_count(fs);
    links = 0;
    ino = 1;
    while (ino <= fs->inodes) {
        if ((ck_st[ino] == 1 || ck_st[ino] == 2) && ck_get(ino) && iget(fs, ino, ib) >= 0 && i_links(ib) != ck_get(ino)) {
            wr16(ib + 26, ck_get(ino));
            iput(fs, ino, ib);
            ++links;
        }
        ++ino;
    }
    e2_flush(fs);
    kprintf("ext2: %s: checked: %d blocks' and %d inodes' bits put right, %d entries of free inodes removed,\n",
        blk_nm(fs->dev), nfixb, nfixi, ck_ents);
    kprintf("ext2: %s:   %d pointers past the disk cleared, %d link counts set, %d lost files in /lost+found\n",
        blk_nm(fs->dev), ck_bad, links, orph);
    if (ck_dup) kprintf("ext2: %s:   %d blocks claimed twice: e2fsck it when you can\n", blk_nm(fs->dev), ck_dup);
    ck_free();
}

struct e2fs *ext2_mount(int dev, int ro) {
    struct e2fs *fs;
    char *sb;
    int i, inc, roc, n, unclean;
    i = 0;
    while (i < E2_MAXFS) {
        if (e2_mounts[i].used && e2_overlap(e2_mounts[i].dev, dev)) { klog("ext2: %s: mounted already, or a disk or partition it is on\n", blk_nm(dev)); return 0; }
        ++i;
    }
    i = 0;
    while (i < E2_MAXFS && e2_mounts[i].used) ++i;
    if (i == E2_MAXFS) { klog("ext2: %s: no room for another mount\n", blk_nm(dev)); return 0; }
    fs = &e2_mounts[i];
    memset((char *)fs, 0, sizeof(struct e2fs));
    if (!(sb = vfs_malloc(1024))) return 0;
    if (blk_read(dev, 2, 2, sb) < 0 || rd16(sb + 56) != E2_MAGIC) {
        klog("ext2: %s: no ext2 filesystem there\n", blk_nm(dev));
        free(sb);
        return 0;
    }
    fs->dev = dev;
    fs->sb = sb;
    fs->ro = ro || (blk_flags(dev) & 1);
    inc = rd32(sb + 96);
    roc = rd32(sb + 100);
    if (rd32(sb + 76) >= 1 && (inc & ~E2_INCOMPAT_KNOWN)) {
        klog("ext2: %s: features this cannot read (incompat 0x%x: ext4's, or a journal to recover)\n", blk_nm(dev), inc);
        free(sb);
        return 0;
    }
    if (rd32(sb + 76) >= 1 && (roc & ~E2_RO_KNOWN) && !fs->ro) {
        klog("ext2: %s: read-only: features this cannot write (ro_compat 0x%x)\n", blk_nm(dev), roc);
        fs->ro = 1;
    }
    if ((rd32(sb + 92) & E2_COMPAT_JOURNAL) && !fs->ro) {
        klog("ext2: %s: read-only: it has a journal (ext3), which this does not keep\n", blk_nm(dev));
        fs->ro = 1;
    }
    fs->bsize = 1024 << rd32(sb + 24);
    if (fs->bsize < 1024 || fs->bsize > 4096) { klog("ext2: %s: blocks of %d bytes\n", blk_nm(dev), fs->bsize); free(sb); return 0; }
    fs->spb = fs->bsize / 512;
    fs->ppb = fs->bsize / 4;
    fs->inodes = rd32(sb);
    fs->blocks = rd32(sb + 4);
    fs->first_data = rd32(sb + 20);
    fs->bpg = rd32(sb + 32);
    fs->ipg = rd32(sb + 40);
    fs->isize = 128; fs->first_ino = 11;
    if (rd32(sb + 76) >= 1) { fs->isize = rd16(sb + 88); fs->first_ino = rd32(sb + 84); }
    fs->filetype = (inc & E2_INCOMPAT_FILETYPE) != 0;
    fs->sparse = (roc & E2_RO_SPARSE) != 0;
    if (fs->bpg <= 0 || fs->ipg <= 0 || fs->isize < 128 || fs->isize > fs->bsize) { klog("ext2: %s: a superblock that does not add up\n", blk_nm(dev)); free(sb); return 0; }
    fs->ngroups = (fs->blocks - fs->first_data + fs->bpg - 1) / fs->bpg;
    n = (fs->ngroups * 32 + fs->bsize - 1) / fs->bsize;
    fs->gdt_blocks = n;
    if (!(fs->gdt = vfs_malloc(n * fs->bsize)) || bread_to(fs, fs->first_data + 1, n, fs->gdt) < 0) {
        klog("ext2: %s: its group descriptors cannot be read\n", blk_nm(dev));
        free(sb);
        return 0;
    }
    fs->base_time = rd32(sb + 48);
    if (rd32(sb + 44) > fs->base_time) fs->base_time = rd32(sb + 44);
    fs->base_time = fs->base_time - __time() / 1000;
    if (!(rd16(sb + 58) & 1) && fs->ro) klog("ext2: %s: not unmounted cleanly last time: e2fsck it when you can\n", blk_nm(dev));
    fs->hint = 0;
    fs->sb_when = __time();
    if ((fs->gd_dirty = vfs_malloc(fs->gdt_blocks + 1))) memset(fs->gd_dirty, 0, fs->gdt_blocks + 1);
    // a disk that takes discards: the blocks freed noted (plan-trim)
    if (!fs->ro && blk_can_discard(dev)) fs->trim = (int *)vfs_malloc(E2_TRIMS * 2 * sizeof(int));
    fs->used = 1;
    // its orphans freed from their list (each given its dtime, as e2fsck
    // wants a deleted inode); not unmounted cleanly: then checked, and put
    // right, before it is used -- what has no links and was on no list
    // freed with the rest the check finds unused
    if (!fs->ro) { unclean = !(rd16(sb + 58) & 1); orphans_free(fs); if (unclean) e2_check(fs); }
    if (!fs->ro) {
        // mounted: not clean until it is unmounted, and counted
        wr16(sb + 58, rd16(sb + 58) & ~1);
        wr16(sb + 52, rd16(sb + 52) + 1);
        wr32(sb + 44, e2_now(fs));
        sb_write(fs);
        blk_flush(dev);
    }
    return fs;
}
// the superblock's counts written, where they changed: after each
// operation, so a machine stopped between two leaves them right
// is block B one of the bitmaps
static int is_bitmap(struct e2fs *fs, int b) {
    int g;
    g = 0;
    while (g < fs->ngroups) { if (rd32(gd(fs, g)) == b || rd32(gd(fs, g) + 4) == b) return 1; ++g; }
    return 0;
}
// what FS changed, written: the bitmaps, the other cached blocks, the
// group descriptors. 0, or -1 if the disk refused one
static int e2_flush(struct e2fs *fs) {
    int i, j, pass, bad, per, k, n, t, ord[E2_CACHE];
    char *run;
    bad = 0;
    pass = 0;
    // a run's buffer: adjacent blocks (a group's two bitmaps, an inode
    // table's) in one command
    run = vfs_malloc(E2_RUNBLKS * fs->bsize);
    while (pass < 2) {
        // the pass's blocks, by number
        n = 0;
        i = 0;
        while (i < E2_CACHE) {
            if (c_fs[i] == fs && c_dirty[i] && (pass || is_bitmap(fs, c_blk[i]))) {
                j = n;
                while (j > 0 && c_blk[ord[j - 1]] > c_blk[i]) { ord[j] = ord[j - 1]; --j; }
                ord[j] = i;
                ++n;
            }
            ++i;
        }
        i = 0;
        while (i < n) {
            k = 1;
            while (run && i + k < n && k < E2_RUNBLKS && c_blk[ord[i + k]] == c_blk[ord[i]] + k) ++k;
            if (k == 1) {
                if (bwrite_from(fs, c_blk[ord[i]], 1, c_data[ord[i]]) < 0) bad = 1; else c_dirty[ord[i]] = 0;
            } else {
                t = 0;
                while (t < k) { memcpy(run + t * fs->bsize, c_data[ord[i + t]], fs->bsize); ++t; }
                if (bwrite_from(fs, c_blk[ord[i]], k, run) < 0) bad = 1;
                else { t = 0; while (t < k) { c_dirty[ord[i + t]] = 0; ++t; } }
            }
            i = i + k;
        }
        ++pass;
    }
    if (run) free(run);
    if (fs->gd_dirty) {
        per = fs->bsize / 32;
        k = 0;
        while (k < fs->gdt_blocks) {
            if (fs->gd_dirty[k]) {
                if (bwrite_from(fs, fs->first_data + 1 + k, 1, fs->gdt + k * fs->bsize) < 0) bad = 1; else fs->gd_dirty[k] = 0;
            }
            ++k;
        }
    }
    return bad ? 0 - 1 : 0;
}
// the operation's changes: committed within E2_COMMIT_MS (above)
int ext2_commit(struct e2fs *fs) {
    if (fs->ro) return 0;
    if (E2_COMMIT_MS > 0 && !fs->commit_now) {
        fs->owed = 1;
        if (!ext2_commit_due) { ext2_commit_due = __time() + E2_COMMIT_MS; if (!ext2_commit_due) ext2_commit_due = 1; }
        return 0;
    }
    return ext2_commit_now(fs);
}
// every commit that waits, made: its time has come (vfs_e2_tick)
void ext2_commit_owed() {
    int i;
    ext2_commit_due = 0;
    i = 0;
    while (i < E2_MAXFS) { if (e2_mounts[i].used && e2_mounts[i].owed) ext2_commit_now(&e2_mounts[i]); ++i; }
}
int ext2_commit_now(struct e2fs *fs) {
    int r;
    if (fs->ro) return 0;
    r = e2_flush(fs);
    if (!r) { fs->owed = 0; fs->commit_now = 0; freed_clear(fs); }
    if (!r && fs->ntrim) trim_send(fs);         // the blocks it freed, once the disk has the bitmaps
    if (fs->sb_dirty && (__time() - fs->sb_when >= 1000 || __time() < fs->sb_when) && sb_write(fs) < 0) r = 0 - 1;
    return r;
}
int ext2_sync(struct e2fs *fs) {
    if (fs->ro) return 0;
    if (!e2_flush(fs)) { fs->owed = 0; fs->commit_now = 0; freed_clear(fs); if (fs->ntrim) trim_send(fs); }
    if (fs->sb_dirty) sb_write(fs);
    return blk_flush(fs->dev);
}
int ext2_umount(struct e2fs *fs) {
    if (!fs->ro) {
        if (!e2_flush(fs) && fs->ntrim) trim_send(fs);
        wr16(fs->sb + 58, rd16(fs->sb + 58) | 1);   // clean
        sb_write(fs);
        blk_flush(fs->dev);
    }
    cache_drop(fs);
    freed_clear(fs);
    fs->owed = 0; fs->commit_now = 0;
    free(fs->sb); free(fs->gdt);
    if (fs->gd_dirty) free(fs->gd_dirty);
    fs->gd_dirty = 0;
    if (fs->trim) free((char *)fs->trim);
    fs->trim = 0; fs->ntrim = 0;
    fs->used = 0;
    return 0;
}

// ---- making one: mkfs ----

// does group G hold a copy of the superblock (sparse_super: 0, 1, and the
// powers of 3, 5 and 7)
static int has_super(int g) {
    int p;
    if (g < 2) return 1;
    p = 3; while (p < g) p = p * 3; if (p == g) return 1;
    p = 5; while (p < g) p = p * 5; if (p == g) return 1;
    p = 7; while (p < g) p = p * 7; if (p == g) return 1;
    return 0;
}
static void bit_set(char *bm, int n) { bm[n >> 3] = bm[n >> 3] | (1 << (n & 7)); }

// DEV made an empty ext2 filesystem of BSIZE-byte blocks (1024, 2048 or
// 4096; 0: 1024 under 512 MB, else 4096), named LABEL: a root directory
// and lost+found. 0, or -1 with why in the log
int ext2_mkfs(int dev, int bsize, char *label) {
    char *sb, *gdt, *bm, *zero, *ib, *p;
    int sectors, blocks, spb, first, bpg, ngroups, ipg, ipb, itb, gdtb, g, base, nb, used, k, i, t;
    int free_b, free_i, rootb, lfb, inodes, ok, rsv;
    sectors = blk_sectors(dev);
    if (sectors <= 0 || (blk_flags(dev) & 1)) { klog("ext2: %s: not a disk that can be written\n", blk_nm(dev)); return 0 - 1; }
    i = 0;
    while (i < E2_MAXFS) {
        if (e2_mounts[i].used && e2_overlap(e2_mounts[i].dev, dev)) { klog("ext2: %s: mounted, or a partition of it: unmount it first\n", blk_nm(dev)); return 0 - 1; }
        ++i;
    }
    if (!bsize) bsize = sectors < 1048576 ? 1024 : 4096;
    if (bsize != 1024 && bsize != 2048 && bsize != 4096) return 0 - 1;
    spb = bsize / 512;
    blocks = sectors / spb;
    first = bsize == 1024 ? 1 : 0;
    bpg = bsize * 8;
    ngroups = (blocks - first + bpg - 1) / bpg;
    ipb = bsize / 128;
    // an inode for every 8 KB on a disk under 1 GB, 16 KB under 16 GB (as
    // mke2fs), 64 KB past that: a 20 GB disk at 8 KB had 2.5 million, 320 MB
    // of inode tables for mkfs to write; at least 16 a group, at most a
    // bitmap's worth
    k = blocks / 1024 * (bsize / 1024);         // the MB
    k = k < 1024 ? 8 : k < 16384 ? 16 : 64;     // KB an inode
    inodes = blocks / k * (bsize / 1024);
    ipg = (inodes + ngroups - 1) / ngroups;
    ipg = (ipg + ipb - 1) / ipb * ipb;
    if (ipg < 16) ipg = 16;
    if (ipg > bsize * 8) ipg = bsize * 8;
    itb = ipg / ipb;
    gdtb = (ngroups * 32 + bsize - 1) / bsize;
    // a last group too small for its own metadata is left off
    nb = blocks - first - (ngroups - 1) * bpg;
    if (ngroups > 1 && nb < (has_super(ngroups - 1) ? 1 + gdtb : 0) + 2 + itb + 16) {
        --ngroups;
        blocks = first + ngroups * bpg;
    }
    if (blocks < 64) { klog("ext2: %s: too small\n", blk_nm(dev)); return 0 - 1; }
    if (!(sb = vfs_malloc(1024)) || !(gdt = vfs_malloc(gdtb * bsize)) || !(bm = vfs_malloc(bsize)) ||
        !(zero = vfs_malloc(bsize * 16)) || !(ib = vfs_malloc(256))) return 0 - 1;
    memset(sb, 0, 1024); memset(gdt, 0, gdtb * bsize); memset(zero, 0, bsize * 16);
    if (!(t = k_wall(&k)))                      // the date; else a plausible one, the same each boot
        t = __time() / 1000 + 1700000000;
    free_b = 0; free_i = 0;
    rootb = 0; lfb = 0;
    ok = 1;
    g = 0;
    while (g < ngroups && ok) {
        base = first + g * bpg;
        nb = blocks - base;
        if (nb > bpg) nb = bpg;
        used = 0;
        if (has_super(g)) used = 1 + gdtb;
        p = gdt + g * 32;
        wr32(p, base + used);                   // block bitmap
        wr32(p + 4, base + used + 1);           // inode bitmap
        wr32(p + 8, base + used + 2);           // inode table
        used = used + 2 + itb;
        if (g == 0) { rootb = base + used; lfb = base + used + 1; used = used + 2; }
        // the block bitmap: the metadata, and past the group's end
        memset(bm, 0, bsize);
        i = 0; while (i < used) { bit_set(bm, i); ++i; }
        i = nb; while (i < bpg) { bit_set(bm, i); ++i; }
        if (blk_write(dev, (base + (has_super(g) ? 1 + gdtb : 0)) * spb, spb, bm) < 0) ok = 0;
        // the inode bitmap: the reserved ones (1-10) and lost+found in group 0
        memset(bm, 0, bsize);
        if (g == 0) { i = 0; while (i < 11) { bit_set(bm, i); ++i; } }
        i = ipg; while (i < bsize * 8) { bit_set(bm, i); ++i; }
        if (blk_write(dev, (base + (has_super(g) ? 1 + gdtb : 0) + 1) * spb, spb, bm) < 0) ok = 0;
        // the inode table, zeroed
        k = 0;
        while (k < itb && ok) {
            i = itb - k; if (i > 16) i = 16;
            if (blk_write(dev, (rd32(p + 8) + k) * spb, i * spb, zero) < 0) ok = 0;
            k = k + i;
        }
        wr16(p + 12, nb - used);
        wr16(p + 14, g == 0 ? ipg - 11 : ipg);
        wr16(p + 16, g == 0 ? 2 : 0);
        free_b = free_b + nb - used;
        free_i = free_i + (g == 0 ? ipg - 11 : ipg);
        ++g;
    }
    // the superblock
    rsv = blocks / 20;
    wr32(sb, ipg * ngroups); wr32(sb + 4, blocks); wr32(sb + 8, rsv);
    wr32(sb + 12, free_b); wr32(sb + 16, free_i); wr32(sb + 20, first);
    k = 0; i = bsize; while (i > 1024) { i = i / 2; ++k; }
    wr32(sb + 24, k); wr32(sb + 28, k);
    wr32(sb + 32, bpg); wr32(sb + 36, bpg); wr32(sb + 40, ipg);
    wr32(sb + 44, 0); wr32(sb + 48, t);
    wr16(sb + 52, 0); wr16(sb + 54, 0xFFFF);
    wr16(sb + 56, E2_MAGIC); wr16(sb + 58, 1); wr16(sb + 60, 1);
    wr32(sb + 64, t); wr32(sb + 76, 1);
    wr32(sb + 84, 11); wr16(sb + 88, 128);
    wr32(sb + 96, E2_INCOMPAT_FILETYPE); wr32(sb + 100, E2_RO_SPARSE | E2_RO_LARGE);
    // the uuid: the kernel's random numbers (sys.c), so that two disks made
    // in one second differ (an installed disk's root is found by it:
    // blk.c's blk_parse); the clock's, as before, where they give none
    if (rng_read(sb + 104, 16) != 16) { i = 0; while (i < 16) { sb[104 + i] = (t >> (i & 3) * 8) ^ (i * 37 + dev * 101); ++i; } }
    sb[104 + 6] = (sb[104 + 6] & 15) | 64; sb[104 + 8] = (sb[104 + 8] & 63) | 128;
    if (label) { i = 0; while (i < 16 && label[i]) { sb[120 + i] = label[i]; ++i; } }
    // the root and lost+found: inode 2 and 11, a block each
    memset(ib, 0, 256);
    memset(bm, 0, bsize);
    wr32(bm, 2); wr16(bm + 4, 12); bm[6] = 1; bm[7] = 2; bm[8] = '.';
    wr32(bm + 12, 2); wr16(bm + 16, 12); bm[18] = 2; bm[19] = 2; bm[20] = '.'; bm[21] = '.';
    wr32(bm + 24, 11); wr16(bm + 28, bsize - 24); bm[30] = 10; bm[31] = 2; memcpy(bm + 32, "lost+found", 10);
    if (blk_write(dev, rootb * spb, spb, bm) < 0) ok = 0;
    memset(bm, 0, bsize);
    wr32(bm, 11); wr16(bm + 4, 12); bm[6] = 1; bm[7] = 2; bm[8] = '.';
    wr32(bm + 12, 2); wr16(bm + 16, bsize - 12); bm[18] = 2; bm[19] = 2; bm[20] = '.'; bm[21] = '.';
    if (blk_write(dev, lfb * spb, spb, bm) < 0) ok = 0;
    // the inode table's first block, with them in it
    memset(zero, 0, bsize);
    p = zero + (2 - 1) * 128;
    wr16(p, S_IFDIR | 493); wr32(p + 4, bsize); wr32(p + 8, t); wr32(p + 12, t); wr32(p + 16, t);
    wr16(p + 26, 3); wr32(p + 28, spb); wr32(p + 40, rootb);
    if (11 <= ipb) {
        p = zero + (11 - 1) * 128;
        wr16(p, S_IFDIR | 448); wr32(p + 4, bsize); wr32(p + 8, t); wr32(p + 12, t); wr32(p + 16, t);
        wr16(p + 26, 2); wr32(p + 28, spb); wr32(p + 40, lfb);
        if (blk_write(dev, rd32(gdt + 8) * spb, spb, zero) < 0) ok = 0;
    } else {
        // 1 KB blocks hold 8 inodes: 11 is in the table's second block
        if (blk_write(dev, rd32(gdt + 8) * spb, spb, zero) < 0) ok = 0;
        memset(zero, 0, bsize);
        p = zero + ((11 - 1) % ipb) * 128;
        wr16(p, S_IFDIR | 448); wr32(p + 4, bsize); wr32(p + 8, t); wr32(p + 12, t); wr32(p + 16, t);
        wr16(p + 26, 2); wr32(p + 28, spb); wr32(p + 40, lfb);
        if (blk_write(dev, (rd32(gdt + 8) + (11 - 1) / ipb) * spb, spb, zero) < 0) ok = 0;
    }
    // the superblock and descriptors, in group 0 and each group that keeps a copy
    g = 0;
    while (g < ngroups && ok) {
        if (has_super(g)) {
            base = first + g * bpg;
            wr16(sb + 90, g);                   // s_block_group_nr
            if (g == 0) { if (blk_write(dev, 2, 2, sb) < 0) ok = 0; }
            else {
                memset(bm, 0, bsize);
                memcpy(bm, sb, 1024);
                if (blk_write(dev, base * spb, spb, bm) < 0) ok = 0;
            }
            if (blk_write(dev, (base + 1) * spb, gdtb * spb, gdt) < 0) ok = 0;
        }
        ++g;
    }
    blk_flush(dev);
    free(sb); free(gdt); free(bm); free(zero); free(ib);
    if (!ok) { klog("ext2: %s: a write failed making it\n", blk_nm(dev)); return 0 - 1; }
    klog("ext2: %s: made: %d blocks of %d bytes, %d inodes, %d groups\n", blk_nm(dev), blocks, bsize, ipg * ngroups, ngroups);
    return 0;
}
