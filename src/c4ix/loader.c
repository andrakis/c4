//
// C4IX .c4r loader: read an image from the RAM filesystem or the host,
// relocate it, and hand back an entry address -- the in-kernel port of c4l.c's
// parser. No invoke-stub gymnastics here: the kernel is c4lc code,
// so calling loaded code is an ordinary indirect call.
//
// task_spawn wraps it into the task machinery: the entry becomes a
// task through the normal shim, and the image segments are freed when
// the task is reaped. Constructors and destructors are resolved here
// but RUN BY THE TASK, in task_shim -- this function executes in the
// spawning task's context, and a constructor that asks who it is must
// not be told the parent.
//
// Shared libraries. An image linked with `c4rlink -l LIB` still holds
// symbol patches -- references to what LIB defines -- and a static
// global named __c4_needed for each library, whose value is the data
// offset of its run-time path ("/lib/libc4ix.c4s"). The loader reads
// the image, then every library it needs (and every library THOSE
// need, each once), and resolves each module's symbol patches against
// what the libraries export: their non-static functions and globals --
// in its code, and in a program's data words that name them (link_dsyms).
// Each task gets its own copy of every library's DATA, freed with the
// task -- a library's globals, errno and stdio buffers among them,
// belong to the task that uses them. Its CODE is shared when the
// library was compiled -fpic: c4lc then reaches every datum through
// __c4_dbase, a word the loader gives that library and the scheduler
// sets to the running task's copy of its data at every switch
// (loader_switch). The first task to load such a library leaves its
// relocated code in a cache, with the file as the template every later
// task's data copy is made from, so the second task loads a library
// without reading or relocating its code -- while the file is the one
// it was read from: a library copied over since is read again for the
// next task (shlib_find), and no reboot is needed. A library built without
// -fpic is loaded whole, code and all, for every task. Library
// constructors run before the program's, deepest library first.
//
// Relocation, the pass that puts each image's addresses into its code and
// data, is the host's where the machine has C4IX's accelerators (CX_RELOC,
// reloc_run) and this file's C (reloc_c) where it has not; --relocheck makes
// it both ways and compares them. A cached library keeps its exports' hash and
// its data's patches (mod_keep), and an image's symbols are walked once
// (mod_symwalk): a big program's load is a sixth of what it was
// (plan-noreloc.md).
//

#include "c4ix.h"
#include "include/c4ix_accel.h"

// what a program's data may ask for, its zeros included: 256 MB, or half
// the user window where that is more (mmu.c mmu_init, plan-bigva B1), or
// what --data-max said (init.c)
int loader_memmax = 268435456;
enum { C4R_BUF_MAX = 268435456,   // a 256 MB image limit, what a program's data may ask for
                                  // (loader_memmax): PostgreSQL's postgres is 41 MB at 32
                                  // bits, vim at 64 is 25, Duke Nukem 3D is over 4
                                  // (games/duke3d), and the buffer is only as
                                  // big as the file after its code (below)
       LIB_MAX = 8,               // libraries one program may load, in all
       NEED_MAX = 16,             // __c4_needed symbols mod_read notes in one image (more: scanned for)
       SCLASS_FUN = 129, SCLASS_GLO = 131, SATTR_STATIC = 8, SATTR_EXTERN = 16 };

// Set while a caller is TRYING candidate paths and a miss is expected
// -- a bare C4KE program name may match a real file that is not an
// image at all. Complaints about those are noise, not diagnosis.
int loader_quiet;
int loader_err;
// the program c4r_load read first, the one asked for (U2): its mode bits,
// owner and group for setuid at exec, -1 for a host file
int loader_xmode, loader_xuid, loader_xgid;
static int loader_xmain;

// One image, read and relocated, with its file still at hand (from the
// 'D' marker on: the code is read where it goes): the symbol patches and the symbol table are read out of it in place.
struct c4r_mod {
    int w32;                      // a 32-bit program's (mod_read32): its code, patches and lists are 4-byte words
    int lp64;                     // c4lc -mlp64's (.c4r version 4, plan-lp64 L3): its libraries are LP64 too
    char *buf;
    int *code;
    char *data;
    int entry;
    char *patches; int npatch;    // the patch section, in buf
    char *syms; int nsym;         // the symbol section, in buf
    int *cons; int ncons;         // constructor offsets, in buf
    int *des; int ndes;           // destructor offsets, in buf
    char *path;                   // a library's run-time path, for messages
    char *dtmpl;                  // the data as the file has it, in buf
    int datalen, memsz;
    int pic;                      // -fpic: refers to __c4_dbase
    int codelen;                  // code words
    int shared;                   // its code is the cache's: neither relink nor free it
    int *slot;                    // pic: the word that holds the task's data base
    int buflen;                   // bytes in buf: the file after its code
    int fino, fmtime, fsize;      // a library: the file it was read from (mod_fileid)
    // From mod_read to the end of the load (c4r_load frees them):
    int *idx;                     // its symbols by id, and their addresses (mod_index), or 0
    int *sidx; int ns, scap;      // where its symbol patches are (reloc_run), if ns <= scap
    int need[NEED_MAX]; int nneed;    // its __c4_needed symbols, as offsets into syms; -1: not noted
    int dsym;                     // it names __c4_dsym: data words name a library's symbols (link_dsyms)
    // A cached library's, for every later load (c4r_load's caching):
    int *xt;                      // its exports' hash (mod_exports), or 0
    int *dpatch; int ndpatch;     // its data's patches alone (-3, -4), or 0
};

// -fpic libraries, loaded once: the first task's mod, kept, by path
struct shlib {
    char path[96];
    struct c4r_mod *mod;
    struct shlib *next;
};
static struct shlib *shlibs;

static int loader_word(char *p) {
    return *(int *)p;
}

// a 4-byte word, little-endian, sign-extended to the kernel's word; and stored
static int rd4(char *p) {
    int v;
    v = (p[0] & 255) | ((p[1] & 255) << 8) | ((p[2] & 255) << 16) | ((p[3] & 255) << 24);
    if (v & 0x80000000L) v = v | (0 - 1 - 0xFFFFFFFFL);
    return v;
}
static void wr4(char *p, int v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

// The words of the images of one load (plan-compat32 C4): a 32-bit
// program's and its libraries' symbols, patches and lists are 4 bytes,
// a 64-bit one's the kernel's. Set by c4r_load and mod_read32
static int lw = sizeof(int);
static int lword(char *p) { return lw == 4 ? rd4(p) : *(int *)p; }
// patch K's word J of M, its code word at index I (stored, and its address)
static int mpat(struct c4r_mod *m, int k, int j);
static void mcode_set(struct c4r_mod *m, int i, int v);
static int mcode_at(struct c4r_mod *m, int i);

static int loader_nameis(char *p, int len, char *want) {
    int i;
    i = 0;
    while (i < len) {
        if (!want[i]) return 0;
        if (p[i] != want[i]) return 0;
        ++i;
    }
    return want[i] == 0;
}

// A symbol record (load-c4r.c): id, type, class and attrs as words,
// then a 1-byte name length, the name, then the value word.
// (in the load's words, lw: a 32-bit program's are 4 bytes)
static int sym_class(char *p) { return lword(p + 2 * lw); }
static int sym_attrs(char *p) { return lword(p + 3 * lw); }
static int sym_namelen(char *p) { return p[4 * lw] & 255; }
static char *sym_name(char *p) { return p + 4 * lw + 1; }
static int sym_value(char *p) { return lword(p + 4 * lw + 1 + sym_namelen(p)); }
static char *sym_next(char *p) { return p + 5 * lw + 1 + sym_namelen(p); }

static void mod_data_relocate(struct c4r_mod *m, char *d);
static int *mod_exports(struct c4r_mod *m);

// The image is a user task's: what it points at, it points at where user
// mode sees it (mmu.c, the user window). Each setter puts back what it
// found: a kernel task's load (init's) sleeps on its disk's reads and lets
// the others run, and a program's spawn then loads a whole image inside
// it -- init's console shell, linked to its libraries' memory addresses
// when /etc/rc's shell ran a program meanwhile, died at its first call
// into libc4ix ("shared library code, not mapped"; a --root boot,
// docs/c4ix-pi.md)
int loader_uva;
static int L(int p) { return loader_uva ? mmu_uva(p) : p; }

// ---- the relocation pass: the host's (CX_RELOC) where it can, else the C ----
// RB's block, c4ix_accel.h. --relocheck (init): each pass the op makes is
// made by the C too, on a copy of what it started from, and the two compared
int loader_check;

// CX_RELOC's loop in C, the op's to the word: where the machine has no
// accelerators (native c4m, c4bb, C4DOS), where they are turned off, and
// what --relocheck holds the op to
static void reloc_c(int *b) {
    int *w, *code, *sidx;
    char *data;
    int k, n, t, at, codelen, dlast, ubase, dbase, dcode, scap, ns, donly;
    code = (int *)b[RB_CODE]; codelen = b[RB_CODELEN];
    data = (char *)b[RB_DATA]; dlast = b[RB_DLAST];
    w = (int *)b[RB_PATCHES]; n = b[RB_N];
    ubase = b[RB_UBASE]; dbase = b[RB_DBASE]; dcode = b[RB_DCODE];
    sidx = (int *)b[RB_SIDX]; scap = b[RB_SCAP]; donly = b[RB_DONLY];
    b[RB_BAD] = 0 - 1;
    ns = 0;
    k = 0;
    while (k < n) {
        t = w[0];
        at = w[1];
        if (!donly || t < -2) {
            if (at < 0 || at > (t < -2 ? dlast : codelen - 1)) { b[RB_BAD] = k; break; }
            if (t >= 0) { if (ns < scap) sidx[ns] = k; ++ns; }
            else if (t == -1) code[at] = ubase + w[2] * sizeof(int);
            else if (t == -2) code[at] = dcode + w[2];
            else if (t == -3) *(int *)(data + at) = ubase + w[2] * sizeof(int);
            else if (t == -4) *(int *)(data + at) = dbase + w[2];
        }
        w = w + 3;
        ++k;
    }
    b[RB_NS] = ns;
}

// the first word at which A and B (N bytes) differ, or -1
static int reloc_differ(char *a, char *b, int n) {
    int i;
    if (!memcmp(a, b, n)) return 0 - 1;
    i = 0;
    while (i + sizeof(int) <= n && !memcmp(a + i, b + i, sizeof(int))) i = i + sizeof(int);
    return i / sizeof(int);
}

static void reloc_run(int *b, char *what) {
    int c[16];
    int x, nc, nd, ns, dc, dd, di;
    char *cc, *cd, *cs;
    x = cx_find();
    if (!x) {
        if (loader_check) kprintf("c4ix: relocheck: %s: no accelerator, the C\n", what);
        reloc_c(b);
        return;
    }
    if (!loader_check) { cx_reloc(x, (int)b); return; }
    // the op on the image, the C on a copy of it as it was
    nc = b[RB_CODE] ? b[RB_CODELEN] * sizeof(int) : 0;
    nd = b[RB_DATA] ? b[RB_DLAST] + sizeof(int) : 0;
    ns = b[RB_SIDX] && b[RB_SCAP] > 0 ? b[RB_SCAP] * sizeof(int) : 0;
    cc = nc ? malloc(nc) : 0;
    cd = nd ? malloc(nd) : 0;
    cs = ns ? malloc(ns) : 0;
    if ((nc && !cc) || (nd && !cd) || (ns && !cs)) {
        kprintf("c4ix: relocheck: %s: no memory for the copy, not checked\n", what);
        if (cc) free(cc);
        if (cd) free(cd);
        if (cs) free(cs);
        cx_reloc(x, (int)b);
        return;
    }
    if (nc) memcpy(cc, (char *)b[RB_CODE], nc);
    if (nd) memcpy(cd, (char *)b[RB_DATA], nd);
    if (ns) memcpy(cs, (char *)b[RB_SIDX], ns);
    memcpy((char *)c, (char *)b, sizeof(c));
    c[RB_CODE] = (int)cc; c[RB_DATA] = (int)cd; c[RB_SIDX] = (int)cs;
    cx_reloc(x, (int)b);
    reloc_c(c);
    dc = nc ? reloc_differ((char *)b[RB_CODE], cc, nc) : 0 - 1;
    dd = nd ? reloc_differ((char *)b[RB_DATA], cd, nd) : 0 - 1;
    di = ns ? reloc_differ((char *)b[RB_SIDX], cs, ns) : 0 - 1;
    if (dc >= 0 || dd >= 0 || di >= 0 || b[RB_BAD] != c[RB_BAD] || b[RB_NS] != c[RB_NS])
        kprintf("c4ix: relocheck: %s: the op and the C differ: code word %d, data word %d, symbol index %d, bad %d/%d, symbols %d/%d\n",
                what, dc, dd, di, b[RB_BAD], c[RB_BAD], b[RB_NS], c[RB_NS]);
    else kprintf("c4ix: relocheck: %s: the op and the C agree (%d patches%s)\n", what, b[RB_N], b[RB_DONLY] ? ", data" : "");
    if (cc) free(cc);
    if (cd) free(cd);
    if (cs) free(cs);
}

// One walk over M's symbols, made once by mod_read: its table by id (what
// mod_index made at the link, the addresses after it 0), whether it is -fpic
// (it names __c4_dbase), and where its __c4_needed symbols are
// (load_libraries). The names are told apart by their length first, so a
// symbol costs a compare or two: vim's 12,600 were looked at three times by
// name, 3.6 M of its 36 M instructions to load (plan-noreloc R5). No memory for
// the table: the link makes it, as before.
// a module's patches, code words and code addresses in its own word
static int mpat(struct c4r_mod *m, int k, int j) { return m->w32 ? rd4(m->patches + 12 * k + 4 * j) : ((int *)m->patches)[3 * k + j]; }
static void mcode_set(struct c4r_mod *m, int i, int v) { if (m->w32) wr4((char *)m->code + 4 * i, v); else m->code[i] = v; }
static void mdata_set(struct c4r_mod *m, int at, int v) { if (m->w32) wr4(m->data + at, v); else *(int *)(m->data + at) = v; }
static int mcode_at(struct c4r_mod *m, int i) { return m->w32 ? (int)m->code + 4 * i : (int)(m->code + i); }

static void mod_symwalk(struct c4r_mod *m) {
    char *p;
    int i, id, len;
    int *t;
    t = m->nsym ? (int *)malloc(m->nsym * 2 * sizeof(int)) : 0;
    if (t) memset((char *)t, 0, m->nsym * 2 * sizeof(int));
    m->idx = t;
    m->pic = 0;
    m->nneed = 0;
    m->dsym = 0;
    p = m->syms;
    i = 0;
    while (i < m->nsym) {
        id = lword(p);
        if (t && id >= 0 && id < m->nsym && !t[id]) t[id] = (int)p;
        len = sym_namelen(p);
        if (len == 10 && loader_nameis(sym_name(p), 10, "__c4_dbase")) m->pic = 1;
        else if (len == 11 && sym_class(p) == SCLASS_GLO && loader_nameis(sym_name(p), 11, "__c4_needed")) {
            if (m->nneed >= 0 && m->nneed < NEED_MAX) { m->need[m->nneed] = p - m->syms; m->nneed = m->nneed + 1; }
            else m->nneed = 0 - 1;   // more than it notes: load_libraries looks at every symbol
        }
        else if (len == 9 && sym_class(p) == SCLASS_GLO && loader_nameis(sym_name(p), 9, "__c4_dsym")) m->dsym = 1;
        p = sym_next(p);
        ++i;
    }
}

// What one load needs of M until its link, and no longer
static void mod_loadfree(struct c4r_mod *m) {
    if (m->idx) free((char *)m->idx);
    if (m->sidx) free((char *)m->sidx);
    m->idx = 0;
    m->sidx = 0;
}

static void mod_free(struct c4r_mod *m) {
    mod_loadfree(m);
    if (m->shared) { if (m->data) ufree((int)m->data); m->data = 0; m->code = 0; m->buf = 0; return; }
    if (m->code) ufree((int)m->code);
    if (m->data) ufree((int)m->data);
    if (m->buf) free(m->buf);
    m->code = 0; m->data = 0; m->buf = 0;
}

// PATH did not fit: said, with how much, and the shell says "out of
// memory" where it would say "cannot find" (loader_err). 0.
static int loader_nomem(char *path, int bytes) {
    loader_err = SPAWN_NOMEM;
    kprintf("c4ix: loader: out of memory loading %s (%d KB)\n", path, (bytes + 1023) / 1024);
    return 0;
}

// N bytes of the image at OFF into DST: from the RAM file VN, or the
// host file FD, which is read in order, a chunk at a time. 1 when all
// of them came.
static int mod_in(int fd, struct vnode *vn, int off, char *dst, int n) {
    int got, k;
    if (vn) return vfs_pread(vn, dst, off, n) == n;
    got = 0;
    while (got < n && (k = read(fd, dst + got, n - got < 65536 ? n - got : 65536)) > 0) got = got + k;
    return got == n;
}

// mod_in did not: PATH's bytes could not be had, and why. 0.
static int mod_unread(int fd, struct vnode *vn, char *path) {
    if (fd >= 0) close(fd);
    if (vn && vfs_preaderr() == 12) {
        loader_err = SPAWN_NOMEM;
        kprintf("c4ix: loader: out of memory reading %s\n", path);
    } else kprintf("c4ix: loader: cannot read %s: the %s did not give its bytes\n", path, vn && vn->e2 ? "disk" : "host");
    return 0;
}

// A file is whatever whoever wrote it put there, and the kernel reads it: every
// count and offset in it is held against what there is before it is used
// (mod_read), so that a damaged program, or one made to, is "not a program"
// and nothing worse. What follows the code in the file is a run of sections:
// mod_sect takes the next one, N things of SIZE bytes after a marker word,
// from *P, where *LEFT bytes remain. Its address, or 0 if it is not all there.
static char *mod_sect(char **p, int *left, int n, int size) {
    char *s;
    if (*left < sizeof(int) || n < 0 || n > (*left - sizeof(int)) / size) return 0;
    s = *p + sizeof(int);
    *p = s + n * size;
    *left = *left - sizeof(int) - n * size;
    return s;
}
// the N symbols at P, whose lengths are in themselves: are they all in LEFT bytes
static int mod_symsok(char *p, int left, int n) {
    int k;
    while (n > 0) {
        if (left < 4 * lw + 1) return 0;
        k = 5 * lw + 1 + sym_namelen(p);
        if (k > left) return 0;
        p = p + k;
        left = left - k;
        --n;
    }
    return 1;
}
static int mod_bad(char *path, char *what, int *code, char *data, char *buf) {
    kprintf("c4ix: loader: %s is damaged: %s\n", path, what);
    ufree((int)code);
    if (data) ufree((int)data);
    free(buf);
    return 0;
}

// ---- a 32-bit program on the 64-bit kernel (plan-compat32 C2) ----
//
// Its header's lengths, its code, its patches and its constructor and
// destructor lists are 4-byte words, read and written as such here,
// whatever the kernel's word. Static programs only, for now: a patch that
// names a symbol (a shared library's) is refused, and so is a program
// whose data asks for more than its words reach. Relocated in C.


// mod_sect's, with a 4-byte marker
static char *mod_sect4(char **p, int *left, int n, int size) {
    char *s;
    if (*left < 4 || n < 0 || n > (*left - 4) / size) return 0;
    s = *p + 4;
    *p = s + n * size;
    *left = *left - 4 - n * size;
    return s;
}

// mod_in for a 32-bit image: a host file is read in order, and mod_read
// took a 64-bit header's bytes from it (13 + 8 words), more than a 32-bit
// header has: those past it are in HDR, and come first
static int mod_in32(int fd, struct vnode *vn, int off, char *dst, int n, char *hdr) {
    int have, k;
    if (vn) return mod_in(fd, vn, off, dst, n);
    have = 13 + 8 * sizeof(int);
    k = 0;
    if (off < have) { k = have - off; if (k > n) k = n; memcpy(dst, hdr + off, k); }
    return k == n || mod_in(fd, vn, off + k, dst + k, n - k);
}

// PATH's image after the header HDR (FD or VN, TOTAL bytes), into M. 1, or 0 and why
static int mod_read32(int fd, struct vnode *vn, char *path, struct c4r_mod *m, int total, char *hdr) {
    char *buf, *p, *data, *w, *code;
    int hlen, rest, entry, codelen, datalen, patchlen, symlen, conslen, deslen, memsz, k, t, at, v, ubase, dbase;
    hlen = 13 + 8 * 4;
    if (total < hlen) {
        if (fd >= 0) close(fd);
        kprintf("c4ix: loader: %s is not a .c4r\n", path);
        return 0;
    }
    p = hdr;
    // LP64 (version 4) is a 64-bit model: c4lc writes no 32-bit one
    if (p[3] == 4) {
        if (fd >= 0) close(fd);
        kprintf("c4ix: loader: %s says LP64 and is 32-bit, which no compiler writes\n", path);
        return 0;
    }
    memsz = p[3] >= 3 ? rd4(p + 5) : 0;
    p = p + 13;
    entry = rd4(p); codelen = rd4(p + 4); datalen = rd4(p + 8); patchlen = rd4(p + 12);
    symlen = rd4(p + 16); conslen = rd4(p + 20); deslen = rd4(p + 24);
    if (memsz >= 0 && memsz < datalen) memsz = datalen;
    rest = 0 - 1;
    if (codelen >= 0 && codelen <= (total - hlen) / 4) rest = total - hlen - codelen * 4;
    if (rest < 4 || datalen < 0 || datalen > rest - 4 || memsz < 0 || memsz > loader_memmax || entry >= codelen) {
        if (fd >= 0) close(fd);
        kprintf("c4ix: loader: %s is cut short\n", path);
        return 0;
    }
    if (!(code = (char *)umalloc(codelen * 4 + 4))) {
        if (fd >= 0) close(fd);
        return loader_nomem(path, codelen * 4);
    }
    if (!mod_in32(fd, vn, hlen, code, codelen * 4, hdr)) { ufree((int)code); return mod_unread(fd, vn, path); }
    if (!(buf = vfs_malloc(rest + 16))) {
        if (fd >= 0) close(fd);
        ufree((int)code);
        return loader_nomem(path, rest);
    }
    if (!mod_in32(fd, vn, hlen + codelen * 4, buf, rest, hdr)) { ufree((int)code); free(buf); return mod_unread(fd, vn, path); }
    if (fd >= 0) close(fd);
    total = rest;
    p = buf;
    m->dtmpl = mod_sect4(&p, &rest, datalen, 1);                     // 'D'
    m->patches = m->dtmpl ? mod_sect4(&p, &rest, patchlen, 12) : 0;  // 'P'
    m->cons = (int *)(m->patches ? mod_sect4(&p, &rest, conslen, 4) : 0);   // 'c'
    m->des = (int *)(m->cons ? mod_sect4(&p, &rest, deslen, 4) : 0);        // 'd'
    lw = 4;
    m->syms = m->des ? mod_sect4(&p, &rest, 0, 1) : 0;                       // 'S'
    if (!m->syms || symlen < 0 || !mod_symsok(m->syms, rest, symlen)) return mod_bad(path, "its sections are not all there", (int *)code, 0, buf);
    m->nsym = symlen;
    m->codelen = codelen;
    m->memsz = memsz;
    mod_symwalk(m);                // m->pic, its index, its needed libraries
    // -fpic, its code is every space's: at the same address in each (mmu.c)
    if (m->pic && !(code = (char *)umalloc_tozone((int)code, codelen * 4 + 4))) { free(buf); return loader_nomem(path, codelen * 4); }
    if (!(data = (char *)umalloc(memsz + 8))) { ufree((int)code); free(buf); return loader_nomem(path, memsz); }
    memset(data, 0, memsz + 8);
    memcpy(data, m->dtmpl, datalen);
    // the patches, in 4-byte words: a code word (its index) or a data word
    // (its byte offset) given a code address (a word index's) or a data one;
    // a symbol's are link_modules' (C4), checked for place here. Under -fpic
    // a code word into the data holds the offset (__c4_dbase is the base)
    ubase = L((int)code);
    dbase = L((int)data);
    k = 0;
    while (k < patchlen) {
        w = m->patches + 12 * k;
        t = rd4(w); at = rd4(w + 4); v = rd4(w + 8);
        if (at < 0 || at > (t < 0 - 2 ? memsz + 8 - 4 : codelen - 1)) return mod_bad(path, "a patch outside its code and data", (int *)code, data, buf);
        if (t >= 0) { ++k; continue; }
        if (t == 0 - 1) wr4(code + 4 * at, ubase + 4 * v);
        else if (t == 0 - 2) wr4(code + 4 * at, (m->pic ? 0 : dbase) + v);
        else if (t == 0 - 3) wr4(data + at, ubase + 4 * v);
        else if (t == 0 - 4) wr4(data + at, dbase + v);
        else if (t == 0 - 5) { ++k; continue; }     // a library's symbol in data: link_dsyms'
        else return mod_bad(path, "a patch of no kind there is", (int *)code, data, buf);
        ++k;
    }
    m->w32 = 1;
    m->buf = buf;
    m->buflen = total;
    m->code = (int *)code;
    m->data = data;
    m->entry = entry;
    m->codelen = codelen;
    m->datalen = datalen;
    m->memsz = memsz;
    m->npatch = patchlen;
    m->ncons = conslen;
    m->ndes = deslen;
    return 1;
}

// Read and relocate one image. Returns 1 and fills M; its buf stays
// allocated until the caller has linked it.
// a program asked for by its name on the boot drive (c4ix-sh.c4r,
// c4sc.c4r: what init, the desktop's terminal and cc name) where / is a
// disk (init --root): /bin/sh, /bin/c4sc into OUT. 1 if PATH is such a name
static int loader_alias(char *path, char *out) {
    int n, k, s;
    n = 0;
    while (path[n]) { if (path[n] == '/') return 0; ++n; }
    if (n < 5 || n > 60 || path[n - 4] != '.' || path[n - 3] != 'c' || path[n - 2] != '4' || path[n - 1] != 'r') return 0;
    s = 0;
    if (n > 9 && path[0] == 'c' && path[1] == '4' && path[2] == 'i' && path[3] == 'x' && path[4] == '-') s = 5;
    memcpy(out, "/bin/", 5);
    k = 5;
    while (s < n - 4) { out[k] = path[s]; ++k; ++s; }
    out[k] = 0;
    return 1;
}

static int mod_read(char *path, struct c4r_mod *m) {
    char *buf, *p, *data;
    char hdr[80];
    char alias[72];
    int *code;
    int fd, n, total, hlen, rest;
    int entry, codelen, datalen, patchlen, symlen, conslen, deslen, memsz;
    int rb[16];               // the relocation pass's block (reloc_run)
    struct vnode *vn;
    int isprog, werr;

    memset((char *)m, 0, sizeof(struct c4r_mod));
    buf = 0;
    fd = -1;
    isprog = loader_xmain;
    loader_xmain = 0;
    // A RAM file by this path wins over the host. The comment below once
    // said the two could not name the same file, but a host is free to
    // answer a path it does not have -- c4bb's disk tries the bare file
    // name when the full path misses -- so "/tmp/hello.c4r", compiled a
    // moment ago, ran the disk's own hello.c4r instead.
    vn = vfs_lookup(path);
    werr = vfs_walkerr();
    if (vn && vn->type != VN_RAMFILE) vn = 0;
    // / on a disk: the boot drive's name for a program is /bin's
    if (!vn && vfs_rootdev >= 0 && loader_alias(path, alias)) {
        vn = vfs_lookup(alias);
        if (vn && vn->type != VN_RAMFILE) vn = 0;
    }
    // The program itself (not a library): the task may run it, an x bit
    // for it (U2: vfs_may; root, any x bit, or a C4R program), and a
    // directory on the way it could not search is EACCES too, not a host
    // file's name. Its mode, owner and group for setuid (task_execids): a
    // disk mounted nosuid's have no setuid or setgid; a host's are none.
    if (isprog) {
        loader_xmode = 0 - 1; loader_xuid = 0; loader_xgid = 0;
        if ((!vn && werr == 13) || (vn && !vfs_may(vn, ACC_X))) { loader_err = SPAWN_ACCES; return 0; }
        if (vn) {
            // (no mode of its own: no setuid, and its bytes left unread)
            loader_xmode = !vn->mode ? 0 : vn->e2 && vfs_nosuid(vn->e2) ? vn_perm(vn) & 1023 : vn_perm(vn);
            loader_xuid = vn->uid;
            loader_xgid = vn->gid;
        }
        // a disk's program kept in RAM while there is room: its next exec
        // reads no disk (vfs.c, vfs_keep_big)
        if (vn) { sched_lock(); vfs_keep_big(vn, 33554432); sched_unlock(); }
    }
    if (!vn && (fd = open(path, 0)) >= 0) {
        // The host says nothing of a file's size, so it is read twice:
        // a chunk at a time to count it, then into allocations just that
        // size. A cached -fpic library keeps its file for as long as the
        // machine runs, as the template of every task's copy of its
        // data, and the 4 MB buffer each load used to keep was a third of
        // the heap. Reading into 4 MB and copying out was no better: the
        // copy, made while the 4 MB was held, landed past it, and a full
        // build left a heap of 4 MB holes too cut up to load the next
        // program into, until b4ke's allocations failed.
        if (!(buf = (char *)malloc(65536))) { close(fd); return loader_nomem(path, 65536); }
        total = 0;
        // never far past the limit: a host file of any size can be named
        while (total <= C4R_BUF_MAX && (n = read(fd, buf, 65536)) > 0) total = total + n;
        close(fd);
        free(buf);
        buf = 0;
        if (total > C4R_BUF_MAX) {
            kprintf("c4ix: loader: %s is over the %d-byte limit\n", path, C4R_BUF_MAX);
            return 0;
        }
        if (total <= 0) return 0;
        if ((fd = open(path, 0)) < 0) return 0;
    } else {
        if (!vn) {
            // Silent: callers try several candidate names (the shell
            // resolves "wc" against three), so a miss is routine and
            // the caller is the one that knows when to complain.
            loader_err = SPAWN_NOENT;
            return 0;
        }
        // The RAM filesystem -- and this is not a convenience. A program the machine produced
        // ITSELF cannot be on the host: the C4 VM has no write syscall,
        // so nothing running under it can put a file there. What a
        // compiler running as a task CAN do is write to standard output
        // and let the shell redirect that into a RAM file, so
        // `c4th.c4r ... > /tmp/prog.c4r` and then `/tmp/prog.c4r` is
        // the whole compile-and-run loop, and this is what joins the
        // two halves. Without it the kernel can only ever run programs
        // that were built somewhere else.
        // A file still on the host is read from there, where the host
        // reads spans: a program run is not kept as well.
        total = vn->size;
        if (total > C4R_BUF_MAX) {
            kprintf("c4ix: loader: %s is %d bytes, over the %d limit\n",
                    path, total, C4R_BUF_MAX);
            return 0;
        }
    }

    // The header, then the code, each read straight to where it goes:
    // only what follows the code -- the data as the file has it, the
    // patches, the lists and the symbols -- passes through a kernel
    // buffer. The whole file used to, and the code was copied out of it,
    // so c4sc's load held its 2 MB file and then its 1.3 MB of code, each
    // in one piece of the heap, and a 32 MB b4ke -B -j 3 ran out of
    // memory one run in three (docs/c4ix-design.md).
    hlen = 13 + 8 * sizeof(int);   // signature, version, wordbits, padding; 7 lengths; 'C'
    if (total < hlen) {
        if (fd >= 0) close(fd);
        if (!loader_quiet) kprintf("c4ix: loader: %s is not a .c4r\n", path);
        return 0;
    }
    if (!mod_in(fd, vn, 0, hdr, hlen)) return mod_unread(fd, vn, path);
    p = hdr;
    if (!(p[0] == 'C' && p[1] == '4' && p[2] == 'R')) {
        if (fd >= 0) close(fd);
        if (!loader_quiet) kprintf("c4ix: loader: bad signature in %s\n", path);
        return 0;
    }
    // a 32-bit program, where the 64-bit kernel can run one (plan-compat32)
    if (sizeof(int) == 8 && p[4] == 32 && mmu_compat && (isprog || lw == 4)) return mod_read32(fd, vn, path, m, total, hdr);
    // ... whose libraries are 32-bit too
    if (sizeof(int) == 8 && lw == 4 && p[4] != 32) {
        if (fd >= 0) close(fd);
        kprintf("c4ix: loader: %s is a %d-bit library, and the program is 32-bit\n", path, p[4]);
        return 0;
    }
    // an LP64 program (c4lc -mlp64, version 4; plan-lp64 L3) is for 64-bit
    // C4IX: its libraries are /lib/lp64's, and load_libraries holds each to
    // the program's model
    if (p[3] == 4 && sizeof(int) == 4) {
        if (fd >= 0) close(fd);
        kprintf("c4ix: loader: %s is an LP64 program (c4lc -mlp64), which needs 64-bit C4IX\n", path);
        return 0;
    }
    if (p[4] / 8 != sizeof(int)) {
        if (fd >= 0) close(fd);
        kprintf("c4ix: loader: %d-bit image, host is %d-bit\n", p[4], sizeof(int) * 8);
        return 0;
    }
    m->lp64 = p[3] == 4;
    // padding word (byte 5) = data MEMSZ in v3 (total in-memory size,
    // excess over datalen is zero-filled BSS); v2 has none.
    memsz = (p[3] >= 3) ? loader_word(p + 5) : 0;
    p = p + 13;   // signature, version, wordbits, padding

    entry    = loader_word(p); p = p + sizeof(int);
    codelen  = loader_word(p); p = p + sizeof(int);
    datalen  = loader_word(p); p = p + sizeof(int);
    patchlen = loader_word(p); p = p + sizeof(int);
    symlen   = loader_word(p); p = p + sizeof(int);
    conslen  = loader_word(p); p = p + sizeof(int);
    deslen   = loader_word(p); p = p + sizeof(int);
    if (memsz >= 0 && memsz < datalen) memsz = datalen;
    // what follows the code: at least the 'D' marker and the data
    rest = -1;
    if (codelen >= 0 && codelen <= (total - hlen) / sizeof(int)) rest = total - hlen - codelen * sizeof(int);
    if (rest < sizeof(int) || datalen < 0 || datalen > rest - sizeof(int) || memsz < 0 || memsz > loader_memmax) {
        if (fd >= 0) close(fd);
        kprintf("c4ix: loader: %s is cut short\n", path);
        return 0;
    }

    // code: read into an exact-size allocation
    // umalloc: a user task's (mmu.c), when it is one
    if (!(code = (int *)umalloc(codelen * sizeof(int) + sizeof(int)))) {
        if (fd >= 0) close(fd);
        return loader_nomem(path, codelen * sizeof(int));
    }
    if (!mod_in(fd, vn, hlen, (char *)code, codelen * sizeof(int))) {
        ufree((int)code);
        return mod_unread(fd, vn, path);
    }
    // the rest, into a buffer of its size
    if (!(buf = vfs_malloc(rest + 16))) {
        if (fd >= 0) close(fd);
        ufree((int)code);
        return loader_nomem(path, rest);
    }
    if (!mod_in(fd, vn, hlen + codelen * sizeof(int), buf, rest)) {
        ufree((int)code);
        free(buf);
        return mod_unread(fd, vn, path);
    }
    if (fd >= 0) close(fd);
    total = rest;
    p = buf;

    // where each section is, and that it is
    m->dtmpl = mod_sect(&p, &rest, datalen, 1);          // 'D'
    m->patches = m->dtmpl ? mod_sect(&p, &rest, patchlen, 3 * sizeof(int)) : 0;        // 'P'
    m->cons = (int *)(m->patches ? mod_sect(&p, &rest, conslen, sizeof(int)) : 0);     // 'c'
    m->des = (int *)(m->cons ? mod_sect(&p, &rest, deslen, sizeof(int)) : 0);          // 'd'
    m->syms = m->des ? mod_sect(&p, &rest, 0, 1) : 0;    // 'S'
    if (!m->syms || symlen < 0 || !mod_symsok(m->syms, rest, symlen)) return mod_bad(path, "its sections are not all there", code, 0, buf);

    // data: allocate the full in-memory size (memsz), zero-padded by
    // malloc+memset so the BSS tail [datalen, memsz) is ready; only
    // datalen bytes are copied from the image.
    if (!(data = (char *)umalloc(memsz + 8))) { ufree((int)code); free(buf); return loader_nomem(path, memsz); }
    memset(data, 0, memsz + 8);
    memcpy(data, m->dtmpl, datalen);

    // patches: byte-offset address rewrites into the fresh segments;
    // the symbol references among them wait for link_modules. The
    // constructor and destructor lists and the symbols point INTO buf.
    m->npatch = patchlen;
    m->ncons = conslen;
    m->ndes = deslen;
    m->nsym = symlen;

    m->buf = buf;
    m->buflen = total;
    m->code = code;
    m->data = data;
    m->entry = entry;
    m->codelen = codelen;
    m->datalen = datalen;
    m->memsz = memsz;
    mod_symwalk(m);                // m->pic, its index, its needed libraries
    // -fpic, its code is every space's: at the same address in each (mmu.c)
    if (m->pic && !(code = (int *)umalloc_tozone((int)code, codelen * sizeof(int) + sizeof(int)))) {
        ufree((int)data);
        free(buf);
        m->code = 0; m->data = 0; m->buf = 0;
        return loader_nomem(path, codelen * sizeof(int));
    }
    m->code = code;

    // relocate the code; under -fpic a code word that points into the
    // data holds the OFFSET, since __c4_dbase supplies the base. And the
    // data, in the same pass: a large program has 240,000 of these, and the
    // loader was most of its start, so the host does it where it can
    // (reloc_run, CX_RELOC). Each segment is one block, so its user address
    // is asked for once. A patch's place is a word of the segment it
    // patches, the symbols' (link_modules) looked at here too.
    memset((char *)rb, 0, sizeof(rb));
    rb[RB_CODE] = (int)code;
    rb[RB_CODELEN] = codelen;
    rb[RB_DATA] = (int)data;
    rb[RB_DLAST] = memsz + 8 - sizeof(int);
    rb[RB_PATCHES] = (int)m->patches;
    rb[RB_N] = patchlen;
    rb[RB_UBASE] = L((int)code);
    rb[RB_DBASE] = L((int)data);
    rb[RB_DCODE] = m->pic ? 0 : rb[RB_DBASE];
    // and where its symbol patches are, for link_modules (plan-noreloc R4):
    // room for a quarter of the patches (vim has 3%, ls 21%); with none,
    // or too few, the link looks at every patch
    m->scap = patchlen / 4 + 64;
    m->sidx = (int *)malloc(m->scap * sizeof(int));
    rb[RB_SIDX] = (int)m->sidx;
    rb[RB_SCAP] = m->sidx ? m->scap : 0;
    reloc_run(rb, path);
    m->ns = rb[RB_NS];
    if (rb[RB_BAD] >= 0) { mod_loadfree(m); return mod_bad(path, "a patch outside its code and data", code, data, buf); }
    return 1;
}

// The data-resident patches, applied to a copy D of M's data: a cached
// library keeps them apart (dpatch: libc's 760 of its 14,023), else all of
// them are looked at for them
static void mod_data_relocate(struct c4r_mod *m, char *d) {
    int rb[16];
    int k, n, t, at, v, ub, db;
    // a 32-bit library's: its data words 4 bytes, its code's word index x 4
    if (m->w32) {
        ub = L((int)m->code); db = L((int)d);
        n = m->dpatch ? m->ndpatch : m->npatch;
        k = 0;
        while (k < n) {
            if (m->dpatch) { t = m->dpatch[3 * k]; at = m->dpatch[3 * k + 1]; v = m->dpatch[3 * k + 2]; }
            else { t = mpat(m, k, 0); at = mpat(m, k, 1); v = mpat(m, k, 2); }
            if (at >= 0 && at <= m->memsz + 8 - 4) {
                if (t == 0 - 3) wr4(d + at, ub + 4 * v);
                else if (t == 0 - 4) wr4(d + at, db + v);
            }
            ++k;
        }
        return;
    }
    memset((char *)rb, 0, sizeof(rb));
    rb[RB_DATA] = (int)d;
    rb[RB_DLAST] = m->memsz + 8 - sizeof(int);
    rb[RB_PATCHES] = m->dpatch ? (int)m->dpatch : (int)m->patches;
    rb[RB_N] = m->dpatch ? m->ndpatch : m->npatch;
    rb[RB_UBASE] = L((int)m->code);
    rb[RB_DBASE] = L((int)d);
    rb[RB_DONLY] = 1;
    reloc_run(rb, "a cached library's data");
}

// A library going into the cache keeps what every later load of it wants:
// its exports' hash (link_modules' exps) and its data's patches apart
// (mod_data_relocate). Made after mod_trim, which moves the symbols the hash
// points at. Without the memory for either, that one is made per load, as
// before (plan-noreloc R2, R3).
static void mod_keep(struct c4r_mod *m) {
    int *d;
    int n, k;
    m->xt = mod_exports(m);
    n = 0;
    k = 0;
    while (k < m->npatch) { if (mpat(m, k, 0) == -3 || mpat(m, k, 0) == -4) ++n; ++k; }
    m->dpatch = 0;
    m->ndpatch = 0;
    if (!n || !(d = (int *)malloc(n * 3 * sizeof(int)))) return;
    m->dpatch = d;
    m->ndpatch = n;
    // (the kernel's words, whatever the module's)
    k = 0;
    while (k < m->npatch) {
        if (mpat(m, k, 0) == -3 || mpat(m, k, 0) == -4) { d[0] = mpat(m, k, 0); d[1] = mpat(m, k, 1); d[2] = mpat(m, k, 2); d = d + 3; }
        ++k;
    }
}
// ... and gives them back when it leaves it for good (shlib_find's stale)
static void mod_unkeep(struct c4r_mod *m) {
    if (m->xt) free((char *)m->xt);
    if (m->dpatch) free((char *)m->dpatch);
    m->xt = 0;
    m->dpatch = 0;
    m->ndpatch = 0;
}

// A fresh copy of a cached library's data, for one more task.
static char *mod_data_copy(struct c4r_mod *m) {
    char *d;
    if (!(d = (char *)umalloc(m->memsz + 8))) return 0;
    memset(d, 0, m->memsz + 8);
    memcpy(d, m->dtmpl, m->datalen);
    mod_data_relocate(m, d);
    return d;
}

// The symbol with id ID in M (the linker writes ids in order, so it is
// usually the ID'th), or 0.
static char *mod_symbol(struct c4r_mod *m, int id) {
    char *p;
    int i;
    p = m->syms;
    i = 0;
    while (i < m->nsym) {
        if (lword(p) == id) return p;
        p = sym_next(p);
        ++i;
    }
    return 0;
}

// What M exports, its non-static functions and globals, by name: EXP_HEADS
// list heads by exp_hash, then each export's symbol and the next one's number
// in its list, from 1 (0: none after it). malloc'd; 0 without the memory.
enum { EXP_HEADS = 1024 };
static int exp_hash(char *s, int len) {
    return len ? (len * 64 + s[0] * 7 + s[len / 2] * 31 + s[len - 1]) & (EXP_HEADS - 1) : 0;
}
static int *mod_exports(struct c4r_mod *m) {
    char *p;
    int *t, *e;
    int i, n, c, h;
    if (!(t = (int *)malloc((EXP_HEADS + m->nsym * 2) * sizeof(int)))) return 0;
    memset((char *)t, 0, EXP_HEADS * sizeof(int));
    e = t + EXP_HEADS;
    n = 0;
    p = m->syms;
    i = 0;
    while (i < m->nsym) {
        c = sym_class(p);
        if ((c == SCLASS_FUN || c == SCLASS_GLO) && !(sym_attrs(p) & (SATTR_STATIC | SATTR_EXTERN))) {
            h = exp_hash(sym_name(p), sym_namelen(p));
            e[n * 2] = (int)p;
            e[n * 2 + 1] = t[h];
            t[h] = ++n;
        }
        p = sym_next(p);
        ++i;
    }
    return t;
}

// The address M exports NAME at (T: mod_exports(M)), or 0.
static int mod_export(struct c4r_mod *m, int *t, char *name, int len) {
    char *p;
    int k;
    k = t[exp_hash(name, len)];
    while (k) {
        p = (char *)t[EXP_HEADS + (k - 1) * 2];
        if (sym_namelen(p) == len && !memcmp(sym_name(p), name, len))
            return L(sym_class(p) == SCLASS_FUN ? mcode_at(m, sym_value(p)) : (int)(m->data + sym_value(p)));
        k = t[EXP_HEADS + (k - 1) * 2 + 1];
    }
    return 0;
}

static int str_eq(char *a, char *b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

// The file PATH names now, as a cached library is known by, into ID: its
// vnode's number (one per file, never reused), its place in the order of
// changes (vfs_touch) and its size. A path no RAM file answers -- a
// host's file -- is -1: taken as it is, as before.
static void mod_fileid(char *path, int *id) {
    struct vnode *vn;
    vn = vfs_lookup(path);
    if (vn && vn->type == VN_RAMFILE) { id[0] = vn->ino; id[1] = vn->mtime; id[2] = vn->size; }
    else { id[0] = -1; id[1] = 0; id[2] = 0; }
}

// The cached -fpic library with this run-time path and file ID, or 0.
// One whose file has changed since it was read (a new libc4ix copied
// over /lib's, by scp or cp) is taken out of the cache and handed back
// in STALE: the next task reads the file again, and the tasks already
// running it run on in its code, which stays where it is -- nothing
// counts them, so it is never freed. Before, a new library took a
// reboot: the old code went on being given to every program, and a new
// /bin/sh that needs a function only the new library has did not load
// ("needs 'uptyattr', which none of its libraries has").
// A library taken out of the cache stays on shold, until a file loads
// by its path again and takes its slot (below): a slot is a word of the
// CPU-local window under SMP, 40 in all, and junk copied over a library
// and then the library put back would otherwise cost one each time.
static struct shlib *shold;

static struct shlib *shlib_take(struct shlib **list, char *path) {
    struct shlib *s, *prev;
    prev = 0;
    s = *list;
    while (s) {
        if (str_eq(s->path, path)) {
            if (prev) prev->next = s->next;
            else *list = s->next;
            s->next = 0;
            return s;
        }
        prev = s;
        s = s->next;
    }
    return 0;
}

static struct shlib *shlib_find(char *path, int *id, struct shlib **stale) {
    struct shlib *s;
    s = shlibs;
    while (s && !str_eq(s->path, path)) s = s->next;
    if (s && s->mod->fino == id[0] && s->mod->fmtime == id[1] && s->mod->fsize == id[2]) return s;
    if (s) {
        s = shlib_take(&shlibs, path);
        mod_unkeep(s->mod);       // nothing links against it again, nor copies its data
        s->next = shold;
        shold = s;
    }
    // the newest one taken out by this path, for its slot
    *stale = shlib_take(&shold, path);
    return 0;
}

// Load every library the modules need, breadth first, each once.
// Returns the module count, or 0 having said why.
// "/lib/X" as "/lib32/X", for library N of a 32-bit program's load
static char loader_l32[10][104];
static char *loader_lib32(char *lib, int n) {
    char *d;
    int i;
    d = loader_l32[n < 10 ? n : 9];
    memcpy(d, "/lib32/", 7);
    i = 0;
    while (lib[5 + i] && i < 95) { d[7 + i] = lib[5 + i]; ++i; }
    d[7 + i] = 0;
    return d;
}
static int load_libraries(char *path, struct c4r_mod *mods) {
    int n, k, i, j, have, nn;
    int id[3];
    char *p, *lib;
    struct shlib *sh, *stale;
    n = 1;
    k = 0;
    while (k < n) {
        // the __c4_needed symbols mod_read noted (mod_symwalk), or every symbol
        nn = (mods + k)->nneed >= 0 ? (mods + k)->nneed : (mods + k)->nsym;
        p = (mods + k)->syms;
        i = 0;
        while (i < nn) {
            if ((mods + k)->nneed >= 0) p = (mods + k)->syms + (mods + k)->need[i];
            if (loader_nameis(sym_name(p), sym_namelen(p), "__c4_needed") && sym_class(p) == SCLASS_GLO) {
                // (its data ends in 8 zero bytes: a name there ends)
                if (sym_value(p) < 0 || sym_value(p) >= (mods + k)->memsz) {
                    kprintf("c4ix: loader: %s is damaged: a library's name outside its data\n", path);
                    return 0;
                }
                lib = (mods + k)->data + sym_value(p);
                // a 32-bit program's libraries are /lib32's (plan-compat32 Q4)
                if (sizeof(int) == 8 && lw == 4 && lib[0] == '/' && lib[1] == 'l' && lib[2] == 'i' && lib[3] == 'b' && lib[4] == '/') lib = loader_lib32(lib, n);
                have = 0;
                j = 1;
                while (j < n) { if (str_eq((mods + j)->path, lib)) have = 1; ++j; }
                if (!have) {
                    if (n > LIB_MAX) {
                        kprintf("c4ix: loader: %s needs more than %d libraries\n", path, LIB_MAX);
                        return 0;
                    }
                    // /lib/NAME in the VFS, or else NAME on the host: a
                    // native host's own /lib is not C4IX's, and the
                    // build leaves its libraries beside its programs
                    j = 0;
                    while (lib[j]) ++j;
                    while (j > 0 && lib[j - 1] != '/') --j;
                    mod_fileid(lib, id);
                    stale = 0;
                    if ((sh = shlib_find(lib, id, &stale))) {
                        // shared code already loaded: only the data is new
                        memcpy((char *)(mods + n), (char *)sh->mod, sizeof(struct c4r_mod));
                        (mods + n)->shared = 1;
                        if (!((mods + n)->data = mod_data_copy(sh->mod))) return loader_nomem(lib, sh->mod->memsz);
                        have = 1;
                    } else {
                        loader_quiet = loader_quiet + 1;
                        have = mod_read(lib, mods + n);
                        if (have) { (mods + n)->fino = id[0]; (mods + n)->fmtime = id[1]; (mods + n)->fsize = id[2]; }
                        else if (loader_err != SPAWN_NOMEM && mod_read(lib + j, mods + n)) {
                            (mods + n)->fino = -1;        // the host's, by its bare name
                            have = 1;
                        }
                        loader_quiet = loader_quiet - 1;
                        // a new file where a cached one was: its slot -- the
                        // word the scheduler points at each task's copy of the
                        // data -- is the old one's, which the tasks still
                        // running the old code have set as theirs at every
                        // switch too, as tasks sharing one library do. Not
                        // loaded, or not -fpic: the old one waits on for the next
                        if (have && stale && (mods + n)->pic) (mods + n)->slot = stale->mod->slot;
                        else if (stale) { stale->next = shold; shold = stale; }
                    }
                    if (!have) {
                        // (out of memory for it: said already)
                        if (loader_err == SPAWN_NOMEM) return 0;
                        kprintf("c4ix: loader: %s needs %s, which is not there\n", path, lib);
                        loader_err = SPAWN_BAD;   // the program is there
                        return 0;
                    }
                    (mods + n)->path = lib;
                    // one model to a program (plan-lp64 L3): an LP64 one's
                    // libraries are LP64 (c4rlink names /lib/lp64's), an
                    // ILP64 one's are not. (c4r_load frees what is loaded)
                    if ((mods + n)->lp64 != mods->lp64) {
                        kprintf("c4ix: loader: %s needs %s, which is %s, and the program is %s\n", path, lib,
                                (mods + n)->lp64 ? "LP64" : "ILP64", mods->lp64 ? "LP64 (c4lc -mlp64)" : "ILP64");
                        loader_err = SPAWN_BAD;
                        return 0;
                    }
                    ++n;
                }
            }
            if ((mods + k)->nneed < 0) p = sym_next(p);
            ++i;
        }
        ++k;
    }
    return n;
}

static int mod_is_data(struct c4r_mod *m, int addr);
static int link_dsyms(char *path, struct c4r_mod *mods, int n, int k, int *idx, int *exps, int *own);

// the id of the symbol named NAME in M, or -1
static int mod_symid(struct c4r_mod *m, char *name) {
    char *p;
    int i;
    p = m->syms;
    i = 0;
    while (i < m->nsym) {
        if (loader_nameis(sym_name(p), sym_namelen(p), name)) return lword(p);
        p = sym_next(p);
        ++i;
    }
    return -1;
}

// M's symbols by their ids, and beside each the address it was resolved to,
// 0 until then: 2 * nsym words, the caller's to free; 0 without the memory for
// it. A program names a library's function once for each call, and looking for
// the symbol and then the export at every one was most of a large program's
// start (vim: 12,600 symbols, 2,500 M instructions).
static int *mod_index(struct c4r_mod *m) {
    char *p;
    int *t;
    int i, id;
    i = m->nsym * 2 * sizeof(int);
    if (!m->nsym || !(t = (int *)malloc(i))) return 0;
    memset((char *)t, 0, i);
    p = m->syms;
    i = 0;
    while (i < m->nsym) {
        id = lword(p);
        if (id >= 0 && id < m->nsym && !t[id]) t[id] = (int)p;
        p = sym_next(p);
        ++i;
    }
    return t;
}

// Resolve every module's symbol patches against what the libraries
// export. Returns 1, or 0 having named what was missing.
static int link_modules(char *path, struct c4r_mod *mods, int n) {
    struct c4r_mod *m;
    int *idx, *w, *end, *p3;
    int exps[10];                        // LIB_MAX + 1, and one: mod_exports' of each
    int own[10];                         // ... made here, for this load (a cached library keeps its own: xt)
    int i, useidx;
    char *s;
    char name[128];
    int k, j, ptype, paddr, pvalu, addr, bad, len, dbid, pk;
    bad = 0;
    j = 0;
    while (j < 10) { exps[j] = 0; own[j] = 0; ++j; }
    k = 0;
    while (k < n) {
        m = mods + k;
        ++k;
        if (m->shared) continue;            // linked once, when it was first loaded
        if (m->pic && !m->slot) {
            if (k == 1) { kprintf("c4ix: loader: %s: a program cannot be -fpic\n", path); bad = 1; break; }
            // Under SMP the slot is a word of the CPU-local window: two
            // CPUs run two tasks' copies of the library's data at once
            if (smp_ncpu > 1) {
                if (!(m->slot = (int *)smp_slot_alloc())) {
                    kprintf("c4ix: loader: %s: no slot left for another shared library\n", m->path);
                    bad = 1;
                    break;
                }
            } else m->slot = mmu_on ? (int *)mmu_slot() : (int *)kmem_alloc(sizeof(int));
            *m->slot = L((int)m->data);
        }
        // __c4_dbase is most of a -fpic library's symbol references (one
        // per function that touches data): find its id once, not per patch
        dbid = m->pic ? mod_symid(m, "__c4_dbase") : -1;
        // its symbols by id: mod_read's walk made the table (mod_symwalk), or here
        idx = m->idx ? m->idx : mod_index(m);
        // its symbol patches: where the relocation pass noted them, or every
        // patch looked at for them, as before (no room was had for the note)
        useidx = m->sidx && m->ns <= m->scap;
        i = 0;
        pk = 0;
        while (1) {
            if (useidx) {
                if (i >= m->ns) break;
                pk = m->sidx[i];
                ++i;
            } else {
                while (pk < m->npatch && mpat(m, pk, 0) < 0) ++pk;   // mod_read's
                if (pk >= m->npatch) break;
            }
            ptype = mpat(m, pk, 0); paddr = mpat(m, pk, 1); pvalu = mpat(m, pk, 2);
            if (!useidx) ++pk;
            if (idx && ptype < m->nsym && idx[m->nsym + ptype]) { mcode_set(m, paddr, idx[m->nsym + ptype] + pvalu); continue; }
            if (ptype == dbid) { mcode_set(m, paddr, L((int)m->slot + pvalu)); continue; }
            s = idx && ptype < m->nsym ? (char *)idx[ptype] : 0;
            if (!s && !(s = mod_symbol(m, ptype))) {
                kprintf("c4ix: loader: %s: a patch names symbol %d, which is not in its table\n", k > 1 ? m->path : path, ptype);
                bad = 1;
                continue;
            }
            if (m->pic && loader_nameis(sym_name(s), sym_namelen(s), "__c4_dbase")) {
                mcode_set(m, paddr, L((int)m->slot + pvalu));
                continue;
            }
            addr = 0;
            j = 1;
            while (j < n && !addr) {
                if (j != k - 1) {
                    // a cached library's hash is its own (xt); another's is made once a load
                    if (!exps[j]) {
                        if ((mods + j)->xt) exps[j] = (int)(mods + j)->xt;
                        else if ((exps[j] = (int)mod_exports(mods + j))) own[j] = 1;
                        else { bad = loader_nomem(path, (mods + j)->nsym * 8) + 2; break; }
                    }
                    addr = mod_export(mods + j, (int *)exps[j], sym_name(s), sym_namelen(s));
                    // shared code may only point at what every task shares
                    if (addr && m->pic && (!(mods + j)->pic || mod_is_data(mods + j, addr))) {
                        kprintf("c4ix: loader: %s is -fpic, but uses '%s' from %s, which is not shared code\n",
                                m->path, "a global", (mods + j)->path);
                        bad = 1;
                    }
                }
                ++j;
            }
            if (bad == 2) break;                    // no memory for the list of exports
            if (!addr) {
                // the name is not NUL-terminated in the file
                len = sym_namelen(s) < 127 ? sym_namelen(s) : 127;
                memcpy(name, sym_name(s), len);
                name[len] = 0;
                kprintf("c4ix: loader: %s needs '%s', which none of its libraries has\n",
                        k > 1 ? m->path : path, name);
                bad = 1;
                continue;
            }
            // &g + k, folded by c4opt: the patch's value is the k
            mcode_set(m, paddr, addr + pvalu);
            if (idx && ptype < m->nsym) idx[m->nsym + ptype] = addr;
        }
        // its data words that name a library's symbol (c4rlink keeps them
        // for a program, and says so with __c4_dsym)
        if (bad != 2 && m->dsym) {
            i = link_dsyms(k > 1 ? m->path : path, mods, n, k, idx, exps, own);
            if (i) bad = i;
        }
        if (idx && idx != m->idx) free((char *)idx);
        if (bad == 2) break;
    }
    j = 0;
    while (j < 10) { if (own[j]) free((char *)exps[j]); ++j; }
    return !bad;
}

// The DSYM patches (-5) of module K (from 1): a data word at a byte offset
// that names a symbol, its id in the value, which a library exports -- a
// program's table of libc's functions (SQLite's aSyscall[], study-mariadb.md
// gap K1). The address goes into the word, as a code word's does in
// link_modules, so `p == f` holds for one taken in code. The relocation pass
// (reloc_c, CX_RELOC, mod_read32) leaves them alone. Returns 0, 1 having
// named what was missing, or 2 with no memory for a library's exports.
static int link_dsyms(char *path, struct c4r_mod *mods, int n, int k, int *idx, int *exps, int *own) {
    struct c4r_mod *m;
    char *s;
    char name[128];
    int pk, paddr, pvalu, addr, j, len, bad;
    m = mods + k - 1;
    bad = 0;
    pk = 0;
    while (pk < m->npatch) {
        if (mpat(m, pk, 0) != 0 - 5) { ++pk; continue; }
        paddr = mpat(m, pk, 1); pvalu = mpat(m, pk, 2);
        ++pk;
        if (paddr < 0 || paddr + (m->w32 ? 4 : sizeof(int)) > m->memsz + 8) {
            kprintf("c4ix: loader: %s: a patch outside its data\n", path);
            bad = 1;
            continue;
        }
        if (idx && pvalu >= 0 && pvalu < m->nsym && idx[m->nsym + pvalu]) { mdata_set(m, paddr, idx[m->nsym + pvalu]); continue; }
        s = idx && pvalu >= 0 && pvalu < m->nsym ? (char *)idx[pvalu] : 0;
        if (!s && !(s = mod_symbol(m, pvalu))) {
            kprintf("c4ix: loader: %s: a patch names symbol %d, which is not in its table\n", path, pvalu);
            bad = 1;
            continue;
        }
        addr = 0;
        j = 1;
        while (j < n && !addr) {
            if (j != k - 1) {
                if (!exps[j]) {
                    if ((mods + j)->xt) exps[j] = (int)(mods + j)->xt;
                    else if ((exps[j] = (int)mod_exports(mods + j))) own[j] = 1;
                    else return loader_nomem(path, (mods + j)->nsym * 8) + 2;
                }
                addr = mod_export(mods + j, (int *)exps[j], sym_name(s), sym_namelen(s));
            }
            ++j;
        }
        if (!addr) {
            len = sym_namelen(s) < 127 ? sym_namelen(s) : 127;
            memcpy(name, sym_name(s), len);
            name[len] = 0;
            kprintf("c4ix: loader: %s needs '%s', which none of its libraries has\n", path, name);
            bad = 1;
            continue;
        }
        mdata_set(m, paddr, addr);
        if (idx && pvalu >= 0 && pvalu < m->nsym) idx[m->nsym + pvalu] = addr;
    }
    return bad;
}

// is ADDR inside M's data? A user address is compared with the user address
// of M's data, from its region's record (mmu_uva), and not looked up in the
// running task's space: that is the spawner's, and M's is the new task's
// (plan-procspace P2, X4)
static int mod_is_data(struct c4r_mod *m, int addr) {
    int d, u;
    d = (int)m->data;
    if (mmu_uoff && addr >= mmu_uoff) {
        if ((u = mmu_uva(d)) != d) d = u;
        else addr = mmu_phys(addr);
    }
    return addr >= d && addr < d + m->memsz + 8;
}

// A cached library keeps its file for as long as the machine runs, and
// reads it only up to the end of S. What can follow is the extension
// trailer (docs/c4-explorer.md 2.1), a source map that no loader reads
// and that can be as large as the rest: the part before it is copied
// out, and the whole file freed.
static void mod_trim(struct c4r_mod *m) {
    char *p, *nb, *ob;
    int i, keep;
    p = m->syms;
    i = 0;
    while (i < m->nsym) { p = sym_next(p); ++i; }
    ob = m->buf;
    keep = p - ob;
    if (keep >= m->buflen || !(nb = mmu_on ? (char *)malloc(keep + 16) : umem_block(keep + 16))) return;
    memcpy(nb, ob, keep);
    m->dtmpl = nb + (m->dtmpl - ob);
    m->patches = nb + (m->patches - ob);
    m->cons = (int *)(nb + ((char *)m->cons - ob));
    m->des = (int *)(nb + ((char *)m->des - ob));
    m->syms = nb + (m->syms - ob);
    m->buf = nb;
    m->buflen = keep;
    free(ob);
}

// ---- #! scripts ----
//
// A file that begins "#!" is a script (docs/c4ix-design.md, exec), as
// Linux's binfmt_script has it: what runs is the interpreter its first
// line names. The line, in the file's first SB_LINE bytes, is "#!",
// maybe blanks, the interpreter's path, and after blanks one argument,
// the rest of the line less the blanks that end it ("-f x" is one
// argument, as Linux gives it). The interpreter runs with
//
//   INTERP [ARG] PATH ARGV[1] ...
//
// PATH as the caller named the script. An interpreter may be a script
// itself, SB_DEPTH scripts in all, then ELOOP: a script that names itself
// is refused, not run for ever.
enum { SB_LINE = 128, SB_DEPTH = 4 };

static int sb_blank(int c) { return c == 32 || c == 9; }

// PATH's first bytes, found as mod_read finds a program, into BUF, N at
// most: how many; -1 if there is no such file, -13 if a directory on the
// way could not be searched. *PVN its vnode, 0 for a host file.
static int sb_peek(char *path, char *buf, int n, struct vnode **pvn) {
    struct vnode *vn;
    char alias[72];
    int fd, werr, got, k;
    *pvn = 0;
    vn = vfs_lookup(path);
    werr = vfs_walkerr();
    if (vn && vn->type != VN_RAMFILE) vn = 0;
    if (!vn && vfs_rootdev >= 0 && loader_alias(path, alias)) {
        vn = vfs_lookup(alias);
        if (vn && vn->type != VN_RAMFILE) vn = 0;
    }
    if (vn) {
        *pvn = vn;
        if (n > vn->size) n = vn->size;
        if (n <= 0) return 0;
        return vfs_pread(vn, buf, 0, n) == n ? n : 0;
    }
    if (werr == 13) return 0 - 13;
    if ((fd = open(path, 0)) < 0) return 0 - 1;
    got = 0;
    while (got < n && (k = read(fd, buf + got, n - got)) > 0) got = got + k;
    close(fd);
    return got;
}

// PATH, to run with *ARGC strings at *ARGV (0 or fewer: none): when it is
// a #! script, *PATH, *ARGC and *ARGV made its interpreter's and the
// arguments that runs with, all in one kernel allocation, *BLK, for the
// caller to free once the program is loaded (*BLK 0: no script, nothing
// changed). 0, or -errno: EACCES (a script the caller may not run),
// ENOENT (its interpreter is not there), ENOEXEC (no interpreter named,
// or one the SB_LINE bytes cut off), ELOOP (scripts more than SB_DEPTH
// deep), ENOMEM. Not a script, or not there: 0, and c4r_load says why.
int loader_shebang(char **path, int *argc, char ***argv, char **blk) {
    char line[SB_LINE + 1];
    struct vnode *vn;
    char *ip, *ap, *p, *nb, *s, *sc;
    char **nv, **ov;
    int n, i, il, al, ie, depth, oc, nc, bytes, k, j;

    *blk = 0;
    sc = *path;
    depth = 0;
    while (1) {
        n = sb_peek(*path, line, SB_LINE, &vn);
        if (n < 2 || line[0] != '#' || line[1] != '!') {
            if (!depth || n >= 0) return 0;
            // the interpreter a script names is not there (or is behind
            // a directory the caller may not search: EACCES)
            if (n != 0 - 13) kprintf("c4ix: loader: %s: its interpreter %s is not there\n", sc, *path);
            free(*blk); *blk = 0;
            return n == 0 - 13 ? 0 - 13 : 0 - 2;
        }
        if (depth == SB_DEPTH) {
            kprintf("c4ix: loader: %s: scripts more than %d deep\n", *path, SB_DEPTH);
            free(*blk); *blk = 0;
            return 0 - 40;
        }
        // the caller's to run: an x bit for it, as a program's (mod_read)
        if (vn && !vfs_may(vn, ACC_X)) { free(*blk); *blk = 0; return 0 - 13; }
        line[n] = 0;
        i = 2;
        while (i < n && sb_blank(line[i])) ++i;
        ip = line + i;
        while (i < n && line[i] && line[i] != 10 && !sb_blank(line[i])) ++i;
        il = line + i - ip;
        ie = i;
        // no interpreter, or one that goes on past the bytes read
        if (!il || (i == n && n == SB_LINE)) {
            kprintf("c4ix: loader: %s: no interpreter on its #! line\n", *path);
            free(*blk); *blk = 0;
            return 0 - 8;
        }
        while (i < n && sb_blank(line[i])) ++i;
        ap = line + i;
        while (i < n && line[i] && line[i] != 10) ++i;
        j = i;
        while (line + j > ap && sb_blank(line[j - 1])) --j;
        al = line + j - ap;
        line[ie] = 0;
        ap[al] = 0;
        // the arguments: INTERP [ARG] PATH, then the caller's but its first
        ov = *argv;
        oc = ov ? *argc : 0;
        if (oc < 0) oc = 0;
        nc = 2 + (al > 0) + (oc > 1 ? oc - 1 : 0);
        bytes = (nc + 1) * sizeof(int) + il + 1 + al + 1;
        k = 0; while ((*path)[k]) ++k;
        bytes = bytes + k + 1;
        i = 1;
        while (i < oc) {
            k = 0;
            if ((s = ov[i])) while (s[k]) ++k;
            bytes = bytes + k + 1;
            ++i;
        }
        if (!(nb = (char *)malloc(bytes))) {
            kprintf("c4ix: loader: out of memory running %s\n", *path);
            free(*blk); *blk = 0;
            return 0 - 12;
        }
        nv = (char **)nb;
        p = nb + (nc + 1) * sizeof(int);
        k = 0;
        nv[k] = p; ++k; memcpy(p, ip, il + 1); p = p + il + 1;
        if (al > 0) { nv[k] = p; ++k; memcpy(p, ap, al + 1); p = p + al + 1; }
        nv[k] = p; ++k;
        sc = p;
        s = *path; while (*s) { *p = *s; ++p; ++s; } *p = 0; ++p;
        i = 1;
        while (i < oc) {
            nv[k] = p; ++k;
            if ((s = ov[i])) while (*s) { *p = *s; ++p; ++s; }
            *p = 0; ++p;
            ++i;
        }
        nv[k] = 0;
        // what came before (a script's script) is copied, and goes
        if (*blk) free(*blk);
        *blk = nb;
        *path = nv[0];
        *argc = nc;
        *argv = nv;
        ++depth;
    }
    return 0;
}

// Load and relocate, with any libraries. Returns 1 and fills img on success.
int c4r_load(char *path, struct c4r_image *img) {
    struct c4r_mod *mods;
    struct shlib *sh;
    int n, k, i, ncons, ndes, total;
    int *cons, *des, *libs;

    memset((char *)img, 0, sizeof(struct c4r_image));
    // until it is known to be another reason, it will not load
    loader_err = SPAWN_BAD;
    if (!(mods = (struct c4r_mod *)malloc((LIB_MAX + 1) * sizeof(struct c4r_mod))))
        return loader_nomem(path, (LIB_MAX + 1) * sizeof(struct c4r_mod));
    memset((char *)mods, 0, (LIB_MAX + 1) * sizeof(struct c4r_mod));
    loader_xmain = 1;
    lw = sizeof(int);
    if (!mod_read(path, mods)) { loader_xmain = 0; free(mods); lw = sizeof(int); return 0; }
    (mods + 0)->path = path;
    n = load_libraries(path, mods);
    if (n == 0 || !link_modules(path, mods, n)) {
        if (n == 0) n = LIB_MAX + 1;
        k = 0;
        while (k < n) { if ((mods + k)->buf) mod_free(mods + k); ++k; }
        free(mods);
        return 0;
    }

    // what the link needed is done with (each mod's index and noted patches)
    k = 0;
    while (k < n) { mod_loadfree(mods + k); ++k; }

    // Constructors and destructors, as absolute addresses for the task
    // to run itself: the deepest library first, the program last. The
    // destructors are run in reverse, so the program's go first.
    ncons = 0; ndes = 0;
    k = 0;
    while (k < n) { ncons = ncons + (mods + k)->ncons; ndes = ndes + (mods + k)->ndes; ++k; }
    cons = 0; des = 0; libs = 0;
    if (ncons) cons = (int *)vfs_malloc(ncons * sizeof(int));
    if (ndes) des = (int *)vfs_malloc(ndes * sizeof(int));
    if (n > 1) libs = (int *)vfs_malloc(3 * (n - 1) * sizeof(int));
    if ((ncons && !cons) || (ndes && !des) || (n > 1 && !libs)) {
        if (cons) free((char *)cons);
        if (des) free((char *)des);
        if (libs) free((char *)libs);
        k = 0;
        while (k < n) { if ((mods + k)->buf) mod_free(mods + k); ++k; }
        free(mods);
        return loader_nomem(path, (ncons + ndes + 3 * n) * sizeof(int));
    }
    total = 0;
    k = n - 1;
    while (k >= 0) {
        i = 0;
        while (i < (mods + k)->ncons) { cons[total++] = L(mcode_at(mods + k, lw == 4 ? rd4((char *)(mods + k)->cons + 4 * i) : (mods + k)->cons[i])); ++i; }
        --k;
    }
    total = 0;
    k = n - 1;
    while (k >= 0) {
        i = 0;
        while (i < (mods + k)->ndes) { des[total++] = L(mcode_at(mods + k, lw == 4 ? rd4((char *)(mods + k)->des + 4 * i) : (mods + k)->des[i])); ++i; }
        --k;
    }

    // a -fpic library loaded for the first time stays, code and file,
    // for the next task that needs it (its books in the kernel arena)
    k = 1;
    while (k < n) {
        // (with no memory for its books, it is this task's alone)
        if ((mods + k)->pic && !(mods + k)->shared && (sh = (struct shlib *)kmem_alloc(sizeof(struct shlib))) &&
            (sh->mod = (struct c4r_mod *)kmem_alloc(sizeof(struct c4r_mod)))) {
            memcpy((char *)sh->mod, (char *)(mods + k), sizeof(struct c4r_mod));
            sh->mod->data = 0;
            mod_trim(sh->mod);
            mod_keep(sh->mod);
            i = 0;
            while ((mods + k)->path[i] && i < 95) { sh->path[i] = (mods + k)->path[i]; ++i; }
            sh->path[i] = 0;
            sh->next = shlibs;
            shlibs = sh;
            (mods + k)->shared = 1;
            umem_share((int)(mods + k)->code);
        }
        ++k;
    }

    // the libraries, for the task: code to free (0 when shared), its own
    // data, and the slot the scheduler points at that data (0 if none)
    if (n > 1) {
        k = 1;
        while (k < n) {
            // under the MMU the shared code too: mmu_adopt maps it, ufree leaves it
            libs[3 * (k - 1)] = (mods + k)->shared && !mmu_on ? 0 : (int)(mods + k)->code;
            libs[3 * (k - 1) + 1] = (int)(mods + k)->data;
            libs[3 * (k - 1) + 2] = (int)(mods + k)->slot;
            ++k;
        }
    }

    img->code = (int)(mods + 0)->code;
    img->data = (int)(mods + 0)->data;
    img->entry = L(mcode_at(mods + 0, (mods + 0)->entry));
    img->w32 = (mods + 0)->w32;        // a 32-bit program's (plan-compat32)
    img->cons = (int)cons;
    img->ncons = ncons;
    img->des = (int)des;
    img->ndes = ndes;
    img->libs = (int)libs;
    img->nlibs = n - 1;
    // What the task holds, as the heap counts it: each segment, the lists
    // and its share of the libraries -- their data; shared code is the
    // cache's, every task's at once
    img->bytes = (ncons + ndes + 3 * (n - 1)) * sizeof(int);
    k = 0;
    while (k < n) {
        if (!(mods + k)->shared) img->bytes = img->bytes + ((mods + k)->codelen + 1) * sizeof(int);
        img->bytes = img->bytes + (mods + k)->memsz + 8;
        ++k;
    }
    k = 0;
    while (k < n) { if (!(mods + k)->shared) free((mods + k)->buf); ++k; }
    free(mods);
    return 1;
}

// The running task changes: point each shared library's __c4_dbase at
// the incoming task's copy of its data. The scheduler calls this at
// every switch; a task that uses no -fpic library costs one test.
// Threads' TLS (docs/c4ix-threads.md): a word each task has (tls, set
// by SYS_THREAD 4), kept where user mode reads it without a syscall --
// a CPU-local window's slot under SMP, as a shared library's __c4_dbase
// is, so that two CPUs running two threads each see their own. Made
// when first asked for (SYS_THREAD 6), and the asker's set then; every
// switch after sets the incoming task's.
static int tls_slot;
int loader_tls_slot() {
    struct task *t;
    if (!tls_slot) {
        if (smp_ncpu > 1) tls_slot = smp_slot_alloc();
        else tls_slot = mmu_on ? mmu_slot() : (int)kmem_alloc(sizeof(int));
    }
    if (tls_slot && (t = sched_current())) *(int *)tls_slot = t->tls;
    // user mode reads a CPU window's slot where it is, a slot page's at its user address
    return smp_ncpu < 2 && mmu_on && tls_slot ? mmu_uva(tls_slot) : tls_slot;
}

void loader_switch(struct task *t) {
    int *l;
    int k;
    mmu_switch(t);                // and its address space (mmu.c)
    if (tls_slot && t) *(int *)tls_slot = t->tls;
    if (!t || !t->img_libs) return;
    l = (int *)t->img_libs;
    k = 0;
    while (k < t->img_nlibs) {
        // (a user task's by its user address, since mmu_adopt)
        if (l[3 * k + 2]) *(int *)l[3 * k + 2] = l[3 * k + 1];
        ++k;
    }
}

// Load an image and run it as a task. argv is passed through to the
// image's main untouched. Spawned programs are userland, and run
// behind the protected-mode boundary.
struct task *task_spawn_priv(char *path, int argc, int argv, int privs) {
    struct c4r_image img;
    struct task *t;
    char *name;
    int i, uva, xm, xu, xg, vs, ol;

    // /proc/self/exe: the spawner's own image (sys_exe)
    if ((name = sys_exe(path))) path = name;
    // a user task's space first: what is made for it -- its image, stack
    // and arguments -- is made there, at addresses of its own (mmu.c)
    vs = mmu_on && privs == PRIV_USER ? mmu_space_new() : 0;
    ol = vs ? mmu_load_into(vs) : 0;
    uva = loader_uva;
    loader_uva = mmu_on && privs == PRIV_USER;
    i = c4r_load(path, &img);
    loader_uva = uva;
    if (!i) {
        if (vs) { mmu_load_into(ol); mmu_space_take(0, vs); }
        return 0;
    }
    xm = loader_xmode; xu = loader_xuid; xg = loader_xgid;
    // The task is named for the program, not the path it was found by:
    // ps says "spin" whether the shell ran /bin/spin or a host image.
    name = path;
    i = 0;
    while (path[i]) { if (path[i] == '/') name = path + i + 1; ++i; }
    // task_create puts the task on the run list, so until it has its
    // image and its privilege nothing may run: a kernel caller (init) can
    // be preempted here, and the child then ran unprotected, every printf
    // the host's own instead of a syscall
    sched_lock();
    if (!(t = task_create(name, img.entry, argc, argv))) {
        sched_unlock();
        c4r_unload(&img);
        if (vs) { mmu_load_into(ol); mmu_space_take(0, vs); }
        // no memory for its task or its stack
        kprintf("c4ix: out of memory starting %s\n", path);
        loader_err = SPAWN_NOMEM;
        return 0;
    }
    t->img_code = img.code;
    t->img_data = img.data;
    t->img_cons = img.cons;
    t->img_ncons = img.ncons;
    t->img_des = img.des;
    t->img_ndes = img.ndes;
    t->img_libs = img.libs;
    t->img_nlibs = img.nlibs;
    t->img_bytes = img.bytes;
    t->w32 = img.w32;
    t->exe = (int)sys_abspath(path);   // for /proc/self/exe (sys_exe)
    t->privs = privs;
    task_execids(t, xm, xu, xg);       // a setuid program's owner (U2)
    TF_PUT(t, TF_USER, privs == PRIV_USER);
    // Under the MMU: argv in its own memory (init's is the kernel's), what
    // was loaded for it mapped for it, and a page to start in
    if (mmu_on && privs == PRIV_USER) {
        // (its space its own first: argv is made there, and adopted)
        mmu_space_take(t, vs);
        if (ck_argv_copy(t, argc, (char **)argv) && t->argv_vec) sched_forge_argv(t, t->argv_vec);
        mmu_load_into(ol);
        mmu_adopt(t);
        // with no memory for the page it starts in, it would start at its
        // image's kernel address: it goes at once, saying why
        if (!mmu_user_entry(t) || (t->w32 && !mmu_compat_start(t))) {
            kprintf("c4ix: out of memory starting %s\n", path);
            task_zombify(t, -1);
        }
    }
    // the CPUs it may run on are its parent's (pin)
    if (sched_cur && !sched_cur->cpuidle) { t->cpumask = (sched_cur->tflags & TF_PINSOFT) ? 0 : sched_cur->cpumask; TF_PUT(t, TF_PINNED, t->cpumask); sched_setnice(t, sched_cur->nice); }
    // ... and so are the signals it ignores (SYS_SIGIGN), a user's to a user's
    if (sched_cur && !sched_cur->cpuidle && privs == PRIV_USER && sched_cur->privs == PRIV_USER) ck_sig_inherit(t, sched_cur);
    sched_unlock();
    c4ix_dbg_loaded(t);
    if (con_is_booting())
        klog("task %d (%s) spawned by task %d, %s, %d KB of image\n", t->id, t->name,
            sched_cur ? sched_cur->id : -1, privs == PRIV_USER ? "protected" : "unprotected",
            (img.bytes + 1023) / 1024);
    return t;
}

// Free what c4r_load allocated: the image, its libraries, the lists.
void c4r_unload(struct c4r_image *img) {
    int k;
    if (img->code) ufree(img->code);
    if (img->data) ufree(img->data);
    if (img->cons) free((int *)img->cons);
    if (img->des) free((int *)img->des);
    if (img->libs) {
        k = 0;
        while (k < img->nlibs) {
            if (((int *)img->libs)[3 * k]) ufree(((int *)img->libs)[3 * k]);
            ufree(((int *)img->libs)[3 * k + 1]);
            ++k;
        }
        free((int *)img->libs);
    }
    memset((char *)img, 0, sizeof(struct c4r_image));
}

struct task *task_spawn(char *path, int argc, int argv) {
    return task_spawn_priv(path, argc, argv, PRIV_USER);
}

// The debugger's (plan-debugger.md 3.2; libjs/dbg-client.mjs
// reads it): what it needs to find C4IX's tasks and images in memory,
// which it reads with the machine stopped and without the kernel's help.
// C4 keeps no types in an image, so the offsets are here, worked out by
// the compiler that laid the structs out. DBG_* is the layout; it changes
// only with DBG_VERSION. Nothing in the kernel reads it.
int c4ix_dbg[DBG_WORDS];
void c4ix_dbg_init() {
    struct task *t; struct cpu *c; struct shlib *sh; struct c4r_mod *md;
    t = (struct task *)0; c = (struct cpu *)0; sh = (struct shlib *)0; md = (struct c4r_mod *)0;
    c4ix_dbg[DBG_MAGIC] = 0x47424443;          // "CDBG", low byte first
    c4ix_dbg[DBG_VERSION] = 1;
    c4ix_dbg[DBG_WORD] = sizeof(int);
    c4ix_dbg[DBG_CPU_SELF] = (int)&cpu_self;
    c4ix_dbg[DBG_CPU_CUR] = (int)&c->cur;
    c4ix_dbg[DBG_CPU_INTRAP] = (int)&c->intrap;
    c4ix_dbg[DBG_CPU_ID] = (int)&c->id;
    c4ix_dbg[DBG_TASK_HEAD] = (int)&task_head;
    c4ix_dbg[DBG_T_NEXT] = (int)&t->next;
    c4ix_dbg[DBG_T_ID] = (int)&t->id;
    c4ix_dbg[DBG_T_STATE] = (int)&t->state;
    c4ix_dbg[DBG_T_NAME] = (int)t->name;
    c4ix_dbg[DBG_T_EXE] = (int)&t->exe;
    c4ix_dbg[DBG_T_MMDIR] = (int)&t->mmdir;
    c4ix_dbg[DBG_T_IMG_CODE] = (int)&t->img_code;
    c4ix_dbg[DBG_T_IMG_LIBS] = (int)&t->img_libs;
    c4ix_dbg[DBG_T_IMG_NLIBS] = (int)&t->img_nlibs;
    c4ix_dbg[DBG_T_PARENT] = (int)&t->parent;
    c4ix_dbg[DBG_SHLIBS] = (int)&shlibs;
    c4ix_dbg[DBG_SH_PATH] = (int)sh->path;
    c4ix_dbg[DBG_SH_MOD] = (int)&sh->mod;
    c4ix_dbg[DBG_SH_NEXT] = (int)&sh->next;
    c4ix_dbg[DBG_MOD_CODE] = (int)&md->code;
    c4ix_dbg[DBG_MOD_CODELEN] = (int)&md->codelen;
    c4ix_dbg[DBG_UOFF] = (int)&mmu_uoff;
    c4ix_dbg[DBG_T_VFPARENT] = (int)&t->vfparent;
}
// Called when task T's image is in place and mapped for it (spawn, execve:
// T's img_code is then where user mode sees its code), and at every death.
// A debugger stops at them (gdb's _dl_debug_state), to set the breakpoints
// that wait for a program, and to forget a task. All they do is note T
// where the debugger reads it: a function that did nothing, -O would call
// no more, and c4rlink then drop.
void c4ix_dbg_loaded(struct task *t) { c4ix_dbg[DBG_LOADED] = (int)t; }
void c4ix_dbg_gone(struct task *t) { c4ix_dbg[DBG_GONE] = (int)t; }
