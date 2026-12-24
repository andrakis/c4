/* test-tulip.c -- pc/tulip.c against a DEC 21140/21143 played here, on
 * Linux (make test-c4pc-tulip-rings; test-c4pc-tulip runs it first): the
 * driver as c4pc builds it, its registers (CSR0-CSR15) and serial ROM
 * those of the card below, which reads and writes the descriptors as a
 * tulip does:
 *   - the MAC from the serial ROM, a 93C46 (6-bit addresses) and a 93C66
 *     (8), at byte 20 (Digital's format) or 0 (the old one);
 *   - the setup frame: the card's MAC and broadcast, in perfect filtering;
 *   - sends the card takes late, or not at all for a while: every frame
 *     tulip_send took goes, once, in order, and a full ring says so;
 *   - frames coming faster than the polls take them: each one taken is
 *     whole and in order, the rest counted lost by the card (it stops with
 *     no slot of its own), and the ring goes on after a poll demand;
 *   - a receive ring the driver no longer follows (the card gives back a
 *     slot the driver is not at), and a card that stops sending: the watch
 *     resets it, and frames go both ways again;
 *   - promiscuous mode, the counts as C_NETINFO's card line says them, and
 *     the card stopped.
 * Built 32-bit (-m32): descriptors hold 32-bit addresses. */
#define TULIP_HOST 1
#include "pc/tulip.c"
#include <stdio.h>
#include <stdlib.h>

static int fails;
#define CHECK(c, ...) do { if (c) printf("  ok    "); else { printf("  FAIL  "); fails++; } printf(__VA_ARGS__); printf("\n"); } while (0)

/* ---- the card ---- */
static u32 csr[16];
static u32 crx, ctx;                    /* the card's own places in the rings */
static int tx_now = 1, tx_dead;         /* send at a poll demand; take nothing */
static u32 lost, rx_seq, tx_seen, tx_bad, tx_expect, setups;
static u8 filt[16][6];
static u16 rom[256];
static int rom_bits = 6;
/* the serial ROM's lines: CS, the clock's rising edges, DI in, DO out */
static int sr_cs, sr_clk, sr_n, sr_do;
static u32 sr_cmd, sr_data;

static u32 *rx_ring(void) { return (u32 *)(uintptr_t)csr[3]; }
static u32 *tx_ring(void) { return (u32 *)(uintptr_t)csr[4]; }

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
/* up to BUDGET slots sent, from the card's place while it owns them */
static void card_tx(int budget) {
  if (!tx_ring()) return;
  while (budget-- > 0 && (csr[6] & OP_ST) && !tx_dead) {
    u32 *d = tx_ring() + 4 * ctx;
    if (!(d[0] & OWN)) break;
    if (d[1] & TD_SET) {
      const u32 *w = (const u32 *)(uintptr_t)d[2];
      for (int k = 0; k < 16; k++) for (int j = 0; j < 3; j++) { filt[k][2 * j] = (u8)w[3 * k + j]; filt[k][2 * j + 1] = (u8)(w[3 * k + j] >> 8); }
      setups++;
    } else {
      u32 num = 0, len = d[1] & 0x7ff;
      if ((d[1] & (TD_FS | TD_LS)) != (TD_FS | TD_LS) || !frame_ok((u8 *)(uintptr_t)d[2], len, &num) || num != tx_expect) tx_bad++;
      tx_expect = num + 1;
      tx_seen++;
    }
    d[0] = 0;                           /* sent: the driver's again */
    ctx = (d[1] & TD_ER) ? 0 : ctx + 1;
  }
}
/* a frame from the wire, LEN bytes and the CRC: into the slot at the
 * card's place, if it owns it; else lost (CSR8) and the card stopped */
static int card_rx(u32 len) {
  if (!(csr[6] & OP_SR) || !rx_ring()) { lost++; rx_seq++; return 0; }
  u32 *d = rx_ring() + 4 * crx;
  if (!(d[0] & OWN)) { lost++; rx_seq++; csr[8]++; csr[5] |= ST_RU; return 0; }
  frame((u8 *)(uintptr_t)d[2], rx_seq++, len);
  d[0] = (len + 4) << 16 | RD_FS | RD_LS;
  crx = (d[1] & TD_ER) ? 0 : crx + 1;
  return 1;
}
static u32 csr_rd(int n) {
  u32 v = csr[n];
  if (n == 8) csr[8] = 0;
  if (n == 9) v = (v & ~SR_DO) | (sr_do ? SR_DO : 0);
  return v;
}
static void csr_wr(int n, u32 v) {
  if (n == 0 && (v & BUS_SWR)) { memset(csr, 0, sizeof csr); crx = ctx = 0; return; }
  if (n == 5) { csr[5] &= ~(v & ST_CLEAR); return; }
  if (n == 8) return;
  if (n == 3) crx = 0;
  if (n == 4) ctx = 0;
  if (n == 9) {
    int cs = v & SR_CS, clk = !!(v & SR_CLK);
    if (cs && !sr_cs) { sr_n = 0; sr_cmd = 0; sr_do = 0; }
    if (cs && clk && !sr_clk) {
      if (sr_n < 3 + rom_bits) {
        sr_cmd = sr_cmd << 1 | !!(v & SR_DI);
        if (++sr_n == 3 + rom_bits) sr_data = (sr_cmd >> rom_bits) == 6 ? rom[sr_cmd & ((1u << rom_bits) - 1)] : 0;
      } else { sr_do = (sr_data >> 15) & 1; sr_data <<= 1; }
    }
    sr_cs = cs; sr_clk = clk;
  }
  csr[n] = v;
  if (n == 1 && tx_now) card_tx(1 << 30);
  if (n == 6 && tx_now) card_tx(1 << 30);
}

/* ---- the driver's side ---- */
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
  if (tulip_send(f, len)) return 0;
  sent++;
  return 1;
}
static const u8 mac[6] = { 0x00, 0x15, 0x5d, 0x01, 0x02, 0x03 };
static void rom_mac(int at) {
  memset(rom, 0, sizeof rom);
  for (int k = 0; k < 3; k++) rom[at / 2 + k] = (u16)(mac[2 * k] | mac[2 * k + 1] << 8);
}
static i64 now = 1000;
static void counters(void) {
  lost = rx_seq = tx_seen = tx_bad = tx_expect = 0;
  got = got_bad = got_order = 0; got_last = 0xffffffffu; sent = 0;
  memset(tulip_counts, 0, sizeof tulip_counts);
}
static const char *fresh(void) {
  memset(csr, 0, sizeof csr); crx = ctx = 0; tx_now = 1; tx_dead = 0; setups = 0;
  memset(filt, 0, sizeof filt);
  tulip_on = 0; promisc = 0;
  counters();
  return tulip_init();
}

int main(void) {
  printf("test-c4pc-tulip-rings: tulip.c's rings against a card played here (NRX %d, NTX %d)\n", NRX, NTX);

  /* the MAC: a 93C46 at byte 20, the old format at 0, a 93C66, none */
  rom_bits = 6; rom_mac(20);
  const char *d = fresh();
  CHECK(d && !memcmp(tulip_mac, mac, 6), "the MAC from a 93C46 at byte 20: %s", d ? d : tulip_why);
  CHECK(d && !strcmp(d, "tulip 1011:0019, 00:15:5d:01:02:03 (21143)"), "... its description");
  rom_mac(0); d = fresh();
  CHECK(d && !memcmp(tulip_mac, mac, 6), "the MAC at byte 0 (the old format)");
  rom_bits = 8; rom_mac(20); d = fresh();
  CHECK(d && !memcmp(tulip_mac, mac, 6), "the MAC from a 93C66 (8-bit addresses)");
  memset(rom, 0, sizeof rom); d = fresh();
  CHECK(!d && !strcmp(tulip_why, "tulip: no MAC address in its serial ROM"), "no MAC: no card, and why (%s)", tulip_why);
  rom_bits = 6; rom_mac(20);

  /* the setup frame, the mode */
  d = fresh();
  int f_ok = !memcmp(filt[0], mac, 6);
  for (int k = 1; k < 16; k++) if (memcmp(filt[k], "\xff\xff\xff\xff\xff\xff", 6)) f_ok = 0;
  CHECK(setups == 1 && f_ok, "the setup frame: the MAC and broadcast (%u taken)", setups);
  CHECK((csr[6] & (OP_SR | OP_ST)) == (OP_SR | OP_ST) && !(csr[6] & OP_PR) && !csr[7], "receiving and sending, not promiscuous, no interrupts (CSR6 %08x)", csr[6]);
  CHECK(tx_busy == 0 && tx_old == 1, "... its slot free again");

  /* sending, the card taking none: the ring fills, and says so */
  tx_now = 0;
  int tries = NTX + 20, ok = 0;
  for (int k = 0; k < tries; k++) ok += send_one();
  CHECK(ok == NTX, "the card taking none: %d of %d frames queued (the whole ring, NTX)", ok, tries);
  CHECK(tulip_counts[CARD_TXFULL] == (unsigned long long)(tries - ok), "... the rest counted dropped (%llu)", tulip_counts[CARD_TXFULL]);
  /* late, a few at a time, while more are sent */
  for (int k = 0; k < 2000; k++) { card_tx(rand() % 5); send_one(); }
  card_tx(1 << 30);
  CHECK(tx_seen == sent && !tx_bad, "taken late, a few at a time: %u sent, %u went, %u wrong or out of order", sent, tx_seen, tx_bad);
  CHECK(tulip_counts[CARD_TX] == sent, "... counted (tx %llu)", tulip_counts[CARD_TX]);

  /* receiving, faster than the polls */
  d = fresh(); tx_now = 1;
  /* (bursts of 400 with no poll: more than the ring) */
  for (int k = 0; k < 20000; k++) { card_rx(60 + k % 1400); if (k % 1000 >= 400 && rand() % 6 == 0) tulip_poll(take); }
  while (tulip_poll(take)) ;
  CHECK(got + lost == rx_seq && !got_bad && !got_order, "frames faster than the polls: %u came, %u taken whole and in order, %u lost", rx_seq, got, lost);
  CHECK(lost > 0 && tulip_counts[CARD_RXFULL] > 0, "... some lost, and polls that found every slot full counted (%llu)", tulip_counts[CARD_RXFULL]);
  CHECK(tulip_counts[CARD_RX] == got && tulip_counts[CARD_RXB] > 0, "... counted (rx %llu)", tulip_counts[CARD_RX]);
  now += 100; tulip_watch(now);
  CHECK(tulip_counts[CARD_MISSED] == lost && !tulip_counts[CARD_RESETS], "... the card's missed count read (%llu), no reset", tulip_counts[CARD_MISSED]);
  u32 g0 = got;
  for (int k = 0; k < 50; k++) card_rx(100);
  while (tulip_poll(take)) ;
  CHECK(got == g0 + 50, "... and the ring goes on (%u of 50)", got - g0);
  /* a frame with an error, and a runt */
  u32 *rd = rx_ring() + 4 * crx;
  rd[0] = (100u << 16) | RD_FS | RD_LS | RD_ES; crx = (rd[1] & TD_ER) ? 0 : crx + 1;
  rd = rx_ring() + 4 * crx;
  rd[0] = (10u << 16) | RD_FS | RD_LS; crx = (rd[1] & TD_ER) ? 0 : crx + 1;
  g0 = got;
  tulip_poll(take);
  CHECK(got == g0 && tulip_counts[CARD_RXBAD] == 2, "an errored frame and a runt: not handed up, counted (rxbad %llu)", tulip_counts[CARD_RXBAD]);
  CHECK(tulip_waiting() == 0, "nothing waiting");
  card_rx(80);
  CHECK(tulip_waiting() == 1, "a frame waiting");
  tulip_poll(take);

  /* the receive ring no longer followed: the card a slot ahead */
  d = fresh();
  for (int k = 0; k < 5; k++) { card_rx(100); tulip_poll(take); }
  crx++;
  card_rx(100);
  i64 t0 = now;
  while (!tulip_counts[CARD_RESETS] && now - t0 < 5000) { tulip_poll(take); now += 100; tulip_watch(now); }
  CHECK(tulip_counts[CARD_RXSTUCK] == 1 && tulip_counts[CARD_RESETS] == 1 && now - t0 <= 300,
        "a receive ring the driver no longer follows: reset in %lld ms", (long long)(now - t0));
  CHECK(!strcmp(tulip_reason, "the receive ring stopped (the card gave back slots the driver did not see)"), "... tulip_reason says so");
  CHECK(setups == 2, "... the setup frame sent again");
  g0 = got; u32 s0 = tx_seen;
  for (int k = 0; k < 10; k++) { card_rx(100); send_one(); }
  while (tulip_poll(take)) ;
  CHECK(got == g0 + 10 && tx_seen == s0 + 10, "... and frames go both ways again");

  /* a card that stops sending */
  d = fresh(); tx_dead = 1;
  for (int k = 0; k < 15; k++) send_one();
  t0 = now;
  while (!tulip_counts[CARD_RESETS] && now - t0 < 5000) { now += 100; tulip_watch(now); }
  CHECK(tulip_counts[CARD_TXSTUCK] == 1 && now - t0 >= 900 && now - t0 <= 1500,
        "a card that stops sending: reset after %lld ms", (long long)(now - t0));
  CHECK(tulip_counts[CARD_TXFULL] == 15, "... the frames lost counted (%llu)", tulip_counts[CARD_TXFULL]);
  tx_dead = 0; card_tx(1 << 30);
  s0 = tx_seen; tx_expect = sent;
  for (int k = 0; k < 10; k++) send_one();
  CHECK(tx_seen == s0 + 10 && !tx_bad, "... and it sends again");
  /* idle, with nothing to send: no reset */
  unsigned long long r0 = tulip_counts[CARD_RESETS];
  for (int k = 0; k < 30; k++) { now += 100; tulip_watch(now); }
  CHECK(tulip_counts[CARD_RESETS] == r0, "idle for 3 s: no reset");

  /* promiscuous, the counts line, stopped */
  tulip_promisc(1);
  CHECK(csr[6] & OP_PR, "promiscuous: CSR6.PR set");
  tulip_promisc(0);
  CHECK(!(csr[6] & OP_PR) && (csr[6] & OP_SR), "... and cleared, still receiving");
  char line[600];
  int n = tulip_info(line, sizeof line);
  CHECK(n > 0 && !strncmp(line, "card tulip rx ", 14) && strstr(line, " resets 1\n"), "the card line: %.60s...", line);
  CHECK(tulip_card.counts == tulip_counts && !strcmp(tulip_card.name, "tulip") && tulip_card.mac == tulip_mac, "the card table");
  tulip_stop();
  CHECK(!tulip_on && !(csr[6] & (OP_SR | OP_ST)) && tulip_send((const u8 *)line, 60) == -1 && tulip_poll(take) == 0, "stopped: nothing sent or taken");

  if (fails) { printf("test-c4pc-tulip-rings: %d FAILED\n", fails); return 1; }
  printf("test-c4pc-tulip-rings: passed\n");
  return 0;
}
