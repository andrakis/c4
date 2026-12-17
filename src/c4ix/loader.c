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
// what the libraries export: their non-static functions and globals.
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

#include "c4ix.h"

enum { C4R_BUF_MAX = 16777216,    // a 16 MB image limit: Duke Nukem 3D is over 4
                                  // (games/duke3d), and the buffer is only as
                                  // big as the file after its code (below)
       LIB_MAX = 8,               // libraries one program may load, in all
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
    int *xh; int xhmask;          // a library's exports by name (mod_hash), or 0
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
static int sym_class(char *p) { return loader_word(p + 2 * sizeof(int)); }
static int sym_attrs(char *p) { return loader_word(p + 3 * sizeof(int)); }
static int sym_namelen(char *p) { return p[4 * sizeof(int)] & 255; }
static char *sym_name(char *p) { return p + 4 * sizeof(int) + 1; }
static int sym_value(char *p) { return loader_word(p + 4 * sizeof(int) + 1 + sym_namelen(p)); }
static char *sym_next(char *p) { return p + 5 * sizeof(int) + 1 + sym_namelen(p); }

static void mod_data_relocate(struct c4r_mod *m, char *d);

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

// does M's symbol table name NAME (defined or not)?
static int mod_has(struct c4r_mod *m, char *name) {
    char *p;
    int i;
    p = m->syms;
    i = 0;
    while (i < m->nsym) {
        if (loader_nameis(sym_name(p), sym_namelen(p), name)) return 1;
        p = sym_next(p);
        ++i;
    }
    return 0;
}

static void mod_free(struct c4r_mod *m) {
    if (m->xh && !m->shared) { free((char *)m->xh); m->xh = 0; }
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
    int *w, *we, *to, cb, db, dw;
    char *buf, *p, *data;
    char hdr[80];
    char alias[72];
    int *code;
    int fd, n, total, hlen, rest;
    int entry, codelen, datalen, patchlen, symlen, conslen, deslen, memsz;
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
    if (p[4] / 8 != sizeof(int)) {
        if (fd >= 0) close(fd);
        kprintf("c4ix: loader: %d-bit image, host is %d-bit\n", p[4], sizeof(int) * 8);
        return 0;
    }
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
    if (memsz < datalen) memsz = datalen;
    // what follows the code: at least the 'D' marker and the data
    rest = -1;
    if (codelen >= 0 && codelen <= (total - hlen) / sizeof(int)) rest = total - hlen - codelen * sizeof(int);
    if (rest < sizeof(int) || datalen < 0 || datalen > rest - sizeof(int)) {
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

    // data: allocate the full in-memory size (memsz), zero-padded by
    // malloc+memset so the BSS tail [datalen, memsz) is ready; only
    // datalen bytes are copied from the image.
    p = p + sizeof(int);   // 'D' marker
    if (!(data = (char *)umalloc(memsz + 8))) { ufree((int)code); free(buf); return loader_nomem(path, memsz); }
    memset(data, 0, memsz + 8);
    memcpy(data, p, datalen);
    m->dtmpl = p;
    p = p + datalen;

    // patches: byte-offset address rewrites into the fresh segments;
    // the symbol references among them wait for link_modules
    p = p + sizeof(int);   // 'P' marker
    m->patches = p;
    m->npatch = patchlen;
    p = p + patchlen * 3 * sizeof(int);

    // Constructor and destructor lists ('c' and 'd' markers), then
    // the symbol section ('S'). They point INTO buf.
    p = p + sizeof(int);   // 'c' marker
    m->cons = (int *)p;
    m->ncons = conslen;
    p = p + conslen * sizeof(int);
    p = p + sizeof(int);   // 'd' marker
    m->des = (int *)p;
    m->ndes = deslen;
    p = p + deslen * sizeof(int);
    p = p + sizeof(int);   // 'S' marker
    m->syms = p;
    m->nsym = symlen;

    m->buf = buf;
    m->buflen = total;
    m->code = code;
    m->data = data;
    m->entry = entry;
    m->codelen = codelen;
    m->datalen = datalen;
    m->memsz = memsz;
    m->pic = mod_has(m, "__c4_dbase");

    // relocate the code; under -fpic a code word that points into the
    // data holds the OFFSET, since __c4_dbase supplies the base
    // (a patch is three words: what, where, and the value; a segment is one
    // region, so one L serves all that point into it)
    w = (int *)m->patches;
    we = w + 3 * patchlen;
    cb = L((int)code);
    db = m->pic ? 0 : L((int)data);
    // ... the data's too, all in one pass over them (Midnight Commander has
    // 98,800); and a program's that name symbols (1 and up) are put together
    // at the front, which is all link_modules reads of them. A library keeps
    // its own as they are, for the next task's copy of its data.
    dw = L((int)data);
    to = isprog ? (int *)m->patches : 0;
    while (w < we) {
        if (*w == -1) code[w[1]] = cb + w[2] * sizeof(int);
        else if (*w == -2) code[w[1]] = db + w[2];
        else if (*w == -3) *(int *)(data + w[1]) = cb + w[2] * sizeof(int);
        else if (*w == -4) *(int *)(data + w[1]) = dw + w[2];
        else if (to) { to[0] = w[0]; to[1] = w[1]; to[2] = w[2]; to = to + 3; }
        w = w + 3;
    }
    if (to) m->npatch = (to - (int *)m->patches) / 3;
    return 1;
}

// The data-resident patches, applied to a copy D of M's data.
static void mod_data_relocate(struct c4r_mod *m, char *d) {
    int *w, *we, cb, db;
    w = (int *)m->patches;
    we = w + 3 * m->npatch;
    cb = L((int)m->code);
    db = L((int)d);
    while (w < we) {
        if (*w == -3) *(int *)(d + w[1]) = cb + w[2] * sizeof(int);
        else if (*w == -4) *(int *)(d + w[1]) = db + w[2];
        w = w + 3;
    }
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
        if (loader_word(p) == id) return p;
        p = sym_next(p);
        ++i;
    }
    return 0;
}

// A library's exports, a table by name: each place a symbol record's offset
// in its syms and 1 more, or 0; the next place where two names want one. A
// program of Midnight Commander's size asks thousands of times, and scanned
// the library's every symbol for each (a billion instructions to start it).
// A cached library keeps its table (offsets: mod_trim moves the records).
// With no memory for one, mod_export scans as before.
static int sym_exported(char *p) {
    int c;
    c = sym_class(p);
    return !(sym_attrs(p) & (SATTR_STATIC | SATTR_EXTERN)) && (c == SCLASS_FUN || c == SCLASS_GLO);
}
static int name_hash(char *p, int len) {
    int h;
    h = len;
    while (len > 0) { h = h * 31 + *p; ++p; --len; }
    return h ^ (h >> 11);
}
static void mod_hash(struct c4r_mod *m) {
    char *p;
    int i, n, size, h;
    n = 0;
    p = m->syms;
    i = 0;
    while (i < m->nsym) { if (sym_exported(p)) ++n; p = sym_next(p); ++i; }
    size = 64;
    while (size < n + n / 2) size = size * 2;
    if (!(m->xh = (int *)(mmu_on ? malloc(size * sizeof(int)) : umem_block(size * sizeof(int))))) return;
    memset((char *)m->xh, 0, size * sizeof(int));
    m->xhmask = size - 1;
    p = m->syms;
    i = 0;
    while (i < m->nsym) {
        if (sym_exported(p)) {
            h = name_hash(sym_name(p), sym_namelen(p)) & m->xhmask;
            while (m->xh[h]) h = (h + 1) & m->xhmask;
            m->xh[h] = p - m->syms + 1;
        }
        p = sym_next(p);
        ++i;
    }
}

// What M exports by NAME: the address of a non-static function or
// global it defines, or 0.
static int mod_export(struct c4r_mod *m, char *name, int len) {
    char *p;
    int i, c;
    if (m->xh) {
        i = name_hash(name, len) & m->xhmask;
        while (m->xh[i]) {
            p = m->syms + m->xh[i] - 1;
            if (sym_namelen(p) == len && !memcmp(sym_name(p), name, len)) {
                if (sym_class(p) == SCLASS_FUN) return L((int)(m->code + sym_value(p)));
                return L((int)(m->data + sym_value(p)));
            }
            i = (i + 1) & m->xhmask;
        }
        return 0;
    }
    p = m->syms;
    i = 0;
    while (i < m->nsym) {
        c = sym_class(p);
        if (sym_namelen(p) == len && !(sym_attrs(p) & (SATTR_STATIC | SATTR_EXTERN)) &&
            (c == SCLASS_FUN || c == SCLASS_GLO) && !memcmp(sym_name(p), name, len)) {
            if (c == SCLASS_FUN) return L((int)(m->code + sym_value(p)));
            return L((int)(m->data + sym_value(p)));
        }
        p = sym_next(p);
        ++i;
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
        s->next = shold;
        shold = s;
    }
    // the newest one taken out by this path, for its slot
    *stale = shlib_take(&shold, path);
    return 0;
}

// Load every library the modules need, breadth first, each once.
// Returns the module count, or 0 having said why.
static int load_libraries(char *path, struct c4r_mod *mods) {
    int n, k, i, j, have;
    int id[3];
    char *p, *lib;
    struct shlib *sh, *stale;
    n = 1;
    k = 0;
    while (k < n) {
        p = (mods + k)->syms;
        i = 0;
        while (i < (mods + k)->nsym) {
            if (loader_nameis(sym_name(p), sym_namelen(p), "__c4_needed") && sym_class(p) == SCLASS_GLO) {
                lib = (mods + k)->data + sym_value(p);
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
                    ++n;
                }
            }
            p = sym_next(p);
            ++i;
        }
        ++k;
    }
    return n;
}

static int mod_is_data(struct c4r_mod *m, int addr);

// the id of the symbol named NAME in M, or -1
static int mod_symid(struct c4r_mod *m, char *name) {
    char *p;
    int i;
    p = m->syms;
    i = 0;
    while (i < m->nsym) {
        if (loader_nameis(sym_name(p), sym_namelen(p), name)) return loader_word(p);
        p = sym_next(p);
        ++i;
    }
    return -1;
}

// Resolve every module's symbol patches against what the libraries
// export. Returns 1, or 0 having named what was missing.
static int link_modules(char *path, struct c4r_mod *mods, int n) {
    struct c4r_mod *m;
    char *p, *s;
    char name[128];
    int k, i, j, ptype, paddr, pvalu, addr, bad, len, dbid;
    int *ix, *w, *we;
    bad = 0;
    k = 1;
    while (k < n) { if (!(mods + k)->xh && !(mods + k)->shared) mod_hash(mods + k); ++k; }
    k = 0;
    while (k < n) {
        m = mods + k;
        ++k;
        if (m->shared) continue;            // linked once, when it was first loaded
        if (m->pic && !m->slot) {
            if (k == 1) { kprintf("c4ix: loader: %s: a program cannot be -fpic\n", path); return 0; }
            // Under SMP the slot is a word of the CPU-local window: two
            // CPUs run two tasks' copies of the library's data at once
            if (smp_ncpu > 1) {
                if (!(m->slot = (int *)smp_slot_alloc())) {
                    kprintf("c4ix: loader: %s: no slot left for another shared library\n", m->path);
                    return 0;
                }
            } else m->slot = mmu_on ? (int *)mmu_slot() : (int *)kmem_alloc(sizeof(int));
            *m->slot = L((int)m->data);
        }
        // __c4_dbase is most of a -fpic library's symbol references (one
        // per function that touches data): find its id once, not per patch
        dbid = m->pic ? mod_symid(m, "__c4_dbase") : -1;
        // M's symbols by id, each its record's offset and 1 more, and then
        // the address it was found to have, for the next patch that names it
        // (0: not yet). An id out of the table's reach is looked for
        ix = m->nsym ? (int *)malloc(2 * m->nsym * sizeof(int)) : 0;
        if (ix) {
            memset((char *)ix, 0, 2 * m->nsym * sizeof(int));
            p = m->syms;
            i = 0;
            while (i < m->nsym) {
                j = loader_word(p);
                if (j >= 0 && j < m->nsym && !ix[2 * j]) ix[2 * j] = p - m->syms + 1;
                p = sym_next(p);
                ++i;
            }
        }
        w = (int *)m->patches;
        we = w + 3 * m->npatch;
        while (w < we) {
            if (*w < 0) { w = w + 3; continue; }
            ptype = w[0]; paddr = w[1]; pvalu = w[2];
            w = w + 3;
            if (ptype == dbid) { m->code[paddr] = L((int)m->slot + pvalu); continue; }
            if (ix && ptype < m->nsym && ix[2 * ptype]) {
                if (ix[2 * ptype + 1]) { m->code[paddr] = ix[2 * ptype + 1] + pvalu; continue; }
                s = m->syms + ix[2 * ptype] - 1;
            } else s = mod_symbol(m, ptype);
            if (!s) {
                kprintf("c4ix: loader: %s: a patch names symbol %d, which is not in its table\n", k > 1 ? m->path : path, ptype);
                bad = 1;
                continue;
            }
            if (m->pic && loader_nameis(sym_name(s), sym_namelen(s), "__c4_dbase")) {
                m->code[paddr] = L((int)m->slot + pvalu);
                continue;
            }
            addr = 0;
            j = 1;
            while (j < n && !addr) {
                if (j != k - 1) {
                    addr = mod_export(mods + j, sym_name(s), sym_namelen(s));
                    // shared code may only point at what every task shares
                    if (addr && m->pic && (!(mods + j)->pic || mod_is_data(mods + j, addr))) {
                        kprintf("c4ix: loader: %s is -fpic, but uses '%s' from %s, which is not shared code\n",
                                m->path, "a global", (mods + j)->path);
                        bad = 1;
                    }
                }
                ++j;
            }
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
            m->code[paddr] = addr + pvalu;
            if (ix && ptype < m->nsym) ix[2 * ptype + 1] = addr;
        }
        if (ix) free((char *)ix);
    }
    return !bad;
}

// is ADDR inside M's data?
static int mod_is_data(struct c4r_mod *m, int addr) {
    addr = mmu_phys(addr);
    return addr >= (int)m->data && addr < (int)m->data + m->memsz + 8;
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
    if (!mod_read(path, mods)) { loader_xmain = 0; free(mods); return 0; }
    (mods + 0)->path = path;
    n = load_libraries(path, mods);
    if (n == 0 || !link_modules(path, mods, n)) {
        if (n == 0) n = LIB_MAX + 1;
        k = 0;
        while (k < n) { if ((mods + k)->buf) mod_free(mods + k); ++k; }
        free(mods);
        return 0;
    }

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
        while (i < (mods + k)->ncons) { cons[total++] = L((int)((mods + k)->code + (mods + k)->cons[i])); ++i; }
        --k;
    }
    total = 0;
    k = n - 1;
    while (k >= 0) {
        i = 0;
        while (i < (mods + k)->ndes) { des[total++] = L((int)((mods + k)->code + (mods + k)->des[i])); ++i; }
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
    img->entry = L((int)((mods + 0)->code + (mods + 0)->entry));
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
    while (k < n) {
        if (!(mods + k)->shared) { free((mods + k)->buf); if ((mods + k)->xh) free((char *)(mods + k)->xh); }
        ++k;
    }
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
    int i, uva, xm, xu, xg;

    // /proc/self/exe: the spawner's own image (sys_exe)
    if ((name = sys_exe(path))) path = name;
    uva = loader_uva;
    loader_uva = mmu_on && privs == PRIV_USER;
    i = c4r_load(path, &img);
    loader_uva = uva;
    if (!i) return 0;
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
    t->exe = (int)sys_abspath(path);   // for /proc/self/exe (sys_exe)
    t->privs = privs;
    task_execids(t, xm, xu, xg);       // a setuid program's owner (U2)
    TF_PUT(t, TF_USER, privs == PRIV_USER);
    // Under the MMU: argv in its own memory (init's is the kernel's), what
    // was loaded for it mapped for it, and a page to start in
    if (mmu_on && privs == PRIV_USER) {
        if (ck_argv_copy(t, argc, (char **)argv) && t->argv_vec) sched_forge_argv(t, t->argv_vec);
        mmu_adopt(t);
        // with no memory for the page it starts in, it would start at its
        // image's kernel address: it goes at once, saying why
        if (!mmu_user_entry(t)) {
            kprintf("c4ix: out of memory starting %s\n", path);
            task_zombify(t, -1);
        }
    }
    // the CPUs it may run on are its parent's (pin)
    if (sched_cur && !sched_cur->cpuidle) { t->cpumask = (sched_cur->tflags & TF_PINSOFT) ? 0 : sched_cur->cpumask; TF_PUT(t, TF_PINNED, t->cpumask); sched_setnice(t, sched_cur->nice); }
    sched_unlock();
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
