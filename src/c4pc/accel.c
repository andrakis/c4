/* accel.c -- libjs/accel.js's loader and kit, and C4IX's own accelerators,
 * src/c4ix/accel.mjs: libarc's CRC-32 and its inflater's literal/match
 * loop, which are most of what a boot runs (unpacking the root archive,
 * docs/accel.md 7), and the crypto primitives of SSH and TLS (cxcrypt.c).
 *
 * The modules are built in, where libjs loads the ones its build lists
 * (src/c4bb/images/accel.json): the games' (games/NAME.c, each its
 * games/NAME/c4/accel.mjs in C) and the operating system's, "c4ix", in the
 * order of the full build's list, so that the k-th module's operation i
 * is ACC_BASE + ACC_SLOT * (k + 1) + i as libjs numbers it there.
 *
 * INFO's C4I_ACCEL says the machine has the loader (machine.accel, off
 * with --no-accel), and ACC_FIND gives "c4ix" only while the OS modules'
 * switch is on (machine.osaccel: --no-osaccel, and the guest's ACC_OS).
 *
 * The operations are the modules' line for line: the same bytes written,
 * the same state left behind, and where the C would meet an edge they
 * stop before that turn and the C takes it. Guest memory goes through
 * accel.h's readers and writers; each operation costs one cycle, as on
 * libjs. */
#include "accel.h"

#define ACC_FIND ACC_BASE
#define ACC_OS (ACC_BASE + 1)
#define ACC_SLOT 0x100

/* ---- the kit ---- */
static c4_jmp_buf over_jb[32];           /* where an operation that went on too long goes (acc_over) */
void acc_probe(machine *m, word addr, word len, int write) {
  if (!C4PC_HAS_MMU || !m->vm || len <= 0) return;
  uword last = (uword)addr + (uword)len - 1;
  for (uword x = (uword)addr & ~(uword)4095; ; x += 4096) {
    if ((x >> 12) != 0) mmu_frame(m->mmu, (word)x, write);
    if (((x ^ last) & ~(uword)4095) == 0) break;
  }
}
void acc_args(machine *m, int n, word *a) {
  for (int i = 0; i < n; i++) a[i] = m_ldw(m, (word)((uword)m->sp + (uword)WB * (uword)(n - i)));
}
#if WB == 4                            /* the games' kit: the 32-bit machine's */
u8 *acc_span(machine *m, i32 addr, i32 len, int write) {
  if (len <= 0 || m->dbg_wpw || m->dbg_wpr) return 0;
  if (m->vm) {
    if (((u32)addr >> 12) == 0 || (((u32)addr ^ ((u32)addr + (u32)len - 1)) & ~4095u) != 0) return 0;
    u32 p = (u32)mmu_frame(m->mmu, addr, write);
    return m->u8 + (p | ((u32)addr & 4095));
  }
  if (m->uwin) return 0;
  i32 g = eng_guard_lo(m);
  i64 hi = (u32)g < m->size ? g : (i64)m->size;
  if (addr >= 0x1000 && (i64)addr + len <= hi) return m->u8 + addr;
  return 0;
}

hold_t acc_holds[32];
enum { HOLD_MAX = 1 << 21 };   /* past any screen; 2^24 let the table and its index reach ~384 MB a processor */
static u32 hash32(i32 a, u32 mask) { u32 x = (u32)a; x ^= x >> 16; x *= 0x45d9f3bu; x ^= x >> 16; return x & mask; }
static void hold_index(hold_t *h, u32 i) {
  u32 k = hash32(h->a[i], h->hmask);
  for (;; k = (k + 1) & h->hmask) {
    if (h->hg[k] != h->g) { h->hg[k] = h->g; h->hs[k] = i + 1; return; }
    if (h->a[h->hs[k] - 1] == h->a[i]) { h->hs[k] = i + 1; return; }
  }
}
static void *grow(void *p, u32 n, u32 sz) { return xrealloc(p, (size_t)n * sz); }
void hold_begin(hold_t *h) {
  h->n = 0;
  if (!h->hs) {
    h->cap = 1024; h->a = grow(0, h->cap, 4); h->v = grow(0, h->cap, 4);
    h->hmask = 2047; h->hs = grow(0, 2048, 4); h->hg = xmalloc(2048 * 4);
  }
  if (++h->g == 0) { memset(h->hg, 0, (size_t)(h->hmask + 1) * 4); h->g = 1; }
}
static void hold_room(hold_t *h) {
  if (h->n < h->cap) return;
  h->cap *= 2;
  h->a = grow(h->a, h->cap, 4); h->v = grow(h->v, h->cap, 4);
  /* the index at twice the writes' room, rebuilt */
  u32 size = h->cap * 2;
  free(h->hs); free(h->hg);
  h->hs = grow(0, size, 4); h->hg = xmalloc((size_t)size * 4); h->hmask = size - 1; h->g = 1;
  for (u32 i = 0; i < h->n; i++) hold_index(h, i);
}
void hold_put(hold_t *h, i32 a, i32 v) {
  /* more than any screen's pixels: over, as a reader's loads are */
  if (h->n >= HOLD_MAX) c4_longjmp(over_jb[(h - acc_holds) & 31], 1);
  hold_room(h);
  h->a[h->n] = a; h->v[h->n] = v;
  hold_index(h, h->n);
  h->n++;
}
static i32 hold_find(hold_t *h, i32 a) {
  u32 k = hash32(a, h->hmask);
  for (;; k = (k + 1) & h->hmask) {
    if (h->hg[k] != h->g) return -1;
    if (h->a[h->hs[k] - 1] == a) return (i32)h->hs[k] - 1;
  }
}
void hold_set(hold_t *h, i32 a, i32 v) {
  i32 i = hold_find(h, a);
  if (i >= 0) { h->v[i] = v; return; }
  hold_put(h, a, v);
}
int hold_get(hold_t *h, i32 a, i32 *v) {
  i32 i = hold_find(h, a);
  if (i < 0) return 0;
  *v = h->v[i];
  return 1;
}
void hold_probe(machine *m, hold_t *h, i32 len) {
  u32 page = 0xffffffffu;
  for (u32 i = 0; i < h->n; i++)
    if (((u32)h->a[i] >> 12) != page) { acc_probe(m, h->a[i], len, 1); page = (u32)h->a[i] >> 12; }
}
void hold_write8(machine *m, hold_t *h) {
  RW(w);
  for (u32 i = 0; i < h->n; i++) wr8(&w, h->a[i], h->v[i]);
}
void hold_write32(machine *m, hold_t *h) {
  RW(w);
  for (u32 i = 0; i < h->n; i++) wr32(&w, h->a[i], h->v[i]);
}
static i32 *scr[32][4]; static u32 scr_n[32][4];
i32 *acc_scratch_k(int cpu, int which, u32 n) {
  if (n > scr_n[cpu][which]) {
    u32 k = scr_n[cpu][which] ? scr_n[cpu][which] : 256;
    while (k < n) k *= 2;
    scr[cpu][which] = grow(scr[cpu][which], k, 4); scr_n[cpu][which] = k;
  }
  return scr[cpu][which];
}
#endif /* WB == 4 */

/* ---- CX_CRC32 (crc, buf, len): arc_crc32. Reads only ---- */
static u32 T[256];
static void crc_table(void) {
  if (T[1]) return;
  for (u32 n = 0; n < 256; n++) {
    u32 c = n;
    for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
    T[n] = c;
  }
}
/* the CRC as arc_crc32 has it: the 32-bit word's bits, which on the
 * 64-bit machine are its low 32, zero above (archive.c's & 0xFFFFFFFF) */
static word cx_crc32(machine *m) {
  word a[3]; acc_args(m, 3, a);
  word crc = a[0], buf = a[1], len = a[2];
  if (len <= 0) return crc;
  acc_probe(m, buf, len, 0);
  crc_table();
  rw_t rd; rw_init(&rd, m);
  u32 c = ~(u32)crc;
  for (word i = 0; i < len; i++) c = T[(c ^ (u32)rd8(&rd, (word)((uword)buf + (uword)i))) & 255] ^ (c >> 8);
  return (word)(uword)(u32)~c;
}

/* ---- CX_INFLATE (st): codes(), as far as it safely goes ---- */
static const i32 LBASE[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
  35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
static const i32 LEXT[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const i32 DBASE[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
  257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const i32 DEXT[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
#define MAXBITS 15
#define FASTMASK 511
#define FASTBITS 9
#define WINDOW 32768
#define MATCHMAX 258
#define INMARGIN 16
#define CHUNK 65536

typedef struct {
  rw_t rin, rout, wout, tab, syms;
  i32 bb, bc, ip, il, ib;
  int ok;
} inf_t;

static inline i32 inb(inf_t *s, i32 i) { return rd8(&s->rin, (word)((uword)(u32)s->ib + (uword)(u32)i)); }
/* JavaScript's x << n: the count mod 32, the bits as an int32 */
static inline i32 shl(i32 x, i32 n) { return (i32)((u32)x << (n & 31)); }

/* decode()'s slow path: a long code a bit at a time */
static i32 bits(inf_t *s, i32 need) {
  while (s->bc < need) {
    if (s->ip >= s->il) { s->ok = 0; return 0; }
    s->bb |= shl(inb(s, s->ip++), s->bc);
    s->bc += 8;
  }
  i32 v = s->bb & ((1 << need) - 1);
  s->bb >>= need; s->bc -= need;
  return v;
}
static i32 decode(inf_t *s, i32 fast, i32 count, i32 sym) {
  while (s->bc < FASTBITS && s->ip < s->il) { s->bb |= shl(inb(s, s->ip++), s->bc); s->bc += 8; }
  i32 e = (i32)rdw(&s->tab, (word)fast + WB * (s->bb & FASTMASK));
  if (e && (e & 15) <= s->bc) { i32 l = e & 15; s->bb >>= l; s->bc -= l; return e >> 4; }
  i32 code = 0, first = 0, index = 0;
  for (i32 l = 1; l <= MAXBITS; l++) {
    code |= bits(s, 1);
    if (!s->ok) return -1;
    i32 n = (i32)rdw(&s->tab, (word)count + WB * l);
    if (code - n < first) return (i32)rdw(&s->syms, (word)sym + WB * (index + (code - first)));
    index += n; first += n; first <<= 1; code <<= 1;
  }
  return -10;
}

/* The state is 14 of the program's words (archive.c cx_st), the tables
 * its words: 4 bytes each on the 32-bit machine, 8 on the 64-bit, whose
 * values here all fit in 32 bits (the bit buffer never holds 32) */
static word cx_inflate(machine *m) {
  word a[1]; acc_args(m, 1, a);
  word st = a[0];
  inf_t S, *s = &S;
  rw_t r32; rw_init(&r32, m);
#define ST(k) ((i32)rdw(&r32, st + (k) * WB))
  s->bb = ST(0); s->bc = ST(1); s->ip = ST(2);
  s->il = ST(3);
  i32 op = ST(4);
  i32 oc = ST(5); s->ib = ST(6); i32 ob = ST(7);
  i32 lfast = ST(8), dfast = ST(9);
  i32 lcount = ST(10), lsym = ST(11), dcount = ST(12), dsym = ST(13);
#undef ST
  if (op + MATCHMAX > oc || s->il - s->ip < INMARGIN) return 0;
  /* at most CHUNK of output and of input a time */
  i32 oend = oc < op + CHUNK ? oc : op + CHUNK, iend = s->il < s->ip + CHUNK ? s->il : s->ip + CHUNK;
  i32 wlo = op - WINDOW > 0 ? op - WINDOW : 0;
  acc_probe(m, st, 14 * WB, 1);
  acc_probe(m, s->ib + s->ip, iend - s->ip, 0);
  acc_probe(m, ob + wlo, oend - wlo, 1);
  acc_probe(m, lfast, WB * (FASTMASK + 1), 0); acc_probe(m, dfast, WB * (FASTMASK + 1), 0);
  acc_probe(m, lcount, WB * (MAXBITS + 1), 0); acc_probe(m, dcount, WB * (MAXBITS + 1), 0);
  acc_probe(m, lsym, WB * 288, 0); acc_probe(m, dsym, WB * 30, 0);
  rw_init(&s->rin, m); rw_init(&s->rout, m); rw_init(&s->wout, m);
  rw_init(&s->tab, m); rw_init(&s->syms, m);
  s->ok = 1;

  i32 res = 0;
  for (;;) {
    if (op + MATCHMAX > oend || iend - s->ip < INMARGIN) break;
    i32 sbb = s->bb, sbc = s->bc, sip = s->ip;      /* the turn's start, to stop at */
    /* a literal/length symbol */
    if (s->bc < 16 && s->ip + 2 <= s->il) {
      s->bb = s->bb | shl(inb(s, s->ip), s->bc) | shl(inb(s, s->ip + 1), s->bc + 8); s->ip += 2; s->bc += 16;
    }
    i32 e = (i32)rdw(&s->tab, (word)lfast + WB * (s->bb & FASTMASK)), sym, l;
    if (e && (l = e & 15) <= s->bc) { s->bb >>= l; s->bc -= l; sym = e >> 4; }
    else sym = decode(s, lfast, lcount, lsym);
    if (!s->ok || sym < 0) { s->bb = sbb; s->bc = sbc; s->ip = sip; break; }
    if (sym < 256) { wr8(&s->wout, ob + op, sym); op++; continue; }
    if (sym == 256) { res = 1; break; }
    sym -= 257;
    if (sym >= 29) { s->bb = sbb; s->bc = sbc; s->ip = sip; break; }
    i32 len = LBASE[sym];
    if ((l = LEXT[sym])) len += bits(s, l);
    /* its distance */
    if (s->bc < 16 && s->ip + 2 <= s->il) {
      s->bb = s->bb | shl(inb(s, s->ip), s->bc) | shl(inb(s, s->ip + 1), s->bc + 8); s->ip += 2; s->bc += 16;
    }
    e = (i32)rdw(&s->tab, (word)dfast + WB * (s->bb & FASTMASK));
    if (e && (l = e & 15) <= s->bc) { s->bb >>= l; s->bc -= l; sym = e >> 4; }
    else sym = decode(s, dfast, dcount, dsym);
    if (!s->ok || sym < 0 || sym >= 30) { s->bb = sbb; s->bc = sbc; s->ip = sip; break; }
    i32 dist = DBASE[sym];
    if ((l = DEXT[sym])) dist += bits(s, l);
    if (!s->ok || dist > op) { s->bb = sbb; s->bc = sbc; s->ip = sip; break; }
    /* forward, byte by byte: the same bytes whether or not it overlaps */
    i32 from = ob + op - dist, to = ob + op;
    op += len;
    for (; len > 0; len--) wr8(&s->wout, to++, rd8(&s->rout, from++));
  }
  rw_t w; rw_init(&w, m);
  wrw(&w, st, s->bb); wrw(&w, st + WB, s->bc); wrw(&w, st + 2 * WB, s->ip); wrw(&w, st + 4 * WB, op);
  return res;
}
/* ---- CX_RELOC (blk): C4IX's loader's relocation pass (loader.c reloc_run) ----
 * blk is RB_WORDS words (c4ix_accel.h's RB_*): the code and its length in
 * words, the data and the last byte offset a word may start at, the patch
 * records (type, place, value: three words each) and their count, the
 * three bases, where to note the symbol patches and room there, then two
 * results (written back), and whether only the data's patches are wanted.
 * Patch for patch the C's loop: the first place out of its segment stops
 * the pass there (RB_BAD, the patches before it done, as the C leaves
 * them); a symbol's patch (type >= 0) is noted, its place checked as a
 * code word's; a type below -4 is checked as a data word's and does
 * nothing. Word arithmetic wraps. The kernel runs untranslated, so
 * nothing here faults. Gives 0. */
enum { RB_CODE, RB_CODELEN, RB_DATA, RB_DLAST, RB_PATCHES, RB_N, RB_UBASE, RB_DBASE, RB_DCODE,
       RB_SIDX, RB_SCAP, RB_BAD, RB_NS, RB_DONLY, RB_WORDS };
static word cx_reloc(machine *m) {
  word a[1]; acc_args(m, 1, a);
  word blk = a[0], b[RB_WORDS];
  rw_t rd, wr; rw_init(&rd, m); rw_init(&wr, m);
  for (int i = 0; i < RB_WORDS; i++) b[i] = rdw(&rd, (word)((uword)blk + (uword)WB * (uword)i));
  word code = b[RB_CODE], codelen = b[RB_CODELEN], data = b[RB_DATA], dlast = b[RB_DLAST];
  word pp = b[RB_PATCHES], n = b[RB_N], ubase = b[RB_UBASE], dbase = b[RB_DBASE], dcode = b[RB_DCODE];
  word sidx = b[RB_SIDX], scap = b[RB_SCAP], donly = b[RB_DONLY];
  word bad = -1, ns = 0;
  for (word k = 0; k < n; k++) {
    uword w = (uword)pp + (uword)k * 3 * WB;
    word t = rdw(&rd, (word)w), at = rdw(&rd, (word)(w + WB));
    if (donly && t > -3) continue;
    if (at < 0 || at > (t < -2 ? dlast : codelen - 1)) { bad = k; break; }
    if (t >= 0) {
      if (ns < scap) wrw(&wr, (word)((uword)sidx + (uword)ns * WB), k);
      ns++;
      continue;
    }
    if (t < -4) continue;
    word v = rdw(&rd, (word)(w + 2 * WB));
    if (t == -1) wrw(&wr, (word)((uword)code + (uword)at * WB), (word)((uword)ubase + (uword)v * WB));
    else if (t == -2) wrw(&wr, (word)((uword)code + (uword)at * WB), (word)((uword)dcode + (uword)v));
    else if (t == -3) wrw(&wr, (word)((uword)data + (uword)at), (word)((uword)ubase + (uword)v * WB));
    else wrw(&wr, (word)((uword)data + (uword)at), (word)((uword)dbase + (uword)v));
  }
  wrw(&wr, (word)((uword)blk + (uword)WB * RB_BAD), bad);
  wrw(&wr, (word)((uword)blk + (uword)WB * RB_NS), ns);
  return 0;
}

/* the crypto primitives, CX_SHA256 to CX_GHASH: cxcrypt.c; the checks of
 * signatures, public values only: cxpub.c */
word cx_sha256(machine *m), cx_sha512(machine *m), cx_chacha20(machine *m), cx_poly1305(machine *m),
  cx_aes(machine *m), cx_x25519(machine *m), cx_ed25519_base(machine *m), cx_ed25519_check(machine *m),
  cx_aes_ctr(machine *m), cx_ghash(machine *m), cx_rsa_pub(machine *m), cx_ecdsa_vrfy(machine *m);
static const acc_fn acc_c4ix[] = {cx_crc32, cx_inflate, cx_sha256, cx_sha512, cx_chacha20, cx_poly1305,
  cx_aes, cx_x25519, cx_ed25519_base, cx_ed25519_check, cx_aes_ctr,
  cx_ghash, cx_rsa_pub, cx_ecdsa_vrfy, cx_reloc};

/* ---- the "c4str" module (src/c4str/accel.mjs): libc's string loops
 * (src/c4ix/libc/string.c; plan-editors-speed, item 5), each what its loop
 * gives, reading the same bytes and none past the one that ends it. They
 * only read, so a page that faults runs the instruction again. A module of
 * its own, so that a libc newer than its machine finds none (cs_find) ---- */
static i32 lower8(i32 c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static word cs_strlen(machine *m) {
  word a[1]; acc_args(m, 1, a);
  rw_t r; rw_init(&r, m);
  uword s = (uword)a[0], i = 0;
  while (rd8(&r, (word)(s + i))) i++;
  return (word)i;
}
static word cs_strchr(machine *m) {
  word a[2]; acc_args(m, 2, a);
  rw_t r; rw_init(&r, m);
  uword s = (uword)a[0]; i32 c = (i32)(a[1] & 255);
  for (uword i = 0; ; i++) {
    i32 b = rd8(&r, (word)(s + i));
    if (b == c) return (word)(s + i);
    if (!b) return 0;
  }
}
static word cs_strrchr(machine *m) {
  word a[2]; acc_args(m, 2, a);
  rw_t r; rw_init(&r, m);
  uword s = (uword)a[0], res = 0; i32 c = (i32)(a[1] & 255);
  for (uword i = 0; ; i++) {
    i32 b = rd8(&r, (word)(s + i));
    if (b == c) res = s + i;
    if (!b) return (word)res;
  }
}
static word cs_strcmp(machine *m) {
  word a[2]; acc_args(m, 2, a);
  rw_t ra, rb; rw_init(&ra, m); rw_init(&rb, m);
  uword x = (uword)a[0], y = (uword)a[1];
  for (uword i = 0; ; i++) {
    i32 p = rd8(&ra, (word)(x + i)), q = rd8(&rb, (word)(y + i));
    if (!p || p != q) return (word)(p - q);
  }
}
static word cs_strncmp(machine *m) {
  word a[3]; acc_args(m, 3, a);
  rw_t ra, rb; rw_init(&ra, m); rw_init(&rb, m);
  uword x = (uword)a[0], y = (uword)a[1], i = 0; word n = a[2];
  while (n > 0) {
    i32 p = rd8(&ra, (word)(x + i)), q = rd8(&rb, (word)(y + i));
    if (!p || p != q) break;
    i++; n--;
  }
  if (n == 0) return 0;
  return (word)(rd8(&ra, (word)(x + i)) - rd8(&rb, (word)(y + i)));
}
static word cs_memchr(machine *m) {
  word a[3]; acc_args(m, 3, a);
  rw_t r; rw_init(&r, m);
  uword s = (uword)a[0]; i32 c = (i32)(a[1] & 255); word n = a[2];
  for (word i = 0; i < n; i++) if (rd8(&r, (word)(s + (uword)i)) == c) return (word)(s + (uword)i);
  return 0;
}
static word cs_strncasecmp(machine *m) {
  word a[3]; acc_args(m, 3, a);
  rw_t ra, rb; rw_init(&ra, m); rw_init(&rb, m);
  uword x = (uword)a[0], y = (uword)a[1], i = 0; word n = a[2];
  while (n > 0) {
    i32 p = rd8(&ra, (word)(x + i)), q = rd8(&rb, (word)(y + i));
    if (!p || lower8(p) != lower8(q)) break;
    i++; n--;
  }
  if (n == 0) return 0;
  return (word)(lower8(rd8(&ra, (word)(x + i))) - lower8(rd8(&rb, (word)(y + i))));
}
static word cs_strcasecmp(machine *m) {
  word a[2]; acc_args(m, 2, a);
  rw_t ra, rb; rw_init(&ra, m); rw_init(&rb, m);
  uword x = (uword)a[0], y = (uword)a[1];
  for (uword i = 0; ; i++) {
    i32 p = rd8(&ra, (word)(x + i)), q = rd8(&rb, (word)(y + i));
    if (!p || lower8(p) != lower8(q)) return (word)(lower8(p) - lower8(q));
  }
}
static const acc_fn acc_c4str[] = {cs_strlen, cs_strchr, cs_strrchr, cs_strcmp, cs_strncmp, cs_memchr,
  cs_strncasecmp, cs_strcasecmp};
static const int acc_c4str_n = (int)(sizeof acc_c4str / sizeof acc_c4str[0]);

/* ---- the modules, in the order of the full build's accel.json ---- */
/* w4: the "c4ix" operations for an LP64 program (c4lc -mlp64; plan-lp64
 * L6), whose 32-bit values are 4 bytes, not the word (cxcrypt.c's W32);
 * appended, so the others keep their numbers */
typedef struct { const char *name; int os; const acc_fn *ops; const int *n; int w4; } module;
static const module MODS[] = {
#if WB == 4                             /* the games: the 32-bit machine's */
  {"blood", 0, acc_blood, &acc_blood_n},
  {"doom", 0, acc_doom, &acc_doom_n},
  {"duke3d", 0, acc_duke3d, &acc_duke3d_n},
  {"quake", 0, acc_quake, &acc_quake_n},
  {"rott", 0, acc_rott, &acc_rott_n},
  {"sbk", 0, acc_sbk, &acc_sbk_n},
  {"sw", 0, acc_sw, &acc_sw_n},
  {"tyrian", 0, acc_tyrian, &acc_tyrian_n},
  {"wolf3d", 0, acc_wolf3d, &acc_wolf3d_n},
#endif
  {"c4ix", 1, acc_c4ix, 0},
  {"c4str", 1, acc_c4str, &acc_c4str_n},
#if WB == 8
  {"c4ix-lp64", 1, acc_c4ix, 0, 1},
#endif
};
/* the running operation's module's w4, a processor's each (accel.h) */
int acc_w4[32];
#define NMODS (int)(sizeof MODS / sizeof MODS[0])

/* an operation's name for the debugger, as libjs's accelOpName: "os/c4ix op 3" */
int accel_op_name(word op, char *out, int max) {
  word r = op - ACC_BASE - ACC_SLOT;
  const char *nm = r >= 0 && (r >> 8) < NMODS ? MODS[r >> 8].name : 0;
  int n = 0;
  #define PUT(c) do { if (n < max - 1) out[n++] = (c); } while (0)
  if (!nm) {
    static const char hx[] = "0123456789abcdef";
    char t[20]; int k = 0; uword v = (uword)op;
    do { t[k++] = hx[v & 15]; v >>= 4; } while (v);
    PUT('0'); PUT('x'); while (k) PUT(t[--k]);
  } else {
    if (MODS[r >> 8].os) { PUT('o'); PUT('s'); PUT('/'); }
    for (const char *s = nm; *s; s++) PUT(*s);
    const char *op_ = " op "; for (const char *s = op_; *s; s++) PUT(*s);
    int i = (int)(r & 255); char t[4]; int k = 0;
    do { t[k++] = (char)('0' + i % 10); i /= 10; } while (i);
    while (k) PUT(t[--k]);
  }
  #undef PUT
  out[n] = 0;
  return n;
}

/* the way out of an operation that has spent its loads and stores: a
 * processor's each (accel.h ACC_SPEND) */
void acc_over(machine *m) { c4_longjmp(over_jb[m->acc_k & 31], 1); }

/* The c4str module's operations straight from the run loops (engine-loop.h,
 * mmu-loop.h): they only read the guest's memory, through the processor's
 * own pages, so they need neither the device lock sys() takes nor, under
 * --parallel, CPU 0 (par.c), and a call was the lock, sys()'s checks and
 * two setjmps for a strlen of a few bytes (plan-editors-speed, item 5).
 * The result in m->a and 0; -1 for any other number (sys() takes it), and
 * while the debugger looks (its watchpoints see the long way's reads). A
 * page that faults leaves by the caller's way out, as a load would. */
int accel_fast(machine *m, word op) {
  static int k = -1;
  if (k < 0) { k = NMODS; for (int i = 0; i < NMODS; i++) if (MODS[i].ops == acc_c4str) k = i; }
  word r = op - ACC_BASE - ACC_SLOT;
  if (!m->accel || m->dbgp || r < 0 || (r >> 8) != k || (r & 255) >= acc_c4str_n) return -1;
  if (c4_setjmp(over_jb[m->acc_k & 31])) {
    machine_emits(m, "c4pc: an accelerator's operation went on too long, and was ended\n");
    m->a = 0;
    return 0;
  }
  m->a = acc_c4str[r & 255](m);
  return 0;
}

/* sys(): ACC_FIND, ACC_OS, or an operation; -1 for a number nobody has,
 * which is then a custom opcode like any other */
int accel_op(machine *m, word op) {
  if (op == ACC_FIND) {
    char name[34]; int n = 0;
    word p = m_ldw(m, m->sp + WB);
    while (n < 33) { i32 c = eng_ld8(m, (word)((uword)p + (uword)n)) & 255; if (!c) break; name[n++] = (char)c; }
    name[n] = 0;
    m->a = 0;
    for (int k = 0; k < NMODS; k++)
      if (!strcmp(name, MODS[k].name)) { if (!MODS[k].os || m->osaccel) m->a = ACC_BASE + ACC_SLOT * (k + 1); break; }
    return STOP_BUDGET;
  }
  if (op == ACC_OS) {
    /* the OS modules' switch as it was, 1 or 0, and turned (v >= 0); 2
     * more: this machine has an OS module */
    word v = m_ldw(m, m->sp + WB); i32 was = m->osaccel ? 1 : 0;
    if (v >= 0) m->osaccel = v > 0;
    m->a = was | 2;
    return STOP_BUDGET;
  }
  word r = op - ACC_BASE - ACC_SLOT;
  if (r < 0 || (r >> 8) >= NMODS) return -1;
  const module *mod = &MODS[r >> 8];
  int nops = mod->n ? *mod->n : (int)(sizeof acc_c4ix / sizeof acc_c4ix[0]);
  if ((r & 255) >= nops) return -1;
  /* what a watchpoint sees it write is the accelerator's (dbg.c) */
  if (m->dbgp) { m->dbg_how = DBG_HOW_ACCEL; m->dbg_howarg = op; }
  if (c4_setjmp(over_jb[m->acc_k & 31])) {
    machine_emits(m, "c4pc: an accelerator's operation went on too long, and was ended\n");
    m->a = 0;
  }
  else { acc_w4[m->acc_k & 31] = mod->w4; m->a = mod->ops[r & 255](m); }
  m->dbg_how = 0;
  return STOP_BUDGET;
}
