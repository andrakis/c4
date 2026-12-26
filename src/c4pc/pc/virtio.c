/* virtio.c -- QEMU/KVM's virtio disks as block devices (dev.c BLK_*), beside
 * ata.c's IDE and ahci.c's SATA ones (~/gate/plans/plan-fastdisk.md D8,
 * option I): -drive if=virtio, a virtio-blk-pci device. Under nested QEMU a
 * command costs one exit (the notify) where IDE's cost about sixteen and
 * AHCI's several.
 *
 * The legacy interface (virtio 0.9.5) only: its registers in BAR0's I/O
 * ports, one virtqueue in memory below 4 GB at a page's start. QEMU's
 * virtio-blk-pci is transitional by default (legacy and modern both), on
 * -machine pc and on q35's root bus; a modern-only one (device 1042h, or a
 * transitional one given disable-legacy=on, which has no I/O BAR) is told
 * on the console and not used. VirtualBox has virtio-scsi only and VMware
 * no virtio at all: this is for QEMU/KVM.
 *
 * As ahci.c: no interrupt (VRING_AVAIL_F_NO_INTERRUPT), polled. A command
 * is three descriptors or more: its header (type, sector), its sectors
 * (one descriptor, or several where the device has SIZE_MAX or SEG_MAX),
 * and its status byte. Its end is the used ring's index moving, read in our
 * memory, so looking costs no exit; the notify is left out while the
 * device says it is already looking (VRING_USED_F_NO_NOTIFY).
 *
 * rw, start/poll: one at a time, slot 0, straight to or from the caller's
 * buffer where it is below 4 GB, else by a buffer of 1 MB (BLK_MAX_RUN) of
 * our own. qstart/qpoll (dev.c's queue, --blk-ncq N): up to DEPTH at once,
 * a slot each; the device ends them in its own order. A failed one (its
 * status not OK), or 10 s without an end, has the device reset and set up
 * again and every command in flight done again alone by rw, those that fail
 * again told (as ahci.c's qagain); dev.c never has two on a sector in
 * flight, so their order does not matter. --blk-fail-ncq N (ahci.c's
 * ahci_fail_ncq): the Nth command started beside another brings a read
 * past the disk's end with it on the spare slot, so the device fails it and
 * the rest are done again.
 *
 * Discard (VIRTIO_BLK_F_DISCARD) is not offered: it waits for blkdev's
 * discard hook (plan guest-trim). */
#include "../c4pc.h"
#include "../clib.h"     /* not <string.h>: helios's gcc fortifies memcpy (__memcpy_chk), which the bare libc has not */

static inline void outb(u32 p, u8 v) { __asm__ volatile("outb %0,%w1" : : "a"(v), "Nd"(p)); }
static inline void outw(u32 p, u16 v) { __asm__ volatile("outw %0,%w1" : : "a"(v), "Nd"(p)); }
static inline void outl(u32 p, u32 v) { __asm__ volatile("outl %0,%w1" : : "a"(v), "Nd"(p)); }
static inline u8 inb(u32 p) { u8 v; __asm__ volatile("inb %w1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline u16 inw(u32 p) { u16 v; __asm__ volatile("inw %w1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline u32 inl(u32 p) { u32 v; __asm__ volatile("inl %w1,%0" : "=a"(v) : "Nd"(p)); return v; }
static u32 pci_rd(u32 bus, u32 dev, u32 fn, u32 off) {
  outl(0xCF8, 0x80000000u | bus << 16 | dev << 11 | fn << 8 | (off & 0xfc));
  return inl(0xCFC);
}
static void pci_wr(u32 bus, u32 dev, u32 fn, u32 off, u32 v) {
  outl(0xCF8, 0x80000000u | bus << 16 | dev << 11 | fn << 8 | (off & 0xfc));
  outl(0xCFC, v);
}

/* the legacy registers (BAR0, I/O), and the disk's configuration after them (no MSI-X) */
enum { R_DFEAT = 0x00, R_GFEAT = 0x04, R_QPFN = 0x08, R_QSIZE = 0x0C, R_QSEL = 0x0E, R_QNOTIFY = 0x10,
       R_STATUS = 0x12, R_ISR = 0x13, R_CFG = 0x14 };
enum { S_ACK = 1, S_DRIVER = 2, S_OK = 4, S_FAILED = 128 };
enum { F_SIZE_MAX = 1u << 1, F_SEG_MAX = 1u << 2, F_RO = 1u << 5, F_FLUSH = 1u << 9 };
enum { T_IN = 0, T_OUT = 1, T_FLUSH = 4 };
enum { D_NEXT = 1, D_WRITE = 2 };                            /* a descriptor's flags: chained; the device writes it */
#define VBUF 1048576u                                        /* BLK_MAX_RUN's 2048 sectors */
#define SLOTS 9                                              /* 8 in flight at most, and a spare for --blk-fail-ncq */

typedef struct { uint64_t addr; u32 len; u16 flags, next; } vdesc;
typedef struct { u32 type, prio; uint64_t sector; } vhdr;

typedef struct vdisk {
  blkdev b;
  u32 io, qn, k, segs, seg_bytes;                            /* its ports; the queue's size; descriptors a slot, data ones of them, bytes each */
  u32 feat, ringbytes;
  u8 *ring;                                                  /* the queue: descriptors, avail ring, then (a page on) used */
  vdesc *desc;
  volatile u16 *avail;                                       /* flags, idx, ring[qn] */
  volatile u16 *used;                                        /* flags, idx, then {u32 id, len}[qn] */
  u16 aidx, uidx;                                            /* avail's next index; the used ones looked at */
  vhdr *hdr; volatile u8 *st;                                /* a header and a status byte a slot */
  u8 *buf; u32 bufn;                                         /* our buffer, its sectors */
  int busy, write;                                           /* start/poll's command */
  u8 *dst; u32 lba, n; u8 *src;                              /* ... its caller's buffer, and the one the device has */
  i64 t0;
  u32 depth, qact, qpoison;                                  /* qstart: slots at most, those in flight, a test's bad one's */
  struct { int write; u32 lba, n; u8 *buf; } qt[SLOTS];
} vdisk;

static void io_pause(void) { for (int i = 0; i < 64; i++) __asm__ volatile("pause"); }
static void mb(void) { __asm__ volatile("mfence" ::: "memory"); }
/* memory the device reads and writes: N bytes at a multiple of ALIGN, below 4 GB, or 0 */
static u8 *dma_mem(u32 n, u32 align) {
  u8 *raw = xmalloc(n + align);
  uintptr_t a = ((uintptr_t)raw + align - 1) & ~(uintptr_t)(align - 1);
  return (uint64_t)a + n > 0xFFFFFFFFull ? 0 : (u8 *)a;
}
static int below4g(const u8 *p, u32 bytes) { return (uint64_t)(uintptr_t)p + bytes <= 0xFFFFFFFFull; }

/* the device reset, its features agreed and its queue given: 0, or -1 */
static int setup(vdisk *d) {
  outb(d->io + R_STATUS, 0);                                 /* reset: the queue forgotten */
  for (int i = 0; i < 1000 && inb(d->io + R_STATUS); i++) io_pause();
  outb(d->io + R_STATUS, S_ACK);
  outb(d->io + R_STATUS, S_ACK | S_DRIVER);
  d->feat = inl(d->io + R_DFEAT) & (F_SIZE_MAX | F_SEG_MAX | F_RO | F_FLUSH);
  outl(d->io + R_GFEAT, d->feat);
  outw(d->io + R_QSEL, 0);
  if (inw(d->io + R_QSIZE) != d->qn) { outb(d->io + R_STATUS, S_FAILED); return -1; }
  memset(d->ring, 0, d->ringbytes);
  d->avail[0] = 1;                                           /* VRING_AVAIL_F_NO_INTERRUPT */
  d->aidx = d->uidx = 0;
  outl(d->io + R_QPFN, (u32)((uintptr_t)d->ring >> 12));
  outb(d->io + R_STATUS, S_ACK | S_DRIVER | S_OK);
  return (inb(d->io + R_STATUS) & S_FAILED) ? -1 : 0;
}

/* slot S's command put in the avail ring and the device told: TYPE at LBA,
 * N sectors to or from BUF (0 sectors: a flush) */
static void issue(vdisk *d, int s, u32 type, u32 lba, u32 n, u8 *buf) {
  u32 h = (u32)s * d->k, i = h;
  vhdr *hd = &d->hdr[s];
  hd->type = type; hd->prio = 0; hd->sector = lba;
  d->st[s * 16] = 0xFF;
  d->desc[i].addr = (uintptr_t)hd; d->desc[i].len = sizeof *hd; d->desc[i].flags = D_NEXT; d->desc[i].next = (u16)(i + 1); i++;
  for (u32 off = 0, bytes = n * 512; off < bytes; off += d->seg_bytes) {
    u32 len = bytes - off < d->seg_bytes ? bytes - off : d->seg_bytes;
    d->desc[i].addr = (uintptr_t)(buf + off); d->desc[i].len = len;
    d->desc[i].flags = D_NEXT | (type == T_IN ? D_WRITE : 0); d->desc[i].next = (u16)(i + 1); i++;
  }
  d->desc[i].addr = (uintptr_t)&d->st[s * 16]; d->desc[i].len = 1; d->desc[i].flags = D_WRITE; d->desc[i].next = 0;
  d->avail[2 + d->aidx % d->qn] = (u16)h;
  __asm__ volatile("" ::: "memory");
  d->avail[1] = ++d->aidx;
  mb();                                                      /* the index seen before the device's flag is read */
  if (!(d->used[0] & 1)) outw(d->io + R_QNOTIFY, 0);         /* VRING_USED_F_NO_NOTIFY: it is looking already */
}
/* the commands the device has ended since the last look: their slots, and
 * those whose status was not OK in *bad */
static u32 reap(vdisk *d, u32 *bad) {
  u32 done = 0;
  while (d->uidx != d->used[1]) {
    __asm__ volatile("" ::: "memory");
    volatile u32 *e = (volatile u32 *)(d->used + 2) + 2 * (d->uidx % d->qn);
    u32 s = e[0] / d->k;
    d->uidx++;
    if (s >= SLOTS) continue;
    done |= 1u << s;
    if (d->st[s * 16] != 0) *bad |= 1u << s;
  }
  return done;
}

extern unsigned long long ata_io_rd, ata_io_wr;              /* ata.c: HOST's io, every disk's */
static void counted(blkdev *b, int write, u32 n) {
  unsigned long long by = (unsigned long long)n * 512;
  if (write) { b->io_wr += by; ata_io_wr += by; } else { b->io_rd += by; ata_io_rd += by; }
}
/* slot 0's command, waited for: 0, or -1 (the device set up again) */
static int run(vdisk *d, u32 type, u32 lba, u32 n, u8 *buf) {
  i64 t0 = plat_now_ms();
  issue(d, 0, type, lba, n, buf);
  for (u32 k = 1;; k++) {
    u32 bad = 0, done = reap(d, &bad);
    if (done & 1) {
      if (!(bad & 1)) return 0;
      break;
    }
    if (!(k & 63) && plat_now_ms() - t0 > 10000) break;
    io_pause();
  }
  setup(d);
  return -1;
}
static int rw(blkdev *b, int write, u32 lba, u32 n, u8 *buf) {
  vdisk *d = (vdisk *)b;
  if (d->busy || d->qact) return -1;
  if ((uint64_t)lba + n > b->sectors) return -1;
  while (n) {
    u32 k = n > d->bufn ? d->bufn : n;
    int direct = below4g(buf, k * 512);
    int r = -1;
    for (int tries = 0; tries < 2 && r; tries++) {
      if (write && !direct) memcpy(d->buf, buf, k * 512);
      r = run(d, write ? T_OUT : T_IN, lba, k, direct ? buf : d->buf);
    }
    if (r) return -1;
    if (!write && !direct) memcpy(buf, d->buf, k * 512);
    counted(b, write, k);
    lba += k; n -= k; buf += k * 512;
  }
  return 0;
}
/* dev.c's queue runs one command at a time on every device but one with a
 * depth: the one started is the one poll looks at */
static vdisk *running;
static int start(blkdev *b, int write, u32 lba, u32 n, u8 *buf) {
  vdisk *d = (vdisk *)b;
  if (running || d->busy || d->qact || !n || n > d->bufn || (uint64_t)lba + n > b->sectors) return -1;
  u8 *src = below4g(buf, n * 512) ? buf : d->buf;
  if (write && src != buf) memcpy(d->buf, buf, n * 512);
  d->busy = 1; d->write = write; d->dst = buf; d->src = src; d->lba = lba; d->n = n; d->t0 = plat_now_ms();
  issue(d, 0, write ? T_OUT : T_IN, lba, n, src);
  running = d;
  return 0;
}
static int poll(blkdev *b, int wait) {
  vdisk *d = running;
  (void)b;
  if (!d) return -1;
  for (u32 k = 1;; k++) {
    u32 bad = 0, done = reap(d, &bad);
    if (done & 1) {
      d->busy = 0; running = 0;
      if (bad & 1) { setup(d); return rw(&d->b, d->write, d->lba, d->n, d->dst) ? -1 : 1; }
      if (!d->write && d->src != d->dst) memcpy(d->dst, d->src, d->n * 512);
      counted(&d->b, d->write, d->n);
      return 1;
    }
    if (!(k & 63) && plat_now_ms() - d->t0 > 10000) {
      d->busy = 0; running = 0;
      setup(d);
      return rw(&d->b, d->write, d->lba, d->n, d->dst) ? -1 : 1;
    }
    if (!wait) return 0;
    io_pause();
  }
}
static int flush(blkdev *b) {
  vdisk *d = (vdisk *)b;
  if (d->busy || d->qact) return -1;
  if (!(d->feat & F_FLUSH)) return 0;                        /* no cache of its own: every write is through */
  return run(d, T_FLUSH, 0, 0, 0);
}

/* ---- several at once (dev.c's queue: --blk-ncq N) ---- */
extern unsigned long long blk_merges[];
extern u32 ahci_fail_ncq;                                    /* ahci.c: --blk-fail-ncq N, for this disk's queue too */
static u32 q_beside;
static int qstart(blkdev *b, int tag, int write, u32 lba, u32 n, u8 *buf) {
  vdisk *d = (vdisk *)b;
  if (d->busy || running || tag < 0 || (u32)tag >= d->depth || (d->qact >> tag & 1) || !n || n > d->bufn ||
      (uint64_t)lba + n > b->sectors || !below4g(buf, n * 512)) return -1;
  for (u32 t = 0; t < d->depth; t++)
    if ((d->qact >> t & 1) && d->qt[t].lba < lba + n && lba < d->qt[t].lba + d->qt[t].n) blk_merges[5]++;
  int beside = d->qact != 0;
  if (!beside) d->t0 = plat_now_ms();
  d->qt[tag].write = write; d->qt[tag].lba = lba; d->qt[tag].n = n; d->qt[tag].buf = buf;
  d->qact |= 1u << tag;
  issue(d, tag, write ? T_OUT : T_IN, lba, n, buf);
  if (beside && ahci_fail_ncq && ++q_beside == ahci_fail_ncq && !d->qpoison) {
    d->qpoison = 1u << d->depth;
    issue(d, (int)d->depth, T_IN, d->b.sectors, 1, d->buf);   /* past the end: the device fails it */
  }
  return 0;
}
/* the device set up again, every command in flight done again alone */
static u32 qagain(vdisk *d, u32 *failed) {
  u32 all = d->qact;
  blk_merges[6]++;
  d->qact = 0; d->qpoison = 0;
  setup(d);
  for (u32 t = 0; t < d->depth; t++)
    if (all >> t & 1) {
      blk_merges[7]++;
      if (rw(&d->b, d->qt[t].write, d->qt[t].lba, d->qt[t].n, d->qt[t].buf)) *failed |= 1u << t;
    }
  return all;
}
static u32 qpoll(blkdev *b, int wait, u32 *failed) {
  vdisk *d = (vdisk *)b;
  *failed = 0;
  if (!d->qact) return 0;
  for (u32 k = 1;; k++) {
    u32 bad = 0, done = reap(d, &bad);
    if (bad) return qagain(d, failed);                       /* the poison's among them, or a real failure */
    done &= d->qact;
    if (done) {
      d->qact &= ~done; d->t0 = plat_now_ms();
      for (u32 t = 0; t < d->depth; t++) if (done >> t & 1) counted(&d->b, d->qt[t].write, d->qt[t].n);
      return done;
    }
    if (!(k & 63) && plat_now_ms() - d->t0 > 10000) return qagain(d, failed);
    if (!wait) return 0;
    io_pause();
  }
}

/* the virtio disk at this function, its legacy ports IO: a block device, or 0 */
static vdisk *disk_at(u32 io, int nth, u32 bus, u32 dev, u32 fn, void (*say)(const char *)) {
  vdisk *d = xmalloc(sizeof *d);
  d->io = io;
  outb(io + R_STATUS, 0);
  outw(io + R_QSEL, 0);
  d->qn = inw(io + R_QSIZE);
  if (d->qn < 3 || (d->qn & (d->qn - 1))) { if (say) say("c4pc: a virtio disk with no usable queue, not used\n"); return 0; }
  u32 bytes = (d->qn * 16 + 6 + d->qn * 2 + 4095) / 4096 * 4096 + (6 + d->qn * 8 + 4095) / 4096 * 4096;
  d->ring = dma_mem(bytes, 4096); d->ringbytes = bytes;
  d->hdr = (vhdr *)dma_mem(SLOTS * sizeof(vhdr), 16);
  d->st = dma_mem(SLOTS * 16, 16);
  extern u32 pc_heap_free_bytes;                             /* 1 MB where c4pc has 128 MB free, else 128 KB (ahci.c's the same) */
  d->bufn = pc_heap_free_bytes >= (128u << 20) ? VBUF / 512 : 256;
  d->buf = dma_mem(d->bufn * 512, 4096);
  if (!d->ring || !d->hdr || !d->st || !d->buf) return 0;
  d->desc = (vdesc *)d->ring;
  d->avail = (volatile u16 *)(d->ring + d->qn * 16);
  d->used = (volatile u16 *)(d->ring + (d->qn * 16 + 6 + d->qn * 2 + 4095) / 4096 * 4096);
  if (setup(d)) { if (say) say("c4pc: a virtio disk that would not start, not used\n"); return 0; }
  /* the slots: K descriptors each, header and status among them */
  d->k = d->qn / SLOTS;
  if (d->k < 3) { d->k = d->qn; d->depth = 1; } else d->depth = SLOTS - 1;
  d->segs = d->k - 2;
  u32 seg_max = inl(io + R_CFG + 12), size_max = inl(io + R_CFG + 8);
  if ((d->feat & F_SEG_MAX) && seg_max && seg_max < d->segs) d->segs = seg_max;
  d->seg_bytes = VBUF;
  if ((d->feat & F_SIZE_MAX) && size_max >= 4096 && size_max < VBUF) d->seg_bytes = size_max & ~511u;
  u32 most = (uint64_t)d->segs * d->seg_bytes / 512 > d->bufn ? d->bufn : d->segs * d->seg_bytes / 512;
  if (!most) return 0;
  d->bufn = most;
  d->b.most = most;                                          /* dev.c's merged writes */
  uint64_t cap = (uint64_t)inl(io + R_CFG) | (uint64_t)inl(io + R_CFG + 4) << 32;
  d->b.sectors = cap > 0xFFFFFFFFull ? 0xFFFFFFFFu : (u32)cap;   /* 2 TB at most */
  if (!d->b.sectors) return 0;
  d->b.flags = (d->feat & F_RO) ? 1 : 0;
  char *w = d->b.what; int k = 0;
  static const char hx[] = "0123456789abcdef";
  const char *s = "virtio disk ";
  while (*s) w[k++] = *s++;
  w[k++] = (char)('0' + nth % 10);
  w[k++] = ' '; w[k++] = '(';
  w[k++] = hx[bus >> 4 & 15]; w[k++] = hx[bus & 15]; w[k++] = ':';
  w[k++] = hx[dev >> 4 & 1]; w[k++] = hx[dev & 15]; w[k++] = '.'; w[k++] = (char)('0' + fn);
  w[k++] = ')';
  if (d->feat & F_RO) { s = ", read-only"; while (*s) w[k++] = *s++; }
  w[k] = 0;
  d->b.rw = rw; d->b.flush = flush; d->b.start = start; d->b.poll = poll; d->b.ctx = d;
  if (d->depth > 1) { d->b.depth = d->depth; d->b.qstart = qstart; d->b.qpoll = qpoll; }
  return d;
}

/* the virtio disks on PCI buses 0-7, as block devices into blks[*n] on, at
 * most max; how many. SAY: what is found, for the console */
int virtio_find(blkdev **blks, int *n, int max, void (*say)(const char *)) {
  int got = 0, nth = 0;
  for (u32 bus = 0; bus < 8; bus++)
    for (u32 dev = 0; dev < 32; dev++)
      for (u32 fn = 0; fn < 8; fn++) {
        u32 id = pci_rd(bus, dev, fn, 0);
        if ((id & 0xffff) == 0xffff) { if (fn == 0) break; continue; }
        int multi = fn == 0 && (pci_rd(bus, dev, 0, 0x0C) & 0x800000);
        if ((id & 0xffff) == 0x1AF4 && (id >> 16) == 0x1042) {
          if (say) say("c4pc: virtio disk: modern-only device, not supported\n");
        } else if ((id & 0xffff) == 0x1AF4 && (id >> 16) == 0x1001) {
          u32 bar = pci_rd(bus, dev, fn, 0x10);
          if (!(bar & 1) || !(bar & ~3u)) {
            if (say) say("c4pc: virtio disk: modern-only device, not supported\n");
          } else if (*n < max) {
            pci_wr(bus, dev, fn, 4, pci_rd(bus, dev, fn, 4) | 0x405);   /* I/O space, bus master; INTx off */
            vdisk *d = disk_at(bar & ~3u, nth, bus, dev, fn, say);
            if (d) { blks[(*n)++] = &d->b; got++; nth++; }
          }
        }
        if (fn == 0 && !multi) break;
      }
  return got;
}
