/* tulip.c -- the PC's own network card when it is a DEC 21140 or 21143
 * ("tulip"), for the router (nat.c) behind the hypervisor's switch
 * (net.c; docs/c4pc-network.md): Hyper-V's "Legacy Network Adapter" on a
 * Generation 1 machine is a 21140A (1011:0009), the only card Hyper-V
 * offers that is not on VMBus; QEMU's -device tulip is a 21143
 * (1011:0019). The two take the same descriptors and registers here.
 *
 * As e1000.c: the first PCI function that is one of these, no interrupt
 * -- tulip_poll, from CPU 0's loops and the processors whose machines use
 * the switch, takes what has come, one processor at a time; a frame to
 * send is copied into the next slot's buffer under a lock of its own. The
 * registers (CSR0-CSR15, 8 bytes apart) are reached through the I/O ports
 * of BAR0, which both cards have.
 *
 * The rings, as the card sees them: each descriptor has an OWN bit, set
 * while the card may use it. The card goes round its receive ring writing
 * each slot it owns and giving it back (OWN clear); with none it owns it
 * stops ("suspended") until a poll demand (CSR2), which tulip_poll writes
 * after it has given slots back. It sends each slot it owns in order,
 * from a poll demand (CSR1), and gives it back sent. So, unlike the
 * e1000's head and tail, a ring may be handed over whole.
 *
 * The address filter is a setup frame: a send slot marked SET, whose 192
 * bytes are 16 addresses the card takes (the card's own and broadcast
 * here), or every frame when promiscuous (CSR6.PR, while a machine is
 * bridged). The MAC is in the serial ROM (CSR9, a 93C46 or 93C66 read bit
 * by bit), at byte 20 in Digital's format, byte 0 in the old one.
 *
 * tulip_watch, every 100 ms, counts what the card missed (CSR8) and looks
 * for a ring that has stopped: a slot the card gave back that is not the
 * one the driver takes next, or frames to send it has not taken for a
 * second. Twice running (ten times, sending), the card is reset and its
 * rings made anew, as e1000.c does. */
#include "../c4pc.h"
#include "../clib.h"

#ifndef TULIP_HOST
static inline void outl(u32 p, u32 v) { __asm__ volatile("outl %0,%w1" : : "a"(v), "Nd"(p)); }
static inline u32 inl(u32 p) { u32 v; __asm__ volatile("inl %w1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline u8 inb(u32 p) { u8 v; __asm__ volatile("inb %w1,%0" : "=a"(v) : "Nd"(p)); return v; }
static u32 io;                          /* BAR0: the registers' ports */
static u32 csr_rd(int n) { return inl(io + 8 * (u32)n); }
static void csr_wr(int n, u32 v) { outl(io + 8 * (u32)n, v); }
#else
/* test-tulip.c's build on Linux: the card is played there */
static inline void outl(u32 p, u32 v) { (void)p; (void)v; }
static inline u32 inl(u32 p) { (void)p; return 0xffffffffu; }
static inline u8 inb(u32 p) { (void)p; return 0; }
static u32 csr_rd(int n);
static void csr_wr(int n, u32 v);
#endif

#ifndef TULIP_HOST
static u32 pci_rd(u32 bus, u32 dev, u32 fn, u32 off) {
  outl(0xCF8, 0x80000000u | bus << 16 | dev << 11 | fn << 8 | (off & 0xfc));
  return inl(0xCFC);
}
static void pci_wr(u32 bus, u32 dev, u32 fn, u32 off, u32 v) {
  outl(0xCF8, 0x80000000u | bus << 16 | dev << 11 | fn << 8 | (off & 0xfc));
  outl(0xCFC, v);
}
static u32 card_bus, card_dev, card_fn;
#endif
/* a microsecond or so: a read of an unused port */
static void udelay(u32 us) { for (u32 i = 0; i < us; i++) inb(0x80); }

enum {
  NRX = 256, NTX = 128, BUF = 1536,     /* (a 100 Mbit card: 256 frames are 30 ms of small ones) */
  OWN = 1u << 31,
  /* RDES0 */ RD_ES = 1u << 15, RD_FS = 1u << 9, RD_LS = 1u << 8,
  /* TDES1 */ TD_IC = 1u << 31, TD_LS = 1u << 30, TD_FS = 1u << 29, TD_SET = 1u << 27, TD_ER = 1u << 25,
  /* CSR0 */ BUS_SWR = 1u, BUS_MODE = 0x4800u,                 /* 8-longword cache alignment, bursts of 8 */
  /* CSR5 */ ST_RU = 1u << 7, ST_CLEAR = 0x1ffffu,
  /* CSR6 */ OP_SR = 1u << 1, OP_PR = 1u << 6, OP_FD = 1u << 9, OP_ST = 1u << 13,
             OP_PS = 1u << 18, OP_HBD = 1u << 19, OP_SF = 1u << 21,
  /* CSR9 */ SR_CS = 1u, SR_CLK = 2u, SR_DI = 4u, SR_DO = 8u, SR_RD = 0x4800u
};
/* a descriptor, 16 bytes: status (OWN, and the length received), control
 * (sizes, the ring's end), two buffer addresses (only the first used) */
struct td { u32 st, ctl, buf1, buf2; };

static struct td rx[NRX] __attribute__((aligned(16)));
static struct td tx[NTX] __attribute__((aligned(16)));
static u8 rxbuf[NRX][BUF] __attribute__((aligned(16)));
static u8 txbuf[NTX][BUF] __attribute__((aligned(16)));
static u32 setup[48] __attribute__((aligned(16)));             /* the setup frame: 16 addresses */
static u32 rx_next;                     /* the next receive slot the card gives back */
static u32 tx_next, tx_old, tx_busy;    /* the next send slot; the oldest the card has; how many it has */
static volatile int tx_lk, rx_lk;       /* the send ring's, the receive ring's (rx_lk first when both) */
static int promisc;
static u32 did;
u8 tulip_mac[6];
int tulip_on;
unsigned long long tulip_counts[CARD_NCOUNTS];
const char *tulip_why = "no DEC 21140 or 21143 network card";
const char *tulip_reason = "";

#define V(x) (*(volatile u32 *)&(x))

static void tx_take(void) { while (__atomic_exchange_n(&tx_lk, 1, __ATOMIC_ACQUIRE)) __builtin_ia32_pause(); }
static void tx_give(void) { __atomic_store_n(&tx_lk, 0, __ATOMIC_RELEASE); }

/* a word of the serial ROM at A, its address BITS long (6: a 93C46, 8: a
 * 93C66): the read command (110, then the address) clocked out on DI, the
 * 16 bits back on DO */
static u32 srom(u32 a, int bits) {
  u32 cmd = (6u << bits) | a, v = 0;
  csr_wr(9, SR_RD & ~SR_CS); udelay(1);
  csr_wr(9, SR_RD | SR_CS); udelay(1);
  for (int i = 2 + bits; i >= 0; i--) {
    u32 d = (cmd >> i) & 1 ? SR_DI : 0;
    csr_wr(9, SR_RD | SR_CS | d); udelay(1);
    csr_wr(9, SR_RD | SR_CS | d | SR_CLK); udelay(1);
    csr_wr(9, SR_RD | SR_CS | d); udelay(1);
  }
  for (int i = 0; i < 16; i++) {
    csr_wr(9, SR_RD | SR_CS | SR_CLK); udelay(1);
    v = v << 1 | ((csr_rd(9) & SR_DO) ? 1 : 0);
    csr_wr(9, SR_RD | SR_CS); udelay(1);
  }
  csr_wr(9, SR_RD & ~SR_CS); udelay(1);
  return v & 0xffff;
}
/* a MAC a card would have: not multicast, not all zero or all ones */
static int mac_ok(const u8 *m) {
  int z = 1, f = 1;
  for (int k = 0; k < 6; k++) { if (m[k]) z = 0; if (m[k] != 0xff) f = 0; }
  return !z && !f && !(m[0] & 1);
}
/* the MAC from the serial ROM: bytes 20-25 (Digital's format, QEMU's and
 * Hyper-V's), else 0-5 (the old one); a 6-bit address first. 0 none */
static int read_mac(void) {
  static const int bits[2] = { 6, 8 }, at[2] = { 10, 0 };
  for (int b = 0; b < 2; b++)
    for (int a = 0; a < 2; a++) {
      for (int k = 0; k < 3; k++) {
        u32 w = srom((u32)(at[a] + k), bits[b]);
        tulip_mac[2 * k] = (u8)w; tulip_mac[2 * k + 1] = (u8)(w >> 8);
      }
      if (mac_ok(tulip_mac)) return 1;
    }
  return 0;
}

/* the card reset: nothing to interrupt with, both processes stopped */
static void card_reset(void) {
  csr_wr(0, BUS_SWR);
  udelay(100);
  csr_wr(0, BUS_MODE);
  udelay(10);
  csr_wr(7, 0);
  csr_wr(5, ST_CLEAR);
}
static u32 opmode(void) { return OP_SR | OP_ST | OP_FD | OP_PS | OP_HBD | OP_SF | (promisc ? OP_PR : 0); }

/* the setup frame queued in the next send slot (tx_lk held): the card's
 * MAC and broadcast, each address as three 16-bit words in the low half of
 * three longwords, in all 16 places (perfect filtering) */
static void queue_setup(void) {
  for (int k = 0; k < 16; k++) {
    const u8 *m = k ? (const u8 *)"\xff\xff\xff\xff\xff\xff" : tulip_mac;
    for (int j = 0; j < 3; j++) setup[3 * k + j] = (u32)m[2 * j] | (u32)m[2 * j + 1] << 8;
  }
  struct td *d = &tx[tx_next];
  d->buf1 = (u32)(uintptr_t)setup; d->buf2 = 0;
  d->ctl = TD_SET | sizeof setup | (tx_next == NTX - 1 ? TD_ER : 0);
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  V(d->st) = OWN;
  tx_next = (tx_next + 1) % NTX;
  tx_busy++;
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  csr_wr(1, 1);
}

/* the rings made anew, the card given them and started, the filter set */
static void rings(void) {
  for (int k = 0; k < NRX; k++) {
    rx[k].buf1 = (u32)(uintptr_t)rxbuf[k]; rx[k].buf2 = 0;
    rx[k].ctl = BUF | (k == NRX - 1 ? TD_ER : 0);
    rx[k].st = OWN;
  }
  for (int k = 0; k < NTX; k++) {
    tx[k].buf1 = (u32)(uintptr_t)txbuf[k]; tx[k].buf2 = 0;
    tx[k].ctl = k == NTX - 1 ? TD_ER : 0;
    tx[k].st = 0;
  }
  rx_next = 0; tx_next = 0; tx_old = 0; tx_busy = 0;
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  csr_wr(3, (u32)(uintptr_t)rx);
  csr_wr(4, (u32)(uintptr_t)tx);
  csr_wr(6, opmode());
  queue_setup();
  (void)csr_rd(8);
}

/* the PC stopping (pc.c power_off): nothing more sent or received, the
 * card reset and no longer a bus master -- no DMA into memory while the PC
 * restarts */
void tulip_stop(void) {
  if (!tulip_on) return;
  tulip_on = 0;
  csr_wr(6, csr_rd(6) & ~(OP_SR | OP_ST));
  udelay(1000);
  card_reset();
#ifndef TULIP_HOST
  pci_wr(card_bus, card_dev, card_fn, 4, pci_rd(card_bus, card_dev, card_fn, 4) & ~4u);
#endif
}

#ifndef TULIP_HOST
static const u16 ids[] = { 0x0009, 0x0019, 0 };
static int find(void) {
  u32 bus, dev, fn, found = 0;
  for (bus = 0; bus < 256 && !found; bus++)
    for (dev = 0; dev < 32 && !found; dev++)
      for (fn = 0; fn < 8 && !found; fn++) {
        u32 id = pci_rd(bus, dev, fn, 0);
        if ((id & 0xffff) == 0xffff) { if (fn == 0) break; continue; }
        if ((id & 0xffff) == 0x1011)
          for (int k = 0; ids[k]; k++) if ((id >> 16) == ids[k]) { found = 1; did = id >> 16; }
        if (found) break;
        if (fn == 0 && !(pci_rd(bus, dev, 0, 0x0C) & 0x800000)) break;   /* one function */
      }
  if (!found) return 0;
  card_bus = bus - 1; card_dev = dev - 1; card_fn = fn;
  tulip_why = "tulip: its registers are not I/O ports (BAR0)";
  u32 bar = pci_rd(card_bus, card_dev, card_fn, 0x10);
  if (!(bar & 1)) return 0;
  io = bar & 0xfffcu;
  pci_wr(card_bus, card_dev, card_fn, 4, pci_rd(card_bus, card_dev, card_fn, 4) | 5);   /* I/O space, bus master */
  /* (the 21143 asleep: its power state in CFDD, bits 30-31, is "awake" at 0) */
  if (did == 0x0019) pci_wr(card_bus, card_dev, card_fn, 0x40, pci_rd(card_bus, card_dev, card_fn, 0x40) & 0x3fffffffu);
  return 1;
}
#else
static int find(void) { did = 0x0019; return 1; }
#endif

const char *tulip_init(void) {
  static char desc[80];
  if (!find()) return 0;
  card_reset();
  tulip_why = "tulip: no MAC address in its serial ROM";
  if (!read_mac()) return 0;
  rings();
  /* the setup frame taken (a millisecond in an emulator; a real card
   * does it before any frame is received) */
  for (u32 n = 0; n < 100000 && (V(tx[0].st) & OWN); n++) udelay(1);
  tx_take(); while (tx_busy && !(V(tx[tx_old].st) & OWN)) { tx_old = (tx_old + 1) % NTX; tx_busy--; } tx_give();
  tulip_on = 1;
  /* "tulip 1011:0009, 00:15:5d:01:02:03" */
  static const char *h = "0123456789abcdef";
  int n = 0;
  const char *t = "tulip 1011:";
  while (*t) desc[n++] = *t++;
  for (int s = 12; s >= 0; s -= 4) desc[n++] = h[(did >> s) & 15];
  desc[n++] = ','; desc[n++] = ' ';
  for (int k = 0; k < 6; k++) { desc[n++] = h[tulip_mac[k] >> 4]; desc[n++] = h[tulip_mac[k] & 15]; if (k < 5) desc[n++] = ':'; }
  t = did == 0x0009 ? " (21140)" : " (21143)";
  while (*t) desc[n++] = *t++;
  desc[n] = 0;
  return desc;
}

/* every frame on the wire (CSR6.PR), not the card's MAC's alone: while a
 * machine is bridged (net.c), its frames are for MACs of its own */
void tulip_promisc(int on) {
  if (!tulip_on) return;
  tx_take();
  promisc = on;
  csr_wr(6, opmode());
  tx_give();
}

/* the send slots the card is done with, free again (tx_lk held) */
static void tx_reap(void) {
  while (tx_busy && !(V(tx[tx_old].st) & OWN)) {
    tx_old = (tx_old + 1) % NTX;
    tx_busy--;
  }
}

/* a frame out: copied into the next slot, 0; -1 the ring full */
int tulip_send(const u8 *f, u32 len) {
  if (!tulip_on || len < 14 || len > BUF) return -1;
  tx_take();
  tx_reap();
  if (tx_busy >= NTX) {
    tulip_counts[CARD_TXFULL]++;
    tx_give();
    return -1;
  }
  struct td *d = &tx[tx_next];
  memcpy(txbuf[tx_next], f, len);
  d->buf1 = (u32)(uintptr_t)txbuf[tx_next];
  d->ctl = TD_FS | TD_LS | len | (tx_next == NTX - 1 ? TD_ER : 0);
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  V(d->st) = OWN;
  tx_next = (tx_next + 1) % NTX;
  tx_busy++;
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  csr_wr(1, 1);                         /* transmit poll demand */
  tulip_counts[CARD_TX]++; tulip_counts[CARD_TXB] += len;
  tx_give();
  return 0;
}

/* what has come: each whole frame to FN, its slot given back to the card;
 * how many. One processor at a time: 0 at once while another is at it.
 * One receive poll demand at the end (an exit to the emulator), for a
 * card that stopped with no slot of its own */
int tulip_poll(void (*fn)(const u8 *f, u32 len)) {
  int n = 0;
  if (!tulip_on || __atomic_exchange_n(&rx_lk, 1, __ATOMIC_ACQUIRE)) return 0;
  while (n < NRX) {
    struct td *d = &rx[rx_next];
    u32 st = V(d->st);
    if (st & OWN) break;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    u32 len = (st >> 16) & 0x3fff;      /* (with the CRC) */
    if ((st & (RD_FS | RD_LS)) == (RD_FS | RD_LS) && !(st & RD_ES) && len >= 18 && len - 4 <= BUF) {
      len -= 4;
      tulip_counts[CARD_RX]++; tulip_counts[CARD_RXB] += len;
      fn(rxbuf[rx_next], len);
    } else tulip_counts[CARD_RXBAD]++;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    V(d->st) = OWN;
    rx_next = (rx_next + 1) % NRX;
    n++;
  }
  if (n) { __atomic_thread_fence(__ATOMIC_SEQ_CST); csr_wr(2, 1); }
  if (n >= NRX) tulip_counts[CARD_RXFULL]++;            /* every slot had a frame: some were surely lost */
  __atomic_store_n(&rx_lk, 0, __ATOMIC_RELEASE);
  return n;
}

/* a frame waiting (the nap loops end on one) */
int tulip_waiting(void) { return tulip_on && !(V(rx[rx_next].st) & OWN); }

/* every 100 ms of NOW: what the card missed, and a ring that has stopped
 * -- twice running (ten times, sending), and the card is reset. 1 when it
 * was (tulip_reason says why) */
int tulip_watch(i64 now) {
  static u32 at;
  static u32 rx_stuck, tx_seen_old, tx_seen_busy, tx_stuck;
  u32 was = __atomic_load_n(&at, __ATOMIC_ACQUIRE), t = (u32)now;
  if (!tulip_on || t - was < 100) return 0;
  if (!__atomic_compare_exchange_n(&at, &was, t, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return 0;   /* another processor's turn */
  u32 m = csr_rd(8);                    /* (clears when read) */
  tulip_counts[CARD_MISSED] += m & 0xffff;
  if (m & 0x10000) tulip_counts[CARD_OVERRUN]++;
  u32 st = csr_rd(5);
  csr_wr(5, st & ST_CLEAR);
  if (__atomic_exchange_n(&rx_lk, 1, __ATOMIC_ACQUIRE)) return 0;   /* another processor taking frames: not stuck */
  /* receiving: a slot given back that is not rx_next, rx_next still the
   * card's, is a ring we no longer follow */
  int lost = 0;
  if (V(rx[rx_next].st) & OWN)
    for (u32 k = 1; k < NRX && !lost; k++) if (!(V(rx[(rx_next + k) % NRX].st) & OWN)) lost = 1;
  rx_stuck = lost ? rx_stuck + 1 : 0;
  if (st & ST_RU) csr_wr(2, 1);         /* (suspended: go on, if it has slots again) */
  /* sending: frames waiting that the card has not taken for a second */
  tx_take();
  tx_reap();
  if (tx_busy && tx_old == tx_seen_old && tx_busy >= tx_seen_busy) tx_stuck++;
  else tx_stuck = 0;
  tx_seen_old = tx_old; tx_seen_busy = tx_busy;
  int reset = 0;
  if (rx_stuck >= 2) {
    tulip_reason = "the receive ring stopped (the card gave back slots the driver did not see)";
    tulip_counts[CARD_RXSTUCK]++; reset = 1;
  } else if (tx_stuck >= 10) {
    tulip_reason = "the send ring stopped (frames waiting a second that the card did not take)";
    tulip_counts[CARD_TXSTUCK]++; reset = 1;
  }
  if (reset) {
    tulip_counts[CARD_RESETS]++;
    tulip_counts[CARD_TXFULL] += tx_busy;               /* those frames never went */
    card_reset();
    rings();
    rx_stuck = tx_stuck = 0; tx_seen_old = 0; tx_seen_busy = 0;
  }
  tx_give();
  __atomic_store_n(&rx_lk, 0, __ATOMIC_RELEASE);
  return reset;
}

int tulip_info(char *s, int max) { return tulip_on ? card_info_line("tulip", tulip_counts, s, max) : 0; }

const struct netcard tulip_card = {
  "tulip", tulip_init, tulip_stop, tulip_send, tulip_poll, tulip_waiting, tulip_promisc, tulip_watch, tulip_info,
  tulip_mac, tulip_counts, &tulip_reason, &tulip_why
};
