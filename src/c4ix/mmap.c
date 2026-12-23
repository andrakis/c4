// mmap.c -- mmap, munmap, mprotect, msync and madvise (SYS_MMAN;
// plan-mmap.md, docs/c4ix-mmu.md "mmap").
//
// This is mmap done at the call (plan-mmap.md section 5, "eager mode"): a
// map is a block of the task's memory, page-aligned, filled at the call --
// zeros, or the file's bytes read in -- and a shared map of a file opened to
// write has its changed pages written back to the file at msync, munmap,
// exit, execve, fsync and sync, and before a read() of the file. A write()
// of the file puts what it wrote into the maps of it too. That is mmap as a
// machine with no MMU can have it: what one process stores in a shared map
// another sees only once it is written back and the other maps the file
// again, or reads it. (Under the MMU's window, maps are filled a page at a
// time as they are touched, and a shared file is one object every process
// maps: mmu.c. Until then, this.)
//
// Which pages changed: each page of a shared map of a file opened to write
// has a sum of its words, taken when it was filled or last written back. A
// page whose sum is not what it was has changed; only those are written. A
// page untouched is never written back, so a map's write-back does not undo
// what another process wrote to the file since.
//
// A task's maps are pieces: a run of pages with one file (or none), one
// offset, one PROT. An mmap makes one; munmap, mprotect and MAP_FIXED split
// them where their ranges start and end. The pieces of one mmap share its
// block, which goes back once the last of them does. They are the root
// task's (a thread's maps are its leader's, a vfork child's its parent's,
// as their heaps are), on t->umaps in address order.
//
// Everything here is under the kernel lock: SYS_MMAN is a syscall, and the
// hooks are called from vfs.c's reads and writes, which are too.

#include "c4ix.h"

// libc's sys/mman.h, Linux's numbers
enum {
    PROT_READ = 1, PROT_WRITE = 2, PROT_EXEC = 4,
    MAP_SHARED = 1, MAP_PRIVATE = 2, MAP_TYPE = 15, MAP_FIXED = 16, MAP_ANONYMOUS = 32,
    MAP_GROWSDOWN = 256, MAP_HUGETLB = 262144, MAP_FIXED_NOREPLACE = 1048576,
    MS_ASYNC = 1, MS_INVALIDATE = 2, MS_SYNC = 4,
    MADV_DONTNEED = 4
};
enum { MM_PAGE = 4096 };
// errnos, as the calls return them
enum { E_IO = 5, E_BADF = 9, E_NOMEM = 12, E_ACCES = 13, E_EXIST = 17, E_NODEV = 19, E_INVAL = 22,
       E_OVERFLOW = 75, E_NOTSUP = 95 };

// an mmap's memory: the block, where its pages start, how many pieces
// still use it, and the sums of its pages (0: no write-back for it). Under the
// window a shared map's is an object (OBJ): every task's pieces of it, its
// views, use it, at its addresses, and it goes with the last of them
struct umap;
struct mblk {
    int raw;                 // what task_ualloc gave (or vfs_malloc: KFREE)
    int base;                // its first page
    int npages;
    int refs;
    int kfree;               // 1: the kernel's, freed here; 0: the task's, freed with it too
    int *sum;
    int obj;
    struct vnode *vn;        // an object's file, 0 anonymous
    struct umap *whole;      // ... the whole of it as one piece, nobody's (the hooks' and write-back's)
    struct mblk *onext;      // the objects
    struct umap *views;      // ... its views, every task's (umap.vnext): whose spaces have its pages
    char *outok;             // ... a byte a page: it went out with its sum as it was, unchanged (mm_pgout)
};
// a piece: N pages at ADDR, of block B
struct umap {
    struct umap *next;
    int addr, len;
    struct mblk *b;
    struct file *f;          // its own description of the file, 0 anonymous
    c4off off;               // the file's offset at addr
    int flags;               // UM_*
    int prot;                // PROT_*
    int dup;                 // an object's view mapped again as it is: munmaps it takes before it goes
    struct umap *vnext;      // a view: the next of its object's (mblk.views)
    struct task *vtask;      // ... and the task whose it is (a root)
};
enum { UM_SHARED = 1, UM_RDWR = 2, UM_OBJ = 4 };
static struct mblk *mm_objs;
// a shared file's object takes window addresses for the whole file, and past
// it as far as a map asks, a MB at a time (plan-mmap.md 4.3)
enum { MM_OBJROUND = 1048576 };

static struct task *mm_root(struct task *t) {
    while (t && t->vfparent) t = (struct task *)t->vfparent;
    return t;
}

// An object's views, kept as views are made and go (mm_view, mm_split,
// mm_fork, mm_unmap, mm_drop), all with the kernel lock held: what mmu.c
// walks when one of its pages goes out or moves (mm_objspaces)
static void mm_vadd(struct umap *m, struct task *t) {
    if (!m->b->obj) return;
    m->vtask = mm_root(t);
    m->vnext = m->b->views;
    m->b->views = m;
}
static void mm_vdel(struct umap *m) {
    struct umap **pp;
    if (!m->b->obj) return;
    pp = &m->b->views;
    while (*pp && *pp != m) pp = &(*pp)->vnext;
    if (*pp) *pp = m->vnext;
    m->vnext = 0;
}

// T's N bytes at P there for the kernel to read, or write (W): under the
// window, each page made or brought back through the kernel's map, whatever
// its PROT (mmu_mapkern); under an MMU without one, brought in as a syscall's
// buffer is, and only the running task's. 0: they cannot be reached from here
static int mm_reach(struct task *t, int p, int n, int w) {
    int a;
    if (!mmu_on) return 1;
    if (mmu_window()) {
        a = p & ~(MM_PAGE - 1);
        while (a < p + n) { if (!mmu_mapkern(t, a)) return 0; a = a + MM_PAGE; }
        return 1;
    }
    if (t != mm_root(sched_current())) return 0;
    return uaccess(p, n, w);
}
// Has the page at A anything in it yet? Under the window a map's page is made
// at its first use: one that never was is as its file is, and nothing of it
// is to be written back or put in
static int mm_made(struct task *t, int a) { return !mmu_window() || mmu_mapstate(t, a); }

// a page's sum: its words, each folded in
static int mm_sum(int *w) {
    int *e, h;
    e = w + MM_PAGE / sizeof(int);
    h = 0;
    while (w < e) { h = (h ^ *w) * 16777619 + 1; ++w; }
    return h;
}
static void mm_resum(struct umap *m, int a, int n) {
    int *s;
    if (!(s = m->b->sum)) return;
    while (n > 0) { s[(a - m->b->base) / MM_PAGE] = mm_sum((int *)a); a = a + MM_PAGE; n = n - MM_PAGE; }
}

// a PROT's entry bits (mmu.c): 0 for PROT_NONE; PROT_WRITE alone is read-write
static int mm_pte(int prot) { return !prot ? 0 : PTE_P | PTE_U | ((prot & PROT_WRITE) ? PTE_W : 0); }

// may M be written back: a shared map of a file opened to write
// (an object's view, read-only or not: what was stored through any view of it)
#define MM_WB(m) ((m)->f && ((m)->flags & UM_SHARED) && ((m)->flags & (UM_RDWR | UM_OBJ)))

// M's changed pages from A, N bytes, written to its file: those inside the
// file's end, as far as it goes (a map does not grow its file), each run of
// them in one write, through a description of its own made for it and not
// kept (one kept open to write would hold a disk's file in RAM for as long
// as the map lasts: vfs.c, "a disk's big files"). 0, or -EIO
static int mm_wb(struct task *t, struct umap *m, int a, int n) {
    struct file *wf;
    c4off at, end;
    int p, q, k, h, *s, r;
    if (!MM_WB(m) || !(s = m->b->sum)) return 0;
    r = 0;
    wf = 0;
    end = VN_END(m->f->vn);
    p = a;
    while (p < a + n && m->off + (p - m->addr) < end) {
        // the next run of changed pages, P to Q
        q = p;
        while (q < a + n && m->off + (q - m->addr) < end) {
            k = (q - m->b->base) / MM_PAGE;
            if (!mm_made(t, q)) break;
            // out, and unchanged when it went (mm_pgout): as its file has it,
            // and not brought back to be looked at
            if (m->b->outok && m->b->outok[k] && mmu_mapstate(t, q) == 2) break;
            if (!mm_reach(t, q, MM_PAGE, 0)) { r = 0 - E_IO; break; }
            h = mm_sum((int *)q);
            if (s[k] == h) break;
            s[k] = h;
            q = q + MM_PAGE;
        }
        if (q > p) {
            at = m->off + (p - m->addr);
            k = end - at < q - p ? (int)(end - at) : q - p;
            if (!wf && !(wf = vfs_fopen(m->f->vn, C4IX_O_WRONLY))) return 0 - E_IO;
            wf->pos = at;
            if (vfs_write(wf, (char *)p, k) != k) r = 0 - E_IO;
            p = q;
        }
        else p = p + MM_PAGE;
    }
    if (wf && vfs_fclose(wf) < 0) r = 0 - E_IO;
    return r;
}

// M's pages from A, N bytes, as its file has them: zeros past its end
static int mm_fill(struct umap *m, int a, int n) {
    c4off at, end;
    int k;
    memset((char *)a, 0, n);
    if (m->f) {
        at = m->off + (a - m->addr);
        end = VN_END(m->f->vn);
        if (at < end) {
            k = end - at < n ? (int)(end - at) : n;
            if (vfs_pread(m->f->vn, (char *)a, at, k) < 0) return 0 - E_IO;
        }
    }
    mm_resum(m, a, n);
    return 0;
}

// a piece's file let go of
static void mm_unfile(struct umap *m) {
    if (!m->f) return;
    if (m->flags & UM_SHARED) --m->f->vn->mmaps;
    vfs_fclose(m->f);
    m->f = 0;
}
static void mm_ofree(struct mblk *o);
static void mm_unblock(struct mblk *b, int give) {
    if (--b->refs > 0) return;
    if (b->obj) { mm_ofree(b); return; }
    if (b->kfree) free((char *)b->raw);
    // (under the window a map's region is mmap.c's to give back: free(),
    // and so task_ufree, leaves it)
    else if (give && mmu_window()) mmu_mapfree(sched_current(), b->raw);
    else if (give) task_ufree(b->raw);
    if (b->sum) free((char *)b->sum);
    free((char *)b);
}

// The piece of R's that A is inside of, split at A where it is not its
// start: the piece starting at A, or 0 where no piece has A (or no memory)
static struct umap *mm_split(struct task *r, int a) {
    struct umap *m, *n;
    m = (struct umap *)r->umaps;
    while (m && !(a >= m->addr && a < m->addr + m->len)) m = m->next;
    if (!m) return 0;
    if (m->addr == a) return m;
    if (!(n = (struct umap *)vfs_malloc(sizeof(struct umap)))) return 0;
    memcpy((char *)n, (char *)m, sizeof(struct umap));
    n->addr = a;
    n->len = m->addr + m->len - a;
    n->off = m->off + (a - m->addr);
    m->len = a - m->addr;
    m->next = n;
    ++m->b->refs;
    if (n->f) { vfs_fref(n->f); if (n->flags & UM_SHARED) ++n->f->vn->mmaps; }
    mm_vadd(n, r);
    return n;
}

// Are A's N bytes all R's maps, piece after piece? Then split at both ends:
// the first piece of them, else 0
static struct umap *mm_range(struct task *r, int a, int n) {
    struct umap *m, *first;
    int at;
    m = (struct umap *)r->umaps;
    while (m && m->addr + m->len <= a) m = m->next;
    at = a;
    while (m && m->addr <= at && at < a + n) { at = m->addr + m->len; m = m->next; }
    if (at < a + n) return 0;
    if (!(first = mm_split(r, a))) return 0;
    if (a + n < at && !mm_split(r, a + n)) return 0;
    return first;
}

static void mm_link(struct task *r, struct umap *n) {
    struct umap **pp;
    pp = (struct umap **)&r->umaps;
    while (*pp && (*pp)->addr < n->addr) pp = &(*pp)->next;
    n->next = *pp;
    *pp = n;
}

// ---- shared maps under the window: one object a file (mmu.c, map 2) ----

// the object VA is in, or 0
static struct mblk *mm_objat(int va) {
    struct mblk *o;
    o = mm_objs;
    while (o && !(va >= o->base && va < o->base + o->npages * MM_PAGE)) o = o->onext;
    return o;
}

// VN's object (VN 0: a new one, for MAP_SHARED|MAP_ANONYMOUS), covering its
// first NEED bytes: found, or made. 0: the window has not the addresses, or
// its object covers less (an object cannot grow while it has views: the
// addresses after it may be another's)
static struct mblk *mm_obj(struct vnode *vn, c4off need) {
    struct mblk *o;
    struct umap *w;
    c4off size;
    int n;
    if (vn) {
        o = mm_objs;
        while (o && o->vn != vn) o = o->onext;
        if (o) return need <= (c4off)o->npages * MM_PAGE ? o : 0;
        size = VN_END(vn) > need ? VN_END(vn) : need;
        size = (size + MM_OBJROUND - 1) / MM_OBJROUND * MM_OBJROUND;
    } else size = need;
    if (size <= 0 || size > 0x7FFFFFFF - MM_OBJROUND) return 0;
    n = (int)size;
    o = (struct mblk *)vfs_malloc(sizeof(struct mblk));
    w = (struct umap *)vfs_malloc(sizeof(struct umap));
    if (!o || !w) { if (o) free((char *)o); if (w) free((char *)w); return 0; }
    memset((char *)o, 0, sizeof(struct mblk));
    memset((char *)w, 0, sizeof(struct umap));
    if (vn && (!(o->sum = (int *)vfs_malloc((n / MM_PAGE) * sizeof(int))) || !(w->f = vfs_fopen(vn, C4IX_O_RDONLY)))) {
        if (o->sum) free((char *)o->sum);
        free((char *)o); free((char *)w);
        return 0;
    }
    if (!(o->base = mmu_objregion(n))) {
        if (w->f) vfs_fclose(w->f);
        if (o->sum) free((char *)o->sum);
        free((char *)o); free((char *)w);
        klog("mmap: no room in the window for %d KB of a shared map (docs/c4ix-mmu.md, \"mmap\")\n", n / 1024);
        return 0;
    }
    if (o->sum) memset((char *)o->sum, 0, (n / MM_PAGE) * sizeof(int));
    if (o->sum && (o->outok = vfs_malloc(n / MM_PAGE))) memset(o->outok, 0, n / MM_PAGE);
    o->raw = o->base;
    o->npages = n / MM_PAGE;
    o->obj = 1;
    o->vn = vn;
    o->whole = w;
    w->addr = o->base;
    w->len = n;
    w->b = o;
    w->flags = UM_SHARED | UM_OBJ;
    w->prot = PROT_READ | PROT_WRITE;
    o->onext = mm_objs;
    mm_objs = o;
    return o;
}

// an object's last view gone: its changes written to its file, and it goes
static void mm_ofree(struct mblk *o) {
    struct mblk **pp;
    if (o->vn && mm_wb(0, o->whole, o->base, o->npages * MM_PAGE))
        klog("mmap: a shared map's changes not all written back\n");
    pp = &mm_objs;
    while (*pp && *pp != o) pp = &(*pp)->onext;
    if (*pp) *pp = o->onext;
    if (o->whole->f) vfs_fclose(o->whole->f);
    mmu_objfree(o->base);
    if (o->sum) free((char *)o->sum);
    if (o->outok) free(o->outok);
    free((char *)o->whole);
    free((char *)o);
}

// R's view of VN's object (VN 0: a new anonymous one), N bytes from OFF:
// its address, or -errno. The same range of a file mapped twice is one view,
// counted (DUP), at one address
static int mm_view(struct task *r, struct vnode *vn, c4off off, int n, int prot, int rdwr) {
    struct mblk *o;
    struct umap *m;
    if (!vn) off = 0;
    if (!(o = mm_obj(vn, off + n))) return 0 - E_NOMEM;
    m = (struct umap *)r->umaps;
    while (m && !(m->b == o && m->off == off && m->len == n && m->prot == prot && (m->flags & UM_RDWR) == (rdwr ? UM_RDWR : 0))) m = m->next;
    if (m) { ++m->dup; return m->addr; }
    if (!(m = (struct umap *)vfs_malloc(sizeof(struct umap)))) { if (!o->refs) mm_ofree(o); return 0 - E_NOMEM; }
    memset((char *)m, 0, sizeof(struct umap));
    m->addr = o->base + (int)off;
    m->len = n;
    m->b = o;
    m->off = off;
    m->flags = UM_SHARED | UM_OBJ | (rdwr ? UM_RDWR : 0);
    m->prot = prot;
    if (vn) { m->f = o->whole->f; vfs_fref(m->f); ++vn->mmaps; }
    ++o->refs;
    mm_link(r, m);
    mm_vadd(m, r);
    return m->addr;
}

// The spaces of the tasks whose views the object at VA has, each once, into
// D, MAX at most: how many; -1 where there are more, or one of them may not
// page now (TF_PAGEOK). A space a view of another range of the object has
// no entry for VA, and is no harm (mmu.c's swap and movers)
int mm_objspaces(int va, int **d, int max) {
    struct mblk *o;
    struct umap *m;
    int n, k;
    if (!(o = mm_objat(va))) return 0;
    n = 0;
    m = o->views;
    while (m) {
        if (!TF_PAGEOK(m->vtask)) return 0 - 1;
        if (m->vtask->mmdir) {
            k = 0;
            while (k < n && d[k] != (int *)m->vtask->mmdir) ++k;
            if (k == n) { if (n == max) return 0 - 1; d[n++] = (int *)m->vtask->mmdir; }
        }
        m = m->vnext;
    }
    return n;
}

// ---- the calls ----

// W: {addr, len, prot, flags, fd, off}
static int mm_map(struct task *t, int *w) {
    struct task *r;
    struct file *f;
    struct vnode *vn;
    struct mblk *b;
    struct umap *m, *x;
    int addr, len, prot, flags, sh, n, raw, rdwr, e;
    c4off off;
    addr = w[0]; len = w[1]; prot = w[2]; flags = w[3]; off = w[5];
    r = mm_root(t);
    e = 0;
    sh = flags & MAP_TYPE;
    if (sh == 3) sh = MAP_SHARED;            // MAP_SHARED_VALIDATE
    if (len <= 0 || off < 0 || (off & (MM_PAGE - 1)) || (sh != MAP_SHARED && sh != MAP_PRIVATE) ||
        (flags & (MAP_GROWSDOWN | MAP_HUGETLB)) || (prot & ~7)) return 0 - E_INVAL;
    if (prot & PROT_EXEC) return 0 - E_NOTSUP;
    n = (len + MM_PAGE - 1) & ~(MM_PAGE - 1);
    if (n < len || n > 0x7FFFFFFF - MM_PAGE) return 0 - E_NOMEM;
    vn = 0; f = 0; rdwr = 0;
    if (!(flags & MAP_ANONYMOUS)) {
        if (!(f = fd_get(t, w[4]))) return 0 - E_BADF;
        vn = f->vn;
        if (vn->type == VN_ZERO) vn = 0;     // /dev/zero: anonymous
        else if (vn->type != VN_RAMFILE) return 0 - E_NODEV;
        else {
            if ((f->flags & 3) == C4IX_O_WRONLY) return 0 - E_ACCES;
            rdwr = (f->flags & 3) == C4IX_O_RDWR;
            if (sh == MAP_SHARED && (prot & PROT_WRITE) && !rdwr) return 0 - E_ACCES;
            if (off + n < off || (sizeof(int) == 4 && off + n > 0x7FFFFFFF)) return 0 - E_OVERFLOW;
        }
    }
    // under the window, a shared map is a view of its file's object (or of
    // an anonymous one), at the object's addresses: not at one asked for
    if (mmu_window() && sh == MAP_SHARED) {
        if (flags & (MAP_FIXED | MAP_FIXED_NOREPLACE)) return 0 - E_INVAL;
        return mm_view(r, vn, off, n, prot, rdwr);
    }
    if (flags & (MAP_FIXED | MAP_FIXED_NOREPLACE)) {
        if (addr & (MM_PAGE - 1)) return 0 - E_INVAL;
        // eager maps are made in the task's memory: MAP_FIXED only over its
        // own maps, which it replaces
        x = (struct umap *)r->umaps;
        while (x && !(x->addr < addr + n && addr < x->addr + x->len)) x = x->next;
        if (flags & MAP_FIXED_NOREPLACE) return x ? 0 - E_EXIST : 0 - E_INVAL;
        if (!(m = mm_range(r, addr, n))) return 0 - E_INVAL;
        // (not over a view of an object: its addresses are the object's)
        x = m;
        while (x && x->addr < addr + n) { if (x->b->obj) return 0 - E_INVAL; x = x->next; }
        while (m && m->addr < addr + n) {
            mm_wb(t, m, m->addr, m->len);
            mm_unfile(m);
            m->off = off + (m->addr - addr);
            m->flags = (sh == MAP_SHARED ? UM_SHARED : 0) | (rdwr ? UM_RDWR : 0);
            m->prot = prot;
            if (vn) {
                if (!(m->f = vfs_fopen(vn, C4IX_O_RDONLY))) return 0 - E_NOMEM;
                if (sh == MAP_SHARED) ++vn->mmaps;
                // a block made without sums gets them now
                if (MM_WB(m) && !m->b->sum && !(m->b->sum = (int *)vfs_malloc(m->b->npages * sizeof(int)))) return 0 - E_NOMEM;
            }
            // made anew: under the window empty again, to be made as it is
            // touched; where it cannot be (a fork's copies share it), filled now
            if (!mmu_window() || !mmu_mapdrop(t, m->addr, m->len)) {
                if (!mm_reach(t, m->addr, m->len, 1)) return 0 - E_NOMEM;
                if ((e = mm_fill(m, m->addr, m->len))) return e;
            }
            if (mmu_window()) mmu_mapprot(t, m->addr, m->len, mm_pte(prot));
            m = m->next;
        }
        return addr;
    }
    // the block: whole pages, from a page, in the task's memory. Under the
    // window, a region of its own whose pages are made as they are first
    // touched (mmu_mapregion, mm_pgfill); under an MMU without one, a heap
    // block, whose big ones are whole pages already; without, a heap block
    b = (struct mblk *)vfs_malloc(sizeof(struct mblk));
    m = (struct umap *)vfs_malloc(sizeof(struct umap));
    raw = !b || !m ? 0 : mmu_window() ? mmu_mapregion(r, n) : task_ualloc(r, mmu_on ? n : n + MM_PAGE);
    if (!raw) { if (b) free((char *)b); if (m) free((char *)m); return 0 - E_NOMEM; }
    memset((char *)b, 0, sizeof(struct mblk));
    memset((char *)m, 0, sizeof(struct umap));
    b->raw = raw;
    b->base = (raw + MM_PAGE - 1) & ~(MM_PAGE - 1);
    b->npages = n / MM_PAGE;
    b->refs = 1;
    b->kfree = r->privs != PRIV_USER;
    b->sum = 0;
    m->addr = b->base;
    m->len = n;
    m->b = b;
    m->f = 0;
    m->off = off;
    m->flags = (sh == MAP_SHARED ? UM_SHARED : 0) | (rdwr ? UM_RDWR : 0);
    m->prot = prot;
    m->next = 0;
    if (vn && !(m->f = vfs_fopen(vn, C4IX_O_RDONLY))) { mm_unblock(b, 1); free((char *)m); return 0 - E_NOMEM; }
    if (vn && sh == MAP_SHARED) ++vn->mmaps;
    // a shared map of a file opened to write: its pages' sums. (A shared map
    // opened read-only may be mprotect'ed to write only with an fd that is
    // read-write, which it has not: EACCES.)
    if (MM_WB(m) && !(b->sum = (int *)vfs_malloc((n / MM_PAGE) * sizeof(int)))) { mm_unfile(m); mm_unblock(b, 1); free((char *)m); return 0 - E_NOMEM; }
    if (!mmu_window() && (!mm_reach(t, m->addr, n, 1) || (e = mm_fill(m, m->addr, n)))) {
        mm_unfile(m); mm_unblock(b, 1); free((char *)m);
        return e ? e : 0 - E_NOMEM;
    }
    mm_link(r, m);
    return m->addr;
}

// the pieces from M on, up to A + N, taken off R's list: each written back,
// its file and its share of its block let go
static void mm_unmap(struct task *t, struct task *r, int a, int n) {
    struct umap **pp, *m;
    pp = (struct umap **)&r->umaps;
    while ((m = *pp)) {
        if (m->addr >= a && m->addr + m->len <= a + n) {
            // a view mapped twice: the first munmap takes the second
            if (m->dup) { --m->dup; pp = &m->next; continue; }
            // written back while it is still on the list: under the window its
            // pages are reached as its map says (mm_pgflags)
            mm_wb(t, m, m->addr, m->len);
            *pp = m->next;
            mm_unfile(m);
            // a view: off its object's list, out of the task's space, the
            // object's pages kept
            if (m->b->obj) { mm_vdel(m); mmu_mapprot(t, m->addr, m->len, 0); }
            // a hole, under the window: its pages gone, and a touch refused
            // (the last piece takes its whole region with it)
            else if (mmu_window() && m->b->refs > 1 && !mmu_mapdrop(t, m->addr, m->len)) mmu_mapprot(t, m->addr, m->len, 0);
            mm_unblock(m->b, 1);
            free((char *)m);
            continue;
        }
        pp = &m->next;
    }
}

static int mm_call(struct task *t, int op, int *w) {
    struct task *r;
    struct umap *m;
    int a, n, e, r2;
    r = mm_root(t);
    a = w[0];
    n = w[1] > 0 ? (w[1] + MM_PAGE - 1) & ~(MM_PAGE - 1) : w[1];
    if (a & (MM_PAGE - 1)) return 0 - E_INVAL;
    if (op == MM_UNMAP) {
        if (n <= 0 || !mm_range(r, a, n)) return 0 - E_INVAL;
        mm_unmap(t, r, a, n);
        return 0;
    }
    if (n < 0) return 0 - E_INVAL;
    if (n == 0) return 0;
    if (op == MM_PROTECT) {
        if (w[2] & ~7) return 0 - E_INVAL;
        if (w[2] & PROT_EXEC) return 0 - E_NOTSUP;
        // the whole range first: a shared map of a file not open to write
        // may not be made writable
        m = (struct umap *)r->umaps;
        while (m) {
            if (m->addr < a + n && a < m->addr + m->len && (w[2] & PROT_WRITE) && m->f &&
                (m->flags & UM_SHARED) && !(m->flags & UM_RDWR)) return 0 - E_ACCES;
            m = m->next;
        }
        if (!(m = mm_range(r, a, n))) return 0 - E_INVAL;
        while (m && m->addr < a + n) {
            m->prot = w[2];
            if (mmu_window()) mmu_mapprot(t, m->addr, m->len, mm_pte(w[2]));
            m = m->next;
        }
        return 0;
    }
    if (op == MM_SYNC) {
        if ((w[2] & ~(MS_ASYNC | MS_INVALIDATE | MS_SYNC)) || (w[2] & (MS_ASYNC | MS_SYNC)) == (MS_ASYNC | MS_SYNC)) return 0 - E_INVAL;
        if (!(m = mm_range(r, a, n))) return 0 - E_NOMEM;
        e = 0;
        while (m && m->addr < a + n) { if ((r2 = mm_wb(t, m, m->addr, m->len))) e = r2; m = m->next; }
        return e;
    }
    if (op == MM_ADVISE) {
        if (w[2] < 0 || w[2] > 25) return 0 - E_INVAL;
        if (!(m = mm_range(r, a, n))) return 0 - E_NOMEM;
        // MADV_DONTNEED: a private map's pages as they were made, zeros or the
        // file's bytes; a shared one's are the file's, and stay
        if (w[2] == MADV_DONTNEED) {
            while (m && m->addr < a + n) {
                // (under the window, as never touched: made again when they are)
                if (m->flags & UM_SHARED) { if (mmu_window() && !m->b->obj && !mm_wb(t, m, m->addr, m->len)) mmu_mapdrop(t, m->addr, m->len); }
                else if ((!mmu_window() || !mmu_mapdrop(t, m->addr, m->len)) && mm_reach(t, m->addr, m->len, 1)) mm_fill(m, m->addr, m->len);
                m = m->next;
            }
        }
        return 0;
    }
    return 0 - E_INVAL;
}

// SYS_MMAN: OP (MM_*), and W its record, the kernel's copy
int mm_sys(struct task *t, int op, int *w) {
    if (!t) return 0 - E_INVAL;
    if (op == MM_MAP) return mm_map(t, w);
    return mm_call(t, op, w);
}

// ---- what else a map is part of ----

// T's maps, all of them, as it exits or execs: written back (WB, where they
// can be reached from here), their files and blocks let go of. Its blocks go
// with the task's memory after (task_ufree_all), and are not given back here.
void mm_drop(struct task *t, int wb) {
    struct umap *m, *n;
    int lost;
    if (!t->umaps) return;
    lost = 0;
    // every map written back while they are all on the list (mm_unmap), then let go
    m = (struct umap *)t->umaps;
    while (m) {
        if (MM_WB(m) && m->b->sum && (!wb || mm_wb(t, m, m->addr, m->len))) lost = 1;
        m = m->next;
    }
    m = (struct umap *)t->umaps;
    t->umaps = 0;
    while (m) {
        n = m->next;
        mm_unfile(m);
        // a view: off its object's list, out of its space (execve keeps the space)
        if (m->b->obj) { mm_vdel(m); mmu_mapprot(t, m->addr, m->len, 0); }
        mm_unblock(m->b, 0);
        free((char *)m);
        m = n;
    }
    if (lost) klog("task %d (%s): shared maps not all written back\n", t->id, t->name);
}

// fork (under the MMU): C's memory is a copy of P's, at the same addresses,
// so C has P's private maps too, in blocks of its own, and views of the same
// objects. 0: no memory for them
int mm_fork(struct task *p, struct task *c) {
    struct umap *m, *n, *x;
    struct mblk *b;
    int k;
    p = mm_root(p);
    m = (struct umap *)p->umaps;
    while (m) {
        if (!(n = (struct umap *)vfs_malloc(sizeof(struct umap)))) return 0;
        memcpy((char *)n, (char *)m, sizeof(struct umap));
        // a view: the child's is of the same object (mmu_fork copies none of it)
        // the block's copy: one per block, shared by its pieces as P's are
        x = (struct umap *)c->umaps;
        while (x && x->b->raw != m->b->raw) x = x->next;
        if (m->b->obj) { b = m->b; ++b->refs; }
        else if (x) { b = x->b; ++b->refs; }
        else {
            if (!(b = (struct mblk *)vfs_malloc(sizeof(struct mblk)))) { free((char *)n); return 0; }
            memcpy((char *)b, (char *)m->b, sizeof(struct mblk));
            b->refs = 1;
            b->kfree = 0;
            if (m->b->sum) {
                k = m->b->npages;
                if (!(b->sum = (int *)vfs_malloc(k * sizeof(int)))) { free((char *)b); free((char *)n); return 0; }
                memcpy((char *)b->sum, (char *)m->b->sum, k * sizeof(int));
            }
        }
        n->b = b;
        if (n->f) { vfs_fref(n->f); if (n->flags & UM_SHARED) ++n->f->vn->mmaps; }
        n->next = 0;
        n->vnext = 0;
        mm_link(c, n);
        mm_vadd(n, c);
        m = m->next;
    }
    return 1;
}

// ---- under the window: a map's pages as they are touched (mmu.c) ----

static struct umap *mm_at(struct task *t, int va) {
    struct umap *m;
    if (!(t = mm_root(t))) return 0;
    m = (struct umap *)t->umaps;
    while (m && !(va >= m->addr && va < m->addr + m->len)) m = m->next;
    return m;
}
// T's page at VA: its entry's bits, as its PROT says (0, PROT_NONE), or -1
// where no map of T's has it (a hole munmap left)
int mm_pgflags(struct task *t, int va) {
    struct umap *m;
    return (m = mm_at(t, va)) ? mm_pte(m->prot) : 0 - 1;
}
// ... its first use: the frame F filled, zeros or the file's bytes, and its
// sum taken, where it is to be written back. (The file is read here, at the
// fault, with the kernel lock held: plan-mmap.md's risk 2.)
void mm_pgfill(struct task *t, int va, char *f) {
    struct mblk *o;
    struct umap *m;
    c4off at, end;
    int k;
    memset(f, 0, MM_PAGE);
    if ((o = mm_objat(va))) m = o->whole;
    else if (!(m = mm_at(t, va))) return;
    if (m->f) {
        at = m->off + (va - m->addr);
        end = VN_END(m->f->vn);
        if (at < end) {
            k = end - at < MM_PAGE ? (int)(end - at) : MM_PAGE;
            if (vfs_pread(m->f->vn, f, at, k) < 0)
                klog("mmap: a map's page at 0x%08x could not be read from its file\n", va);
        }
    }
    if (m->b->sum) m->b->sum[(va - m->b->base) / MM_PAGE] = mm_sum((int *)f);
}
// An object's page at VA going out from frame F (mmu_objout): whether it is
// as its sum says, so that write-back need not bring it back to look
void mm_pgout(int va, char *f) {
    struct mblk *o;
    int k;
    if (!(o = mm_objat(va)) || !o->sum || !o->outok) return;
    k = (va - o->base) / MM_PAGE;
    o->outok[k] = o->sum[k] == mm_sum((int *)f);
}
// before a fork (under the window): every page of T's maps of files made, as
// the child's copy of a page not made yet would be zeros (mmu_copy). 0: no
// memory for them
int mm_prefork(struct task *t) {
    struct umap *m;
    int a;
    if (!mmu_window() || !(t = mm_root(t))) return 1;
    m = (struct umap *)t->umaps;
    while (m) {
        if (m->f && !m->b->obj) {
            a = m->addr;
            while (a < m->addr + m->len) { if (!mmu_mapstate(t, a) && !mmu_mapkern(t, a)) return 0; a = a + MM_PAGE; }
        }
        m = m->next;
    }
    return 1;
}

// N bytes from SRC (0: zeros) into M's pages at D, a page at a time: those
// made, each reached and its sum taken again (one not made yet will be read
// from the file, which has them already)
static void mm_put(struct task *t, struct umap *m, int d, char *src, int n) {
    int a, k;
    while (n > 0) {
        a = d & ~(MM_PAGE - 1);
        k = a + MM_PAGE - d < n ? a + MM_PAGE - d : n;
        if (mm_made(t, a) && mm_reach(t, a, MM_PAGE, 1)) {
            if (src) memcpy((char *)d, src, k); else memset((char *)d, 0, k);
            mm_resum(m, a, MM_PAGE);
        }
        d = d + k;
        if (src) src = src + k;
        n = n - k;
    }
}

// What a file's reads, writes, cuts and syncs look at: under the window, its
// objects, each whole (a private map is a copy of its own); without, the
// shared maps of every task, where every task's memory is the kernel's to
// reach, or of the running one under an MMU without a window. The next of
// them after M (0: the first), whose task is *TP
static struct umap *mm_hnext(struct task **tp, struct umap *m) {
    struct mblk *o;
    if (mmu_window()) {
        *tp = 0;
        o = m ? m->b->onext : mm_objs;
        return o ? o->whole : 0;
    }
    if (m && m->next) return m->next;
    if (!m) *tp = mmu_on ? mm_root(sched_current()) : task_head;
    else *tp = mmu_on ? 0 : (*tp)->next;
    while (*tp && !(*tp)->umaps) *tp = mmu_on ? 0 : (*tp)->next;
    return *tp ? (struct umap *)(*tp)->umaps : 0;
}

// a write() of N bytes at POS to VN, from BUF: put into the shared maps of it
void mm_wrote(struct vnode *vn, c4off pos, char *buf, int n) {
    struct task *t;
    struct umap *m;
    c4off s, e;
    int d;
    t = 0;
    m = mm_hnext(&t, 0);
    while (m) {
        if (m->f && m->f->vn == vn && (m->flags & UM_SHARED)) {
            s = pos > m->off ? pos : m->off;
            e = pos + n < m->off + m->len ? pos + n : m->off + m->len;
            d = m->addr + (int)(s - m->off);
            if (s < e && (char *)d != buf + (int)(s - pos)) mm_put(t, m, d, buf + (int)(s - pos), (int)(e - s));
        }
        m = mm_hnext(&t, m);
    }
}

// a read() of N bytes at POS of VN is to come: the maps' changes there
// written to it first
void mm_reading(struct vnode *vn, c4off pos, int n) {
    struct task *t;
    struct umap *m;
    c4off s, e;
    int d;
    t = 0;
    m = mm_hnext(&t, 0);
    while (m) {
        if (m->f && m->f->vn == vn && MM_WB(m)) {
            s = pos > m->off ? pos : m->off;
            e = pos + n < m->off + m->len ? pos + n : m->off + m->len;
            if (s < e) {
                d = (m->addr + (int)(s - m->off)) & ~(MM_PAGE - 1);
                mm_wb(t, m, d, ((m->addr + (int)(e - m->off) + MM_PAGE - 1) & ~(MM_PAGE - 1)) - d);
            }
        }
        m = mm_hnext(&t, m);
    }
}

// VN cut to LEN: what its shared maps had past it reads as zeros
void mm_truncated(struct vnode *vn, c4off len) {
    struct task *t;
    struct umap *m;
    int d, k;
    t = 0;
    m = mm_hnext(&t, 0);
    while (m) {
        if (m->f && m->f->vn == vn && (m->flags & UM_SHARED) && len < m->off + m->len) {
            d = len > m->off ? m->addr + (int)(len - m->off) : m->addr;
            k = m->addr + m->len - d;
            mm_put(t, m, d, 0, k);
        }
        m = mm_hnext(&t, m);
    }
}

// sync and fsync: every map's changes written
int mm_sync() {
    struct task *t;
    struct umap *m;
    int r;
    r = 0;
    t = 0;
    m = mm_hnext(&t, 0);
    while (m) {
        if (MM_WB(m) && mm_wb(t, m, m->addr, m->len)) r = 0 - E_IO;
        m = mm_hnext(&t, m);
    }
    return r;
}

// /proc/N/maps: a line a map, as Linux's (its maps only: not the image, the
// heap or the stack). Into D, CAP bytes: how many it took, or more than CAP
// when it needs more room
static char mm_digits[17] = "0123456789abcdef";
static int mm_hex(char *d, int n, int v) {
    int i, k;
    k = 8;
    while (k < 2 * (int)sizeof(int) && (v >> (4 * k)) != 0) ++k;
    i = k;
    while (i > 0) { --i; d[n + i] = mm_digits[v & 15]; v = v >> 4; }
    return n + k;
}
static int mm_dec(char *d, int n, int v) {
    char b[24];
    int k;
    b[0] = '0' + v % 10;
    v = v / 10;
    k = 1;
    while (v) { b[k] = '0' + v % 10; v = v / 10; ++k; }
    while (k > 0) { --k; d[n] = b[k]; ++n; }
    return n;
}
int mm_maps_text(struct task *t, char *d, int cap) {
    struct umap *m;
    char p[PATH_MAX];
    int n, k, i;
    n = 0;
    if (!(t = mm_root(t))) return 0;
    m = (struct umap *)t->umaps;
    while (m) {
        k = 0;
        if (m->f && (k = vfs_vnpath(m->f->vn, p, PATH_MAX)) < 0) k = 0;
        if (n + 64 + k + 12 > cap) return n + 64 + k + 12 + 1024;
        n = mm_hex(d, n, m->addr);
        d[n++] = '-';
        n = mm_hex(d, n, m->addr + m->len);
        d[n++] = ' ';
        d[n++] = (m->prot & PROT_READ) ? 'r' : '-';
        d[n++] = (m->prot & PROT_WRITE) ? 'w' : '-';
        d[n++] = '-';
        d[n++] = (m->flags & UM_SHARED) ? 's' : 'p';
        d[n++] = ' ';
        n = mm_hex(d, n, (int)m->off);
        memcpy(d + n, " 00:00 ", 7);
        n = n + 7;
        i = m->f ? m->f->vn->ino : 0;
        n = mm_dec(d, n, i);
        if (m->f) {
            d[n++] = ' ';
            while (n % 8) d[n++] = ' ';
            if (k > 0) { memcpy(d + n, p, k); n = n + k; }
            else { memcpy(d + n, "(deleted)", 9); n = n + 9; }
        }
        d[n++] = 10;
        m = m->next;
    }
    return n;
}
