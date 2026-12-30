// C4IX userland: persist -- the filesystem's changes, kept on a drive
// that outlives the machine (docs/c4ix-design.md, "Persistence").
//
//   persist boot ARCHIVE...  unpack the system (vfsload runs this as the
//                            boot's unpacking task), note what it is,
//                            then lay the saved changes over it; the
//                            unpacked system is kept on the drive, its
//                            files are read from there, and the next
//                            boot reads that copy instead; then
//                            /etc/rc, the boot script, if there is one
//   persist save             write every change since boot to the drive
//   sync                     the same (/bin/sync is this program)
//   persist status           what save would write
//   persist forget           save nothing: the next boot starts clean
//   persist -d SECS          save every SECS seconds while things change
//
// C4IX's files are RAM. What lasts is host drive 1 -- in the browser an
// IndexedDB store the page keeps (libjs/page.js), on the command line
// the directory `cli.js -w` names. The changes go there as one tar,
// written through c4bb's disk write registers and made whole when it
// closes: 1:c4ix-persist.tar or 1:c4ix-persist-b.tar, each save into the
// one the last did not use, and then 1:c4ix-persist.cur names it ("a"
// or "b"; none: a drive from before there were two, its one tar). A save
// cut short leaves the last.
//
// What is saved is the drive's again. Once the tar is whole and named,
// each file saved is read from its span of it (urelazy), as the kept
// system's files are (below): a big one's RAM is freed then, a small one
// is kept as a cache memory can take back. The next boot makes the
// saved files spans of the tar too, and untars nothing into RAM. A
// changed file is RAM's only until it is saved. Why two tars: the files
// read from the last are read from it until this save has made them
// this one's, and a tar is replaced at once when written (devices.js).
//
// What a change is. `boot` walks the tree once the root archive is in,
// and writes the list of every path there to /var/persist/base. That
// file's modification stamp (the VFS's order of changes, ustat out[3])
// is the epoch: a path not in the list, or stamped after the epoch, is
// a change, and a path in the list that is gone is a deletion. The saved
// changes are laid over the tree AFTER the list is made, so they count
// as changes again and the next save keeps them; deletions go in the
// tar as var/persist/whiteouts and are deleted again at the next boot.
// Files go in the order they were changed, so b4ke still sees an object
// newer than its source when they come back.
//
// /tmp, /proc, /dev, /var/log, /var/run and /var/persist are never kept.
//
// Each file's modification time (ST_WTIME, F2) goes in its tar header's
// mtime and comes back at boot (uutime), where it is known; 0, not.
//
// A symbolic link is kept as itself, the path it holds (a tar's typeflag
// '2'), never what it names: walk finds it by readdir's kinds, and its
// stamp is its own (ulstat2). A name longer than ustar's 100 + 155 bytes,
// or a link's target past its 100, goes in a pax header before its entry
// (path=, linkpath=; plan-longnames M5), up to PATHMAX. An older persist
// passes over pax headers, so a drive saved by this one still boots there,
// with those entries under what of their names ustar holds.
//
// The unpacked system, kept. Inflating the root archive is seconds of
// interpreted work at every boot, and the archive is megabytes to fetch.
// So where there is a drive, the tar it inflates to is kept there too,
// 1:c4ix-base.tar, and 1:c4ix-base.id names the archive it came from:
// the contents of NAME.id, a digest build-images.sh writes beside the
// archive (with the tar's CRC-32 and size), or else its size. A boot whose archive has that id untars the
// kept copy, and neither fetches nor inflates the archive. A new archive
// has another id and is unpacked again; Reset Files on the page empties
// the drive, and so does the same. Only for one archive, the root's.
//
// Upgrades (plan-pgup, 2026-12-24). A new archive under saved changes is
// a new system under the user's files: they are laid over it as ever, and
// a saved file at a path the new system also ships wins. So boot says so:
// "system upgraded", which saved files replace the system's and which of
// its files are deleted again, and how to have its own back (the page's
// Saved Files, then Reset Files). It knows the changes were saved on
// another system by 1:c4ix-persist.ver, the version stamp (below), whose
// base is the id they were saved on. And it saves nothing where the walk
// of the tree finds nothing (a kernel older than this persist, which has
// no UREADDIR_KINDS): such a save would replace the user's files with an
// empty set.
//
// Read where it is kept. The kept tar is not untarred into RAM: each of
// its files is made a lazy file (ulazyfile) whose bytes are its span of
// the tar on drive 1, "1:c4ix-base.tar@OFF+LEN", which the host reads
// (devices.js diskOpen). Nothing of them is read at boot; the kernel
// reads a file from there when it is wanted, keeps a small one while
// memory allows and drops it again when memory is short (vfs.c, the
// cache), and a file that changes is RAM's until persist save keeps it,
// and then the drive's again.
// The first boot inflates the archive straight onto the drive, a window
// at a time (arc_gunzip_to), and then does the same, so no boot holds
// the unpacked tree in RAM. Where there is no drive, or it will not take
// the tar, the archive is unpacked into RAM as before.
//
// Out of memory. A boot that cannot unpack the system says so and exits
// 3 (NOMEM); vfsload and init then stop the desktop's boot there, where
// the desktop on half a filesystem would only fail later, less clearly.
// A root archive that cannot be read for any other reason (damaged: "bad
// literal/length code", "CRC mismatch", "not a tar archive") is 4
// (DAMAGED), and stops the desktop's boot too: a desktop with no tree
// under it looks like one, and then every program on it fails.

#include "c4ix_user.h"
#include "c4ix_net.h"
#include "archive.h"

enum {
    C4I_C4MJS = 8, C4I_MMU = 0x80000,
    DISK_FD = 0x124, DISK_WNAME = 0x178, DISK_WADDR = 0x17c, DISK_WLEN = 0x180,
    DISK_WCLOSE = 0x184, DISK_COUNT = 0x188, DISK_DRIVE = 0x13c, DISK_RO = 0x18c,
    HEAP_BASE = 0x144, HEAP_END = 0x148,
    PATHMAX = C4IX_PATH_MAX, NAMEMAX = UNAME_BUF, CHUNK = 65536, BLOCK = 512,
    NOMEM = 3,             // boot's exit status when memory ran out
    DAMAGED = 4            // ... and when the root archive could not be read
};

static char *SNAP = "1:c4ix-persist.tar";      // the changes saved: this one or SNAP2, as CUR says
static char *SNAP2 = "1:c4ix-persist-b.tar";
static char *CUR = "1:c4ix-persist.cur";
static char *BASE = "/var/persist/base";
static char *WHITE = "/var/persist/whiteouts";
static char *KTAR = "1:c4ix-base.tar";
static char *KID = "1:c4ix-base.id";
static char *VER = "1:c4ix-persist.ver";
static char *NOSAVE = "/var/persist/nosave";
static char *UPGRADED = "/var/persist/upgraded";

// The version stamp (plan-pgup, 2026-12-24). 1:c4ix-persist.ver says
// which persist wrote the saved changes and on which system:
//
//   c4ix-persist FORMAT     2 since this stamp; a drive without one is 1
//   snap a|b                the snapshot it speaks for (CUR's letter)
//   base ID                 the root archive's id (c4ix-base.id) they
//                           were saved on, or last laid over
//
// A save writes it after it has named its tar; a boot rewrites its base
// once the saved changes are laid over a new system (and keeps the
// format, which is the tar's writer's). A stamp whose snap is not CUR's
// is a save's that was cut short after its tar was named: its base is not
// known. A later persist reads FORMAT to know what it must migrate (a
// save that carries packages' or users' state, say); this one reads only
// base, for the upgrade notice (boot).
enum { FORMAT = 2 };

// A walk of the tree that finds fewer paths than this found nothing: a
// root archive has hundreds (the minimal one 140 files, 2026-12-24). A
// kernel older than this persist answers ureaddir's UREADDIR_KINDS with
// -1, and its walk is empty; a save then would keep nothing, and say the
// empty set is the user's (plan-pgup).
enum { MINWALK = 8 };

// ---- the drive ----

// Host drive 1, and something there to write to. ANNOUNCED, NEVER
// PROBED: only libjs says it has c4bb's disk registers (C4I_C4MJS); on
// native c4m those addresses are ordinary memory.
static int have_drive() {
    if (!(__c4_info() & C4I_C4MJS)) return 0;
    return *(long *)DISK_COUNT >= 2;
}

// ... and it cannot be written: c4pc's place for a store where it has none
// (an empty, read-only drive 1: a PC, Hyper-V, QEMU booting the ISO), where
// libjs's page and c4pc with a store have a writable one. DISK_RO of drive
// 1, the drive selected put back as it was
static int drive_ro() {
    int cur, ro;
    cur = *(long *)DISK_DRIVE;
    *(long *)DISK_DRIVE = 1;
    ro = *(long *)DISK_RO;
    *(long *)DISK_DRIVE = cur;
    return ro;
}

static int wfd;
static int wbad;
static int wtotal;

static int w_open(char *name) {
    *(long *)DISK_WNAME = (long)name;
    wfd = *(long *)DISK_WNAME;
    wbad = wfd < 0;
    wtotal = 0;
    return wfd;
}

static void w_put(char *buf, int len) {
    if (wbad || len <= 0) return;
    *(long *)DISK_FD = wfd;
    *(long *)DISK_WADDR = (long)buf;
    *(long *)DISK_WLEN = len;
    if (*(long *)DISK_WLEN != len) wbad = 1;
    wtotal = wtotal + len;
}

static int w_close() {
    *(long *)DISK_WCLOSE = wfd;
    if (*(long *)DISK_WCLOSE < 0) wbad = 1;
    return wbad ? 0 - 1 : 0;
}

// ---- the snapshots ----

static int exists(char *name) {
    int fd;
    if ((fd = uopen(name, O_RD)) < 0) return 0;
    uclose(fd);
    return 1;
}

// The snapshot the last save finished, or 0 for none yet
static char *snap_cur() {
    char *c;
    int len, b;
    if (exists(CUR) && (c = arc_readfile(CUR, &len))) {
        b = len > 0 && c[0] == 'b';
        free(c);
        return b ? SNAP2 : SNAP;
    }
    return exists(SNAP) ? SNAP : 0;
}

// the one a save writes: not the one files may be read from now
static char *snap_next() {
    return snap_cur() == SNAP ? SNAP2 : SNAP;
}

// TO, whole, is the one the next boot reads
static int snap_name(char *to) {
    w_open(CUR);
    w_put(to == SNAP2 ? "b" : "a", 1);
    return w_close();
}

// ---- the version stamp ----

static char *dup(char *s);
static char *putdec(char *s, int v);

static int ver_format;     // what ver_read found: its format (0 none) ...
static int ver_snap;       // ... the snapshot's letter ...
static char *ver_base;     // ... and the base's id (0 none)

static void ver_read() {
    char *p, *e, *q;
    int len;
    ver_format = 0; ver_snap = 0; ver_base = 0;
    if (!exists(VER) || !(p = arc_readfile(VER, &len))) return;
    e = p + len;
    while (p < e) {
        q = p;
        while (q < e && *q != '\n' && *q != '\r') ++q;
        *q = 0;
        if (ustarts(p, "c4ix-persist ")) { p = p + 13; ver_format = 0; while (*p >= '0' && *p <= '9') { ver_format = ver_format * 10 + *p - '0'; ++p; } }
        else if (ustarts(p, "snap ")) ver_snap = p[5];
        else if (ustarts(p, "base ") && p[5]) ver_base = dup(p + 5);
        p = q + 1;
    }
}

// the stamp: FORMAT, the snapshot TO, the base ID (0: not known)
static void ver_write(int format, char *to, char *id) {
    char line[24];
    if (w_open(VER) < 0) return;
    w_put(line, putdec(ustrcpy(line, "c4ix-persist ") - 1, format) - line);
    w_put(to == SNAP2 ? "\nsnap b\n" : "\nsnap a\n", 8);
    if (id && id[0]) { w_put("base ", 5); w_put(id, ustrlen(id)); w_put("\n", 1); }
    w_close();
}

// the id of the system there is now, as boot kept it (0: none)
static char *kept_id() {
    char *k;
    int len;
    if (!exists(KID) || !(k = arc_readfile(KID, &len))) return 0;
    if (len > 0) return k;
    free(k);
    return 0;
}

// ---- one save at a time ----
//
// Two saves at once -- the desktop's persist -d and a sync typed -- would
// write the same tar, each a register at a time, into each other, and the
// one that closed second would leave the other's files read from its
// tar. A directory made is the lock: making it fails if it is there
// (vfs_mkdir, under the kernel's lock). The holder's task id is in it,
// so a holder that is gone, killed mid-save, leaves it to the next.

static char *LOCK = "/tmp/persist.lock";
static char *LOCKID = "/tmp/persist.lock/id";

// the holder's task id; 0 if it has not written it yet
static int lock_holder() {
    char *p;
    int len, i, id;
    if (!(p = arc_readfile(LOCKID, &len))) return 0;
    id = 0;
    i = 0;
    while (i < len && p[i] >= '0' && p[i] <= '9') { id = id * 10 + p[i] - '0'; ++i; }
    free(p);
    return id;
}

// The lock, waiting for it if WAIT (up to five minutes); 0 if not had
static int lock_take(int wait) {
    char id[16];
    int fd, holder, tries, n, v;
    tries = 0;
    while (umkdir(LOCK) < 0) {
        holder = lock_holder();
        // a holder no longer there (UNICE_NONE: no such task), or one that
        // made it and never named itself in five seconds
        if ((holder > 0 && unice(holder, UNICE_ASK) == UNICE_NONE) || (holder == 0 && tries >= 50)) {
            uunlink(LOCKID);
            uunlink(LOCK);
            tries = 0;
            continue;
        }
        if (holder > 0 && !wait) return 0;
        if (++tries > 3000) return 0;
        umsleep(100);
    }
    n = 15;
    id[n] = 0;
    v = getpid();
    while (n > 0) { id[--n] = '0' + v % 10; v = v / 10; if (!v) break; }
    if ((fd = uopen(LOCKID, O_WR + O_CREATE + O_TRUNCATE)) >= 0) { write(fd, id + n, 15 - n); uclose(fd); }
    return 1;
}

static void lock_drop() {
    uunlink(LOCKID);
    uunlink(LOCK);
}

// ---- strings and paths ----



static int same(char *a, char *b) { return !ustrcmp(a, b); }

// never kept: what the system makes again itself, and this
static int excluded(char *path) {
    return same(path, "/tmp") || ustarts(path, "/tmp/") ||
           same(path, "/var/log") || ustarts(path, "/var/log/") ||
           same(path, "/var/run") || ustarts(path, "/var/run/") ||
           same(path, "/proc") || ustarts(path, "/proc/") ||
           same(path, "/dev") || ustarts(path, "/dev/") ||
           same(path, "/var/persist") || ustarts(path, "/var/persist/");
}

static char *dup(char *s) {
    char *r;
    int n;
    n = ustrlen(s);
    r = (char *)malloc(n + 1);
    memcpy(r, s, n + 1);
    return r;
}

// ---- the base: a set of paths ----

static char **hset;
static int hcap;
static int hcount;

static int hash(char *s) {
    int h;
    h = 5381;
    while (*s) { h = h * 33 + (*s & 255); ++s; }
    return h & 0x7fffffff;
}

static void hinit(int n) {
    hcap = 1024;
    while (hcap < n * 2) hcap = hcap * 2;
    hset = (char **)malloc(hcap * sizeof(char *));
    memset((char *)hset, 0, hcap * sizeof(char *));
    hcount = 0;
}

static void hadd(char *s) {
    int i;
    i = hash(s) & (hcap - 1);
    while (hset[i]) { if (same(hset[i], s)) return; i = (i + 1) & (hcap - 1); }
    hset[i] = s;
    ++hcount;
}

static int hhas(char *s) {
    int i;
    i = hash(s) & (hcap - 1);
    while (hset[i]) { if (same(hset[i], s)) return 1; i = (i + 1) & (hcap - 1); }
    return 0;
}

// ---- walking the tree ----

// What a walk found: each path, whether it is a directory, its stamp.
static char **wpath;
static int *wdir;          // 0 a file, 1 a directory, 2 a host's or a disk's directory, 3 a symbolic link, 4 a FIFO
static int *wtime;
static int wn;
static int wcap;

static void found(char *path, int dir, int mtime) {
    char **np;
    int *nd, *nt;
    if (wn == wcap) {
        wcap = wcap ? wcap * 2 : 1024;
        np = (char **)malloc(wcap * sizeof(char *));
        nd = (int *)malloc(wcap * sizeof(int));
        nt = (int *)malloc(wcap * sizeof(int));
        if (wn) {
            memcpy((char *)np, (char *)wpath, wn * sizeof(char *));
            memcpy((char *)nd, (char *)wdir, wn * sizeof(int));
            memcpy((char *)nt, (char *)wtime, wn * sizeof(int));
            free((char *)wpath); free((char *)wdir); free((char *)wtime);
        }
        wpath = np; wdir = nd; wtime = nt;
    }
    wpath[wn] = dup(path);
    wdir[wn] = dir;
    wtime[wn] = mtime;
    ++wn;
}

// Everything under DIR (a path without its trailing slash; "" is /). A
// directory whose entries are still the host's (stat's device 3: vfs.c,
// vfs_lazydir) is found, as a 2, but not gone into: that would make them.
static void walk(char *dir) {
    char name[NAMEMAX];
    char *path;
    int i, kind, len;
    long st[ST_WORDS];
    path = (char *)malloc(PATHMAX);
    i = 0;
    while ((kind = udirent(dir[0] ? dir : "/", i | UREADDIR_KINDS, name)) >= 0) {
        ++i;
        len = ustrlen(dir) + 1 + ustrlen(name);
        if (len >= PATHMAX) continue;
        ustrcpy(ustrcpy(ustrcpy(path, dir) - 1, "/") - 1, name);
        if (excluded(path)) continue;
        // a symbolic link: itself, with its own stamp
        if (kind == 2) { if (ulstat2(path, st, ST_WORDS) == 0) found(path, 3, st[3]); continue; }
        if (ustat2(path, st, ST_WORDS) < 0) continue;
        // a FIFO (F6): kept as one, never read
        if (kind == 0 && (st[ST_MODE] & 61440) == 4096) { found(path, 4, st[3]); continue; }
        if (kind == 1 && (st[ST_DEV] == 3 || st[ST_DEV] == 4)) { found(path, 2, st[3]); continue; }   // a host's directory, or a disk's (its own persistence)
        found(path, kind == 1, st[3]);
        if (kind == 1) walk(path);
    }
    free(path);
}

static void walk_all() {
    wn = 0;
    walk("");
}

// ---- boot ----

// The base: every path there is now, one a line, and its stamp is the
// epoch. A host directory is there twice, the second time as "PATH/":
// what it holds was not there to walk, and is not a change unless it is
// stamped after the epoch (changed).
static int write_base() {
    int fd, i;
    umkdir("/var");
    umkdir("/var/persist");
    if ((fd = uopen(BASE, O_WR + O_CREATE + O_TRUNCATE)) < 0) return 0 - 1;
    i = 0;
    while (i < wn) {
        write(fd, wpath[i], ustrlen(wpath[i]));
        write(fd, "\n", 1);
        if (wdir[i] == 2) { write(fd, wpath[i], ustrlen(wpath[i])); write(fd, "/\n", 2); }
        ++i;
    }
    uclose(fd);
    return 0;
}

static int nomem;          // what failed was memory
static int lazy_tar(char *tar);
static int hhas(char *s);

// The saved changes laid over a system they were not saved on (boot's
// upgrade notice): each saved file, link or FIFO at a path the system
// ships replaces the system's (OVER), and each deletion of a path it
// ships deletes the system's (GONE). ovcheck says whether to note them;
// what the system ships is hset, the boot's walk.
static int ovcheck;
static char **ovpath;
static int *ovgone;
static int ovn, ovcap, ovfiles, ovdel;

static void ov_note(char *path, int gone) {
    char **np;
    int *ng;
    if (!ovcheck || !hhas(path)) return;
    if (ovn == ovcap) {
        ovcap = ovcap ? ovcap * 2 : 64;
        np = (char **)malloc(ovcap * sizeof(char *));
        ng = (int *)malloc(ovcap * sizeof(int));
        if (ovn) {
            memcpy((char *)np, (char *)ovpath, ovn * sizeof(char *));
            memcpy((char *)ng, (char *)ovgone, ovn * sizeof(int));
            free((char *)ovpath); free((char *)ovgone);
        }
        ovpath = np; ovgone = ng;
    }
    ovpath[ovn] = dup(path);
    ovgone[ovn] = gone;
    ++ovn;
    if (gone) ++ovdel; else ++ovfiles;
}

// Lay the saved changes over the tree, as spans of the snapshot they are
// in, then delete what they say was deleted
static int restore() {
    char *snap, *list, *p, *q;
    int len, files, gone;
    // nothing saved yet: nothing to do (a save of nothing, forget's, has no files)
    if (!(snap = snap_cur())) return 0;
    // its files read where they are, on their spans of it (lazy_tar)
    nomem = 0;
    files = lazy_tar(snap);
    if (files < 0) {
        ufprintf(STDERR, "persist: %s: %s; starting clean\n", snap, nomem ? "out of memory" : "unreadable");
        return 0 - 1;
    }
    gone = 0;
    if ((list = arc_readfile(WHITE, &len))) {
        p = list;
        while (p < list + len) {
            q = p;
            while (q < list + len && *q != '\n') ++q;
            *q = 0;
            if (*p && uunlink(p) == 0) { ++gone; ov_note(p, 1); }
            p = q + 1;
        }
        free(list);
        // read: a span of a tar a later save replaces (it is never saved)
        uunlink(WHITE);
    }
    uprintf("persist: %d files kept from the last session, %d deleted\n", list ? files - 1 : files, gone);
    return 0;
}

// ---- the unpacked system, kept ----

// The archive's id: its NAME.id's first line, else "size N"; 0 if neither.
//
// The line is "DIGEST CRC TARSIZE" since 2026-12-28 (build-images.sh):
// the digest of the archive, the CRC-32 of the tar it inflates to (8 hex
// digits), and that tar's size. id_tar gets the size (-1 where the line
// has none), id_crc the CRC (id_hascrc 0 where the line has none: an older
// disk's "DIGEST TARSIZE" of 2026-12-24, or just "DIGEST"). The page's
// host lets a browser keep a file ten minutes without asking again, and
// the disk's files are fetched one at a time, so a boot just after a
// publish can read the new NAME.id beside the old archive it kept; what
// the archive inflates to tells them apart (id_fits), where the archive's
// own size is not known before it is read (arc_readfile). The size first,
// then the CRC, which libarc works out as it inflates (arc_crc): tar pads
// to 10 KB, so two systems a few files apart often inflate to the same
// size (test-pgup's stale copy did, at c4pc 61c30014). The size stays
// last on the line, where a persist before the CRC looks for it.
static int id_tar;
static int id_crc;
static int id_hascrc;

// Is P 8 hex digits? Their value, to id_crc
static int crc_field(char *p) {
    int i, c, v;
    i = 0;
    v = 0;
    while (i < 8) {
        c = p[i];
        if (c >= '0' && c <= '9') c = c - '0';
        else if (c >= 'a' && c <= 'f') c = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') c = c - 'A' + 10;
        else return 0;
        v = v * 16 + c;
        ++i;
    }
    id_crc = v;
    return 1;
}

static char *archive_id(char *name) {
    char *idname, *id, *s, *t;
    int n, len;
    long st[4];
    n = ustrlen(name);
    idname = (char *)ualloc(n + 4);
    memcpy(idname, name, n);
    memcpy(idname + n, ".id", 4);
    id = arc_readfile(idname, &len);
    free(idname);
    id_tar = 0 - 1;
    id_hascrc = 0;
    if (id) {
        n = 0;
        while (n < len && id[n] != '\n' && id[n] != '\r') ++n;
        id[n] = 0;
        if (n > 0) {
            // the tar's size: what follows the last space, all digits
            s = id + n;
            while (s > id && s[-1] >= '0' && s[-1] <= '9') --s;
            if (s > id && s[-1] == ' ' && *s) {
                t = s - 1;
                id_tar = 0;
                while (*s) { id_tar = id_tar * 10 + *s - '0'; ++s; }
                // and the CRC before it, a word of 8 hex digits after the digest
                if (t - id >= 10 && t[-9] == ' ' && crc_field(t - 8)) id_hascrc = 1;
            }
            return id;
        }
        free(id);
    }
    if (ustat(name, st) < 0 || st[1] <= 0) return 0;
    id = (char *)ualloc(32);
    memcpy(id, "size ", 5);
    s = id + 5;
    n = st[1];
    len = 1;
    while (n >= 10) { n = n / 10; ++len; }
    s[len] = 0;
    n = st[1];
    while (len > 0) { --len; s[len] = '0' + n % 10; n = n / 10; }
    return id;
}

// ---- the kept tar, read where it is ----

static int oct(char *p, int n) {
    int v, i;
    v = 0; i = 0;
    while (i < n && (p[i] == ' ' || !p[i])) ++i;
    while (i < n && p[i] >= '0' && p[i] <= '7') { v = v * 8 + p[i] - '0'; ++i; }
    return v;
}

// S gets V in decimal; the end of what it got
static char *putdec(char *s, int v) {
    char d[12];
    int n;
    n = 0;
    d[n++] = '0' + v % 10; v = v / 10;
    while (v > 0) { d[n++] = '0' + v % 10; v = v / 10; }
    while (n) *s++ = d[--n];
    *s = 0;
    return s;
}

// OUT gets the name of LEN bytes of TAR from POS: TAR@POS+LEN
static void span(char *out, char *tar, int pos, int len) {
    char *e;
    e = ustrcpy(out, tar) - 1;
    *e++ = '@';
    e = putdec(e, pos);
    *e++ = '+';
    putdec(e, len);
}

// TAR's bytes at POS, LEN of them, into BUF; how many
static int span_read(char *tar, int pos, int len, char *buf) {
    char name[PATHMAX];
    int fd, n, got;
    span(name, tar, pos, len);
    if ((fd = uopen(name, O_RD)) < 0) return 0 - 1;
    got = 0;
    while (got < len && (n = uread(fd, buf + got, len - got)) > 0) got = got + n;
    uclose(fd);
    return got;
}

// The tar on the drive, its files made lazy files on their spans of it,
// in its order, and its directories made: the files, or -1 (nomem says
// whether memory ran out). A tar this does not read (not ustar) is -1
// before anything is made.
// a pax header's records (N bytes at P): its path and linkpath into PATH
// and LINK (PATHMAX each), as persist's header writes them; -1 for one
// that will not parse or will not fit
static int pax_take(char *p, int n, char *path, char *link) {
    int at, l, k, v, e;
    char *o;
    at = 0;
    while (at < n && p[at]) {
        l = 0; k = at;
        while (k < n && p[k] >= '0' && p[k] <= '9') { l = l * 10 + (p[k] - '0'); ++k; }
        if (k >= n || p[k] != ' ' || l <= 0 || at + l > n) return 0 - 1;
        ++k;
        e = at + l - 1;
        v = k; while (v < e && p[v] != '=') ++v;
        if (v >= e) return 0 - 1;
        o = 0;
        if (v - k == 4 && !ustrncmp(p + k, "path", 4)) o = path;
        else if (v - k == 8 && !ustrncmp(p + k, "linkpath", 8)) o = link;
        if (o) {
            ++v;
            if (e - v >= PATHMAX) return 0 - 1;
            memcpy(o, p + v, e - v);
            o[e - v] = 0;
        }
        at = at + l;
    }
    return 0;
}

static int lazy_tar(char *tar) {
    char name[PATHMAX], path[PATHMAX], dir[PATHMAX], host[PATHMAX], target[PATHMAX], xname[PATHMAX], xlink[PATHMAX];
    long st[4], tv[4];
    int mt, md, ow, gr;
    char *e, *xb;
    int pos, size, type, files, i, n, o, slash;
    pos = 0; files = 0; dir[0] = 0;
    xname[0] = 0; xlink[0] = 0;
    while (span_read(tar, pos, BLOCK, hdr) == BLOCK && hdr[0]) {
        if (hdr[257] != 'u' || hdr[258] != 's' || hdr[259] != 't') return 0 - 1;
        // ustar: PREFIX "/" NAME, where there is a prefix
        n = 0;
        if (hdr[345]) { i = 0; while (i < 155 && hdr[345 + i]) name[n++] = hdr[345 + i++]; name[n++] = '/'; }
        i = 0; while (i < 100 && hdr[i]) name[n++] = hdr[i++];
        name[n] = 0;
        size = oct(hdr + 124, 12);
        type = hdr[156];
        pos = pos + BLOCK;
        // a pax header (M5): the next entry's whole name, or link target
        if (type == 'x' || type == 'g') {
            if (type == 'x') {
                if (size <= 0 || size > 2 * PATHMAX + 64 || !(xb = malloc(size))) { nomem = 1; return 0 - 1; }
                if (span_read(tar, pos, size, xb) != size || pax_take(xb, size, xname, xlink) < 0) { free(xb); return 0 - 1; }
                free(xb);
            }
            pos = pos + (size + BLOCK - 1) / BLOCK * BLOCK;
            continue;
        }
        if (xname[0]) { ustrcpy(name, xname); xname[0] = 0; }
        // "/" NAME, without "./" before it or "/" after it
        e = name;
        while (e[0] == '.' && e[1] == '/') e = e + 2;
        while (e[0] == '/') ++e;
        path[0] = '/';
        o = 1;
        while (*e && o < PATHMAX - 1) path[o++] = *e++;
        while (o > 1 && path[o - 1] == '/') --o;
        path[o] = 0;
        md = oct(hdr + 100, 8) & 4095; ow = oct(hdr + 108, 8); gr = oct(hdr + 116, 8);
        if (type == '5') {
            if (arc_mkdirs(path) < 0) { nomem = 1; return 0 - 1; }
            // its mode, owner and group, where they are not the default (F3)
            if (md != 493) uchmod(path, md);
            if (ow || gr) uchown(path, ow, gr, 0);
        } else if (type == '0' || type == 0 || type == '7') {
            // its directory, once for a run of files in it
            slash = o - 1;
            while (slash > 0 && path[slash] != '/') --slash;
            path[slash] = 0;
            if (slash > 0 && !same(dir, path)) {
                if (arc_mkdirs(path) < 0) { nomem = 1; return 0 - 1; }
                ustrcpy(dir, path);
            }
            path[slash] = '/';
            ov_note(path, 0);
            span(host, tar, pos, size);
            if (ulazyfile(path, host, size) < 0) { nomem = 1; return 0 - 1; }
            // its modification time, where the header has one (the root
            // archive's are 0: its files' times are not known)
            if ((mt = oct(hdr + 136, 12)) > 0) { tv[0] = mt; tv[1] = UT_SET; tv[2] = mt; tv[3] = UT_SET; uutime(path, tv, 0); }
            // its mode, owner and group, where they are not the default (F3:
            // the root archive's 0644 files cost nothing here)
            if (md != 420) uchmod(path, md);
            if (ow || gr) uchown(path, ow, gr, 0);
            ++files;
        } else if (type == '6') {
            // a FIFO (F6), made again with its mode
            slash = o - 1;
            while (slash > 0 && path[slash] != '/') --slash;
            path[slash] = 0;
            if (slash > 0 && arc_mkdirs(path) < 0) { nomem = 1; return 0 - 1; }
            path[slash] = '/';
            if (ulstat2(path, st, 1) == 0 && st[0] != 1) uunlink(path);
            ov_note(path, 0);
            if (umkfifo(path, md) == 0) ++files;
        } else if (type == '2') {
            // a symbolic link, its target in the linkname; what was there goes
            i = 0; while (i < 100 && hdr[157 + i]) { target[i] = hdr[157 + i]; ++i; }
            target[i] = 0;
            if (xlink[0]) ustrcpy(target, xlink);
            slash = o - 1;
            while (slash > 0 && path[slash] != '/') --slash;
            path[slash] = 0;
            if (slash > 0 && arc_mkdirs(path) < 0) { nomem = 1; return 0 - 1; }
            path[slash] = '/';
            if (ulstat2(path, st, 1) == 0 && st[0] != 1) uunlink(path);
            if (target[0]) ov_note(path, 0);
            if (target[0] && usymlink(target, path) == 0) ++files;
        }
        // hard links and devices have nothing C4IX can hold
        xlink[0] = 0;
        pos = pos + (size + BLOCK - 1) / BLOCK * BLOCK;
    }
    return files;
}

// The kept copy, if it is ID's: its files, or -1
static int from_kept(char *id) {
    char *have;
    int len, n, fd;
    if ((fd = uopen(KID, O_RD)) < 0) return 0 - 1;
    uclose(fd);
    if (!(have = arc_readfile(KID, &len))) return 0 - 1;
    have[len] = 0;
    n = same(have, id);
    free(have);
    if (!n) return 0 - 1;
    return lazy_tar(KTAR);
}

// arc_gunzip_to's sink: the tar onto the drive as it is inflated
static int to_drive(char *buf, int len) {
    w_put(buf, len);
    return wbad ? 0 - 1 : len;
}

// was the last archive failure memory? (libarc's messages for it start "out of memory")
static int arc_nomem() {
    return !arc_error || (arc_error[0] == 'o' && arc_error[1] == 'u');
}

static int heap_bytes();

// CRC V as 8 hex digits, in BUF (9 bytes)
static char *hex8(int v, char *buf) {
    int i, c;
    i = 8;
    buf[8] = 0;
    while (i > 0) {
        --i;
        c = v & 15;
        buf[i] = c < 10 ? '0' + c : 'a' + c - 10;
        v = v >> 4;
    }
    return buf;
}
static char hexa[9];
static char hexb[9];

// Is a tar of LEN bytes, CRC-32 CRC, the one the archive's id names
// (id_tar, id_crc)? Not: it is read this boot, as it is, but not kept as
// that id, so the next boot unpacks the archive again, and it is not
// taken for the new system's (boot's notice, the stamp's base)
static int id_stale;
static int id_fits(int len, int crc) {
    if (id_tar >= 0 && len != id_tar)
        ufprintf(STDERR, "persist: the root archive inflates to %d bytes, and its .id says %d: an older copy of it, kept by the browser?\n", len, id_tar);
    else if (id_hascrc && ((crc ^ id_crc) & 0xFFFFFFFF))
        ufprintf(STDERR, "persist: the root archive inflates to a tar of CRC %s, and its .id says %s: an older copy of it, kept by the browser?\n",
            hex8(crc, hexa), hex8(id_crc, hexb));
    else return 1;
    ufprintf(STDERR, "persist: it is read as it is, and unpacked again at the next boot: reload the page in ten minutes\n");
    id_stale = 1;
    return 0;
}

// The archive (RAW, read in) unpacked into RAM, as arc_extract does; its
// tar kept for ID too, where there is one. The way where there is no
// drive that takes the tar.
//
// But not where its files are more than the heap could ever hold. They are
// RAM files, the kernel's, which swap cannot put out; so they all fit in the
// heap, less its sixteenth, which the kernel keeps for itself (mmu_pageroom),
// or the unpack cannot end. The tar's size, the gzip trailer's, says so
// before anything is inflated. Unpacked regardless, the root's 35 MB of tar
// on a 32 MB machine (a 29 MB heap) made 24.5 MB of files and stopped there,
// out of memory, leaving that half of the tree in the heap and the machine
// nothing: "out of memory starting /bin/cat" at every command after
// (test-c4ix-diskload, c4pc-host -m 32, 2026-12-18). A tar under the line may
// still not fit; then the unpack finds out (NOMEM) as before.
static int unpack_ram(char *raw, int rawlen, char *id) {
    char *tar;
    int len, n, room, crc;
    room = heap_bytes();
    room = room - room / 16;
    if (room > 0 && rawlen >= 18 && (raw[0] & 255) == 0x1F && (raw[1] & 255) == 0x8B) {
        // ISIZE, the tar's size mod 2^32: past 2 GB, more than any heap here
        len = (raw[rawlen - 4] & 255) | ((raw[rawlen - 3] & 255) << 8) | ((raw[rawlen - 2] & 255) << 16) |
            ((raw[rawlen - 1] & 255) << 24);
        if (len < 0 || len > room) {
            free(raw);
            // (failed() says it, and the heap's size)
            arc_error = "its files are more than the heap can hold: not unpacked";
            nomem = 1;
            return 0 - 1;
        }
    }
    if (rawlen >= 2 && (raw[0] & 255) == 0x1F && (raw[1] & 255) == 0x8B) {
        if (arc_gunzip(raw, rawlen, &tar, &len) < 0) { free(raw); nomem = arc_nomem(); return 0 - 1; }
        free(raw);
        crc = arc_crc;
    } else {
        tar = raw;
        len = rawlen;
        // a plain tar: its CRC worked out here, where its id has one to hold it to
        crc = id_hascrc ? arc_crc32(0, tar, len) : 0;
    }
    n = arc_untar(tar, len, "/", ARC_EXTRACT, 0);
    // a file that could not be written: there is nothing else it can be
    if (n < 0 && !arc_error) { nomem = 1; arc_error = "out of memory for its files"; }
    if (n >= 0 && id && id_fits(len, crc) && w_open(KID) >= 0 && w_close() >= 0 && w_open(KTAR) >= 0) {
        w_put(tar, len);
        if (w_close() >= 0 && w_open(KID) >= 0) { w_put(id, ustrlen(id)); w_close(); }
    }
    free(tar);
    return n;
}

// The archive inflated onto the drive as the tar ID unpacked to, and its
// files read from there (lazy_tar). The id is emptied first and written
// last, so a copy cut short is never taken for a whole one. Where the
// drive will not take it, unpacked into RAM instead.
//
// The archive is inflated as it is read (arc_gunzip_file), 128 KB of it
// at a time: read whole first, its 4.3 MB were in memory beside the
// desktop starting, and a first boot without the MMU needed 10 MB.
static int unpack_keep(char *name, char *id) {
    char *raw;
    int rawlen, n, kept;
    kept = 0;
    if (id && w_open(KID) >= 0 && w_close() >= 0 && w_open(KTAR) >= 0) {
        n = arc_gunzip_file(name, (long)&to_drive);
        if (w_close() < 0 || wbad) {
            ufprintf(STDERR, "persist: could not keep %s; unpacking into memory\n", KTAR);
            id = 0;
        } else if (n != ARC_NOTGZ) kept = 1;
    }
    if (!kept) {
        // a plain tar, or a drive that will not take it: into RAM
        if (!(raw = arc_readfile(name, &rawlen))) { nomem = arc_nomem(); return 0 - 1; }
        return unpack_ram(raw, rawlen, id);
    }
    if (n < 0) { nomem = arc_nomem(); return 0 - 1; }
    if (id_fits(n, arc_crc) && w_open(KID) >= 0) { w_put(id, ustrlen(id)); w_close(); }
    if ((n = lazy_tar(KTAR)) >= 0) uprintf("persist: %s: %d files, unpacked onto drive 1 and read from there\n", name, n);
    return n;
}

// How much memory this machine has for programs, in bytes, where the
// host says (0 where not): its heap, as the kernel's boot line counts it
static int heap_bytes() {
    if (!(__c4_info() & C4I_C4MJS)) return 0;
    return *(long *)HEAP_END - *(long *)HEAP_BASE;
}

static int heap_mb() { return heap_bytes() / 1048576; }

// The root archive into RAM, where there is no drive to keep its tar: as
// arc_extract does it, but by way of unpack_ram, which says when its files
// could never fit
static int unpack_root(char *name) {
    char *raw;
    int rawlen;
    if (!(raw = arc_readfile(name, &rawlen))) { nomem = arc_nomem(); return 0 - 1; }
    return unpack_ram(raw, rawlen, 0);
}

// NAME could not be unpacked: why; NOMEM if it was memory, else DAMAGED
// if it is the root archive (ROOT), the system's own files
static int failed(char *name, int root) {
    ufprintf(STDERR, "persist: %s: %s\n", name, arc_error ? arc_error : nomem ? "out of memory" : "failed");
    if (!nomem) return root ? DAMAGED : 0;
    if (heap_mb()) ufprintf(STDERR, "persist: out of memory: %s does not fit in this machine's %d MB of heap\n", name, heap_mb());
    else ufprintf(STDERR, "persist: out of memory unpacking %s\n", name);
    return NOMEM;
}

// /etc/rc, the machine's boot script (docs/c4ix-design.md, "Persistence";
// docs/c4ix-ssh.md, S3), run by sh once the system's files and the saved
// changes are all there, which is now: what `sshd on` added to it is one of
// those changes. Started and not waited for: the desktop's boot waits for
// this task, and what rc starts (a server) may run on.
static void boot_rc() {
    char *av[3];
    long st[4];
    if (ustat("/etc/rc", st) < 0 || st[0] != 2) return;
    av[0] = "/bin/sh";
    av[1] = "/etc/rc";
    av[2] = 0;
    if (spawn(av[0], 2, av) < 0) ufprintf(STDERR, "persist: cannot run /etc/rc\n");
}

// is NAME a plain tar by its name, NAME.tar?
static int plain_tar(char *name) {
    int n;
    n = ustrlen(name);
    return n > 4 && same(name + n - 4, ".tar");
}

// Can this kernel say what kind each entry of a directory is
// (UREADDIR_KINDS)? One older than this persist answers -1, and every
// walk then finds nothing
static int kinds_ok() {
    char name[NAMEMAX];
    return ureaddir("/", UREADDIR_KINDS, name) >= 0 || ureaddir("/", 0, name) < 0;
}

// Saves are off for this boot, and why: /var/persist/nosave says it to
// every save (main), which then leaves the last save as it was
static void no_saves(char *why) {
    int fd;
    umkdir("/var");
    umkdir("/var/persist");
    if ((fd = uopen(NOSAVE, O_WR + O_CREATE + O_TRUNCATE)) >= 0) { write(fd, why, ustrlen(why)); uclose(fd); }
    ufprintf(STDERR, "persist: %s: nothing is saved this boot, and your saved files stay as they were\n", why);
}

// The saved changes were laid over a system they were not saved on (the
// stamp's base, else the id of the copy kept before this boot, is not
// this archive's): say which of them replace what the system ships, or
// delete it, and how to have the system's own back. The whole list is
// also in /var/persist/upgraded (never saved), for this boot.
//
// The same words go to drive 1 as 1:c4ix-upgrade.txt, for the page: a
// desktop boot's console is top's by the time anyone looks at it, so the
// page shows them itself when the file is written (app.js, at the head of
// Saved Files, the dialog that downloads the saved files).
static char *UPNOTE = "1:c4ix-upgrade.txt";
enum { OVSHOW = 20 };

// a line of three pieces (B and C may be 0), to the console and the note
static void say(char *a, char *b, char *c) {
    uprintf("%s%s%s", a, b ? b : "", c ? c : "");
    w_put(a, ustrlen(a));
    if (b) w_put(b, ustrlen(b));
    if (c) w_put(c, ustrlen(c));
}

static void upgrade_notice(char *name) {
    int i, shown, fd, what;
    char num[16];
    w_open(UPNOTE);
    say("persist: system upgraded: ", name, " is new since your files were saved\n");
    if (!ovn) say("persist: none of your saved files replace files it ships\n", 0, 0);
    what = 0;
    while (ovn && what < 2) {
        putdec(num, what ? ovdel : ovfiles);
        if (what == 0 && ovfiles) say("persist: ", num, " of your saved files replace files the new system ships:\n");
        if (what == 1 && ovdel) say("persist: ", num, " files it ships are deleted again, as you deleted them before:\n");
        shown = 0;
        i = 0;
        while (i < ovn) {
            if (ovgone[i] == what) {
                if (shown < OVSHOW) say("  ", ovpath[i], "\n");
                ++shown;
            }
            ++i;
        }
        if (shown > OVSHOW) { putdec(num, shown - OVSHOW); say("  ... and ", num, " more (/var/persist/upgraded)\n"); }
        ++what;
    }
    if (ovn) say("persist: to have the new system's own: on the page, Saved Files downloads yours; then Reset Files starts clean\n", 0, 0);
    w_close();
    fd = uopen(UPGRADED, O_WR + O_CREATE + O_TRUNCATE);
    i = 0;
    while (fd >= 0 && i < ovn) {
        write(fd, ovgone[i] ? "deleted " : "replaced ", ovgone[i] ? 8 : 9);
        write(fd, ovpath[i], ustrlen(ovpath[i]));
        write(fd, "\n", 1);
        ++i;
    }
    if (fd >= 0) uclose(fd);
}

static int boot(int argc, char **argv) {
    int i, n, rc, upgraded;
    char *id, *prev, *was, *cur;
    i = 2;
    rc = 0;
    id = 0;
    prev = 0;
    id_stale = 0;
    // the root archive (the first), and a drive: the copy kept from the
    // boot before, or the archive inflated onto the drive for this boot
    // and the next; either way its files are read from there
    if (argc >= 3 && have_drive()) {
        // what the saved changes were saved on, before this boot keeps anything
        prev = kept_id();
        ver_read();
        id = archive_id(argv[2]);
        nomem = 0;
        arc_error = 0;
        n = id ? from_kept(id) : 0 - 1;
        if (n >= 0) uprintf("persist: %s: %d files from the copy kept on drive 1, read from there\n", argv[2], n);
        else if (nomem) rc = failed(argv[2], 1);
        else if ((n = unpack_keep(argv[2], id)) < 0) rc = failed(argv[2], 1);
        if (rc) return rc;
        i = 3;
    }
    while (i < argc) {
        nomem = 0;
        arc_error = 0;
        // After the root archive, a plain tar (init --dev's c4ix-dev.tar,
        // plan-devarch) is not unpacked: its files are made lazy files on
        // their spans of it, where it is on the disk, as the kept copy's
        // are on drive 1, so nothing is inflated or held in RAM, however
        // big it is. Each takes the next modification stamp, in the tar's
        // order, after the root archive's and the disk's own lazy files
        // (stamped 0): b4ke finds /build as up to date as unpacked. A
        // NAME.tgz, or a .tar lazy_tar does not read (not ustar: -1, and
        // nothing made), is unpacked as before. Nothing is said, as when
        // the root archive unpacks with no drive 1: on a console boot this
        // is a background task, done within some 50 runs, and a line then
        // lands in the middle of what the shell's first program prints.
        if (i > 2 && plain_tar(argv[i]) && (n = lazy_tar(argv[i])) >= 0) {
            ++i;
            continue;
        }
        if (nomem) { if ((rc = failed(argv[i], 0))) return rc; ++i; continue; }
        n = i == 2 ? unpack_root(argv[i]) : arc_extract(argv[i], "/", ARC_EXTRACT, 0);
        if (n < 0) {
            if (!arc_error) nomem = 1;
            if ((rc = failed(argv[i], i == 2))) return rc;
        }
        ++i;
    }
    // a console boot has its shell up already: an /etc/hostname the archive
    // or the saved changes brought names the machine now
    if (!have_drive()) { ureload_hostname(); boot_rc(); return 0; }
    walk_all();
    // a walk that found nothing (a kernel older than this persist): no
    // base, so nothing is saved; the saved changes are still laid over the
    // tree, for this boot
    if (!kinds_ok()) no_saves("this kernel is older than persist (no UREADDIR_KINDS)");
    else if (wn < MINWALK) no_saves("the walk of the tree found almost nothing");
    else if (write_base() < 0) { ufprintf(STDERR, "persist: cannot write %s\n", BASE); return 1; }
    // what the system ships, for the upgrade notice
    hinit(wn);
    i = 0;
    while (i < wn) { hadd(wpath[i]); ++i; }
    // Saved on another system? The stamp says which, where it speaks for
    // the snapshot there is; a drive without one, the copy kept before.
    // Not known (neither): not said. An archive read stale (id_stale) is
    // not the new system, whatever its id says.
    cur = snap_cur();
    was = ver_format && cur && ver_snap == (cur == SNAP2 ? 'b' : 'a') ? ver_base : ver_format ? 0 : prev;
    upgraded = cur && id && !id_stale && was && !same(was, id);
    ovcheck = upgraded;
    if (restore() < 0) upgraded = 0;
    ovcheck = 0;
    if (upgraded) upgrade_notice(argv[2]);
    // the stamp: the saved changes are laid over this system now (the
    // format stays theirs: an older persist's tar is 1)
    if (cur && id && !id_stale && upgraded) ver_write(ver_format ? ver_format : 1, cur, id);
    ureload_hostname();
    boot_rc();
    return 0;
}

// ---- save ----

static int epoch;

// the base and its epoch into hset; 0 if there is none (no boot noted it)
static int load_base() {
    char *buf, *p, *q;
    int len, n;
    long st[4];
    if (ustat(BASE, st) < 0) return 0;
    epoch = st[3];
    if (!(buf = arc_readfile(BASE, &len))) return 0;
    n = 0;
    p = buf;
    while (p < buf + len) { if (*p == '\n') ++n; ++p; }
    hinit(n);
    p = buf;
    while (p < buf + len) {
        q = p;
        while (q < buf + len && *q != '\n') ++q;
        *q = 0;
        if (*p) hadd(p);
        p = q + 1;
    }
    return 1;
}

static char *hdr;
static char *chunk;

static void octal(char *at, int width, int v) {
    int i;
    i = width - 1;
    at[i] = 0;
    while (i > 0) { --i; at[i] = '0' + (v & 7); v = (v >> 3) & 0x1fffffff; }
}

static void fix_sum();
static void pad(int size);
// a pax record, "LEN KEY=VALUE\n" (LEN counting its own digits), at OUT:
// its length
static int pax_rec(char *out, char *key, char *v) {
    int n, d, t, k;
    char num[12];
    n = 1 + ustrlen(key) + 1 + ustrlen(v) + 1;
    d = 1;
    while (1) { t = n + d; k = 0; while (t) { ++k; t = t / 10; } if (k == d) break; ++d; }
    t = n + d;
    k = d; num[k] = 0;
    while (k > 0) { --k; num[k] = '0' + t % 10; t = t / 10; }
    ustrcpy(ustrcpy(ustrcpy(ustrcpy(ustrcpy(out, num) - 1, " ") - 1, key) - 1, "=") - 1, v);
    out[n + d - 1] = 10;
    return n + d;
}

// A ustar header for PATH (absolute; stored without its leading slash).
// A name past ustar's 100 + 155 bytes, or a link's target (HDR_LINK) past
// its 100, has a pax header ('x') written first, its path= and linkpath=
// whole (plan-longnames M5); the ustar header then has what of them fits,
// for a reader that knows no pax. So a caller writes HDR right after,
// whatever it does: nothing may come between. 0 if PATH is longer than
// PATHMAX.
static char *hdr_link;    // the next header's link target (link_header), 0 none
static char paxbuf[2 * PATHMAX + 64];
static int hdr_mtime;     // the next header's mtime (header's caller sets it; 0 none)
static int hdr_mode = 0 - 1;  // ... its mode's twelve bits (F3), -1 the default; its owner and group
static int hdr_uid, hdr_gid;
static int header(char *path, int size, int dir) {
    char *name;
    int n, cut, i, sum, fits, pn;
    name = path + 1;
    n = ustrlen(name);
    if (n >= PATHMAX) return 0;
    // the prefix ends at a slash, and what follows fits in 100
    cut = 0; fits = 1;
    if (n > 100) {
        cut = n - 101;
        while (cut < n && name[cut] != '/') ++cut;
        if (cut >= n || cut > 155) fits = 0;
    }
    pn = 0;
    if (!fits) pn = pax_rec(paxbuf, "path", name);
    if (hdr_link && ustrlen(hdr_link) > 100) pn = pn + pax_rec(paxbuf + pn, "linkpath", hdr_link);
    if (pn) {
        memset(hdr, 0, BLOCK);
        memcpy(hdr, "PaxHeaders/x", 12);
        octal(hdr + 100, 8, 420);
        octal(hdr + 108, 8, 0);
        octal(hdr + 116, 8, 0);
        octal(hdr + 124, 12, pn);
        octal(hdr + 136, 12, 0);
        hdr[156] = 'x';
        memcpy(hdr + 257, "ustar", 6);
        hdr[263] = '0'; hdr[264] = '0';
        fix_sum();
        w_put(hdr, BLOCK);
        w_put(paxbuf, pn);
        pad(pn);
    }
    memset(hdr, 0, BLOCK);
    if (n <= 100) memcpy(hdr, name, n);
    else if (fits) {
        memcpy(hdr + 345, name, cut);
        memcpy(hdr, name + cut + 1, n - cut - 1);
    } else memcpy(hdr, name + n - 100, 100);    // its last 100 bytes: the pax header has it whole
    octal(hdr + 100, 8, hdr_mode >= 0 ? hdr_mode : dir ? 493 : 420);   // its own (F3), or 0755, 0644
    octal(hdr + 108, 8, hdr_uid);
    octal(hdr + 116, 8, hdr_gid);
    hdr_mode = 0 - 1; hdr_uid = 0; hdr_gid = 0;
    octal(hdr + 124, 12, dir ? 0 : size);
    octal(hdr + 136, 12, hdr_mtime);
    hdr_mtime = 0;
    hdr[156] = dir ? '5' : '0';
    memcpy(hdr + 257, "ustar", 6);
    hdr[263] = '0'; hdr[264] = '0';
    memset(hdr + 148, ' ', 8);
    sum = 0;
    i = 0;
    while (i < BLOCK) { sum = sum + (hdr[i] & 255); ++i; }
    octal(hdr + 148, 7, sum);
    hdr[155] = ' ';
    return 1;
}

// a ustar header for the symbolic link PATH, holding TARGET; 0 if either
// will not fit
// the header's checksum again, after a change to it
static void fix_sum() {
    int i, sum;
    memset(hdr + 148, ' ', 8);
    sum = 0;
    i = 0;
    while (i < BLOCK) { sum = sum + (hdr[i] & 255); ++i; }
    octal(hdr + 148, 7, sum);
    hdr[155] = ' ';
}
static int link_header(char *path, char *target) {
    int n, i, sum, ok;
    n = ustrlen(target);
    if (n < 1 || n >= PATHMAX) return 0;
    hdr_link = target;
    ok = header(path, 0, 0);
    hdr_link = 0;
    if (!ok) return 0;
    octal(hdr + 100, 8, 511);                   // 0777
    hdr[156] = '2';
    memcpy(hdr + 157, target, n < 100 ? n : 100);
    memset(hdr + 148, ' ', 8);
    sum = 0;
    i = 0;
    while (i < BLOCK) { sum = sum + (hdr[i] & 255); ++i; }
    octal(hdr + 148, 7, sum);
    hdr[155] = ' ';
    return 1;
}

static void pad(int size) {
    int r;
    r = size % BLOCK;
    if (r) { memset(chunk, 0, BLOCK - r); w_put(chunk, BLOCK - r); }
}

static int *soff;        // where each change's bytes went in the tar, and how many; -1 if not
static int *ssize;

// one file's header and bytes, the change K; 0 if it could not be kept
static int put_file(int k) {
    char *path;
    int fd, n, got, size;
    long st[ST_WORDS];
    path = wpath[k];
    if (ustat2(path, st, ST_WORDS) < 0) return 0;
    size = st[1];
    hdr_mtime = st[ST_WTIME];
    hdr_mode = st[ST_MODE] & 4095; hdr_uid = st[ST_UID]; hdr_gid = st[ST_GID];
    if ((fd = uopen(path, O_RD)) < 0) return 0;
    if (!header(path, size, 0)) { uclose(fd); ufprintf(STDERR, "persist: %s: name too long to keep\n", path); return 0; }
    w_put(hdr, BLOCK);
    soff[k] = wtotal;
    ssize[k] = size;
    n = 0;
    while (n < size) {
        got = uread(fd, chunk, size - n < CHUNK ? size - n : CHUNK);
        if (got <= 0) break;
        w_put(chunk, got);
        n = n + got;
    }
    // a file that shrank as it was read: the header promised SIZE bytes
    if (n < size) { memset(chunk, 0, CHUNK); while (n < size) { w_put(chunk, size - n < CHUNK ? size - n : CHUNK); n = n + CHUNK; } }
    uclose(fd);
    pad(size);
    return 1;
}

// the symbolic link that is change K, its header alone; 0 if it could not be kept
static int put_link(int k) {
    char t[PATHMAX];
    int n;
    if ((n = ureadlink(wpath[k], t, PATHMAX - 1)) < 0) return 0;
    t[n] = 0;
    if (!link_header(wpath[k], t)) { ufprintf(STDERR, "persist: %s: its name or its target is too long to keep\n", wpath[k]); return 0; }
    w_put(hdr, BLOCK);
    return 1;
}

static int *order;       // indices of the changes, in the order they were made
static int norder;
static int nwhite;
static int wbytes;       // the whiteout list's length
static int sig;          // a summary of what would be written, for -d

// Is PATH inside a directory that was the host's when the base was
// noted ("DIR/" in it)?
static int in_hostdir(char *path) {
    char *p;
    int n, c;
    n = ustrlen(path);
    while (n > 1) {
        --n;
        if (path[n] != '/') continue;
        p = path + n + 1;
        c = *p;
        *p = 0;
        if (hhas(path)) { *p = c; return 1; }
        *p = c;
    }
    return 0;
}

// is change K a directory (a link is not, whatever it names)
static int is_dir(int k) { return wdir[k] == 1 || wdir[k] == 2; }

static int changed(int i) {
    // the host's, made since: a change only if stamped after the epoch
    if (!hhas(wpath[i])) return !in_hostdir(wpath[i]) || wtime[i] > epoch;
    return wdir[i] != 1 && wtime[i] > epoch;
}

// A base path that is gone: a deletion. A host directory's "DIR/" line
// is not a path of its own (write_base). A symbolic link that names
// nothing is still there.
static int gone(char *p) {
    long st[4];
    return p && !excluded(p) && p[ustrlen(p) - 1] != '/' && ulstat2(p, st, 1) < 0;
}

// What a save would write: the changes in order, the deletions, and SIG
static void survey() {
    int i, j, k, t, st[4];
    walk_all();
    order = (int *)malloc((wn + 1) * sizeof(int));
    soff = (int *)malloc((wn + 1) * sizeof(int));
    ssize = (int *)malloc((wn + 1) * sizeof(int));
    norder = 0;
    sig = 0;
    i = 0;
    while (i < wn) {
        soff[i] = 0 - 1;
        if (changed(i)) { order[norder++] = i; sig = sig * 31 + hash(wpath[i]) + wtime[i]; }
        ++i;
    }
    // insertion sort by stamp, directories (stamped or not) first
    i = 1;
    while (i < norder) {
        k = order[i];
        t = is_dir(k) ? 0 - 1 : wtime[k];
        j = i - 1;
        while (j >= 0 && (is_dir(order[j]) ? 0 - 1 : wtime[order[j]]) > t) { order[j + 1] = order[j]; --j; }
        order[j + 1] = k;
        ++i;
    }
    // deletions: base paths that are gone
    nwhite = 0; wbytes = 0;
    i = 0;
    while (i < hcap) {
        if (gone(hset[i])) {
            ++nwhite;
            wbytes = wbytes + ustrlen(hset[i]) + 1;
            sig = sig * 31 + hash(hset[i]);
        }
        ++i;
    }
}

static int save(int quiet) {
    int i, k, files, at, kb;
    long st[ST_WORDS];
    char *list, *to;
    char host[PATHMAX];
    files = 0;
    // a walk that found nothing now (survey's): never an empty set saved
    // over the last as if it were the user's
    if (wn < MINWALK) {
        ufprintf(STDERR, "persist: the walk of the tree found %d paths: not saving; the last save stays\n", wn);
        return 1;
    }
    to = snap_next();
    if (w_open(to) < 0) { ufprintf(STDERR, "persist: cannot write %s\n", to); return 1; }
    i = 0;
    while (i < norder) {
        k = order[i];
        if (wdir[k] == 3) files = files + put_link(k);
        else if (wdir[k] == 4) {
            // a FIFO: its header alone, typeflag 6, its mode
            if (ustat2(wpath[k], st, ST_WORDS) == 0) { hdr_mode = st[ST_MODE] & 4095; hdr_uid = st[ST_UID]; hdr_gid = st[ST_GID]; }
            if (header(wpath[k], 0, 0)) { hdr[156] = '6'; fix_sum(); w_put(hdr, BLOCK); ++files; }
        }
        else if (wdir[k]) {
            // a directory's mode, owner and group (F3)
            if (ustat2(wpath[k], st, ST_WORDS) == 0) { hdr_mode = st[ST_MODE] & 4095; hdr_uid = st[ST_UID]; hdr_gid = st[ST_GID]; }
            if (header(wpath[k], 0, 1)) { w_put(hdr, BLOCK); ++files; }
        } else files = files + put_file(k);
        ++i;
    }
    if (nwhite) {
        list = (char *)malloc(wbytes + 1);
        at = 0;
        i = 0;
        while (i < hcap) {
            if (gone(hset[i])) {
                ustrcpy(list + at, hset[i]);
                at = at + ustrlen(hset[i]);
                list[at++] = '\n';
            }
            ++i;
        }
        header(WHITE, at, 0);
        w_put(hdr, BLOCK);
        w_put(list, at);
        pad(at);
        free(list);
    }
    // the end of the archive: two zero blocks
    memset(chunk, 0, BLOCK * 2);
    w_put(chunk, BLOCK * 2);
    if (w_close() < 0) { ufprintf(STDERR, "persist: writing %s failed\n", to); return 1; }
    kb = (wtotal + 1023) / 1024;
    if (snap_name(to) < 0) { ufprintf(STDERR, "persist: writing %s failed\n", CUR); return 1; }
    ver_write(FORMAT, to, kept_id());
    // what was saved is the drive's again, but what changed since the
    // survey (its bytes newer than these)
    i = 0;
    while (i < norder) {
        k = order[i];
        if (wdir[k] == 0 && soff[k] >= 0) {
            span(host, to, soff[k], ssize[k]);
            urelazy(wpath[k], host, wtime[k]);
        }
        ++i;
    }
    if (!quiet) uprintf("persist: %d changes and %d deletions kept (%d KB)\n", files, nwhite, kb);
    return 0;
}

static void freewalk() {
    int i;
    i = 0;
    while (i < wn) { free(wpath[i]); ++i; }
    wn = 0;
    if (order) { free((char *)order); order = 0; }
    if (soff) { free((char *)soff); free((char *)ssize); soff = 0; ssize = 0; }
}

// ---- download: what the person takes away --------------------------------
//
//   download PATH...         each file handed to the web page, which saves
//   persist download PATH... it where the browser keeps downloads; a
//                            folder as NAME.tar, all that is in it (ustar,
//                            as save writes)
//
// The host takes it as a file written to "download:NAME" through the same
// write registers (libjs's devices.js, onDownload), and keeps nothing of it
// on the machine's side. Where nothing takes it -- the command line, native
// c4m -- it says so. download is persist by another name (/bin/download,
// an ilink, as sync is), and the desktop's Files runs it for File >
// Download (desktop/files.c). A file in the page's store (drive 1) can also
// be saved from the page itself, without the machine (libjs/README.md).

static int dl_open(char *name) {
    char full[PATHMAX + 16];
    ustrcpy(ustrcpy(full, "download:") - 1, name);
    return w_open(full);
}

// the file ABS into the tar as REL ("/NAME/...", as header wants), SIZE bytes
static int dl_file(char *abs, char *rel, int size) {
    int fd, n, got;
    if ((fd = uopen(abs, O_RD)) < 0) { ufprintf(STDERR, "download: cannot read %s\n", abs); return 0; }
    if (!header(rel, size, 0)) { uclose(fd); ufprintf(STDERR, "download: %s: name too long for a tar\n", abs); return 0; }
    w_put(hdr, BLOCK);
    n = 0;
    while (n < size) {
        got = uread(fd, chunk, size - n < CHUNK ? size - n : CHUNK);
        if (got <= 0) break;
        w_put(chunk, got);
        n = n + got;
    }
    // a file that shrank as it was read: the header promised SIZE bytes
    if (n < size) { memset(chunk, 0, CHUNK); while (n < size) { w_put(chunk, size - n < CHUNK ? size - n : CHUNK); n = n + CHUNK; } }
    uclose(fd);
    pad(size);
    return 1;
}

// the folder ABS and all in it, as REL and what is under it; how many files
static int dl_tree(char *abs, char *rel) {
    char name[NAMEMAX];
    char *a, *r;
    int i, kind, n;
    long st[4];
    a = (char *)malloc(PATHMAX);
    r = (char *)malloc(PATHMAX);
    n = 0;
    if (!a || !r) return 0;
    // the folder's own entry, "NAME/"
    if (ustrlen(rel) + 2 < PATHMAX) {
        ustrcpy(ustrcpy(r, rel) - 1, "/");
        if (header(r, 0, 1)) w_put(hdr, BLOCK);
    }
    i = 0;
    while ((kind = udirent(abs, i, name)) >= 0) {
        ++i;
        if (ustrlen(abs) + 2 + ustrlen(name) >= PATHMAX || ustrlen(rel) + 2 + ustrlen(name) >= PATHMAX) continue;
        ustrcpy(ustrcpy(ustrcpy(a, abs[1] ? abs : "") - 1, "/") - 1, name);
        ustrcpy(ustrcpy(ustrcpy(r, rel) - 1, "/") - 1, name);
        // what is made up as it is read is not taken away
        if (ustarts(a, "/proc/") || same(a, "/proc") || ustarts(a, "/dev/") || same(a, "/dev")) continue;
        if (ustat(a, st) < 0) continue;
        if (st[0] == 1) n = n + dl_tree(a, r);
        else if (st[0] == 2 && dl_file(a, r, st[1])) ++n;
    }
    free(a);
    free(r);
    return n;
}

static int download(int argc, char **argv, int from) {
    char path[PATHMAX], name[NAMEMAX + 8], rel[NAMEMAX + 2];
    char *p, *b;
    int i, k, n, rc, fd, got;
    long st[4];
    if (from >= argc) { ufprintf(STDERR, "usage: download FILE|FOLDER...\n"); return 2; }
    if (!(__c4_info() & C4I_C4MJS)) { ufprintf(STDERR, "download: only the web page takes downloads\n"); return 1; }
    rc = 0;
    i = from;
    while (i < argc) {
        p = argv[i];
        ++i;
        if (ustrlen(p) >= PATHMAX) { rc = 1; continue; }
        ustrcpy(path, p);
        // "dir/" is "dir"; "/" stays
        k = ustrlen(path);
        while (k > 1 && path[k - 1] == '/') { --k; path[k] = 0; }
        if (ustat(path, st) < 0) { ufprintf(STDERR, "download: %s: no such file or folder\n", p); rc = 1; continue; }
        // the name it is saved as: its last part ("/" is c4ix)
        b = path;
        k = 0;
        while (path[k]) { if (path[k] == '/' && path[k + 1]) b = path + k + 1; ++k; }
        if (*b == '/' || !*b) b = "c4ix";
        if (ustrlen(b) > NAMEMAX) { ufprintf(STDERR, "download: %s: name too long\n", p); rc = 1; continue; }
        ustrcpy(name, b);
        if (st[0] == 1) {
            ustrcpy(name + ustrlen(name), ".tar");
            if (dl_open(name) < 0) { ufprintf(STDERR, "download: nothing here takes downloads (the web page does)\n"); return 1; }
            // inside it, "NAME/...", as "/NAME/..." for header
            ustrcpy(ustrcpy(rel, "/") - 1, b);
            n = dl_tree(path, rel);
            memset(chunk, 0, BLOCK * 2);
            w_put(chunk, BLOCK * 2);
            if (w_close() < 0) { ufprintf(STDERR, "download: %s: not taken\n", p); rc = 1; continue; }
            uprintf("download: %s, %d file%s\n", name, n, n == 1 ? "" : "s");
        } else {
            if ((fd = uopen(path, O_RD)) < 0) { ufprintf(STDERR, "download: cannot read %s\n", p); rc = 1; continue; }
            if (dl_open(name) < 0) { uclose(fd); ufprintf(STDERR, "download: nothing here takes downloads (the web page does)\n"); return 1; }
            n = 0;
            while ((got = uread(fd, chunk, CHUNK)) > 0) { w_put(chunk, got); n = n + got; }
            uclose(fd);
            if (w_close() < 0) { ufprintf(STDERR, "download: %s: not taken\n", p); rc = 1; continue; }
            uprintf("download: %s, %d bytes\n", name, n);
        }
    }
    return rc;
}

static int usage() {
    ufprintf(STDERR, "usage: persist boot ARCHIVE... | save | status | forget | -d SECS | download PATH...\n");
    return 2;
}

// ---- a user's save (plan-nonroot.md NR3) -------------------------------------
// Saving is root's (drive 1's registers, the host's files), but the person
// at the desktop is not root: the daemon (persist -d, root's, which init or
// the desktop boot's shell starts) takes a request from anyone. REQ is a
// FIFO, 0622 root's, anyone's to write a line into; the daemon saves, at
// most once a second, and writes DONE, "COUNT RESULT" (0644 root's), which
// the one who asked waits to see change. PIDF says which task the daemon is.
// Anyone may ask: the daemon saves the whole tree as it does each minute.
enum { P_NONBLOCK = 2048, P_FIFO_MODE = 402, P_DONE_MODE = 420 };
static char *REQ = "/var/run/persist";
static char *DONE = "/var/run/persist.done";
static char *PIDF = "/var/run/persist.pid";
static int done_n, done_rc;
// DONE's count and result, if root wrote it (a file, not a link, none but
// root's to write): its count, or 0
static int done_read() {
    char buf[32], *p;
    int fd, n;
    long st[ST_WORDS];
    done_rc = 0;
    if ((fd = uopen(DONE, O_RD | O_NOFOLLOW)) < 0) return 0;
    if (ufstat(fd, st, ST_WORDS) < 0 || st[ST_TYPE] != 2 || st[ST_UID] != 0 || (st[ST_MODE] & 18)) { uclose(fd); return 0; }
    n = uread(fd, buf, 31);
    uclose(fd);
    if (n <= 0) return 0;
    buf[n] = 0;
    p = buf;
    n = uatoi(p);
    while (*p >= '0' && *p <= '9') ++p;
    while (*p == ' ') ++p;
    done_rc = uatoi(p);
    return n;
}
static void done_write(int rc) {
    char buf[32], *o;
    int fd;
    ++done_n;
    o = buf;
    uitoa(done_n, o); while (*o) ++o;
    *o++ = ' ';
    uitoa(rc, o); while (*o) ++o;
    *o++ = 10;
    uunlink(DONE);
    if ((fd = uopen3(DONE, O_WR | O_CREATE | O_NOFOLLOW, P_DONE_MODE | UMODE_GIVEN)) < 0) return;
    write(fd, buf, o - buf);
    uclose(fd);
}
// the daemon there, and running: its pid file root's, naming a task called
// persist that is root's
static int daemon_up() {
    char buf[32];
    int fd, n;
    long st[ST_WORDS], info[TASKINFO_WORDS];
    int i, pid;
    char *nm, *b;
    if ((fd = uopen(PIDF, O_RD | O_NOFOLLOW)) < 0) return 0;
    if (ufstat(fd, st, ST_WORDS) < 0 || st[ST_TYPE] != 2 || st[ST_UID] != 0 || (st[ST_MODE] & 18)) { uclose(fd); return 0; }
    n = uread(fd, buf, 31);
    uclose(fd);
    if (n <= 0) return 0;
    buf[n] = 0;
    if ((pid = uatoi(buf)) <= 1) return 0;
    i = 0;
    while (utaskinfo(i, info)) {
        if (info[0] == pid) {
            if (info[2] == TS_ZOMBIE || info[TI_UID] != 0) return 0;
            nm = (char *)(info + 8); b = nm;
            while (*nm) { if (*nm == '/') b = nm + 1; ++nm; }
            return ustarts(b, "persist");
        }
        ++i;
    }
    return 0;
}
// a user's persist save: the daemon asked, and its answer waited for (60 s)
static int ask_save() {
    int fd, n0, k;
    if (!daemon_up()) {
        ufprintf(STDERR, "persist: nothing keeps the changes here (no persist -d), and only root may save them\n");
        return 1;
    }
    n0 = done_read();
    if ((fd = uopen(REQ, O_WR | P_NONBLOCK | O_NOFOLLOW)) < 0) { ufprintf(STDERR, "persist: cannot ask the daemon (%s)\n", REQ); return 1; }
    write(fd, "save\n", 5);
    uclose(fd);
    k = 0;
    while (k < 600) {
        umsleep(100);
        if (done_read() != n0) {
            if (done_rc) { ufprintf(STDERR, "persist: the daemon's save failed\n"); return 1; }
            uprintf("persist: saved\n");
            return 0;
        }
        ++k;
    }
    ufprintf(STDERR, "persist: asked the daemon, but no save came in 60 s\n");
    return 1;
}
// the daemon's half: REQ made afresh (a FIFO, 0622), read without waiting,
// and a writer of its own on it so that a reader's poll does not see the
// end each time the last writer leaves; PIDF its task id. The fd, or -1
static int req_open() {
    char pt[16];
    int fd, w, k;
    umkdir("/var");
    umkdir2("/var/run", 493 | UMODE_GIVEN);
    uunlink(REQ);
    if (umkfifo(REQ, P_FIFO_MODE) < 0) return 0 - 1;
    uchmod(REQ, P_FIFO_MODE);
    if ((fd = uopen(REQ, O_RD | P_NONBLOCK | O_NOFOLLOW)) < 0) return 0 - 1;
    if ((w = uopen(REQ, O_WR | P_NONBLOCK | O_NOFOLLOW)) < 0) { uclose(fd); return 0 - 1; }
    done_n = done_read();
    uunlink(PIDF);
    if ((k = uopen3(PIDF, O_WR | O_CREATE | O_NOFOLLOW, P_DONE_MODE | UMODE_GIVEN)) >= 0) {
        uitoa(getpid(), pt);
        write(k, pt, ustrlen(pt));
        write(k, "\n", 1);
        uclose(k);
    }
    return fd;
}
// up to MS for a request on FD: 1 if one came (all of it read), else 0
static int req_wait(int fd, int ms) {
    long p[3];
    int n, any;
    char buf[64];
    if (fd < 0) { umsleep(ms); return 0; }
    p[0] = fd; p[1] = POLL_IN; p[2] = 0;
    if (upoll(p, 1, ms) <= 0 || !(p[2] & POLL_IN)) return 0;
    any = 0;
    while ((n = uread(fd, buf, 64)) > 0) any = 1;
    return any;
}

int main(int argc, char **argv) {
    char *me, *to;
    int i, secs, last, rc, rq, asked;

    hdr = (char *)malloc(BLOCK);
    chunk = (char *)malloc(CHUNK);
    // the drive's registers: under the MMU only for a task that asks
    me = argv[0];
    i = 0;
    while (argv[0][i]) { if (argv[0][i] == '/') me = argv[0] + i + 1; ++i; }
    // sync is Unix's too, anyone's: every disk's changes written and flushed
    // (SYS_SYNC, vfs_sync), drive 1 or none, and then root's save of the
    // changes there. Until 2026-12-18 a machine with no drive 1 -- an
    // installed one, a hypervisor's guest -- was told "no drive to keep things
    // on", and its disks were not asked at all
    if (ustarts(me, "sync") || (argc > 1 && same(argv[1], "save"))) {
        __c4_opcode(0, 0, 0, 252);
        if (ustarts(me, "sync") && ugeteuid()) return 0;
    }
    // a user's save: the daemon's to do (above)
    if (ugeteuid() && argc > 1 && same(argv[1], "save")) return ask_save();
    if (!uroot("persist", "save the changes")) return 1;
    if (__c4_info() & C4I_MMU) uioperm(UIOPERM_DEV);
    if (argc > 1 && same(argv[1], "boot")) return boot(argc, argv);
    // (needs no drive 1: the page takes it)
    if (ustarts(me, "download")) return download(argc, argv, 1);
    if (argc > 1 && same(argv[1], "download")) return download(argc, argv, 2);

    if (ustarts(me, "sync") && !have_drive()) return 0;
    // saves are off for this boot (boot's no_saves): say why, and keep the last
    if (have_drive() && exists(NOSAVE)) {
        if (argc > 1 && same(argv[1], "-d")) return 0;
        if ((to = arc_readfile(NOSAVE, &i))) { ufprintf(STDERR, "persist: not saving: %s; the last save stays\n", to); free(to); }
        return 1;
    }
    // drive 1 read-only (no store on this machine): nothing could be kept.
    // Said once -- the daemon ends here, where each minute's save said it
    // could not write (a Hyper-V host, 2026-12-25) -- and sync stays quiet.
    // A drive 1 that can be written and then fails still says so each time
    if (have_drive() && drive_ro()) {
        if (ustarts(me, "sync")) return 0;
        ufprintf(STDERR, "persist: drive 1 is read-only (no store on this machine): changes are not kept%s\n",
            argc > 1 && same(argv[1], "-d") ? " this boot" : "");
        return argc > 1 && same(argv[1], "-d") ? 0 : 1;
    }
    // the daemon is started on every desktop boot: where there is no
    // drive it simply has nothing to do
    if (!have_drive() || !load_base()) {
        if (argc > 1 && same(argv[1], "-d")) return 0;
        if (!have_drive()) ufprintf(STDERR, "persist: no drive to keep things on\n");
        else ufprintf(STDERR, "persist: this boot noted nothing to compare with\n");
        return 1;
    }

    if (ustarts(me, "sync") || (argc > 1 && same(argv[1], "save"))) {
        if (!lock_take(1)) { ufprintf(STDERR, "persist: another save is still running\n"); return 1; }
        survey();
        rc = save(0);
        lock_drop();
        return rc;
    }
    if (argc > 1 && same(argv[1], "status")) {
        survey();
        uprintf("persist: %d changes and %d deletions since boot\n", norder, nwhite);
        i = 0;
        while (i < norder) { uprintf("  %s%s\n", wpath[order[i]], wdir[order[i]] ? "/" : ""); ++i; }
        return 0;
    }
    if (argc > 1 && same(argv[1], "forget")) {
        // an archive of nothing: the next boot is the archive alone
        // (into the snapshot not in use, as a save writes)
        if (!lock_take(1)) { ufprintf(STDERR, "persist: another save is still running\n"); return 1; }
        to = snap_next();
        rc = 1;
        if (w_open(to) >= 0) {
            memset(chunk, 0, BLOCK * 2);
            w_put(chunk, BLOCK * 2);
            if (w_close() >= 0 && snap_name(to) >= 0) { rc = 0; ver_write(FORMAT, to, kept_id()); }
        }
        lock_drop();
        if (rc) return 1;
        uprintf("persist: forgotten; the next boot starts clean\n");
        return 0;
    }
    if (argc > 2 && same(argv[1], "-d")) {
        secs = 0;
        i = 0;
        while (argv[2][i] >= '0' && argv[2][i] <= '9') { secs = secs * 10 + argv[2][i] - '0'; ++i; }
        if (secs < 1) return usage();
        survey();
        last = sig;
        freewalk();
        // users' saves asked for (NR3, above); without the FIFO, each minute's alone
        rq = req_open();
        for (;;) {
            asked = req_wait(rq, secs * 1000);
            // a save already running: this one next time (an asker is told
            // once it has run)
            if (!lock_take(asked)) continue;
            survey();
            rc = 0;
            if (sig != last) {
                rc = save(1);
                if (rc == 0) last = sig;
            }
            freewalk();
            lock_drop();
            if (asked) { done_write(rc); umsleep(1000); }
        }
    }
    return usage();
}
