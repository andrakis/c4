/* hyperv.c -- c4pc as a guest of Microsoft's Hyper-V (plan-hvweb W9,
 * hyperv.h): found by CPUID, the guest OS ID and the hypercall page, the
 * synthetic interrupt controller (SynIC) with a message page polled as the
 * cards are polled, HvPostMessage and HvSignalEvent. From the published
 * Hypervisor Top Level Functional Specification. */
#include "hyperv.h"
#include "../clib.h"     /* not <string.h>: a fortified one (Ubuntu gcc's _FORTIFY_SOURCE) calls __memcpy_chk, which the bare libc has not */

const char *hyperv_why = "";
int hyperv_on;
unsigned long long hyperv_counts[4];

/* the pages the hypervisor is given: the hypercall page (it fills it), the
 * message and event pages (SIMP, SIEFP), and a page for a hypercall's input */
static uint8_t hc_page[HV_PAGE] __attribute__((aligned(HV_PAGE)));
static uint8_t msg_page[HV_PAGE] __attribute__((aligned(HV_PAGE)));
static uint8_t evt_page[HV_PAGE] __attribute__((aligned(HV_PAGE)));
static uint8_t in_page[HV_PAGE] __attribute__((aligned(HV_PAGE)));

#ifndef HV_PLAYED
/* ---- the bare PC's: the CPU itself ---- */
void hv_cpuid(uint32_t l, uint32_t *a, uint32_t *b, uint32_t *c, uint32_t *d) {
  __asm__ volatile("cpuid" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d) : "a"(l), "c"(0));
}
uint64_t hv_rdmsr(uint32_t r) { uint32_t lo, hi; __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(r)); return (uint64_t)hi << 32 | lo; }
void hv_wrmsr(uint32_t r, uint64_t v) { __asm__ volatile("wrmsr" : : "c"(r), "a"((uint32_t)v), "d"((uint32_t)(v >> 32)) : "memory"); }
uint64_t hv_addr(const void *p) { return (uint64_t)(uintptr_t)p; }
/* the PC's millisecond clock (pc.c), for VMBus's waits */
uint64_t hv_ms(void) { extern long long plat_now_ms(void); return (uint64_t)plat_now_ms(); }
/* a hypercall: a call into the page the hypervisor filled (TLFS 3.6): 64-bit
 * RCX the control, RDX the input (its address, or its value when fast), R8 the
 * output's address, RAX the result; 32-bit EDX:EAX, EBX:ECX and EDI:ESI, the
 * result in EDX:EAX */
uint64_t hv_hcall(uint64_t control, uint64_t in, uint64_t out) {
  void *pg = hc_page;
#ifdef __x86_64__
  uint64_t st;
  register uint64_t r8 __asm__("r8") = out;
  __asm__ volatile("call *%[pg]" : "=a"(st), "+c"(control), "+d"(in), "+r"(r8) : [pg] "r"(pg) : "memory", "cc", "r9", "r10", "r11");
  return st;
#else
  uint32_t lo, hi, ilo = (uint32_t)in, olo = (uint32_t)out;
  __asm__ volatile("call *%[pg]"
                   : "=a"(lo), "=d"(hi), "+c"(ilo), "+S"(olo)
                   : "a"((uint32_t)control), "d"((uint32_t)(control >> 32)), "b"((uint32_t)(in >> 32)),
                     "D"((uint32_t)(out >> 32)), [pg] "m"(pg)
                   : "memory", "cc");
  return (uint64_t)hi << 32 | lo;
#endif
}
#endif

static int done, result;
#ifdef HV_PLAYED
/* the played hypervisor's tests start again (test-vmbus.c) */
void hyperv_forget(void) { done = result = hyperv_on = 0; hyperv_why = ""; }
#endif
int hyperv_init(void) {
  uint32_t a, b, c, d;
  if (done) return result;
  done = 1;
  /* "Microsoft Hv" at 0x40000000, and leaves past 0x40000005 */
  hv_cpuid(1, &a, &b, &c, &d);
  if (!(c & (1u << 31))) return result = 0;            /* no hypervisor at all */
  hv_cpuid(0x40000000, &a, &b, &c, &d);
  if (b != 0x7263694d || c != 0x666f736f || d != 0x76482074) return result = 0;   /* "Micr" "osof" "t Hv" */
  if (a < 0x40000005) { hyperv_why = "Hyper-V, but too old (its CPUID stops short)"; return result = -1; }
  hv_cpuid(0x40000003, &a, &b, &c, &d);
  /* the partition's privileges: 2 the SynIC's MSRs, 5 the hypercall MSRs */
  if (!(a & (1u << 5))) { hyperv_why = "Hyper-V, but no hypercall MSRs"; return result = -1; }
  if (!(a & (1u << 2))) { hyperv_why = "Hyper-V, but no SynIC"; return result = -1; }
  /* the guest OS ID first (the hypercall page stays off without one): an
   * open-source OS (bit 63), its own number */
  hv_wrmsr(HV_MSR_GUEST_OS_ID, 0x8000c4c400000001ull);
  hv_wrmsr(HV_MSR_HYPERCALL, (hv_addr(hc_page) & ~0xfffull) | 1);
  if (!(hv_rdmsr(HV_MSR_HYPERCALL) & 1)) { hyperv_why = "Hyper-V, but it refused the hypercall page"; return result = -1; }
  /* the SynIC: its message and event pages, SINT2 at its vector with auto-EOI, on */
  memset(msg_page, 0, sizeof msg_page);
  memset(evt_page, 0, sizeof evt_page);
  hv_wrmsr(HV_MSR_SIMP, (hv_addr(msg_page) & ~0xfffull) | 1);
  hv_wrmsr(HV_MSR_SIEFP, (hv_addr(evt_page) & ~0xfffull) | 1);
  hv_wrmsr(HV_MSR_SINT0 + HV_MSG_SINT, HV_VECTOR | 1u << 17);     /* unmasked, auto-EOI */
  hv_wrmsr(HV_MSR_SCONTROL, hv_rdmsr(HV_MSR_SCONTROL) | 1);
  hyperv_on = 1;
  return result = 1;
}

uint64_t hyperv_post(uint32_t conn, uint32_t type, const void *payload, uint32_t len) {
  /* HV_INPUT_POST_MESSAGE: the connection, a reserved word, the type, the size, the payload */
  uint32_t *w = (uint32_t *)in_page;
  uint64_t st = 0;
  if (!hyperv_on || len > HV_MSG_PAYLOAD) { hyperv_counts[2]++; return 5; }   /* HV_STATUS_INVALID_PARAMETER */
  w[0] = conn; w[1] = 0; w[2] = type; w[3] = len;
  memcpy(in_page + 16, payload, len);
  /* the host's buffers full: a few tries (it frees them as it reads) */
  for (int k = 0; k < 100; k++) {
    st = hv_hcall(HVCALL_POST_MESSAGE, hv_addr(in_page), 0) & 0xffff;
    if (st != HV_STATUS_INSUFFICIENT_BUFFERS) break;
  }
  if (st) hyperv_counts[2]++; else hyperv_counts[0]++;
  return st;
}

uint64_t hyperv_signal(uint32_t conn) {
  hyperv_counts[3]++;
  return hv_hcall(HVCALL_SIGNAL_EVENT | HVCALL_FAST, conn, 0) & 0xffff;
}

const struct hv_message *hyperv_msg(void) {
  volatile struct hv_message *m = (volatile struct hv_message *)msg_page + HV_MSG_SINT;
  if (!hyperv_on || !m->type) return 0;
  __atomic_thread_fence(__ATOMIC_ACQUIRE);
  return (const struct hv_message *)m;
}
void hyperv_msg_done(void) {
  volatile struct hv_message *m = (volatile struct hv_message *)msg_page + HV_MSG_SINT;
  int more = m->flags & 1;
  hyperv_counts[1]++;
  __atomic_thread_fence(__ATOMIC_RELEASE);
  m->type = 0;
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  /* another was waiting: the hypervisor puts it in the slot once told (TLFS 11.9) */
  if (more) hv_wrmsr(HV_MSR_EOM, 0);
}
