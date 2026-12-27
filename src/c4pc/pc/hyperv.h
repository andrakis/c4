/* hyperv.h -- c4pc as a guest of Microsoft's Hyper-V (plan-hvweb W9,
 * ~/gate/plans/plan-hvweb-w9.md): the hypervisor found, its hypercall page,
 * the synthetic interrupt controller's message page, the two hypercalls
 * VMBus needs. vmbus.c and netvsc.c stand on it.
 *
 * Everything that touches the CPU goes through hv_cpuid, hv_rdmsr, hv_wrmsr
 * and hv_hcall: the bare PC's own (hyperv.c), or, built with HV_PLAYED on
 * Linux, a played hypervisor's (src/c4pc/tests/test-vmbus.c). Addresses given to
 * the hypervisor are the pages' own (identity-mapped, below 4 GB, as
 * tulip.c's rings are). */
#ifndef C4PC_HYPERV_H
#define C4PC_HYPERV_H
#include <stdint.h>

enum {
  HV_PAGE = 4096,
  HV_MSG_SINT = 2,                     /* VMBus's: its messages' slot and interrupt */
  HV_VECTOR = 241,                     /* SINT2's vector: a stub that returns (auto-EOI) */
  HV_MSG_PAYLOAD = 240,
  /* hypercalls */
  HVCALL_POST_MESSAGE = 0x5c, HVCALL_SIGNAL_EVENT = 0x5d, HVCALL_FAST = 1 << 16,
  HV_STATUS_INSUFFICIENT_BUFFERS = 0x13,
  /* MSRs */
  HV_MSR_GUEST_OS_ID = 0x40000000, HV_MSR_HYPERCALL = 0x40000001,
  HV_MSR_SCONTROL = 0x40000080, HV_MSR_SIEFP = 0x40000082, HV_MSR_SIMP = 0x40000083, HV_MSR_EOM = 0x40000084,
  HV_MSR_SINT0 = 0x40000090,
};

/* one slot of the message page (TLFS: HV_MESSAGE): 256 bytes */
struct hv_message {
  uint32_t type;                       /* 0: none */
  uint8_t size;                        /* the payload's bytes */
  uint8_t flags;                       /* 1: more are waiting (write EOM once this one is taken) */
  uint16_t reserved;
  uint64_t port;
  uint8_t payload[HV_MSG_PAYLOAD];
};

/* the CPU's, or the played hypervisor's (HV_PLAYED) */
void hv_cpuid(uint32_t leaf, uint32_t *a, uint32_t *b, uint32_t *c, uint32_t *d);
uint64_t hv_rdmsr(uint32_t msr);
void hv_wrmsr(uint32_t msr, uint64_t v);
uint64_t hv_hcall(uint64_t control, uint64_t in, uint64_t out);   /* through the hypercall page */
uint64_t hv_addr(const void *p);                                   /* a page's address for the hypervisor */

/* Hyper-V there, its hypercall page and SynIC set up (on CPU 0): 1; 0 not
 * Hyper-V; -1 there but not usable (*hyperv_why says why). Once. */
int hyperv_init(void);
extern const char *hyperv_why;
extern int hyperv_on;                  /* hyperv_init said 1 */
/* a message to the host on connection CONN (HvPostMessage): 0, else Hyper-V's status */
uint64_t hyperv_post(uint32_t conn, uint32_t type, const void *payload, uint32_t len);
/* connection CONN's doorbell (HvSignalEvent, fast): 0, else the status */
uint64_t hyperv_signal(uint32_t conn);
/* VMBus's message waiting in SINT2's slot, or 0; hyperv_msg_done once it is taken */
const struct hv_message *hyperv_msg(void);
void hyperv_msg_done(void);
/* the counts (INFO, the card line): messages posted and read, posts refused, signals */
extern unsigned long long hyperv_counts[4];
#ifdef HV_PLAYED
void hyperv_forget(void);
#endif

#endif
