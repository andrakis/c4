/* ahci.c -- the PC's SATA disks as block devices (dev.c BLK_*), beside
 * ata.c's IDE ones (~/gate/plans/plan-fastdisk.md D2): an AHCI controller
 * (PCI class 1.6, interface 1), the default disk controller of new
 * VirtualBox and VMware VMs and of QEMU's q35, where c4pc found no disk
 * before. Every port with an ATA disk on it (its signature 101h), read and
 * written by READ/WRITE DMA (EXT), FLUSH CACHE (EXT) on flush; an ATAPI
 * drive (a CD) on one is not spoken to (cdrom.c's are IDE's).
 *
 * As e1000.c: the controller's registers at BAR5 (below 4 GB, which c4pc
 * maps to itself), no interrupt, polled. A port has one command slot in
 * use, its list, received-FIS area and command table in memory of its
 * own, and a buffer of 1 MB (BLK_MAX_RUN) the controller moves sectors
 * to and from: a caller's buffer may be anywhere and of any alignment, and
 * a copy is cheap beside a command's trip out to the hypervisor.
 *
 * start/poll as ata.c's: a command started and left to the controller
 * while the processor goes back to its machines (dev.c's queue, one at a
 * time); a failed one is done again by rw once the port is restarted.
 * A disk with NCQ has up to 31 at once instead (qstart, qpoll: below).
 *
 * The first AHCI controller on PCI buses 0-7 is the one used: a VM has
 * one, on bus 0. A PC with more has the others' disks unused, and so does
 * one whose controller is behind a bridge past bus 7. */
#include "../c4pc.h"
#include "../clib.h"

static inline void outl(u32 p, u32 v) { __asm__ volatile("outl %0,%w1" : : "a"(v), "Nd"(p)); }
static inline u32 inl(u32 p) { u32 v; __asm__ volatile("inl %w1,%0" : "=a"(v) : "Nd"(p)); return v; }
static u32 pci_rd(u32 bus, u32 dev, u32 fn, u32 off) {
  outl(0xCF8, 0x80000000u | bus << 16 | dev << 11 | fn << 8 | (off & 0xfc));
  return inl(0xCFC);
}
static void pci_wr(u32 bus, u32 dev, u32 fn, u32 off, u32 v) {
  outl(0xCF8, 0x80000000u | bus << 16 | dev << 11 | fn << 8 | (off & 0xfc));
  outl(0xCFC, v);
}

/* the controller's registers, and a port's (at 100h + 80h each) */
enum { CAP = 0x00, GHC = 0x04, HIS = 0x08, PI = 0x0C, CAP2 = 0x24, BOHC = 0x28 };
enum { PCLB = 0x00, PCLBU = 0x04, PFB = 0x08, PFBU = 0x0C, PIS = 0x10, PIE = 0x14, PCMD = 0x18,
       PTFD = 0x20, PSIG = 0x24, PSSTS = 0x28, PSCTL = 0x2C, PSERR = 0x30, PSACT = 0x34, PCI_ = 0x38 };
enum { CMD_ST = 1, CMD_SUD = 2, CMD_FRE = 1 << 4, CMD_FR = 1 << 14, CMD_CR = 1 << 15 };
/* a task file error; and the errors that stop a port (host bus fatal and data, interface
 * fatal and non-fatal, overflow, an unknown FIS) */
enum { IS_TFES = 1u << 30, IS_ERRS = 0x3d000010u };
#define AHCI_BUF 1048576u                                    /* BLK_MAX_RUN's 2048 sectors (one PRD entry: to 4 MB) */

static volatile u8 *R;                                       /* the controller's registers */
static u32 cap;
#define HR(o) (*(volatile u32 *)(R + (o)))

typedef struct sata {
  blkdev b;
  volatile u8 *p;                                            /* its port's registers */
  int port, lba48, busy, write;
  u32 *clist;                                                /* 32 headers of 32 bytes: slot 0's ours */
  u8 *fis, *tab, *buf;                                       /* received FISes, the command table, the buffer */
  u8 *dst; u32 lba, n, polls; i64 t0;                        /* the command started (start, poll) */
  u32 bufn;                                                  /* buf's sectors: AHCI_BUF's, or 256 where memory is short */
  u32 depth, qact, qpoison;                                  /* NCQ: tags at most, those in flight, a test's bad one's */
  u8 *tabs;                                                  /* ... a command table a tag (256 bytes) */
  struct { int write; u32 lba, n; u8 *buf; } qt[32];         /* ... each tag's command */
} sata;
#define PR(d, o) (*(volatile u32 *)((d)->p + (o)))

/* memory the controller reads and writes: N bytes at an address that is a
 * multiple of ALIGN, below 4 GB (xmalloc's are, and zeroed); 0 if not */
static u8 *dma_mem(u32 n, u32 align) {
  u8 *raw = xmalloc(n + align);
  uintptr_t a = ((uintptr_t)raw + align - 1) & ~(uintptr_t)(align - 1);
  return (uint64_t)a + n > 0xFFFFFFFFull ? 0 : (u8 *)a;
}
static void io_pause(void) { for (int i = 0; i < 64; i++) __asm__ volatile("pause"); }
/* until (REG & MASK) == WANT, MS at most: 0, or -1 */
static int until(volatile u32 *reg, u32 mask, u32 want, i64 ms) {
  i64 t0 = plat_now_ms();
  for (u32 k = 1;; k++) {
    if ((*reg & mask) == want) return 0;
    if (!(k & 63) && plat_now_ms() - t0 > ms) return -1;
    io_pause();
  }
}

/* the port stopped (its command list and FIS receive), and started again
 * on our memory, its errors cleared; a drive still busy after an error
 * reset (COMRESET). 0, or -1 if it does not come back */
static int port_stop(sata *d) {
  PR(d, PCMD) &= ~(u32)CMD_ST;
  if (until(&PR(d, PCMD), CMD_CR, 0, 500)) return -1;
  PR(d, PCMD) &= ~(u32)CMD_FRE;
  return until(&PR(d, PCMD), CMD_FR, 0, 500);
}
static int port_start(sata *d) {
  if (port_stop(d)) return -1;
  PR(d, PCLB) = (u32)(uintptr_t)d->clist; PR(d, PCLBU) = 0;
  PR(d, PFB) = (u32)(uintptr_t)d->fis; PR(d, PFBU) = 0;
  PR(d, PSERR) = 0xFFFFFFFFu; PR(d, PIS) = 0xFFFFFFFFu; PR(d, PIE) = 0;
  PR(d, PCMD) |= CMD_FRE | ((cap & (1u << 27)) ? CMD_SUD : 0);   /* spun up, where it staggers */
  if (until(&PR(d, PTFD), 0x88, 0, 1000)) {                  /* BSY or DRQ still: reset the link */
    PR(d, PSCTL) = (PR(d, PSCTL) & ~0xFu) | 1;
    i64 t0 = plat_now_ms(); while (plat_now_ms() - t0 < 2) io_pause();
    PR(d, PSCTL) &= ~0xFu;
    if (until(&PR(d, PSSTS), 0xF, 3, 1000)) return -1;
    PR(d, PSERR) = 0xFFFFFFFFu;
    if (until(&PR(d, PTFD), 0x88, 0, 5000)) return -1;
  }
  PR(d, PCMD) |= CMD_ST;
  return 0;
}

/* slot 0's command: CMD (an ATA command) at LBA, N sectors (0: none), to or
 * from the port's buffer; issued, not waited for */
static void issue(sata *d, u8 cmd, int write, u32 lba, u32 n, u32 bytes) {
  u8 *f = d->tab;                                            /* the command FIS: a host to device register FIS */
  for (int i = 0; i < 64; i++) f[i] = 0;
  f[0] = 0x27; f[1] = 0x80; f[2] = cmd;
  f[4] = (u8)lba; f[5] = (u8)(lba >> 8); f[6] = (u8)(lba >> 16);
  if (n) f[7] = d->lba48 ? 0x40 : (u8)(0x40 | ((lba >> 24) & 15));   /* LBA mode (IDENTIFY, FLUSH: 0) */
  f[8] = d->lba48 ? (u8)(lba >> 24) : 0;
  f[12] = (u8)n; f[13] = d->lba48 ? (u8)(n >> 8) : 0;
  u32 *prd = (u32 *)(d->tab + 0x80);
  prd[0] = (u32)(uintptr_t)d->buf; prd[1] = 0; prd[2] = 0;
  prd[3] = bytes ? bytes - 1 : 0;                            /* its bytes less one (even bytes, so odd) */
  d->clist[0] = 5 | (write ? 1u << 6 : 0) | (bytes ? 1u << 16 : 0);   /* 5 words of FIS, a PRD entry */
  d->clist[1] = 0;
  d->clist[2] = (u32)(uintptr_t)d->tab; d->clist[3] = 0;
  d->fis[0x40] = 0;                                          /* the D2H register FIS's type: 0x34 when it comes */
  __asm__ volatile("" ::: "memory");
  PR(d, PIS) = 0xFFFFFFFFu;
  PR(d, PCI_) = 1;
}
/* the command issued looked at (WAIT: until it ends): 0 while it runs, 1
 * done, -1 failed (or 10 s gone). Until the device's D2H register FIS is
 * in our memory the port's registers are read only every 256th look: on
 * VirtualBox each read is a VM exit that holds its AHCI up (a 128 KB
 * command 1 ms with them read in a loop, 0.13 ms on its IDE); IDENTIFY's
 * answer comes in a PIO setup FIS, found by those reads */
static int look(sata *d, int wait) {
  for (;;) {
    if (*(volatile u8 *)&d->fis[0x40] != 0x34 && (++d->polls & 255)) {
      if (!wait) return 0;
      io_pause(); continue;
    }
    u32 is = PR(d, PIS);
    if (is & (IS_TFES | IS_ERRS)) return -1;
    if (!(PR(d, PCI_) & 1)) return (PR(d, PTFD) & 0x21) ? -1 : 1;   /* ERR, DF */
    if (plat_now_ms() - d->t0 > 10000) return -1;
    if (!wait) return 0;
    io_pause();
  }
}
/* one command, waited for: 0, or -1 (the port restarted) */
static int run(sata *d, u8 cmd, int write, u32 lba, u32 n, u32 bytes) {
  d->t0 = plat_now_ms();
  issue(d, cmd, write, lba, n, bytes);
  if (look(d, 1) == 1) return 0;
  port_start(d);
  return -1;
}
static u8 rw_cmd(sata *d, int write) {
  return d->lba48 ? (write ? 0x35 : 0x25) : (write ? 0xCA : 0xC8);   /* WRITE / READ DMA (EXT) */
}

extern unsigned long long ata_io_rd, ata_io_wr;              /* ata.c: HOST's io, every disk's */
static void counted(blkdev *b, int write, u32 n) {
  unsigned long long by = (unsigned long long)n * 512;
  if (write) { b->io_wr += by; ata_io_wr += by; } else { b->io_rd += by; ata_io_rd += by; }
}
static int rw(blkdev *b, int write, u32 lba, u32 n, u8 *buf) {
  sata *d = (sata *)b;
  if (d->busy || d->qact) return -1;
  while (n) {
    u32 k = n > d->bufn ? d->bufn : n;
    if (!d->lba48 && k > 255) k = 255;                       /* LBA28's count: 0 is 256, kept clear of */
    int r = -1;
    for (int tries = 0; tries < 2 && r; tries++) {
      if (write) memcpy(d->buf, buf, k * 512);
      r = run(d, rw_cmd(d, write), write, lba, k, k * 512);
    }
    if (r) return -1;
    if (!write) memcpy(buf, d->buf, k * 512);
    counted(b, write, k);
    lba += k; n -= k; buf += k * 512;
  }
  return 0;
}
/* dev.c's queue runs one command at a time, on every device: the one
 * started is the one poll looks at, whichever device it is asked of */
static sata *running;
static int start(blkdev *b, int write, u32 lba, u32 n, u8 *buf) {
  sata *d = (sata *)b;
  if (running || d->busy || d->qact || !n || n > d->bufn || (!d->lba48 && n > 255)) return -1;
  if (write) memcpy(d->buf, buf, n * 512);
  d->busy = 1; d->write = write; d->dst = buf; d->lba = lba; d->n = n; d->t0 = plat_now_ms();
  issue(d, rw_cmd(d, write), write, lba, n, n * 512);
  running = d;
  return 0;
}
static int poll(blkdev *b, int block) {
  sata *d = running;
  (void)b;
  if (!d) return -1;
  int r = look(d, block);
  if (!r) return 0;
  d->busy = 0; running = 0;
  if (r < 0) {
    port_start(d);
    return rw(&d->b, d->write, d->lba, d->n, d->write ? d->buf : d->dst) ? -1 : 1;
  }
  if (!d->write) memcpy(d->dst, d->buf, d->n * 512);
  counted(&d->b, d->write, d->n);
  return 1;
}
static int flush(blkdev *b) {
  sata *d = (sata *)b;
  if (d->busy || d->qact) return -1;
  return run(d, d->lba48 ? 0xEA : 0xE7, 0, 0, 0, 0);         /* FLUSH CACHE (EXT) */
}

/* ---- NCQ (plan-fastdisk, after D5) ----
 * A disk that has it (IDENTIFY word 76 bit 8) on a controller that has it
 * (CAP.SNCQ) takes up to depth commands at once (dev.c's queue: qstart,
 * qpoll): READ/WRITE FPDMA QUEUED, each in the command slot of its tag
 * with a command table of its own, the sectors moved straight to or from
 * the queue's buffer (xmalloc's: below 4 GB). The disk ends them in its own
 * order and says so by a Set Device Bits FIS: done are the tags issued
 * whose PxSACT and PxCI bits have gone (looked for in our memory first, the
 * port's registers read every 256th look, as look()). On a failed one (a
 * task file error: the disk gives up the rest) or 10 s without one done,
 * the port is reset (COMRESET: the disk's queue gone) and every tag in
 * flight done again alone by rw, the reads read again and the writes
 * written again (dev.c never has two on a sector in flight, so their order
 * does not matter); those that fail again are told. qstart counts for
 * itself any command it is given on a sector one in flight has
 * (blk_merges[5]: 0). A slot is kept spare: --blk-fail-ncq N's Nth command
 * started beside another brings a read past the disk's end with it, on
 * that slot, so that the disk fails it and the rest are done again */
extern unsigned long long blk_merges[];
u32 ahci_fail_ncq;                                           /* pc.c --blk-fail-ncq N */
static u32 ncq_beside;
static void qfis(sata *d, int tag, int write, u32 lba, u32 n, u8 *buf) {
  u8 *f = d->tabs + tag * 256;
  for (int i = 0; i < 64; i++) f[i] = 0;
  f[0] = 0x27; f[1] = 0x80; f[2] = write ? 0x61 : 0x60;     /* WRITE / READ FPDMA QUEUED */
  f[3] = (u8)n; f[11] = (u8)(n >> 8);                         /* the count in the features */
  f[4] = (u8)lba; f[5] = (u8)(lba >> 8); f[6] = (u8)(lba >> 16); f[7] = 0x40; f[8] = (u8)(lba >> 24);
  f[12] = (u8)(tag << 3);                                     /* the tag in the count */
  u32 *prd = (u32 *)(f + 0x80);
  prd[0] = (u32)(uintptr_t)buf; prd[1] = 0; prd[2] = 0; prd[3] = n * 512 - 1;
  u32 *h = d->clist + tag * 8;
  h[0] = 5 | (write ? 1u << 6 : 0) | 1u << 16; h[1] = 0; h[2] = (u32)(uintptr_t)f; h[3] = 0;
  __asm__ volatile("" ::: "memory");
  PR(d, PSACT) = 1u << tag;
  PR(d, PCI_) = 1u << tag;
}
static int qstart(blkdev *b, int tag, int write, u32 lba, u32 n, u8 *buf) {
  sata *d = (sata *)b;
  if (d->busy || running || tag < 0 || (u32)tag >= d->depth || (d->qact >> tag & 1) || !n || n > 65535 ||
      ((uintptr_t)buf & 1) || (uint64_t)(uintptr_t)buf + n * 512ull > 0xFFFFFFFFull) return -1;
  for (u32 t = 0; t < d->depth; t++)
    if ((d->qact >> t & 1) && d->qt[t].lba < lba + n && lba < d->qt[t].lba + d->qt[t].n) blk_merges[5]++;
  int beside = d->qact != 0;
  if (!beside) { d->t0 = plat_now_ms(); PR(d, PIS) = 0xFFFFFFFFu; }
  d->qt[tag].write = write; d->qt[tag].lba = lba; d->qt[tag].n = n; d->qt[tag].buf = buf;
  d->qact |= 1u << tag;
  qfis(d, tag, write, lba, n, buf);
  if (beside && ahci_fail_ncq && ++ncq_beside == ahci_fail_ncq && !d->qpoison) {
    d->qpoison = 1u << d->depth;
    qfis(d, (int)d->depth, 0, d->b.sectors, 1, d->buf);
  }
  return 0;
}
/* the port reset (COMRESET) and started again, its commands gone */
static void port_reset(sata *d) {
  PR(d, PCMD) &= ~(u32)CMD_ST;
  until(&PR(d, PCMD), CMD_CR, 0, 500);
  PR(d, PSCTL) = (PR(d, PSCTL) & ~0xFu) | 1;
  i64 t0 = plat_now_ms(); while (plat_now_ms() - t0 < 2) io_pause();
  PR(d, PSCTL) &= ~0xFu;
  until(&PR(d, PSSTS), 0xF, 3, 1000);
  PR(d, PSERR) = 0xFFFFFFFFu;
  until(&PR(d, PTFD), 0x88, 0, 5000);
  port_start(d);
}
static u32 qagain(sata *d, u32 *failed) {
  u32 all = d->qact;
  blk_merges[6]++;
  d->qact = 0; d->qpoison = 0;
  port_reset(d);
  for (int t = 0; t < 32; t++)
    if (all >> t & 1) {
      blk_merges[7]++;
      if (rw(&d->b, d->qt[t].write, d->qt[t].lba, d->qt[t].n, d->qt[t].buf)) *failed |= 1u << t;
    }
  return all;
}
static u32 qpoll(blkdev *b, int wait, u32 *failed) {
  sata *d = (sata *)b;
  *failed = 0;
  if (!d->qact) return 0;
  for (;;) {
    if (*(volatile u8 *)&d->fis[0x58] != 0xA1 && (++d->polls & 255)) {
      if (!wait) return 0;
      io_pause(); continue;
    }
    d->fis[0x58] = 0;                                        /* the Set Device Bits FIS's type: 0xA1 when the next comes */
    __asm__ volatile("" ::: "memory");
    if (PR(d, PIS) & (IS_TFES | IS_ERRS)) return qagain(d, failed);
    u32 out = PR(d, PSACT) | PR(d, PCI_), done = d->qact & ~out;
    if (done) {
      d->qact &= ~done; d->t0 = plat_now_ms();
      for (int t = 0; t < 32; t++) if (done >> t & 1) counted(&d->b, d->qt[t].write, d->qt[t].n);
      return done;
    }
    if (plat_now_ms() - d->t0 > 10000) return qagain(d, failed);
    if (!wait) return 0;
    io_pause();
  }
}

/* port PORT's drive: a block device if it is an ATA disk, else 0 */
static sata *port_disk(int port) {
  volatile u8 *p = R + 0x100 + 0x80 * port;
  u32 ssts = *(volatile u32 *)(p + PSSTS);
  if ((ssts & 0xF) != 3) return 0;                           /* no device, or no link */
  sata *d = xmalloc(sizeof *d);
  d->p = p; d->port = port;
  d->clist = (u32 *)dma_mem(1024, 1024);
  d->fis = dma_mem(256, 256);
  d->tab = dma_mem(256, 128);
  /* 1 MB where c4pc has 128 MB free, else 128 KB (ata.c's the same) */
  extern u32 pc_heap_free_bytes;
  d->bufn = pc_heap_free_bytes >= (128u << 20) ? AHCI_BUF / 512 : 256;
  d->buf = dma_mem(d->bufn * 512, 4096);
  if (!d->clist || !d->fis || !d->tab || !d->buf || port_start(d)) goto none;
  if (PR(d, PSIG) != 0x00000101u) goto none;                 /* ATAPI (EB140101h), a port multiplier... */
  /* IDENTIFY DEVICE: 512 bytes in, by PIO, into the buffer */
  d->lba48 = 0;
  if (run(d, 0xEC, 0, 0, 0, 512)) goto none;
  u16 *id = (u16 *)d->buf;
  u32 s28 = (u32)id[60] | (u32)id[61] << 16;
  uint64_t s48 = (uint64_t)id[100] | (uint64_t)id[101] << 16 | (uint64_t)id[102] << 32;
  d->lba48 = (id[83] & (1u << 10)) && s48 >= s28;
  d->b.most = d->lba48 ? d->bufn : 255;                      /* dev.c's merged writes */
  uint64_t s = d->lba48 ? s48 : s28;
  d->b.sectors = s > 0xFFFFFFFFull ? 0xFFFFFFFFu : (u32)s;    /* 2 TB at most */
  if (!d->b.sectors) goto none;
  char *w = d->b.what; int k = 0;
  const char *pos = "SATA port ";
  while (*pos) w[k++] = *pos++;
  if (port >= 10) w[k++] = (char)('0' + port / 10);
  w[k++] = (char)('0' + port % 10); w[k++] = ','; w[k++] = ' ';
  for (int i = 0; i < 20 && k < 46; i++) {                   /* the model, its words byte-swapped */
    char a = (char)(id[27 + i] >> 8), c = (char)id[27 + i];
    if (a != ' ' || (k && w[k - 1] != ' ')) w[k++] = a;
    if (k < 46 && (c != ' ' || w[k - 1] != ' ')) w[k++] = c;
  }
  while (k && w[k - 1] == ' ') k--;
  w[k] = 0;
  /* NCQ: the disk's depth (word 75) and the controller's slots, one kept spare */
  u32 slots = ((cap >> 8) & 31) + 1, qd = (u32)(id[75] & 31) + 1;
  d->tabs = dma_mem(256 * 32, 128);
  if ((cap & (1u << 30)) && (id[76] & (1u << 8)) && d->lba48 && d->tabs && slots >= 3) {
    d->depth = qd < slots - 1 ? qd : slots - 1;
    if (d->depth > 1) { d->b.depth = d->depth; d->b.qstart = qstart; d->b.qpoll = qpoll; }
  }
  d->b.rw = rw; d->b.flush = flush; d->b.start = start; d->b.poll = poll; d->b.ctx = d;
  return d;
none:
  port_stop(d);
  return 0;                                                  /* its memory kept: a few KB, once */
}

/* the first AHCI controller's ATA disks, as block devices into blks[*n]
 * on, at most max; how many. SAY: what is found, for the console */
int ahci_find(blkdev **blks, int *n, int max, void (*say)(const char *)) {
  u32 bus, dev, fn = 0, found = 0;
  for (bus = 0; bus < 8 && !found; bus++)
    for (dev = 0; dev < 32 && !found; dev++)
      for (fn = 0; fn < 8; fn++) {
        u32 id = pci_rd(bus, dev, fn, 0);
        if ((id & 0xffff) == 0xffff) { if (fn == 0) break; continue; }
        if ((pci_rd(bus, dev, fn, 8) >> 8) == 0x010601) { found = id; break; }
        if (fn == 0 && !(pci_rd(bus, dev, 0, 0x0C) & 0x800000)) break;   /* one function */
      }
  if (!found) return 0;
  bus--; dev--;
  u32 bar = pci_rd(bus, dev, fn, 0x24);
  if ((bar & 1) || ((bar & 6) == 4 && pci_rd(bus, dev, fn, 0x28)) || !(bar & ~0xfu)) {
    if (say) say("c4pc: an AHCI controller, its registers not memory below 4 GB: its disks not used\n");
    return 0;
  }
  R = (volatile u8 *)(uintptr_t)(bar & ~0xfu);
  pci_wr(bus, dev, fn, 4, pci_rd(bus, dev, fn, 4) | 6);     /* memory space, bus master */
  HR(GHC) |= 1u << 31;                                       /* AHCI mode */
  cap = HR(CAP);
  /* the firmware's hold given up, where it says it has one (BIOS/OS handoff) */
  if (HR(CAP2) & 1) {
    HR(BOHC) |= 2;
    if (!until((volatile u32 *)(R + BOHC), 1, 0, 25) && (HR(BOHC) & 0x10)) until((volatile u32 *)(R + BOHC), 0x10, 0, 2000);
  }
  HR(GHC) &= ~2u;                                            /* no interrupts: polled */
  u32 pi = HR(PI);
  /* Staggered spin-up (CAP.SSS, real controllers mostly): a port's link
   * is not up until it is spun up, so its disk would be missed. Every
   * port spun up first, then a wait for the links: while a port has a
   * device but no link yet (DET 1), 1 s at most */
  if (cap & (1u << 27)) {
    for (int port = 0; port < 32; port++)
      if (pi & (1u << port)) *(volatile u32 *)(R + 0x100 + 0x80 * port + PCMD) |= CMD_SUD;
    i64 t0 = plat_now_ms();
    for (;;) {
      int coming = 0;
      for (int port = 0; port < 32; port++)
        if ((pi & (1u << port)) && (*(volatile u32 *)(R + 0x100 + 0x80 * port + PSSTS) & 0xF) == 1) coming = 1;
      i64 t = plat_now_ms() - t0;
      if (t > 1000 || (t >= 20 && !coming)) break;
      io_pause();
    }
  }
  int got = 0;
  for (int port = 0; port < 32 && *n < max; port++) {
    if (!(pi & (1u << port))) continue;
    sata *d = port_disk(port);
    if (!d) continue;
    blks[(*n)++] = &d->b;
    got++;
  }
  HR(HIS) = 0xFFFFFFFFu;
  if (say) {
    static const char hx[] = "0123456789abcdef";
    char t[96]; int k = 0;
    const char *s = "c4pc: an AHCI controller, ";
    while (*s) t[k++] = *s++;
    for (int i = 3; i >= 0; i--) t[k++] = hx[(found >> (4 * i)) & 15];
    t[k++] = ':';
    for (int i = 7; i >= 4; i--) t[k++] = hx[(found >> (4 * i)) & 15];
    s = got ? ", its disks by DMA\n" : ", no disk on it\n";
    while (*s) t[k++] = *s++;
    t[k] = 0;
    say(t);
  }
  return got;
}
