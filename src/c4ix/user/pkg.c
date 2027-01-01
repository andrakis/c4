// C4IX userland: pkg -- packages installed, removed and listed
// (docs/c4ix-packages.md).
//
//   pkg install NAME[:ARCH]... | FILE.pkg...   (add) with what each depends on
//                           and recommends; -n: what it would install, nothing done
//   pkg remove NAME...      (del) its files, links and menu lines; refused
//                           while an installed package depends on it (-f anyway),
//                           unless that one is named too; -n: what would go
//   pkg upgrade [NAME...]   every installed package (or those) the repositories
//                           have newer
//   pkg update              every repository's INDEX fetched: how many packages
//                           (a user's into ~/.cache/pkg)
//   pkg list [-a]           installed; -a: everything in the repositories
//   pkg search WORD         the repositories' names and summaries
//   pkg info NAME|FILE.pkg  its manifest
//   pkg show [NAME...]      every package as a program reads them: each
//                           repository's state, then the newest stanza of
//                           each name and what this system has of it (show)
//   pkg files [-l] NAME     what it put where (-l: each file's size, each
//                           link's target); one not installed: its file list
//                           in the repository (files_repo)
//   pkg owner PATH          which package a file came from
//   pkg repair              every program 0755, /bin's and the packages', and
//                           busybox-suid (su, passwd) setuid
//   pkg verify [NAME]       files changed or missing since they were installed
//   pkg selftest [FILE]     the signature and hash checks, accelerated and in
//                           plain C (RFC 8032's vectors); FILE's SHA-256 and
//                           its FILE.sig timed both ways
//   pkg revert              the sets the repositories keep (sets/LIST), newest
//                           first, the one held at marked
//   pkg revert SET [-n]     every installed package to its version in SET (a
//                           whole set: STAMP-COMMIT, or its STAMP or COMMIT),
//                           the kernel last; they are held there after
//   pkg revert --undo       the hold lifted, then pkg upgrade: the newest again
//   pkg repo                /etc/pkg.conf's repositories, in the order pkg asks
//   pkg repo --https|--http|--off   the public repository's line
//                           (pkgs.jaithe.dev): https, the default; plain http,
//                           faster (no TLS; the INDEX's signature still
//                           checked); or out. -n: the file it would write
//
//   -R ROOT       act on the system whose / is ROOT (a mounted disk the
//                 installer is filling): its records, its /etc/desktop.apps
//   --repo DIR|URL  that repository only, not /etc/pkg.conf's (more than one
//                 may be given): a directory with INDEX, ix32/, ix64/ and all/,
//                 or the same over HTTP or HTTPS (http[s]://HOST[:PORT]/PATH),
//                 fetched into /var/lib/pkg/index and /var/cache/pkg under ROOT;
//                 https:// by /bin/fetch, its certificate checked (HTTPS below)
//   --ca FILE     an https repository's certificate leads to a root in FILE,
//                 not /etc/ssl/certs (pkg.conf: ca FILE)
//   --arch A      ix32 or ix64 for NAME without :ARCH (the running system's
//                 word size otherwise)
//   -P, --progress  only @ lines on stdout, for a program to read:
//                 @pkg NAME KB, @progress KB_DONE KB_TOTAL PATH, @done NAME,
//                 @error NAME TEXT; with -n @need NAME VERSION ARCH KB, @total KB,
//                 and remove's @remove NAME VERSION ARCH KB;
//                 @fetch NAME BYTES before a package comes over HTTP(S)
//                 (the installer counts it in its progress);
//                 @restart last, where a new kernel waits for one
//   -C            the kept copies of the repositories' INDEXes, nothing
//                 fetched: for a command that changes nothing (kept copies)
//   -y            a package needs a newer base than the system has: upgrade
//                 base first without asking (as -P does; at a terminal pkg
//                 asks, and with no one there it refuses without -y)
//   -f            remove what others depend on; overwrite changed files; do
//                 not wait for a newer kernel, nor upgrade base first
//
// A package's needs-base: VERSION (tools/pkgabi.py) is the oldest base whose
// libraries export every name its programs import from them. Installing or
// upgrading it onto an older base puts the newer base (and the kernel it
// depends on) in first, or refuses, naming the version (base_first); an
// ix32 package's on the 64-bit system, a newer lib32 (lib32_for). A pkg
// from before it reads no such key and installs as it always did.
//   --no-recommends   only what is depended on
//
// A package (NAME_VERSION_ARCH.pkg) is a gzipped ustar: +PKG, +FILES,
// +LINKS and +APPS, then its files at their paths. Installing reads it
// twice: the first four members, to check that nothing another package
// owns would be overwritten and that it fits; then every file into
// a short name beside PATH (DIR/.pkgnew.K, K its place in +FILES: see
// beside), its SHA-256 checked against +FILES as it goes, and only when
// all are there, each renamed over PATH. A failure leaves the old files
// and takes the new ones away. The records are in
// /usr/lib/pkg/records: NAME.pkg, NAME.files, NAME.links, NAME.apps -- the
// package's own four members, as it had them. A path there writes a
// backslash, space, tab or newline as \\, \040, \011, \012.
//
// Installing never turns a service on (sshd on does, or the installer);
// removing a package whose +PKG names one (service: sshd) runs NAME off
// first, so the boot script never names a program that is gone.
//
// A person's files stay (docs/c4ix-packages.md, "What is yours"):
// - a file under /etc changed since it was installed, or there before its
//   package was, is kept when the package is installed over it. Where the
//   package's is new as well, that is put beside it, PATH.pkgnew.
//   /etc/passwd with an account added is one. -f keeps it too.
// - what an older version had and the new one has not goes only as it was
//   installed, and never from /etc, /home or /root.
// - records the installer (c4si) wrote when it copied a system onto a disk
//   (installed-by: install, its name until 2026-12-20) list all that was there, a person's files too:
//   nothing goes for being in one, and remove refuses it without -f.
// A program's mode is made 0755, whatever the package's says: until
// 2026-12-16 pkg left it 0644, which no user may run, nor root one read
// from a disk, so that a system whose base came so found no /bin/sh at its
// next boot. What was installed so is put right once, at the next install
// or upgrade (a file .modes beside the records says it was), and whenever
// asked: pkg repair.
//
// The records were in /var/lib/pkg until then. C4IX made /var in the RAM
// at every boot, before the disk is /, and it hides the disk's: an
// installed system forgot its packages when it was restarted. They are
// moved from there, and from /etc/pkg/records (where the Pi kept them), the
// first time root runs pkg (find_records); a file .moved there says so.
//
// A pkg from before 2026-12-16 does none of this: it would put the first
// /etc/passwd back and delete /etc/shadow. So the system's packages depend
// on pkg-new-second (pkg-new-first before the modes above were right),
// which no repository has and this pkg takes as there: that one
// refuses them. The package pkg-new brings this one to such a system, as
// /usr/lib/pkg/pkg, where it runs on that system's libraries: so this file
// calls nothing that libc4ix or libarc got after 2026-12-14 (uchmod,
// uutime ...), or the loader would not start it there.
//
// A system whose / is not on a disk keeps nothing from one boot to the
// next unless persist does (sync): pkg runs it, as sshd does.
//
// An INDEX made since 2026-12-24 begins "serial: STAMP", inside the signed
// bytes, and a network repository's may not go back (serials, below): an INDEX
// once seen, replayed, cannot take a machine back to older packages.
// Going back is pkg revert's, which asks for a kept set by name (reverting,
// below), and holds what it put back until pkg revert --undo (holds).
//
// Anyone may look (plan-pkggui P1, 2026-12-30): list, search, info, show,
// files, owner and verify, and -n of install, remove, upgrade and revert,
// which say what would be done and do nothing. A user's pkg fetches an INDEX
// into ~/.cache/pkg, and takes a kept copy where it may (kept copies, below).
// Only root changes the packages, and one pkg at a time (the lock, below).

#include "c4ix_user.h"
#include "archive.h"
#include "c4ix_accel.h"
#include "c4ix_net.h"

// the plain C of SHA-512 and Ed25519 (plan-or1kpkg K0): pkg checks an
// INDEX.sig whether or not the machine has its crypto accelerators on
// (page &osaccel=0, the desktop's Settings, c4pc --no-osaccel). In this
// unit, so pkg still calls nothing libc4ix got after 2026-12-14 (above).
// Its px_* need M32, set at the top of main before anything else.
static int M32;                   // 0xffffffff at either word size
#include "pxcrypt.h"

enum { PATHW = 512, LINEW = 1024, MAXREPO = 8, MAXPKG = 256, MAXIDX = 1024, CHUNK = 65536, SYS_STATFS = 251 };

static char *me = "pkg";
// what the system's packages depend on, the first and the later (above)
// the machine's crypto accelerators, 0 where there are none, they are off, or
// pkg selftest asks for the plain C (px_force)
static int px_force;
static int cxb() { return px_force ? 0 : cx_find(); }
static int is_guard(char *n) { return !ustrcmp(n, "pkg-new-first") || !ustrcmp(n, "pkg-new-second"); }
static char *recdir = "/usr/lib/pkg/records";  // the records, under ROOT (find_records)
static char root[PATHW];          // -R, "" for this system
static char *repos[MAXREPO];      // --repo, else /etc/pkg.conf's
static int nrepo;
static int progress, dry, force, norec, yes;
static char want_arch[8];         // ix32 or ix64
// 32-bit programs on the 64-bit system (plan-compat32 C6): where the kernel
// runs them (/proc/cpuinfo's compat32), a name with no ix64 package is the
// ix32 one, which takes lib32 (the 32-bit system's shared libraries) with it,
// its depends at ix32 too, and its /lib files at /lib32
static char dep_arch[8];          // an ix32 package's depends: ix32, while they are planned
static int lib32_on;              // installing an ix32 package on the 64-bit system
// Anyone may look (plan-pkggui P1). A user's pkg (not root, no -R) fetches
// into ~/.cache/pkg, never into root's /var/lib/pkg/index; a command that
// changes nothing takes a kept copy of a network repository's INDEX where
// the repository does not answer, a user's where the newer kept copy is
// under a day old, and with -C always (kept copies, below)
static int user_mode;             // not root, and no -R
static char user_cache[512];      // $HOME/.cache/pkg; "" where there is no HOME
static int cached_only;           // -C: kept copies of the INDEX only, nothing fetched
static int reading;               // this command changes nothing (main)
static int refresh;               // pkg update: fetched, a fresh kept copy or not

// ---------------------------------------------------------------- small things

static void out(char *s) { write(STDOUT, s, ustrlen(s)); }
static void err(char *s) { write(STDERR, s, ustrlen(s)); }

// a network repository's failure held back (read_index: another answered
// before it), its first reason kept for one line instead
static int hush;
static char hush_why[320];

static int fail(char *name, char *what, char *more) {
    if (hush) {
        if (!hush_why[0]) { ustrcpy(hush_why, what); if (more && ustrlen(hush_why) + ustrlen(more) < 318) ustrcat(hush_why, more); }
        return 0 - 1;
    }
    if (progress) { uprintf("@error %s %s%s\n", name ? name : "-", what, more ? more : ""); }
    else { ufprintf(STDERR, "%s: %s%s%s%s\n", me, name ? name : "", name ? ": " : "", what, more ? more : ""); }
    return 0 - 1;
}

// ROOT then PATH (absolute) into OUT, which must not be PATH
static char *at(char *o, char *path) {
    char *p;
    p = ustpcpy(o, root);
    ustpcpy(p, path);
    return o;
}

static int exists(char *path) {
    long st[4];
    return ustat(path, st) >= 0;
}

static char *dup(char *s) {
    char *d;
    d = malloc(ustrlen(s) + 1);
    ustrcpy(d, s);
    return d;
}

// the whole of PATH, 0 after it, in memory: 0 if it cannot be read
static char *slurp(char *path, int *plen) {
    char *b, *c;
    int n;
    if (!(b = arc_readfile(path, &n))) return 0;
    c = malloc(n + 1);
    memcpy(c, b, n);
    c[n] = 0;
    free(b);
    if (plen) *plen = n;
    return c;
}

// a short second name beside PATH, for pkg's work, into O (which may be
// PATH): DIR/.pkgTAG.K, or DIR/.pkgTAG where K < 0. Never PATH.pkgnew and
// the like: a name in C4IX is at most VN_NAME_MAX - 1, 63 bytes, so one of
// 57 or more had no room for it (2026-12-26: Busybox's ash tests in src-64
// could not be put in place). K is the file's place in +FILES (or the
// link's in +LINKS), so that one package's files never share a name
static char *beside(char *o, char *path, char *tag, int k) {
    char nb[16], *e;
    if (o != path) ustrcpy(o, path);
    e = o + ustrlen(o);
    while (e > o && *(e - 1) != '/') --e;
    e = ustpcpy(ustpcpy(e, ".pkg"), tag);
    if (k >= 0) { *e++ = '.'; ustpcpy(e, uitoa(k, nb)); }
    return o;
}

static int put_file(char *path, char *data, int len) {
    int fd;
    char tmp[PATHW];
    beside(tmp, path, "tmp", 0 - 1);
    if ((fd = uopen(tmp, O_WR | O_CREATE | O_TRUNCATE)) < 0) return 0 - 1;
    if (len && write(fd, data, len) != len) { uclose(fd); uunlink(tmp); return 0 - 1; }
    uclose(fd);
    if (urename(tmp, path) < 0) { uunlink(tmp); return 0 - 1; }
    return 0;
}

// a path as +FILES writes it, back as it is: \\ \040 \011 \012
static void unesc(char *o, char *s, int n) {
    int k;
    k = 0;
    while (k < n && *s) {
        if (*s == 92 && s[1] == 92) { *o++ = 92; s = s + 2; }
        else if (*s == 92 && s[1] >= '0' && s[1] <= '7' && s[2] >= '0' && s[3] >= '0') {
            *o++ = (s[1] - '0') * 64 + (s[2] - '0') * 8 + (s[3] - '0');
            s = s + 4;
        }
        else *o++ = *s++;
        ++k;
    }
    *o = 0;
}

// the next word of *P (spaces and tabs between), into W (WN at most): its length, 0 at the line's end
static int word(char **pp, char *w, int wn) {
    char *p;
    int n;
    p = *pp;
    while (*p == ' ' || *p == 9) ++p;
    n = 0;
    while (*p && *p != ' ' && *p != 9 && *p != 10) { if (n < wn - 1) w[n++] = *p; ++p; }
    w[n] = 0;
    *pp = p;
    return n;
}

static char *next_line(char *p) {
    while (*p && *p != 10) ++p;
    return *p ? p + 1 : p;
}

// ---------------------------------------------------------------- SHA-256

static int K256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcfL, 0xe9b5dba5L, 0x3956c25b, 0x59f111f1, 0x923f82a4L, 0xab1c5ed5L,
    0xd807aa98L, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1feL, 0x9bdc06a7L, 0xc19bf174L,
    0xe49b69c1L, 0xefbe4786L, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152L, 0xa831c66dL, 0xb00327c8L, 0xbf597fc7L, 0xc6e00bf3L, 0xd5a79147L, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92eL, 0x92722c85L,
    0xa2bfe8a1L, 0xa81a664bL, 0xc24b8b70L, 0xc76c51a3L, 0xd192e819L, 0xd6990624L, 0xf40e3585L, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814L, 0x8cc70208L, 0x90befffaL, 0xa4506cebL, 0xbef9a3f7L, 0xc67178f2L };

static int sh_st[8];
static char sh_buf[64];
static int sh_n, sh_len;          // bytes in sh_buf; bytes in all (a file under 2 GB)

static int shr(int x, int n) { return ((x & M32) >> n) & ((1 << (32 - n)) - 1); }
static int ror(int x, int n) { return (shr(x, n) | (x << (32 - n))) & M32; }

static void sh_c(char *p, int nblk) {
    int w[64], a, b, c, d, e, f, g, h, i, t1, t2;
    while (nblk-- > 0) {
        i = 0;
        while (i < 16) {
            w[i] = (((p[4 * i] & 255) << 24) | ((p[4 * i + 1] & 255) << 16) | ((p[4 * i + 2] & 255) << 8) | (p[4 * i + 3] & 255)) & M32;
            ++i;
        }
        while (i < 64) {
            t1 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ shr(w[i - 15], 3);
            t2 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ shr(w[i - 2], 10);
            w[i] = (w[i - 16] + t1 + w[i - 7] + t2) & M32;
            ++i;
        }
        a = sh_st[0]; b = sh_st[1]; c = sh_st[2]; d = sh_st[3];
        e = sh_st[4]; f = sh_st[5]; g = sh_st[6]; h = sh_st[7];
        i = 0;
        while (i < 64) {
            t1 = (h + (ror(e, 6) ^ ror(e, 11) ^ ror(e, 25)) + ((e & f) ^ ((~e) & g & M32)) + (K256[i] & M32) + w[i]) & M32;
            t2 = ((ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)) + ((a & b) ^ (a & c) ^ (b & c))) & M32;
            h = g; g = f; f = e; e = (d + t1) & M32;
            d = c; c = b; b = a; a = (t1 + t2) & M32;
            ++i;
        }
        sh_st[0] = (sh_st[0] + a) & M32; sh_st[1] = (sh_st[1] + b) & M32;
        sh_st[2] = (sh_st[2] + c) & M32; sh_st[3] = (sh_st[3] + d) & M32;
        sh_st[4] = (sh_st[4] + e) & M32; sh_st[5] = (sh_st[5] + f) & M32;
        sh_st[6] = (sh_st[6] + g) & M32; sh_st[7] = (sh_st[7] + h) & M32;
        p = p + 64;
    }
}

// N 64-byte blocks at P: the host's loop where the machine has one
static void sh_blocks(char *p, int n) {
    int b;
    if (n <= 0) return;
    if ((b = cxb())) { cx_sha256(b, sh_st, p, n); return; }
    sh_c(p, n);
}

static void sh_init() {
    sh_st[0] = 0x6a09e667 & M32; sh_st[1] = 0xbb67ae85L & M32; sh_st[2] = 0x3c6ef372 & M32; sh_st[3] = 0xa54ff53aL & M32;
    sh_st[4] = 0x510e527f & M32; sh_st[5] = 0x9b05688cL & M32; sh_st[6] = 0x1f83d9ab & M32; sh_st[7] = 0x5be0cd19 & M32;
    sh_n = sh_len = 0;
}

static void sh_add(char *p, int n) {
    int k;
    sh_len = sh_len + n;
    if (sh_n) {
        k = 64 - sh_n;
        if (k > n) k = n;
        memcpy(sh_buf + sh_n, p, k);
        sh_n = sh_n + k; p = p + k; n = n - k;
        if (sh_n < 64) return;
        sh_blocks(sh_buf, 1);
        sh_n = 0;
    }
    k = n / 64;
    sh_blocks(p, k);
    p = p + k * 64; n = n - k * 64;
    if (n) { memcpy(sh_buf, p, n); sh_n = n; }
}

// the digest as 64 hex digits into HEX
static void sh_end(char *hex) {
    char pad[72];
    int hi, lo, k, v;
    char *dg;
    hi = (sh_len >> 29) & 7;
    lo = (sh_len << 3) & M32;
    memset(pad, 0, 72);
    pad[0] = 128;
    k = sh_n < 56 ? 56 - sh_n : 120 - sh_n;
    pad[k] = (hi >> 24) & 255; pad[k + 1] = (hi >> 16) & 255; pad[k + 2] = (hi >> 8) & 255; pad[k + 3] = hi & 255;
    pad[k + 4] = (lo >> 24) & 255; pad[k + 5] = (lo >> 16) & 255; pad[k + 6] = (lo >> 8) & 255; pad[k + 7] = lo & 255;
    v = sh_len;
    sh_add(pad, k + 8);
    sh_len = v;
    dg = "0123456789abcdef";
    k = 0;
    while (k < 8) {
        v = sh_st[k];
        hex[8 * k] = dg[(v >> 28) & 15]; hex[8 * k + 1] = dg[(v >> 24) & 15];
        hex[8 * k + 2] = dg[(v >> 20) & 15]; hex[8 * k + 3] = dg[(v >> 16) & 15];
        hex[8 * k + 4] = dg[(v >> 12) & 15]; hex[8 * k + 5] = dg[(v >> 8) & 15];
        hex[8 * k + 6] = dg[(v >> 4) & 15]; hex[8 * k + 7] = dg[v & 15];
        ++k;
    }
    hex[64] = 0;
}

// a file's SHA-256 into HEX: its size, or -1
static int sha_file(char *path, char *hex) {
    char *buf;
    int fd, n, all;
    if ((fd = uopen(path, O_RD)) < 0) return 0 - 1;
    buf = malloc(CHUNK);
    sh_init();
    all = 0;
    while ((n = uread(fd, buf, CHUNK)) > 0) { sh_add(buf, n); all = all + n; }
    uclose(fd);
    free(buf);
    sh_end(hex);
    return all;
}

// ---------------------------------------------------------------- signatures
//
// A repository's INDEX.sig: "ed25519 KEYID SIG" (SIG 128 hex digits, R then
// S), the signature of INDEX's bytes by the key whose public half is in
// /etc/pkg/keys (under ROOT, else the running system's) as a line
// "ed25519 KEYID PUB" (64 hex digits) in a file NAME.pub. Checked as RFC
// 8032 says: S below L, h = SHA-512(R || A || INDEX) mod L, and [S]B - [h]A
// is R -- the point arithmetic by the machine's accelerator
// (cx_ed25519_check, c4ix_accel.h) and SHA-512 by its cx_sha512 where they
// are on, else by pxcrypt.h's plain C, to the same bytes (plan-or1kpkg K0;
// until 2026-12-31 a machine without them could not check, and said so).

static char s5_st[64];            // SHA-512's eight 64-bit words, low byte first
static char s5_buf[128];
static int s5_n, s5_len;

static char S5_IV[64] = {
    0x08, 0xc9, 0xbc, 0xf3, 0x67, 0xe6, 0x09, 0x6a, 0x3b, 0xa7, 0xca, 0x84, 0x85, 0xae, 0x67, 0xbb,
    0x2b, 0xf8, 0x94, 0xfe, 0x72, 0xf3, 0x6e, 0x3c, 0xf1, 0x36, 0x1d, 0x5f, 0x3a, 0xf5, 0x4f, 0xa5,
    0xd1, 0x82, 0xe6, 0xad, 0x7f, 0x52, 0x0e, 0x51, 0x1f, 0x6c, 0x3e, 0x2b, 0x8c, 0x68, 0x05, 0x9b,
    0x6b, 0xbd, 0x41, 0xfb, 0xab, 0xd9, 0x83, 0x1f, 0x79, 0x21, 0x7e, 0x13, 0x19, 0xcd, 0xe0, 0x5b };

// N 128-byte blocks at P into s5_st: the accelerator B, or the plain C where B is 0
static void s5_blocks(int b, char *p, int n) {
    if (b) cx_sha512(b, s5_st, p, n);
    else px_sha512(s5_st, p, n);
}

static void s5_init() { memcpy(s5_st, S5_IV, 64); s5_n = s5_len = 0; }

static void s5_add(int b, char *p, int n) {
    int k;
    s5_len = s5_len + n;
    if (s5_n) {
        k = 128 - s5_n;
        if (k > n) k = n;
        memcpy(s5_buf + s5_n, p, k);
        s5_n = s5_n + k; p = p + k; n = n - k;
        if (s5_n < 128) return;
        s5_blocks(b, s5_buf, 1);
        s5_n = 0;
    }
    k = n / 128;
    if (k) s5_blocks(b, p, k);
    p = p + k * 128; n = n - k * 128;
    if (n) { memcpy(s5_buf, p, n); s5_n = n; }
}

// the digest, 64 bytes, into OUT
static void s5_end(int b, char *out) {
    char pad[256];
    int k, v, i;
    memset(pad, 0, 256);
    pad[0] = 128;
    k = s5_n < 112 ? 128 - s5_n : 256 - s5_n;
    // the length in bits, 128 of them big-endian: a file under 2 GB fills the last 5 bytes
    v = s5_len;
    pad[k - 1] = (v << 3) & 255; pad[k - 2] = (v >> 5) & 255; pad[k - 3] = (v >> 13) & 255;
    pad[k - 4] = (v >> 21) & 255; pad[k - 5] = (v >> 29) & 7;
    v = s5_len;
    s5_add(b, pad, k);
    s5_len = v;
    // each word big-endian in the digest, low byte first in the state
    i = 0;
    while (i < 8) { k = 0; while (k < 8) { out[8 * i + k] = s5_st[8 * i + 7 - k]; ++k; } ++i; }
}

// L, the group's order, little-endian
static char ED_L[32] = {
    0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10 };

// the 64 bytes H (little-endian) mod L into OUT (32 bytes): a bit at a
// time from the top, r = 2r + bit, less L when it is L or more; in 16-bit
// limbs, nothing signed, the same at either word size
static void mod_l(char *h, char *o) {
    int r[17], l[17], i, k, c, t, ge;
    k = 0;
    while (k < 16) { l[k] = (ED_L[2 * k] & 255) | ((ED_L[2 * k + 1] & 255) << 8); r[k] = 0; ++k; }
    l[16] = 0; r[16] = 0;
    i = 511;
    while (i >= 0) {
        c = (h[i >> 3] >> (i & 7)) & 1;
        k = 0;
        while (k < 17) { t = (r[k] << 1) | c; c = (t >> 16) & 1; r[k] = t & 65535; ++k; }
        // r >= L?
        ge = 1;
        k = 16;
        while (k >= 0) { if (r[k] != l[k]) { ge = r[k] > l[k]; break; } --k; }
        if (ge) {
            c = 0;
            k = 0;
            while (k < 17) { t = r[k] - l[k] - c; c = t < 0; r[k] = t & 65535; ++k; }
        }
        --i;
    }
    k = 0;
    while (k < 16) { o[2 * k] = r[k] & 255; o[2 * k + 1] = (r[k] >> 8) & 255; ++k; }
}

static int hexval(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 0 - 1;
}

// N bytes from 2N hex digits at S into O: 0, or -1
static int unhex(char *s, char *o, int n) {
    int k, a, b;
    k = 0;
    while (k < n) {
        if ((a = hexval(s[2 * k])) < 0 || (b = hexval(s[2 * k + 1])) < 0) return 0 - 1;
        o[k] = a * 16 + b;
        ++k;
    }
    return 0;
}

// the public key KEYID names, from /etc/pkg/keys/*.pub, into A (32 bytes): 0, or -1
static int find_key(char *keyid, char *a) {
    char dir[PATHW], n[256], path[PATHW], *b, *p, w[160];
    int k, pass;
    pass = 0;
    while (pass < 2) {
        if (pass == 0) at(dir, "/etc/pkg/keys"); else ustrcpy(dir, "/etc/pkg/keys");
        k = 0;
        while (ureaddir(dir, k, n) >= 0) {
            upathjoin(path, PATHW, dir, n);
            if ((b = slurp(path, 0))) {
                p = b;
                while (*p) {
                    if (word(&p, w, 160) && !ustrcmp(w, "ed25519") && word(&p, w, 160) && !ustrcmp(w, keyid)
                        && word(&p, w, 160) == 64 && unhex(w, a, 32) == 0) { free(b); return 0; }
                    p = next_line(p);
                }
                free(b);
            }
            ++k;
        }
        if (!root[0]) break;
        ++pass;
    }
    return 0 - 1;
}

// SIG (64 bytes, R then S) on the bytes of PATH (or the N bytes at MSG where
// PATH is 0) by the key A (32 bytes): 1 good, 0 bad, -1 S not below L, -2 A no
// point, -3 PATH unreadable. B: the accelerator, or 0 for the plain C
static int sig_ok(int b, char *sig, char *a, char *path, char *msg, int mn) {
    char h[64], hr[32], out[32], *buf;
    int fd, n, k;
    k = 31;
    while (k >= 0 && (sig[32 + k] & 255) == (ED_L[k] & 255)) --k;
    if (k < 0 || (sig[32 + k] & 255) > (ED_L[k] & 255)) return 0 - 1;
    s5_init();
    s5_add(b, sig, 32);
    s5_add(b, a, 32);
    if (path) {
        if ((fd = uopen(path, O_RD)) < 0) return 0 - 3;
        buf = malloc(CHUNK);
        while ((n = uread(fd, buf, CHUNK)) > 0) s5_add(b, buf, n);
        uclose(fd);
        free(buf);
    } else if (mn > 0) s5_add(b, msg, mn);
    s5_end(b, h);
    mod_l(h, hr);
    if (b) k = cx_ed25519_check(b, out, sig + 32, hr, a);
    else k = px_ed25519_check(out, sig + 32, hr, a);
    if (k < 0) return 0 - 2;
    return memcmp(out, sig, 32) ? 0 : 1;
}

// INDEX at PATH against SIGPATH: 1 good, 0 bad (said why)
static int sig_good(char *path, char *sigpath, char *repo) {
    char *s, *p, w[160], keyid[80], sig[64], a[32];
    int r;
    if (!(s = slurp(sigpath, 0))) { fail(repo, "has no INDEX.sig: an unsigned repository is refused", 0); return 0; }
    p = s;
    if (!word(&p, w, 160) || ustrcmp(w, "ed25519") || !word(&p, keyid, 80) || word(&p, w, 160) != 128 || unhex(w, sig, 64) < 0) {
        fail(repo, "INDEX.sig is not \"ed25519 KEYID SIGNATURE\"", 0); return 0;
    }
    if (find_key(keyid, a) < 0) { fail(repo, "is signed by a key /etc/pkg/keys has not: ", keyid); return 0; }
    r = sig_ok(cxb(), sig, a, path, 0, 0);
    if (r == 0 - 1) { fail(repo, "INDEX.sig is not a valid signature", 0); return 0; }
    if (r == 0 - 3) return 0;
    if (r != 1) {
        fail(repo, "INDEX's signature is wrong: the INDEX was changed, or not signed by that key", 0);
        return 0;
    }
    return 1;
}

// ---------------------------------------------------------------- selftest
//
// pkg selftest [FILE]: the checks pkg relies on, by the accelerator (where
// there is one) and by the plain C (plan-or1kpkg K0): RFC 8032's Ed25519
// tests 1-3, a changed message refused, SHA-256 and SHA-512 of "abc". With
// FILE: its SHA-256 timed both ways, and where FILE.sig is beside it and
// /etc/pkg/keys has its key, its signature checked and timed both ways.
// Lines "selftest: ...", then "selftest: N failed"; status 1 if any failed.

static char *ST_PUB[3] = {
    "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a",
    "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c",
    "fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025" };
static char *ST_SIG[3] = {
    "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b",
    "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00",
    "6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a" };
static char *ST_MSG[3] = { "", "72", "af82" };

static int st_failed;

static void st_line(char *what, char *how, int good) {
    uprintf("selftest: %s %s: %s\n", what, how, good ? "ok" : "FAILED");
    if (!good) ++st_failed;
}

// milliseconds since the start
static int st_ms() { long t[2]; if (uclock(1, t) < 0) return 0; return (int)(t[0] * 1000 + t[1] / 1000000); }

static int selftest(char *file) {
    char a[32], sig[64], msg[4], hex[65], h[64], *how, *s, *p, w[160], keyid[80], sigpath[PATHW];
    int pass, b, k, n, t0, ms, r;
    st_failed = 0;
    b = cx_find();
    uprintf("selftest: the crypto accelerators are %s\n", b ? "on" : "off or absent: the plain C only");
    pass = b ? 0 : 1;
    while (pass < 2) {
        px_force = pass;
        b = cxb();
        how = b ? "(accelerated)" : "(plain C)";
        k = 0;
        while (k < 3) {
            unhex(ST_PUB[k], a, 32); unhex(ST_SIG[k], sig, 64);
            n = ustrlen(ST_MSG[k]) / 2; unhex(ST_MSG[k], msg, n);
            ustrcpy(w, "rfc8032 test 1"); w[13] = '1' + k;
            st_line(w, how, sig_ok(b, sig, a, 0, msg, n) == 1);
            ++k;
        }
        // test 2's signature on test 3's message
        unhex(ST_PUB[1], a, 32); unhex(ST_SIG[1], sig, 64); unhex(ST_MSG[2], msg, 2);
        st_line("a changed message refused", how, sig_ok(b, sig, a, 0, msg, 2) == 0);
        sh_init(); sh_add("abc", 3); sh_end(hex);
        st_line("sha256 abc", how, !ustrcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
        s5_init(); s5_add(b, "abc", 3); s5_end(b, h);
        p = "0123456789abcdef";
        k = 0; while (k < 32) { hex[2 * k] = p[(h[k] >> 4) & 15]; hex[2 * k + 1] = p[h[k] & 15]; ++k; }
        hex[64] = 0;
        st_line("sha512 abc", how, !ustrcmp(hex, "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"));
        if (file) {
            t0 = st_ms(); n = sha_file(file, hex); ms = st_ms() - t0;
            if (n < 0) { uprintf("selftest: %s: cannot be read\n", file); ++st_failed; }
            else uprintf("selftest: sha256 of %s (%d bytes) %s: %d ms\n", file, n, how, ms);
            ustrcpy(sigpath, file); ustrcat(sigpath, ".sig");
            if ((s = slurp(sigpath, 0))) {
                p = s;
                if (word(&p, w, 160) && !ustrcmp(w, "ed25519") && word(&p, keyid, 80) && word(&p, w, 160) == 128
                    && unhex(w, sig, 64) == 0 && find_key(keyid, a) == 0) {
                    t0 = st_ms(); r = sig_ok(b, sig, a, file, 0, 0); ms = st_ms() - t0;
                    uprintf("selftest: the signature of %s %s: %s, %d ms\n", file, how, r == 1 ? "good" : "BAD", ms);
                    if (r != 1) ++st_failed;
                } else uprintf("selftest: %s: no key for it in /etc/pkg/keys, not checked\n", sigpath);
                free(s);
            }
        }
        ++pass;
    }
    px_force = 0;
    uprintf("selftest: %d failed\n", st_failed);
    return st_failed ? 1 : 0;
}

// ---------------------------------------------------------------- manifests

// KEY's value in a +PKG or INDEX stanza S into V (VN at most): its
// continuation lines joined by newlines. 1 if the key is there
static int field(char *s, char *key, char *v, int vn) {
    char *p;
    int kn, n;
    kn = ustrlen(key);
    v[0] = 0;
    p = s;
    while (*p) {
        if (!ustrncmp(p, key, kn) && p[kn] == ':') {
            p = p + kn + 1;
            if (*p == ' ') ++p;
            n = 0;
            while (1) {
                while (*p && *p != 10) { if (n < vn - 1) v[n++] = *p; ++p; }
                if (*p == 10 && p[1] == ' ') { if (n < vn - 1) v[n++] = 10; p = p + 2; continue; }
                break;
            }
            v[n] = 0;
            return 1;
        }
        p = next_line(p);
    }
    return 0;
}

// is WORD one of the space-separated words of LIST
static int in_list(char *list, char *w) {
    char x[128], *p;
    p = list;
    while (word(&p, x, 128)) if (!ustrcmp(x, w)) return 1;
    return 0;
}

// versions, part by part, numbers as numbers: <0, 0, >0
static int vercmp(char *a, char *b) {
    int x, y;
    while (*a || *b) {
        if (*a >= '0' && *a <= '9' && *b >= '0' && *b <= '9') {
            x = 0; while (*a >= '0' && *a <= '9') x = x * 10 + *a++ - '0';
            y = 0; while (*b >= '0' && *b <= '9') y = y * 10 + *b++ - '0';
            if (x != y) return x - y;
        } else {
            if (*a != *b) return (*a & 255) - (*b & 255);
            ++a; ++b;
        }
    }
    return 0;
}

// ---------------------------------------------------------------- repositories

static char *idx_st[MAXIDX];      // every stanza of every repository's INDEX
static int idx_repo[MAXIDX];
static int nidx;

static char *ca_file;             // --ca, else pkg.conf's ca FILE: the roots an https repository's certificate must lead to

// /etc/pkg.conf: "repo DIR|URL" lines, in order, and "ca FILE" (the roots
// for https://, in place of /etc/ssl/certs: a LAN repository with a CA of
// its own). --repo leaves its repo lines unread, and --ca its ca line
static int conf_read;
static void read_conf() {
    char path[PATHW], *b, *p, w[PATHW], c[PATHW];
    int fromroot, nrepo_given;
    if (conf_read) return;
    conf_read = 1;
    nrepo_given = nrepo;
    // a target with none of its own (a blank disk) has the running system's
    at(path, "/etc/pkg.conf");
    fromroot = 1;
    if (!(b = slurp(path, 0))) { fromroot = 0; if (!(b = slurp("/etc/pkg.conf", 0))) return; }
    p = b;
    while (*p) {
        if (word(&p, w, PATHW)) {
            if (!ustrcmp(w, "repo") && !nrepo_given && word(&p, w, PATHW) && nrepo < MAXREPO) repos[nrepo++] = dup(w);
            // the target's own file names its own CA: under ROOT, where it is there
            else if (!ustrcmp(w, "ca") && !ca_file && word(&p, w, PATHW)) ca_file = dup(fromroot && exists(at(c, w)) ? c : w);
        }
        p = next_line(p);
    }
}

// ---------------------------------------------------------------- HTTP

enum { HTTP_WAIT = 30000, DATE_FLOOR = 1795996800 };

// ---------------------------------------------------------------- HTTPS
//
// pkg has no TLS of its own: /bin/fetch (docs/c4ix-tls.md) gets an https://
// file. The certificate must lead to a root in /etc/ssl/certs, or in the
// ca FILE pkg.conf (or --ca) names. Each file is a connection and a
// handshake of its own, a fifth of a second with the accelerators, which
// pkg cannot do without anyway (the INDEX's Ed25519 signature). That
// signature is still required: TLS says which host answered, the
// signature whose packages they are. A machine with no date (or one before
// libtls's floor, TLS_DATE_FLOOR) skips the certificates' dates only, and
// is told so once. A /bin/fetch from before 2026-12-23 knows no -e (its
// reason in a file): asked again without it.
static int nodate_said;
static int fetch_has_e = 1;
// /bin/fetch with its stderr to /dev/null: with -e it writes the reason in a
// file, which pkg says itself (once, in its own words)
static int spawn_quiet(char *path, int ac, char **av) {
    int save, nul, pid;
    save = udup(2);
    nul = uopen("/dev/null", O_WR);
    if (save < 0 || nul < 0) {
        if (save >= 0) uclose(save);
        if (nul >= 0) uclose(nul);
        return spawn(path, ac, av);
    }
    udup2(nul, 2); uclose(nul);
    pid = spawn(path, ac, av);
    udup2(save, 2); uclose(save);
    return pid;
}
static int https_get(char *url, char *out) {
    char tmp[PATHW], why[PATHW], more[320], *av[20], *w, *e;
    int ac, pid, st;
    long t[2];
    int nodate, n;
    if (!exists("/bin/fetch"))
        return fail(url, "needs /bin/fetch, which this system has not: upgrade base first from the CD or an http:// repository", 0);
    nodate = uclock(0, t) < 0 || t[0] < DATE_FLOOR;
    if (nodate && !nodate_said) {
        nodate_said = 1;
        if (!progress) ufprintf(STDERR, "%s: this machine has no date (sntp -s sets it): https certificates' dates are not checked, the rest of them is, and the INDEX's signature\n", me);
    }
    ustpcpy(ustpcpy(tmp, out), ".part");
    ustpcpy(ustpcpy(why, out), ".why");
    while (1) {
        ac = 0;
        av[ac++] = "fetch"; av[ac++] = "-q"; av[ac++] = "-t"; av[ac++] = "30";
        if (fetch_has_e) { av[ac++] = "-e"; av[ac++] = why; }
        av[ac++] = "-o"; av[ac++] = tmp;
        if (ca_file) { av[ac++] = "--ca"; av[ac++] = ca_file; }
        if (nodate) av[ac++] = "-T";
        av[ac++] = url; av[ac] = 0;
        uunlink(why);
        if ((pid = fetch_has_e ? spawn_quiet("/bin/fetch", ac, av) : spawn("/bin/fetch", ac, av)) < 0) return fail(url, "cannot be fetched: /bin/fetch did not start", 0);
        st = uwait(pid);
        if (st == 4 && fetch_has_e) { fetch_has_e = 0; continue; }    // an older fetch
        break;
    }
    if (st) {
        uunlink(tmp);
        // fetch's reason (its one line), after ": "
        more[0] = 0;
        if (fetch_has_e && (w = slurp(why, 0))) {
            e = w; while (*e && *e != 10) ++e; *e = 0;
            n = ustrlen(w); if (n > 300) w[300] = 0;
            if (*w) ustpcpy(ustpcpy(more, ": "), w);
            free(w);
        }
        uunlink(why);
        if (st == 3) return fail(url, "its certificate was refused", more);
        if (st == 2) return fail(url, "the server says no", more);
        if (st == 1) return fail(url, "could not be fetched", more);
        return fail(url, "could not be fetched by /bin/fetch", more);
    }
    uunlink(why);
    uunlink(out);
    if (urename(tmp, out) < 0) { uunlink(tmp); return fail(out, "cannot be written", 0); }
    return 0;
}

// URL (http://HOST[:PORT]/PATH) into the file OUT: 0, or -1 and said why.
// An answer that sends it to https:// (a server that has moved to https)
// is followed there, by https_get; any other redirect is a failure, as before
static int redirect_said;
static int http_get(char *url, char *out) {
    char host[256], req[PATHW + 300], *p, *q, *buf, tmp[PATHW], loc[PATHW];
    int port, ip, fd, n, k, got, fo, code, head;
    long pl[3];
    if (ustrncmp(url, "http://", 7)) return fail(url, "is not an http:// address", 0);
    p = url + 7;
    k = 0;
    while (*p && *p != '/' && *p != ':' && k < 255) host[k++] = *p++;
    host[k] = 0;
    port = 80;
    if (*p == ':') { ++p; port = uatoi(p); while (*p >= '0' && *p <= '9') ++p; }
    if (!*p) p = "/";
    if (!(ip = uresolve(host))) return fail(host, "unknown host", 0);
    if ((fd = usocket(SOCK_TCP)) < 0) return fail(host, "no network", 0);
    if (uconnect(fd, ip, port) < 0) { uclose(fd); return fail(url, "cannot connect", 0); }
    // GET PATH HTTP/1.0, Host:, Connection: close -- each line ends CR LF
    q = ustpcpy(req, "GET ");
    q = ustpcpy(q, p);
    q = ustpcpy(q, " HTTP/1.0"); *q++ = 13; *q++ = 10;
    q = ustpcpy(q, "Host: "); q = ustpcpy(q, host); *q++ = 13; *q++ = 10;
    q = ustpcpy(q, "User-Agent: c4ix-pkg"); *q++ = 13; *q++ = 10;
    q = ustpcpy(q, "Connection: close"); *q++ = 13; *q++ = 10; *q++ = 13; *q++ = 10;
    if (write(fd, req, q - req) != q - req) { uclose(fd); return fail(url, "the connection broke", 0); }
    ustpcpy(ustpcpy(tmp, out), ".part");
    if ((fo = uopen(tmp, O_WR | O_CREATE | O_TRUNCATE)) < 0) { uclose(fd); return fail(tmp, "cannot be written", 0); }
    buf = malloc(CHUNK + 1);
    head = 1; got = 0; code = 0;
    while (1) {
        // nothing for HTTP_WAIT ms: the server is gone
        pl[0] = fd; pl[1] = 1; pl[2] = 0;
        if (upoll(pl, 1, HTTP_WAIT) <= 0) { code = -1; break; }
        n = uread(fd, buf + got, CHUNK - got);
        if (n <= 0) break;
        got = got + n;
        if (head) {
            // the header ends at a blank line (CR LF CR LF)
            k = 0;
            while (k + 3 < got && !(buf[k] == 13 && buf[k + 1] == 10 && buf[k + 2] == 13 && buf[k + 3] == 10)) ++k;
            if (k + 3 >= got) { if (got >= CHUNK) { code = -2; break; } continue; }
            buf[k] = 0;
            p = buf;
            while (*p && *p != ' ') ++p;
            code = uatoi(p);
            head = 0;
            k = k + 4;
            if (code != 200) break;
            if (got > k && write(fo, buf + k, got - k) != got - k) { code = -3; break; }
            got = 0;
            continue;
        }
        if (write(fo, buf, got) != got) { code = -3; break; }
        got = 0;
    }
    uclose(fd);
    uclose(fo);
    // a redirect (301 302 307 308) to https://: its Location, the head's
    // line (buf ends the head with a 0 where it was read whole)
    loc[0] = 0;
    if (code == 301 || code == 302 || code == 307 || code == 308) {
        p = buf;
        q = "location:";
        while (*p) {
            k = 0;
            if (*p == 10) while (k < 9 && p[1 + k] && utolower(p[1 + k]) == q[k]) ++k;
            if (k == 9) {
                p = p + 10; while (*p == ' ') ++p;
                k = 0; while (*p && *p != 13 && *p != 10 && k < PATHW - 1) loc[k++] = *p++;
                loc[k] = 0;
                break;
            }
            ++p;
        }
    }
    free(buf);
    if (code != 200 && !ustrncmp(loc, "https://", 8)) {
        uunlink(tmp);
        if (!progress && !redirect_said) ufprintf(STDERR, "%s: %s sends pkg to %s: an https:// line in /etc/pkg.conf goes there at once\n", me, url, loc);
        redirect_said = 1;
        return https_get(loc, out);
    }
    if (code != 200) {
        uunlink(tmp);
        if (code == -1) return fail(url, "no answer", 0);
        if (code < 0) return fail(url, "could not be read", 0);
        uitoa(code, host);
        return fail(url, "the server says ", host);
    }
    uunlink(out);
    if (urename(tmp, out) < 0) { uunlink(tmp); return fail(out, "cannot be written", 0); }
    return 0;
}

// a repository over the network, http:// or https:// (its INDEX must be signed)
static int is_https(char *r) { return !ustrncmp(r, "https://", 8); }
static int is_http(char *r) { return !ustrncmp(r, "http://", 7) || is_https(r); }

// c4pc's boot disc at /mnt/c4pc, as c4si finds it (c4si.c boot_disc):
// there already, or the CD whose label is C4PC (N:.c4pc-drive) mounted now
// (drives 1 to 9 each looked at: the count is a device register, which a
// task under the MMU may not read, and a drive that is not there has no
// N:.c4pc-drive)
static int boot_disc() {
    char name[24], *av[4], *t, *p;
    int k, id;
    if (exists("/mnt/c4pc/boot")) return 1;
    t = malloc(4096);
    k = 1;
    while (k < 10) {
        name[0] = '0' + k; name[1] = ':'; ustrcpy(name + 2, ".c4pc-drive");
        if (uslurp(name, t, 4096) >= 0) {
            p = t;
            while (*p) {
                if (!ustrncmp(p, "label C4PC", 10) && (p[10] == 10 || !p[10])) {
                    name[0] = '0' + k; name[1] = 0;
                    av[0] = "mount"; av[1] = name; av[2] = "/mnt/c4pc"; av[3] = 0;
                    free(t);
                    if ((id = spawn("/bin/mount", 3, av)) < 0 || uwait(id) != 0) return 0;
                    return exists("/mnt/c4pc/boot");
                }
                p = next_line(p);
            }
        }
        ++k;
    }
    free(t);
    return 0;
}

// where fetched files go, into O: a user's cache (user_mode), else D under
// ROOT, made: O, or 0 where a user has no HOME to keep one in
static char *fetch_dir(char *o, char *d) {
    if (user_mode) { if (!user_cache[0]) return 0; ustrcpy(o, user_cache); }
    else at(o, d);
    arc_mkdirs(o);
    return o;
}

// repository R's file REL (INDEX, ix32/NAME.pkg) as a path here, into OUT:
// a directory's own, or fetched (INDEX into /var/lib/pkg/index, a package
// into /var/cache/pkg, under ROOT; a user's both into ~/.cache/pkg): 0, or -1
static int fetch(int r, char *rel, char *o) {
    char url[PATHW], d[PATHW], n[64], *b, *nocache;
    nocache = "cannot be fetched by you: there is no HOME to keep a copy in (~/.cache/pkg)";
    if (!is_http(repos[r])) {
        upathjoin(o, PATHW, repos[r], rel);
        // the CD's packages (/etc/pkg.conf's repo /mnt/c4pc/pkgs): mounted first
        if (!exists(o) && !ustrncmp(repos[r], "/mnt/c4pc", 9)) boot_disc();
        return 0;
    }
    upathjoin(url, PATHW, repos[r], rel);
    if (!ustrncmp(rel, "sets/", 5)) {
        // sets/LIST, sets/SET/INDEX(.sig): /var/lib/pkg/index/R.sets.SET.INDEX
        if (!fetch_dir(d, "/var/lib/pkg/index")) return fail(url, nocache, 0);
        uitoa(r, n);
        b = ustpcpy(ustpcpy(ustpcpy(ustpcpy(o, d), "/"), n), ".");
        while (*rel && b < o + PATHW - 1) { *b++ = *rel == '/' ? '.' : *rel; ++rel; }
        *b = 0;
    } else if (!ustrncmp(rel, "INDEX", 5)) {
        // INDEX and INDEX.sig, repository R's: /var/lib/pkg/index/INDEX.R(.sig)
        if (!fetch_dir(d, "/var/lib/pkg/index")) return fail(url, nocache, 0);
        uitoa(r, n);
        ustpcpy(ustpcpy(ustpcpy(ustpcpy(o, d), "/INDEX."), n), rel + 5);
    } else {
        if (!fetch_dir(d, "/var/cache/pkg")) return fail(url, nocache, 0);
        b = rel + ustrlen(rel);
        while (b > rel && b[-1] != '/') --b;
        upathjoin(o, PATHW, d, b);
    }
    return is_https(url) ? https_get(url, o) : http_get(url, o);
}

// ---------------------------------------------------------------- serials

// An INDEX made since 2026-12-24 begins "serial: STAMP" (UTC,
// 20261224T013000Z: mkpkg.py, the time of the commit it was made from),
// inside the bytes its INDEX.sig signs. pkg keeps the highest it has taken
// from each network repository (http:// or https://) in /usr/lib/pkg/serials,
// a line "STAMP URL" each
// (under ROOT; not /var, which is in the RAM), and refuses an INDEX whose
// serial is lower: one somebody between the machine and the repository saw
// once and replays, or a mirror that is behind, cannot take the machine back
// to older packages. Going back is for pkg revert, which asks for an old set
// by name (plan-pkghistory.md H3). An INDEX with no serial (made before; a
// CD's from before) is taken from a repository that has none kept, and
// changes nothing; from one that has, it is refused: the sets made before
// serials are signed too, and would otherwise be a replay with no serial to
// catch. A directory's (the CD, a disk) is never compared.
enum { SERIALW = 16 };
static int may_keep;              // root, or -R: the serials file may be written (main)

// is S a serial: YYYYMMDDTHHMMSSZ, and nothing after
static int is_serial(char *s) {
    int k;
    k = 0;
    while (k < SERIALW) {
        if (k == 8) { if (s[k] != 'T') return 0; }
        else if (k == 15) { if (s[k] != 'Z') return 0; }
        else if (s[k] < '0' || s[k] > '9') return 0;
        ++k;
    }
    return !s[k];
}

static char *serials_path(char *o) { return at(o, "/usr/lib/pkg/serials"); }

// the serial kept for repository URL into SEEN, "" for none
static void serial_seen(char *url, char *seen) {
    char path[PATHW], w[PATHW], s[32], *b, *p, *q;
    seen[0] = 0;
    if (!(b = slurp(serials_path(path), 0))) return;
    p = b;
    while (*p) {
        q = p;
        if (word(&q, s, 32) == SERIALW && is_serial(s) && word(&q, w, PATHW) && !ustrcmp(w, url)) ustrcpy(seen, s);
        p = next_line(p);
    }
    free(b);
}

// SERIAL kept for URL, in place of the one before
static void serial_keep(char *url, char *serial) {
    char path[PATHW], d[PATHW], w[PATHW], s[32], *b, *p, *q, *nx, *o, *t;
    int n, k;
    n = 0;
    b = slurp(serials_path(path), &n);
    o = malloc(n + ustrlen(url) + 64);
    t = o;
    if (b) {
        p = b;
        while (*p) {
            q = p;
            word(&q, s, 32);
            word(&q, w, PATHW);
            nx = next_line(p);
            if (ustrcmp(w, url) && nx > p) {
                k = nx - p;
                memcpy(t, p, k);
                t = t + k;
                if (t[-1] != 10) { t[0] = 10; t = t + 1; }
            }
            p = nx;
        }
        free(b);
    }
    t = ustpcpy(ustpcpy(ustpcpy(ustpcpy(t, serial), " "), url), "\n");
    arc_mkdirs(at(d, "/usr/lib/pkg"));
    if (put_file(path, o, t - o) < 0 && !progress) ufprintf(STDERR, "%s: %s: cannot keep its INDEX's serial in %s\n", me, url, path);
    free(o);
}

// repository R's INDEX, whose serial is SERIAL: 0 taken (and kept, where
// higher), -1 refused (said why)
static int serial_ok(int r, char *serial) {
    char seen[32], msg[128];
    if (!is_serial(serial)) return fail(repos[r], "its INDEX's serial is not a time YYYYMMDDTHHMMSSZ: ", serial);
    serial_seen(repos[r], seen);
    if (seen[0] && ustrcmp(serial, seen) < 0) {
        ustpcpy(ustpcpy(ustpcpy(ustpcpy(ustpcpy(msg, "("), serial), " < "), seen), "): a replay, or a mirror behind");
        return fail(repos[r], "its INDEX is older than one seen before ", msg);
    }
    if (may_keep && (!seen[0] || ustrcmp(serial, seen) > 0)) serial_keep(repos[r], serial);
    return 0;
}

// repository R's INDEX has no serial: 0 taken (nothing kept for R), -1
// refused (one was: said why)
static int serial_none_ok(int r) {
    char seen[32], msg[128];
    serial_seen(repos[r], seen);
    if (!seen[0]) return 0;
    ustpcpy(ustpcpy(msg, seen), " was seen before: a replay, or a mirror behind");
    return fail(repos[r], "its INDEX has no serial, but one from ", msg);
}

static char idx_serial[32];       // the serial of the INDEX index_from read last, "" for none

// ---------------------------------------------------------------- kept copies
//
// A network repository's INDEX stays where it was fetched to (plan-pkggui
// P1): root's in /var/lib/pkg/index (under ROOT), a user's in ~/.cache/pkg,
// INDEX.R and INDEX.R.sig, R the repository's place in pkg.conf, with
// INDEX.R.url saying which repository that was, written once the INDEX was
// taken (its signature and serial good). A command that changes nothing
// (reading) takes one where the repository does not answer; a user's pkg
// where the newer kept copy is under a day old (pkg update fetches anyway);
// -C always, and nothing is fetched. Of root's and the user's copy, the one
// with the higher serial. Each is checked as a fetched one is: its
// signature, and its serial against those kept.
enum { KEPT_FRESH = 86400 };
static char kept_state[MAXREPO][12];   // fetched; kept (fresh, or -C); old (the repository did not answer); dir; none
static char kept_serial[MAXREPO][32];  // its INDEX's serial, "" none
static int kept_age[MAXREPO];          // seconds since it was fetched; -1 not known
static char kept_why[MAXREPO][320];    // why the repository was not used: what it answered

// the first line's serial of the file at PATH into S (32), "" for none
static void file_serial(char *path, char *s) {
    char *b, *p;
    int k;
    s[0] = 0;
    if (!(b = slurp(path, 0))) return;
    if (!ustrncmp(b, "serial:", 7)) {
        p = b + 7;
        if (*p == ' ') ++p;
        k = 0;
        while (*p && *p != 10 && k < 31) s[k++] = *p++;
        s[k] = 0;
    }
    free(b);
}

// seconds since PATH was written: -1 where its time or the clock is not known
static int file_age(char *path) {
    long st[ST_WORDS], t[2];
    if (ustat2(path, st, ST_WORDS) < 0 || !st[ST_WTIME]) return 0 - 1;
    if (uclock(0, t) < 0 || t[0] < DATE_FLOOR) return 0 - 1;
    return t[0] > st[ST_WTIME] ? t[0] - st[ST_WTIME] : 0;
}

// the kept copy of repository R's INDEX in DIR: its paths into IX, SIG and
// URL (the .url's): 1 if it is R's (INDEX, .sig and .url there, the url R's)
static int kept_in(char *dir, int r, char *ix, char *sig, char *url) {
    char n[16], *u, *e;
    int ok;
    uitoa(r, n);
    ustpcpy(ustpcpy(ustpcpy(ix, dir), "/INDEX."), n);
    ustpcpy(ustpcpy(sig, ix), ".sig");
    ustpcpy(ustpcpy(url, ix), ".url");
    if (!(u = slurp(url, 0))) return 0;
    e = u; while (*e && *e != 10) ++e; *e = 0;
    ok = !ustrcmp(u, repos[r]) && exists(ix) && exists(sig);
    free(u);
    return ok;
}

// the better kept copy of repository R's INDEX: its paths into IX and SIG;
// its age (-1 not known), or -2 where there is none
static int kept_best(int r, char *ix, char *sig) {
    char d[PATHW], i2[PATHW], s2[PATHW], u2[PATHW], ser[32], best[32];
    int pass, found, age;
    found = 0;
    age = 0 - 2;
    pass = 0;
    while (pass < 2) {
        if (pass == 0) at(d, "/var/lib/pkg/index");
        else if (user_mode && user_cache[0]) ustrcpy(d, user_cache);
        else break;
        if (kept_in(d, r, i2, s2, u2)) {
            file_serial(i2, ser);
            if (!found || ustrcmp(ser, best) > 0) {
                found = 1;
                ustrcpy(best, ser);
                ustrcpy(ix, i2);
                ustrcpy(sig, s2);
                age = file_age(i2);
            }
        }
        ++pass;
    }
    return age;
}

// repository R's INDEX, or REL there (sets/SET/INDEX: pkg revert's), its
// stanzas added: 0, or -1 having said why not. SERIALS: held against the
// serials kept (an INDEX asked for by name, a set's, is not)
static int index_from(int r, char *rel, int serials) {
    char path[PATHW], sig[PATHW], rs[PATHW], u[PATHW], ow[320], *b, *p, *s;
    int k, net, main_ix, kept, fell, oh, age, got;
    idx_serial[0] = 0;
    ustpcpy(ustpcpy(rs, rel), ".sig");
    main_ix = !ustrcmp(rel, "INDEX");
    net = is_http(repos[r]) && main_ix;
    kept = 0;
    age = 0 - 2;
    if (main_ix) { ustrcpy(kept_state[r], "none"); kept_serial[r][0] = 0; kept_age[r] = 0 - 1; kept_why[r][0] = 0; }
    if (net) {
        age = kept_best(r, path, sig);
        kept_age[r] = age < 0 ? 0 - 1 : age;
        if (cached_only || (user_mode && reading && !refresh && age >= 0 && age < KEPT_FRESH)) {
            if (age < 0 - 1) {
                ustrcpy(kept_why[r], "no copy of its INDEX is kept here");
                return fail(repos[r], "has no kept copy of its INDEX", cached_only ? " (-C fetches nothing: pkg update, or without -C)" : 0);
            }
            kept = 1;
            ustrcpy(kept_state[r], "kept");
        }
    }
    if (!kept) {
        // a kept copy may stand in: the repository's failure is held, for a line
        fell = net && reading && age > 0 - 2;
        oh = hush;
        if (fell) { ustrcpy(ow, hush_why); hush = 1; hush_why[0] = 0; }
        got = fetch(r, rel, path) == 0 && exists(path);
        k = got ? 1 : 0;
        // the kept copy's url goes until this one is taken
        if (got && net) { ustpcpy(ustpcpy(u, path), ".url"); uunlink(u); }
        // its signature (INDEX.sig): an HTTP repository's must be there and
        // good; a directory's (the CD, a disk) is checked where it has one
        upathjoin(sig, PATHW, repos[r], rs);
        if (k && is_http(repos[r])) {
            if (fetch(r, rs, sig) < 0) k = fail(repos[r], "has no INDEX.sig: an unsigned repository is refused", 0) + 1;   // fail says -1: refused
            else k = sig_good(path, sig, repos[r]);
        } else if (k && exists(sig)) k = sig_good(path, sig, repos[r]);
        if (fell) {
            if (main_ix) ustrcpy(kept_why[r], hush_why[0] ? hush_why : "no INDEX");
            hush = oh;
            ustrcpy(hush_why, ow);
        }
        // the repository did not answer, or not as it should: the kept copy
        // (gone where the INDEX fetched over it was refused)
        if (!k && fell && kept_best(r, path, sig) > 0 - 2) {
            kept = 1;
            ustrcpy(kept_state[r], "old");
            if (!progress && !hush) ufprintf(STDERR, "%s: %s: %s: its INDEX as it was kept, from before\n", me, repos[r], kept_why[r]);
        } else if (!k) {
            // held above, and no copy to stand in after all: said now
            if (fell) fail(repos[r], kept_why[r], 0);
            // the boot disk's own (/usr/share/pkgs: the page's, cli.js's) is
            // empty on a disk made without it, c4pc's and an installed one's:
            // no repository there, and nothing to say
            else if (!got && !progress && !hush && ustrcmp(repos[r], "/usr/share/pkgs")) ufprintf(STDERR, "%s: no %s from %s\n", me, rel, repos[r]);
            if (net && !kept_why[r][0]) ustrcpy(kept_why[r], got ? "its INDEX was refused" : "did not answer");
            return 0 - 1;
        } else if (main_ix) { ustrcpy(kept_state[r], net ? "fetched" : "dir"); kept_age[r] = net ? 0 : 0 - 1; }
    }
    if (kept && !sig_good(path, sig, repos[r])) return 0 - 1;
    if (!(b = slurp(path, 0))) return fail(path, "cannot be read", 0);
    if (!is_http(repos[r]) && !exists(sig) && !progress)
        ufprintf(STDERR, "%s: %s is not signed (no INDEX.sig): taken as it is, being a directory here\n", me, repos[r]);
    p = b;
    // its serial, the first line (serials, above): a network repository's
    // may not be lower than one taken from there before
    if (!ustrncmp(p, "serial:", 7)) {
        s = p + 7;
        if (*s == ' ') ++s;
        k = 0;
        while (*s && *s != 10 && k < 31) idx_serial[k++] = *s++;
        idx_serial[k] = 0;
        p = next_line(p);
        if (serials && is_http(repos[r]) && serial_ok(r, idx_serial) < 0) { free(b); return 0 - 1; }
    } else if (serials && is_http(repos[r]) && serial_none_ok(r) < 0) { free(b); return 0 - 1; }
    if (main_ix) ustrcpy(kept_serial[r], idx_serial);
    // fetched and taken: kept, its url said
    if (net && !kept) {
        ustpcpy(ustpcpy(u, path), ".url");
        ustpcpy(ustpcpy(rs, repos[r]), "\n");
        put_file(u, rs, ustrlen(rs));
    }
    while (*p && nidx < MAXIDX) {
        s = p;
        // a stanza ends at a blank line
        while (*p && !(*p == 10 && p[1] == 10)) ++p;
        if (*p) { p[1] = 0; p = p + 2; }
        if (*s) { idx_st[nidx] = s; idx_repo[nidx] = r; ++nidx; }
    }
    return 0;
}

static void read_index() {
    int r;
    read_conf();
    if (nidx) return;
    // a network repository after one that answered (the CD's, a disk's)
    // that does not answer itself: one line, not three -- a machine with no
    // network has the CD's packages and is not told off for it every time
    r = 0;
    while (r < nrepo) {
        hush = is_http(repos[r]) && nidx > 0;
        hush_why[0] = 0;
        if (index_from(r, "INDEX", 1) < 0 && hush && !progress)
            ufprintf(STDERR, "%s: %s: %s (the other repositories' packages only)\n", me, repos[r], hush_why[0] ? hush_why : "no INDEX");
        hush = 0;
        ++r;
    }
}

// ---------------------------------------------------------------- holds

// After pkg revert SET, /usr/lib/pkg/held (under ROOT; not /var, which is in
// the RAM) says "SET REPO" on its first line, then a name a line: every
// installed package SET has, put back to SET's version or at it already
// (plan-pkghistory.md, decision 3: otherwise the next upgrade undoes the
// revert by accident). pkg upgrade passes them over, and says so once; pkg
// install of one is refused, and base is not brought forward for another
// (base_first). pkg revert --undo, or pkg upgrade -f, lifts the hold.
static char *held_b;              // the file, read once; 0: nothing held
static int held_read, held_said, held_off;
static char *held_path(char *o) { return at(o, "/usr/lib/pkg/held"); }
static char *holds() {
    char path[PATHW];
    if (held_off) return 0;
    if (!held_read) { held_read = 1; held_b = slurp(held_path(path), 0); }
    return held_b;
}

// the set things are held at, into O (128 at least): "" for none
static char *held_set(char *o) {
    char *p;
    o[0] = 0;
    if ((p = holds())) word(&p, o, 128);
    return o;
}

static int is_held(char *name) {
    char w[256], *p, *q;
    if (!(p = holds())) return 0;
    p = next_line(p);
    while (*p) {
        q = p;
        if (word(&q, w, 256) && !ustrcmp(w, name)) return 1;
        p = next_line(p);
    }
    return 0;
}

// that held packages are passed over: once a run
static void held_note() {
    char set[PATHW];
    if (held_said || progress) return;
    held_said = 1;
    uprintf("%s: the packages pkg revert put back are held at %s: pkg revert --undo (or pkg upgrade -f) brings them forward\n", me, held_set(set));
}

// the hold lifted (DRY: only for this run): 1 if there was one
static int held_lift(int dry) {
    char path[PATHW], set[PATHW];
    if (!holds()) return 0;
    held_set(set);
    if (!dry) {
        if (uunlink(held_path(path)) < 0) { fail(path, "cannot be removed: the hold stays", 0); return 0; }
        if (!progress) uprintf("%s: the hold at %s lifted\n", me, set);
    }
    held_off = 1;
    return 1;
}

// NAME is held: refused (pkg install), said why
static int held_refuse(char *name) {
    char set[PATHW], msg[LINEW];
    ustpcpy(ustpcpy(ustpcpy(msg, "is held at "), held_set(set)), " by pkg revert: pkg revert --undo first");
    return fail(name, msg, " (-f to install it anyway)");
}

// the newest stanza named NAME, or else of a package at ARCH (or all) that
// provides NAME (doom: doom-32 on the 32-bit system): its index, or -1
static int find(char *name, char *arch) {
    char v[256], best_v[256], a[16];
    int k, best;
    read_index();
    best = 0 - 1;
    k = 0;
    while (k < nidx) {
        field(idx_st[k], "name", v, 256);
        field(idx_st[k], "arch", a, 16);
        // a name is one package (doom-32, vi-64, doom-shareware), whatever its arch
        if (!ustrcmp(v, name)) {
            field(idx_st[k], "version", v, 256);
            if (best < 0 || vercmp(v, best_v) > 0) { best = k; ustrcpy(best_v, v); }
        }
        ++k;
    }
    if (best >= 0) return best;
    k = 0;
    while (k < nidx) {
        field(idx_st[k], "provides", v, 256);
        field(idx_st[k], "arch", a, 16);
        if (in_list(v, name) && (!ustrcmp(a, arch) || !ustrcmp(a, "all"))) return k;
        ++k;
    }
    return 0 - 1;
}

// ---------------------------------------------------------------- what is installed

static char *db(char *o, char *name, char *ext) {
    char p[PATHW];
    ustpcpy(ustpcpy(ustpcpy(ustpcpy(ustpcpy(p, recdir), "/"), name), "."), ext);
    return at(o, p);
}

// the installed package NAME's +PKG, or 0
static char *installed(char *name) {
    char path[PATHW];
    return slurp(db(path, name, "pkg"), 0);
}

// every installed package's name, into NAMES: how many
static int installed_all(char **names) {
    char dir[PATHW], n[256];
    int k, r, len;
    at(dir, recdir);
    k = r = 0;
    while (r < MAXPKG && ureaddir(dir, k, n) >= 0) {
        len = ustrlen(n);
        if (len > 4 && !ustrcmp(n + len - 4, ".pkg")) { n[len - 4] = 0; names[r++] = dup(n); }
        ++k;
    }
    return r;
}

// is NAME installed, or something that provides it
// A system booted from a disk that is not installed -- the libjs page,
// cli.js, c4pc from its CD -- has no records, but its disk is made of the
// system's packages: c4ix-provides.txt on the boot drive names them, a name
// a line (build-images.sh, disk64.sh). Each counts as installed when
// something depends on it, so that `pkg install build` there installs
// build, and not base and the kernel over the running system. Not with -R:
// that is another system's. An installed system has no such file.
static char *prov;
static int prov_read;
static int provided(char *name) {
    char *p, w[256];
    if (root[0]) return 0;
    if (!prov_read) { prov_read = 1; prov = slurp("c4ix-provides.txt", 0); }
    p = prov;
    while (p && *p) {
        if (word(&p, w, 256) && !ustrcmp(w, name)) return 1;
        p = next_line(p);
    }
    return 0;
}

static int have(char *name) {
    char *names[MAXPKG], *s, v[256];
    int n, k;
    if ((s = installed(name))) { free(s); return 1; }
    if (provided(name)) return 1;
    n = installed_all(names);
    k = 0;
    while (k < n) {
        if ((s = installed(names[k]))) {
            field(s, "provides", v, 256);
            free(s);
            if (in_list(v, name)) return 1;
        }
        ++k;
    }
    return 0;
}

// ---------------------------------------------------------------- reading a package

// a tar stream, fed a piece at a time by arc_gunzip_file
static char th[512];
static int th_n, t_left, t_pad, t_meta_done, t_stop, t_bad;
static char t_name[PATHW];
static int t_size;
// a member's whole name, past ustar's 100 (and 155) bytes: from a GNU 'L'
// member or a pax 'x' header's path= before it (plan-longnames M5), for
// the next member; T_LTYPE the 'L', 'x' or 'g' being read
static char t_lname[PATHW];
static int t_ltype;
// the first four members, kept
static char *m_pkg, *m_files, *m_links, *m_apps;
static char *m_cur; static int m_cur_n;
// extracting: on (pass two), the file being written
static int x_on, x_fd, x_size;
static int x_suid;                  // the file's setuid and setgid bits (its tar header's)
static char x_path[PATHW];
static int kb_done, kb_total, bytes_done;   // KB_DONE is BYTES_DONE's whole KB: never past KB_TOTAL, each package's KB rounded up
static char *x_name;

// +FILES as a table: path -> size and SHA-256, hashed for lookups
static char **f_path; static int *f_size; static char **f_sha; static int *f_seen;
static int f_n, f_cap;
static int *f_hash; static int f_hcap;

static int hash(char *s) {
    int h;
    h = 5381;
    while (*s) h = ((h << 5) + h + (*s++ & 255)) & 0x7fffffff;
    return h;
}

static int f_find(char *path) {
    int h;
    if (!f_hcap) return 0 - 1;
    h = hash(path) & (f_hcap - 1);
    while (f_hash[h] >= 0) {
        if (!ustrcmp(f_path[f_hash[h]], path)) return f_hash[h];
        h = (h + 1) & (f_hcap - 1);
    }
    return 0 - 1;
}

// P, a path under /lib/, as /lib32/'s, in place (PATHW)
static void lib32_path(char *p) {
    char t[PATHW];
    ustrcpy(t, p + 4);
    ustpcpy(ustpcpy(p, "/lib32"), t);
}
// +FILES or +LINKS with each word that is a path under /lib/ made /lib32/'s:
// a new block (the old one is the archive reader's)
static char *lib32_text(char *text) {
    char *o, *q, *p;
    int n;
    n = 0;
    p = text;
    while (*p) { if (ustarts(p, "/lib/")) ++n; ++p; }
    if (!(o = malloc(ustrlen(text) + 2 * n + 1))) return text;
    q = o;
    p = text;
    while (*p) {
        // a word's start: the line's, or after a space or a tab
        if (ustarts(p, "/lib/") && (p == text || p[-1] == '\n' || p[-1] == ' ' || p[-1] == '\t')) { q = ustpcpy(q, "/lib32/"); p = p + 5; continue; }
        *q++ = *p++;
    }
    *q = 0;
    return o;
}

static void files_table(char *text) {
    char *p, w[PATHW], u[PATHW];
    int n, k, h;
    n = 0;
    p = text;
    while (*p) { ++n; p = next_line(p); }
    f_n = 0;
    f_path = (char **)malloc((n + 1) * sizeof(char *));
    f_sha = (char **)malloc((n + 1) * sizeof(char *));
    f_size = (int *)malloc((n + 1) * sizeof(int));
    f_seen = (int *)malloc((n + 1) * sizeof(int));
    f_hcap = 16;
    while (f_hcap < 2 * n + 2) f_hcap = f_hcap * 2;
    f_hash = (int *)malloc(f_hcap * sizeof(int));
    k = 0;
    while (k < f_hcap) f_hash[k++] = 0 - 1;
    p = text;
    while (*p) {
        if (word(&p, w, PATHW)) {
            unesc(u, w, PATHW);
            f_path[f_n] = dup(u);
            word(&p, w, PATHW); f_size[f_n] = uatoi(w);
            word(&p, w, PATHW); f_sha[f_n] = dup(w);
            f_seen[f_n] = 0;
            h = hash(u) & (f_hcap - 1);
            while (f_hash[h] >= 0) h = (h + 1) & (f_hcap - 1);
            f_hash[h] = f_n;
            ++f_n;
        }
        p = next_line(p);
    }
}

static int octal(char *p, int n) {
    int v;
    v = 0;
    while (n-- > 0 && *p == ' ') ++p;
    while (n-- >= 0 && *p >= '0' && *p <= '7') v = v * 8 + *p++ - '0';
    return v;
}

static char x_head[4];                // the file's first bytes: is it a program
static int x_wr;                      // what the write that failed gave
static int x_hn;

// a long name's member read (T_LTYPE's, N bytes at P) into t_lname: 0, or
// -1 where it will not parse or is longer than pkg's paths (PATHW, less
// room for ROOT and .pkgnew). A pax header's other records, and a global
// header, are passed over. (Not libarc's: pkg runs on an older libarc)
static int long_take(char *p, int n) {
    int at, l, k, v, e;
    if (t_ltype == 'g') return 0;
    if (t_ltype == 'L') {
        k = 0; while (k < n && p[k]) ++k;
        if (!k || k >= PATHW - 64) return 0 - 1;
        memcpy(t_lname, p, k); t_lname[k] = 0;
        return 0;
    }
    at = 0;
    while (at < n && p[at]) {
        l = 0; k = at;
        while (k < n && p[k] >= '0' && p[k] <= '9') { l = l * 10 + (p[k] - '0'); ++k; }
        if (k >= n || p[k] != ' ' || l <= 0 || at + l > n) return 0 - 1;
        ++k;
        e = at + l - 1;
        v = k; while (v < e && p[v] != '=') ++v;
        if (v >= e) return 0 - 1;
        if (v - k == 4 && p[k] == 'p' && p[k + 1] == 'a' && p[k + 2] == 't' && p[k + 3] == 'h') {
            ++v;
            if (e - v <= 0 || e - v >= PATHW - 64) return 0 - 1;
            memcpy(t_lname, p + v, e - v); t_lname[e - v] = 0;
        }
        at = at + l;
    }
    return 0;
}

static int member_start() {
    char *p;
    int k;
    if (th[345]) {
        p = ustpcpy(t_name, "");
        k = 0; while (k < 155 && th[345 + k]) *p++ = th[345 + k++];
        *p++ = '/';
    } else p = t_name;
    k = 0; while (k < 100 && th[k]) *p++ = th[k++];
    *p = 0;
    t_size = octal(th + 124, 12);
    t_left = t_size;
    t_pad = (512 - (t_size & 511)) & 511;
    if (th[156] == 'L' || th[156] == 'x' || th[156] == 'g') {
        if (t_size > 65536) { t_bad = 8; return 0 - 1; }
        t_ltype = th[156];
        m_cur = malloc(t_size + 1);
        m_cur_n = 0;
        m_cur[t_size] = 0;
        return 0;
    }
    if (t_lname[0]) { ustrcpy(t_name, t_lname); t_lname[0] = 0; }
    if (t_name[0] == '+') {
        if (t_meta_done) { t_bad = 1; return 0 - 1; }
        m_cur = malloc(t_size + 1);
        m_cur_n = 0;
        m_cur[t_size] = 0;
        // pass two reads them again: pass one's stay (an ix32 package's
        // on the 64-bit system made /lib32's)
        if (x_on) return 0;
        if (!ustrcmp(t_name, "+PKG")) m_pkg = m_cur;
        else if (!ustrcmp(t_name, "+FILES")) m_files = m_cur;
        else if (!ustrcmp(t_name, "+LINKS")) m_links = m_cur;
        else if (!ustrcmp(t_name, "+APPS")) m_apps = m_cur;
        return 0;
    }
    if (th[156] == '5') { m_cur = 0; return 0; }   // a directory: made as files need them
    t_meta_done = 1;
    m_cur = 0;
    if (!x_on) { t_stop = 1; return 0 - 1; }       // pass one ends at the first file
    // pass two: DIR/.pkgnew.K beside PATH under ROOT, if +FILES names it
    p = x_path;
    *p++ = '/';
    ustrcpy(p, t_name);
    if (lib32_on && ustarts(x_path, "/lib/")) lib32_path(x_path);
    if ((k = f_find(x_path)) < 0 || f_size[k] != t_size) { t_bad = 2; return 0 - 1; }
    f_seen[k] = 1;
    beside(x_path, at(x_path, f_path[k]), "new", k);
    // its directory, made
    p = x_path + ustrlen(x_path);
    while (p > x_path && *p != '/') --p;
    *p = 0; arc_mkdirs(x_path); *p = '/';
    if ((x_fd = uopen(x_path, O_WR | O_CREATE | O_TRUNCATE)) < 0) { t_bad = 3; return 0 - 1; }
    x_size = k;
    x_suid = octal(th + 100, 8) & 3072;
    x_hn = 0;
    sh_init();
    return 0;
}

static int member_end() {
    char hex[72];
    int k_ok;
    if (m_cur && t_ltype) {
        k_ok = long_take(m_cur, m_cur_n);
        free(m_cur);
        m_cur = 0; t_ltype = 0;
        if (k_ok < 0) { t_bad = 8; return 0 - 1; }
        return 0;
    }
    if (m_cur) { m_cur = 0; return 0; }
    if (x_fd < 0) return 0;
    uclose(x_fd);
    x_fd = 0 - 1;
    sh_end(hex);
    if (ustrcmp(hex, f_sha[x_size]) && ustrcmp(f_sha[x_size], "-")) { t_bad = 4; return 0 - 1; }
    // a program's mode, 0755, with the setuid and setgid bits the package
    // gives it (busybox-suid's 04755, docs/c4ix-users.md; root's, as all pkg
    // writes is). A file that is no program gets neither. (uchmod by its
    // number: see the top)
    if (x_hn == 4 && x_head[0] == 'C' && x_head[1] == '4' && x_head[2] == 'R') __c4_opcode(0, 493 | x_suid, (long)x_path, 253);
    bytes_done = bytes_done + f_size[x_size];
    kb_done = bytes_done / 1024;
    if (progress) uprintf("@progress %d %d %s\n", kb_done, kb_total, f_path[x_size]);
    return 0;
}

// arc_gunzip_file's PUT: LEN bytes of the tar, in order
static int tar_put(char *buf, int len) {
    int n, k, i;
    k = 0;
    while (k < len) {
        if (t_left > 0) {
            n = len - k;
            if (n > t_left) n = t_left;
            if (m_cur) { memcpy(m_cur + m_cur_n, buf + k, n); m_cur_n = m_cur_n + n; }
            else if (x_fd >= 0) {
                for (i = 0; x_hn < 4 && i < n; ++i) x_head[x_hn++] = buf[k + i];
                if ((x_wr = write(x_fd, buf + k, n)) != n) { t_bad = 5; return 0 - 1; }
                sh_add(buf + k, n);
            }
            t_left = t_left - n; k = k + n;
            if (!t_left && member_end() < 0) return 0 - 1;
            continue;
        }
        if (t_pad > 0) {
            n = len - k;
            if (n > t_pad) n = t_pad;
            t_pad = t_pad - n; k = k + n;
            continue;
        }
        n = 512 - th_n;
        if (n > len - k) n = len - k;
        memcpy(th + th_n, buf + k, n);
        th_n = th_n + n; k = k + n;
        if (th_n < 512) continue;
        th_n = 0;
        if (!th[0]) continue;                        // the end's zero blocks
        if (member_start() < 0) return 0 - 1;
        if (!t_left && member_end() < 0) return 0 - 1;
    }
    return len;
}

static void read_reset() {
    th_n = t_left = t_pad = t_meta_done = t_stop = t_bad = 0;
    t_ltype = 0; t_lname[0] = 0;
    m_cur = 0;
    x_fd = 0 - 1;
}

// pass one: the package FILE's four members into m_*: 0, or -1
static int read_meta(char *file) {
    m_pkg = m_files = m_links = m_apps = 0;
    x_on = 0;
    read_reset();
    arc_gunzip_file(file, (long)&tar_put);
    if (t_bad || !m_pkg || !m_files || !m_links || !m_apps) return 0 - 1;
    return 0;
}

// ---------------------------------------------------------------- installing

static char *plan_st[MAXPKG];     // what this run installs: INDEX stanzas, or a file's +PKG
static char *plan_file[MAXPKG];   // ... and its .pkg
static int nplan;

// stanzas being planned now, their depends and recommends not done yet:
// frotz-32 recommends zork, which depends on frotz, which frotz-32 provides
static char *visit_st[MAXPKG];
static int nvisit;

// is NAME (or a package that provides it) in the plan, or being planned
static int planned(char *name) {
    char v[256];
    int k;
    k = 0;
    while (k < nplan) {
        field(plan_st[k], "name", v, 256); if (!ustrcmp(v, name)) return 1;
        field(plan_st[k], "provides", v, 256); if (in_list(v, name)) return 1;
        ++k;
    }
    k = 0;
    while (k < nvisit) {
        field(visit_st[k], "name", v, 256); if (!ustrcmp(v, name)) return 1;
        field(visit_st[k], "provides", v, 256); if (in_list(v, name)) return 1;
        ++k;
    }
    return 0;
}

// 1 where this 64-bit system runs 32-bit programs: its kernel says
// compat32 in /proc/cpuinfo (the running kernel's, a -R target's too)
static int compat32_was;
static int compat32() {
    char *b, *p;
    if (sizeof(long) == 4) return 0;
    if (!compat32_was) {
        compat32_was = 1;
        if ((b = slurp("/proc/cpuinfo", 0))) {
            p = b;
            while (*p && !ustarts(p, " compat32")) ++p;
            if (*p) compat32_was = 2;
            free(b);
        }
    }
    return compat32_was == 2;
}
// ST is an ix32 package's, and this the 64-bit system's
static int is32on64(char *st) {
    char a[16];
    field(st, "arch", a, 16);
    return sizeof(long) == 8 && !ustrcmp(a, "ix32");
}

static int add_plan(char *st, char *file, int top);

// 1 where this system can run ST's package: its arch is the one pkg installs
// for (want_arch: the system's, or --arch), all, or ix32 where the 64-bit
// kernel runs 32-bit programs; as pkg info's "fits:" says (plan-or1kpkg K3b,
// 2026-12-31). find() takes a name at any arch first, and until then nothing
// stopped another machine's package (an or1k one, from a --repo pointed at
// another arch's repository) going in by its name
static int arch_fits(char *st) {
    char a[16];
    field(st, "arch", a, 16);
    if (!ustrcmp(a, want_arch) || !ustrcmp(a, "all")) return 1;
    return sizeof(long) == 8 && !ustrcmp(a, "ix32") && compat32();
}

// NAME's depends and recommends into the plan first, then NAME
static int want(char *name, int top, int optional) {
    char arch[16];
    int k, given;
    ustrcpy(arch, dep_arch[0] ? dep_arch : want_arch);
    k = 0;
    while (name[k] && name[k] != ':') ++k;
    given = name[k] == ':';
    if (given) { ustrcpy(arch, name + k + 1); name[k] = 0; }
    if (is_guard(name)) return 0;
    if (planned(name)) return 0;
    if (!top && have(name)) return 0;
    if (top && !force && is_held(name)) return held_refuse(name);
    k = find(name, arch);
    // none at ix64: the 32-bit one, where this system runs 32-bit programs
    if (k < 0 && !given && !ustrcmp(arch, "ix64") && compat32() && (k = find(name, "ix32")) >= 0 && !progress)
        uprintf("%s: %s: no 64-bit package; the 32-bit one (this system runs 32-bit programs)\n", me, name);
    if (k < 0) {
        if (optional) return 0;
        return fail(name, "no repository has it", 0);
    }
    return add_plan(idx_st[k], 0, top);
}

// the lib32 there will be: the plan's (or one being planned), else the
// installed one; its version into V, 0 where there is none
static int installed_as(char *name, char *o);
static int lib32_will(char *v) {
    char p[256], n[256], *s;
    int k;
    k = 0;
    while (k < nplan) {
        field(plan_st[k], "provides", p, 256);
        if (in_list(p, "lib32")) { field(plan_st[k], "version", v, 256); return 1; }
        ++k;
    }
    k = 0;
    while (k < nvisit) {
        field(visit_st[k], "provides", p, 256);
        if (in_list(p, "lib32")) { field(visit_st[k], "version", v, 256); return 1; }
        ++k;
    }
    if (!installed_as("lib32", n) || !(s = installed(n))) return 0;
    field(s, "version", v, 256);
    free(s);
    return v[0] != 0;
}

// the lib32 an ix32 package ST takes with it on the 64-bit system, in place
// of base. Its needs-base: is base-32's version, whose libraries lib32-32 of
// that version holds, so it is held against the lib32 there will be, as
// base_first holds the others against base: none yet, the newest a
// repository has; one too old, a newer one first, said; none new enough
// anywhere, refused, naming both (-f: on anyway, with a warning)
static int lib32_for(char *st) {
    char need[256], have[256], w[256], name[256], msg[LINEW];
    int k;
    k = find("lib32-32", "ix32");
    if (!lib32_will(have)) {
        if (k < 0) return fail("lib32", "no repository has it", 0);
        return add_plan(idx_st[k], 0, 0);
    }
    if (!field(st, "needs-base", need, 256) || !need[0] || vercmp(have, need) >= 0) return 0;
    field(st, "name", name, 256);
    if (force) {
        if (!progress) uprintf("%s: warning: %s needs lib32 %s or newer, and this system has lib32-32 %s: installed anyway (-f)\n", me, name, need, have);
        return 0;
    }
    ustpcpy(ustpcpy(ustpcpy(ustpcpy(msg, "needs lib32 "), need), " or newer, and this system has lib32-32 "), have);
    if (k >= 0) field(idx_st[k], "version", w, 256);
    if (k < 0 || vercmp(w, need) < 0) {
        ustrcat(msg, ": no repository has a new enough one");
        if (k >= 0) { ustrcat(msg, " (the newest is "); ustrcat(msg, w); ustrcat(msg, ")"); }
        return fail(name, msg, " (-f to install it anyway)");
    }
    // (one already in this plan is older: another of its packages took it)
    if (planned("lib32")) return fail(name, msg, ": the plan has the older one");
    if (!progress) uprintf("%s: lib32-32 %s first: %s needs lib32 %s (this system has %s)\n", me, w, name, need, have);
    return add_plan(idx_st[k], 0, 0);
}

static int add_plan(char *st, char *file, int top) {
    char name[256], deps[LINEW], w[256], v[256], was[8], a[16], *p, *inst;
    field(st, "name", name, 256);
    if (planned(name)) return 0;
    if (!arch_fits(st)) {
        field(st, "arch", w, 256);
        ustpcpy(ustpcpy(ustpcpy(v, "is for "), w), ", which this system cannot run (it installs ");
        ustrcat(v, want_arch);
        return fail(name, v, ")");
    }
    if (top && (inst = installed(name))) {
        field(inst, "version", v, 256);
        field(st, "version", w, 256);
        free(inst);
        if (!vercmp(v, w) && !force) {
            if (!progress) uprintf("%s: %s %s is installed already\n", me, name, v);
            return 0;
        }
    }
    if (nvisit >= MAXPKG) return fail(name, "too many packages at once", 0);
    visit_st[nvisit++] = st;
    field(st, "depends", deps, LINEW);
    p = deps;
    // each package's depends at its own arch: an ix32 package's on the
    // 64-bit system at ix32, another's at the system's, one of arch all's at
    // its caller's. The caller's is put back on the way out, whatever was
    // planned in between (lib32_for's lib32-32, a depends's own depends):
    // before 2026-12-31 that set the system's, and the rest of an ix32
    // package's depends were found at ix64
    ustrcpy(was, dep_arch);
    field(st, "arch", a, 16);
    if (is32on64(st)) ustrcpy(dep_arch, "ix32");
    else if (ustrcmp(a, "all")) dep_arch[0] = 0;
    // an ix32 package on the 64-bit system: lib32 (not the 32-bit system's
    // base: its libraries alone, at /lib32)
    if (is32on64(st)) {
        field(st, "provides", v, 256);
        if (!in_list(v, "lib32") && lib32_for(st) < 0) { ustrcpy(dep_arch, was); --nvisit; return 0 - 1; }
    }
    while (word(&p, w, 256)) {
        if (is32on64(st) && !ustrcmp(w, "base")) continue;   // lib32 is its base here
        if (want(w, 0, 0) < 0) { ustrcpy(dep_arch, was); --nvisit; return 0 - 1; }
    }
    --nvisit;
    if (nplan >= MAXPKG) { ustrcpy(dep_arch, was); return fail(name, "too many packages at once", 0); }
    plan_st[nplan] = st;
    plan_file[nplan] = file;
    ++nplan;
    // what it recommends after it: zork (which links to frotz-32's
    // program) after the frotz-32 that recommends it
    if (!norec) {
        field(st, "recommends", deps, LINEW);
        p = deps;
        while (word(&p, w, 256)) want(w, 0, 1);
    }
    ustrcpy(dep_arch, was);
    return 0;
}

// the .pkg file of plan entry K, as a path here
static char *plan_path(int k, char *o) {
    char f[PATHW], n[256], z[32];
    int i;
    if (plan_file[k]) { ustrcpy(o, plan_file[k]); return o; }
    i = 0;
    while (i < nidx && idx_st[i] != plan_st[k]) ++i;
    field(plan_st[k], "file", f, PATHW);
    if (progress && i < nidx && is_http(repos[idx_repo[i]])) {
        field(plan_st[k], "name", n, 256);
        field(plan_st[k], "size", z, 32);
        uprintf("@fetch %s %d\n", n, uatoi(z));
    }
    if (fetch(idx_repo[i], f, o) < 0) return 0;
    return o;
}

static int kb_of(char *st) {
    char v[32];
    if (field(st, "kb", v, 32)) return uatoi(v);
    field(st, "size", v, 32);
    return (uatoi(v) + 1023) / 1024;
}

// /etc/desktop.apps with DROP's lines taken out (each once) and ADD's put
// on its end: the menu a package's install or removal leaves
static int apps_update(char *drop, char *add) {
    char path[PATHW], *b, *o, *e, *p, *q, **dl;
    int n, nd, k, len, found;
    at(path, "/etc/desktop.apps");
    if (!(b = slurp(path, &n))) { b = dup(""); n = 0; }
    // DROP's lines, each taken out once
    nd = 0;
    if (drop) { p = drop; while (*p) { ++nd; p = next_line(p); } }
    dl = (char **)malloc((nd + 1) * sizeof(char *));
    nd = 0;
    if (drop) {
        p = drop;
        while (*p) {
            q = next_line(p);
            len = q - p;
            if (len && p[len - 1] == 10) --len;
            if (len) { dl[nd] = malloc(len + 1); memcpy(dl[nd], p, len); dl[nd][len] = 0; ++nd; }
            p = q;
        }
    }
    o = malloc(n + (add ? ustrlen(add) : 0) + 2);
    e = o;
    p = b;
    while (*p) {
        q = next_line(p);
        len = q - p;
        if (len && p[len - 1] == 10) --len;
        found = 0;
        k = 0;
        while (k < nd && !found) {
            if (dl[k] && ustrlen(dl[k]) == len && !ustrncmp(dl[k], p, len)) { dl[k] = 0; found = 1; }
            ++k;
        }
        if (!found) { memcpy(e, p, len); e = e + len; *e++ = 10; }
        p = q;
    }
    if (add) e = ustpcpy(e, add);
    *e = 0;
    if (!(e - o) && !exists(path)) return 0;
    at(path, "/etc");
    arc_mkdirs(path);
    at(path, "/etc/desktop.apps");
    return put_file(path, o, e - o);
}

// the paths of the installed package NAME's .files (and .links), and whose they are
static int owned_by_other(char *self, char **who) {
    char *names[MAXPKG], path[PATHW], *b, *p, w[PATHW], u[PATHW];
    int n, k, j;
    n = installed_all(names);
    k = 0;
    while (k < n) {
        if (ustrcmp(names[k], self)) {
            j = 0;
            while (j < 2) {
                if ((b = slurp(db(path, names[k], j ? "links" : "files"), 0))) {
                    p = b;
                    while (*p) {
                        if (word(&p, w, PATHW)) {
                            unesc(u, w, PATHW);
                            if (f_find(u) >= 0) { *who = names[k]; return f_find(u); }
                        }
                        p = next_line(p);
                    }
                    free(b);
                }
                ++j;
            }
        }
        ++k;
    }
    return 0 - 1;
}

// the files of the old record OLD (an installed package's .files text) that NEW's table lacks, removed
// (a record's line, its size SZ and SHA SHA): is PATH as it was installed?
// Without a SHA-256 ("-") by its size
static int as_was(char *path, int sz, char *sha) {
    char hex[72];
    long st[4];
    if (!ustrcmp(sha, "-")) return ustat(path, st) >= 0 && st[1] == sz;
    return sha_file(path, hex) == sz && !ustrcmp(hex, sha);
}
// U's line in the record OLD (a NAME.files, or 0): its size in SZ and its
// SHA in SHA. 0 if it has none
static int in_record(char *old, char *u, int *sz, char *sha) {
    char w[PATHW], x[PATHW], *p;
    p = old;
    while (p && *p) {
        if (word(&p, w, PATHW)) {
            unesc(x, w, PATHW);
            if (!ustrcmp(x, u)) {
                word(&p, w, PATHW); *sz = uatoi(w);
                word(&p, w, PATHW); w[71] = 0; ustrcpy(sha, w);
                return 1;
            }
        }
        p = next_line(p);
    }
    return 0;
}
// is U a link the package being installed makes (m_links)
static int new_link(char *u) {
    char w[PATHW], x[PATHW], *p;
    p = m_links;
    while (p && *p) {
        if (word(&p, w, PATHW)) { unesc(x, w, PATHW); if (!ustrcmp(x, u)) return 1; }
        p = next_line(p);
    }
    return 0;
}
// the files of OLD, the record of the version before, that this one has
// not: gone, where they are as they were installed
static void drop_stale(char *old) {
    char *p, w[PATHW], u[PATHW], path[PATHW], sha[72];
    int sz;
    p = old;
    while (*p) {
        if (word(&p, w, PATHW)) {
            unesc(u, w, PATHW);
            word(&p, w, PATHW); sz = uatoi(w);
            word(&p, w, PATHW); w[71] = 0; ustrcpy(sha, w);
            if (f_find(u) < 0 && !new_link(u) && !ustarts(u, "/etc/") && !ustarts(u, "/home/") && !ustarts(u, "/root/") && exists(at(path, u))) {
                if (as_was(path, sz, sha)) uunlink(path);
                else if (!progress) uprintf("%s: kept %s: changed since it was installed, and no longer the package's\n", me, u);
            }
        }
        p = next_line(p);
    }
}
// were NAME's files put here by install, copying (its record is install's)
static int by_copy(char *name) {
    char v[LINEW], *s;
    int r;
    if (!(s = installed(name))) return 0;
    r = field(s, "installed-by", v, LINEW) && v[0];
    free(s);
    return r;
}

static int fits(int kb) {
    long fs[8];
    int k;
    char path[PATHW];
    at(path, "/");
    if (!root[0]) ustrcpy(path, "/");
    if (__c4_opcode(0, (long)fs, (long)path, SYS_STATFS) < 0 || fs[0] <= 0) return 1;   // a RAM root: no limit to tell
    k = fs[0] >= 1024 ? fs[2] * (fs[0] / 1024) : fs[2] / (1024 / fs[0]);
    return k > kb + 64;
}

// the +LINKS of the package being installed (m_links), NEW OLD each, made:
// in passes, a link whose OLD is not there yet left for the next; 0, or -1
// with the first that could not be made said
static int make_links(char *name) {
    char *p, w[PATHW], u[PATHW], path[PATHW], path2[PATHW], tmp[PATHW], *done;
    int n, k, made, left, i;
    n = 0;
    p = m_links;
    while (*p) { ++n; p = next_line(p); }
    done = malloc(n + 1);
    memset(done, 0, n + 1);
    left = n;
    made = 1;
    while (left && made) {
        made = 0;
        p = m_links;
        k = 0;
        while (*p) {
            if (!done[k] && word(&p, w, PATHW)) {
                unesc(u, w, PATHW);
                at(path, u);
                word(&p, w, PATHW);
                unesc(u, w, PATHW);
                at(path2, u);
                if (exists(path2)) {
                    ustrcpy(tmp, path);
                    i = ustrlen(tmp);
                    while (i > 0 && tmp[i] != '/') --i;
                    tmp[i] = 0; arc_mkdirs(tmp);
                    beside(tmp, path, "ln", k);
                    uunlink(tmp);
                    // renamed over NEW: what was there replaced only once the link is made
                    if (ulink(path2, tmp) == 0 && urename(tmp, path) == 0) { done[k] = 1; --left; made = 1; }
                    else uunlink(tmp);
                }
            }
            p = next_line(p);
            ++k;
        }
    }
    if (left) {
        p = m_links;
        k = 0;
        while (*p && done[k]) { p = next_line(p); ++k; }
        word(&p, w, PATHW);
        unesc(u, w, PATHW);
        free(done);
        return fail(name, "cannot link ", u);
    }
    free(done);
    return 0;
}

// PATH, U under /etc, is a person's (changed since OLD's record of it, or
// not in it) and is not what the package has, NEW's bytes, SHA: kept. NEW
// stays beside it as PATH.pkgnew where the package's has changed too (a
// name /etc's short ones have room for; where it has not, NEW goes)
static int keep_etc(char *old, char *u, char *path, char *new, char *sha) {
    char hex[72], was[72], pn[PATHW];
    int sz, had;
    if (!ustarts(u, "/etc/") || !exists(path)) return 0;
    had = in_record(old, u, &sz, was);
    // a line with no SHA-256 is install's copying's: the file as it was on
    // the disk then, a person's changes in it. So it says nothing, but for
    // pkg's own and the certificates, which nobody edits in place
    if (had && !ustrcmp(was, "-") && !ustarts(u, "/etc/pkg") && !ustarts(u, "/etc/ssl/")) had = 0;
    if (had && as_was(path, sz, was)) return 0;
    if (sha_file(path, hex) >= 0 && !ustrcmp(hex, sha)) return 0;
    if (had && !ustrcmp(was, sha)) {
        uunlink(new);
        if (!progress) uprintf("%s: kept %s: changed since it was installed\n", me, u);
    } else {
        ustpcpy(ustpcpy(pn, path), ".pkgnew");
        uunlink(pn);
        if (urename(new, pn) < 0) {
            uunlink(new);
            if (!progress) uprintf("%s: kept %s: changed here; the package's own could not be put beside it as %s.pkgnew\n", me, u, u);
        } else if (!progress) uprintf("%s: kept %s: changed here; the package's own is %s.pkgnew\n", me, u, u);
    }
    return 1;
}

// ---------------------------------------------------------------- the records' place

static char *rec_ext[] = { ".pkg", ".files", ".links", ".apps", 0 };
// DIR (under ROOT) with NAME after it, into O
static char *in_dir(char *o, char *dir, char *name) { char p[PATHW]; upathjoin(p, PATHW, dir, name); return at(o, p); }
static int is_rec(char *n) {
    int k, l, e;
    l = ustrlen(n);
    k = 0;
    while (rec_ext[k]) { e = ustrlen(rec_ext[k]); if (l > e && !ustrcmp(n + l - e, rec_ext[k])) return 1; ++k; }
    return 0;
}
// the records' directory made, with .moved: the old places are not looked
// in again
static int new_records() {
    char path[PATHW];
    recdir = "/usr/lib/pkg/records";
    arc_mkdirs(at(path, recdir));
    if (!exists(in_dir(path, recdir, ".moved"))) return put_file(path, "1\n", 2);
    return 0;
}
// has DIR, under ROOT, a record in it
static int has_records(char *dir) {
    char path[PATHW], n[256];
    int k;
    at(path, dir);
    k = 0;
    while (ureaddir(path, k, n) >= 0) { if (is_rec(n)) return 1; ++k; }
    return 0;
}
// where the records are: in their place, or where an older pkg had them.
// MAY: moved from there, every one written before any is taken away
static void find_records(int may) {
    char *olds[3], path[PATHW], to[PATHW], n[256], *b, *c;
    int i, k, len, l2, bad, moved;
    olds[0] = "/var/lib/pkg"; olds[1] = "/etc/pkg/records"; olds[2] = 0;
    if (exists(in_dir(path, recdir, ".moved"))) return;
    i = 0; while (olds[i] && !has_records(olds[i])) ++i;
    if (!olds[i]) return;                        // none anywhere: a new system
    if (!may) { recdir = olds[i]; return; }
    arc_mkdirs(at(path, "/usr/lib/pkg/records"));
    bad = 0; moved = 0;
    // the first place's first: of two records of a name, /var's is the later
    k = i;
    while (olds[k]) {
        l2 = 0;
        while (ureaddir(at(path, olds[k]), l2, n) >= 0) {
            ++l2;
            if (!is_rec(n) || exists(in_dir(to, "/usr/lib/pkg/records", n))) continue;
            if (!(b = slurp(in_dir(path, olds[k], n), &len))) { bad = 1; continue; }
            if (put_file(to, b, len) < 0) bad = 1;
            else if (!(c = slurp(to, 0)) || ustrcmp(b, c)) bad = 1;
            else { ++moved; free(c); }
            free(b);
        }
        ++k;
    }
    if (bad || new_records() < 0) {
        // not all of them could be written: read where they are
        recdir = olds[i];
        if (!progress) ufprintf(STDERR, "%s: the records could not be moved from %s to /usr/lib/pkg/records\n", me, olds[i]);
        return;
    }
    k = i;
    while (olds[k]) {
        l2 = 0;
        while (ureaddir(at(path, olds[k]), l2, n) >= 0) { if (is_rec(n) && uunlink(in_dir(to, olds[k], n)) >= 0) l2 = 0; else ++l2; }
        ++k;
    }
    if (!progress) uprintf("%s: the records are in /usr/lib/pkg/records now, moved from %s\n", me, olds[i]);
}

// ---------------------------------------------------------------- modes

// PATH made 0755 if it is a program and no one may run it: 1 if it was not
static int fix_mode(char *path) {
    long st[ST_WORDS];
    int fd, n;
    char h[4];
    if (ulstat2(path, st, ST_WORDS) < 0 || st[ST_TYPE] != 2 || (st[ST_MODE] & 73)) return 0;
    if ((fd = uopen(path, O_RD)) < 0) return 0;
    n = uread(fd, h, 3);
    uclose(fd);
    if (n != 3 || h[0] != 'C' || h[1] != '4' || h[2] != 'R') return 0;
    return __c4_opcode(0, 493, (long)path, 253) >= 0;
}
// PATH, root's setuid program, made 04755 if it is not setuid: a pkg from
// before it kept the bit (U4) installed it 0755, and no user's su worked
static int fix_suid(char *path) {
    long st[ST_WORDS];
    int fd, n;
    char h[4];
    if (ulstat2(path, st, ST_WORDS) < 0 || st[ST_TYPE] != 2 || st[ST_UID] || (st[ST_MODE] & 2048)) return 0;
    if ((fd = uopen(path, O_RD)) < 0) return 0;
    n = uread(fd, h, 3);
    uclose(fd);
    if (n != 3 || h[0] != 'C' || h[1] != '4' || h[2] != 'R') return 0;
    return __c4_opcode(0, 2541, (long)path, 253) >= 0;
}
// the programs of every package installed, and /bin's whatever the records
// say: how many were not to be run
static int fix_modes() {
    char *names[MAXPKG], path[PATHW], *s, *p, w[PATHW], u[PATHW], n[256];
    int c, k, i;
    c = 0;
    k = 0; while (ureaddir(at(path, "/bin"), k, n) >= 0) { c = c + fix_mode(in_dir(path, "/bin", n)); ++k; }
    c = c + fix_mode(at(path, "/usr/lib/pkg/pkg"));
    c = c + fix_suid(at(path, "/bin/busybox-suid"));
    i = installed_all(names);
    k = 0;
    while (k < i) {
        if ((s = slurp(db(path, names[k], "files"), 0))) {
            p = s;
            while (*p) { if (word(&p, w, PATHW)) { unesc(u, w, PATHW); c = c + fix_mode(at(path, u)); } p = next_line(p); }
            free(s);
        }
        ++k;
    }
    return c;
}
// once on a system, before it is added to
static void fix_once() {
    char path[PATHW];
    int c;
    if (exists(in_dir(path, recdir, ".modes2"))) return;
    c = fix_modes();
    if (c && !progress) uprintf("%s: %d programs made 0755 (an older pkg left them so that they could not be run)\n", me, c);
    if (new_records() >= 0) put_file(in_dir(path, recdir, ".modes2"), "1\n", 2);
}

// ---------------------------------------------------------------- the kernel
//
// kernel-32 and kernel-64 (+PKG: restart: kernel) hold what GRUB loads from
// an installed disk's /boot: c4pc and C4IX's kernel. The running kernel has
// no use for them until the machine is restarted, which is a person's to
// do: pkg asks at a terminal, says so anywhere else, and never restarts it
// itself. The files before them stay, as NAME.old: hard links, made only
// while /boot's kernel is the one running (no NOTE), so that a second
// upgrade before the restart does not lose the one that is known to work.
// GRUB's menu gets them as a submenu, its entries over again with the .old
// names (menu_old).
//
// The power may go at any moment of it, so /boot always has a whole kernel
// and a whole menu under their names. The new files are on the disk, the
// drive's own cache written out (disk_sync), before the first is renamed.
// And while one is renamed over the old one, the old one has a second name,
// DIR/.pkgwas.K (beside): the disk gets the directory and the old file's inode one
// after the other, in no order one may count on, and an inode with a name
// left is never freed. test-pkg-kernel.sh looks at /boot after every write.
//
// NOTE is in the RAM's /var/log: gone at the next boot, as the reason is.
// The shell shows it at every login until then (sh.c).
//
// A machine whose kernel comes from elsewhere (a guest of the hypervisor:
// its control's) has no boot menu on its disk: the files are put there, and
// nothing is asked. /boot/loader says that something other than GRUB reads
// them there (the Raspberry Pi's c4ix-pi).
static char *NOTE = "/var/log/restart-needed";
static char *OLD_ON = "# pkg: the kernel before the last upgrade";
static char *OLD_OFF = "# pkg: end of it";
static int kern_new;              // a new kernel put in /boot by this run
static int reverting;             // ... by pkg revert: the set's, an older one
static int kern_other;            // ... or one put on a disk this machine's kernel does not come from
static int kern_menu;             // ... and the old one in GRUB's menu
static int nheld;                 // what waits for it (hold_back)
static char kern_ver[32];         // its version (the package's kernel-version), "" where it says none
static char held[LINEW];          // ... by name, each after a space

static int is_kernel(char *st) { char v[16]; return field(st, "restart", v, 16) && !ustrcmp(v, "kernel"); }
static int from_boot() { return !root[0] && (exists("/boot/grub/grub.cfg") || exists("/boot/loader")); }

// everything written so far is on the disk: SYS_SYNC
static void disk_sync() { __c4_opcode(0, 0, 0, 252); }
// PATH's second name while a new file takes its place (above). 0, or -1
static int hold_name(char *path, int k) {
    char was[PATHW];
    if (!exists(path)) return 0;
    beside(was, path, "was", k);
    uunlink(was);
    return ulink(path, was);
}
static void drop_name(char *path, int k) {
    char was[PATHW];
    beside(was, path, "was", k);
    if (exists(was)) uunlink(was);
}

// before the files of the kernel package just unpacked go over /boot's: is
// any of them new? Then those there are kept as NAME.old
static int kern_keep() {
    char old[PATHW], hex[72];
    int i, had, diff;
    had = diff = 0;
    i = 0;
    while (i < f_n) {
        if (exists(f_path[i])) {
            ++had;
            if (sha_file(f_path[i], hex) < 0 || ustrcmp(hex, f_sha[i])) diff = 1;
        }
        ++i;
    }
    if (had && !diff) return 0;
    if (!exists(NOTE)) {
        i = 0;
        while (i < f_n) {
            if (exists(f_path[i])) {
                ustpcpy(ustpcpy(old, f_path[i]), ".old");
                uunlink(old);
                if (ulink(f_path[i], old) < 0 && !progress) uprintf("%s: %s could not be kept as %s\n", me, f_path[i], old);
            }
            ++i;
        }
    }
    put_file(NOTE, "a new kernel is in /boot\n", 25);
    return 1;
}

// grub.cfg's entry from P up to E, over again into O with the kernel before:
// each /boot/NAME of a multiboot or module line as NAME.old -- but the
// display's faces as they are when none were kept (a disk that had none
// before; any kernel draws in them). The end of it, or 0 if one of them was
// not kept
static char *old_entry(char *o, char *p, char *e) {
    char f[PATHW], *q, *l;
    int n;
    while (p < e) {
        q = next_line(p);
        l = p;
        while (*l == ' ') ++l;
        o = ustpcpy(o, "  ");
        if (ustarts(l, "multiboot /boot/") || ustarts(l, "module /boot/")) {
            while (*l != ' ') ++l;
            ++l;
            n = 0;
            while (l[n] && l[n] != ' ' && l[n] != 10 && n < PATHW - 8) { f[n] = l[n]; ++n; }
            ustrcpy(f + n, ".old");
            if (!exists(f)) {
                f[n] = 0;
                if (ustrcmp(f, "/boot/c4fonts.tar")) return 0;
                memcpy(o, p, q - p); o = o + (q - p);
                p = q;
                continue;
            }
            memcpy(o, p, l + n - p); o = o + (l + n - p);
            o = ustpcpy(o, ".old");
            p = l + n;
        }
        memcpy(o, p, q - p); o = o + (q - p);
        p = q;
    }
    *o = 0;
    return o;
}

// GRUB's menu with the kernel before at its end, in the place of the last
// upgrade's: 1 if it is there
static int menu_old() {
    char *b, *o, *e, *t, *p, *q, *z, *cfg, f[PATHW];
    int n, k, skip;
    cfg = "/boot/grub/grub.cfg";
    // (the Pi's disk has the menu install wrote, which nothing there reads)
    if (exists("/boot/loader") || !(b = slurp(cfg, &n))) return 0;
    k = 0;
    p = b; while (*p) { ++k; p = next_line(p); }
    o = malloc(2 * n + 8 * k + 512);
    e = o;
    skip = 0;
    p = b;
    while (*p) {
        q = next_line(p);
        if (ustarts(p, OLD_ON)) skip = 1;
        if (!skip) { memcpy(e, p, q - p); e = e + (q - p); }
        if (ustarts(p, OLD_OFF)) skip = 0;
        p = q;
    }
    if (e > o && e[0 - 1] != 10) *e++ = 10;
    *e = 0;
    z = e;
    // (of the menu without it, O up to Z: what is added goes after Z)
    e = ustpcpy(e, OLD_ON);
    e = ustpcpy(e, "\nsubmenu \"The kernel before the last upgrade\" {\n");
    k = 0;
    p = o;
    while (p < z) {
        q = next_line(p);
        if (ustarts(p, "menuentry ")) {
            t = q;
            while (t < z && *t != '}') t = next_line(t);
            if (t < z) t = next_line(t);
            if ((q = old_entry(e, p, t))) { e = q; ++k; } else *e = 0;
            q = t;
        }
        p = q;
    }
    e = ustpcpy(ustpcpy(ustpcpy(e, "}\n"), OLD_OFF), "\n");
    if (k) {
        // (put_file's way, with what a menu needs: see above)
        ustrcpy(f, "/boot/grub/grub.cfg.pkgtmp");
        k = 0;
        if ((n = uopen(f, O_WR | O_CREATE | O_TRUNCATE)) >= 0) {
            k = write(n, o, e - o) == e - o;
            uclose(n);
            disk_sync();
            if (k && (hold_name(cfg, 0 - 1) < 0 || urename(f, cfg) < 0)) k = 0;
            if (!k) uunlink(f);
            disk_sync();
            drop_name(cfg, 0 - 1);
        }
    }
    free(o); free(b);
    return k > 0;
}

// GRUB's menu and the display's faces (plan-fonts), after a kernel package:
// with /boot/c4fonts.tar, each entry with a screen (a multiboot line of
// /boot/ with --gui or --desktop) loads it, so a disk installed before the
// kernel packages had it gets them; without (a revert to such a package),
// no entry names it, as GRUB stops at a module it cannot find. The entries
// of the kernel before (menu_old's) stay as they are. 1 if it was written
static int line_has(char *p, char *q, char *s) {
    int n;
    n = ustrlen(s);
    while (p + n <= q) { if (!ustrncmp(p, s, n)) return 1; ++p; }
    return 0;
}
static int menu_fonts() {
    char *b, *o, *e, *p, *q, *l, *cfg, f[PATHW];
    int n, k, skip, in, gui, has, have, changed;
    cfg = "/boot/grub/grub.cfg";
    if (exists("/boot/loader") || !(b = slurp(cfg, &n))) return 0;
    have = exists("/boot/c4fonts.tar");
    k = 0;
    p = b; while (*p) { ++k; p = next_line(p); }
    o = malloc(n + 64 * k + 64);
    e = o;
    skip = 0; in = 0; gui = 0; has = 0; changed = 0;
    p = b;
    while (*p) {
        q = next_line(p);
        l = p;
        while (*l == ' ' || *l == 9) ++l;
        if (ustarts(p, OLD_ON)) skip = 1;
        if (!skip) {
            if (ustarts(l, "menuentry ")) { in = 1; gui = 0; has = 0; }
            else if (in && ustarts(l, "multiboot /boot/") && (line_has(l, q, " --gui ") || line_has(l, q, " --desktop"))) gui = 1;
            else if (in && ustarts(l, "module /boot/c4fonts.tar")) {
                has = 1;
                if (!have) { p = q; ++changed; continue; }
            } else if (in && *l == '}') {
                if (gui && !has && have) {
                    memcpy(e, p, l - p); e = e + (l - p);
                    e = ustpcpy(e, "  module /boot/c4fonts.tar c4fonts.tar fonts\n");
                    ++changed;
                }
                in = 0;
            }
        }
        if (ustarts(p, OLD_OFF)) skip = 0;
        memcpy(e, p, q - p); e = e + (q - p);
        p = q;
    }
    *e = 0;
    k = 0;
    if (changed) {
        // (put_file's way, with what a menu needs: menu_old)
        ustrcpy(f, "/boot/grub/grub.cfg.pkgtmp");
        if ((n = uopen(f, O_WR | O_CREATE | O_TRUNCATE)) >= 0) {
            k = write(n, o, e - o) == e - o;
            uclose(n);
            disk_sync();
            if (k && (hold_name(cfg, 0 - 1) < 0 || urename(f, cfg) < 0)) k = 0;
            if (!k) uunlink(f);
            disk_sync();
            drop_name(cfg, 0 - 1);
        }
    }
    free(o); free(b);
    return k;
}

// is someone at a terminal: fd 0 and fd 1 both a pty's, the console of a
// host where one types, or a desktop Terminal's (sh.c, sh_prompt_inline)
static int someone() {
    long st[ST_WORDS];
    int fd, pty, con, win, cons;
    pty = con = win = 1;
    fd = 0;
    while (fd < 2) {
        if (__c4_opcode(0, fd, 0, 281) != 1) pty = 0;                        // SYS_TTY, TTY_ISTTY
        cons = ufstat(fd, st, ST_WORDS) >= 0 && st[ST_TYPE] == 3 && st[ST_INO] == 1;
        if (!cons || !(__c4_info() & 0x4000000)) con = 0;                     // C4I_TTY
        // SYS_WINSZ: a Terminal's pipes have a size (and the console always
        // does, with a person at it or a file)
        if (cons || __c4_opcode(0, fd, 0, 280) <= 0) win = 0;
        ++fd;
    }
    return pty || con || win;
}

// the last thing this run says, where it put a new kernel in place. ASK: the
// rest went well
static void restart_ask(int ask) {
    char ln[32], rv[32], *av[2], *p;
    int n, pid;
    kernel_version(rv, 32);
    // a kernel whose files are on the disk and not what this machine starts:
    // a hypervisor's guest (vm images on the control machine), a live disk
    if (kern_other && !kern_new && !progress) {
        uprintf("\n%s: a new kernel package is installed, but this machine does not start its kernel from this disk\n"
                "  (no /boot/grub/grub.cfg or /boot/loader): a guest gets its kernel from the control machine (vm images there).\n"
                "  Restart it with a new kernel to have the programs that need one run.\n", me);
        kernel_versions(rv);
    }
    if (kern_other && !kern_new && !progress && nheld)
        uprintf("  These wait for the new kernel, and are not installed yet:%s.\n  After the restart, run the same %s command again.\n", held, me);
    if (!kern_new) return;
    if (progress) { uprintf("@restart\n"); return; }
    uprintf("\n%s: %s is installed. The old one runs until this machine is restarted.\n", me, reverting ? "the set's kernel" : "a new kernel");
    kernel_versions(rv);
    if (kern_menu) uprintf("  The old one is still in the boot menu, under its last entry.\n");
    if (nheld) uprintf("  These wait for the new kernel, and are not installed yet:%s.\n  After the restart, run the same %s command again.\n", held, me);
    if (!ask || !someone()) { uprintf("  Restart it when it suits you: reboot\n"); return; }
    uprintf("  Restarting ends every program, login and virtual machine on it.\n  Restart now? [y/N] ");
    n = uread(STDIN, ln, 31);
    if (n < 0) n = 0;
    ln[n] = 0;
    p = ln;
    while (*p == ' ') ++p;
    if (*p != 'y' && *p != 'Y') { uprintf("  Not restarted. When it suits you: reboot\n"); return; }
    av[0] = "reboot"; av[1] = 0;
    if ((pid = spawn("/bin/reboot", 1, av)) < 0) { uprintf("  /bin/reboot could not be started\n"); return; }
    uwait(pid);
}

// the running kernel's system calls (/proc/version, "calls N"), 0 where it
// does not say: one from before 2026-12-17
static int kernel_calls() {
    char b[256], *p;
    int n;
    if ((n = uslurp("/proc/version", b, 255)) <= 0) return 0;
    b[n] = 0;
    p = b;
    while (*p) { if (ustarts(p, "calls ")) return uatoi(p + 6); p = next_line(p); }
    return 0;
}
// the running kernel's version (/proc/version's version line, c4ix.h's
// C4IX_VERSION) in V, as " 1.0.0"; "" from one before versions (2026-12-22)
static char *kernel_version(char *v, int vn) {
    char b[512], *p;
    int n, k;
    v[0] = 0;
    if ((n = uslurp("/proc/version", b, 511)) <= 0) return v;
    b[n] = 0;
    p = b;
    while (*p) {
        if (ustarts(p, "version ")) {
            v[0] = ' '; k = 1; p = p + 8;
            while (*p && *p != 10 && k < vn - 1) { v[k] = *p; ++k; ++p; }
            v[k] = 0;
            return v;
        }
        p = next_line(p);
    }
    return v;
}
// after "a new kernel is installed": which, and which runs (RV, from
// kernel_version): "  The new one is 1.0.1; this machine runs 1.0.0."
static void kernel_versions(char *rv) {
    if (!kern_ver[0] && !rv[0]) return;
    uprintf("  The new one is %s; this machine runs %s.\n", kern_ver[0] ? kern_ver : "a kernel from before versions",
            rv[0] ? rv + 1 : "one from before versions (2026-12-22)");
}

// The system's packages say how many system calls their libraries know
// (+PKG, calls:). Where that is more than the running kernel has, their
// programs could not all run until the restart -- reboot among them. So the
// plan is then the kernel alone, and the rest is for after it. 0, or -1
// where there is no kernel to put in first
static int hold_back() {
    char v[32], name[256], m[256], nb[16], v2[256];
    char *st, *f;
    int k, j, need, n;
    // a kernel goes in before all else: what comes after it may be made for
    // it; then base, whose libraries the rest may need (needs-base:)
    k = 0;
    while (k < nplan) {
        field(plan_st[k], "provides", name, 256);
        if (in_list(name, "base")) {
            st = plan_st[k]; f = plan_file[k];
            j = k;
            while (j > 0) { plan_st[j] = plan_st[j - 1]; plan_file[j] = plan_file[j - 1]; --j; }
            plan_st[0] = st; plan_file[0] = f;
        }
        ++k;
    }
    k = 0;
    while (k < nplan) {
        if (is_kernel(plan_st[k])) {
            st = plan_st[k]; f = plan_file[k];
            j = k;
            while (j > 0) { plan_st[j] = plan_st[j - 1]; plan_file[j] = plan_file[j - 1]; --j; }
            plan_st[0] = st; plan_file[0] = f;
        }
        ++k;
    }
    nheld = 0;
    if (root[0] || force) return 0;
    need = 0;
    name[0] = 0;
    k = 0;
    while (k < nplan) {
        if (field(plan_st[k], "calls", v, 32) && (n = uatoi(v)) > need) { need = n; field(plan_st[k], "name", name, 256); }
        ++k;
    }
    if (!need || need <= kernel_calls()) return 0;
    // what will wait, by name: what was asked for among it, after a yes to
    // base first, is not installed by this run, and is said so
    held[0] = 0;
    k = 0;
    while (k < nplan) {
        if (!is_kernel(plan_st[k]) && ustrlen(held) < LINEW - 300) { field(plan_st[k], "name", v2, 256); ustrcat(held, " "); ustrcat(held, v2); }
        ++k;
    }
    k = j = 0;
    while (k < nplan) {
        if (is_kernel(plan_st[k])) { plan_st[j] = plan_st[k]; plan_file[j] = plan_file[k]; ++j; }
        ++k;
    }
    if (!j) {
        // the two counts, so that what was compared can be seen
        n = kernel_calls();
        ustpcpy(ustpcpy(ustpcpy(m, " (it needs "), uitoa(need, nb)), " system calls; the running kernel ");
        if (kernel_version(v, 32)[0]) { ustrcat(m, v + 1); ustrcat(m, " "); }    // its version too
        if (n) ustpcpy(ustpcpy(ustpcpy(m + ustrlen(m), "has "), uitoa(n, nb)), ")");
        else ustrcat(m, "does not say how many in /proc/version: one from before 2026-12-17)");
        if (exists(NOTE)) return fail(name, "needs the new kernel, which is installed and not running yet: reboot first", m);
        // (no NOTE is no proof: the pkg of before 2026-12-17 puts a kernel in
        // and leaves none)
        ustrcat(m, "; -f to go on anyway");
        if (from_boot()) return fail(name, "needs a newer kernel than the one running: reboot if one was just installed, or else pkg upgrade brings it", m);
        return fail(name, "needs a newer kernel than the one running, and this machine's does not come from its disk"
                    " (a guest's comes from its control machine: vm images there)", m);
    }
    nheld = nplan - j;
    nplan = j;
    if (!progress && nheld) uprintf("%s: the new kernel first: %s needs it\n", me, name);
    return 0;
}

// a write into a new file (DIR/.pkgnew.K) gave less than it was given: which, and what
static char *write_why(char *v) {
    char nb[16];
    ustpcpy(ustpcpy(ustpcpy(ustpcpy(v, ": writing "), x_path), " gave "), uitoa(x_wr, nb));
    ustrcat(v, x_wr < 0 ? " (an error)" : " (short: the disk full?)");
    return v;
}

static int install_one(int k) {
    char file[PATHW], name[256], ver[256], arch[16], v[LINEW], path[PATHW], path2[PATHW], *old, *who, *p, w[PATHW], u[PATHW], hex[72];
    int i, kb, r, copied, kern, g;
    field(plan_st[k], "name", name, 256);
    if (!plan_path(k, file)) return fail(name, "could not be fetched", 0);
    field(plan_st[k], "version", ver, 256);
    field(plan_st[k], "arch", arch, 16);
    kb = kb_of(plan_st[k]);
    // the file is the one INDEX names
    if (!plan_file[k] && field(plan_st[k], "sha256", v, LINEW)) {
        if (sha_file(file, hex) < 0) return fail(name, "cannot read ", file);
        if (ustrcmp(hex, v)) return fail(name, "is not the package INDEX names (its SHA-256 differs): ", file);
    }
    if (read_meta(file) < 0) return fail(name, "is not a package: ", file);
    // an ix32 package on the 64-bit system: its /lib files are /lib32's,
    // in what it puts in place and in its records (plan-compat32 C6)
    lib32_on = !ustrcmp(arch, "ix32") && sizeof(long) == 8;
    if (lib32_on) { m_files = lib32_text(m_files); m_links = lib32_text(m_links); }
    files_table(m_files);
    // nothing another package owns is overwritten
    if ((i = owned_by_other(name, &who)) >= 0 && !force) {
        ustpcpy(ustpcpy(v, f_path[i]), " belongs to ");
        ustrcat(v, who);
        return fail(name, v, " (-f to take it)");
    }
    if (!fits(kb)) return fail(name, "does not fit on the disk", 0);
    if (progress) uprintf("@pkg %s %d\n", name, kb);
    else uprintf("%s: installing %s %s (%s, %d KB)%s%s\n", me, name, ver, arch, kb, root[0] ? " into " : "", root);
    // pass two: every file into DIR/.pkgnew.K beside its PATH
    x_on = 1;
    read_reset();
    // the inflater's own failure (out of memory, a short read, a CRC that
    // differs) is said, not only that files were missing after it
    arc_error = 0;
    g = arc_gunzip_file(file, (long)&tar_put);
    r = t_bad;
    i = 0;
    while (!r && i < f_n) { if (!f_seen[i]) r = 6; ++i; }
    if (!r && g < 0) r = 7;
    if (r) {
        i = 0;
        while (i < f_n) { uunlink(beside(path, at(path, f_path[i]), "new", i)); ++i; }
        if (r == 4) return fail(name, "a file's SHA-256 is not what +FILES says: the package is damaged", 0);
        if (g < 0 && arc_error && !t_bad) { ustpcpy(ustpcpy(v, ": "), arc_error); return fail(name, "could not be unpacked", v); }
        return fail(name, "could not be unpacked", r == 3 ? ": cannot write under the root" : r == 8 ? ": a name in it is longer than pkg's paths, or will not read" : (r == 5 ? write_why(v) : 0));
    }
    // ... and only then over PATH, but a person's under /etc
    copied = by_copy(name);
    old = slurp(db(path, name, "files"), 0);
    // (a kernel the machine boots from: what it has now is kept beside it)
    kern = is_kernel(m_pkg);
    if (kern && !field(m_pkg, "kernel-version", kern_ver, 32)) kern_ver[0] = 0;
    if (kern) {
        disk_sync();
        if (from_boot()) { if (kern_keep()) kern_new = 1; }
        else if (!root[0]) kern_other = 1;
        r = 0;
        i = 0;
        while (i < f_n) { if (hold_name(at(path, f_path[i]), i) < 0) r = 1; ++i; }
        if (r) {
            i = 0;
            while (i < f_n) { drop_name(at(path, f_path[i]), i); uunlink(beside(path, path, "new", i)); ++i; }
            return fail(name, "the kernel before it could not be kept: nothing was replaced", 0);
        }
    }
    i = 0;
    while (i < f_n) {
        at(path, f_path[i]);
        beside(path2, path, "new", i);
        if (keep_etc(old, f_path[i], path, path2, f_sha[i])) { ++i; continue; }
        if (!kern) uunlink(path);
        if (urename(path2, path) < 0) return fail(name, "cannot put in place ", f_path[i]);
        ++i;
    }
    if (kern) {
        disk_sync();
        i = 0;
        while (i < f_n) { drop_name(at(path, f_path[i]), i); ++i; }
        if (kern_new) kern_menu = menu_old();
    }
    // links, NEW OLD each: in passes, so that one to another of this
    // package's links is made after it; each as DIR/.pkgln.K renamed over NEW,
    // so a link that cannot be made leaves what was there
    if (make_links(name) < 0) return 0 - 1;
    // what an older version had that this one has not
    if (old) { if (!copied) drop_stale(old); free(old); }
    // (a kernel package's faces, there or gone: GRUB's menu after them)
    if (kern && from_boot()) menu_fonts();
    // its menu lines: an older version's out, these in
    old = slurp(db(path, name, "apps"), 0);
    if (old || m_apps[0]) apps_update(old, m_apps);
    // the records
    new_records();
    put_file(db(path, name, "files"), m_files, ustrlen(m_files));
    put_file(db(path, name, "links"), m_links, ustrlen(m_links));
    put_file(db(path, name, "apps"), m_apps, ustrlen(m_apps));
    put_file(db(path, name, "pkg"), m_pkg, ustrlen(m_pkg));
    // a package fetched over HTTP is not kept
    at(path, "/var/cache/pkg/");
    if (!plan_file[k] && !ustrncmp(file, path, ustrlen(path))) uunlink(file);
    if (progress) uprintf("@done %s\n", name);
    return 0;
}

static void keep() {
    char *av[2], buf[512], *p;
    int pid;
    if (root[0] || !exists("/bin/sync")) return;
    // a system whose / is on a disk (hdNpM: the Pi's, an installed PC's)
    // keeps every change as it is made: nothing to save
    if (uslurp("/proc/mounts", buf, 512) > 0) {
        p = buf;
        while (*p) {
            if (ustarts(p, "hd")) {
                while (*p && *p != ' ') ++p;
                if (ustarts(p, " / ")) return;
            }
            p = next_line(p);
        }
    }
    av[0] = "sync"; av[1] = 0;
    if ((pid = spawn("/bin/sync", 1, av)) >= 0) uwait(pid);
}

// the plan for install NAME|FILE.pkg ...: 0, or -1 having said why
static int plan_install(int argc, char **argv, int i) {
    char *st;
    int n;
    while (i < argc) {
        n = ustrlen(argv[i]);
        if (n > 4 && !ustrcmp(argv[i] + n - 4, ".pkg")) {
            if (read_meta(argv[i]) < 0) return fail(argv[i], "is not a package", 0);
            st = dup(m_pkg);
            if (add_plan(st, dup(argv[i]), 1) < 0) return 0 - 1;
        } else if (want(argv[i], 1, 0) < 0) return 0 - 1;
        ++i;
    }
    return 0;
}

static int base_first(int up, int argc, char **argv, int i);

static int install(int argc, char **argv, int i) {
    char name[256], ver[256], arch[16];
    int k, total;
    nplan = 0;
    if (plan_install(argc, argv, i) < 0) return 1;
    if (base_first(0, argc, argv, i) < 0) return 1;
    total = 0;
    k = 0;
    while (k < nplan) { total = total + kb_of(plan_st[k]); ++k; }
    if (dry) {
        k = 0;
        while (k < nplan) {
            field(plan_st[k], "name", name, 256);
            field(plan_st[k], "version", ver, 256);
            field(plan_st[k], "arch", arch, 16);
            if (progress) uprintf("@need %s %s %s %d\n", name, ver, arch, kb_of(plan_st[k]));
            else uprintf("%s %s (%s) %d KB\n", name, ver, arch, kb_of(plan_st[k]));
            ++k;
        }
        if (progress) uprintf("@total %d\n", total); else uprintf("%d KB in all\n", total);
        return 0;
    }
    if (hold_back() < 0) return 1;
    fix_once();
    kb_total = total;
    kb_done = bytes_done = 0;
    k = 0;
    while (k < nplan) { if (install_one(k) < 0) return 1; ++k; }
    keep();
    return 0;
}

// ---------------------------------------------------------------- removing

// the names one pkg remove takes away together: one of them may depend on
// another (the desktop's Packages window removes a group with its members)
static char **going;
static int ngoing;
static int is_going(char *name) {
    int k;
    k = 0;
    while (k < ngoing) { if (!ustrcmp(going[k], name)) return 1; ++k; }
    return 0;
}

static int remove_one(char *name) {
    char *names[MAXPKG], *s, *p, v[LINEW], path[PATHW], w[PATHW], u[PATHW], hex[72], *av[3], *q;
    int n, k, kept, sz;
    if (!(s = installed(name))) return fail(name, "is not installed", 0);
    if (!force && by_copy(name))
        return fail(name, "was copied here by the installer (c4si), whose list of its files can have yours in it: pkg install it first, then remove it", " (-f removes every file listed)");
    // nothing installed depends on it: on its name, or on one it provides
    // (zork depends on frotz, which frotz-32 provides)
    field(s, "provides", u, PATHW);
    n = installed_all(names);
    k = 0;
    while (k < n && !force) {
        if (ustrcmp(names[k], name) && !is_going(names[k]) && (p = installed(names[k]))) {
            field(p, "depends", v, LINEW);
            sz = in_list(v, name);
            if (!sz) { q = u; while (word(&q, w, PATHW)) if (in_list(v, w)) sz = 1; }
            if (sz) { ustpcpy(ustpcpy(w, names[k]), " depends on it"); return fail(name, w, " (-f to remove it anyway)"); }
        }
        ++k;
    }
    // -n: what would go, nothing done (until 2026-12-30 -n was not heard here,
    // and the package went)
    if (dry) {
        field(s, "version", v, LINEW);
        field(s, "arch", w, PATHW);
        field(s, "size", u, PATHW);
        sz = (uatoi(u) + 1023) / 1024;
        if (progress) uprintf("@remove %s %s %s %d\n", name, v, w, sz);
        else uprintf("%s %s (%s) %d KB: would be removed\n", name, v, w, sz);
        return 0;
    }
    // its service off first
    if (field(s, "service", v, LINEW) && v[0] && !root[0]) {
        ustpcpy(ustpcpy(path, "/bin/"), v);
        av[0] = v; av[1] = "off"; av[2] = 0;
        if (exists(path) && (k = spawn(path, 2, av)) >= 0) uwait(k);
    }
    if (progress) uprintf("@pkg %s 0\n", name); else uprintf("%s: removing %s\n", me, name);
    kept = 0;
    // links, then files; a file changed since it was installed is kept
    k = 0;
    while (k < 2) {
        if ((p = slurp(db(path, name, k ? "files" : "links"), 0))) {
            while (*p) {
                if (word(&p, w, PATHW)) {
                    unesc(u, w, PATHW);
                    at(path, u);
                    if (k) {
                        word(&p, w, PATHW); sz = uatoi(w);
                        word(&p, w, PATHW);
                        if (!force && ustrcmp(w, "-") && sha_file(path, hex) >= 0 && ustrcmp(hex, w)) {
                            if (!progress) uprintf("%s: kept %s: changed since it was installed\n", me, u);
                            ++kept;
                            p = next_line(p);
                            continue;
                        }
                    }
                    uunlink(path);
                    // its directories, as far up as they are empty
                    n = ustrlen(path);
                    while (n > ustrlen(root) + 1) {
                        while (n > 0 && path[n] != '/') --n;
                        path[n] = 0;
                        if (n <= ustrlen(root) + 1 || uunlink(path) < 0) break;
                    }
                }
                p = next_line(p);
            }
        }
        ++k;
    }
    if ((p = slurp(db(path, name, "apps"), 0)) && p[0]) apps_update(p, 0);
    uunlink(db(path, name, "files"));
    uunlink(db(path, name, "links"));
    uunlink(db(path, name, "apps"));
    uunlink(db(path, name, "pkg"));
    if (progress) uprintf("@done %s\n", name);
    return 0;
}

// ---------------------------------------------------------------- listing

static void show_line(char *st, int inst) {
    char n[256], v[256], a[16], s[LINEW];
    field(st, "name", n, 256);
    field(st, "version", v, 256);
    field(st, "arch", a, 16);
    field(st, "summary", s, LINEW);
    uprintf("%s%s:%s %s  %s\n", inst ? "i " : "  ", n, a, v, s);
}

static int list(int all) {
    char *names[MAXPKG], *s, n[256];
    int k, c;
    if (!all) {
        c = installed_all(names);
        k = 0;
        while (k < c) { if ((s = installed(names[k]))) show_line(s, 1); ++k; }
        return 0;
    }
    read_index();
    k = 0;
    while (k < nidx) {
        field(idx_st[k], "name", n, 256);
        s = installed(n);
        show_line(idx_st[k], s != 0);
        ++k;
    }
    return 0;
}

static int lower_has(char *s, char *w) {
    int n, k;
    n = ustrlen(w);
    while (*s) {
        k = 0;
        while (k < n && s[k] && utolower(s[k]) == utolower(w[k])) ++k;
        if (k == n) return 1;
        ++s;
    }
    return 0;
}

static int search(char *w) {
    char n[256], s[LINEW], *i;
    int k;
    read_index();
    k = 0;
    while (k < nidx) {
        field(idx_st[k], "name", n, 256);
        field(idx_st[k], "summary", s, LINEW);
        if (lower_has(n, w) || lower_has(s, w)) { i = installed(n); show_line(idx_st[k], i != 0); }
        ++k;
    }
    return 0;
}

// pkg show [NAME...] (plan-pkggui P1): everything a program needs to show
// the packages -- the desktop's Packages window -- in one run. First
//   @system ARCH compat32 0|1 uid N
//   @index REPO STATE SERIAL AGE [WHY]   a line a repository
// STATE: fetched; kept (its kept copy, fresh enough, or -C); old (the kept
// copy, the repository not answering: WHY says what it said); dir (a
// directory's); none (no INDEX: WHY). SERIAL - where there is none; AGE the
// seconds since it was fetched, -1 where that is not known. Then a stanza
// each, a blank line after it: each name's newest in the repositories, as its
// INDEX has it, with
//   repo: URL
//   fits: yes | compat32 | no   (installs here; as a 32-bit program on the
//                                64-bit system; not on this system)
//   installed: VERSION | disk   (disk: the boot disk is made of it)
//   held: yes                   (by pkg revert)
// then each installed package no repository has, its record's +PKG, with
// "repo: -". NAMEs given: only those named, or that provide one of them.
static int show_wants(char *st, int argc, char **argv, int i) {
    char n[256], v[LINEW];
    if (i >= argc) return 1;
    field(st, "name", n, 256);
    field(st, "provides", v, LINEW);
    while (i < argc) { if (!ustrcmp(n, argv[i]) || in_list(v, argv[i])) return 1; ++i; }
    return 0;
}
static void show_stanza(char *st, char *repo) {
    char n[256], a[16], v[256], *s;
    int k;
    out(st);
    k = ustrlen(st);
    if (k && st[k - 1] != 10) out("\n");
    field(st, "name", n, 256);
    field(st, "arch", a, 16);
    uprintf("repo: %s\n", repo);
    if (!ustrcmp(a, want_arch) || !ustrcmp(a, "all")) out("fits: yes\n");
    else if (arch_fits(st)) out("fits: compat32\n");
    else out("fits: no\n");
    if ((s = installed(n))) { field(s, "version", v, 256); uprintf("installed: %s\n", v); free(s); }
    else if (provided(n)) out("installed: disk\n");
    if (is_held(n)) out("held: yes\n");
    out("\n");
}
static int show(int argc, char **argv, int i) {
    char **nm, **ver, *names[MAXPKG], *s;
    int k, j, best, c;
    long info[TASKINFO_WORDS];
    int self, uid, r;
    read_index();
    self = getpid();
    uid = 0 - 1;
    k = 0;
    while (k < TASKINFO_WORDS) info[k++] = 0;
    k = 0;
    while (utaskinfo(k, info)) { if (info[0] == self) { uid = info[TI_UID]; break; } ++k; }
    uprintf("@system %s compat32 %d uid %d\n", want_arch, compat32(), uid);
    r = 0;
    while (r < nrepo) {
        uprintf("@index %s %s %s %d", repos[r], kept_state[r][0] ? kept_state[r] : "none",
                kept_serial[r][0] ? kept_serial[r] : "-", kept_age[r]);
        if (kept_why[r][0]) uprintf(" %s", kept_why[r]);
        out("\n");
        ++r;
    }
    // each stanza's name and version, once
    nm = malloc((nidx + 1) * sizeof(char *));
    ver = malloc((nidx + 1) * sizeof(char *));
    k = 0;
    while (k < nidx) {
        nm[k] = malloc(256); field(idx_st[k], "name", nm[k], 256);
        ver[k] = malloc(256); field(idx_st[k], "version", ver[k], 256);
        ++k;
    }
    // a name's newest, the first of them where two are the same
    k = 0;
    while (k < nidx) {
        best = 1;
        j = 0;
        while (j < nidx && best) {
            if (j != k && !ustrcmp(nm[j], nm[k])) { c = vercmp(ver[j], ver[k]); if (c > 0 || (c == 0 && j < k)) best = 0; }
            ++j;
        }
        if (best && show_wants(idx_st[k], argc, argv, i)) show_stanza(idx_st[k], repos[idx_repo[k]]);
        ++k;
    }
    // installed, and in no repository
    c = installed_all(names);
    k = 0;
    while (k < c) {
        j = 0;
        while (j < nidx && ustrcmp(nm[j], names[k])) ++j;
        if (j == nidx && (s = installed(names[k]))) {
            if (show_wants(s, argc, argv, i)) show_stanza(s, "-");
            free(s);
        }
        ++k;
    }
    return 0;
}

static int info(char *name) {
    char *s;
    int k, n;
    n = ustrlen(name);
    if (n > 4 && !ustrcmp(name + n - 4, ".pkg")) {
        if (read_meta(name) < 0) return fail(name, "is not a package", 0);
        out(m_pkg);
        return 0;
    }
    if ((s = installed(name))) { out(s); uprintf("installed: yes\n"); return 0; }
    if ((k = find(name, want_arch)) < 0) return fail(name, "is neither installed nor in a repository", 0);
    out(idx_st[k]);
    uprintf("installed: no\n");
    return 0;
}

// a package's file list as pkg files says it: +FILES's lines FL, then
// +LINKS's LN. Each path; LONG (-l): a file's size after it, a link's
// target ("NEW -> PATH"); -P: "@file PATH SIZE" and "@link NEW PATH", the
// paths as +FILES writes them (\040 for a space: one word each)
static int files_long;            // pkg files -l
static void files_out(char *fl, char *ln) {
    char w[PATHW], z[PATHW], u[PATHW], v[PATHW], *p;
    p = fl;
    while (p && *p) {
        if (word(&p, w, PATHW)) {
            word(&p, z, PATHW);
            if (progress) uprintf("@file %s %s\n", w, z);
            else { unesc(u, w, PATHW); if (files_long) uprintf("%s %s\n", u, z); else uprintf("%s\n", u); }
        }
        p = next_line(p);
    }
    p = ln;
    while (p && *p) {
        if (word(&p, w, PATHW)) {
            word(&p, z, PATHW);
            if (progress) uprintf("@link %s %s\n", w, z);
            else {
                unesc(u, w, PATHW);
                if (files_long) { unesc(v, z, PATHW); uprintf("%s -> %s\n", u, v); } else uprintf("%s\n", u);
            }
        }
        p = next_line(p);
    }
}

// -P's first line: whose list, its version, and where it came from
// (installed: the records; list: the repository's file list; package: the
// package itself, read where it lies)
static void files_head(char *st, char *from) {
    char n[256], v[256];
    if (!progress) return;
    field(st, "name", n, 256);
    field(st, "version", v, 256);
    uprintf("@files %s %s %s\n", n, v, from);
}

// NAME's files where it is not installed (plan-pkggui P2): its file list in
// the repository -- NAME_VERSION_ARCH.files beside the package, whose SHA-256
// is the INDEX's files-sha256: -- fetched once into the cache and taken from
// there while it is still the INDEX's; a directory's package read where it
// lies when it has no list (a set from before the lists, on a CD or a disk)
static int files_repo(char *name) {
    char file[PATHW], rel[PATHW], path[PATHW], d[PATHW], want[80], hex[72], *b, *l;
    int k, r, len, has;
    if ((k = find(name, want_arch)) < 0) return fail(name, "is neither installed nor in a repository", 0);
    r = idx_repo[k];
    field(idx_st[k], "file", file, PATHW);
    len = ustrlen(file);
    if (len < 5 || ustrcmp(file + len - 4, ".pkg")) return fail(name, "has no package file in its INDEX", 0);
    ustrcpy(rel, file);
    ustrcpy(rel + len - 4, ".files");
    has = field(idx_st[k], "files-sha256", want, 80) && ustrlen(want) == 64;
    if (!is_http(repos[r])) {
        upathjoin(path, PATHW, repos[r], rel);
        if (!has || !exists(path)) {
            upathjoin(path, PATHW, repos[r], file);
            if (!exists(path) && !ustrncmp(repos[r], "/mnt/c4pc", 9)) boot_disc();
            if (read_meta(path) < 0) return fail(path, "is not a package", 0);
            files_head(idx_st[k], "package");
            files_out(m_files, m_links);
            return 0;
        }
    } else {
        if (!has) return fail(name, "has no file list in its repository (a set from before 2026-12-30): its files are known once it is installed", 0);
        // kept from before, where it is still the one INDEX names
        b = rel + ustrlen(rel);
        while (b > rel && b[-1] != '/') --b;
        path[0] = 0;
        if (fetch_dir(d, "/var/cache/pkg")) upathjoin(path, PATHW, d, b);
        if (!path[0] || sha_file(path, hex) < 0 || ustrcmp(hex, want))
            if (fetch(r, rel, path) < 0) return 0 - 1;
    }
    if (has && (sha_file(path, hex) < 0 || ustrcmp(hex, want))) {
        if (is_http(repos[r])) uunlink(path);
        return fail(name, "its file list is not the one INDEX names (files-sha256)", 0);
    }
    if (!(b = slurp(path, 0))) return fail(path, "cannot be read", 0);
    // +FILES's lines, then a line "+LINKS", then +LINKS's
    l = b;
    while (*l && ustrncmp(l, "+LINKS\n", 7)) l = next_line(l);
    if (*l) { *l = 0; l = l + 7; }
    files_head(idx_st[k], "list");
    files_out(b, l);
    free(b);
    return 0;
}

static int files(char *name) {
    char path[PATHW], *s;
    if (!(s = installed(name))) return files_repo(name);
    files_head(s, "installed");
    files_out(slurp(db(path, name, "files"), 0), slurp(db(path, name, "links"), 0));
    free(s);
    return 0;
}

static int owner(char *want_path) {
    char *names[MAXPKG], path[PATHW], *s, *p, w[PATHW], u[PATHW];
    int n, k, j;
    n = installed_all(names);
    k = 0;
    while (k < n) {
        j = 0;
        while (j < 2) {
            if ((s = slurp(db(path, names[k], j ? "links" : "files"), 0))) {
                p = s;
                while (*p) {
                    if (word(&p, w, PATHW)) { unesc(u, w, PATHW); if (!ustrcmp(u, want_path)) { uprintf("%s\n", names[k]); return 0; } }
                    p = next_line(p);
                }
            }
            ++j;
        }
        ++k;
    }
    return fail(want_path, "belongs to no package", 0);
}

static int base_will(char *name, char *v);

static int verify(char *only) {
    char *names[MAXPKG], path[PATHW], *s, *p, w[PATHW], u[PATHW], hex[72], bn[256], bv[256], ln[256], lv[256];
    int n, k, sz, bad, got;
    long st[4];
    int hb, hl;
    n = installed_all(names);
    bad = 0;
    k = 0;
    while (k < n) {
        if ((!only || !ustrcmp(only, names[k])) && (s = slurp(db(path, names[k], "files"), 0))) {
            p = s;
            while (*p) {
                if (word(&p, w, PATHW)) {
                    unesc(u, w, PATHW);
                    word(&p, w, PATHW); sz = uatoi(w);
                    word(&p, w, PATHW);
                    got = ustrcmp(w, "-") ? sha_file(at(path, u), hex) : -2;
                    if (got == -2) { got = ustat(at(path, u), st) >= 0 ? st[1] : 0 - 1; ustrcpy(hex, "-"); }
                    if (got < 0) { uprintf("%s: %s is missing\n", names[k], u); ++bad; }
                    else if (got != sz || ustrcmp(hex, w)) { uprintf("%s: %s has changed\n", names[k], u); ++bad; }
                }
                p = next_line(p);
            }
        }
        ++k;
    }
    // ... and none needs a newer base than the one installed (needs-base:;
    // one installed with -f, or by a pkg from before it); an ix32 package's
    // on the 64-bit system, a newer lib32
    nplan = 0;
    nvisit = 0;
    hb = base_will(bn, bv);
    hl = 0;
    if (sizeof(long) == 8 && installed_as("lib32", ln) && (s = installed(ln))) { field(s, "version", lv, 256); free(s); hl = lv[0] != 0; }
    if (hb || hl) {
        k = 0;
        while (k < n) {
            if ((!only || !ustrcmp(only, names[k])) && (s = installed(names[k]))) {
                if (field(s, "needs-base", w, PATHW) && w[0]) {
                    if (!is32on64(s)) {
                        if (hb && vercmp(bv, w) < 0) { uprintf("%s: needs base %s or newer, and %s is %s: pkg upgrade %s\n", names[k], w, bn, bv, bn); ++bad; }
                    } else if (hl && vercmp(lv, w) < 0) { uprintf("%s: needs lib32 %s or newer, and %s is %s: pkg upgrade %s\n", names[k], w, ln, lv, ln); ++bad; }
                }
                free(s);
            }
            ++k;
        }
    }
    if (!bad && !progress) uprintf("%s: every file is as it was installed\n", me);
    return bad ? 1 : 0;
}

// is what NAME installed what the package of the stanza ST is, but for its
// version (content:, tools/mkpkg.py): the SHA-256 of its +PKG without the
// version line, +FILES, +LINKS and +APPS, as the records have them
static int same_content(char *name, char *st) {
    char want[72], hex[72], path[PATHW], *b, *p, *q;
    int k;
    if (!field(st, "content", want, 72) || !want[0]) return 0;
    sh_init();
    if (!(b = slurp(db(path, name, "pkg"), 0))) return 0;
    p = b;
    while (*p) { q = next_line(p); if (!ustarts(p, "version: ")) sh_add(p, q - p); p = q; }
    free(b);
    k = 1;
    while (k < 4) {
        if ((b = slurp(db(path, name, rec_ext[k] + 1), 0))) { sh_add(b, ustrlen(b)); free(b); }
        ++k;
    }
    sh_end(hex);
    return !ustrcmp(hex, want);
}

// the installed package that is NAME, or provides it: into O, or 0
static int installed_as(char *name, char *o) {
    char *names[MAXPKG], *s, v[256];
    int n, k;
    if ((s = installed(name))) { free(s); ustrcpy(o, name); return 1; }
    n = installed_all(names);
    k = 0;
    while (k < n) {
        if ((s = installed(names[k]))) {
            field(s, "provides", v, 256);
            free(s);
            if (in_list(v, name)) { ustrcpy(o, names[k]); return 1; }
        }
        ++k;
    }
    return 0;
}
// NAME, installed, into the plan where a repository has it newer (and it is
// one of the ONLY named, if any are), what it depends on before it: a
// package's links can be to files only the newer one of those has
static void up_add(char *name, int nonly, char **only, int deep) {
    char *s, *p, v[256], w[256], a[16], deps[LINEW];
    int j;
    j = 0;
    while (j < nonly && ustrcmp(only[j], name)) ++j;
    if ((nonly && j == nonly) || deep > 8 || planned(name)) return;
    if (is_held(name)) { held_note(); return; }
    if (!(s = installed(name))) return;
    field(s, "version", v, 256);
    field(s, "arch", a, 16);
    free(s);
    if ((j = find(name, a)) < 0) return;
    field(idx_st[j], "version", w, 256);
    if (vercmp(w, v) <= 0 || same_content(name, idx_st[j])) return;
    field(idx_st[j], "depends", deps, LINEW);
    p = deps;
    while (word(&p, w, 256)) if (!is_guard(w) && installed_as(w, v)) up_add(v, nonly, only, deep + 1);
    add_plan(idx_st[j], 0, 0);
}

static void plan_upgrade(int argc, char **argv, int i) {
    char *names[MAXPKG];
    int n, k;
    n = installed_all(names);
    k = 0;
    while (k < n) { up_add(names[k], argc - i, argv + i, 0); ++k; }
}

// ---------------------------------------------------------------- the base a package needs

// A package's programs import names from base's libraries (/lib/*.c4s),
// and a base older than they were built for may not have them: the loader
// then refuses the program ("needs 'posix_memalign', which none of its
// libraries has"). So a package says the oldest base that has all it
// imports (needs-base:, tools/pkgabi.py), and the plan is held against the
// base there will be: the one in the plan, else the one installed (under
// ROOT). Too old, a newer base and what it needs (the kernel) go first.
// A system with no record of its base -- a live disk, a blank target -- is
// not held: nothing says which base it has.

// the highest needs-base: of the plan into NEED, and whose into WHO: 1 if any
static int plan_needs(char *need, char *who) {
    char v[256];
    int k;
    need[0] = 0;
    k = 0;
    while (k < nplan) {
        // (an ix32 package's on the 64-bit system: lib32's, which comes with it)
        if (!is32on64(plan_st[k]) && field(plan_st[k], "needs-base", v, 256) && v[0] && (!need[0] || vercmp(v, need) > 0)) {
            ustrcpy(need, v);
            field(plan_st[k], "name", who, 256);
        }
        ++k;
    }
    return need[0] != 0;
}

// the base there will be: the plan's, else the installed one. Its name into
// NAME and version into V; 0 where there is none
static int base_will(char *name, char *v) {
    char p[256], *s;
    int k;
    k = 0;
    while (k < nplan) {
        field(plan_st[k], "provides", p, 256);
        if (in_list(p, "base")) { field(plan_st[k], "name", name, 256); field(plan_st[k], "version", v, 256); return 1; }
        ++k;
    }
    if (!installed_as("base", name) || !(s = installed(name))) return 0;
    field(s, "version", v, 256);
    free(s);
    return v[0] != 0;
}

// is the answer to a [Y/n] question yes
static int ask_yes() {
    char ln[32], *p;
    int n;
    n = uread(STDIN, ln, 31);
    if (n < 0) n = 0;
    ln[n] = 0;
    p = ln;
    while (*p == ' ') ++p;
    return *p != 'n' && *p != 'N';
}

// UP: the plan is an upgrade's (else an install's, of ARGV from I). 0 with
// the plan as it should be, or -1 having said why not
// a line for each package of the plan that needs a newer base than HAVE:
// why base BNAME W goes first, or (-f) that it is installed without it
static void base_why(char *bname, char *have, char *w) {
    char v[256], n[256];
    int k;
    if (progress) return;
    k = 0;
    while (k < nplan) {
        if (field(plan_st[k], "needs-base", v, 256) && v[0] && vercmp(v, have) > 0) {
            field(plan_st[k], "name", n, 256);
            if (force) uprintf("%s: warning: %s needs base %s or newer, and this system has %s %s: installed anyway (-f),\n"
                               "  but its programs may not start until %s is upgraded (pkg upgrade %s)\n", me, n, v, bname, have, bname, bname);
            else uprintf("%s: %s %s first: %s needs base %s (this system has %s)\n", me, bname, w, n, v, have);
        }
        ++k;
    }
}

static int base_first(int up, int argc, char **argv, int i) {
    char need[256], who[256], bname[256], have[256], w[256], msg[LINEW];
    int k;
    if (!plan_needs(need, who) || !base_will(bname, have) || vercmp(have, need) >= 0) return 0;
    // -f: on anyway, as the install that showed the need was (mc on the base
    // of 2026-12-16), but said
    if (force) { base_why(bname, have, ""); return 0; }
    ustpcpy(ustpcpy(ustpcpy(ustpcpy(ustpcpy(msg, "needs base "), need), " or newer, and this system has "), bname), " ");
    ustrcat(msg, have);
    if (is_held(bname)) {
        ustrcat(msg, ", held at ");
        ustrcat(msg, held_set(w));
        return fail(who, msg, " by pkg revert: pkg revert --undo first (-f to install it anyway)");
    }
    k = find(bname, want_arch);
    if (k >= 0) field(idx_st[k], "version", w, 256);
    if (k < 0 || vercmp(w, need) < 0) {
        ustrcat(msg, ": no repository has a new enough one");
        if (k >= 0) { ustrcat(msg, " (the newest is "); ustrcat(msg, w); ustrcat(msg, ")"); }
        return fail(who, msg, " (-f to install it anyway)");
    }
    // -y, -n and -P (the installer, the desktop: their -n plan shows base) go on
    if (!yes && !dry && !progress) {
        if (!someone()) { ustrcat(msg, ": pkg upgrade "); ustrcat(msg, bname); ustrcat(msg, " first, or -y to have it done first"); return fail(who, msg, " (-f to install it anyway)"); }
        base_why(bname, have, w);
        uprintf("  Upgrade %s to %s first (and what it needs, the kernel among them)? [Y/n] ", bname, w);
        if (!ask_yes()) { ustrcat(msg, ": pkg upgrade "); ustrcat(msg, bname); ustrcat(msg, " first"); return fail(who, msg, " (-f to install it anyway)"); }
    } else base_why(bname, have, w);
    // base and what it needs, then the plan again after them
    nplan = 0;
    nvisit = 0;
    up_add(bname, 0, 0, 0);
    if (!base_will(bname, have) || vercmp(have, need) < 0) return fail(who, msg, ": base could not be planned before it");
    if (up) plan_upgrade(argc, argv, i);
    else if (plan_install(argc, argv, i) < 0) return 0 - 1;
    return 0;
}

static int upgrade(int argc, char **argv, int i) {
    char v[256], w[256], a[16], old[256], *s;
    int k;
    nplan = 0;
    plan_upgrade(argc, argv, i);
    if (base_first(1, argc, argv, i) < 0) return 1;
    if (!nplan) { if (!dry) fix_once(); if (!progress) uprintf("%s: nothing to upgrade\n", me); return 0; }
    if (dry) {
        k = 0;
        while (k < nplan) {
            field(plan_st[k], "name", v, 256); field(plan_st[k], "version", w, 256); field(plan_st[k], "arch", a, 16);
            if (progress) uprintf("@need %s %s %s %d\n", v, w, a, kb_of(plan_st[k])); else uprintf("%s %s (%s) %d KB\n", v, w, a, kb_of(plan_st[k]));
            ++k;
        }
        return 0;
    }
    if (hold_back() < 0) return 1;
    // at a terminal: what will be upgraded, and a yes first (-y: none asked;
    // a script, ssh HOST pkg upgrade, -P: as before, on with no question)
    if (!yes && !progress && someone()) {
        uprintf("%s: %d package%s to upgrade:\n", me, nplan, nplan == 1 ? "" : "s");
        k = 0;
        while (k < nplan) {
            field(plan_st[k], "name", v, 256); field(plan_st[k], "version", w, 256); field(plan_st[k], "arch", a, 16);
            if ((s = installed(v))) { field(s, "version", old, 256); free(s); } else ustrcpy(old, "(new)");
            uprintf("  %s:%s %s -> %s (%d KB)\n", v, a, old, w, kb_of(plan_st[k]));
            ++k;
        }
        if (nheld) uprintf("  (%d more wait for the new kernel: after the restart, pkg upgrade again)\n", nheld);
        uprintf("Upgrade %s? [Y/n] ", nplan == 1 ? "it" : "them");
        if (!ask_yes()) { uprintf("%s: nothing upgraded\n", me); nheld = 0; return 0; }
    }
    fix_once();
    kb_total = 0; kb_done = bytes_done = 0;
    k = 0;
    while (k < nplan) { kb_total = kb_total + kb_of(plan_st[k]); ++k; }
    k = 0;
    while (k < nplan) { if (install_one(k) < 0) return 1; ++k; }
    keep();
    return 0;
}

// ---------------------------------------------------------------- reverting

// pkg revert SET (plan-pkghistory.md H3): every installed package back to
// its version in SET, a set a repository keeps (sets/SET/INDEX, signed as
// INDEX is; tools/pkgsets.py), named by sets/LIST. A whole set, never one
// package: base, the kernel's calls, pkg-new-first and -second and the
// libraries in base were made and tested together. (One package can still
// go back by hand: pkg install FILE.pkg, -f.)
// - Each installed package whose version in SET differs is installed at
//   SET's; one whose content: is SET's already is left. One SET has not
//   (build-32 in a set before it was made) is kept, and listed (decision 2);
//   one SET has and is not installed: nothing.
// - The order is an upgrade's turned round: base first, the kernel last. An
//   older base needs no more system calls than the running, newer kernel
//   has, so nothing waits (hold_back is not asked); then the older kernel
//   goes in, the newer kept beside it as NAME.old, and the restart is asked
//   for as an upgrade asks.
// - What SET has is held there after (holds, above).
// - A set made before pkg revert: its base's pkg has none, nor holds (its
//   base stanza says no pkg-has: revert). Once there, the machine stays back
//   only until someone runs pkg upgrade, which brings it forward as ever:
//   said before going.
// A set's INDEX is asked for by name, so its serial is not held against
// the serials kept (serials, above), nor kept.

// repository R's sets/LIST, read: its text, or 0
static char *sets_list(int r) {
    char path[PATHW];
    if (fetch(r, "sets/LIST", path) < 0) return 0;
    return slurp(path, 0);
}

// LIST's line L, STAMP COMMIT BASE-VERSION PACKAGES: its set's name
// (STAMP-COMMIT) into O; 1 if that is S, or its STAMP or COMMIT (S 0: any)
static int set_is(char *l, char *s, char *o) {
    char st[32], c[64];
    o[0] = 0;
    if (!word(&l, st, 32) || !word(&l, c, 64)) return 0;
    ustpcpy(ustpcpy(ustpcpy(o, st), "-"), c);
    return !s || !ustrcmp(s, o) || !ustrcmp(s, st) || !ustrcmp(s, c);
}

// pkg revert: the sets each repository keeps, newest first
static int revert_list() {
    char hs[PATHW], nm[PATHW], bv[256], n[32], *b, *p, *q, *mark;
    int r, any, first;
    read_conf();
    held_set(hs);
    any = 0;
    r = 0;
    while (r < nrepo) {
        if ((b = sets_list(r))) {
            uprintf("%s:\n", repos[r]);
            p = b;
            first = 1;
            while (*p) {
                q = p;
                if (set_is(q, 0, nm)) {
                    word(&q, bv, 256); word(&q, bv, 256);      // past STAMP and COMMIT
                    word(&q, bv, 256); word(&q, n, 32);
                    mark = "";
                    if (!ustrcmp(nm, hs)) mark = "  <- held here (pkg revert)";
                    else if (first) mark = hs[0] ? "  (the newest)" : "  <- the newest";
                    uprintf("  %s  base %s, %s packages%s\n", nm, bv, n, mark);
                    first = 0;
                    any = 1;
                }
                p = next_line(p);
            }
            free(b);
        }
        ++r;
    }
    if (!any) { uprintf("%s: no repository keeps its old sets (sets/LIST)\n", me); return 1; }
    if (!hs[0]) uprintf("pkg revert SET puts every installed package back to its version there\n");
    return 0;
}

// the stanza of the set read named NAME exactly: its index, or -1
static int in_set(char *name) {
    char v[256];
    int k;
    k = 0;
    while (k < nidx) { field(idx_st[k], "name", v, 256); if (!ustrcmp(v, name)) return k; ++k; }
    return 0 - 1;
}

// the plan as a revert takes it: base first, the kernel last
static void revert_order() {
    char p[256], *st, *f;
    int k, j;
    k = 0;
    while (k < nplan) {
        field(plan_st[k], "provides", p, 256);
        if (in_list(p, "base")) {
            st = plan_st[k]; f = plan_file[k];
            j = k;
            while (j > 0) { plan_st[j] = plan_st[j - 1]; plan_file[j] = plan_file[j - 1]; --j; }
            plan_st[0] = st; plan_file[0] = f;
        }
        ++k;
    }
    k = nplan - 1;
    while (k >= 0) {
        if (is_kernel(plan_st[k])) {
            st = plan_st[k]; f = plan_file[k];
            j = k;
            while (j < nplan - 1) { plan_st[j] = plan_st[j + 1]; plan_file[j] = plan_file[j + 1]; ++j; }
            plan_st[nplan - 1] = st; plan_file[nplan - 1] = f;
        }
        --k;
    }
}

static int revert(char *want_set) {
    char set[PATHW], rel[PATHW], path[PATHW], v[256], w[256], a[16], bname[256], kept[LINEW], *names[MAXPKG], *b, *p, *s, *hb, *h;
    int r, k, j, n, nk, total, found;
    if (ustrlen(want_set) > 64 || !want_set[0] || want_set[0] == '-') return fail(want_set, "is not a set's name (pkg revert lists them)", 0);
    read_conf();
    // the repository that keeps it
    found = 0 - 1;
    r = 0;
    while (r < nrepo && found < 0) {
        if ((b = sets_list(r))) {
            p = b;
            while (*p && found < 0) { if (set_is(p, want_set, set)) found = r; p = next_line(p); }
            free(b);
        }
        ++r;
    }
    if (found < 0) return fail(want_set, "no repository keeps that set (pkg revert lists those it does)", 0);
    r = found;
    ustpcpy(ustpcpy(ustpcpy(rel, "sets/"), set), "/INDEX");
    nidx = 0;
    if (index_from(r, rel, 0) < 0 || !nidx) return fail(set, "its INDEX could not be read: nothing reverted", 0);
    // a set from before pkg revert: said
    if (installed_as("base", bname) && (k = in_set(bname)) >= 0 && (!field(idx_st[k], "pkg-has", w, 256) || !in_list(w, "revert")) && !progress)
        uprintf("%s: %s was made before pkg revert: its pkg has none, and holds nothing.\n"
                "  The machine stays at it only until pkg upgrade, which brings it forward again.\n", me, set);
    // the plan: what SET has at another version; what it has not, kept
    nplan = nvisit = 0;
    kept[0] = 0;
    nk = 0;
    n = installed_all(names);
    hb = malloc(n * 260 + 300);
    h = ustpcpy(ustpcpy(ustpcpy(ustpcpy(hb, set), " "), repos[r]), "\n");
    k = 0;
    while (k < n) {
        if ((s = installed(names[k]))) {
            field(s, "version", v, 256);
            free(s);
            if ((j = in_set(names[k])) < 0) {
                if (ustrlen(kept) < LINEW - 300) { ustrcat(kept, " "); ustrcat(kept, names[k]); }
                ++nk;
            } else {
                h = ustpcpy(ustpcpy(h, names[k]), "\n");
                field(idx_st[j], "version", w, 256);
                if (vercmp(v, w) && !same_content(names[k], idx_st[j]) && add_plan(idx_st[j], 0, 0) < 0) { free(hb); return 0 - 1; }
            }
        }
        ++k;
    }
    revert_order();
    if (nk && !progress) uprintf("%s: kept, as %s has none of %s:%s\n", me, set, nk == 1 ? "it" : "them", kept);
    total = 0;
    k = 0;
    while (k < nplan) { total = total + kb_of(plan_st[k]); ++k; }
    if (dry) {
        k = 0;
        while (k < nplan) {
            field(plan_st[k], "name", v, 256); field(plan_st[k], "version", w, 256); field(plan_st[k], "arch", a, 16);
            if (progress) uprintf("@need %s %s %s %d\n", v, w, a, kb_of(plan_st[k])); else uprintf("%s %s (%s) %d KB\n", v, w, a, kb_of(plan_st[k]));
            ++k;
        }
        if (progress) uprintf("@total %d\n", total); else uprintf("%d KB in all\n", total);
        free(hb);
        return 0;
    }
    // at a terminal: what goes back, and a yes first (as upgrade asks)
    if (nplan && !yes && !progress && someone()) {
        uprintf("%s: %d package%s back to %s:\n", me, nplan, nplan == 1 ? "" : "s", set);
        k = 0;
        while (k < nplan) {
            field(plan_st[k], "name", v, 256); field(plan_st[k], "version", w, 256); field(plan_st[k], "arch", a, 16);
            if ((s = installed(v))) { field(s, "version", bname, 256); free(s); } else ustrcpy(bname, "(new)");
            uprintf("  %s:%s %s -> %s (%d KB)\n", v, a, bname, w, kb_of(plan_st[k]));
            ++k;
        }
        uprintf("Revert %s? [Y/n] ", nplan == 1 ? "it" : "them");
        if (!ask_yes()) { uprintf("%s: nothing reverted\n", me); free(hb); return 0; }
    }
    // held before anything goes in: a revert stopped part way is held too,
    // and pkg revert --undo brings it all forward
    arc_mkdirs(at(path, "/usr/lib/pkg"));
    if (put_file(held_path(path), hb, h - hb) < 0) { free(hb); return fail(path, "cannot be written: nothing reverted", 0); }
    free(hb);
    if (!nplan) { if (!progress) uprintf("%s: every package is %s's already; held there\n", me, set); return 0; }
    reverting = 1;
    fix_once();
    kb_total = total;
    kb_done = bytes_done = 0;
    k = 0;
    while (k < nplan) { if (install_one(k) < 0) return 0 - 1; ++k; }
    keep();
    if (!progress) uprintf("%s: back to %s, and held there: pkg revert --undo brings the newest again\n", me, set);
    return 0;
}

// is this task root (plan-users.md U3: only root may mount the CD, and
// the system's files are root's). libc4ix's uroot is newer than the
// libraries this may run on (the top), so by the task's own record, whose
// TI_EUID an older kernel leaves 0
static int am_root() {
    long info[TASKINFO_WORDS];
    int me, i;
    i = 0; while (i < TASKINFO_WORDS) info[i++] = 0;
    me = getpid();
    i = 0;
    while (utaskinfo(i, info)) { if (info[0] == me) return !info[TI_EUID]; ++i; }
    return 1;
}

// a user's cache, $HOME/.cache/pkg, into user_cache ("" with no HOME)
static void user_cache_find() {
    char **e, *h;
    int n;
    user_cache[0] = 0;
    e = uenviron();
    while (e && *e) {
        if (!ustrncmp(*e, "HOME=", 5)) {
            h = *e + 5;
            n = ustrlen(h);
            while (n > 1 && h[n - 1] == '/') --n;
            if (h[0] == '/' && n < PATHW - 16) {
                memcpy(user_cache, h, n);
                user_cache[n] = 0;
                ustrcat(user_cache, n > 1 ? "/.cache/pkg" : ".cache/pkg");
            }
            return;
        }
        ++e;
    }
}

// ---------------------------------------------------------------- the lock
//
// One pkg at a time changes a system (plan-pkggui P1: the Packages window and
// a Terminal could otherwise both write the records): /usr/lib/pkg/lock, a
// directory, made or found in one call, with "pid" in it saying whose. A
// second pkg is refused, naming the first; the lock of one that has ended (a
// crash, a restart) is taken over. Not with -R: a disk being filled has no
// one else at it, and a pid in its lock would be another boot's.
static char lock_dir[PATHW];
static int lock_held;
static int task_alive(int pid) {
    long info[TASKINFO_WORDS];
    int i;
    i = 0; while (i < TASKINFO_WORDS) info[i++] = 0;
    i = 0;
    while (utaskinfo(i, info)) { if (info[0] == pid) return 1; ++i; }
    return 0;
}
static int lock_take() {
    char pf[PATHW], n[24], *b;
    int pid, tries;
    if (root[0]) return 0;
    arc_mkdirs("/usr/lib/pkg");
    ustrcpy(lock_dir, "/usr/lib/pkg/lock");
    upathjoin(pf, PATHW, lock_dir, "pid");
    tries = 0;
    while (umkdir(lock_dir) < 0) {
        pid = 0;
        if ((b = slurp(pf, 0))) { pid = uatoi(b); free(b); }
        if (pid > 0 && pid != getpid() && task_alive(pid)) {
            uitoa(pid, n);
            return fail(0, "another pkg is changing the packages: pid ", n);
        }
        // made a moment ago, its pid not written yet: a second's grace
        if (pid <= 0 && tries < 2) { umsleep(500); ++tries; continue; }
        // its pkg has ended: taken over
        uunlink(pf);
        uunlink(lock_dir);
        if (++tries > 6) return fail(0, "/usr/lib/pkg/lock cannot be taken", 0);
    }
    // written in place (put_file's work file left by a crash would keep the
    // directory from going)
    uitoa(getpid(), n);
    ustrcat(n, "\n");
    if ((pid = uopen(pf, O_WR | O_CREATE | O_TRUNCATE)) >= 0) { write(pid, n, ustrlen(n)); uclose(pid); }
    lock_held = 1;
    return 0;
}
static void lock_drop() {
    char pf[PATHW];
    if (!lock_held) return;
    upathjoin(pf, PATHW, lock_dir, "pid");
    uunlink(pf);
    uunlink(lock_dir);
    lock_held = 0;
}

// ---------------------------------------------------------------- pkg repo
//
// The public repository's line in /etc/pkg.conf (under ROOT), and the
// comment above it that says how it was chosen. c4si writes the same lines
// on every install (since 2026-12-26, the user: "default to the HTTPS
// source, and allow users to drop it back to HTTP if they need the
// performance"), and an upgrade keeps what pkg repo chose. --https and
// --http put the line where the public one was, else after the last repo
// line (the CD's first: faster, where it is in); --off leaves its comment
// alone, which c4si reads as "not again". Lodestar serves both, http with
// no redirect.
static char *PUB_HTTPS = "repo https://pkgs.jaithe.dev/";
static char *PUB_HTTP = "repo http://pkgs.jaithe.dev/";
static char *MARK_PUB = "# the public repository, https (pkg repo --http: plain http, faster; --off: none)";
static char *MARK_HTTP = "# the public repository, plain http: chosen for speed (pkg repo --https: back to https)";
static char *MARK_OFF = "# the public repository: off (pkg repo --https puts it back)";
// a URL of the public repository's, either way
static int pub_url(char *u) {
    char *h;
    if (!ustrncmp(u, "https://pkgs.jaithe.dev", 23)) h = u + 23;
    else if (!ustrncmp(u, "http://pkgs.jaithe.dev", 22)) h = u + 22;
    else return 0;
    return *h == '/' || *h == ':' || *h == 10 || *h == 13 || !*h;
}
static int pub_line(char *p) {
    while (*p == ' ' || *p == 9) ++p;
    if (ustrncmp(p, "repo", 4) || (p[4] != ' ' && p[4] != 9)) return 0;
    p = p + 4;
    while (*p == ' ' || *p == 9) ++p;
    return pub_url(p);
}
static int pub_mark(char *p) { return !ustrncmp(p, "# the public repository", 23); }
static int is_repo_line(char *p) {
    while (*p == ' ' || *p == 9) ++p;
    return !ustrncmp(p, "repo", 4) && (p[4] == ' ' || p[4] == 9);
}

static int repo_cmd(char *how) {
    char path[PATHW], *b, *p, *q, *o, *nb, *mark, *line;
    int n, k, where, last, len, mode;
    at(path, "/etc/pkg.conf");
    if (!how) {
        read_conf();
        if (!nrepo) { uprintf("%s: no repositories (%s has no repo line)\n", me, path); return 1; }
        n = 0; k = 0;
        while (k < nrepo) {
            uprintf("repo %s%s\n", repos[k], pub_url(repos[k]) ? (is_https(repos[k]) ? "   (the public repository, https)" : "   (the public repository, plain http)") : "");
            if (pub_url(repos[k])) n = 1;
            ++k;
        }
        if (ca_file) uprintf("ca %s\n", ca_file);
        if (!n) uprintf("%s: the public repository is not asked (pkg repo --https adds it)\n", me);
        return 0;
    }
    if (!ustrcmp(how, "--https")) mode = 1;
    else if (!ustrcmp(how, "--http")) mode = 2;
    else if (!ustrcmp(how, "--off")) mode = 0;
    else return usage();
    if (!(b = slurp(path, &n))) { b = dup(""); n = 0; }
    nb = malloc(n + 512);
    // the public lines and their comments out, where the first was noted
    o = nb; where = 0 - 1; last = 0 - 1; p = b;
    while (*p) {
        q = next_line(p);
        if (pub_line(p) || pub_mark(p)) { if (where < 0) where = o - nb; p = q; continue; }
        line = o;
        while (p < q) *o++ = *p++;
        if (o[0 - 1] != 10) *o++ = 10;
        if (is_repo_line(line)) last = o - nb;
    }
    len = o - nb;
    k = where >= 0 ? where : last >= 0 ? last : len;
    mark = mode == 1 ? MARK_PUB : mode == 2 ? MARK_HTTP : MARK_OFF;
    o = malloc(len + 512);
    memcpy(o, nb, k);
    p = ustpcpy(o + k, mark); *p++ = 10;
    if (mode) { p = ustpcpy(p, mode == 1 ? PUB_HTTPS : PUB_HTTP); *p++ = 10; }
    memcpy(p, nb + k, len - k);
    p = p + len - k;
    *p = 0;
    if (dry) { out(o); return 0; }
    if (put_file(path, o, p - o) < 0) return fail(path, "cannot be written", 0);
    if (mode == 1) uprintf("%s: %s: the public repository over https (%s)\n", me, path, PUB_HTTPS + 5);
    else if (mode == 2) uprintf("%s: %s: the public repository over plain http (%s): faster, the INDEX's signature still checked\n", me, path, PUB_HTTP + 5);
    else uprintf("%s: %s: the public repository is not asked (pkg repo --https puts it back)\n", me, path);
    return 0;
}

static int usage() {
    err("usage: pkg [-R ROOT] [--repo DIR|URL]... [--ca FILE] [--arch ix32|ix64] [-P] [-n] [-C] [-y] [-f] [--no-recommends] COMMAND ...\n"
        "  install|add NAME[:ARCH]|FILE.pkg...   remove|del NAME...   upgrade [NAME...]   update   repair\n"
        "  list [-a]   search WORD   info NAME|FILE.pkg   show [NAME...]   files [-l] NAME   owner PATH   verify [NAME]\n"
        "  revert [SET [-n] | --undo]   repo [--https | --http | --off]   selftest [FILE]\n");
    return 2;
}

// the command, once main has checked who may run it
static int run(char *cmd, int argc, char **argv, int i) {
    int r;
    if (!ustrcmp(cmd, "repair")) {
        r = fix_modes();
        if (!progress) uprintf("%s: %d programs made 0755\n", me, r);
        keep();
        return 0;
    }
    if (!ustrcmp(cmd, "install") || !ustrcmp(cmd, "add")) {
        if (i >= argc) return usage();
        r = install(argc, argv, i);
        restart_ask(!r);
        return r;
    }
    if (!ustrcmp(cmd, "remove") || !ustrcmp(cmd, "del")) {
        r = 0;
        if (i >= argc) return usage();
        going = argv + i;
        ngoing = argc - i;
        while (i < argc) { if (remove_one(argv[i]) < 0) r = 1; ++i; }
        if (!dry) keep();
        return r;
    }
    // -f: the hold pkg revert left lifted first (holds)
    if (!ustrcmp(cmd, "upgrade")) { if (force) held_lift(dry); r = upgrade(argc, argv, i); restart_ask(!r); return r; }
    if (!ustrcmp(cmd, "revert")) {
        if (i >= argc) return revert_list();
        if (!ustrcmp(argv[i], "--undo")) {
            if (!held_lift(dry) && !progress) uprintf("%s: nothing is held by pkg revert\n", me);
            r = upgrade(argc, argv, argc);
            restart_ask(!r);
            return r;
        }
        r = revert(argv[i]) < 0;
        restart_ask(!r);
        return r;
    }
    if (!ustrcmp(cmd, "update")) {
        read_index();
        if (!progress) uprintf("%s: %d packages in %d repositories\n", me, nidx, nrepo);
        return nrepo && nidx ? 0 : 1;
    }
    if (!ustrcmp(cmd, "repo")) return repo_cmd(i < argc ? argv[i] : 0);
    if (!ustrcmp(cmd, "show")) return show(argc, argv, i);
    if (!ustrcmp(cmd, "list")) return list(i < argc && !ustrcmp(argv[i], "-a"));
    if (!ustrcmp(cmd, "search") && i < argc) return search(argv[i]);
    if (!ustrcmp(cmd, "info") && i < argc) return info(argv[i]) < 0;
    if (!ustrcmp(cmd, "files") && i < argc && !ustrcmp(argv[i], "-l")) { files_long = 1; ++i; }
    if (!ustrcmp(cmd, "files") && i < argc) return files(argv[i]) < 0;
    if (!ustrcmp(cmd, "owner") && i < argc) return owner(argv[i]) < 0;
    if (!ustrcmp(cmd, "verify")) return verify(i < argc ? argv[i] : 0);
    if (!ustrcmp(cmd, "selftest")) return selftest(i < argc ? argv[i] : 0);
    return usage();
}

int main(int argc, char **argv) {
    char *cmd;
    int i, r, k;
    M32 = (1 << 16);
    M32 = (M32 * M32) - 1;
    if (sizeof(int) == 4) M32 = 0 - 1;
    ustrcpy(want_arch, sizeof(long) == 8 ? "ix64" : "ix32");
    root[0] = 0;
    i = 1;
    while (i < argc && argv[i][0] == '-') {
        if (!ustrcmp(argv[i], "-R") && i + 1 < argc) {
            ustrcpy(root, argv[++i]);
            r = ustrlen(root);
            while (r > 0 && root[r - 1] == '/') root[--r] = 0;
        }
        else if (!ustrcmp(argv[i], "--repo") && i + 1 < argc && nrepo < MAXREPO) repos[nrepo++] = argv[++i];
        else if (!ustrcmp(argv[i], "--ca") && i + 1 < argc) ca_file = argv[++i];
        else if (!ustrcmp(argv[i], "--arch") && i + 1 < argc) ustrcpy(want_arch, argv[++i]);
        else if (!ustrcmp(argv[i], "-P") || !ustrcmp(argv[i], "--progress")) progress = 1;
        else if (!ustrcmp(argv[i], "-n")) dry = 1;
        else if (!ustrcmp(argv[i], "-C") || !ustrcmp(argv[i], "--cached")) cached_only = 1;
        else if (!ustrcmp(argv[i], "-y")) yes = 1;
        else if (!ustrcmp(argv[i], "-f")) force = 1;
        else if (!ustrcmp(argv[i], "--no-recommends")) norec = 1;
        else return usage();
        ++i;
    }
    if (i >= argc) return usage();
    cmd = argv[i++];
    // revert SET -n: its -n comes after SET
    if (!ustrcmp(cmd, "revert") && i + 1 < argc && !ustrcmp(argv[i + 1], "-n")) dry = 1;
    r = root[0] || am_root();
    may_keep = r;
    user_mode = !r;
    if (user_mode) user_cache_find();
    refresh = !ustrcmp(cmd, "update");
    // what changes the system: root's alone, and one pkg at a time. A user
    // may ask what it would do (-n: plan-pkggui P1), and pkg update fetches a
    // user's INDEX into ~/.cache/pkg
    k = !ustrcmp(cmd, "install") || !ustrcmp(cmd, "add") || !ustrcmp(cmd, "remove") || !ustrcmp(cmd, "del") ||
        !ustrcmp(cmd, "upgrade") || !ustrcmp(cmd, "repair") || (!ustrcmp(cmd, "revert") && i < argc) ||
        (!ustrcmp(cmd, "repo") && i < argc && !dry);
    if (!r && ((k && !dry) || !ustrcmp(cmd, "repair") || (!ustrcmp(cmd, "repo") && i < argc && !dry))) {
        if (progress) uprintf("@error - only root may change the packages\n");
        else err("pkg: only root may change the packages\n");
        return 1;
    }
    reading = !(k || refresh) || dry;
    // -C: the kept copies, for a command that changes nothing
    if (cached_only && !reading) {
        if (progress) uprintf("@error - -C is for a command that changes nothing\n");
        else err("pkg: -C is for a command that changes nothing\n");
        return 2;
    }
    find_records(r && !dry);
    if (k && !dry && lock_take() < 0) return 1;
    r = run(cmd, argc, argv, i);
    lock_drop();
    return r;
}
