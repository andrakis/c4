/* dev.c -- the device registers at 0x100-0x1FF: src/c4bb/sim/devices.js
 * in C, register for register (the comments there say why each is what
 * it is). Not here yet: the mailbox's host side (MBOX_* read 0), the
 * provenance port, downloads (download:NAME is refused). */
#include "c4pc.h"
#include "clib.h"
#include "version.h"

enum {
  UART_TX = 0x100, UART_RX = 0x104, UART_RXAVL = 0x108, TIME_MS = 0x10c, CYCLE_LO = 0x110, CYCLE_HI = 0x114,
  USLP_US = 0x118, SWAP_ADDR = 0x11c, DISK_NAME = 0x120, DISK_FD = 0x124, DISK_ADDR = 0x128, DISK_LEN = 0x12c,
  DISK_CLOSE = 0x130, OPNAME = 0x134, DISK_FLAGS = 0x138, DISK_DRIVE = 0x13c, POWER = 0x140,
  HEAP_BASE = 0x144, HEAP_END = 0x148, INFO_REG = 0x14c, TRAPH_REG = 0x150, INTERVAL_REG = 0x154,
  SWAP_CMD = 0x158, TRESTORE_REG = 0x15c, MODE_REG = 0x160, TT_REG = 0x164, TP_REG = 0x168, HND_REG = 0x16c,
  JMODE_REG = 0x170, JINTERVAL_REG = 0x174, DISK_WNAME = 0x178, DISK_WADDR = 0x17c, DISK_WLEN = 0x180,
  DISK_WCLOSE = 0x184, DISK_COUNT = 0x188, DISK_RO = 0x18c, DISK_EJECT = 0x190, DISK_RESCAN = 0x194,
  RESET = 0x198, RTC_MS = 0x19c, PIT_MS = 0x1a0, UART_TXADDR = 0x1ac, UART_TXLEN = 0x1b0,
  MBOX_BASE = 0x1b4, MBOX_LEN = 0x1b8, MBOX_BELL = 0x1bc, HEAP_USED = 0x1c0, HEAP_GEN = 0x1c4,
  HEAP_RELEASE = 0x1c8, DISK_UNLINK = 0x1cc, CON_TAP = 0x1d0, CON_ADDR = 0x1d4, CON_LEN = 0x1d8,
  CON_IN = 0x1dc, DISK_DIRS = 0x1e0, STACK_BASE = 0x1e4, STACK_TOP = 0x1e8, STACK_GUARD = 0x1ec,
  IMG_CODE = 0x1f0, IMG_DATA = 0x1f4, IMG_BSS = 0x1f8, IMG_END = 0x1fc,
};
#define O_NONBLOCK 0x800
#define FD_KEYBOARD 0
#define TAP_MAX (16u << 20)
#define DISK_WMAX (256u << 20)           /* a file written to a drive, held until it is closed */
#define SWAP_PAGE 4096

enum { FD_FILE = 1, FD_KBD, FD_WRITE, FD_DRV };
struct fdent {
  int kind;
  blob *b; u32 off, len, pos;          /* a file: len bytes of b from off */
  int raw, nonblock;                   /* a keyboard */
  drive *wd; char *wname; u8 *wbuf; u32 wlen, wcap;   /* a file being written */
  drive *rd; u32 where;                /* a file read from its drive as it is read (FD_DRV: len bytes from off) */
};

/* ---- memory as a device reaches it (src/c4bb/sim/arena.js dma ...) ----
 * Every device that reads or writes guest memory at an address it was
 * handed comes through these, so that a user task under the MMU can only
 * hand it its own memory: the range is checked against the task's space
 * (dma_ctx, mmu_dma_check), and a refusal is the task's page fault. In
 * kernel mode a user address is reached through the window (uwin, udir).
 * dma: where [addr, addr + len) is, one run of memory, or -1. PIN: the
 * device may keep the address, so C4IX must not move the pages. */
static i64 dma(machine *m, uword addr, i32 len, int write, int pin) {
  if (m->dma_ctx) return eng_of(m)->mmu_dma_check(m->dma_ctx, addr, len, write, pin);
  if (m->uwin && addr >= m->uwin) {
    if (m->udir) return eng_of(m)->kernel_phys(m, m->udir, addr, pin);
    uword off = addr - m->uwin;
    return off < m->size ? (i64)off : -1;
  }
  return (i64)addr;
}
/* a page the kernel's map has put out to swap, where kernel mode hands a
 * device a user address: 1 and the host's copy of it (0: a slot never
 * written, zeros, unless WRITE, which makes it); 0 if it is not out. The
 * slot is the entry's bits from 12: 40 of them in an 8-byte entry (B2) */
static int dma_swapped(machine *m, uword va, int write, u8 **page) {
  if (m->dma_ctx || !m->udir) return 0;
  i64 pte = eng_of(m)->kernel_pte(m, m->udir, va);
  if ((pte & 1) || !(pte & PTE_SWAP)) return 0;
  uint64_t slot = ((uint64_t)pte >> 12) & (eng_of(m)->wb == 8 ? 0xffffffffffULL : 0xfffffULL);
  if (slot >= m->dv->swap_slots) return 0;
  *page = swap_page(m, (u32)slot, write);
  return 1;
}
static int dma_plain(machine *m, uword addr) { return !m->dma_ctx && !(m->uwin && addr >= m->uwin); }
/* a copy of LEN bytes at addr, a page at a time: how many (short past the end) */
static u32 dma_read(machine *m, uword addr, u32 len, u8 *out) {
  if (dma_plain(m, addr)) {
    if (addr >= m->size) return 0;
    if (len > m->size - addr) len = m->size - addr;
    memcpy(out, m->u8 + addr, len);
    return len;
  }
  for (u32 k = 0; k < len;) {
    uword va = addr + k; u32 r = len - k < 4096 - (u32)(va & 4095) ? len - k : 4096 - (u32)(va & 4095);
    i64 p = dma(m, va, (i32)r, 0, 0);
    if (p >= 0 && p + r <= m->size) memcpy(out + k, m->u8 + p, r);
    else {
      u8 *pg;
      if (!dma_swapped(m, va, 0, &pg)) return k;
      if (pg) memcpy(out + k, pg + (va & 4095), r); else memset(out + k, 0, r);
    }
    k += r;
  }
  return len;
}
/* ... and LEN bytes written there: how many were (short where memory ends) */
static u32 dma_write(machine *m, uword addr, const u8 *b, u32 len) {
  if (dma_plain(m, addr)) {
    if (addr >= m->size) return 0;
    if (len > m->size - addr) len = m->size - addr;
    if (m->dbg_wpw) eng_of(m)->dbg_wrange(m, addr, len, 1, DBG_HOW_DEV);    /* the debugger's (dbg.c) */
    memcpy(m->u8 + addr, b, len);
    return len;
  }
  for (u32 k = 0; k < len;) {
    uword va = addr + k; u32 r = len - k < 4096 - (u32)(va & 4095) ? len - k : 4096 - (u32)(va & 4095);
    i64 p = dma(m, va, (i32)r, 1, 0);
    if (p >= 0 && p + r <= m->size) { if (m->dbg_wpw) eng_of(m)->dbg_wrange(m, (u32)p, r, 1, DBG_HOW_DEV); memcpy(m->u8 + p, b + k, r); }
    else {
      u8 *pg;
      if (!dma_swapped(m, va, 1, &pg)) return k;
      memcpy(pg + (va & 4095), b + k, r);
    }
    k += r;
  }
  return len;
}
/* whether [ADDR, ADDR + LEN) is there to be written (WRITE) or read, page by
 * page as dma_write and dma_read reach it: 1, or 0. For a user task's ask
 * (dma_ctx) a page not there is the task's page fault, now, as a write would
 * be: pc/hv.c probes a command's answer buffer before the command does
 * anything, so the store C4IX runs again once the page is mapped runs the
 * command once, not a second time after it acted */
int dev_dma_probe(machine *m, uword addr, u32 len, int write) {
  if (dma_plain(m, addr)) return addr < m->size && len <= m->size - addr;
  for (u32 k = 0; k < len;) {
    uword va = addr + k; u32 r = len - k < 4096 - (u32)(va & 4095) ? len - k : 4096 - (u32)(va & 4095);
    i64 p = dma(m, va, (i32)r, write, 0);
    if (!(p >= 0 && p + r <= m->size)) { u8 *pg; if (!dma_swapped(m, va, 0, &pg)) return 0; }
    k += r;
  }
  return 1;
}
/* LEN bytes into a machine's memory at ADDR, as a device writes them
 * (pc/hv.c: VM 0's answers): how many were */
u32 dev_dma_write(machine *m, uword addr, const u8 *b, u32 len) { return dma_write(m, addr, b, len); }
u32 dma_cstring(machine *m, uword addr, char *out, u32 max) {
  u32 n = 0;
  i64 p = -1;
  for (u32 k = 0; k < max; k++) {
    uword va = addr + k;
    if (p < 0 || (va & 4095) == 0) { p = dma(m, va, 1, 0, 1); if (p < 0 || p >= m->size) break; }
    else p++;
    u8 b = m->u8[p];
    if (!b) break;
    out[n++] = (char)b;
  }
  out[n] = 0;
  return n;
}
/* arena.js write8: a byte into the device window is a register write */
static void arena_write8(machine *m, u32 a, int v) {
  if (a >= DEV_BASE && a < DEV_END) { dev_write32(m, a & ~3u, v & 0xff); return; }
  if (a < m->size && m->dbg_wpw) eng_of(m)->dbg_wacc(m, a, 1, 1, DBG_HOW_DEV);
  if (a < m->size) m->u8[a] = (u8)v;
}

/* ---- the console ---- */
static void tap_push(machine *m, int b) {
  if (m->dv->tap_len == m->dv->tap_cap) {
    if (m->dv->tap_len >= TAP_MAX) { m->dv->tap_dropped++; return; }
    m->dv->tap_cap = m->dv->tap_cap ? m->dv->tap_cap * 2 : 4096;
    if (m->dv->tap_cap > TAP_MAX) m->dv->tap_cap = TAP_MAX;
    m->dv->tap_buf = xrealloc(m->dv->tap_buf, m->dv->tap_cap);
  }
  m->dv->tap_buf[m->dv->tap_len++] = (u8)b;
}
static void con_byte(machine *m, int b) {
  if (m->dv->tap_on) tap_push(m, b);
  else if (m->dv->on_byte) m->dv->on_byte(m, b);
}
void dev_con_bytes(machine *m, const u8 *b, u32 n) {
  if (m->dv->tap_on) { for (u32 i = 0; i < n; i++) tap_push(m, b[i]); return; }
  if (m->dv->on_byte) for (u32 i = 0; i < n; i++) m->dv->on_byte(m, b[i]);
}
static i32 tap_drain(machine *m, i32 n) {
  if (n < 0) n = 0;
  if ((u32)n > m->dv->tap_len) n = (i32)m->dv->tap_len;
  u32 a = (u32)m->dv->tap_addr;
  int mine = !m->uwin || a < m->uwin;
  if (a < 0x1000 || (mine && a >= m->size)) return 0;
  if (mine && (u32)n > m->size - a) n = (i32)(m->size - a);
  if (!n) return 0;
  dma_write(m, a, m->dv->tap_buf, (u32)n);
  memmove(m->dv->tap_buf, m->dv->tap_buf + n, m->dv->tap_len - (u32)n);
  m->dv->tap_len -= (u32)n;
  return n;
}
static i32 tap_read(machine *m, u32 addr, i32 len) {
  i32 left = (i32)(m->dv->tap_in_len - m->dv->tap_in_pos);
  i32 n = len < left ? len : left;
  if (n < 0) n = 0;
  dma_write(m, addr, m->dv->tap_in + m->dv->tap_in_pos, (u32)n);
  m->dv->tap_in_pos += (u32)n;
  return n;
}

/* ---- the keyboard's queue ---- */
void kbd_push(machine *m, int b) {
  if (m->dv->rx_tail == m->dv->rx_cap) {
    if (m->dv->rx_head) { memmove(m->dv->rx, m->dv->rx + m->dv->rx_head, m->dv->rx_tail - m->dv->rx_head); m->dv->rx_tail -= m->dv->rx_head; m->dv->rx_head = 0; }
    else { m->dv->rx_cap = m->dv->rx_cap ? m->dv->rx_cap * 2 : 4096; m->dv->rx = xrealloc(m->dv->rx, m->dv->rx_cap); }
  }
  m->dv->rx[m->dv->rx_tail++] = (u8)b;
}
int kbd_pending(machine *m) { return (int)(m->dv->rx_tail - m->dv->rx_head); }
static int kbd_shift(machine *m) { return m->dv->rx[m->dv->rx_head++]; }

static i32 kbd_read(machine *m, u32 addr, i32 len, int nonblock, int raw) {
  if (m->dv->rx_head == m->dv->rx_tail) { m->dv->rx_starved = 1; return m->dv->rx_eof ? 0 : (nonblock ? -1 : -2); }
  if (!raw) {
    int nl = 0;
    for (u32 i = m->dv->rx_head; i < m->dv->rx_tail; i++) if (m->dv->rx[i] == 10) { nl = 1; break; }
    if (!nl && !m->dv->rx_eof) return nonblock ? -1 : -2;
  }
  i32 n = 0;
  while (n < len && m->dv->rx_head < m->dv->rx_tail) {
    i64 at = dma(m, addr + (u32)n, 1, 1, 1);   /* before the byte leaves the queue */
    if (at < 0) break;
    int b = kbd_shift(m);
    arena_write8(m, (u32)at, b);
    n++;
    if (!raw && b == 10) break;
  }
  return n;
}

/* ---- swap ----
 * The host's copies of the pages C4IX's MMU puts out (SWAP_CMD): in the
 * host's memory, a page a slot in swap_pages; or, with a swap partition
 * (dev_swap_disk: pc.c, an MBR partition of type 82h on an IDE disk),
 * on the disk, 8 sectors a slot, swap_on saying which slots were written
 * there. A page the kernel reaches while it is out (a device's DMA, its
 * own reads: swap_page) is read into swap_pages, and is the page from
 * then until it comes in or is dropped. Block I/O, the kernel's
 * (BLK_CMD) and swap's, one at a time: the processors share the disks */
unsigned long long blk_counts[4];                    /* BLK_CMD's reads, writes, sectors read, written (-s) */
static volatile int blk_lk;
static void blk_lock(void) { while (__atomic_exchange_n(&blk_lk, 1, __ATOMIC_ACQUIRE)) { } }
static void blk_drop(void) { __atomic_store_n(&blk_lk, 0, __ATOMIC_RELEASE); }
static void bq_drain(void);
/* the disks to itself, the commands that do not wait finished first (BLK_CMD
 * 0x100 on, below): a disk does one thing at a time, and a machine's in order */
static void blk_take(void) { blk_lock(); bq_drain(); }
static int sw_disk_rw(machine *m, int write, u32 slot, u8 *p) {
  blk_take();
  int r = m->dv->swap_dev->rw(m->dv->swap_dev, write, m->dv->swap_lba + slot * 8, 8, p);
  blk_drop();
  if (!r) { if (write) m->dv->swap_wr += 4096; else m->dv->swap_rd += 4096; }
  return r;
}
static int sw_on(machine *m, u32 slot) { return m->dv->swap_on && (m->dv->swap_on[slot >> 5] >> (slot & 31) & 1); }
static void sw_mark(machine *m, u32 slot, int on) {
  if (!m->dv->swap_on) return;
  if (on) m->dv->swap_on[slot >> 5] |= 1u << (slot & 31); else m->dv->swap_on[slot >> 5] &= ~(1u << (slot & 31));
}
void dev_swap_disk(machine *m, blkdev *b, u32 lba, u32 nsect) {
  u32 slots = nsect / 8;
  m->dv->swap_dev = b; m->dv->swap_lba = lba; m->dv->swap_slots = slots;
  m->dv->swap_on = xmalloc((slots + 31) / 32 * 4);
  memset(m->dv->swap_on, 0, (slots + 31) / 32 * 4);
}
u8 *swap_page(machine *m, u32 slot, int create) {
  u8 *p = imap_get(m->dv->swap_pages, slot);
  if (p || slot >= m->dv->swap_slots) return p;
  if (sw_on(m, slot)) {
    p = xmalloc(SWAP_PAGE);
    if (sw_disk_rw(m, 0, slot, p)) memset(p, 0, SWAP_PAGE);
  } else if (create) {
    p = xmalloc(SWAP_PAGE);
    memset(p, 0, SWAP_PAGE);
  } else return 0;
  imap_set(m->dv->swap_pages, slot, p);
  return p;
}
static i32 swap_op(machine *m, i32 v) {
  int op = v & 15; u32 slot = (u32)v >> 4, a = m->dv->swap_addr;
  if (op == 4) {
    imap_clear(m->dv->swap_pages, xfree);
    if (m->dv->swap_on) memset(m->dv->swap_on, 0, (m->dv->swap_slots + 31) / 32 * 4);
    return (i32)m->dv->swap_slots;
  }
  if (op == 5) { heap_set_high(m->heap, slot & 1); return 0; }
  if (op == 6) return (i32)heap_largest(m->heap);
  if (slot >= m->dv->swap_slots) return -1;
  if (op == 3) { xfree(imap_del(m->dv->swap_pages, slot)); sw_mark(m, slot, 0); return 0; }
  if (a < 0x1000 || (i64)a + SWAP_PAGE > m->size) return -1;
  if (op == 1) {
    if (m->dv->swap_dev) {
      xfree(imap_del(m->dv->swap_pages, slot));
      if (sw_disk_rw(m, 1, slot, m->u8 + a)) return -1;
      sw_mark(m, slot, 1);
      return 0;
    }
    u8 *p = imap_get(m->dv->swap_pages, slot);
    if (!p) { p = xmalloc(SWAP_PAGE); imap_set(m->dv->swap_pages, slot, p); }
    memcpy(p, m->u8 + a, SWAP_PAGE);
    return 0;
  }
  if (op == 2) {
    if (m->dbg_wpw) eng_of(m)->dbg_wrange(m, a, SWAP_PAGE, 1, DBG_HOW_SWAP);    /* the debugger's (dbg.c) */
    u8 *p = imap_del(m->dv->swap_pages, slot);
    if (p) { memcpy(m->u8 + a, p, SWAP_PAGE); xfree(p); }
    else if (sw_on(m, slot)) { if (sw_disk_rw(m, 0, slot, m->u8 + a)) return -1; }
    else memset(m->u8 + a, 0, SWAP_PAGE);
    sw_mark(m, slot, 0);
    return 0;
  }
  return -1;
}

/* ---- the drives ---- */
static drive *resolve_drive(machine *m, const char *name, const char **rest) {
  int n = -1;
  if (name[0] && name[1] == ':') {
    int d = (u8)name[0];
    if (d >= '0' && d <= '9') n = d - '0';
    else if (d >= 'A' && d <= 'Z') n = d - 'A';
    else if (d >= 'a' && d <= 'z') n = d - 'a';
  }
  if (n >= 0) { *rest = name + 2; return n < m->dv->ndrives ? m->dv->drives[n] : 0; }
  *rest = name;
  return m->dv->drive < m->dv->ndrives ? m->dv->drives[m->dv->drive] : 0;
}

static blob *disk_find(machine *m, const char *name) {
  const char *rest;
  drive *d = resolve_drive(m, name, &rest);
  if (!d) return 0;
  const char *clean = (rest[0] == '.' && rest[1] == '/') ? rest + 2 : rest;
  blob *b = 0;
  static char path[2048];
  if (clean[0] == '/') {
    const char *s = clean; while (*s == '/') s++;
    b = smap_get(d->files, s);
    if (!b) b = smap_get(d->files, clean);
  } else {
    for (int i = 0; i < d->ndirs && !b; i++) {
      if (d->dirs[i][0]) {
        size_t dl = strlen(d->dirs[i]), cl = strlen(clean);
        if (dl + cl + 2 > sizeof path) continue;
        memcpy(path, d->dirs[i], dl); path[dl] = '/'; memcpy(path + dl + 1, clean, cl + 1);
        b = smap_get(d->files, path);
      } else b = smap_get(d->files, clean);
    }
    if (!b) b = smap_get(d->files, clean);
    if (!b) b = smap_get(d->files, rest);
  }
  if (!b && strchr(rest, '/') && !(rest != name && rest[0] == '/')) b = smap_get(d->files, strrchr(rest, '/') + 1);
  /* a compressed one inflated now, if it is not (drive.c) */
  if (b && b->z && !blob_ready(b)) return 0;
  return b;
}

static fdent *fd_new(machine *m, int kind, i32 *fd) {
  fdent *f = xmalloc(sizeof *f);
  f->kind = kind;
  *fd = m->dv->next_fd++;
  imap_set(m->dv->fds, (u32)*fd, f);
  return f;
}
static void fd_free(fdent *f) {
  if (f->b) blob_unref(f->b);
  if (f->wname) xfree(f->wname);
  if (f->wbuf) xfree(f->wbuf);
  xfree(f);
}

static void proc_uptime(i64 ms, char *s) {
  /* "S.CC T.CC\n": seconds, then tenths of seconds as Linux's idle field */
  char *p = s;
  i64 a[2] = { ms / 1000, ms / 100 }, c[2] = { ms % 1000 / 10, ms % 100 };
  for (int k = 0; k < 2; k++) {
    char t[24]; int n = 0; i64 v = a[k];
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) *p++ = t[--n];
    *p++ = '.'; *p++ = (char)('0' + c[k] / 10); *p++ = (char)('0' + c[k] % 10);
    *p++ = k ? '\n' : ' ';
  }
  *p = 0;
}

/* "NAME@OFF+LEN": the three parts, or 0 */
static int span_of(const char *name, char *base, u32 *off, u32 *len) {
  size_t n = strlen(name);
  size_t i = n;
  while (i > 0 && name[i - 1] >= '0' && name[i - 1] <= '9') i--;
  if (i == n || i == 0 || name[i - 1] != '+') return 0;
  size_t plus = i - 1, j = plus;
  while (j > 0 && name[j - 1] >= '0' && name[j - 1] <= '9') j--;
  if (j == plus || j == 0 || name[j - 1] != '@') return 0;
  size_t at = j - 1;
  memcpy(base, name, at); base[at] = 0;
  double o = 0, l = 0;
  for (size_t k = j; k < plus; k++) o = o * 10 + (name[k] - '0');
  for (size_t k = plus + 1; k < n; k++) l = l * 10 + (name[k] - '0');
  *off = o > 4e9 ? 0xffffffffu : (u32)o;
  *len = l > 4e9 ? 0xffffffffu : (u32)l;
  return 1;
}

/* N:.c4pc-drive for a drive of files: what the platform said of it */
static blob *describe(drive *d) {
  obuf o = {0, 0, 0};
  char t[16];
#define NUM(v) do { u32 x_ = (v); int k_ = 0; do t[k_++] = (char)('0' + x_ % 10); while (x_ /= 10); while (k_) ob_put(&o, t[--k_]); } while (0)
  ob_puts(&o, "kind "); ob_puts(&o, d->kind ? d->kind : "files");
  ob_puts(&o, d->writable && d->sink ? "\nwritable yes" : "\nwritable no");
  if (d->size_kb) { ob_puts(&o, "\nsize "); NUM(d->size_kb); ob_puts(&o, "\nused "); NUM(d->used_kb); ob_puts(&o, "\nfree "); NUM(d->free_kb); }
  ob_put(&o, '\n');
#undef NUM
  blob *b = blob_new(o.n);
  memcpy(b->bytes, o.b, o.n);
  xfree(o.b);
  return b;
}
/* a name no drive's map has: a drive whose files are elsewhere asked for
 * it (pc/cdrom.c), whole or a span, NAME@OFF+LEN; -1 for none */
static i32 drive_open(machine *m, const char *name) {
  static char base[257];
  const char *rest;
  drive *d = resolve_drive(m, name, &rest);
  if (!d) return -1;
  while (*rest == '/') rest++;
  if (rest[0] == '.' && rest[1] == '/') rest += 2;
  u32 so = 0, sl = 0xffffffffu;
  const char *nm = rest;
  if (span_of(rest, base, &so, &sl)) nm = base;
  i32 fd;
  blob *b = 0;
  if (d->fetch) b = d->fetch(d, nm);
  else if (!strcmp(nm, ".c4pc-drive")) b = describe(d);
  if (b) {
    fdent *f = fd_new(m, FD_FILE, &fd);
    u32 off = so < b->len ? so : b->len;
    f->b = b; f->off = off; f->len = (i64)off + sl < b->len ? sl : b->len - off;   /* the blob is the fd's alone */
    return fd;
  }
  u32 size, where;
  if (!d->find || !d->pread || d->find(d, nm, &size, &where)) return -1;
  fdent *f = fd_new(m, FD_DRV, &fd);
  u32 off = so < size ? so : size;
  f->rd = d; f->where = where; f->off = off; f->len = (i64)off + sl < size ? sl : size - off;
  return fd;
}

i32 dev_disk_open(machine *m, u32 name_addr) {
  static char name[257], base[257];
  dma_cstring(m, name_addr, name, 256);
  i32 fd;
  if (!strcmp(name, "/dev/stdin") || !strcmp(name, "/dev/tty")) {
    fdent *f = fd_new(m, FD_KBD, &fd);
    f->raw = !strcmp(name, "/dev/tty");
    f->nonblock = !!(m->dv->disk_flags & O_NONBLOCK);
    if (f->raw) m->dv->raw_kbd++;
    return fd;
  }
  if (!strcmp(name, "/proc/uptime")) {
    char s[64];
    i64 ms = machine_sim_ms(m);
    proc_uptime(ms < 0 ? 0 : ms, s);
    u32 n = (u32)strlen(s);
    blob *b = blob_new(n);
    memcpy(b->bytes, s, n);
    fdent *f = fd_new(m, FD_FILE, &fd);
    f->b = b; f->off = 0; f->len = n;
    return fd;
  }
  blob *b = disk_find(m, name);
  u32 off = 0, len = b ? b->len : 0;
  u32 so, sl;
  if (!b && span_of(name, base, &so, &sl) && (b = disk_find(m, base))) {
    off = so < b->len ? so : b->len;
    u32 end = (i64)off + sl < b->len ? off + sl : b->len;
    len = end - off;
  }
  if (!b) return drive_open(m, name);
  blob_ref(b);
  fdent *f = fd_new(m, FD_FILE, &fd);
  f->b = b; f->off = off; f->len = len;
  return fd;
}

i32 dev_disk_read(machine *m, i32 len) {
  m->dv->disk_activity++;
  if (m->dv->disk_fd == FD_KEYBOARD)
    return m->dv->tap_in_on ? tap_read(m, (u32)m->dv->disk_addr, len) : kbd_read(m, (u32)m->dv->disk_addr, len, 0, 0);
  fdent *f = imap_get(m->dv->fds, (u32)m->dv->disk_fd);
  if (!f) return -1;
  if (f->kind == FD_KBD) return kbd_read(m, (u32)m->dv->disk_addr, len, f->nonblock, f->raw);
  if (f->kind == FD_DRV) {
    /* read from the drive, a buffer at a time, into the guest's memory */
    static u8 *tb; static u32 tcap;
    i64 n = (i64)f->len - f->pos;
    if (len < n) n = len;
    if (n <= 0) return 0;
    if ((u32)n > tcap) { tcap = (u32)n; tb = xrealloc(tb, tcap); }
    u32 got = f->rd->pread(f->rd, f->where, f->off + f->pos, tb, (u32)n);
    got = dma_write(m, (u32)m->dv->disk_addr, tb, got);
    f->pos += got;
    return (i32)got;
  }
  if (f->kind != FD_FILE) return -1;
  i64 n = (i64)f->len - f->pos;
  if (len < n) n = len;
  u32 got = n > 0 ? dma_write(m, (u32)m->dv->disk_addr, f->b->bytes + f->off + f->pos, (u32)n) : 0;
  f->pos += got;
  return (i32)got;
}

static char *w_path(drive *d, const char *rest) {
  const char *clean = (rest[0] == '.' && rest[1] == '/') ? rest + 2 : rest;
  if (clean[0] == '/') { while (*clean == '/') clean++; return xstrdup(clean); }
  const char *dir = d->ndirs ? d->dirs[0] : 0;
  if (dir && dir[0]) {
    size_t dl = strlen(dir), cl = strlen(clean);
    char *s = xmalloc(dl + cl + 2);
    memcpy(s, dir, dl); s[dl] = '/'; memcpy(s + dl + 1, clean, cl + 1);
    return s;
  }
  return xstrdup(clean);
}

static i32 disk_create(machine *m, u32 name_addr) {
  static char name[257];
  dma_cstring(m, name_addr, name, 256);
  if (!strncmp(name, "download:", 9)) return -1;     /* no one to hand it to */
  const char *rest;
  drive *d = resolve_drive(m, name, &rest);
  if (!d || !d->writable || !d->sink) return -1;
  i32 fd;
  fdent *f = fd_new(m, FD_WRITE, &fd);
  f->wd = d;
  f->wname = w_path(d, rest);
  return fd;
}

static i32 disk_write(machine *m, i32 len) {
  m->dv->disk_activity++;
  fdent *f = imap_get(m->dv->fds, (u32)m->dv->disk_fd);
  if (!f || f->kind != FD_WRITE) return -1;
  u32 n = len > 0 ? (u32)len : 0;
  if (n > m->size) n = m->size;                        /* no more than there is to write from */
  if (n > DISK_WMAX - f->wlen) return -1;
  if (f->wlen + n > f->wcap) {
    while (f->wlen + n > f->wcap) f->wcap = f->wcap ? f->wcap * 2 : 4096;
    f->wbuf = xrealloc(f->wbuf, f->wcap);
  }
  u32 got = dma_read(m, (u32)m->dv->disk_addr, n, f->wbuf + f->wlen);
  f->wlen += got;
  return (i32)got;
}

static i32 disk_wclose(machine *m, i32 fd) {
  fdent *f = imap_get(m->dv->fds, (u32)fd);
  if (!f || f->kind != FD_WRITE) return -1;
  blob *b = blob_new(f->wlen);
  memcpy(b->bytes, f->wbuf, f->wlen);
  drive_put(f->wd, f->wname, b);
  imap_del(m->dv->fds, (u32)fd);
  if (f->wd->sink) f->wd->sink(f->wd, f->wname, b);
  fd_free(f);
  return 0;
}

static i32 disk_unlink(machine *m, u32 name_addr) {
  static char name[257];
  dma_cstring(m, name_addr, name, 256);
  const char *rest;
  drive *d = resolve_drive(m, name, &rest);
  if (!d || !d->writable || !d->sink) return -1;
  char *clean = w_path(d, rest);
  blob *b = smap_del(d->files, clean);
  /* a drive whose files are elsewhere (VMware's) has none of them here */
  if (!b && !d->remove) { xfree(clean); return -1; }
  if (b) blob_unref(b);
  if (d->remove) d->remove(d, clean);
  xfree(clean);
  return 0;
}

static i32 uart_write(machine *m, i32 len) {
  if (len <= 0) return 0;
  u32 a = (u32)m->dv->uart_tx_addr, n = (u32)len;
  if (dma_plain(m, a)) {
    if (a >= m->size) return 0;
    if (n > m->size - a) n = m->size - a;
    for (u32 i = 0; i < n; i++) { m->dv->uart_activity++; con_byte(m, m->u8[a + i]); }
    return (i32)n;
  }
  static u8 *buf; static u32 cap;
  if (n > m->size) n = m->size;                         /* no more than there is to send */
  if (n > cap) { cap = n; buf = xrealloc(buf, cap); }
  n = dma_read(m, a, n, buf);
  for (u32 i = 0; i < n; i++) { m->dv->uart_activity++; con_byte(m, buf[i]); }
  return (i32)n;
}

/* The debugger's pauses (dbg.c, plan-debugger D6). Stopped, the machine's
 * real-time clocks stand still at the pause's start; going on, its ms join
 * paused_ms, and those clocks run on from where they stood: wall-clock
 * TIME, RTC_MS, the PIT's next tick, the display's TICKS, the sound's. (The
 * cycle clock stands still by itself.) Changed by CPU 0's thread while the
 * others are stopped; read by any, under a sequence count, odd while they
 * change: the 32-bit bare PC (i486) has no 8-byte atomics, and its build
 * no libatomic to stand in for them */
static void pause_get(machine *d, int *on, i64 *at, i64 *ms) {
  for (;;) {
    u32 s = __atomic_load_n(&d->pause_seq, __ATOMIC_ACQUIRE);
    if (s & 1) continue;
    *on = *(volatile int *)&d->pausing;
    *at = *(volatile i64 *)&d->pause_at;
    *ms = *(volatile i64 *)&d->paused_ms;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (__atomic_load_n(&d->pause_seq, __ATOMIC_RELAXED) == s) return;
  }
}
static void pause_set(machine *d, int on, i64 at, i64 ms) {
  __atomic_store_n(&d->pause_seq, d->pause_seq + 1, __ATOMIC_RELAXED);
  __atomic_thread_fence(__ATOMIC_RELEASE);
  *(volatile int *)&d->pausing = on;
  *(volatile i64 *)&d->pause_at = at;
  *(volatile i64 *)&d->paused_ms = ms;
  __atomic_store_n(&d->pause_seq, d->pause_seq + 1, __ATOMIC_RELEASE);
}
i64 guest_now_ms(machine *m) {
  int on; i64 at, ms;
  pause_get(m->dv, &on, &at, &ms);
  return (on ? at : plat_now_ms()) - ms;
}
double guest_now_us(machine *m) {
  int on; i64 at, ms;
  pause_get(m->dv, &on, &at, &ms);
  return (on ? (double)at * 1000 : plat_now_us()) - (double)ms * 1000;
}
void guest_pause(machine *m, int on) {
  machine *d = m->dv;
  if (on && !d->pausing) pause_set(d, 1, plat_now_ms(), d->paused_ms);
  else if (!on && d->pausing) pause_set(d, 0, 0, d->paused_ms + plat_now_ms() - d->pause_at);
}

i64 machine_sim_ms(machine *m) {
  if (m->dv->wall) return (i32)(guest_now_ms(m) - m->dv->wall_base);
  /* on threads, another CPU's: as CPU 0 last published it (par.c) */
  if (m->par_ap && !m->serving) return __atomic_load_n(&m->smp->time_ms, __ATOMIC_SEQ_CST);
  /* with several CPUs, the machine's time (the round robin's), not the
   * running CPU's own count (devices.js simMs) */
  return (i32)(eng_of(m)->machine_clock(m) / m->dv->cycles_per_ms + m->dv->sleep_ms);
}

int dev_opcode_by_name(const char *name) {
  char want[5] = "    ";
  for (int i = 0; i < 4 && name[i]; i++) want[i] = (char)(name[i] >= 'a' && name[i] <= 'z' ? name[i] - 32 : name[i]);
  for (int i = 0; i * 5 + 4 <= (int)strlen(OPNAMES); i++) {
    int ok = 1;
    for (int k = 0; k < 4; k++) {
      char c = OPNAMES[i * 5 + k];
      if (c >= 'a' && c <= 'z') c -= 32;
      if (c != want[k]) { ok = 0; break; }
    }
    if (ok) return i;
  }
  return -1;
}

i32 machine_info(machine *m);

/* ---- the world's clock and random numbers (WORLD_BASE, libjs/world.js):
 * the date and the host's random numbers, as the platform has them. The
 * milliseconds are not latched: the kernel reads WALL_S, WALL_MS, WALL_S
 * and again while the seconds differ (several CPUs read at once) ---- */
int world_as_libjs;

i32 world_rd(machine *m, u32 r) {
  (void)m;
  u32 ms = 0, s, v = 0;
  switch (r) {
    case WALL_S: return (i32)plat_wall(&ms);
    case WALL_MS: s = plat_wall(&ms); return s ? (i32)ms : 0;
    case WRANDOM: plat_random(&v); return (i32)v;
    case WCAPS: {
      int strong = plat_random(&v);
      return (plat_wall(&ms) ? WC_CLOCK : 0) | (strong ? WC_RANDOM : 0) | (strong == 2 ? WC_STRONG : 0);
    }
    /* the program that is the machine, and its version (version.h): C4IX
     * names it in its boot's host line, /proc/cpuinfo and /proc/version */
#ifdef C4PC_BARE
    case WHOST: return world_as_libjs ? WHOST_LIBJS << 24 : C4PC_WHOST(WHOST_C4PC);
#else
    case WHOST: return world_as_libjs ? WHOST_LIBJS << 24 : C4PC_WHOST(WHOST_C4PCHOST);
#endif
  }
  return 0;
}

i32 dev_read32(machine *m, u32 addr) {
  switch (addr) {
    case UART_RX: if (m->dv->rx_head < m->dv->rx_tail) return kbd_shift(m); m->dv->rx_starved = 1; return -1;
    case UART_RXAVL: if (m->dv->rx_head == m->dv->rx_tail) m->dv->rx_starved = 1; return (i32)(m->dv->rx_tail - m->dv->rx_head);
    case UART_TXADDR: return m->dv->uart_tx_addr;
    case UART_TXLEN: return m->dv->uart_tx_result;
    case TIME_MS: return (i32)machine_sim_ms(m);
    case CYCLE_LO: return (i32)m->cycle;
    case CYCLE_HI: return (i32)(m->cycle >> 32);
    case OPNAME: return m->dv->opname_result;
    case HEAP_BASE: return m->dv->heap_base_reg;
    case IMG_CODE: return (i32)m->dv->img_code;
    case IMG_DATA: return (i32)m->dv->img_data;
    case IMG_BSS: return (i32)m->dv->img_bss;
    case IMG_END: return (i32)m->dv->img_end;
    case HEAP_END: return m->dv->heap_end_reg;
    case STACK_BASE: return (i32)m->dv->stack_base;
    case STACK_TOP: return (i32)m->dv->stack_top_reg;
    case STACK_GUARD: return m->dv->stack_guard;
    case SWAP_CMD: return m->dv->swap_result;
    case HEAP_USED: return heap_used(m->heap);
    case HEAP_GEN: return heap_gen(m->heap);
    case HEAP_RELEASE: return heap_released(m->heap);
    case INFO_REG:
      return C4I_C4M | C4I_HRT | C4I_SIG | C4I_FLT | C4I_PROT | C4I_PIT | C4I_DRV |
             (m->no_fpu ? 0 : C4I_FPU) | (m->trap_handler ? C4I_TRAPH : 0);
    case TRAPH_REG: return m->trap_handler;
    case INTERVAL_REG: return m->cycle_interval;
    case TRESTORE_REG: return m->trap_restores_interval;
    case MODE_REG: return m->mode;
    case TT_REG: return m->tt;
    case TP_REG: return m->tp;
    case HND_REG: return m->hnd;
    case JMODE_REG: return m->jmode;
    case JINTERVAL_REG: return m->jinterval;
    case DISK_NAME: case DISK_LEN: case DISK_CLOSE: return m->dv->disk_result;
    case RTC_MS: return (i32)(guest_now_ms(m) - m->dv->t0);
    case PIT_MS: return m->dv->pit_ms;
    case DISK_DRIVE: return m->dv->drive;
    case DISK_COUNT: return m->dv->ndrives;
    case DISK_RO: {
      drive *d = m->dv->drive < m->dv->ndrives ? m->dv->drives[m->dv->drive] : 0;
      return (d && d->writable && d->sink) ? 0 : 1;
    }
    case DISK_WNAME: case DISK_WLEN: case DISK_WCLOSE: case DISK_UNLINK: return m->dv->disk_result;
    case DISK_DIRS: {
      drive *d = m->dv->drive < m->dv->ndrives ? m->dv->drives[m->dv->drive] : 0;
      return d ? d->ndirs : 0;
    }
    case CON_TAP: return (i32)m->dv->tap_len;
    case CON_ADDR: return m->dv->tap_addr;
    case CON_LEN: return m->dv->tap_result;
    case CON_IN: return m->dv->tap_in_on ? (i32)(m->dv->tap_in_len - m->dv->tap_in_pos) : -1;
    case MBOX_BASE: case MBOX_LEN: return 0;
    case MBOX_BELL: { i32 n = m->dv->mbox_irq; m->dv->mbox_irq = 0; return n; }
    default: return 0;
  }
}

static void set_dirs(drive *d, const char *s) {
  for (int i = 0; i < d->ndirs; i++) xfree(d->dirs[i]);
  xfree(d->dirs);
  int n = 1;
  for (const char *p = s; *p; p++) if (*p == ';') n++;
  d->dirs = xmalloc((size_t)n * sizeof(char *));
  d->ndirs = 0;
  const char *p = s;
  for (;;) {
    const char *q = strchr(p, ';');
    size_t l = q ? (size_t)(q - p) : strlen(p);
    char *t = xmalloc(l + 1); memcpy(t, p, l); t[l] = 0;
    d->dirs[d->ndirs++] = t;
    if (!q) break;
    p = q + 1;
  }
}

void dev_write32(machine *m, u32 addr, i32 val) {
  switch (addr) {
    case UART_TX: m->dv->uart_activity++; con_byte(m, val & 0xff); return;
    case UART_TXADDR: m->dv->uart_tx_addr = val; return;
    case UART_TXLEN: m->dv->uart_tx_result = uart_write(m, val); return;
    case USLP_US: {
      i64 ms = (i64)(val / 1000);
      m->dv->nap_ms = ms > 1 ? ms : 1;
      m->dv->sleep_ms += m->dv->nap_ms;
      m->dv->nap_until = machine_sim_ms(m) + m->dv->nap_ms;
      return;
    }
    case OPNAME: { char s[17]; dma_cstring(m, (u32)val, s, 16); m->dv->opname_result = dev_opcode_by_name(s); return; }
    case DISK_FLAGS: m->dv->disk_flags = val; return;
    case DISK_NAME: m->dv->disk_result = dev_disk_open(m, (u32)val); return;
    case DISK_FD: m->dv->disk_fd = val; return;
    case DISK_ADDR: m->dv->disk_addr = val; return;
    case DISK_LEN: m->dv->disk_result = dev_disk_read(m, val); return;
    case DISK_CLOSE: {
      fdent *f = imap_del(m->dv->fds, (u32)val);
      if (f) { if (f->kind == FD_KBD && f->raw) m->dv->raw_kbd--; fd_free(f); m->dv->disk_result = 0; }
      else m->dv->disk_result = -1;
      return;
    }
    case PIT_MS: {
      i32 ms = val > 0 ? val : 0;
      if (!ms) { m->dv->pit_ms = 0; return; }
      if (ms != m->dv->pit_armed || !m->dv->pit_next) m->dv->pit_next = guest_now_ms(m) + ms;
      m->dv->pit_ms = m->dv->pit_armed = ms;
      return;
    }
    case DISK_DRIVE: m->dv->drive = val >= 0 ? val : 0; return;
    case DISK_WNAME: m->dv->disk_result = disk_create(m, (u32)val); return;
    case DISK_WADDR: m->dv->disk_addr = val; return;
    case DISK_WLEN: m->dv->disk_result = disk_write(m, val); return;
    case DISK_WCLOSE: m->dv->disk_result = disk_wclose(m, val); return;
    case DISK_UNLINK: m->dv->disk_result = disk_unlink(m, (u32)val); return;
    case DISK_DIRS: {
      drive *d = m->dv->drive < m->dv->ndrives ? m->dv->drives[m->dv->drive] : 0;
      if (d) { static char s[1025]; dma_cstring(m, (u32)val, s, 1024); set_dirs(d, s); }
      return;
    }
    case CON_TAP: m->dv->tap_on = val ? 1 : 0; return;
    case CON_ADDR: m->dv->tap_addr = val; return;
    case CON_LEN: m->dv->tap_result = tap_drain(m, val); return;
    case CON_IN: {
      if (val < 0) { m->dv->tap_in_on = 0; return; }
      if ((u32)val > m->size) val = (i32)m->size;                    /* no more than there is to read */
      xfree(m->dv->tap_in);
      m->dv->tap_in = xmalloc((u32)val + 1);
      m->dv->tap_in_len = dma_read(m, (u32)m->dv->tap_addr, (u32)val, m->dv->tap_in);
      m->dv->tap_in_pos = 0;
      m->dv->tap_in_on = 1;
      return;
    }
    case DISK_EJECT: {
      if (val >= 0 && val < m->dv->ndrives) {
        drive *d = m->dv->drives[val];
        /* a CD drive's tray opens (pc/cdrom.c); a drive of files has
         * its files go: a fresh map (the old blobs are let go) */
        if (d->eject) d->eject(d);
        else d->files = smap_new();
      }
      return;
    }
    case DISK_RESCAN:
      if (val >= 0 && val < m->dv->ndrives && m->dv->drives[val]->rescan) m->dv->drives[val]->rescan(m->dv->drives[val]);
      return;
    case RESET:
      m->dv->pit_ms = m->dv->pit_armed = 0; m->dv->pit_next = 0;
      m->dv->reset_requested = 1;
      m->dv->halted = 1; m->dv->status = val;
      return;
    case POWER: m->dv->halted = 1; m->dv->status = val; return;
    case HEAP_BASE: m->dv->heap_base_reg = val; return;
    case HEAP_END: m->dv->heap_end_reg = val; return;
    case STACK_GUARD: m->dv->stack_guard = (val && m->dv->stack_top_reg > m->dv->stack_base) ? 1 : 0; return;
    case SWAP_ADDR: m->dv->swap_addr = (u32)val; return;
    case SWAP_CMD: swap_lock(m); m->dv->swap_result = swap_op(m, val); swap_unlock(m); return;
    case HEAP_GEN: heap_set_gen(m->heap, val); return;
    case HEAP_RELEASE: heap_release(m->heap, val); return;
    case MBOX_BELL: return;
    case TRAPH_REG: m->trap_handler = val; return;
    case INTERVAL_REG: m->cycle_interval = val; return;
    case TRESTORE_REG: m->trap_restores_interval = val; return;
    case MODE_REG: m->mode = val; return;
    case TT_REG: m->tt = val; return;
    case TP_REG: m->tp = val; return;
    case HND_REG: m->hnd = val; return;
    default: return;
  }
}

/* for the display (gui.c) */
i64 dev_dma(machine *m, uword addr, i32 len, int write, int pin) { return dma(m, addr, len, write, pin); }
u32 dev_dma_read(machine *m, uword addr, u32 len, u8 *out) { return dma_read(m, addr, len, out); }

/* ---- the block devices (docs/c4ix-ext2.md 1) ----
 * A command moves BLK_NSECT sectors at BLK_LBA of the selected device
 * to or from BLK_ADDR, and is done when the write to BLK_CMD returns:
 * 0, or -1 in BLK_CMD after. The memory is the kernel's, physical: a
 * user task never reaches the window (mmu.c low_ok has no bit for it) */
enum { BLK_COUNT = 0x540, BLK_SEL = 0x544, BLK_SECTORS = 0x548, BLK_FLAGS = 0x54c,
       BLK_LBA = 0x550, BLK_NSECT = 0x554, BLK_ADDR = 0x558, BLK_CMD = 0x55c };
/* sectors a command moves at most: 1 MB (plan-fastdisk D5). It was 256,
 * 128 KB, and a kernel asks for more than that only where BLK_FLAGS has
 * BLK_F_RUN, so a kernel of before runs here and this one on a machine of
 * before (blk.js's, an older c4pc) */
#define BLK_MAX_RUN 2048
#define BLK_F_RUN 0x100
/* ---- discard (plan-trim) ----
 * BLK_CMD 4: BLK_NSECT sectors at BLK_LBA no longer needed -- a guest's
 * ext2 gives back the blocks it freed, and a sparse image (hv.c) gives
 * them back to VM 0's disk. Only to a device that says it can: BLK_FLAGS'
 * BLK_F_DISCARD, which a kernel looks for first, so a kernel of before
 * never sends it and this one never sends it to a machine of before
 * (libjs's blk.js, an older c4pc). No buffer, so no 1 MB cap: the device's
 * sectors bound it, lba + n checked without overflow. It is a command that
 * waits, so ORDER is blk_take's: every command queued before it (the ones
 * that do not wait, merged writes too) is on the device first, and every
 * command after it starts once it is done -- a write that follows a
 * discard of the same sectors is never undone by it. 0, or -1 (no such
 * device, read-only, out of range, or the device's discard failed) */
#define BLK_F_DISCARD 0x200
/* ---- a flush that may answer "not yet" (plan-spflush fix 4) ----
 * BLK_CMD 11, to a device whose BLK_FLAGS has BLK_F_FLUSHWAIT: its flush,
 * 0 done, or 1 in BLK_CMD after -- not yet: what it was told it wrote is
 * not all on its disks (a sparse image's writes into holes, which VM 0
 * makes room for at its own pace) -- and the kernel asks again; -1 failed.
 * A kernel looks for the flag first, so a kernel of before keeps BLK_CMD
 * 3, whose answer is 0 at once (its guest paused until the writes are on
 * the disk), and this one never sends 11 to a machine of before. A command
 * that waits, as 3 is */
#define BLK_F_FLUSHWAIT 0x400
unsigned long long blk_discards[2];               /* BLK_CMD 4's commands and sectors (BLK_CMD 10's 8, 9) */

/* ---- commands that do not wait ----
 * BLK_CMD 0x100 | S << 4 | 1 (read) or 2 (write) puts a command in the
 * machine's slot S (0 to BLK_ASLOTS - 1, the kernel's to choose) and is
 * done at once, 0 in BLK_CMD after (-1: refused, S busy among them): a
 * write's sectors are copied from the machine's memory then, a read's put
 * there when a later 6 finds it done. 6 says which slots are busy still
 * (bit S), and which of the rest it found failed (bit 8 + S), and frees
 * those; 7 waits for them all first; 8 waits, and frees them unread (a
 * kernel that starts again). The disks are the PC's: one command on them
 * at a time, the rest queued in order (bq_head), each started as the last
 * is found done -- at an engine's boundary (blk_apump), or the next
 * command -- and the sectors move by the IDE controller's DMA meanwhile
 * (ata.c start, poll) while the processors run, the device lock not held.
 * A device that cannot (no start: a file, a guest's disk) does it at once
 * when its turn comes. Every other command waits for the queue to empty
 * (blk_take). In the --hv control machine's vm mkdisk the disk's time was
 * a quarter of the writer's processor's, polled with the kernel's lock held */
enum { BQ_FREE, BQ_QUEUED, BQ_RUN, BQ_DONE, BQ_TAKEN };
typedef struct bq { struct bq *next, *mnext; blkdev *b; int write, state, r, tag; u32 lba, n, addr, cap; u8 *buf; i64 t; } bq;
#define BLK_ASLOTS 8
/* ---- writes merged (plan-fastdisk D5) ----
 * A write's steps are 128 KB (C4IX's SYS_STEP: a step is served whole under
 * the kernel's lock), eight of a task's in flight. The writes queued one
 * after another on a device (bq_chain), each where the last ends, are one command
 * when their turn comes (bq_kick), to the device's most (blkdev's most: 1
 * MB) and blk_merge_most; the rest of the queue keeps its order. Nothing
 * that orders writes is ever among them: a FLUSH, and every command that
 * waits (ext2_commit's metadata is those), empties the queue first
 * (blk_take). A merged command that fails fails every write in it, each
 * slot's own (bq_done_all): the kernel's runs each see it. Reads are not
 * merged. BLK_CMD 10 says the counts (BLK_NSECT: 0 the merged commands,
 * 1 the writes in them, 2 those of them that failed) */
u32 blk_merge_most = BLK_MAX_RUN;                 /* pc.c --blk-merge (0: none merged) */
u32 blk_fail_merge;                               /* pc.c --blk-fail-merge: a test's Nth merged command fails */
/* pc.c --blk-plug MS: a write at the queue's head that more could join
 * waits up to MS ms for them; 5 by default (the user's answer, plan-fastdisk
 * question 7), 0: none waits. Without it writes merge where the disk is
 * slower than the writer (Hyper-V's IDE: 1.9 ms a 128 KB command), and not
 * where it is done before the next comes (QEMU: 32 MB of 1 MB writes 63 ->
 * 95 MB/s IDE held 20 ms). Nothing that waits is held: a FLUSH, sync's
 * commands, swap and BLK_CMD 7 empty the queue (bq_drain, forced), and a
 * read queued behind the held write lets it go (bq_plugged) */
u32 blk_plug_ms = 5;
unsigned long long blk_merges[8];
static u8 *bq_mbuf; static u32 bq_mcap;           /* a merged command's sectors, one after another */
static bq *bq_head, *bq_tail;                     /* under blk_lk */
/* ---- several in flight (NCQ, ahci.c; plan-fastdisk) ----
 * A device with a depth (blkdev's) over 1 and qstart has up to that many
 * commands in flight at once (blk_ncq_most at most), each by its tag. The
 * queue's head is started beside those running only when it is the same
 * device's and shares no sector with any of them (bq_inflight), else it
 * waits for them, and a command for another device waits for them all: so
 * two commands on a sector are never in flight together, a read sees the
 * writes queued before it, and a write is not passed by one queued after
 * it. A FLUSH and every command that waits empty the queue first
 * (blk_take), as before. At most one merged write is in flight (bq_mbuf's).
 * blk_merges from 3: 3 commands started beside others, 4 the most in
 * flight at once, 5 commands the driver found in flight together on a
 * sector (its own look: 0), 6 the device's queue errors, 7 the commands
 * done again after them (ahci.c) */
static bq *bq_runs[32], *bq_mrun;                 /* in flight, by tag; the merged one among them */
static int bq_nrun; static blkdev *bq_rdev;
/* pc.c --blk-ncq N: N in flight on a disk at most. 1, one at a time, by
 * default: in QEMU (KVM) NCQ gained nothing and ran ~4% slower (its disk ends
 * a command before the next comes; plan-fastdisk "NCQ result"), so it is on
 * only where asked until VirtualBox's SATA, host I/O cache off, shows a gain */
u32 blk_ncq_most = 1;
static int bq_depth(blkdev *b) {
  u32 k = b->qstart && b->qpoll && b->depth > 1 ? b->depth : 1;
  if (k > blk_ncq_most) k = blk_ncq_most ? blk_ncq_most : 1;
  return k > 32 ? 32 : (int)k;
}
/* X shares a sector with a command in flight */
static int bq_inflight(bq *x) {
  for (int t = 0; t < 32; t++)
    for (bq *y = bq_runs[t]; y; y = y->mnext)
      if (y->b == x->b && y->lba < x->lba + x->n && x->lba < y->lba + y->n) return 1;
  return 0;
}
volatile int blk_abusy;
static void bq_done(bq *q, int r) {
  q->r = r; q->state = BQ_DONE;
  if (!r) { unsigned long long by = (unsigned long long)q->n * 512; if (q->write) q->b->wr += by; else q->b->rd += by; }
}
/* Q and the writes merged after it (mnext) done, R each */
static void bq_done_all(bq *q, int r) {
  int k = 0;
  for (bq *x = q; x; ) { bq *nx = x->mnext; x->mnext = 0; bq_done(x, r); x = nx; k++; }
  if (r && k > 1) blk_merges[2] += (unsigned)k;
}
/* a write at the head held back (blk_plug_ms): the writes after it that
 * go on from it short of the device's most, its MS not up */
/* the writes queued (from the head on) that go on from Q, each where the
 * last ends on Q's device, to MOST sectors in all, none taken past a
 * command still queued before it that shares a sector with it (that one
 * keeps its turn: a read sees what was there, a write is written over):
 * Q's sectors and theirs. TAKE: they are taken off the queue, onto Q's
 * mnext, in order. Writes to other sectors have no order among them: a
 * FLUSH or a command that waits empties the queue first (blk_take) */
static u32 bq_chain(bq *q, u32 most, int take) {
  u32 n = q->n;
  bq *last = q, *prev = 0;
  for (bq *x = bq_head; x; ) {
    bq *nx = x->next;
    int fits = x != q && x->write && x->b == q->b && x->lba == q->lba + n && n + x->n <= most && !bq_inflight(x);
    for (bq *y = bq_head; fits && y != x; y = y->next)
      if (y != q && y->b == x->b && y->lba < x->lba + x->n && x->lba < y->lba + y->n) fits = 0;
    if (fits) {
      n += x->n;
      if (take) {
        if (prev) prev->next = nx; else bq_head = nx;
        if (bq_tail == x) bq_tail = prev;
        x->next = 0; x->mnext = 0; last->mnext = x; last = x;
        x = nx; continue;
      }
    }
    prev = x; x = nx;
  }
  return n;
}
static int bq_plugged(void) {
  bq *q = bq_head;
  if (!blk_plug_ms || !q || !q->write || (!q->b->start && bq_depth(q->b) < 2)) return 0;
  /* a read behind it may be a task's that waits (sys.c's read steps look
   * without waiting): the write goes now, with what has joined it */
  for (bq *x = q->next; x; x = x->next) if (!x->write) return 0;
  u32 most = q->b->most ? q->b->most : BLK_MAX_RUN;
  if (most > blk_merge_most) most = blk_merge_most;
  return bq_chain(q, most, 0) < most && plat_now_ms() - q->t < (i64)blk_plug_ms;
}
/* the device's next, while it has room: started (beside the ones in
 * flight, where it may be), or done there and then; a write with the
 * writes queued after it that go on from it, one command. FORCE: none held
 * back (a drain) */
static int bq_look(int wait);
static void bq_kick(int force) {
  while (bq_head) {
    bq *q = bq_head;
    if (bq_nrun && (q->b != bq_rdev || bq_nrun >= bq_depth(q->b) || bq_inflight(q))) break;
    if (!force && bq_plugged()) break;
    if (!(bq_head = q->next)) bq_tail = 0;
    q->mnext = 0;
    int deep = bq_depth(q->b) > 1;
    u32 n = q->n, most = q->b->most ? q->b->most : BLK_MAX_RUN;
    u8 *buf = q->buf;
    if (most > blk_merge_most) most = blk_merge_most;
    if (q->write && (q->b->start || deep) && !bq_mrun) {
      n = bq_chain(q, most, 1);
      int k = 0;
      for (bq *x = q; x; x = x->mnext) k++;
      if (k > 1) {
        if (bq_mcap < n * 512) { if (bq_mbuf) xfree(bq_mbuf); bq_mbuf = xmalloc(n * 512); bq_mcap = n * 512; }
        u32 off = 0;
        for (bq *x = q; x; x = x->mnext) { memcpy(bq_mbuf + off, x->buf, x->n * 512); off += x->n * 512; }
        buf = bq_mbuf;
        blk_merges[0]++; blk_merges[1] += (unsigned)k;
        if (blk_fail_merge && blk_merges[0] == blk_fail_merge) { bq_done_all(q, -1); continue; }
      }
    }
    int merged = q->mnext != 0;
    if (deep) {
      int t = 0;
      while (t < 31 && bq_runs[t]) t++;
      if (!q->b->qstart(q->b, t, q->write, q->lba, n, buf)) {
        for (bq *x = q; x; x = x->mnext) x->state = BQ_RUN;
        if (bq_nrun) blk_merges[3]++;
        q->tag = t; bq_runs[t] = q; bq_rdev = q->b; bq_nrun++;
        if (merged) bq_mrun = q;
        if ((unsigned long long)bq_nrun > blk_merges[4]) blk_merges[4] = (unsigned)bq_nrun;
        continue;
      }
      while (bq_nrun) bq_look(1);                 /* refused beside others: done alone, after them */
    } else if (q->b->start && !q->b->start(q->b, q->write, q->lba, n, buf)) {
      for (bq *x = q; x; x = x->mnext) x->state = BQ_RUN;
      q->tag = 0; bq_runs[0] = q; bq_rdev = q->b; bq_nrun = 1;
      if (merged) bq_mrun = q;
      if (!blk_merges[4]) blk_merges[4] = 1;
      continue;
    }
    bq_done_all(q, q->b->rw(q->b, q->write, q->lba, n, buf) ? -1 : 0);
  }
  blk_abusy = bq_nrun || bq_head;
}
/* the ones in flight looked at (WAIT: until one is done): 1 if any is */
static int bq_look(int wait) {
  if (!bq_nrun) return 0;
  blkdev *b = bq_rdev;
  if (bq_depth(b) > 1) {
    u32 bad = 0, m = b->qpoll(b, wait, &bad);
    int got = 0;
    for (int t = 0; t < 32; t++)
      if ((m >> t & 1) && bq_runs[t]) {
        bq *q = bq_runs[t];
        bq_runs[t] = 0; bq_nrun--; got = 1;
        if (q == bq_mrun) bq_mrun = 0;
        bq_done_all(q, (bad >> t & 1) ? -1 : 0);
      }
    return got;
  }
  int r = b->poll(b, wait);
  if (!r) return 0;
  bq *q = bq_runs[0];
  bq_runs[0] = 0; bq_nrun = 0; bq_mrun = 0;
  bq_done_all(q, r < 0 ? -1 : 0);
  return 1;
}
static void bq_drain(void) { for (bq_kick(1); bq_nrun; bq_kick(1)) bq_look(1); }
/* an engine's boundary while there are any: the device's done one taken
 * and the next started. Another processor with the lock: next time */
void blk_apump(void) {
  if (__atomic_exchange_n(&blk_lk, 1, __ATOMIC_ACQUIRE)) return;
  bq_look(0);
  bq_kick(0);                                     /* (a held write's MS may be up) */
  blk_drop();
}
void dev_blk_hold(int on) { if (on) blk_take(); else blk_drop(); }

/* ---- the queue's own test (c4pc-host --blk-selftest; test-c4pc-ncq) ----
 * A disk in memory that keeps up to 8 commands in flight and ends them in
 * an order of its own (a random one), each one's sectors moved when it
 * ends, and that counts for itself the commands it is given that share a
 * sector with one in flight. OPS commands, reads and writes on a few
 * hundred sectors so that they meet, some going on from the last write so
 * that they merge, queued as a machine's are, pumped or left queued, and
 * now and then all waited for (a FLUSH's drain). Each read's sectors are
 * checked against the disk as the commands queued before it left it, the
 * disk in the end against them all; the commands on sectors 400-407 fail
 * (the disk's), and none other comes near them. OUT: commands, merged
 * commands, the writes in them, the most in flight, overlaps, commands
 * started beside others. The problems found: 0 */
typedef struct { blkdev b; int on[32], w[32]; u32 lba[32], n[32]; u8 *buf[32]; u32 seed, overlaps, most; u8 *sect; } st_disk;
enum { ST_DEPTH = 8, ST_SECTS = 512, ST_BAD = 400, ST_NQ = 24, ST_RUN = 64 };
static u32 st_rand(st_disk *s) { s->seed = s->seed * 1103515245u + 12345u; return s->seed >> 8; }
static int st_bad(u32 lba, u32 n) { return lba < ST_BAD + 8 && ST_BAD < lba + n; }
static void st_move(st_disk *s, int w, u32 lba, u32 n, u8 *buf) {
  if (w) memcpy(s->sect + lba * 512, buf, n * 512); else memcpy(buf, s->sect + lba * 512, n * 512);
}
static int st_qstart(blkdev *b, int tag, int write, u32 lba, u32 n, u8 *buf) {
  st_disk *s = (st_disk *)b;
  if (tag < 0 || tag >= ST_DEPTH || s->on[tag] || !n || lba + n > ST_SECTS) return -1;
  u32 k = 1;
  for (int t = 0; t < ST_DEPTH; t++)
    if (s->on[t]) { k++; if (s->lba[t] < lba + n && lba < s->lba[t] + s->n[t]) s->overlaps++; }
  if (k > s->most) s->most = k;
  s->on[tag] = 1; s->w[tag] = write; s->lba[tag] = lba; s->n[tag] = n; s->buf[tag] = buf;
  return 0;
}
static u32 st_qpoll(blkdev *b, int wait, u32 *failed) {
  st_disk *s = (st_disk *)b;
  u32 m = 0, any = 0;
  *failed = 0;
  for (int t = 0; t < ST_DEPTH; t++) any |= (u32)s->on[t];
  while (any && !m) {
    for (int t = 0; t < ST_DEPTH; t++)
      if (s->on[t] && (st_rand(s) & 3) == 0) {
        s->on[t] = 0; m |= 1u << t;
        if (st_bad(s->lba[t], s->n[t])) *failed |= 1u << t;
        else st_move(s, s->w[t], s->lba[t], s->n[t], s->buf[t]);
      }
    if (!wait) break;
  }
  return m;
}
static int st_rw(blkdev *b, int write, u32 lba, u32 n, u8 *buf) {
  st_disk *s = (st_disk *)b;
  if (lba + n > ST_SECTS || st_bad(lba, n)) return -1;
  st_move(s, write, lba, n, buf);
  return 0;
}
int blk_selftest(int ops, u32 seed, u32 out[6]) {
  st_disk *s = xmalloc(sizeof *s);
  bq *q = xmalloc(ST_NQ * sizeof(bq));
  u8 *want = xmalloc(ST_SECTS * 512), *exp = xmalloc(ST_NQ * ST_RUN * 512);
  int doomed[ST_NQ], bad = 0;
  memset(s, 0, sizeof *s); memset(q, 0, ST_NQ * sizeof(bq)); memset(want, 0, ST_SECTS * 512);
  s->sect = xmalloc(ST_SECTS * 512); memset(s->sect, 0, ST_SECTS * 512);
  s->seed = seed;
  s->b.sectors = ST_SECTS; s->b.depth = ST_DEPTH; s->b.most = 128;
  s->b.rw = st_rw; s->b.qstart = st_qstart; s->b.qpoll = st_qpoll;
  for (int k = 0; k < ST_NQ; k++) { q[k].buf = xmalloc(ST_RUN * 512); q[k].cap = ST_RUN * 512; }
  unsigned long long m0 = blk_merges[0], m1 = blk_merges[1], m3 = blk_merges[3];
  u32 plug = blk_plug_ms, failm = blk_fail_merge, ncq = blk_ncq_most, most4 = (u32)blk_merges[4], last = 0;
  blk_plug_ms = 0; blk_fail_merge = 0; blk_merges[4] = 0; blk_ncq_most = ST_DEPTH;
  blk_lock();
  for (int i = 0; i <= ops; i++) {
    /* the slots done looked at, and a free one (none: one waited for) */
    int f = -1;
    for (;;) {
      for (int k = 0; k < ST_NQ; k++)
        if (q[k].state == BQ_DONE) {
          if (doomed[k] != (q[k].r != 0)) bad++;
          else if (!q[k].write && !doomed[k] && memcmp(q[k].buf, exp + k * ST_RUN * 512, q[k].n * 512)) bad++;
          q[k].state = BQ_FREE;
        }
      if (i == ops) break;
      for (int k = 0; k < ST_NQ && f < 0; k++) if (q[k].state == BQ_FREE) f = k;
      if (f >= 0) break;
      bq_kick(1); bq_look(1);
    }
    if (i == ops) break;
    bq *x = &q[f];
    u32 r = st_rand(s), n, lba;
    int write = (r & 3) != 0;
    if ((r >> 2) % 40 == 0) { lba = ST_BAD; n = 8; }
    else {
      n = 1 + st_rand(s) % ST_RUN;
      lba = ((r >> 8) & 1) && write && last + n <= 384 ? last : st_rand(s) % (384 - n);
    }
    if (write && lba != ST_BAD) last = lba + n;
    if (write) for (u32 j = 0; j < n * 512; j += 4) { u32 v = (u32)i * 2654435761u ^ (lba * 512 + j); memcpy(x->buf + j, &v, 4); }
    doomed[f] = st_bad(lba, n);
    if (write && !doomed[f]) memcpy(want + lba * 512, x->buf, n * 512);
    if (!write) memcpy(exp + f * ST_RUN * 512, want + lba * 512, n * 512);
    x->b = &s->b; x->write = write; x->lba = lba; x->n = n; x->next = 0; x->mnext = 0; x->r = 0; x->t = 0;
    x->state = BQ_QUEUED;
    if (bq_tail) bq_tail->next = x; else bq_head = x;
    bq_tail = x;
    if (st_rand(s) % 5) { bq_look(0); bq_kick(0); }
    if (st_rand(s) % 40 == 0) bq_drain();
  }
  bq_drain();
  for (int k = 0; k < ST_NQ; k++)
    if (q[k].state == BQ_DONE) {
      if (doomed[k] != (q[k].r != 0)) bad++;
      else if (!q[k].write && !doomed[k] && memcmp(q[k].buf, exp + k * ST_RUN * 512, q[k].n * 512)) bad++;
      q[k].state = BQ_FREE;
    } else if (q[k].state != BQ_FREE) bad++;
  if (memcmp(s->sect, want, ST_SECTS * 512)) bad++;
  /* the plug (blk_plug_ms): a lone write that more could join is held, a
   * read queued behind it lets it go, and one whose MS is up is not held */
  blk_plug_ms = 60000;
  q[0].b = &s->b; q[0].write = 1; q[0].lba = 0; q[0].n = 4; q[0].next = 0; q[0].mnext = 0; q[0].r = 0;
  q[0].t = plat_now_ms(); q[0].state = BQ_QUEUED; bq_head = bq_tail = &q[0];
  if (!bq_plugged()) bad++;
  q[1].b = &s->b; q[1].write = 0; q[1].lba = 100; q[1].n = 4; q[1].next = 0; q[1].mnext = 0; q[1].r = 0;
  q[1].t = q[0].t; q[1].state = BQ_QUEUED; q[0].next = &q[1]; bq_tail = &q[1];
  if (bq_plugged()) bad++;
  q[0].next = 0; bq_tail = &q[0]; blk_plug_ms = 1; q[0].t = plat_now_ms() - 5;
  if (bq_plugged()) bad++;
  bq_head = bq_tail = 0; q[0].state = q[1].state = BQ_FREE;
  blk_drop();
  out[0] = (u32)ops; out[1] = (u32)(blk_merges[0] - m0); out[2] = (u32)(blk_merges[1] - m1);
  out[3] = s->most; out[4] = s->overlaps; out[5] = (u32)(blk_merges[3] - m3);
  if (s->overlaps) bad++;
  blk_plug_ms = plug; blk_fail_merge = failm; blk_ncq_most = ncq; blk_merges[4] = most4;
  for (int k = 0; k < ST_NQ; k++) xfree(q[k].buf);
  xfree(q); xfree(want); xfree(exp); xfree(s->sect); xfree(s);
  return bad;
}
/* BLK_CMD 0x100 on: the command into its slot, and queued */
static void bq_start(machine *m, blkdev *b, int v) {
  machine *d = m->dv;
  int s = v >> 4 & 15, op = v & 15;
  u32 n = d->blk_nsect, lba = d->blk_lba;
  if (s >= BLK_ASLOTS || (op != 1 && op != 2)) return;
  if (!n || n > BLK_MAX_RUN || lba >= b->sectors || n > b->sectors - lba) return;
  if (op == 2 && (b->flags & 1)) return;
  if (!d->bq) d->bq = xmalloc(BLK_ASLOTS * sizeof(bq));
  bq *q = &d->bq[s];
  if (q->state != BQ_FREE) return;
  /* the slot's buffer as big as its commands have been: a machine whose
   * commands are 128 KB keeps 128 KB a slot, not 1 MB */
  if (q->cap < n * 512) { if (q->buf) xfree(q->buf); q->buf = xmalloc(n * 512); q->cap = n * 512; }
  if (op == 2 && dma_read(m, d->blk_addr, n * 512, q->buf) != n * 512) return;
  q->b = b; q->write = op == 2; q->lba = lba; q->n = n; q->addr = d->blk_addr; q->next = 0; q->r = 0; q->t = plat_now_ms();
  blk_counts[q->write]++; blk_counts[q->write ? 3 : 2] += n;
  blk_lock();
  q->state = BQ_QUEUED;
  if (bq_tail) bq_tail->next = q; else bq_head = q;
  bq_tail = q;
  bq_look(0);
  bq_kick(0);
  blk_drop();
  d->blk_result = 0;
}
/* BLK_CMD 6, 7 (WAIT) and 8 (DROP): machine M's slots */
static void bq_status(machine *m, int wait, int drop) {
  machine *d = m->dv;
  int done[BLK_ASLOTS], nd = 0, busy = 0, bad = 0;
  d->blk_result = 0;
  if (!d->bq) return;
  blk_lock();
  if (wait) bq_drain();
  else { bq_look(0); bq_kick(0); }
  for (int i = 0; i < BLK_ASLOTS; i++) {
    bq *q = &d->bq[i];
    if (q->state == BQ_QUEUED || q->state == BQ_RUN) busy |= 1 << i;
    else if (q->state == BQ_DONE) { q->state = BQ_TAKEN; done[nd++] = i; }
  }
  blk_drop();
  /* a read's sectors put where it asked, outside the lock: the memory may
   * be out, and swap_page takes it to bring it in */
  int how0 = m->dbg_how;
  if (m->dbgp) m->dbg_how = DBG_HOW_DISK;         /* what a watchpoint sees write (dbg.c) */
  for (int k = 0; k < nd; k++) {
    bq *q = &d->bq[done[k]];
    if (q->r || (!drop && !q->write && dma_write(m, q->addr, q->buf, q->n * 512) != q->n * 512)) bad |= 1 << done[k];
    q->state = BQ_FREE;
  }
  m->dbg_how = how0;
  d->blk_result = busy | bad << 8;
}
void dev_blk_forget(machine *m) {
  if (!m->dv || !m->dv->bq) return;
  i32 r = m->dv->blk_result;
  bq_status(m, 1, 1);
  m->dv->blk_result = r;
}
/* the N devices of BLKS flushed, what is queued for the disks done first: a
 * machine's, when it ends, and the PC's, before its power goes (pc.c). 0, or
 * -1 if one of them failed */
int dev_blk_flush(blkdev **blks, int n) {
  int r = 0;
  blk_take();
  for (int k = 0; k < n; k++) if (blks[k] && blks[k]->flush && blks[k]->flush(blks[k])) r = -1;
  blk_drop();
  return r;
}
i32 blk_read32(machine *m, u32 a) {
  machine *d = m->dv;
  blkdev *b = d->blk_sel >= 0 && d->blk_sel < d->nblk ? d->blk[d->blk_sel] : 0;
  switch (a) {
    case BLK_COUNT: return d->nblk;
    case BLK_SEL: return d->blk_sel;
    case BLK_SECTORS: return b ? (i32)b->sectors : 0;
    /* commands past 128 KB only to a disk that takes 1 MB at once (most 0 or
     * BLK_MAX_RUN); storvsc's 64 KB and a short PC's 128 KB disks keep 256 */
    case BLK_FLAGS: return b ? b->flags | (!b->most || b->most >= BLK_MAX_RUN ? BLK_F_RUN : 0) |
                              (b->discard && !(b->flags & 1) ? BLK_F_DISCARD : 0) | (b->flush_try ? BLK_F_FLUSHWAIT : 0) : 0;
    case BLK_LBA: return (i32)d->blk_lba;
    case BLK_NSECT: return (i32)d->blk_nsect;
    case BLK_ADDR: return (i32)d->blk_addr;
    case BLK_CMD: return d->blk_result;
  }
  return 0;
}
void blk_write32(machine *m, u32 a, i32 v) {
  machine *d = m->dv;
  switch (a) {
    case BLK_SEL: d->blk_sel = v; return;
    case BLK_LBA: d->blk_lba = (u32)v; return;
    case BLK_NSECT: d->blk_nsect = (u32)v; return;
    case BLK_ADDR: d->blk_addr = (u32)v; return;
    case BLK_CMD: break;
    default: return;
  }
  if (v >= 6 && v <= 8) { bq_status(m, v != 6, v == 8); return; }
  /* 10: the merged writes' counts (BLK_NSECT 0, 1, 2: above), and those of
   * commands in flight together (3 to 7: NCQ's, above), 31 bits */
  if (v == 10) {
    u32 w = d->blk_nsect;
    d->blk_result = w < 8 ? (i32)(blk_merges[w] & 0x7FFFFFFF) : w < 10 ? (i32)(blk_discards[w - 8] & 0x7FFFFFFF) : -1;
    return;
  }
  blkdev *b = d->blk_sel >= 0 && d->blk_sel < d->nblk ? d->blk[d->blk_sel] : 0;
  d->blk_result = -1;
  if (!b) return;
  if (v == 3) { blk_take(); d->blk_result = b->flush ? b->flush(b) : 0; blk_drop(); return; }
  if (v == 11) {
    blk_take();
    int r = b->flush_try ? b->flush_try(b) : b->flush ? b->flush(b) : 0;
    blk_drop();
    d->blk_result = r == 1 ? 1 : r ? -1 : 0;
    return;
  }
  /* 4: a discard (above BLK_F_DISCARD); its range checked here, before the
   * device sees it, as no lba + n may wrap */
  if (v == 4) {
    u32 n = d->blk_nsect, lba = d->blk_lba;
    if (!b->discard || (b->flags & 1) || !n || lba >= b->sectors || n > b->sectors - lba) return;
    blk_take(); int r = b->discard(b, lba, n); blk_drop();
    if (r) return;
    blk_discards[0]++; blk_discards[1] += n;
    d->blk_result = 0;
    return;
  }
  /* 9: what the device is (ata.c: "primary master, QEMU HARDDISK"), at
   * BLK_ADDR, with a 0 after it, BLK_NSECT bytes at most (64 if more):
   * its length, "" where it says nothing (/proc/diskinfo, the installer) */
  if (v == 9) {
    u32 max = d->blk_nsect > 64 ? 64 : d->blk_nsect, n = 0;
    char t[64];
    if (max < 1) return;
    while (n < max - 1 && n < sizeof b->what && b->what[n]) { t[n] = b->what[n]; n++; }
    t[n] = 0;
    if (dma_write(m, d->blk_addr, (const u8 *)t, n + 1) != n + 1) return;
    d->blk_result = (i32)n;
    return;
  }
  if (v & 0x100) { bq_start(m, b, v); return; }
  if (v != 1 && v != 2) return;
  u32 n = d->blk_nsect, lba = d->blk_lba, addr = d->blk_addr;
  if (!n || n > BLK_MAX_RUN || lba >= b->sectors || n > b->sectors - lba) return;
  if (v == 2 && (b->flags & 1)) return;
  static u8 *buf; static u32 cap;
  if (n * 512 > cap) { cap = n * 512; buf = xrealloc(buf, cap); }
  blk_counts[v == 2 ? 1 : 0]++; blk_counts[v == 2 ? 3 : 2] += n;
  if (v == 1) {
    blk_take(); int r = b->rw(b, 0, lba, n, buf); blk_drop();
    if (r) return;
    int how0 = m->dbg_how;
    if (m->dbgp) m->dbg_how = DBG_HOW_DISK;       /* what a watchpoint sees write (dbg.c) */
    u32 put = dma_write(m, addr, buf, n * 512);
    m->dbg_how = how0;
    if (put != n * 512) return;
  } else {
    if (dma_read(m, addr, n * 512, buf) != n * 512) return;
    blk_take(); int r = b->rw(b, 1, lba, n, buf); blk_drop();
    if (r) return;
  }
  if (v == 1) b->rd += (unsigned long long)n * 512; else b->wr += (unsigned long long)n * 512;
  d->blk_result = 0;
}

/* ---- discard's own test (c4pc-host --trim-selftest; test-c4pc-trim) ----
 * BLK_CMD 4 against a disk in memory that records what its hook is given:
 * ranges inside it reach the hook as asked; one past its end, one across
 * it, ones whose lba + n wraps at 32 bits, none at all, and any to a
 * read-only disk or one with no hook are refused and never reach it, and
 * BLK_FLAGS says BLK_F_DISCARD only where it has one. The problems found */
static u32 tt_lba, tt_n; static int tt_calls, tt_fail;
static int tt_discard(blkdev *b, u32 lba, u32 n) {
  (void)b;
  tt_calls++; tt_lba = lba; tt_n = n;
  return tt_fail ? -1 : 0;
}
int blk_trim_selftest(void) {
  enum { TT_SECTS = 4096 };
  machine *m = xmalloc(sizeof *m);
  blkdev *b = xmalloc(sizeof *b);
  int bad = 0;
  m->dv = m; m->blk[0] = b; m->nblk = 1; m->blk_sel = 0;
  b->sectors = TT_SECTS;
  struct { u32 lba, n; int ok; } c[] = {
    { 0, 8, 1 }, { 8, TT_SECTS - 8, 1 }, { TT_SECTS - 1, 1, 1 },
    { TT_SECTS, 1, 0 }, { TT_SECTS - 8, 16, 0 }, { 0, TT_SECTS + 1, 0 },
    { 0xFFFFFFF0u, 0x20, 0 }, { 8, 0xFFFFFFFFu, 0 }, { 0xFFFFFFFFu, 1, 0 }, { 16, 0, 0 },
  };
  /* no hook: refused, and no flag */
  if (blk_read32(m, BLK_FLAGS) & BLK_F_DISCARD) bad++;
  m->blk_lba = 0; m->blk_nsect = 8; blk_write32(m, BLK_CMD, 4);
  if (blk_read32(m, BLK_CMD) != -1) bad++;
  b->discard = tt_discard;
  if (!(blk_read32(m, BLK_FLAGS) & BLK_F_DISCARD)) bad++;
  for (u32 k = 0; k < sizeof c / sizeof c[0]; k++) {
    tt_calls = 0;
    blk_write32(m, BLK_LBA, (i32)c[k].lba); blk_write32(m, BLK_NSECT, (i32)c[k].n); blk_write32(m, BLK_CMD, 4);
    i32 r = blk_read32(m, BLK_CMD);
    if (c[k].ok ? (r != 0 || tt_calls != 1 || tt_lba != c[k].lba || tt_n != c[k].n) : (r != -1 || tt_calls)) bad++;
  }
  /* the hook's failure is the command's */
  tt_fail = 1; tt_calls = 0;
  blk_write32(m, BLK_LBA, 0); blk_write32(m, BLK_NSECT, 8); blk_write32(m, BLK_CMD, 4);
  if (blk_read32(m, BLK_CMD) != -1 || tt_calls != 1) bad++;
  tt_fail = 0;
  /* read-only: refused, and no flag */
  b->flags = 1; tt_calls = 0;
  if (blk_read32(m, BLK_FLAGS) & BLK_F_DISCARD) bad++;
  blk_write32(m, BLK_CMD, 4);
  if (blk_read32(m, BLK_CMD) != -1 || tt_calls) bad++;
  /* no such device */
  b->flags = 0; m->blk_sel = 1; tt_calls = 0;
  blk_write32(m, BLK_CMD, 4);
  if (blk_read32(m, BLK_CMD) != -1 || tt_calls) bad++;
  xfree(b); xfree(m);
  return bad;
}
