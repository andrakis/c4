/* test-e1000.c -- pc/e1000.c's rings against a card played here, on
 * Linux (make test-c4pc-e1000, which test-c4pc-nicload runs first): the
 * driver as c4pc builds it, its registers an array, the card a few
 * functions that read and write the descriptors as an 8254x does --
 * as slowly or as oddly as VirtualBox's can, which QEMU's never is (QEMU
 * sends each frame as TDT is written, and RX is QEMU's own thread):
 *   - sends the card takes late, or not at all for a while: every frame
 *     send() took goes, once, in order, and the ring is never handed
 *     over whole (TDT == TDH, which the card reads as empty: the send ring
 *     stopped for good before 2026-12-09);
 *   - frames coming faster than the polls take them: each one taken is
 *     whole and in order, the rest counted lost by the card, and the ring
 *     goes on afterwards;
 *   - a receive ring the driver no longer follows (the card writes a
 *     slot the driver is not at), and a card that stops sending: the
 *     watch (e1000_watch) resets it within half a second, or a second and
 *     a half, and frames go both ways again;
 *   - the counts as C_NETINFO's card line says them.
 * Built 32-bit (-m32): descriptors hold 32-bit addresses. */
#define E1000_HOST 1
#include "pc/e1000.c"
#include <stdio.h>
#include <stdlib.h>

static u32 regs[0x6000 / 4];
#define REG(o) (*(volatile u32 *)((u8 *)regs + (o)))
static int fails;
#define CHECK(c, ...) do { if (c) printf("  ok    "); else { printf("  FAIL  "); fails++; } printf(__VA_ARGS__); printf("\n"); } while (0)

/* the card's side */
static u32 lost, rx_seq, tx_seen, tx_bad, tx_expect;
/* a frame NUM, LEN bytes: its bytes say NUM throughout */
static void frame(u8 *f, u32 num, u32 len) {
  for (u32 k = 0; k < len; k++) f[k] = (u8)(num * 7 + k);
  f[0] = (u8)num; f[1] = (u8)(num >> 8); f[2] = (u8)(num >> 16); f[3] = (u8)(num >> 24);
}
static int frame_ok(const u8 *f, u32 len, u32 *num) {
  u32 n = f[0] | f[1] << 8 | f[2] << 16 | (u32)f[3] << 24;
  for (u32 k = 4; k < len; k++) if (f[k] != (u8)(n * 7 + k)) return 0;
  *num = n;
  return 1;
}
/* a frame from the wire: into the slot at RDH, if the card has one (RDH != RDT) */
static int card_rx(u32 len) {
  u32 h = REG(RDH), t = REG(RDT), n = REG(RDLEN) / 16;
  if (!(REG(RCTL) & RCTL_EN) || h == t) { lost++; rx_seq++; return 0; }
  struct rxd *d = (struct rxd *)(uintptr_t)REG(RDBAL) + h;
  frame((u8 *)(uintptr_t)d->lo, rx_seq++, len);
  d->len = (u16)len; d->errors = 0; d->status = 1 | 2;        /* DD, EOP */
  REG(RDH) = (h + 1) % n;
  return 1;
}
/* up to BUDGET frames sent, from TDH up to TDT */
static void card_tx(int budget) {
  u32 n = REG(TDLEN) / 16;
  while (budget-- > 0 && REG(TDH) != REG(TDT) && (REG(TCTL) & 2)) {
    struct txd *d = (struct txd *)(uintptr_t)REG(TDBAL) + REG(TDH);
    u32 num = 0;
    if (!frame_ok((u8 *)(uintptr_t)d->lo, d->len, &num) || num != tx_expect) tx_bad++;
    tx_expect = num + 1;
    tx_seen++;
    d->status |= 1;
    REG(TDH) = (REG(TDH) + 1) % n;
  }
}
/* the driver's side: what poll hands up */
static u32 got, got_bad, got_last = 0xffffffffu, got_order;
static void take(const u8 *f, u32 len) {
  u32 num;
  if (!frame_ok(f, len, &num)) { got_bad++; return; }
  if (got_last != 0xffffffffu && num <= got_last) got_order++;
  got_last = num;
  got++;
}
static u32 sent;
static int send_one(void) {
  u8 f[1514];
  u32 len = 60 + (sent * 37) % 1400;
  frame(f, sent, len);
  if (e1000_send(f, len)) return 0;
  sent++;
  return 1;
}
static i64 now = 1000;
static void fresh(void) {
  memset(regs, 0, sizeof regs);
  memset(e1000_counts, 0, sizeof e1000_counts);
  R = (volatile u8 *)regs;
  REG(STATUS) = 2;                                            /* link up */
  rings();
  e1000_on = 1;
  lost = rx_seq = tx_seen = tx_bad = tx_expect = 0;
  got = got_bad = got_order = 0; got_last = 0xffffffffu; sent = 0;
}

int main(void) {
  srand(4);
  printf("test-c4pc-e1000: e1000.c's rings against a card played here (NRX %d, NTX %d)\n", NRX, NTX);

  /* sending, the card not taking any: the ring fills to NTX - 1 and says so */
  fresh();
  int took = 0;
  for (int k = 0; k < 3 * NTX; k++) took += send_one();
  CHECK(took == NTX - 1, "a card taking nothing: %d frames taken of %d, the ring's %d less one", took, 3 * NTX, NTX);
  CHECK(REG(TDT) != REG(TDH), "... never handed over whole (TDT %u, TDH %u: the card sees %u to send)",
        REG(TDT), REG(TDH), (REG(TDT) + NTX - REG(TDH)) % NTX);
  card_tx(1 << 30);
  CHECK(tx_seen == (u32)took && !tx_bad, "... then the card sends them all: %u, in order and whole (%u bad)", tx_seen, tx_bad);
  took = 0;
  for (int k = 0; k < 10; k++) took += send_one();
  card_tx(1 << 30);
  CHECK(took == 10 && tx_seen == sent, "... and sending goes on (%d more, %u sent in all)", took, tx_seen);

  /* sending, the card late by turns (VirtualBox's, its own buffer full) */
  fresh();
  u32 tries = 0;
  for (int round = 0; round < 20000; round++) {
    int burst = rand() % 40;
    for (int k = 0; k < burst; k++) { tries++; send_one(); }
    card_tx(rand() % 3 ? rand() % 30 : 0);
  }
  card_tx(1 << 30);
  CHECK(tx_seen == sent && !tx_bad, "a card late by turns: %u frames tried, %u taken, %u sent, in order and whole (%u bad)",
        tries, sent, tx_seen, tx_bad);
  CHECK(e1000_counts[E1000_TXFULL] == tries - sent, "... the rest counted dropped (%llu)", e1000_counts[E1000_TXFULL]);
  CHECK(REG(TDH) == REG(TDT), "... and the card has nothing left (TDH %u, TDT %u)", REG(TDH), REG(TDT));

  /* receiving faster than the polls take */
  fresh();
  for (int round = 0; round < 20000; round++) {
    int burst = rand() % 3 ? rand() % 60 : rand() % (3 * NRX);
    for (int k = 0; k < burst; k++) card_rx(60 + rand() % 1454);
    if (rand() % 4) e1000_poll(take);
  }
  while (e1000_poll(take)) ;
  CHECK(got + lost == rx_seq && !got_bad && !got_order, "a flood: %u frames, %u taken, %u lost at the card (no buffer), each taken whole (%u bad) and in order (%u not)",
        rx_seq, got, lost, got_bad, got_order);
  CHECK(e1000_counts[E1000_RX] == got && e1000_counts[E1000_RXFULL] > 0, "... counted: rx %llu, a full ring found %llu times",
        e1000_counts[E1000_RX], e1000_counts[E1000_RXFULL]);
  CHECK(REG(RDT) == (rx_next + NRX - 1) % NRX && REG(RDH) == rx_next, "... the card has every slot but one (RDH %u, RDT %u, next %u)", REG(RDH), REG(RDT), rx_next);
  u32 g0 = got, l0 = lost;
  for (int k = 0; k < 2 * NRX; k++) { card_rx(100); if (k % 7 == 0) e1000_poll(take); }
  while (e1000_poll(take)) ;
  CHECK(got == g0 + 2 * NRX && lost == l0, "... and after it, every frame taken (%u of %d)", got - g0, 2 * NRX);
  for (int k = 0; k < 10; k++) { now += 100; e1000_watch(now); }
  CHECK(!e1000_counts[E1000_RESETS], "... with no reset (%llu)", e1000_counts[E1000_RESETS]);

  /* a receive ring the driver no longer follows: the card at another slot */
  fresh();
  for (int k = 0; k < 5; k++) card_rx(100);
  e1000_poll(take);
  REG(RDH) = (REG(RDH) + 3) % NRX;                            /* three slots on, unwritten */
  for (int k = 0; k < NRX; k++) card_rx(100);                 /* the ring full: the card stops */
  int polls = 0; u32 g1 = got; i64 t0 = now;
  while (!e1000_counts[E1000_RESETS] && now - t0 < 5000) { e1000_poll(take); polls++; card_rx(100); now += 10; e1000_watch(now); }
  CHECK(e1000_counts[E1000_RXSTUCK] == 1 && e1000_counts[E1000_RESETS] == 1 && now - t0 <= 400,
        "a receive ring out of step (the card %u slots on): found stopped and the card reset in %lld ms", 3, (long long)(now - t0));
  CHECK(!strcmp(e1000_reason, "the receive ring stopped (the card wrote slots the driver did not see)"), "... e1000_reason says so");
  CHECK(REG(RDH) == 0 && REG(RDT) == NRX - 1 && rx_next == 0 && (REG(RCTL) & RCTL_EN), "... the ring made anew (RDH %u, RDT %u)", REG(RDH), REG(RDT));
  g1 = got;
  for (int k = 0; k < 50; k++) card_rx(200);
  e1000_poll(take);
  CHECK(got == g1 + 50, "... and frames come again (%u of 50)", got - g1);
  took = 0;
  for (int k = 0; k < 5; k++) took += send_one();
  card_tx(100);
  CHECK(took == 5 && tx_seen == 5, "... and go (%u)", tx_seen);

  /* a card that stops sending, its link up */
  fresh();
  for (int k = 0; k < 20; k++) send_one();
  card_tx(5);
  t0 = now;
  while (!e1000_counts[E1000_RESETS] && now - t0 < 5000) { now += 100; e1000_watch(now); }
  CHECK(e1000_counts[E1000_TXSTUCK] == 1 && now - t0 >= 900 && now - t0 <= 1500,
        "a card that stopped sending (15 frames waiting): reset after %lld ms", (long long)(now - t0));
  CHECK(e1000_counts[E1000_TXFULL] == 15, "... the frames lost counted (%llu)", e1000_counts[E1000_TXFULL]);
  u32 s0 = tx_seen; tx_expect = sent;
  took = 0;
  for (int k = 0; k < 5; k++) took += send_one();
  card_tx(100);
  CHECK(took == 5 && tx_seen == s0 + 5 && !tx_bad, "... and frames go again (%u)", tx_seen - s0);
  /* ... but not while the link is down: nothing goes, nothing is reset */
  REG(STATUS) = 0;
  for (int k = 0; k < 5; k++) send_one();
  for (int k = 0; k < 30; k++) { now += 100; e1000_watch(now); }
  CHECK(e1000_counts[E1000_RESETS] == 1, "... with the link down, frames waiting are not a stopped ring (%llu resets)", e1000_counts[E1000_RESETS]);

  /* the counts, C_NETINFO's line */
  char line[600];
  e1000_info(line, sizeof line);
  CHECK(!strncmp(line, "card e1000 rx ", 14) && strstr(line, " txstuck 1 resets 1\n"), "C_NETINFO's line: %.*s", (int)strlen(line) - 1, line);

  printf(fails ? "test-c4pc-e1000: FAILED (%d)\n" : "test-c4pc-e1000: passed\n", fails);
  return fails != 0;
}
