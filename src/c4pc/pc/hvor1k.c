/* hvor1k.c -- Linux on OpenRISC 1000 as a guest of c4pc (plan B,
 * ~/gate/plans/plan-or1k-c4pc.md): c4or1k's emulator (src/c4or1k), the
 * machine jor1k's kernel and files boot on, compiled into the kernel
 * (the Makefile's .c4pc/or1k32.o, .c4pc/or1k64.o) and run in slices.
 *
 * c4or1k is plain C with no C library under it here: its objects are
 * compiled with pc/or1kshim.h forced in, then objcopy --prefix-symbols=or1k_
 * renames every symbol they define and every one they call. So its
 * cpu_run_batch is or1k_cpu_run_batch here, and its malloc is the
 * or1k_malloc below: this file is what it links against.
 *
 * The clock. c4or1k's native main loop counts the tick timer (TTCR) one
 * per instruction, so Linux's time runs at the emulator's speed. Here it
 * is the real clock, as jor1k's own: the timer counts at 20 MHz of real
 * time (jor1k's ticksperms, 20000). Every 64 batches of 64 instructions the
 * clock is read and what the timer is owed is spread over the next 64; a
 * guest that spins on the timer (udelay) spins until real time has passed.
 * When Linux dozes (PMR: arch_cpu_idle) with no interrupt pending, the
 * slice ends STOP_SLEEP until the timer's next tick is due.
 */
#include "../c4pc.h"
#include "../clib.h"
#include "hvor1k.h"
#include <stdarg.h>

/* ---- c4or1k's own, as objcopy named them ---- */
extern void or1k_mem_init_mb(int mb);
extern int or1k_ram_size;
extern void or1k_cpu_reset(void);
extern void or1k_uart_reset(void);
extern void or1k_con_init(void);
extern void or1k_eth_reset(void);
extern void or1k_net_reset(void);
extern void or1k_net_poll(void);
extern void or1k_virtio_reset(void);
extern void or1k_virtio9p_init(void);
extern void or1k_bootfs_init(char *idx_path, char *blob_path);
extern int or1k_load_kernel(char *path);
extern void or1k_patch_kernel(int length, int mb);
extern int32_t or1k_pc, or1k_nextpc, or1k_TTMR, or1k_TTCR, or1k_PICMR, or1k_PICSR;
extern int or1k_SR_IEE, or1k_SR_TEE, or1k_cpu_dozed;
extern void or1k_cpu_tick_check(int clockspeed);
extern int or1k_cpu_run_batch(int32_t halt_pc, int max_batch, int *ran);
extern void or1k_uart_receive_char(int c);
extern void or1k_mmio_reset(void);
extern void or1k_kbd_put(int code);
extern int or1k_fb_addr, or1k_fb_set;
extern char *or1k_ram;
extern void or1k_peer_net_reset(void);
extern void or1k_peer_net_poll(void);
extern void or1k_peer_net_tx(char *f, int len);
extern void or1k_eth_rx(char *f, int len);
extern int or1k_eth_rx_ready(void);
extern void or1k_eth_poll(void);
extern int32_t or1k_e_MAC_ADDR0, or1k_e_MAC_ADDR1;
extern int or1k_eth_mac[6];

enum { HZ_KHZ = 20000 };               /* the tick timer's rate: 20 MHz, jor1k's */
enum { NAP_MAX_MS = 100 };

static or1kg_cfg cfg;
static int booted, halted;
static c4_jmp_buf on_exit;
static int in_guest;                   /* exit() may jump: we are inside a slice or the boot */
static uint64_t ninstr;
static double clk0_us;                 /* the guest's time 0 */
static int paused_ms;                  /* ms paused, not yet taken into clk0_us (hv.c's resume; 32 bits: the bare build's atomics) */
static uint64_t given;                      /* timer counts given so far */
static int adv;                        /* ... per batch, till the clock is read again */
static i64 idle_ms;

/* ---- its memory: every block kept on a list, so that or1kg_stop frees it all ---- */
typedef struct blk { struct blk *next, *prev; uint64_t pad; } blk;
static blk blocks = { &blocks, &blocks, 0 };
void *or1k_malloc(size_t n) {
  blk *b = malloc(sizeof *b + n);
  if (!b) { if (cfg.log) cfg.log(cfg.ctx, "or1k: out of memory\n"); return 0; }
  b->next = blocks.next; b->prev = &blocks; blocks.next->prev = b; blocks.next = b;
  return b + 1;
}
void or1k_free(void *p) {
  if (!p) return;
  blk *b = (blk *)p - 1;
  b->prev->next = b->next; b->next->prev = b->prev;
  free(b);
}
static void free_all(void) { while (blocks.next != &blocks) or1k_free(blocks.next + 1); }
void *or1k_memcpy(void *d, const void *s, size_t n) { return memcpy(d, s, n); }
void *or1k_memmove(void *d, const void *s, size_t n) { return memmove(d, s, n); }
void *or1k_memset(void *d, int c, size_t n) { return memset(d, c, n); }
int or1k_memcmp(const void *a, const void *b, size_t n) { return memcmp(a, b, n); }

/* ---- its console and its messages ---- */
int or1k_putchar(int c) { if (cfg.out) cfg.out(cfg.ctx, c & 255); return c & 255; }
static void put_num(char *o, int *k, int max, u32 v, int base, int neg, int width, int zero) {
  char t[24]; int n = 0;
  do t[n++] = "0123456789abcdef"[v % (u32)base]; while ((v /= (u32)base) && n < 23);
  if (neg) t[n++] = '-';
  while (n < width && *k < max) { o[(*k)++] = zero ? '0' : ' '; width--; }
  while (n && *k < max) o[(*k)++] = t[--n];
}
int or1k_printf(const char *f, ...) {
  char o[256]; int k = 0, max = (int)sizeof o - 1;
  va_list ap; va_start(ap, f);
  for (; *f && k < max; f++) {
    if (*f != '%') { o[k++] = *f; continue; }
    f++;
    int zero = 0, width = 0;
    if (*f == '0') { zero = 1; f++; }
    while (*f >= '0' && *f <= '9') width = width * 10 + (*f++ - '0');
    while (*f == 'l') f++;
    switch (*f) {
    case 'd': { int v = va_arg(ap, int); put_num(o, &k, max, v < 0 ? (u32)-(i64)v : (u32)v, 10, v < 0, width, zero); break; }
    case 'u': put_num(o, &k, max, va_arg(ap, unsigned), 10, 0, width, zero); break;
    case 'x': put_num(o, &k, max, va_arg(ap, unsigned), 16, 0, width, zero); break;
    case 'c': o[k++] = (char)va_arg(ap, int); break;
    case 's': { const char *s = va_arg(ap, const char *); while (s && *s && k < max) o[k++] = *s++; break; }
    case 0: f--; break;
    default: o[k++] = *f;
    }
  }
  va_end(ap);
  o[k] = 0;
  if (cfg.log) cfg.log(cfg.ctx, o);
  return k;
}

/* ---- a packed set's file (mkbootfs.js --packed; bootfs.c, built with
 * BOOTFS_PACKED, asks the first time Linux reads it): its gzip member read
 * from the blob, in memory or a range at a time (cfg.blob_read: the CD, a
 * disk), and inflated (inflate.c) ---- */
int or1k_bootfs_unpack(int off, int packed, char *dst, int size) {
  if (packed < 18 || off < 0) return -1;
  if (cfg.blob) {
    if ((u32)off > cfg.blob_len || (u32)packed > cfg.blob_len - (u32)off) return -1;
    return gz_inflate(cfg.blob + off, (u32)packed, (u8 *)dst, (u32)size);
  }
  if (!cfg.blob_read) return -1;
  u8 *z = malloc((size_t)packed);
  if (!z) return -1;
  int r = cfg.blob_read(cfg.ctx, (u32)off, (u32)packed, z) ? -1 : gz_inflate(z, (u32)packed, (u8 *)dst, (u32)size);
  free(z);
  return r;
}
static u8 *kernel_unpacked;            /* a gzipped kernel (vmlinux.gz), inflated for load_kernel */

/* ---- its files: the kernel and the 9p root's two, from memory ---- */
static const char *const FILES[3] = { "/or1k/kernel", "/or1k/idx", "/or1k/blob" };
static u32 fpos[3]; static int fopen_[3];
static void file_of(int i, const u8 **p, u32 *n) {
  if (i == 0 && kernel_unpacked) { *p = kernel_unpacked; gz_size(cfg.kernel, cfg.kernel_len, n); }
  else if (i == 0) { *p = cfg.kernel; *n = cfg.kernel_len; }
  else if (i == 1) { *p = cfg.idx; *n = cfg.idx_len; }
  else { *p = cfg.blob; *n = cfg.blob_len; }
}
int or1k_open(const char *path, int flags, ...) {
  (void)flags;
  for (int i = 0; i < 3; i++) if (!strcmp(path, FILES[i])) { fpos[i] = 0; fopen_[i] = 1; return 3 + i; }
  return -1;                           /* /dev/stdin among them: the console comes through or1kg_key */
}
int or1k_read(int fd, void *buf, size_t n) {
  int i = fd - 3;
  if (i < 0 || i > 2 || !fopen_[i]) return -1;
  const u8 *p; u32 len; file_of(i, &p, &len);
  u32 left = len - fpos[i]; if (n > left) n = left;
  memcpy(buf, p + fpos[i], n); fpos[i] += (u32)n;
  return (int)n;
}
int or1k_close(int fd) { int i = fd - 3; if (i >= 0 && i <= 2) fopen_[i] = 0; return 0; }
void or1k_exit(int status) {
  (void)status;
  halted = 1;
  if (in_guest) c4_longjmp(on_exit, 1);
  for (;;) ;
}
long or1k_hv_time_ms(void) { return (long)plat_now_ms(); }
static long cyc;
long or1k_hv_cycles(void) { return cyc += 10000; }

/* ---- its network: ethoc's frames onto c4pc's switch (cfg.net), or
 * c4or1k's own LAN peer (net.c, peer_net_*) where it has none ---- */
static u8 rxf[1536];
void or1k_net_reset(void) { or1k_peer_net_reset(); }
void or1k_net_tx(char *f, int len) {
  if (cfg.net) net_port_send(cfg.net, (const u8 *)f, (u32)len);
  else or1k_peer_net_tx(f, len);
}
/* between batches: what the switch has for it (a few frames a batch, while
 * its ring has room: the rest wait in the port's queue), and the IRQ line */
void or1k_net_poll(void) {
  if (!cfg.net) { or1k_peer_net_poll(); return; }
  for (int k = 0; k < 4 && net_port_waiting(cfg.net) && or1k_eth_rx_ready(); k++) {
    u32 n = net_port_recv(cfg.net, rxf, sizeof rxf);
    if (n) or1k_eth_rx((char *)rxf, (int)n);
  }
  or1k_eth_poll();
}
/* ---- its disk (virtioblk.c, built with BLK_HOST): cfg.blk_* ---- */
int or1k_blk_host_sectors(void) { return booted || in_guest ? (int)cfg.blk_sectors : 0; }
int or1k_blk_host_rw(int write, int sector, int n, char *buf) {
  if (!cfg.blk_rw || !cfg.blk_sectors) return -1;
  if (write != 2 && (sector < 0 || n < 0 || (u32)sector > cfg.blk_sectors || (u32)n > cfg.blk_sectors - (u32)sector)) return -1;
  return cfg.blk_rw(cfg.ctx, write, (u32)sector, (u32)n, (u8 *)buf);
}
int or1kg_net_waiting(void) { return booted && cfg.net && net_port_waiting(cfg.net); }

/* ---- the machine ---- */
int or1kg_on(void) { return booted && !halted; }
uint64_t or1kg_instructions(void) { return ninstr; }
i64 or1kg_idle_ms(void) { return idle_ms; }

int or1kg_boot(const or1kg_cfg *c) {
  if (booted) or1kg_stop();
  cfg = *c;
  halted = 0; ninstr = 0; idle_ms = 0; given = 0; adv = 0;
  in_guest = 1;
  if (c4_setjmp(on_exit)) { in_guest = 0; or1kg_stop(); return -1; }
  or1k_mem_init_mb((int)cfg.mb);
  or1k_cpu_reset();
  or1k_mmio_reset();
  or1k_uart_reset();
  or1k_con_init();
  or1k_eth_reset();
  if (cfg.net) {                       /* its card's MAC, its port's (so the switch and c4pc's DHCP know it) */
    for (int k = 0; k < 6; k++) or1k_eth_mac[k] = cfg.mac[k];
    or1k_e_MAC_ADDR1 = (int32_t)((u32)cfg.mac[0] << 8 | cfg.mac[1]);
    or1k_e_MAC_ADDR0 = (int32_t)((u32)cfg.mac[2] << 24 | (u32)cfg.mac[3] << 16 | (u32)cfg.mac[4] << 8 | cfg.mac[5]);
  }
  or1k_net_reset();
  or1k_virtio_reset();
  or1k_virtio9p_init();
  /* a gzipped kernel (the C4PC disc's vmlinux.gz) inflated first */
  { u32 ks;
    if (!gz_size(cfg.kernel, cfg.kernel_len, &ks)) {
      if (ks > (u32)or1k_ram_size || !(kernel_unpacked = malloc(ks)) || gz_inflate(cfg.kernel, cfg.kernel_len, kernel_unpacked, ks)) {
        if (cfg.log) cfg.log(cfg.ctx, "or1k: the kernel did not unpack\n");
        free(kernel_unpacked); kernel_unpacked = 0; in_guest = 0; or1kg_stop(); return -1;
      }
    } }
  or1k_bootfs_init("/or1k/idx", "/or1k/blob");
  int length = or1k_load_kernel("/or1k/kernel");
  if (length < 0) { in_guest = 0; or1kg_stop(); return -1; }
  or1k_patch_kernel(length, or1k_ram_size / 0x100000);
  free(kernel_unpacked); kernel_unpacked = 0;
  or1k_pc = 0x100 >> 2; or1k_nextpc = or1k_pc + 1;     /* the reset vector */
  in_guest = 0;
  clk0_us = plat_now_us();
  __atomic_store_n(&paused_ms, 0, __ATOMIC_RELEASE);
  booted = 1;
  return 0;
}

void or1kg_key(int c) { if (or1kg_on()) or1k_uart_receive_char(c & 255); }
void or1kg_scancode(int code) { if (or1kg_on()) or1k_kbd_put(code); }
/* its framebuffer: 640 x 400 RGB565, big-endian, in its memory; 0 before
 * its driver has said where (the boot's first lines) */
const u8 *or1kg_fb(int *w, int *h) {
  *w = 640; *h = 400;
  if (!or1kg_on() || !or1k_fb_set) return 0;
  u32 a = (u32)or1k_fb_addr, n = 640u * 400u * 2u;
  if (a >= (u32)or1k_ram_size || n > (u32)or1k_ram_size - a) return 0;
  return (const u8 *)or1k_ram + a;
}

void or1kg_stop(void) {
  free_all();
  booted = 0; halted = 0;
}

/* timer counts until its next tick, or -1: none set */
static i64 till_tick(void) {
  if (!((u32)or1k_TTMR >> 30) || !(or1k_TTMR & (1 << 29))) return -1;
  i64 d = (i64)(or1k_TTMR & 0xFFFFFFF) - (i64)(or1k_TTCR & 0xFFFFFFF);
  if (d < 0) d += 0xFFFFFFF;
  return d;
}

/* A pause (hv.c C_PAUSE) is no time to it: its time 0 later by the pause,
 * the tick timer owed nothing for it -- else, resumed, a burst of the ticks
 * it missed, and its uptime on by the pause. Taken in by the slice, which
 * may still be running on its processor as it is resumed */
void or1kg_paused_ms(i64 ms) { if (ms > 0) __atomic_fetch_add(&paused_ms, (int)(ms > 0x7FFFFFFF ? 0x7FFFFFFF : ms), __ATOMIC_ACQ_REL); }
int or1kg_slice(int ms, i64 *wake_ms) {
  if (!or1kg_on()) return STOP_HALT;
  { int p = __atomic_exchange_n(&paused_ms, 0, __ATOMIC_ACQ_REL); if (p) clk0_us += (double)p * 1000.0; }
  in_guest = 1;
  if (c4_setjmp(on_exit)) { in_guest = 0; return STOP_HALT; }
  double end = plat_now_us() + ms * 1000.0;
  for (;;) {
    double now = plat_now_us();
    uint64_t due = (uint64_t)((now - clk0_us) * (HZ_KHZ / 1000));
    adv = due > given ? (int)((due - given) / 64 > 0x1000000 ? 0x1000000 : (due - given) / 64) : 0;
    if (adv == 0 && due > given) adv = 1;
    if (now >= end) { in_guest = 0; return STOP_BUDGET; }
    for (int k = 0; k < 64; k++) {
      or1k_net_poll();
      or1k_cpu_tick_check(adv); given += (u32)adv;
      or1k_cpu_dozed = 0;
      int ran = 0;
      int st = or1k_cpu_run_batch(-1, 64, &ran);
      ninstr += (u32)ran;
      if (st == 2) { halted = 1; in_guest = 0; return STOP_HALT; }
      if (or1k_cpu_dozed && !(or1k_SR_IEE && (or1k_PICMR & or1k_PICSR))) {
        /* idle: nothing until the next tick (or a key, a frame). First the
         * time it is owed, all of it (a busy guest has it a 64th a batch):
         * a tick that is due comes now, and its handler runs. Handed out a
         * 64th at a time here, a doze at once after each piece, the slice
         * spun to its end without napping (the guest 2% idle at its
         * prompt, on 6.5k instructions a second) */
        i64 owed = (i64)((uint64_t)((plat_now_us() - clk0_us) * (HZ_KHZ / 1000)) - given);
        if (owed > 0) {
          int g = owed > 0x1000000 ? 0x1000000 : (int)owed;
          or1k_cpu_tick_check(g); given += (u32)g;
          if (!or1k_cpu_dozed) continue;     /* the tick was delivered: run its handler */
        }
        /* a tick less than a millisecond away is napped a whole one (a
         * nap is in ms): its tick a little late, rather than the idle loop
         * run until it (a Linux ticking at 1 kHz ran 6M instructions a
         * second idle so) */
        i64 t = till_tick();
        i64 w = t < 0 ? NAP_MAX_MS : (t + HZ_KHZ - 1) / HZ_KHZ;
        if (w > NAP_MAX_MS) w = NAP_MAX_MS;
        if (w < 1) w = 1;
        *wake_ms = plat_now_ms() + w;
        idle_ms += w;
        in_guest = 0;
        return STOP_SLEEP;
      }
    }
  }
}
