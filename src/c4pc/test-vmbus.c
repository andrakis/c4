/* test-vmbus.c -- c4pc's Hyper-V guest side (plan-hvweb W9) against a
 * Hyper-V played here, on Linux (make test-vmbus): hyperv.c built with
 * HV_PLAYED calls this file's hv_cpuid, hv_rdmsr, hv_wrmsr and hv_hcall.
 * The played side follows the same published documents (the TLFS, VMBus,
 * NVSP, RNDIS) as the driver: it checks what the driver does against them,
 * and Cyron is where it meets the real thing.
 *
 * W9.1: Hyper-V found (and not, when CPUID says otherwise), the guest OS ID
 * before the hypercall page, the SynIC's pages and SINT2; a message posted
 * reaches the host whole; the host's messages read from SINT2's slot one at
 * a time, EOM written only when more were waiting. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "pc/hyperv.h"

static int fail, oks;
static void ok(int c, const char *m) { printf("  %s %s\n", c ? "ok   " : "FAIL ", m); if (c) oks++; else fail = 1; }

/* ---- the played hypervisor ---- */
static int is_hyperv = 1, old_cpuid = 0, no_hc_msrs = 0;
static uint64_t msr[0x200];             /* 0x40000000 + N */
static int msr_order[16], nmsr_order;   /* the first writes, in order */
static uint64_t *msrp(uint32_t r) { return r >= 0x40000000 && r < 0x40000200 ? &msr[r - 0x40000000] : 0; }
void hv_cpuid(uint32_t l, uint32_t *a, uint32_t *b, uint32_t *c, uint32_t *d) {
  *a = *b = *c = *d = 0;
  if (l == 1) { *c = is_hyperv ? 1u << 31 : 0; return; }
  if (!is_hyperv) return;
  if (l == 0x40000000) { *a = old_cpuid ? 0x40000002 : 0x4000000a; *b = 0x7263694d; *c = 0x666f736f; *d = 0x76482074; }
  if (l == 0x40000003) *a = (no_hc_msrs ? 0 : 1u << 5) | 1u << 2 | 1u << 1;
}
uint64_t hv_rdmsr(uint32_t r) { uint64_t *p = msrp(r); return p ? *p : 0; }
static int eoms;
static void host_deliver(void);
void hv_wrmsr(uint32_t r, uint64_t v) {
  uint64_t *p = msrp(r);
  if (nmsr_order < 16) msr_order[nmsr_order++] = (int)(r - 0x40000000);
  if (r == HV_MSR_EOM) { eoms++; host_deliver(); return; }
  /* the hypercall page enables only after a guest OS ID */
  if (r == HV_MSR_HYPERCALL && !msr[0]) v &= ~1ull;
  if (p) *p = v;
}
uint64_t hv_addr(const void *p) { return (uint64_t)(uintptr_t)p; }
/* what the guest posted and signalled */
static struct { uint32_t conn, type, len; uint8_t data[240]; } posted[64];
static int nposted, signals, busy_once;
static uint32_t signalled[64];
uint64_t hv_hcall(uint64_t control, uint64_t in, uint64_t out) {
  (void)out;
  if (!(msr[1] & 1)) return 2;          /* no hypercall page: an invalid hypercall code */
  if ((control & 0xffff) == HVCALL_POST_MESSAGE) {
    const uint32_t *w = (const uint32_t *)(uintptr_t)in;
    if (busy_once) { busy_once--; return HV_STATUS_INSUFFICIENT_BUFFERS; }
    if (w[3] > 240) return 5;
    if (nposted < 64) { posted[nposted].conn = w[0]; posted[nposted].type = w[2]; posted[nposted].len = w[3]; memcpy(posted[nposted].data, w + 4, w[3]); nposted++; }
    return 0;
  }
  if ((control & 0xffff) == HVCALL_SIGNAL_EVENT && (control & HVCALL_FAST)) { if (signals < 64) signalled[signals] = (uint32_t)in; signals++; return 0; }
  return 2;
}
/* the host's messages: the slot, then a queue behind it (TLFS: one in the
 * slot; the next once the guest has taken it and written EOM) */
static struct hv_message queue[64];
static int qhead, qtail;
static struct hv_message *slot(void) { return msr[0x83] & 1 ? (struct hv_message *)(uintptr_t)(msr[0x83] & ~0xfffull) + HV_MSG_SINT : 0; }
static void host_deliver(void) {
  struct hv_message *s = slot();
  if (!s || s->type || qhead == qtail) return;
  *s = queue[qhead++ % 64];
  if (qhead != qtail) s->flags |= 1;     /* more waiting */
}
static void host_send(uint32_t type, const void *payload, int len) {
  struct hv_message m;
  memset(&m, 0, sizeof m);
  m.type = type; m.size = (uint8_t)len; memcpy(m.payload, payload, len);
  queue[qtail++ % 64] = m;
  struct hv_message *s = slot();
  if (s && s->type) s->flags |= 1; else host_deliver();
}

static void reset(void) {
  hyperv_forget();
  memset(msr, 0, sizeof msr); nmsr_order = 0; nposted = signals = busy_once = 0; qhead = qtail = 0; eoms = 0;
  is_hyperv = 1; old_cpuid = no_hc_msrs = 0;
}

int main(void) {
  char m[100];
  printf("test-vmbus: c4pc's Hyper-V side against a played Hyper-V (W9.1: hyperv.c)\n");
  reset(); is_hyperv = 0;
  ok(hyperv_init() == 0 && !hyperv_on && nmsr_order == 0, "no hypervisor (CPUID 1's bit 31 clear): not Hyper-V, no MSR written");
  reset(); old_cpuid = 1;
  ok(hyperv_init() == -1 && strstr(hyperv_why, "too old") && nmsr_order == 0, "Hyper-V whose CPUID stops at 0x40000002: refused, said why, nothing written");
  reset(); no_hc_msrs = 1;
  ok(hyperv_init() == -1 && strstr(hyperv_why, "hypercall") && nmsr_order == 0, "Hyper-V without the hypercall MSRs: refused, said why");
  reset();
  ok(hyperv_init() == 1 && hyperv_on, "Hyper-V: found, set up");
  ok(nmsr_order >= 2 && msr_order[0] == 0 && msr_order[1] == 1, "... the guest OS ID written before the hypercall page");
  ok((msr[0] >> 63) == 1, "... the guest OS ID says an open-source OS (bit 63)");
  ok((msr[1] & 1) && !(msr[1] & 0xffe), "... the hypercall page enabled, page-aligned");
  ok((msr[0x83] & 1) && (msr[0x82] & 1) && !(msr[0x83] & 0xffe) && !(msr[0x82] & 0xffe) && msr[0x83] != msr[0x82],
     "... the SynIC's message and event pages: two pages, aligned, enabled");
  ok((msr[0x92] & 0xff) == HV_VECTOR && (msr[0x92] & (1u << 17)) && !(msr[0x92] & (1u << 16)), "... SINT2 at vector 241, auto-EOI, not masked");
  ok(msr[0x80] & 1, "... the SynIC on (SCONTROL)");
  { int was = nmsr_order;
    ok(was == 6 && hyperv_init() == 1 && nmsr_order == was, "... 6 MSRs written; asked again: the same answer, nothing written again"); }
  /* posting */
  for (int k = 0; k < 50; k++) m[k] = (char)(k * 7);
  ok(hyperv_post(4, 14, m, 50) == 0 && nposted == 1 && posted[0].conn == 4 && posted[0].type == 14 && posted[0].len == 50 && !memcmp(posted[0].data, m, 50),
     "a message posted (HvPostMessage): the host has it whole, its connection and type");
  busy_once = 3;
  ok(hyperv_post(4, 3, m, 0) == 0 && nposted == 2, "... the host's buffers full 3 times: tried again, and it went");
  ok(hyperv_post(4, 3, m, 241) != 0 && nposted == 2, "... 241 bytes (past the 240 a message holds): refused, nothing posted");
  ok(hyperv_signal(13) == 0 && signals == 1 && signalled[0] == 13, "a channel's doorbell (HvSignalEvent, fast): its connection");
  /* reading */
  ok(hyperv_msg() == 0, "nothing from the host: no message");
  host_send(15, "one", 3); host_send(1, "two", 3); host_send(4, "three", 5);
  const struct hv_message *h = hyperv_msg();
  ok(h && h->type == 15 && h->size == 3 && !memcmp(h->payload, "one", 3) && (h->flags & 1), "the host's 3 messages: the first in SINT2's slot, saying more wait");
  hyperv_msg_done();
  h = hyperv_msg();
  ok(eoms == 1 && h && h->type == 1 && !memcmp(h->payload, "two", 3), "... taken, EOM written: the second");
  hyperv_msg_done();
  h = hyperv_msg();
  ok(eoms == 2 && h && h->type == 4 && !(h->flags & 1), "... the third, the last (no more waiting)");
  hyperv_msg_done();
  ok(eoms == 2 && hyperv_msg() == 0, "... taken: no EOM (none waited), and the slot is empty");
  ok(hyperv_counts[0] == 2 && hyperv_counts[1] == 3 && hyperv_counts[2] == 1 && hyperv_counts[3] == 1, "the counts: 2 posted, 3 read, 1 refused, 1 signal");
  printf("test-vmbus: %d ok, %s\n", oks, fail ? "FAILED" : "passed");
  return fail ? 1 : 0;
}
