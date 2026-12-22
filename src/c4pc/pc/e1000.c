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
 * no interrupt -- e1000_poll, from CPU 0's loops (pc.c, par.c) and from
 * the processors whose machines use the switch (net.c), takes what has
 * come, one processor at a time (the others go on). A ring of 512 receive
 * buffers of 2048 bytes (a millisecond of a gigabit's small frames: CPU 0
 * may be away that long), one of 256 to send; a frame to send is copied
 * into the next slot's buffer, under a lock of its own (the machines send
 * on processors of their own).
 *
 * The rings, as the card sees them: it owns the receive slots from RDH up
 * to RDT (not RDT's), and sends from TDH up to TDT. RDT == RDH is a ring
 * with no buffer for it, TDT == TDH one with nothing to send -- so a ring
 * is never given every slot: one receive slot (the last taken) is kept
 * back until the next is taken, and at most 255 frames wait to be sent.
 * (Before 2026-12-09 a send ring of 64 could be filled to TDT == TDH,
 * which the card reads as empty: those frames never went, and no slot
 * came free again.)
 *
 * e1000_watch, every 100 ms from the polls, counts what the card
 * dropped (MPC, RXO) and looks for a ring that has stopped: frames the
 * card has written (RDH moved) that the next slot does not show, or
 * frames to send it has not taken for a second, its link up. Twice
 * running (ten times, sending), and the card is reset and its rings made anew (counted, and said on the console
 * by pc.c: e1000_reason). VirtualBox's 82540EM was seen (2026-12-09,
 * bridged, an FTP upload with the host's traffic coming in too) with every
 * receive buffer full and none taken again, for good. */
#include "../c4pc.h"
#include "../clib.h"

#ifndef E1000_HOST
static inline void outl(u32 p, u32 v) { __asm__ volatile("outl %0,%w1" : : "a"(v), "Nd"(p)); }
static inline u32 inl(u32 p) { u32 v; __asm__ volatile("inl %w1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline u8 inb(u32 p) { u8 v; __asm__ volatile("inb %w1,%0" : "=a"(v) : "Nd"(p)); return v; }
#else
/* test-e1000.c's build on Linux: no ports (its registers are an array) */
static inline void outl(u32 p, u32 v) { (void)p; (void)v; }
static inline u32 inl(u32 p) { (void)p; return 0xffffffffu; }
static inline u8 inb(u32 p) { (void)p; return 0; }
#endif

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
  MPC = 0x4010, MTA = 0x5200, RAL0 = 0x5400, RAH0 = 0x5404,
  NRX = 512, NTX = 256, BUF = 2048,
  RCTL_EN = 1u << 1, RCTL_UPE = 1u << 3, RCTL_BAM = 1u << 15, RCTL_SECRC = 1u << 26,
  ICR_RXO = 1u << 6
};
/* the legacy descriptors, 16 bytes each */
struct rxd { u32 lo, hi; u16 len, csum; u8 status, errors; u16 special; };
struct txd { u32 lo, hi; u16 len; u8 cso, cmd, status, css; u16 special; };

static struct rxd rx[NRX] __attribute__((aligned(128)));
static struct txd tx[NTX] __attribute__((aligned(128)));
static u8 rxbuf[NRX][BUF] __attribute__((aligned(16)));
static u8 txbuf[NTX][BUF] __attribute__((aligned(16)));
static volatile u8 *R;
static u32 rx_next;                     /* the next receive slot the card fills */
static u32 tx_next, tx_old, tx_busy;    /* the next send slot; the oldest the card has; how many it has */
static volatile int tx_lk, rx_lk;       /* the send ring's, the receive ring's (rx_lk first when both) */
static int promisc, is_e;
u8 e1000_mac[6];
int e1000_on;
unsigned long long e1000_counts[E1000_NCOUNTS];
const char *e1000_why = "no Intel 8254x or 82574 network card";
const char *e1000_reason = "";

#define R32(o) (*(volatile u32 *)(R + (o)))

static const u16 ids[] = { 0x100E, 0x100F, 0x1004, 0x100C, 0x1015, 0x1026, 0x10D3, 0 };

static void tx_take(void) { while (__atomic_exchange_n(&tx_lk, 1, __ATOMIC_ACQUIRE)) __builtin_ia32_pause(); }
static void tx_give(void) { __atomic_store_n(&tx_lk, 0, __ATOMIC_RELEASE); }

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

/* the card reset: nothing to interrupt with, the link up */
static void card_reset(void) {
  R32(IMC) = 0xffffffffu;
  R32(RCTL) = 0; R32(TCTL) = 0;
  R32(CTRL) = R32(CTRL) | (1u << 26);
  udelay(10000);
  for (u32 n = 0; n < 100000 && (R32(CTRL) & (1u << 26)); n++) udelay(1);
  R32(IMC) = 0xffffffffu;
  (void)R32(ICR);
  R32(CTRL) = (R32(CTRL) | (1u << 6) | (1u << 5)) & ~((1u << 3) | (1u << 31));   /* SLU, ASDE; not LRST, PHY_RST */
}

/* the rings made anew, and the card given them (its MAC set already) */
static void rings(void) {
  for (int k = 0; k < 128; k++) R32(MTA + 4 * k) = 0;
  for (int k = 0; k < NRX; k++) {
    rx[k].lo = (u32)(uintptr_t)rxbuf[k]; rx[k].hi = 0; rx[k].len = 0; rx[k].status = 0; rx[k].errors = 0;
  }
  for (int k = 0; k < NTX; k++) {
    tx[k].lo = (u32)(uintptr_t)txbuf[k]; tx[k].hi = 0; tx[k].cmd = 0; tx[k].status = 1;   /* done: free */
  }
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  R32(RDBAL) = (u32)(uintptr_t)rx; R32(RDBAH) = 0; R32(RDLEN) = sizeof rx;
  R32(RDH) = 0; R32(RDT) = NRX - 1; R32(RDTR) = 0;
  R32(TDBAL) = (u32)(uintptr_t)tx; R32(TDBAH) = 0; R32(TDLEN) = sizeof tx;
  R32(TDH) = 0; R32(TDT) = 0;
  rx_next = 0; tx_next = 0; tx_old = 0; tx_busy = 0;
  R32(RCTL) = RCTL_EN | RCTL_BAM | RCTL_SECRC | (promisc ? RCTL_UPE : 0);   /* BSIZE 2048 */
  R32(TCTL) = (1u << 1) | (1u << 3) | (0x0Fu << 4) | (0x40u << 12);         /* EN, PSP, CT, COLD */
  R32(TIPG) = 0x0060200Au;
}

static u32 card_bus, card_dev, card_fn;

/* the PC stopping (pc.c power_off): nothing more sent, received or
 * interrupted with, the card reset and no longer a bus master -- no DMA
 * into memory while the PC restarts (a bridged card's receive ring fills
 * from the LAN at any moment) */
void e1000_stop(void) {
  if (!e1000_on) return;
  e1000_on = 0;
  R32(IMC) = 0xffffffffu;
  R32(RCTL) = 0;
  for (u32 n = 0; n < 2000 && R32(TDH) != R32(TDT); n++) udelay(1);   /* the frame being sent, ended */
  R32(TCTL) = 0;
  R32(CTRL) = R32(CTRL) | (1u << 26);
  udelay(1000);
  for (u32 n = 0; n < 10000 && (R32(CTRL) & (1u << 26)); n++) udelay(1);
  R32(IMC) = 0xffffffffu;
  (void)R32(ICR);
  pci_wr(card_bus, card_dev, card_fn, 4, pci_rd(card_bus, card_dev, card_fn, 4) & ~4u);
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
  card_bus = bus; card_dev = dev; card_fn = fn;
  e1000_why = "e1000: its registers are not memory below 4 GB";
  u32 bar = pci_rd(bus, dev, fn, 0x10);
  if (bar & 1) return 0;
  if ((bar & 6) == 4 && pci_rd(bus, dev, fn, 0x14)) return 0;
  R = (volatile u8 *)(uintptr_t)(bar & ~0xfu);
  pci_wr(bus, dev, fn, 4, pci_rd(bus, dev, fn, 4) | 6);              /* memory space, bus master */
  int e = is_e = did == 0x10D3;
  card_reset();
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
  rings();
  (void)R32(MPC);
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

int e1000_on_card(void) { return e1000_on; }
int e1000_link(void) { return e1000_on && (R32(STATUS) & 2); }

/* every frame on the wire (RCTL.UPE), not the card's MAC's alone: while a
 * machine is bridged (net.c), its frames are for MACs of its own */
void e1000_promisc(int on) {
  if (!e1000_on) return;
  tx_take();                            /* (a reset's RCTL write and this one, one at a time) */
  promisc = on;
  u32 r = R32(RCTL);
  R32(RCTL) = on ? r | RCTL_UPE : r & ~RCTL_UPE;
  tx_give();
}

/* the send slots the card is done with, free again (tx_lk held) */
static void tx_reap(void) {
  while (tx_busy && (*(volatile u8 *)&tx[tx_old].status & 1)) {
    tx_old = (tx_old + 1) % NTX;
    tx_busy--;
  }
}

/* a frame out: copied into the next slot, 0; -1 the ring full (NTX - 1
 * frames the card has yet to send: TDT never comes round to TDH) */
int e1000_send(const u8 *f, u32 len) {
  if (!e1000_on || len < 14 || len > BUF) return -1;
  tx_take();
  tx_reap();
  if (tx_busy >= NTX - 1) {
    e1000_counts[E1000_TXFULL]++;
    tx_give();
    return -1;
  }
  struct txd *d = &tx[tx_next];
  memcpy(txbuf[tx_next], f, len);
  d->len = (u16)len; d->cso = 0; d->css = 0; d->special = 0;
  d->status = 0;
  d->cmd = 1 | 2 | 8;                                                 /* EOP, IFCS, RS */
  tx_next = (tx_next + 1) % NTX;
  tx_busy++;
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  R32(TDT) = tx_next;
  e1000_counts[E1000_TX]++; e1000_counts[E1000_TXB] += len;
  tx_give();
  return 0;
}

/* what has come: each whole frame to FN, its buffer given back to the
 * card; how many. One processor at a time: 0 at once while another is
 * at it. RDT is written each 32 slots and at the end (each write is an
 * exit to the emulator); a call takes one ring's worth at most */
int e1000_poll(void (*fn)(const u8 *f, u32 len)) {
  int n = 0;
  if (!e1000_on || __atomic_exchange_n(&rx_lk, 1, __ATOMIC_ACQUIRE)) return 0;
  u32 last = NRX;
  while (n < NRX) {
    struct rxd *d = &rx[rx_next];
    u8 st = *(volatile u8 *)&d->status;
    if (!(st & 1)) break;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    u32 len = d->len;
    if ((st & 2) && !d->errors && len >= 14 && len <= BUF) {
      e1000_counts[E1000_RX]++; e1000_counts[E1000_RXB] += len;
      fn(rxbuf[rx_next], len);
    } else e1000_counts[E1000_RXBAD]++;
    d->status = 0; d->errors = 0;
    last = rx_next;
    rx_next = (rx_next + 1) % NRX;
    n++;
    if (!(n & 31)) { __atomic_thread_fence(__ATOMIC_SEQ_CST); R32(RDT) = last; last = NRX; }
  }
  if (last != NRX) { __atomic_thread_fence(__ATOMIC_SEQ_CST); R32(RDT) = last; }
  if (n >= NRX - 1) e1000_counts[E1000_RXFULL]++;      /* every buffer had a frame: some were surely lost */
  __atomic_store_n(&rx_lk, 0, __ATOMIC_RELEASE);
  return n;
}

/* a frame waiting (the nap loops end on one) */
int e1000_waiting(void) { return e1000_on && (*(volatile u8 *)&rx[rx_next].status & 1); }

/* every 100 ms of NOW (pc.c's polls, on any processor: one of them each
 * time): what the card dropped, and a ring that has stopped -- twice
 * running, and the card is reset. 1 when it was (e1000_reason says why) */
int e1000_watch(i64 now) {
  static u32 at;                        /* (32 bits: no 8-byte atomics on the i486) */
  static u32 rx_seen_next, rx_stuck, tx_seen_old, tx_seen_busy, tx_stuck;
  static unsigned long long rx_seen;
  u32 was = __atomic_load_n(&at, __ATOMIC_ACQUIRE), t = (u32)now;
  if (!e1000_on || t - was < 100) return 0;
  if (!__atomic_compare_exchange_n(&at, &was, t, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return 0;   /* another processor's turn */
  e1000_counts[E1000_MISSED] += R32(MPC);              /* (both clear when read) */
  if (R32(ICR) & ICR_RXO) e1000_counts[E1000_OVERRUN]++;
  if (__atomic_exchange_n(&rx_lk, 1, __ATOMIC_ACQUIRE)) return 0;   /* another processor taking frames: not stuck */
  /* receiving: the card has written every slot from rx_next up to RDH;
   * RDH elsewhere with nothing at rx_next, and no frame taken since the
   * last look, is a ring we no longer follow (or one the card thinks
   * full, RDH == RDT, with nothing in it) */
  u32 rdh = R32(RDH) % NRX;
  int dd = *(volatile u8 *)&rx[rx_next].status & 1;
  if (!dd && rdh != rx_next && rx_seen == e1000_counts[E1000_RX] + e1000_counts[E1000_RXBAD] && rx_seen_next == rx_next) rx_stuck++;
  else rx_stuck = 0;
  rx_seen = e1000_counts[E1000_RX] + e1000_counts[E1000_RXBAD]; rx_seen_next = rx_next;
  /* sending: frames waiting that the card has not taken for a second */
  tx_take();
  tx_reap();
  if (tx_busy && tx_old == tx_seen_old && tx_busy >= tx_seen_busy && (R32(STATUS) & 2)) tx_stuck++;
  else tx_stuck = 0;
  tx_seen_old = tx_old; tx_seen_busy = tx_busy;
  int reset = 0;
  if (rx_stuck >= 2) {
    e1000_reason = "the receive ring stopped (the card wrote slots the driver did not see)";
    e1000_counts[E1000_RXSTUCK]++; reset = 1;
  } else if (tx_stuck >= 10) {
    e1000_reason = "the send ring stopped (frames waiting a second that the card did not take)";
    e1000_counts[E1000_TXSTUCK]++; reset = 1;
  }
  if (reset) {
    e1000_counts[E1000_RESETS]++;
    e1000_counts[E1000_TXFULL] += tx_busy;             /* those frames never went */
    u32 lo = R32(RAL0), hi = R32(RAH0);
    card_reset();
    R32(RAL0) = lo; R32(RAH0) = hi | 0x80000000u;
    rings();
    (void)R32(MPC);
    rx_stuck = tx_stuck = 0; rx_seen_next = 0; tx_seen_old = 0; tx_seen_busy = 0;
  }
  tx_give();
  __atomic_store_n(&rx_lk, 0, __ATOMIC_RELEASE);
  return reset;
}

/* the counts as net.c's C_NETINFO says them (its "card" line) */
int e1000_info(char *s, int max) {
  static const char *names[E1000_NCOUNTS] = { "rx", "tx", "rxbytes", "txbytes", "txfull", "missed", "overruns", "ringfull", "rxbad", "rxstuck", "txstuck", "resets" };
  int k = 0;
  if (!e1000_on || max < 400) return 0;
  const char *t = "card e1000";
  while (*t) s[k++] = *t++;
  for (int j = 0; j < E1000_NCOUNTS; j++) {
    s[k++] = ' ';
    for (t = names[j]; *t; ) s[k++] = *t++;
    s[k++] = ' ';
    char b[24]; int m = 0;
    unsigned long long v = e1000_counts[j];
    do b[m++] = (char)('0' + v % 10); while (v /= 10);
    while (m) s[k++] = b[--m];
  }
  s[k++] = '\n'; s[k] = 0;
  return k;
}
