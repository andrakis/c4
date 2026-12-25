/* vmbus.h -- Hyper-V's VMBus, the guest's side (plan-hvweb W9.2): contact
 * with the host and its version, the channels it offers, GPADLs (pages of
 * ours the host may use), a channel opened and its two rings. On
 * hyperv.c; netvsc.c stands on it. From the published VMBus protocol. */
#ifndef C4PC_VMBUS_H
#define C4PC_VMBUS_H
#include <stdint.h>

enum {
  VMBUS_MAXCHAN = 32,
  /* channel messages (VMBUS_CHANNEL_MESSAGE_TYPE) */
  CM_OFFER = 1, CM_RESCIND = 2, CM_REQUESTOFFERS = 3, CM_ALLOFFERS = 4, CM_OPEN = 5, CM_OPENRESULT = 6,
  CM_CLOSE = 7, CM_GPADL_HEADER = 8, CM_GPADL_BODY = 9, CM_GPADL_CREATED = 10, CM_GPADL_TEARDOWN = 11,
  CM_GPADL_TORNDOWN = 12, CM_INITIATE = 14, CM_VERSION = 15, CM_UNLOAD = 16, CM_UNLOAD_RESPONSE = 17,
  /* ring packets (VMBUS_PACKET_TYPE) */
  VMPKT_INBAND = 6, VMPKT_XFER_PAGES = 7, VMPKT_GPA_DIRECT = 9, VMPKT_COMP = 11,
  VMPKT_COMPLETION_REQUESTED = 1,
};

/* a ring packet's descriptor (8-byte units: its header, its whole length) */
struct vmpkt {
  uint16_t type, offset8, len8, flags;
  uint64_t trans;
};

struct vmbus_chan {
  uint8_t type[16], inst[16];          /* the device class and this one */
  uint32_t relid, conn;                /* its id, and its doorbell's connection */
  uint8_t monitor, dedicated;
  uint8_t gone, open;
  uint8_t *out, *in;                   /* the rings' 4 KB headers (data after each) */
  uint32_t out_size, in_size;          /* each ring's data, bytes */
  uint32_t gpadl;
};
extern struct vmbus_chan vmbus_chans[VMBUS_MAXCHAN];
extern int vmbus_nchan;
extern uint32_t vmbus_version;         /* as agreed: major << 16 | minor */
extern const char *vmbus_why;
extern unsigned long long vmbus_counts[6];   /* sent, received, signals, ring full, bad packets, messages */

/* VMBus up: Hyper-V (hyperv.c), contact, every offer in: 1; 0 not Hyper-V;
 * -1 failed (*vmbus_why) */
int vmbus_init(void);
/* the NTH channel of class GUID TYPE (16 bytes, as the wire has it), or -1 */
int vmbus_find(const uint8_t *type, int nth);
/* BYTES at BUF (page-aligned, whole pages) as a GPADL of channel CH: its handle, or 0 */
uint32_t vmbus_gpadl(int ch, const void *buf, uint32_t bytes);
/* channel CH opened over RING (page-aligned: OUT bytes the guest writes, then
 * IN the host writes, each a 4 KB header and its data), with USER's bytes
 * (up to 120) for the device: 0, else -1 */
int vmbus_open(int ch, void *ring, uint32_t out, uint32_t in, const void *user, int ulen);
/* a packet sent on CH: TYPE and FLAGS, TRANS, then EXTRA (part of the header:
 * a GPA-direct packet's ranges), then DATA: 0, 1 no room now, -1 too big */
int vmbus_send(int ch, uint16_t type, uint16_t flags, uint64_t trans, const void *extra, uint32_t elen, const void *data, uint32_t dlen);
/* the next packet the host wrote on CH into BUF (MAX): its bytes (from its
 * descriptor), 0 none waiting, -1 one too big (skipped) */
int vmbus_recv(int ch, void *buf, uint32_t max);
/* messages the host sent meanwhile (offers, rescinds): taken now */
void vmbus_poll(void);

/* the clock waits are counted in (hyperv.c: the PC's; the played one's) */
uint64_t hv_ms(void);
#ifdef HV_PLAYED
void vmbus_forget(void);
#endif

#endif
