/* fuzz.c -- c4pc's engine and devices under a sanitizer, given what no
 * guest of ours would give them (make test-c4pc-fuzz; docs/c4pc.md, "What a guest can
 * do to its host").
 *
 *   c4pc-fuzz MODE SEED COUNT [FILE...]
 *
 * A guest is not trusted: c4pc runs its machines in one address space of the
 * PC's, and libjs's copy of every device here has JavaScript's bounds checks,
 * which C has not. So each MODE makes one kind of input, from SEED alone, and
 * the build (ASan, UBSan) says when something went outside what is its own:
 *
 *   regs    device registers written and read, each window's, with addresses
 *           and lengths from the arena's edges, small, huge and below zero;
 *           rings, names and frames in the arena made nearly right
 *   accel   every accelerator's every operation, its arguments the same
 *   user    the same two from user mode, page tables and all
 *   code    the arena's words run as a program, plain and in user mode
 *   boot    FILE, a .c4r program, damaged, started and run a little
 *   tar     FILE, a ustar archive (compressed members too), damaged, and read
 *   iso     FILE, an ISO image, damaged, and its names and files read
 *   net     frames to the router, the switch, DHCP's client and a card
 *
 * A case is COUNT steps. It ends at the first thing wrong, with the
 * sanitizer's report and the line that runs it again. A step that takes
 * more than 20 s is wrong too: a guest must not be able to stop its host. */
#define main host_main
#include "host.c"
#undef main
#include "accel.h"

static u64 rs;
static u32 rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (u32)(rs >> 16); }
static u32 upto(u32 n) { return n ? rnd() % n : 0; }

static const char *mode; static u32 seed; static volatile u32 step; static volatile u32 what;
static void late(int s) {
  (void)s;
  fprintf(stderr, "c4pc-fuzz: %s %u: step %u (0x%x) took more than 20 s\n", mode, seed, step, what);
  abort();
}

static machine *m;
static u32 size;

/* a number a guest might hand a device: near an edge of something, as often as not */
static i32 num(void) {
  static const i32 odd[] = { 0, 1, 2, 3, 4, 7, 8, 16, 255, 256, 511, 512, 1023, 1024, 4095, 4096, 4097, 65535, 65536,
    0x100, 0x400, 0x410, 0x800, 0x1000, 0xffc, 0x7fffffff, -1, -2, -4, -8, -4096, (i32)0x80000000, 0x40000000, 0x3fffffff,
    0x20000000, 0x10000000, 0x00ffffff, 0x01000000, 320, 200, 640, 480, 4097 << 16 | 4097, 0x7fff7fff, (i32)0xffffffff };
  switch (upto(8)) {
    case 0: case 1: return odd[upto(sizeof odd / sizeof odd[0])];
    case 2: return (i32)(upto(size) & ~(u32)(WB - 1));
    case 3: return (i32)(size - upto(64));
    case 4: return (i32)upto(300);
    case 5: return (i32)(0x1000 + upto(0x8000) * WB);
    case 6: return odd[upto(sizeof odd / sizeof odd[0])] + (i32)upto(16) - 8;
  }
  return (i32)rnd();
}
/* an address in the arena, aligned */
static u32 addr(void) { return 0x1000 + upto((size - 0x2000) / WB) * WB; }
static void words(u32 a, int n) { while (n-- > 0 && a + WB <= size) { m->w[a >> WSH] = num(); a += WB; } }

static void build(int user, int cpus) {
  static drive *d[4];
  size = 4u << 20;
  d[0] = drive_new(0); d[1] = drive_new(1);
  blob *b = blob_new(5000); memset(b->bytes, 'x', 5000);
  drive_put(d[0], "file", b); drive_put(d[0], "dir/other", blob_new(0));
  m = machine_new(size, d, 2, 20);
  m->on_byte = 0;
  mmu_new(m);
  if (cpus > 1) smp_new(m, cpus, 100);
  m->gui = gui_new(m, 320, 200);
  m->snd = snd_new(m, 44100, 0);
  net_attach(m, 1, "fuzz");
  for (u32 a = 0x1000; a < size; a += WB) if (!upto(4)) m->w[a >> WSH] = num();
  heap_reset(m->heap, 0x100000, 0x200000);
  m->stack_base = 0x300000; m->stack_top_reg = 0x3f0000;
  m->sp = m->bp = 0x3e0000;
  m->pc = 0x1000;
  (void)user;
}
static int mem_rw(blkdev *b, int write, u32 lba, u32 n, u8 *buf) {
  if (lba >= b->sectors || n > b->sectors - lba) abort();              /* dev.c has checked it */
  if (write) memcpy((u8 *)b->ctx + lba * 512u, buf, n * 512u); else memcpy(buf, (u8 *)b->ctx + lba * 512u, n * 512u);
  return 0;
}
static void disk(void) {
  blkdev *b = xmalloc(sizeof *b);
  b->sectors = 600; b->rw = mem_rw; b->ctx = xmalloc(600 * 512); memcpy(b->what, "memory", 7);
  m->blk[m->nblk++] = b;
}

/* ---- the registers ---- */
static int skip(u32 a) { return a == 0x140 || a == 0x198; }                /* POWER and RESET: they only end the machine */
static void strat(u32 a) { const char *s[] = { "file", "0:file", "1:w", "dir/other", "file@10+20", "file@4294967295+4294967295", "/dev/stdin", "/proc/uptime", "./file", "//x", ":", "z:" };
  const char *t = s[upto(sizeof s / sizeof s[0])]; memcpy(m->u8 + a, t, strlen(t) + 1); }
static void ring(void) {
  /* the display's rings attached, and a few frames in the one the guest writes */
  u32 len = 256u << upto(8), at = addr() & ~7u;
  if (at + len + 64 > size) at = 0x10000;
  gui_write32(m->gui, 0x40c, (i32)len); gui_write32(m->gui, 0x410, (i32)at);
  u32 h = (at + len / 2) >> WSH, cap = ((len / 2) >> WSH) - 3, n = 0;
  for (int k = 0; k < 8; k++) {
    u32 l = 3 + upto(16);
    if (n + l > cap) break;
    m->w[h + 3 + n] = upto(12) ? (word)l : num();
    m->w[h + 3 + n + 1] = upto(20);
    for (u32 j = 2; j < l; j++) m->w[h + 3 + n + j] = num();
    /* now and then a BLIT32 that is nearly right: a small picture somewhere
     * in the arena, half off the display, scaled or not (plan-native-windows) */
    if (!upto(6) && l >= 10) {
      word *f = &m->w[h + 3 + n];
      i32 w = 1 + (i32)upto(80), hh = 1 + (i32)upto(80);
      f[0] = 10; f[1] = 18;
      f[2] = (word)((i32)upto(400) - 60); f[3] = (word)((i32)upto(260) - 40); f[4] = (word)w; f[5] = (word)hh;
      f[6] = (word)(upto(8) ? addr() & ~3u : num()); f[7] = (word)(w * 4 + (i32)upto(4) * 4 - (upto(16) ? 0 : 4));
      f[8] = (word)(upto(3) ? 0 : (i32)upto(300)); f[9] = (word)(upto(3) ? 0 : (i32)upto(300));
      l = 10;
    }
    n += l;
  }
  m->w[h + 1] = upto(6) ? (word)n : num();
  if (!upto(6)) m->w[h + 2] = num();
}
static void reg(void) {
  static const u32 win[][2] = { { 0x100, 0x200 }, { 0x400, 0x480 }, { 0x480, 0x500 }, { 0x500, 0x540 }, { 0x540, 0x560 }, { 0x560, 0x580 }, { 0x580, 0x5a0 }, { 0x5a0, 0x5c0 } };
  int k = (int)upto(sizeof win / sizeof win[0]);
  u32 a = win[k][0] + (upto(win[k][1] - win[k][0]) & ~3u);
  if (skip(a)) return;
  what = a;
  if (a >= 0x500 && a < 0x540 && upto(4)) return;                            /* the MMU's: now and then */
  if ((a == 0x120 || a == 0x178 || a == 0x1cc || a == 0x134) && upto(2)) { u32 at = addr(); if (at + 64 < size) { strat(at); eng_bus_wr32(m, a, (word)at); return; } }
  if (a == 0x414 || a == 0x438) ring();
  if (!upto(4)) eng_bus_rd32(m, a);
  else if (!upto(8)) eng_bus_wr8(m, a + upto(4), num());
  else eng_bus_wr32(m, a, num());
  if (m->halted) m->halted = 0;
  if (!upto(64)) gui_tick(m->gui);
}
/* page tables for user mode: some pages there, some not, some nonsense */
static void tables(void) {
  u32 dir = 0x80000, per = 4096 / WB;
  memset(m->u8 + dir, 0, 4096);
  for (u32 t = 0; t < 4; t++) {
    u32 pt = dir + 4096 * (t + 1);
    m->w[(dir >> WSH) + (upto(8) ? t : upto(per))] = (word)(pt | 7);
    for (u32 k = 0; k < per; k++) {
      u32 p = upto(size >> 12) << 12;
      m->w[(pt >> WSH) + k] = upto(16) ? (word)(p | 7 | (upto(2) ? 0x40 : 0)) : num();
    }
  }
  eng_bus_wr32(m, 0x504, (word)dir);
}
static void accel(void) {
  static int mods = 10;
  u32 op = ACC_BASE + 0x100 * upto((u32)mods + 1) + upto(24);
  what = op;
  m->sp = 0x3e0000 + (word)upto(64) * WB;
  words((u32)m->sp, 24);
  for (int k = 0; k < 4; k++) words(addr(), 24);
  accel_op(m, op);
}
/* a step of user mode's, its faults caught as mmu.c's loop does */
static void as_user(void (*f)(void)) {
  static c4_jmp_buf jb;
  mmu *u = m->mmu;
  tables();
  u->on = 1;
  m->mode = 1; m->vm = 1; m->dma_ctx = u;
  u->jb = &jb;
  if (!c4_setjmp(jb)) f();
  u->jb = 0; m->vm = 0; m->dma_ctx = 0; m->mode = 0; u->on = 0;
}

/* ---- programs ---- */
static void code(void) {
  /* words that are mostly opcodes, with operands near the edges */
  m->pc = 0x1000; m->sp = m->bp = 0x3e0000; m->a = num(); m->mode = 0; m->halted = 0; m->vm = 0;
  m->trap_handler = upto(2) ? (word)addr() : 0;
  m->accel = 1; m->osaccel = 1;
  for (u32 i = 0; i < 4096; i++) m->w[(0x1000 >> WSH) + i] = upto(3) ? (word)upto(INS_SIZE + 2) : num();
  if (upto(2)) { tables(); m->mmu->on = 1; m->mode = (word)upto(2); }
  what = (u32)m->w[0x1000 >> WSH];
  machine_run(m, 20000);
  m->mmu->on = 0; m->vm = 0; m->dma_ctx = 0;
}

/* ---- files, damaged ---- */
static u8 *dup_(const u8 *b, u32 n) { u8 *c = xmalloc(n ? n : 1); memcpy(c, b, n); return c; }
static u32 hurt(u8 *b, u32 n, u32 head) {
  int k = 1 + (int)upto(8);
  if (!n) return 0;
  while (k--) {
    u32 at = upto(3) ? upto(head < n ? head : n) : upto(n);
    switch (upto(4)) {
      case 0: b[at] = (u8)rnd(); break;
      case 1: { i32 v = num(); for (u32 j = 0; j < 4 && at + j < n; j++) b[at + j] = (u8)(v >> (8 * j)); break; }
      case 2: b[at] ^= (u8)(1 << upto(8)); break;
      case 3: { u32 l = upto(64), to = upto(n); for (u32 j = 0; j < l && at + j < n && to + j < n; j++) b[to + j] = b[at + j]; break; }
    }
  }
  return upto(4) ? n : upto(n) + 1;                                         /* and cut short, at times */
}
static u8 *file; static u32 flen;
static void boot(void) {
  u8 *b = dup_(file, flen);
  u32 n = hurt(b, flen, 80);
  u8 *c = dup_(b, n);                                                       /* its end is the end of the memory too */
  xfree(b);
  char *av[] = { "prog", "arg" };
  build(0, 1);
  if (!machine_boot(m, c, n, 2, av)) machine_run(m, 100000);
  xfree(c);
}
static int hex(const char *s) { return s && *s; }
static void tar(void) {
  u8 *b = dup_(file, flen);
  for (u32 p = 0; p + 512 < flen && upto(8); p += 512 * (1 + upto(8))) if (upto(2)) hurt(b + p, 512, 512);
  u32 n = hurt(b, flen, flen);
  drive *d = drive_new(0);
  u8 *c = dup_(b, n);
  drive_add_tar(d, c, n);
  static const char *names[] = { "a", "b", "dir/c", "z", "long", "." };
  for (u32 k = 0; k < sizeof names / sizeof names[0]; k++) {
    blob *f = smap_get(d->files, names[k]);
    if (f && blob_ready(f)) { volatile u8 x = 0; for (u32 j = 0; j < f->len; j++) x ^= f->bytes[j]; }
  }
  xfree(b);                                                                 /* c stays: the drive's files are in it */
  (void)hex;
}
static u32 ilen; static u8 *ib;
static int iso_mem(void *ctx, u32 lba, u32 n, u8 *buf) {
  (void)ctx;
  for (u32 k = 0; k < n; k++) {
    i64 at = ((i64)lba + k) * 2048;
    if (at + 2048 <= ilen) memcpy(buf + k * 2048, ib + at, 2048); else memset(buf + k * 2048, 0, 2048);
  }
  return 0;
}
static void iso(void) {
  ib = dup_(file, flen); ilen = flen;
  for (u32 p = 16 * 2048; p + 2048 < flen; p += 2048) if (!upto(3)) hurt(ib + p, 2048, 2048);
  drive *d = cdrom_image(iso_mem, 0, ilen / 2048, "a disc");
  static const char *names[] = { "", ".", ".c4pc-drive", "a", "b", "dir", "dir/c", "dir/.c4pc-dir", "long_name_of_a_file.text", ".c4pc-dir" };
  static u8 out[70000];
  for (u32 k = 0; k < sizeof names / sizeof names[0]; k++) {
    u32 size_, where;
    blob *b = d->fetch(d, names[k]);
    if (b) blob_unref(b);
    if (!d->find(d, names[k], &size_, &where)) { u32 l = upto(sizeof out); d->pread(d, where, upto(size_ + 1), out, l < size_ ? l : size_); }
  }
  xfree(ib);
}

/* ---- frames ---- */
static void nothing(const u8 *f, u32 len) { volatile u8 x = 0; for (u32 k = 0; k < len; k++) x ^= f[k]; }
static void frame(void) {
  u8 f[1600]; u32 n = 14 + upto(1500);
  static const u8 card[6] = { 2, 0, 0, 0, 0, 1 };
  for (u32 k = 0; k < n; k++) f[k] = (u8)(upto(3) ? 0 : rnd());
  if (upto(4)) memcpy(f, upto(2) ? card : router_mac, 6); else memset(f, 255, 6);
  f[12] = 8; f[13] = upto(5) ? 0 : 6;
  if (f[13]) { f[14] = 0; f[15] = 1; f[16] = 8; f[17] = 0; f[18] = 6; f[19] = 4; f[20] = 0; f[21] = (u8)(1 + upto(2)); }
  else {
    u32 tot = upto(4) ? n - 14 : upto(65536);
    f[14] = upto(8) ? 0x45 : (u8)rnd(); f[16] = (u8)(tot >> 8); f[17] = (u8)tot; f[20] = f[21] = 0; f[22] = 64;
    static const u8 pr[] = { 1, 6, 17 }; f[23] = pr[upto(3)];
    u8 in[4] = { 10, 4, 0, (u8)(1 + upto(4)) }, out[4] = { 192, 0, 2, (u8)upto(3) };
    memcpy(f + 26, upto(2) ? in : out, 4); memcpy(f + 30, upto(2) ? in : out, 4);
    if (f[23] == 17 && upto(2)) { f[34] = 0; f[35] = 67; f[36] = 0; f[37] = 68; f[42] = 2; memcpy(f + 278, "\x63\x82\x53\x63", 4); for (u32 k = 282; k + 4 < n; k += 4) { f[k] = (u8)upto(60); f[k + 1] = (u8)upto(upto(4) ? 5 : 255); } }
    if (f[23] == 6) { f[46] = (u8)(upto(4) ? 0x60 : rnd()); f[47] = upto(2) ? 2 : 16; f[54] = 2; f[55] = (u8)upto(5); }
  }
  u8 *c = dup_(f, n);
  what = (u32)f[12] << 8 | f[13];
  switch (upto(5)) {
    case 0: router_outside(c, n); break;
    case 1: router_inside((int)upto(NNET), c, n); break;
    case 2: net_inject(c, n); break;
    case 3: dhcp_in(c, n); break;
    case 4: for (int k = 0; k < 4; k++) eng_bus_wr32(m, 0x580 + 4 * upto(8), num()); break;
  }
  xfree(c);
  if (!upto(16)) { router_tick(step * 100); dhcp_tick(step * 100); }
}

int main(int argc, char **argv) {
  if (argc < 4) { fprintf(stderr, "usage: c4pc-fuzz MODE SEED COUNT [FILE]\n"); return 2; }
  mode = argv[1]; seed = (u32)strtoul(argv[2], 0, 0);
  u32 count = (u32)strtoul(argv[3], 0, 0);
  rs = 0x9e3779b97f4a7c15ull ^ ((u64)(seed + 1) * 0xbf58476d1ce4e5b9ull);
  for (int k = 0; k < 8; k++) rnd();
  if (argc > 4 && !(file = read_file(argv[4], &flen))) { fprintf(stderr, "c4pc-fuzz: cannot read %s\n", argv[4]); return 2; }
  signal(SIGALRM, late);
  int files = !strcmp(mode, "boot") || !strcmp(mode, "tar") || !strcmp(mode, "iso");
  if (files && !file) { fprintf(stderr, "c4pc-fuzz: %s wants a file\n", mode); return 2; }
  if (strcmp(mode, "tar") && strcmp(mode, "iso") && strcmp(mode, "boot")) { build(0, 1 + (int)upto(2)); disk(); m->accel = m->osaccel = 1; }
  if (!strcmp(mode, "net")) { static const u8 mac_[6] = { 2, 0, 0, 0, 0, 1 }; dhcp_out_fn = nothing; router_start(mac_, nothing, 0xc0000201u, 24, 0xc00002feu, 0xc0000203u); dhcp_start(1, mac_, "fuzz"); }
  for (step = 0; step < count; step++) {
    alarm(20);
    if (!strcmp(mode, "regs")) reg();
    else if (!strcmp(mode, "accel")) accel();
    else if (!strcmp(mode, "user")) as_user(upto(2) ? reg : accel);
    else if (!strcmp(mode, "code")) code();
    else if (!strcmp(mode, "boot")) boot();
    else if (!strcmp(mode, "tar")) tar();
    else if (!strcmp(mode, "iso")) iso();
    else if (!strcmp(mode, "net")) frame();
    else { fprintf(stderr, "c4pc-fuzz: no mode %s\n", mode); return 2; }
  }
  alarm(0);
  return 0;
}
