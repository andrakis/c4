/* e1000.c -- the PC's own network card, for the router (nat.c) behind
 * the hypervisor's switch (net.c; docs/c4pc-network.md, N4): an Intel
 * 8254x gigabit controller, which QEMU (e1000, its default), VirtualBox
 * (the PRO/1000 MT Desktop, 82540EM) and VMware (e1000, 82545EM) all
 * offer; the 82574L (e1000e: VMware's for newer guest types, QEMU's
 * -nic model=e1000e) takes the same legacy descriptors.
 *
 * As the sound cards (hda.c): the first PCI function that is one of
 * these, its registers at BAR0 (below 4 GB, which c4pc maps to itself),
 * rings of descriptors the card reads and writes by DMA in static arrays,
 * no interrupt -- e1000_poll, from CPU 0's loops (pc.c, par.c), takes
 * what has come. A ring of 128 receive buffers of 2048 bytes, one of 64
 * to send; a frame to send is copied into the next slot's buffer, under
 * a lock of its own (the machines send on processors of their own). */
#include "../c4pc.h"
#include "../clib.h"

static inline void outl(u32 p, u32 v) { __asm__ volatile("outl %0,%w1" : : "a"(v), "Nd"(p)); }
static inline u32 inl(u32 p) { u32 v; __asm__ volatile("inl %w1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline u8 inb(u32 p) { u8 v; __asm__ volatile("inb %w1,%0" : "=a"(v) : "Nd"(p)); return v; }

static u32 pci_rd(u32 bus, u32 dev, u32 fn, u32 off) {
  outl(0xCF8, 0x80000000u | bus << 16 | dev << 11 | fn << 8 | (off & 0xfc));
  return inl(0xCFC);
}
static void pci_wr(u32 bus, u32 dev, u32 fn, u32 off, u32 v) {
  outl(0xCF8, 0x80000000u | bus << 16 | dev << 11 | fn << 8 | (off & 0xfc));
  outl(0xCFC, v);
}
/* a microsecond or so: a read of an unused port */
static void udelay(u32 us) { for (u32 i = 0; i < us; i++) inb(0x80); }

enum {
  CTRL = 0x0000, STATUS = 0x0008, EERD = 0x0014, ICR = 0x00C0, IMC = 0x00D8,
  RCTL = 0x0100, TCTL = 0x0400, TIPG = 0x0410,
  RDBAL = 0x2800, RDBAH = 0x2804, RDLEN = 0x2808, RDH = 0x2810, RDT = 0x2818, RDTR = 0x2820,
  TDBAL = 0x3800, TDBAH = 0x3804, TDLEN = 0x3808, TDH = 0x3810, TDT = 0x3818,
  MTA = 0x5200, RAL0 = 0x5400, RAH0 = 0x5404,
  NRX = 128, NTX = 64, BUF = 2048
};
/* the legacy descriptors, 16 bytes each */
struct rxd { u32 lo, hi; u16 len, csum; u8 status, errors; u16 special; };
struct txd { u32 lo, hi; u16 len; u8 cso, cmd, status, css; u16 special; };

static struct rxd rx[NRX] __attribute__((aligned(128)));
static struct txd tx[NTX] __attribute__((aligned(128)));
static u8 rxbuf[NRX][BUF] __attribute__((aligned(16)));
static u8 txbuf[NTX][BUF] __attribute__((aligned(16)));
static volatile u8 *R;
static u32 rx_next, tx_next;
static volatile int tx_lk;
u8 e1000_mac[6];
int e1000_on;
unsigned long long e1000_counts[5];      /* frames in, out; bytes in, out; sends dropped (the ring full) */
const char *e1000_why = "no Intel 8254x or 82574 network card";

#define R32(o) (*(volatile u32 *)(R + (o)))

static const u16 ids[] = { 0x100E, 0x100F, 0x1004, 0x100C, 0x1015, 0x1026, 0x10D3, 0 };

/* a word of the EEPROM: the 8254x's EERD (address at bit 8, done at bit 4),
 * or the 82574's (address at bit 2, done at bit 1); -1 none */
static int eeprom(u32 a, int e) {
  R32(EERD) = e ? (a << 2 | 1) : (a << 8 | 1);
  for (u32 n = 0; n < 10000; n++) {
    u32 v = R32(EERD);
    if (v & (e ? 2u : 16u)) return (int)(v >> 16);
    udelay(1);
  }
  return -1;
}

const char *e1000_init(void) {
  static char desc[80];
  u32 bus, dev, fn, found = 0, did = 0;
  for (bus = 0; bus < 256 && !found; bus++)
    for (dev = 0; dev < 32 && !found; dev++)
      for (fn = 0; fn < 8 && !found; fn++) {
        u32 id = pci_rd(bus, dev, fn, 0);
        if ((id & 0xffff) == 0xffff) { if (fn == 0) break; continue; }
        if ((id & 0xffff) == 0x8086)
          for (int k = 0; ids[k]; k++) if ((id >> 16) == ids[k]) { found = 1; did = id >> 16; }
        if (found) break;
        if (fn == 0 && !(pci_rd(bus, dev, 0, 0x0C) & 0x800000)) break;   /* one function */
      }
  if (!found) return 0;
  bus--; dev--;
  e1000_why = "e1000: its registers are not memory below 4 GB";
  u32 bar = pci_rd(bus, dev, fn, 0x10);
  if (bar & 1) return 0;
  if ((bar & 6) == 4 && pci_rd(bus, dev, fn, 0x14)) return 0;
  R = (volatile u8 *)(uintptr_t)(bar & ~0xfu);
  pci_wr(bus, dev, fn, 4, pci_rd(bus, dev, fn, 4) | 6);              /* memory space, bus master */
  int e = did == 0x10D3;
  /* reset, nothing to interrupt with, the link up */
  R32(IMC) = 0xffffffffu;
  R32(CTRL) = R32(CTRL) | (1u << 26);
  udelay(10000);
  for (u32 n = 0; n < 100000 && (R32(CTRL) & (1u << 26)); n++) udelay(1);
  R32(IMC) = 0xffffffffu;
  (void)R32(ICR);
  R32(CTRL) = (R32(CTRL) | (1u << 6) | (1u << 5)) & ~((1u << 3) | (1u << 31));   /* SLU, ASDE; not LRST, PHY_RST */
  /* the MAC: receive address 0 (loaded from the EEPROM at the reset), or the EEPROM's words 0-2 */
  u32 lo = R32(RAL0), hi = R32(RAH0);
  if (!(hi & 0x80000000u) || (!lo && !(hi & 0xffff))) {
    int w0 = eeprom(0, e), w1 = eeprom(1, e), w2 = eeprom(2, e);
    e1000_why = "e1000: no MAC address (receive address 0, the EEPROM)";
    if (w0 < 0 || w1 < 0 || w2 < 0) return 0;
    lo = (u32)w0 | (u32)w1 << 16; hi = (u32)w2;
    R32(RAL0) = lo; R32(RAH0) = hi | 0x80000000u;
  }
  for (int k = 0; k < 4; k++) e1000_mac[k] = (u8)(lo >> (8 * k));
  e1000_mac[4] = (u8)hi; e1000_mac[5] = (u8)(hi >> 8);
  for (int k = 0; k < 128; k++) R32(MTA + 4 * k) = 0;
  /* the rings */
  for (int k = 0; k < NRX; k++) {
    rx[k].lo = (u32)(uintptr_t)rxbuf[k]; rx[k].hi = 0; rx[k].status = 0;
  }
  for (int k = 0; k < NTX; k++) {
    tx[k].lo = (u32)(uintptr_t)txbuf[k]; tx[k].hi = 0; tx[k].cmd = 0; tx[k].status = 1;   /* done: free */
  }
  R32(RDBAL) = (u32)(uintptr_t)rx; R32(RDBAH) = 0; R32(RDLEN) = sizeof rx;
  R32(RDH) = 0; R32(RDT) = NRX - 1; R32(RDTR) = 0;
  R32(TDBAL) = (u32)(uintptr_t)tx; R32(TDBAH) = 0; R32(TDLEN) = sizeof tx;
  R32(TDH) = 0; R32(TDT) = 0;
  rx_next = 0; tx_next = 0;
  R32(RCTL) = (1u << 1) | (1u << 15) | (1u << 26);                   /* EN, BAM, SECRC; BSIZE 2048 */
  R32(TCTL) = (1u << 1) | (1u << 3) | (0x0Fu << 4) | (0x40u << 12);  /* EN, PSP, CT, COLD */
  R32(TIPG) = 0x0060200Au;
  e1000_on = 1;
  /* "e1000 8086:100e, 52:54:00:12:34:56, link up" */
  static const char *h = "0123456789abcdef";
  int n = 0;
  const char *t = e ? "e1000e 8086:" : "e1000 8086:";
  while (*t) desc[n++] = *t++;
  for (int s = 12; s >= 0; s -= 4) desc[n++] = h[(did >> s) & 15];
  desc[n++] = ','; desc[n++] = ' ';
  for (int k = 0; k < 6; k++) { desc[n++] = h[e1000_mac[k] >> 4]; desc[n++] = h[e1000_mac[k] & 15]; if (k < 5) desc[n++] = ':'; }
  t = (R32(STATUS) & 2) ? ", link up" : ", no link yet";
  while (*t) desc[n++] = *t++;
  desc[n] = 0;
  return desc;
}

int e1000_link(void) { return e1000_on && (R32(STATUS) & 2); }

/* every frame on the wire (RCTL.UPE), not the card's MAC's alone: while a
 * machine is bridged (net.c), its frames are for MACs of its own */
void e1000_promisc(int on) {
  if (!e1000_on) return;
  u32 r = R32(RCTL);
  R32(RCTL) = on ? r | (1u << 3) : r & ~(1u << 3);
}

/* a frame out: copied into the next slot (its last send done), 0; -1 the ring full */
int e1000_send(const u8 *f, u32 len) {
  if (!e1000_on || len < 14 || len > BUF) return -1;
  while (__atomic_exchange_n(&tx_lk, 1, __ATOMIC_ACQUIRE)) __builtin_ia32_pause();
  struct txd *d = &tx[tx_next];
  if (!(*(volatile u8 *)&d->status & 1)) {
    e1000_counts[4]++;
    __atomic_store_n(&tx_lk, 0, __ATOMIC_RELEASE);
    return -1;
  }
  memcpy(txbuf[tx_next], f, len);
  d->len = (u16)len; d->cso = 0; d->css = 0; d->special = 0;
  d->status = 0;
  d->cmd = 1 | 2 | 8;                                                 /* EOP, IFCS, RS */
  tx_next = (tx_next + 1) % NTX;
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  R32(TDT) = tx_next;
  e1000_counts[1]++; e1000_counts[3] += len;
  __atomic_store_n(&tx_lk, 0, __ATOMIC_RELEASE);
  return 0;
}

/* what has come: each whole frame to FN, its buffer given back to the card; how many */
int e1000_poll(void (*fn)(const u8 *f, u32 len)) {
  int n = 0;
  if (!e1000_on) return 0;
  for (;;) {
    struct rxd *d = &rx[rx_next];
    u8 st = *(volatile u8 *)&d->status;
    if (!(st & 1)) break;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    u32 len = d->len;
    if ((st & 2) && !d->errors && len >= 14 && len <= BUF) {
      e1000_counts[0]++; e1000_counts[2] += len;
      fn(rxbuf[rx_next], len);
    }
    d->status = 0;
    u32 was = rx_next;
    rx_next = (rx_next + 1) % NRX;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    R32(RDT) = was;
    n++;
  }
  return n;
}

/* a frame waiting (the nap loops end on one) */
int e1000_waiting(void) { return e1000_on && (*(volatile u8 *)&rx[rx_next].status & 1); }
