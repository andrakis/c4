/* ata.c -- the PC's IDE disks as block devices (dev.c BLK_*; docs/c4ix-
 * ext2.md 1), for C4IX's own filesystem: every ATA disk on the two
 * channels (1F0h and 170h, master and slave) but the store's (store.c),
 * read and written by PIO, LBA28, and LBA48 where the disk is bigger
 * than LBA28 reaches (128 GB). A SATA disk is ahci.c's.
 *
 * Under a hypervisor a port read is a trip out to it, and an emulated
 * disk does a request's worth of work per DRQ block: a sector, unless
 * the disk is in multiple mode. So it is (SET MULTIPLE MODE, up to 16
 * sectors a block, READ/WRITE MULTIPLE), and the status is polled with
 * a pause between reads, which leaves the emulator's own thread the room
 * to finish the request: polled flat out, QEMU (under KVM, itself in a
 * VM) took 13 ms a sector to write, 38 KB a second. */
#include "../c4pc.h"
#include "../clib.h"

static inline void outb(u32 p, u8 v) { __asm__ volatile("outb %0,%w1" : : "a"(v), "Nd"(p)); }
static inline u8 inb(u32 p) { u8 v; __asm__ volatile("inb %w1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline void insw(u32 p, void *b, u32 n) { __asm__ volatile("rep insw" : "+D"(b), "+c"(n) : "d"(p) : "memory"); }
static inline void outsw(u32 p, const void *b, u32 n) { __asm__ volatile("rep outsw" : "+S"(b), "+c"(n) : "d"(p) : "memory"); }

/* lba48: every command an EXT one (a disk past LBA28's 128 GB); can48: the
 * disk has them, for a DMA command of more than LBA28's 256 sectors */
typedef struct ata { blkdev b; u32 io, ctl; int slave, lba48, can48, mult, dma; } ata;

/* ---- the IDE controller's bus master (cdrom.c's ide_dma_*) ----
 * DMA: a command moves up to 128 sectors (64 KB) in one request, where
 * PIO is a request each DRQ block: in QEMU (under nested KVM) writes went
 * from 160 KB a second to many MB. The controller is PCI's class 1.1;
 * BAR 4 is its bus master's registers, 8 a channel. */
extern u32 ide_bm[2];
extern u8 *ide_dma_buf;
extern u32 *ide_prd;
void ide_dma_arm(int ch, u32 n, int tomem);
int ide_dma_run(int ch, int tomem, i64 ms);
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
static u8 *a_buf; static u32 *a_prd;
static u32 a_cap = 256;                 /* a_buf's sectors: 2048 (1 MB) where c4pc had the memory for it */
/* the controller of the legacy ports (1F0h, 170h), if it has a bus
 * master: what to say on the console, 0 if none (PIO, then) */
const char *ide_pci_init(void) {
  for (u32 bus = 0; bus < 8; bus++)
    for (u32 dev = 0; dev < 32; dev++)
      for (u32 fn = 0; fn < 8; fn++) {
        u32 id = pci_rd(bus, dev, fn, 0);
        if ((id & 0xffff) == 0xffff) { if (fn == 0) break; continue; }
        u32 cls = pci_rd(bus, dev, fn, 8);
        if ((cls >> 16) == 0x0101 && (cls & 0x8000)) {     /* IDE, a bus master */
          u32 bar = pci_rd(bus, dev, fn, 0x20);
          /* compatibility mode on both channels (the legacy ports), and
           * the bus master in I/O space */
          if ((cls & 0x0500) || !(bar & 1) || !(bar & ~3u)) return 0;
          pci_wr(bus, dev, fn, 4, pci_rd(bus, dev, fn, 4) | 5);    /* I/O, bus master */
          /* 1 MB for the disks' commands where c4pc has 128 MB free, else
           * 128 KB: a 32-bit PC whose drive fills most of what is below 4 GB */
          extern u32 pc_heap_free_bytes;
          int big = pc_heap_free_bytes >= (128u << 20);
          u8 *raw = xmalloc((big ? 19 : 5) * 65536);
          ide_dma_buf = (u8 *)(((uintptr_t)raw + 65535) & ~(uintptr_t)65535);
          ide_prd = (u32 *)(ide_dma_buf + 65536);               /* 8 bytes, aligned, past the buffer */
          a_prd = (u32 *)(ide_dma_buf + 65536 + 64);           /* ... and the queue's table, 16 */
          a_buf = ide_dma_buf + 2 * 65536;                      /* the disks' 1 MB or 128 KB (a_issue, below) */
          if ((uintptr_t)ide_dma_buf + (big ? 18 : 4) * 65536 > 0xFFFFFFFFu) { a_buf = 0; return 0; }
          a_cap = big ? 2048 : 256;
          ide_bm[0] = bar & ~3u; ide_bm[1] = (bar & ~3u) + 8;
          return "the IDE controller's DMA";
        }
        if (fn == 0 && !(pci_rd(bus, dev, 0, 0x0C) & 0x800000)) break;   /* one function */
      }
  return 0;
}

/* a microsecond without touching a port: the emulator's to use */
static void io_pause(void) { for (int i = 0; i < 64; i++) __asm__ volatile("pause"); }
/* D's drive selected, before a command's first look at the status: the
 * status port answers for whichever drive was selected last, and
 * ata_find's look for a slave that is not there leaves that one. QEMU and
 * VirtualBox answer 0 for it, which passes; Hyper-V Gen 1 does not, and
 * every command on a master alone failed. Four reads of the alternate
 * status are the 400 ns a drive is given to answer */
static void sel(ata *d) {
  outb(d->io + 6, (u8)((d->lba48 ? 0x40 : 0xE0) | d->slave << 4));
  for (int i = 0; i < 4; i++) inb(d->ctl);
}
/* The clock is looked at every 64th poll, not each: it is the TSC, and
 * VirtualBox emulates rdtsc, a trip out to it each, as the port read is */
static int wait(ata *d, int drq) {
  i64 t0 = plat_now_ms();
  for (u32 k = 1;; k++) {
    u8 s = inb(d->io + 7);
    if (!(s & 0x80)) {
      if (s & 0x21) return -1;                           /* an error, a fault */
      if (!drq || (s & 0x08)) return 0;
    }
    if (!(k & 63) && plat_now_ms() - t0 > 10000) return -1;
    io_pause();
  }
}
static void cmd(ata *d, u32 lba, u32 n, int write) {
  if (d->lba48) {
    outb(d->io + 6, (u8)(0x40 | d->slave << 4));
    outb(d->io + 2, (u8)(n >> 8)); outb(d->io + 3, (u8)(lba >> 24)); outb(d->io + 4, 0); outb(d->io + 5, 0);
    outb(d->io + 2, (u8)n); outb(d->io + 3, (u8)lba); outb(d->io + 4, (u8)(lba >> 8)); outb(d->io + 5, (u8)(lba >> 16));
    outb(d->io + 7, d->mult > 1 ? (write ? 0x39 : 0x29) : (write ? 0x34 : 0x24));   /* WRITE / READ (MULTIPLE | SECTORS) EXT */
  } else {
    outb(d->io + 6, (u8)(0xE0 | d->slave << 4 | ((lba >> 24) & 15)));
    outb(d->io + 2, (u8)n);
    outb(d->io + 3, (u8)lba); outb(d->io + 4, (u8)(lba >> 8)); outb(d->io + 5, (u8)(lba >> 16));
    outb(d->io + 7, d->mult > 1 ? (write ? 0xC5 : 0xC4) : (write ? 0x30 : 0x20));
  }
}
/* READ or WRITE DMA (EXT) of K sectors at LBA: K to 256, 0 is 256 in LBA28's
 * count; more, to 2048, an EXT command (the disk can48: a_most) */
static void dma_cmd(ata *d, u32 lba, u32 k, int write) {
  if (d->lba48 || k > 256) {
    outb(d->io + 6, (u8)(0x40 | d->slave << 4));
    outb(d->io + 2, (u8)(k >> 8)); outb(d->io + 3, (u8)(lba >> 24)); outb(d->io + 4, 0); outb(d->io + 5, 0);
    outb(d->io + 2, (u8)k); outb(d->io + 3, (u8)lba); outb(d->io + 4, (u8)(lba >> 8)); outb(d->io + 5, (u8)(lba >> 16));
    outb(d->io + 7, write ? 0x35 : 0x25);                /* WRITE / READ DMA EXT */
  } else {
    outb(d->io + 6, (u8)(0xE0 | d->slave << 4 | ((lba >> 24) & 15)));
    outb(d->io + 2, (u8)k);
    outb(d->io + 3, (u8)lba); outb(d->io + 4, (u8)(lba >> 8)); outb(d->io + 5, (u8)(lba >> 16));
    outb(d->io + 7, write ? 0xCA : 0xC8);                /* WRITE / READ DMA */
  }
}
/* K sectors (to 128) at LBA by DMA: 0, or -1 */
static int rw_dma(ata *d, int write, u32 lba, u32 k, u8 *buf) {
  int ch = d->io == 0x170 ? 1 : 0;
  sel(d);
  if (wait(d, 0)) return -1;
  if (write) memcpy(ide_dma_buf, buf, k * 512);
  ide_dma_arm(ch, k * 512, !write);
  dma_cmd(d, lba, k, write);
  if (ide_dma_run(ch, !write, 10000)) return -1;
  if (wait(d, 0)) return -1;
  if (!write) memcpy(buf, ide_dma_buf, k * 512);
  return 0;
}
/* ---- a DMA command of up to 1 MB, from the disks' own buffer ----
 * a_buf (1 MB, below 4 GB, 64 KB-aligned) and its table a_prd, a 64 KB
 * entry each, as many as N's sectors need (16 at most): a command of
 * BLK_MAX_RUN's 2048 sectors (plan-fastdisk D5) where it was 128 KB, two
 * entries, for the queue's alone, and 64 KB through the CD's buffer for
 * the rest. Both rw_ and the queue's start use it; dev.c runs one command
 * on the PC's disks at a time, and rw_ only while none is started (a_d) */
static ata *a_d;
static u32 a_most(ata *d) { u32 m = d->can48 ? 2048 : 256; return m < a_cap ? m : a_cap; }
/* the table made for N sectors, the bus master armed, the command given,
 * the bus master started */
static void a_issue(ata *d, int write, u32 lba, u32 n) {
  u32 bm = ide_bm[d->io == 0x170 ? 1 : 0], len = n * 512, off = 0, i = 0;
  while (off < len) {
    u32 c = len - off > 65536 ? 65536 : len - off;
    a_prd[2 * i] = (u32)(uintptr_t)a_buf + off;
    a_prd[2 * i + 1] = (c & 0xFFFF) | (off + c >= len ? 0x80000000u : 0);   /* 0: 64 KB; the table's end */
    off += c; i++;
  }
  outb(bm, 0);
  outl(bm + 4, (u32)(uintptr_t)a_prd);
  outb(bm + 2, (u8)(inb(bm + 2) | 6));                   /* the interrupt and error bits cleared */
  outb(bm, write ? 0 : 8);
  dma_cmd(d, lba, n, write);
  outb(bm, (u8)((write ? 0 : 8) | 1));                   /* started */
}
/* the command a_issue gave looked at (BLOCK: until it ends), *POLLS
 * counting the looks from T0: 0 while it runs, 1 done, -1 failed (or 10 s
 * gone); the bus master stopped once it ends */
static int a_end(ata *d, int write, i64 t0, u32 *polls, int block) {
  u32 bm = ide_bm[d->io == 0x170 ? 1 : 0];
  int r = 0;
  for (;;) {
    u8 s = inb(bm + 2);
    if (s & 2) { r = -1; break; }                        /* the bus master's error */
    if (!(s & 1) || (s & 4)) {                           /* no longer active, or the device's done */
      u8 st = inb(d->io + 7);
      if (!(st & 0x80)) { if (st & 0x21) r = -1; break; }
    }
    /* the clock every 64th look: the TSC, a trip out of VirtualBox each */
    if (!(++*polls & 63) && plat_now_ms() - t0 > 10000) { r = -1; break; }
    if (!block) return 0;
    io_pause();
  }
  outb(bm, write ? 0 : 8);                               /* the bus master stopped */
  return r < 0 ? -1 : 1;
}
/* K sectors (to a_most) at LBA by one DMA command from a_buf, waited for: 0, or -1 */
static int rw_big(ata *d, int write, u32 lba, u32 k, u8 *buf) {
  u32 polls = 0;
  sel(d);
  if (wait(d, 0)) return -1;
  if (write && buf != a_buf) memcpy(a_buf, buf, k * 512);  /* (poll's again: from a_buf, its later parts below it) */
  i64 t0 = plat_now_ms();
  a_issue(d, write, lba, k);
  if (a_end(d, write, t0, &polls, 1) < 0) return -1;
  if (!write) memcpy(buf, a_buf, k * 512);
  return 0;
}
static int rw_(blkdev *b, int write, u32 lba, u32 n, u8 *buf);
/* every transfer counted: the disk's, and all of them (HOST's io, diskioN) */
unsigned long long ata_io_rd, ata_io_wr;
static int rw(blkdev *b, int write, u32 lba, u32 n, u8 *buf) {
  int r = rw_(b, write, lba, n, buf);
  if (!r) {
    unsigned long long by = (unsigned long long)n * 512;
    if (write) { b->io_wr += by; ata_io_wr += by; } else { b->io_rd += by; ata_io_rd += by; }
  }
  return r;
}
static int rw_(blkdev *b, int write, u32 lba, u32 n, u8 *buf) {
  ata *d = (ata *)b;
  /* by DMA where it can, up to 1 MB a command from the disks' buffer (64
   * KB from the CD's where there is none); once that fails, by PIO from then on */
  while (n && d->dma) {
    u32 k;
    if (a_buf && !a_d) {
      k = n > a_most(d) ? a_most(d) : n;
      if (rw_big(d, write, lba, k, buf)) {
        /* a machine whose disk will not take 1 MB: 128 KB from then on, DMA kept */
        if (k > 256) { d->can48 = 0; d->b.most = 256; continue; }
        d->dma = 0; break;
      }
    } else {
      k = n > 128 ? 128 : n;
      if (rw_dma(d, write, lba, k, buf)) { d->dma = 0; break; }
    }
    lba += k; n -= k; buf += k * 512;
  }
  while (n) {
    u32 k = n > 128 ? 128 : n;
    sel(d);
    if (wait(d, 0)) return -1;
    cmd(d, lba, k, write);
    for (u32 i = 0; i < k; ) {
      u32 blk = k - i < (u32)d->mult ? k - i : (u32)d->mult;    /* a DRQ block */
      if (wait(d, 1)) return -1;
      if (write) outsw(d->io, buf, 256 * blk); else insw(d->io, buf, 256 * blk);
      buf += 512 * blk; i += blk;
    }
    if (write && wait(d, 0)) return -1;
    lba += k; n -= k;
  }
  return 0;
}
/* ---- a command that does not wait (dev.c's queue: one at a time) ----
 * Up to a_most's sectors (1 MB) in one DMA command from the disks' buffer
 * (a_issue): started, and left to the controller while the processor goes
 * back to its machines. poll finds the bus master stopped or the device's
 * interrupt, and the drive no longer busy. A failed one is done again by
 * rw, by PIO (DMA given up, as rw_ does) */
static int a_write; static u8 *a_dst; static u32 a_lba, a_n, a_polls; static i64 a_t0;
static int start(blkdev *b, int write, u32 lba, u32 n, u8 *buf) {
  ata *d = (ata *)b;
  u32 bm = ide_bm[d->io == 0x170 ? 1 : 0];
  if (!d->dma || !a_buf || !bm || !n || n > a_most(d) || a_d) return -1;
  sel(d);
  if (wait(d, 0)) return -1;
  if (write) memcpy(a_buf, buf, n * 512);
  a_t0 = plat_now_ms(); a_polls = 0;
  a_issue(d, write, lba, n);
  a_d = d; a_write = write; a_dst = buf; a_lba = lba; a_n = n;
  return 0;
}
static int poll(blkdev *b, int block) {
  ata *d = a_d;
  if (!d) return -1;
  int r = a_end(d, a_write, a_t0, &a_polls, block);
  if (!r) return 0;
  a_d = 0;
  /* failed: done again by rw, in 128 KB commands where it was more (can48
   * off), else by PIO (DMA given up) */
  if (r < 0) {
    if (a_n > 256) { d->can48 = 0; d->b.most = 256; } else d->dma = 0;
    return rw(b, a_write, a_lba, a_n, a_write ? a_buf : a_dst) ? -1 : 1;
  }
  if (!a_write) memcpy(a_dst, a_buf, a_n * 512);
  unsigned long long by = (unsigned long long)a_n * 512;
  if (a_write) { b->io_wr += by; ata_io_wr += by; } else { b->io_rd += by; ata_io_rd += by; }
  return 1;
}

static int flush(blkdev *b) {
  ata *d = (ata *)b;
  sel(d);
  if (wait(d, 0)) return -1;
  outb(d->io + 6, (u8)(0xA0 | d->slave << 4));
  outb(d->io + 7, d->lba48 ? 0xEA : 0xE7);               /* FLUSH CACHE (EXT) */
  return wait(d, 0);
}

/* an ATA disk at this channel and position: 1, its size in d */
static int identify(ata *d) {
  if (inb(d->io + 7) == 0xFF) return 0;
  outb(d->ctl, 0x02);
  outb(d->io + 6, (u8)(0xA0 | d->slave << 4));
  for (int i = 0; i < 15; i++) inb(d->io + 7);
  outb(d->io + 2, 0); outb(d->io + 3, 0); outb(d->io + 4, 0); outb(d->io + 5, 0);
  outb(d->io + 7, 0xEC);
  if (inb(d->io + 7) == 0) return 0;
  i64 t0 = plat_now_ms();
  while (inb(d->io + 7) & 0x80) if (plat_now_ms() - t0 > 2000) return 0;
  if (inb(d->io + 4) || inb(d->io + 5)) return 0;      /* ATAPI or SATA */
  if (wait(d, 1)) return 0;
  u16 id[256];
  insw(d->io, id, 256);
  u32 s28 = (u32)id[60] | (u32)id[61] << 16;
  uint64_t s48 = (uint64_t)id[100] | (uint64_t)id[101] << 16 | (uint64_t)id[102] << 32;
  d->can48 = (id[83] & (1u << 10)) != 0;
  d->lba48 = d->can48 && s48 > s28;
  d->b.most = a_most(d);                                 /* dev.c's merged writes */
  uint64_t s = d->lba48 ? s48 : s28;
  d->b.sectors = s > 0xFFFFFFFFull ? 0xFFFFFFFFu : (u32)s;      /* 2 TB at most */
  /* DMA, where the controller has a bus master and the disk says it can (word 49) */
  d->dma = ide_bm[d->io == 0x170 ? 1 : 0] && (id[49] & (1u << 8));
  /* multiple mode: as many sectors a DRQ block as it takes, to 16 */
  d->mult = 1;
  u32 mm = id[47] & 0xFF;
  if (mm >= 2) {
    if (mm > 16) mm = 16;
    while (mm & (mm - 1)) mm &= mm - 1;                /* a power of two */
    outb(d->io + 6, (u8)(0xA0 | d->slave << 4));
    outb(d->io + 2, (u8)mm);
    outb(d->io + 7, 0xC6);                               /* SET MULTIPLE MODE */
    if (!wait(d, 0)) d->mult = (int)mm;
  }
  char *w = d->b.what; int k = 0;
  const char *pos = d->io == 0x1F0 ? "primary " : "secondary ";
  while (*pos) w[k++] = *pos++;
  pos = d->slave ? "slave, " : "master, ";
  while (*pos) w[k++] = *pos++;
  for (int i = 0; i < 20 && k < 46; i++) {               /* the model, its words byte-swapped */
    char a = (char)(id[27 + i] >> 8), b = (char)id[27 + i];
    if (a != ' ' || (k && w[k - 1] != ' ')) w[k++] = a;
    if (k < 46 && (b != ' ' || w[k - 1] != ' ')) w[k++] = b;
  }
  while (k && w[k - 1] == ' ') k--;
  w[k] = 0;
  return d->b.sectors > 0;
}

/* the ATA disk at IO's channel, master or SLAVE, as a block device: 0 if
 * there is none (the store's, handed over: store.c, store_release) */
blkdev *ata_one(u32 io, int slave) {
  ata *d = xmalloc(sizeof *d);
  d->io = io; d->ctl = io == 0x1F0 ? 0x3F6 : 0x376; d->slave = slave;
  if (!identify(d)) { xfree(d); return 0; }
  d->b.rw = rw; d->b.flush = flush; d->b.start = start; d->b.poll = poll; d->b.ctx = d;
  return &d->b;
}

/* every ATA disk but the one at (skip_io, skip_slave), as block devices
 * into blks[*n] on, at most max; how many */
int ata_find(blkdev **blks, int *n, int max, u32 skip_io, int skip_slave) {
  static const u32 ports[2][2] = {{0x1F0, 0x3F6}, {0x170, 0x376}};
  int found = 0;
  for (int ch = 0; ch < 2; ch++)
    for (int s = 0; s < 2 && *n < max; s++) {
      if (ports[ch][0] == skip_io && s == skip_slave) continue;
      ata *d = xmalloc(sizeof *d);
      d->io = ports[ch][0]; d->ctl = ports[ch][1]; d->slave = s;
      if (!identify(d)) { xfree(d); continue; }
      d->b.rw = rw; d->b.flush = flush; d->b.start = start; d->b.poll = poll; d->b.ctx = d;
      blks[(*n)++] = &d->b;
      found++;
    }
  return found;
}
