/* hvor1k.h -- Linux on OpenRISC 1000 inside c4pc (pc/hvor1k.c): c4or1k's
 * emulator (src/c4or1k), the machine jor1k's kernel and files boot on, run
 * in slices as hv.c runs its c4 machines (plan B,
 * ~/gate/plans/plan-or1k-c4pc.md). One at a time for now: c4or1k's state
 * is its files' globals (B8 is several). */
#ifndef C4PC_HVOR1K_H
#define C4PC_HVOR1K_H

typedef struct or1kg_cfg {
  u32 mb;                              /* its memory: a power of two, 32 to 256 */
  const u8 *kernel; u32 kernel_len;    /* vmlinux.bin, unpacked */
  const u8 *idx; u32 idx_len;          /* the 9p root's index (mkbootfs.js) */
  const u8 *blob; u32 blob_len;        /* ... and its files, in memory; or 0, and blob_read: */
  int (*blob_read)(void *ctx, u32 off, u32 n, u8 *dst);   /* N bytes at OFF of a packed set's blob: 0, or -1 */
  void (*out)(void *ctx, int c);       /* UART 0's bytes, the console */
  void (*log)(void *ctx, const char *s);   /* what c4or1k itself says (bootfs, devices it lacks) */
  void *ctx;
  struct netport *net;                 /* its ethoc on c4pc's switch (net_attach_id), its MAC mac; */
  u8 mac[6];                           /* 0: c4or1k's own LAN peer (10.0.0.1), as --or1k alone has */
  u32 blk_sectors;                     /* its disk (virtio-blk, /dev/vda: its /home), 0 none; */
  int (*blk_rw)(void *ctx, int write, u32 lba, u32 n, u8 *buf);   /* ... N sectors at LBA (write 2: flush): 0, or -1 */
} or1kg_cfg;

int or1kg_boot(const or1kg_cfg *c);    /* 0, or -1 (said through log) */
/* Runs about ms of the guest: STOP_BUDGET (more to do), STOP_SLEEP (it
 * dozes: nothing to do before *wake_ms on plat_now_ms's clock, unless a
 * key comes), STOP_HALT (it stopped: a fault, or exit) */
int or1kg_slice(int ms, i64 *wake_ms);
void or1kg_key(int c);                 /* a byte typed to its console */
void or1kg_scancode(int code);         /* a key at its keyboard: a Linux key code, | 0x80 released */
const u8 *or1kg_fb(int *w, int *h);    /* its framebuffer (RGB565, big-endian), or 0 */
void or1kg_stop(void);                 /* frees all it had; or1kg_boot may start another */
int or1kg_on(void);                    /* one is booted */
uint64_t or1kg_instructions(void);
int or1kg_net_waiting(void);           /* a frame for it waits on the switch */
i64 or1kg_idle_ms(void);               /* its naps all told */
/* it was paused MS ms: its clock goes on from where it stopped (any
 * processor; its slice takes it in at its start) */
void or1kg_paused_ms(i64 ms);

#endif
