/* storvsc.c -- Hyper-V's synthetic SCSI controller (plan-hvweb W10.4,
 * ~/gate/plans/plan-hvweb-w10.md): the disks and DVD drive of a Generation
 * 2 VM, which has no IDE. Its VMBus channel (vmbus.c), and the vstor
 * protocol in the channel's packets: initialized (its version, the newest
 * the host takes, and its properties), then SCSI commands in SRBs, the
 * data by its pages (a GPA-direct packet) from a bounce buffer of ours.
 * From the published vstor protocol (Linux's storvsc_drv.c follows the
 * same). Polled, one command at a time, a lock around each.
 *
 * Disks are block devices (blkdev, c4pc.h: C4IX's filesystem, a machine's
 * disk); a DVD drive is read through storvsc_cd_rd, which pc.c makes a
 * drive of (cdrom_image). */
#include "../c4pc.h"
#include "hyperv.h"
#include "vmbus.h"
#include "../clib.h"     /* not <string.h>: a fortified one (Ubuntu gcc's _FORTIFY_SOURCE) calls __memcpy_chk, which the bare libc has not */

/* storvsc's class: ba6163d9-04a1-4d29-b605-72e2ffb1dc7f, as the wire has it */
static const u8 STORVSC_TYPE[16] = { 0xd9, 0x63, 0x61, 0xba, 0xa1, 0x04, 0x29, 0x4d, 0xb6, 0x05, 0x72, 0xe2, 0xff, 0xb1, 0xdc, 0x7f };

enum {
  RING_OUT = 16 * HV_PAGE, RING_IN = 16 * HV_PAGE,
  BOUNCE = 64 * 1024, MAXLUN = 16, MAXDEV = 8,
  /* vstor's operations */
  OP_COMPLETE_IO = 1, OP_EXECUTE_SRB = 3, OP_BEGIN_INIT = 7, OP_END_INIT = 8, OP_QUERY_VERSION = 9, OP_QUERY_PROPS = 10,
  REQUEST_COMPLETION = 1,
  /* a vstor packet: operation, flags, status, then the SRB (vmscsi_request, packed):
   * length 0, srb_status 2, scsi_status 3, port 4, path 5, target 6, lun 7,
   * cdb_length 8, sense_length 9, data_in 10, data_length 12, cdb/sense 16 (20 bytes),
   * Windows 8's extension 36: queue_tag 38, queue_action 39, srb_flags 40, timeout 44 */
  PKT = 64, SRB = 12, WIN8_EXT = 16,
  DATA_WRITE = 0, DATA_READ = 1, DATA_NONE = 2,
  SRB_SUCCESS = 1, SRB_OVERRUN = 0x12,
  /* SRB flags: queue action enabled, synchronous transfer off, and the data's way */
  F_QUEUE = 0x2, F_NOSYNC = 0x8, F_IN = 0x40, F_OUT = 0x80,
};

static u8 ring[RING_OUT + RING_IN] __attribute__((aligned(HV_PAGE)));
static u8 bounce[BOUNCE] __attribute__((aligned(HV_PAGE)));
static u8 pk[512];
static int ch = -1;
static u32 proto, delta, sense_len, max_xfer = BOUNCE;
static volatile int lk;
static uint64_t next_trans = 0x5000;

int storvsc_on;
const char *storvsc_why = "no Hyper-V synthetic SCSI controller";
unsigned long long storvsc_counts[4];   /* commands, failed, retried, bytes */

/* what it found: disks (as block devices) and DVD drives */
static blkdev disks[MAXDEV];
static int ndisk;
struct storvsc_cd { u8 target, lun; u32 blocks; char what[48]; };
static struct storvsc_cd cds[4];
static int ncd;

static void put16(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void put32(u8 *p, u32 v) { put16(p, v & 0xffff); put16(p + 2, v >> 16); }
static void put64(u8 *p, uint64_t v) { put32(p, (u32)v); put32(p + 4, (u32)(v >> 32)); }
static u32 get16(const u8 *p) { return p[0] | (u32)p[1] << 8; }
static u32 get32(const u8 *p) { return get16(p) | get16(p + 2) << 16; }
static uint64_t get64(const u8 *p) { return get32(p) | (uint64_t)get32(p + 4) << 32; }
static u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static void lock(void) { while (__atomic_exchange_n(&lk, 1, __ATOMIC_ACQUIRE)) {} }
static void unlock(void) { __atomic_store_n(&lk, 0, __ATOMIC_RELEASE); }

/* the packet P (its operation and what follows) sent, with BYTES of the bounce
 * buffer by their pages when BYTES; its completion into P within MS: 0, or -1 */
static int exec(u8 *p, u32 bytes, u32 ms) {
  u8 ex[16 + 8 * (BOUNCE / HV_PAGE + 1)];
  uint64_t trans = next_trans++, a = hv_addr(bounce);
  u32 len = PKT - delta, elen = 0;
  int r;
  if (bytes) {
    u32 pages = (bytes + HV_PAGE - 1) / HV_PAGE;
    put32(ex, 0); put32(ex + 4, 1);                      /* one range */
    put32(ex + 8, bytes); put32(ex + 12, 0);
    for (u32 k = 0; k < pages; k++) put64(ex + 16 + 8 * k, (a >> 12) + k);
    elen = 16 + 8 * pages;
  }
  r = bytes ? vmbus_send(ch, VMPKT_GPA_DIRECT, VMPKT_COMPLETION_REQUESTED, trans, ex, elen, p, len)
            : vmbus_send(ch, VMPKT_INBAND, VMPKT_COMPLETION_REQUESTED, trans, 0, 0, p, len);
  for (uint64_t t0 = hv_ms(); r == 1 && hv_ms() - t0 < ms; ) r = bytes ? vmbus_send(ch, VMPKT_GPA_DIRECT, VMPKT_COMPLETION_REQUESTED, trans, ex, elen, p, len)
                                                                       : vmbus_send(ch, VMPKT_INBAND, VMPKT_COMPLETION_REQUESTED, trans, 0, 0, p, len);
  if (r) return -1;
  uint64_t t0 = hv_ms();
  do {
    int n;
    while ((n = vmbus_recv(ch, pk, sizeof pk)) != 0) {
      if (n < 16) continue;
      u32 off = get16(pk + 2) * 8;
      /* a completion of ours (the host's own packets, a bus enumerated: let be) */
      if (get16(pk) != VMPKT_COMP || get64(pk + 8) != trans || off + 12 > (u32)n) continue;
      u32 got = (u32)n - off;
      memset(p, 0, PKT);
      memcpy(p, pk + off, got < PKT ? got : PKT);
      return 0;
    }
  } while (hv_ms() - t0 < ms);
  return -1;
}
/* a vstor operation of initialization (OP, then the version at 12 when VER):
 * 0 done, 1 refused (a status not 0: 0xc0000001 is no negative), -1 no answer */
static int vop(u32 op, u32 ver) {
  u8 p[PKT];
  memset(p, 0, sizeof p);
  put32(p, op); put32(p + 4, REQUEST_COMPLETION);
  if (ver) put16(p + 12, ver);
  if (exec(p, 0, 5000) || get32(p) != OP_COMPLETE_IO) return -1;
  if (op == OP_QUERY_PROPS && !get32(p + 8) && get32(p + 24)) max_xfer = get32(p + 24) < BOUNCE ? get32(p + 24) : BOUNCE;
  return get32(p + 8) ? 1 : 0;
}
/* SCSI command CDB (N bytes) to TARGET:LUN, BYTES of data each way by the
 * bounce buffer (WAY DATA_READ or DATA_WRITE, DATA_NONE with none): 0; else
 * its sense key (CHECK CONDITION's), or -1 another failure. *GOT: the bytes moved */
static int scsi(int target, int lun, const u8 *cdb, int n, u32 bytes, int way, u32 *got) {
  u8 p[PKT], *s = p + SRB;
  int tries = 0;
again:
  memset(p, 0, sizeof p);
  put32(p, OP_EXECUTE_SRB); put32(p + 4, REQUEST_COMPLETION);
  put16(s, PKT - SRB - delta);
  s[5] = 0; s[6] = (u8)target; s[7] = (u8)lun;
  s[8] = (u8)n; s[9] = (u8)sense_len; s[10] = (u8)way;
  put32(s + 12, bytes);
  memcpy(s + 16, cdb, n);
  if (!delta) { put32(s + 40, F_QUEUE | F_NOSYNC | (way == DATA_READ ? F_IN : way == DATA_WRITE ? F_OUT : 0)); put32(s + 44, 60); }
  storvsc_counts[0]++;
  if (exec(p, way == DATA_NONE ? 0 : bytes, 30000) || get32(p) != OP_COMPLETE_IO) { storvsc_counts[1]++; return -1; }
  u32 st = s[2] & 0x3f;
  if (got) *got = get32(s + 12);
  if ((st == SRB_SUCCESS || st == SRB_OVERRUN) && s[3] == 0) { storvsc_counts[3] += get32(s + 12); return 0; }
  storvsc_counts[1]++;
  if (s[3] == 2) {                                     /* CHECK CONDITION: its sense (when the host gave it) */
    int key = (s[2] & 0x80) ? (s[16 + 2] & 15) : 0;
    if (key == 6 && tries++ < 3) { storvsc_counts[2]++; goto again; }   /* UNIT ATTENTION: as asked again */
    return key ? key : -1;
  }
  return -1;
}

/* ---- block devices: a disk's sectors, 64 KB a command ---- */
static int disk_rw(blkdev *b, int write, u32 lba, u32 n, u8 *buf) {
  int target = (int)((uintptr_t)b->ctx >> 8), lun = (int)((uintptr_t)b->ctx & 0xff);
  if (lba >= b->sectors || n > b->sectors - lba) return -1;
  lock();
  while (n) {
    u32 k = n < max_xfer / 512 ? n : max_xfer / 512, got = 0;
    u8 cdb[10] = { (u8)(write ? 0x2A : 0x28), 0, (u8)(lba >> 24), (u8)(lba >> 16), (u8)(lba >> 8), (u8)lba, 0, (u8)(k >> 8), (u8)k, 0 };
    if (write) memcpy(bounce, buf, k * 512);
    if (scsi(target, lun, cdb, 10, k * 512, write ? DATA_WRITE : DATA_READ, &got) || got != k * 512) { unlock(); return -1; }
    if (!write) memcpy(buf, bounce, k * 512);
    if (write) b->io_wr += k * 512; else b->io_rd += k * 512;
    lba += k; n -= k; buf += k * 512;
  }
  unlock();
  return 0;
}
static int disk_flush(blkdev *b) {
  int target = (int)((uintptr_t)b->ctx >> 8), lun = (int)((uintptr_t)b->ctx & 0xff);
  u8 cdb[10] = { 0x35 };
  lock();
  int r = scsi(target, lun, cdb, 10, 0, DATA_NONE, 0);
  unlock();
  return r ? -1 : 0;
}
/* a DVD drive's 2048-byte blocks (cdrom_image's reader): 0, or -1 */
int storvsc_cd_rd(void *ctx, u32 lba, u32 n, u8 *buf) {
  struct storvsc_cd *c = ctx;
  lock();
  while (n) {
    u32 k = n < max_xfer / 2048 ? n : max_xfer / 2048, got = 0;
    u8 cdb[10] = { 0x28, 0, (u8)(lba >> 24), (u8)(lba >> 16), (u8)(lba >> 8), (u8)lba, 0, (u8)(k >> 8), (u8)k, 0 };
    if (scsi(c->target, c->lun, cdb, 10, k * 2048, DATA_READ, &got) || got != k * 2048) { unlock(); return -1; }
    memcpy(buf, bounce, k * 2048);
    lba += k; n -= k; buf += k * 2048;
  }
  unlock();
  return 0;
}

/* V in decimal at O: past it */
static char *num(char *o, u32 v) {
  char b[12]; int n = 0;
  do b[n++] = (char)('0' + v % 10); while (v /= 10);
  while (n) *o++ = b[--n];
  return o;
}
static char *str(char *o, const char *s) { while (*s) *o++ = *s++; return o; }
/* the INQUIRY's model, its spaces trimmed */
static char *model(char *o, const u8 *q) {
  int e = 32;
  while (e > 16 && (q[e - 1] == ' ' || !q[e - 1])) e--;
  for (int k = 16; k < e; k++) *o++ = q[k] >= ' ' && q[k] < 127 ? (char)q[k] : '?';
  return o;
}

/* ---- found: the controller initialized, its LUNs asked what they are ---- */
static int done;
/* 1 something found, 0 not Hyper-V or no controller, -1 failed (storvsc_why);
 * SAY a line for each, and for a failure on Hyper-V */
int storvsc_init(void (*say)(const char *)) {
  static const u32 versions[] = { 0x0602, 0x0600, 0x0501, 0x0402, 0x0200 };
  static char why[120];
  int r;
  if (done) return storvsc_on;
  done = 1;
  if ((r = vmbus_init()) <= 0) { if (r < 0) storvsc_why = vmbus_why; return 0; }
  if ((ch = vmbus_find(STORVSC_TYPE, 0)) < 0) { storvsc_why = "Hyper-V, but no synthetic SCSI controller offered"; return 0; }
  {
    u8 props[24];
    memset(props, 0, sizeof props);
    if (vmbus_open(ch, ring, RING_OUT, RING_IN, props, sizeof props)) { storvsc_why = "storvsc: its channel would not open"; goto failed; }
  }
  /* before a version is agreed, packets at their pre-Windows 8 size */
  delta = WIN8_EXT; sense_len = 0x12;
  if (vop(OP_BEGIN_INIT, 0) != 0) { storvsc_why = "storvsc: no answer to vstor's begin"; goto failed; }
  for (unsigned k = 0; k < sizeof versions / sizeof versions[0] && !proto; k++) {
    r = vop(OP_QUERY_VERSION, versions[k]);
    if (r < 0) { storvsc_why = "storvsc: no answer to vstor's version"; goto failed; }   /* 1: refused, the next tried */
    if (r == 0) proto = versions[k];
  }
  if (!proto) { storvsc_why = "storvsc: the host took none of vstor 2.0-6.2"; goto failed; }
  if (proto >= 0x0501) { delta = 0; sense_len = 0x14; }
  if (vop(OP_QUERY_PROPS, 0) != 0) { storvsc_why = "storvsc: its properties were refused"; goto failed; }
  if (vop(OP_END_INIT, 0) != 0) { storvsc_why = "storvsc: vstor's end refused"; goto failed; }
  storvsc_on = 1;
  /* the LUNs (Hyper-V's locations), target 0: what each is, how big */
  for (int lun = 0; lun < MAXLUN; lun++) {
    u8 inq[6] = { 0x12, 0, 0, 0, 36, 0 }, cap[10] = { 0x25 }, tur[6] = { 0 };
    u8 q[36];
    u32 got = 0;
    memset(bounce, 0, 36);
    if (scsi(0, lun, inq, 6, 36, DATA_READ, &got) || got < 5) continue;
    memcpy(q, bounce, 36);
    if (q[0] >> 5) continue;                             /* no device at this LUN */
    int type = q[0] & 31;
    if (type != 0 && type != 5) continue;
    scsi(0, lun, tur, 6, 0, DATA_NONE, 0);               /* a unit attention taken */
    memset(bounce, 0, 8);
    int cr = scsi(0, lun, cap, 10, 8, DATA_READ, &got);
    u32 last = be32(bounce), bl = be32(bounce + 4);
    char line[160], *o = line;
    o = str(o, "c4pc: storvsc LUN "); o = num(o, (u32)lun); o = str(o, ": ");
    if (type == 0) {
      if (cr || bl != 512 || last == 0xffffffffu || ndisk >= MAXDEV) {
        o = str(o, "a disk not used (");
        o = str(o, cr ? "its capacity not given" : bl != 512 ? "its sectors not 512 bytes" : last == 0xffffffffu ? "past 2 TB" : "too many");
        o = str(o, ")\n"); *o = 0;
        if (say) say(line);
        continue;
      }
      blkdev *b = &disks[ndisk++];
      memset(b, 0, sizeof *b);
      b->sectors = last + 1; b->rw = disk_rw; b->flush = disk_flush;
      b->most = max_xfer / 512;   /* 64 KB a command: no BLK_F_RUN (dev.c), the kernel's at 128 KB */
      b->ctx = (void *)(uintptr_t)lun;
      char *w = b->what;
      w = str(w, "Hyper-V SCSI LUN "); w = num(w, (u32)lun); w = str(w, ", ");
      { char m[20], *e = model(m, q); *e = 0; size_t l = strlen(m); if (l > 18) l = 18; memcpy(w, m, l); w += l; }
      *w = 0;
      o = str(o, "a disk, "); o = num(o, b->sectors / 2048); o = str(o, " MB\n");
    } else {
      if (ncd >= 4) continue;
      struct storvsc_cd *c = &cds[ncd++];
      c->target = 0; c->lun = (u8)lun;
      c->blocks = cr || bl != 2048 ? 0 : last + 1;
      char *w = c->what;
      w = str(w, "Hyper-V's DVD, LUN "); w = num(w, (u32)lun);
      *w = 0;
      o = str(o, "a DVD drive, ");
      if (c->blocks) { o = num(o, c->blocks / 512); o = str(o, " MB on it\n"); }
      else o = str(o, "no disc\n");
    }
    *o = 0;
    if (say) say(line);
  }
  {
    char *o = why;
    o = str(o, "Hyper-V's synthetic SCSI controller (storvsc), vstor ");
    o = num(o, proto >> 8); *o++ = '.'; o = num(o, proto & 0xff);
    o = str(o, ", "); o = num(o, (u32)ndisk); o = str(o, ndisk == 1 ? " disk, " : " disks, ");
    o = num(o, (u32)ncd); o = str(o, ncd == 1 ? " DVD drive" : " DVD drives");
    *o = 0;
    storvsc_why = why;
  }
  return 1;
failed:
  if (say) { say("c4pc: "); say(storvsc_why); say("\n"); }
  return -1;
}
/* the disks found, as block devices into BLKS[*N] on (at most MAX) */
void storvsc_disks(blkdev **blks, int *n, int max) {
  for (int k = 0; k < ndisk && *n < max; k++) blks[(*n)++] = &disks[k];
}
/* the DVD drives found: how many; the Kth's reader context, blocks and name */
int storvsc_ncd(void) { return ncd; }
void *storvsc_cd(int k, u32 *blocks, const char **what) { *blocks = cds[k].blocks; *what = cds[k].what; return &cds[k]; }
#ifdef HV_PLAYED
void storvsc_forget(void) {
  done = storvsc_on = 0; ch = -1; proto = delta = sense_len = 0; max_xfer = BOUNCE; ndisk = ncd = 0;
  memset(storvsc_counts, 0, sizeof storvsc_counts);
  storvsc_why = "no Hyper-V synthetic SCSI controller";
}
#endif
