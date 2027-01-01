/* pc.c -- c4pc on a bare PC: what the engine needs from the machine
 * (docs/c4pc.md).
 *
 *   - multiboot v1: the memory, the kernel's command line, and modules:
 *     the program first (a .c4r), then drives (ustar archives) and the
 *     keyboard's input, each named by its module string:
 *        c4ix32.c4r            the program; argv[0]
 *        drive [rw]            a drive, from a tar (rw: writable, in RAM)
 *        stdin                 fed to the keyboard up front, then end of input
 *   - the command line: cli.js's flags, -m MB -c CYCLES -s -hz MHZ, then
 *     the program's arguments after --
 *   - a flat GDT, an IDT, the 8259s remapped to 0x20, the PIT at 1 kHz
 *   - COM1 at 115200 both ways, VGA text with enough ANSI for a shell,
 *     the 8042 keyboard
 *   - --debug com2 [--debug-wait]: the debugger (dbg.c) on COM2, as
 *     c4pc-host's --debug PORT on a socket (docs/debugger.md)
 *   - when the machine stops: its status out through QEMU's isa-debug-exit
 *     (port 0xF4), then ACPI's S5 (acpi.c: VMware's, a real PC's), then
 *     QEMU's, Bochs's and VirtualBox's fixed ports, then a halt; status 82
 *     (C4IX's reboot, C4IX_EXIT_REBOOT) restarts the PC instead
 *   - the ACPI power button, by its SCI: SIGTERM to the program (C4IX
 *     shuts down, sched.c), a second press the machine off at once
 */
#include "../c4pc.h"
#include "../clib.h"
#include "../font.h"                     /* the boot module of faces, c4fonts.tar */
#include "../snd.h"
#include "hvor1k.h"
#include "../version.h"                 /* c4pc's version: its first line */
#include "mb2.h"                        /* multiboot2's information as v1's (UEFI's GRUB, W10.1) */
#include "hvt.h"                        /* the hypervisor's trace (hv.c) */
const char *sb16_init(snd *s);
void sb16_poll(void);
const char *hda_init(snd *s);
void hda_poll(void);
extern u32 sb16_underruns, hda_underruns, es137x_underruns;
static void (*audio_poll)(void) = sb16_poll;   /* the card under the machine's */
static void (*audio_stop)(void);                 /* ... and stopped, before a restart or power off */
void sb16_stop(void), hda_stop(void), es137x_stop(void);
static int audio_on;
u32 ar_lead_frames = 44100 * 40 / 1000;      /* aring.h's least lead: 40 ms, or --snd-lead's */
/* the card polled: under the device lock, when there is one (hv.c's
 * guests on their processors, whose mixes it renders) */
static void audio(void) { if (eng_lock_fn) eng_lock_fn(1); audio_poll(); if (eng_lock_fn) eng_lock_fn(-1); }
void pc_audio(void) { if (audio_on) audio(); }

/* the clock -hz auto sets: this share, in percent, of machine_kips's
 * loop rate (pc_main) */
#define CLOCK_SHARE 75

void pc_malloc_init(void *lo, void *hi);
extern u32 pc_heap_free_bytes;
extern char _end[];
void gdt_load(void *ptr);

static inline void outb(u32 p, u8 v) { __asm__ volatile("outb %0,%w1" : : "a"(v), "Nd"(p)); }
static inline void outw(u32 p, uint16_t v) { __asm__ volatile("outw %0,%w1" : : "a"(v), "Nd"(p)); }
static inline u8 inb(u32 p) { u8 v; __asm__ volatile("inb %w1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline u32 inl_(u32 p) { u32 v; __asm__ volatile("inl %w1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline uint64_t rdmsr_(u32 r) { u32 lo, hi; __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(r)); return (uint64_t)hi << 32 | lo; }

/* ---- the console: COM1 and the VGA text screen ---- */
static int have_com1, com1_fifo;
/* bytes COM1's receiver lost, overrun (LSR's OE: one came before the last
 * was read), and bytes taken; said by the run loop (com1_said) */
static volatile u32 com1_overruns, com1_bytes;
static void com1_init(void) {
  outb(0x3F9, 0x00);                 /* no interrupts while set up */
  outb(0x3FB, 0x80); outb(0x3F8, 1); outb(0x3F9, 0);   /* 115200 */
  outb(0x3FB, 0x03);                 /* 8N1 */
  outb(0x3FA, 0xC7);                 /* FIFOs */
  com1_fifo = (inb(0x3FA) & 0xC0) == 0xC0;   /* IIR: a 16550A's FIFOs on (a 16450 has none: one byte held) */
  outb(0x3FC, 0x0B);                 /* DTR, RTS, OUT2 (the IRQ line) */
  have_com1 = inb(0x3FD) != 0xFF;
  if (have_com1) outb(0x3F9, 0x01);  /* an interrupt when a byte comes in */
}
static u8 com1_lsr(void) { u8 l = inb(0x3FD); if (l != 0xff && (l & 2)) com1_overruns++; return l; }
/* a byte out, the transmitter's room waited for (a while at most), nothing read */
static void com1_wait_put(int c) { for (int n = 0; n < 100000; n++) if (inb(0x3FD) & 0x20) break; outb(0x3F8, (u8)c); }
static int com1_bol_raw(void);
static void com1_bol_set(int b);
static void com1_rx(void);
static void com1_put(int c) {
  if (!have_com1) return;
  /* what comes in meanwhile read now: with one byte held (no FIFO) and a
   * burst going out, a key typed then was lost to the next (a host's
   * Hyper-V, Gen 1 and 2: "m create b" for "vm create b") */
  for (int n = 0; n < 100000; n++) { u8 l = com1_lsr(); if (l & 1) com1_rx(); if (l & 0x20) break; }
  outb(0x3F8, (u8)c);
}

/* S's N bytes to COM1 as they are, polled, taking no lock and keeping no
 * books but the line's start: the hypervisor's trace (hvt.h), which must
 * get out from a processor whose PC is stopping, or from the tick, when
 * any lock may be held for good. A line of it that begins where the
 * console left one unended starts on a line of its own */
void pc_com1_raw(const char *s, int n) {
  if (!have_com1) return;
  for (int k = 0; k < n; k++) {
    int c = (u8)s[k];
    if (k == 0 && !com1_bol_raw()) { com1_wait_put('\r'); com1_wait_put('\n'); }
    if (c == '\n') com1_wait_put('\r');
    com1_wait_put(c);
  }
  if (n) com1_bol_set(s[n - 1] == '\n');
}
/* ---- the debugger's line: COM2 (--debug com2; plan-debugger.md D7) ----
 * dbg.c's wire, at 115200, a byte an interrupt (IRQ 3) into a ring that
 * CPU 0 reads between runs. No FIFO: the client's first packet may be
 * there before the PC is (QEMU's -serial tcp:...,server=on,wait=on starts
 * the PC when the client comes), held in the receive register, and QEMU
 * empties both FIFOs when a guest turns them on. A line has no client
 * coming or going: a client says D when it leaves (tools/c4dbg.mjs), and
 * one that comes starts clean (dbg.c's qSupported) */
static int have_com2;
static volatile u8 com2_ring[8192];
static volatile u32 com2_head, com2_tail;
static void com2_rx(void) {
  while (inb(0x2FD) & 1) {
    u8 c = inb(0x2F8);
    if (com2_tail - com2_head < sizeof com2_ring) { com2_ring[com2_tail % sizeof com2_ring] = c; com2_tail++; }
  }
}
static int com2_init(void) {
  outb(0x2F9, 0x00);                 /* no interrupts while set up */
  outb(0x2FB, 0x80); outb(0x2F8, 1); outb(0x2F9, 0);   /* 115200 */
  outb(0x2FB, 0x03);                 /* 8N1 */
  outb(0x2FA, 0x00);                 /* no FIFO (above) */
  outb(0x2FC, 0x0B);                 /* DTR, RTS, OUT2 (the IRQ line) */
  if (inb(0x2FD) == 0xFF) return 0;
  have_com2 = 1;
  outb(0x2F9, 0x01);                 /* an interrupt when a byte comes in */
  com2_rx();                         /* ... and one that came already */
  outb(0x21, (u8)(inb(0x21) & ~8));  /* IRQ 3 */
  return 1;
}
static void com2_send(void *ctx, const char *s, u32 n) {
  (void)ctx;
  while (n--) {
    for (int k = 0; k < 100000 && !(inb(0x2FD) & 0x20); k++) ;
    outb(0x2F8, (u8)*s++);
  }
}
static dbgst *dsrv;
/* what the client sent, to dbg.c */
static void dbg_poll_com2(void) {
  while (com2_head != com2_tail) {
    u8 b[256]; u32 n = 0;
    while (com2_head != com2_tail && n < sizeof b) { b[n++] = com2_ring[com2_head % sizeof com2_ring]; com2_head++; }
    dbg_feed(dsrv, b, n);
  }
}

/* the text screen, kept here (pcv: vterm.h) and shown on the VGA's while
 * it is in text mode; on a framebuffer, screen.c draws it (screen_console) */
#include "vterm.h"
static vterm pcv = { .attr = 0x0700, .sattr = { 0x0700, 0x0700 }, .mirror = (volatile uint16_t *)0xB8000 };
/* what it says back (ESC [ 6 n): typed, to VM 0's program */
static void pcv_reply(void *ctx, const char *s, int n) { while (n-- > 0) kbd_push((machine *)ctx, (u8)*s++); }
static void vga_cursor(void) {
  u32 pos = (u32)vt_cursor(&pcv);
  outb(0x3D4, 0x0F); outb(0x3D5, (u8)pos); outb(0x3D4, 0x0E); outb(0x3D5, (u8)(pos >> 8));
}
static void vga_put(int c) { if (vt_put(&pcv, c)) vga_cursor(); }
/* the PC's log: what the console and the serial line were given, the last
 * PCLOG bytes of it (VM 0 reads it through the hypervisor: hv.c, C_LOG) */
enum { PCLOG = 32768 };
static char pclog[PCLOG], vm0log[PCLOG];
static u32 pclog_n, vm0log_n;
static int from_vm0, log_skip;          /* the byte is VM 0's console's; not for the log (a guest's: its own) */
/* the last MAX bytes at most of c4pc's own log (WHICH 0) or VM 0's console's (1) */
u32 pc_log_copy(char *out, u32 max, int which) {
  char *r = which ? vm0log : pclog; u32 got = which ? vm0log_n : pclog_n;
  u32 have = got < PCLOG ? got : PCLOG, n = have < max ? have : max;
  u32 from = got - n;
  for (u32 k = 0; k < n; k++) out[k] = r[(from + k) % PCLOG];
  return n;
}
/* what c4pc found of the PC, a "key value" line each (hv.c's HOST) */
static char hwinfo[2048]; static u32 hwinfo_n;
static void hw_str(const char *s) { while (*s && hwinfo_n < sizeof hwinfo - 1) hwinfo[hwinfo_n++] = *s++; hwinfo[hwinfo_n] = 0; }
static void hw_num(i64 v) { char b[24]; int k = 0; if (v < 0) { hw_str("-"); v = -v; } do b[k++] = (char)('0' + v % 10); while (v /= 10); while (k) { char c[2] = { b[--k], 0 }; hw_str(c); } }
i64 pc_idle_total;                      /* ms CPU 0 was idle, waiting (its load: hv.c's HOST) */
static blkdev **host_blks; static int host_nblk, host_c4on = 1;   /* HOST's diskioN, pidleN */
static int vga_dirty, com1_only;
static void con_put_(int c);
/* the console's flags (com1_only, log_skip, from_vm0) and its screen are
 * one processor's at a time: the device lock, when there is one */
static void con_put(int c) { if (eng_lock_fn) eng_lock_fn(1); con_put_(c); if (eng_lock_fn) eng_lock_fn(-1); }
/* where the serial line and the screen are: at a line's start, or not (VM
 * 0's shell leaves its prompt there, the line typed to come); whether
 * c4pc's own next byte (the hypervisor's, a guest's line) begins a line;
 * and whether a key was echoed since VM 0's last byte (a line being typed) */
static int com1_bol = 1, vga_bol = 1, own_bol = 1, typed;
static int com1_bol_raw(void) { return com1_bol; }
static void com1_bol_set(int b) { com1_bol = b; }
static int echoing;                     /* the byte a key's echo: VM 0's line's, as its own output */
static void con_put_(int c) {
  if (c != '\r' && !log_skip) {
    if (from_vm0) { vm0log[vm0log_n % PCLOG] = (char)c; vm0log_n++; }
    else { pclog[pclog_n % PCLOG] = (char)c; pclog_n++; }
  }
  /* a line of c4pc's that begins where VM 0 left a line unended (an idle
   * prompt) goes under it: "vm1 b: ..." never "c4ix@control:/$ vm1 b: ...".
   * Not once a key is echoed there: the line typed stays whole, a guest's
   * line in it whole too (c4pc-ssh-test.py takes those out: MIRROR) */
  if (echoing) typed = 1; else if (from_vm0) typed = 0;
  if (!from_vm0 && !echoing) {
    if (own_bol && c != '\n' && !typed) {
      if (!com1_bol) { com1_put('\r'); com1_put('\n'); com1_bol = 1; }
      if (!com1_only && !vga_bol) { vga_put('\n'); vga_bol = 1; }
    }
    own_bol = c == '\n';
  }
  if (c == '\n') com1_put('\r');
  com1_put(c);
  com1_bol = c == '\n';
  if (com1_only) return;
  vga_put(c);
  vga_bol = c == '\n';
  vga_dirty = 1;
}
static void con_puts(const char *s) { if (eng_lock_fn) eng_lock_fn(1); while (*s) con_put(*s++); if (eng_lock_fn) eng_lock_fn(-1); }
/* the keys typed, echoed: on VM 0's line, after its prompt */
static void con_echo(const char *s) { if (eng_lock_fn) eng_lock_fn(1); echoing = 1; while (*s) con_put(*s++); echoing = 0; if (eng_lock_fn) eng_lock_fn(-1); }
static void con_flush(void) { if (vga_dirty) { vga_cursor(); vga_dirty = 0; } }
static void con_dec(i64 v) { char t[24]; int n = 0; int neg = v < 0; uint64_t u = neg ? (uint64_t)-v : (uint64_t)v;
  do { t[n++] = (char)('0' + u % 10); u /= 10; } while (u); if (neg) con_put('-'); while (n) con_put(t[--n]); }
void pc_log(const char *s) { con_puts(s); }
/* the store's disk given up (store.c, store_release): a block device now,
 * the next of CPU 0's machine's, which C4IX finds by BLK_COUNT */
static machine *pc_m;
void pc_store_to_blk(u32 io, int slave) {
  extern blkdev *ata_one(u32, int);
  blkdev *b;
  if (!pc_m || pc_m->nblk >= 8 || !(b = ata_one(io, slave))) return;
  pc_m->blk[pc_m->nblk++] = b;
  con_puts("c4pc: block device "); con_dec(pc_m->nblk - 1); con_puts(": "); con_puts(b->what);
  con_puts(", "); con_dec(b->sectors / 2048); con_puts(" MB (the store's)\n");
}
static machine *dbg_m;
static void trace_event(i32 type, const i32 *pl, int n, int sent) {
  con_puts("event "); con_dec(type);
  if (dbg_m) { con_puts(" sim "); con_dec(machine_sim_ms(dbg_m)); con_puts(" real "); con_dec(plat_now_ms()); con_puts(" nap "); con_dec(dbg_m->nap_ms); con_puts(" :"); }
  for (int i = 0; i < n; i++) { con_puts(" "); con_dec(pl[i]); }
  con_puts(sent ? " sent#" : " masked#");
}
void pc_logn(i64 v) { con_dec(v); }
static void con_hex(u32 v) { con_puts("0x"); for (int i = 7; i >= 0; i--) con_put("0123456789abcdef"[(v >> (4 * i)) & 15]); }

/* ---- leaving ---- */
void acpi_init(void (*log)(const char *));
int acpi_button(i64 now);
void acpi_sci(void);
extern int acpi_irq;
void acpi_off(void);
void acpi_reset(void);
enum { STATUS_REBOOT = 82 };          /* C4IX_EXIT_REBOOT: reboot, shutdown -r */
/* ---- c4pc stopping for a failure of its own: why, on the screen ----
 * The user (2027-01-01): "C4PC should not simply halt under most
 * circumstances. And if it chooses that it must, that should be left
 * clearly indicated on the machine display, so we can see why." Cyron's
 * PC stopped twice with its reason on COM1 alone, where nothing listened.
 * So a stop of c4pc's own (70-77: plat_fatal, a CPU exception, its boot
 * refused) paints what failed, when, and the trace's last lines over the
 * whole screen -- straight into the framebuffer or the VGA's text, with no
 * lock and no memory taken (screen.c screen_halt_paint) -- and then stays
 * stopped, the screen as it is, rather than powering off and taking the
 * reason with it (--halt-off: off all the same, after). VM 0's own end,
 * asked for, powers off as before */
static int halt_off;
static char halt_text[8192];
static u8 h_cmos(int r) { outb(0x70, (u8)r); return inb(0x71); }
static int h_bcd(int v, int b) { return b & 4 ? v : (v & 15) + (v >> 4) * 10; }
static void ht_s(int *n, const char *s) { while (*s && *n < (int)sizeof halt_text - 2) halt_text[(*n)++] = *s++; }
static void ht_n(int *n, i64 v, int w) { char t[24]; int k = 0; uint64_t x = v < 0 ? 0 : (uint64_t)v; do t[k++] = (char)('0' + x % 10); while (x /= 10); while (k < w) t[k++] = '0'; while (k) { char c[2] = { t[--k], 0 }; ht_s(n, c); } }
/* the reason: WHY, or the last line c4pc said (a boot's refusal says itself so) */
static void last_said(char *out, int max) {
  u32 end = pclog_n, have = end < PCLOG ? end : PCLOG, k = end;
  while (k > end - have && (pclog[(k - 1) % PCLOG] == '\n' || pclog[(k - 1) % PCLOG] == ' ')) k--;
  u32 e = k;
  while (k > end - have && pclog[(k - 1) % PCLOG] != '\n') k--;
  int n = 0;
  for (; k < e && n < max - 1; k++) out[n++] = pclog[k % PCLOG];
  out[n] = 0;
}
static char halt_said[200];            /* the reason, taken once: as the stop began (power_off) */
void pc_halt_show(const char *why, int status) {
  extern int hvt_tail(char *out, int max, int lines);
  extern int screen_halt_paint(const char *text);
  if (!why || !*why) { if (!halt_said[0]) last_said(halt_said, sizeof halt_said); why = halt_said; }
  int n = 0;
  ht_s(&n, "C4PC HAS STOPPED  (status "); ht_n(&n, status, 1); ht_s(&n, ")\n\n");
  ht_s(&n, "What failed:  "); ht_s(&n, why); ht_s(&n, "\n");
  int b = h_cmos(0x0B), yr = h_bcd(h_cmos(9), b), mo = h_bcd(h_cmos(8), b), dy = h_bcd(h_cmos(7), b), hh = h_bcd(h_cmos(4) & 0x7f, b), mi = h_bcd(h_cmos(2), b), se = h_bcd(h_cmos(0), b);
  i64 up = plat_now_ms() / 1000;
  ht_s(&n, "When:         "); ht_n(&n, 2000 + yr, 4); ht_s(&n, "-"); ht_n(&n, mo, 2); ht_s(&n, "-"); ht_n(&n, dy, 2); ht_s(&n, " "); ht_n(&n, hh, 2); ht_s(&n, ":"); ht_n(&n, mi, 2); ht_s(&n, ":"); ht_n(&n, se, 2);
  ht_s(&n, " by the PC's clock, "); ht_n(&n, up / 3600, 1); ht_s(&n, " h "); ht_n(&n, up / 60 % 60, 2); ht_s(&n, " min "); ht_n(&n, up % 60, 2); ht_s(&n, " s after c4pc started\n\n");
  ht_s(&n, "What it was doing (the hypervisor's trace, its last lines; vm trace):\n");
  n += hvt_tail(halt_text + n, (int)sizeof halt_text - n - 400, 30);
  ht_s(&n, "\nThe same is on COM1. Nothing runs now: turn the machine off and on to start it again.\n");
  halt_text[n] = 0;
  if (screen_halt_paint(halt_text)) return;
  /* no framebuffer: the VGA's text, 80 x 25, white on red */
  volatile uint16_t *v = (volatile uint16_t *)0xB8000;
  int r = 0, c = 0;
  for (int i = 0; i < 2000; i++) v[i] = 0x4F20;
  for (const char *t = halt_text; *t && r < 25; t++) {
    if (*t == '\n') { r++; c = 0; continue; }
    if (c < 80) v[r * 80 + c] = (uint16_t)((r == 0 ? 0x4E00 : 0x4F00) | (u8)*t);
    c++;
  }
}
static void power_off(int status) {
  /* a stop of c4pc's own: its reason on the screen first (above) */
  int failed = status >= 70 && status <= 77;
  if (failed) {
    pc_halt_show(0, status);
    /* ... and on COM1, as it is on the screen */
    pc_com1_raw("hvt: on the screen:\n", 20); pc_com1_raw(halt_text, (int)strlen(halt_text)); pc_com1_raw("hvt: (end of the screen)\n", 25);
  }
  /* the sound card's DMA stopped first: VMware's ES1371 hung the VM when
   * reset with it running */
  if (audio_stop) { void (*f)(void) = audio_stop; audio_stop = 0; f(); }
  /* the disks' own caches: VM 0's C4IX flushed them as it ended, but its
   * guests shut down after it, and wrote as they did */
  if (host_nblk && dev_blk_flush(host_blks, host_nblk)) con_puts("c4pc: a disk could not be flushed\n");
  con_flush();
  /* Nothing left moving when the PC restarts or goes off: a restart
   * written while the network card still received into memory and the
   * other processors still ran (VM 0's engine loops, hlt with interrupts
   * on) hung VMware Workstation itself, which then took no power
   * command. The card stopped; the other processors parked (ap.c); this
   * one's interrupts off, the PICs masked */
  if (netcard) netcard->stop();
  {
    extern int ap_park_all(void), ap_count(void);
    int n = ap_count();
    extern int plat_self(void);
    /* from any processor (processor 0 parked too, where another one
     * stops: its loop would paint over the reason) */
    if (n > 1 && (plat_self() == 0 || failed)) {
      __asm__ volatile("cli");
      int got = ap_park_all();
      eng_lock_fn = 0;                   /* a parked one may have held it: con_puts takes it no more */
      con_puts("c4pc: "); con_dec(got); con_puts(" of "); con_dec(n - 1); con_puts(" other processors parked\n");
    }
  }
  /* ... and again, now that nothing else draws: stopped, the screen kept */
  if (failed) {
    pc_halt_show(0, status);
    if (!halt_off) {
      eng_lock_fn = 0;
      con_puts("c4pc: stopped; what failed is on the screen (--halt-off: off instead)\n");
      for (;;) __asm__ volatile("cli; hlt");
    }
  }
  __asm__ volatile("cli");
  outb(0x21, 0xFF); outb(0xA1, 0xFF);
  if (status == STATUS_REBOOT) { con_puts("c4pc: restarting the PC\n"); con_flush(); acpi_reset(); }
  outb(0xF4, (u8)(status & 0x7f));   /* QEMU's isa-debug-exit: exits (v << 1) | 1 */
  acpi_off();                        /* S5, by the FADT and the DSDT (acpi.c) */
  outw(0x604, 0x2000);               /* QEMU's ACPI power-off */
  outw(0xB004, 0x2000);              /* Bochs's, and older QEMU's */
  outw(0x4004, 0x3400);              /* VirtualBox's */
  for (;;) __asm__ volatile("cli; hlt");
}
/* the PC stops: what c4pc cannot go on from (its own boot, VM 0's own
 * machine, a test's vm trace fatal). Elsewhere -- an hv command, a guest's
 * start or turn -- plat_fatal fails that alone (pc/soft.h) */
void plat_fatal_hard(const char *msg) { hvt_fatal(msg); con_puts(msg); con_puts("\n"); power_off(70); for (;;) ; }
void plat_fatal(const char *msg) { extern void soft_fail(const char *); soft_fail(msg); plat_fatal_hard(msg); }

/* ---- the clock: the TSC where it keeps time, else the PIT's ticks ----
 * The PIT's channel 0 interrupts at 1 kHz (cpu_init), and counting them
 * was the clock. Under a hypervisor that is the guest's "apparent" time:
 * VMware delivers timer interrupts late while the VM is not running and
 * then in a burst to catch up, so a clock that counts them runs slow and
 * then fast -- games sped up and slowed down (Quake, Duke Nukem 3D) though
 * the machine's TIME was the real clock. A VM's TSC runs at a steady
 * rate with the host's time, as does an invariant TSC on a real CPU:
 * measured once against the PIT's channel 2 (polled, no interrupts, as
 * Linux's pit_calibrate_tsc), it is the clock. Without a hypervisor or an
 * invariant TSC (DOSBox, whose TSC follows its emulated cycles; old PCs)
 * the ticks stay. --clock tsc or --clock pit chooses. */
static volatile i64 ticks;
static u32 tsc_per_ms; static uint64_t tsc_at; static i64 tsc_ms;
static inline uint64_t rdtsc(void) { u32 lo, hi; __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi)); return (uint64_t)hi << 32 | lo; }
static i64 ticks_now(void) {
  i64 t;
  do { t = ticks; } while (t != ticks);       /* two words: read until they agree */
  return t;
}
/* The TSC's cycles since tsc_at, which no one changes after clock_init:
 * every processor reads the clock (the machine's TIME is the real one on
 * each), and this once folded tsc_at and tsc_ms on as it went, unlocked.
 * Two processors folding at once gave a time 256 ms out, a 64-bit tsc_at
 * read half-changed (32-bit) was any time at all, and a processor whose
 * TSC is a little behind the first's (a VM's vCPUs) made the difference
 * negative, which folded on for ever: a game's clock leapt ahead (Quake
 * on CPU 1 played 20 s of its demo in a few). Now the cycles since are
 * divided whole (divl twice: no 64-bit divide in the bare build), a TSC
 * behind is no time since, and the clock never goes back across
 * processors (clock_seen) */
static volatile u32 clock_seen;               /* the latest ms any processor read (since tsc_ms) */
/* Under VMware the host's own time (vmware.c, the backdoor), from
 * vmw_ms0 on: VMware's TSC is the guest's apparent time, which runs fast
 * for a while after the VM fell behind (Quake played the first seconds of
 * its demo fast, 2026-11-24). A backdoor read is a VM exit, a microsecond
 * or two: cheaper than a game's clock that races */
static int clock_vmw;
static uint64_t vmw_us0;
static i64 vmw_ms0;
static volatile u32 vmw_seen;
static uint64_t tsc_since(void) {
  uint64_t t = rdtsc();
  return t > tsc_at ? t - tsc_at : 0;
}
/* N / D, N up to 2^64 and D 32 bits, as two 32-bit divides */
static uint64_t udiv64_32(uint64_t n, u32 d) {
  u32 hi = (u32)(n >> 32), lo = (u32)n, qhi = hi / d, r = hi % d, qlo;
  __asm__("divl %4" : "=a"(qlo), "=d"(r) : "a"(lo), "d"(r), "rm"(d));
  return (uint64_t)qhi << 32 | qlo;
}
static uint64_t udiv64_32(uint64_t n, u32 d);
i64 plat_now_ms(void) {
  if (clock_vmw) {
    uint64_t us;
    if (vmw_host_us(&us)) {
      u32 ms = us > vmw_us0 ? (u32)udiv64_32(us - vmw_us0, 1000) : 0, seen = __atomic_load_n(&vmw_seen, __ATOMIC_RELAXED);
      while ((i32)(ms - seen) > 0 && !__atomic_compare_exchange_n(&vmw_seen, &seen, ms, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) { }
      if ((i32)(ms - seen) < 0) ms = seen;
      return vmw_ms0 + ms;
    }
  }
  if (!tsc_per_ms) return ticks_now();
  u32 ms = (u32)udiv64_32(tsc_since(), tsc_per_ms), seen = __atomic_load_n(&clock_seen, __ATOMIC_RELAXED);
  /* behind what another processor read (its TSC a little ahead): that */
  while ((i32)(ms - seen) > 0 && !__atomic_compare_exchange_n(&clock_seen, &seen, ms, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) { }
  if ((i32)(ms - seen) < 0) ms = seen;
  return tsc_ms + ms;
}
/* the same in microseconds, for the sound card (snd.c) */
double plat_now_us(void) {
  if (clock_vmw) {
    uint64_t us;
    if (vmw_host_us(&us)) return (double)vmw_ms0 * 1000 + (double)(i64)(us > vmw_us0 ? us - vmw_us0 : 0);
  }
  if (!tsc_per_ms) return (double)ticks_now() * 1000;
  return (double)tsc_ms * 1000 + (double)(i64)tsc_since() * 1000 / tsc_per_ms;
}
static inline void cpuid_(u32 l, u32 *a, u32 *b, u32 *c, u32 *d) { __asm__ volatile("cpuid" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d) : "a"(l), "c"(0)); }
/* the TSC's cycles in 30 ms of the PIT's channel 2 (1193182 Hz) */
static uint64_t tsc_30ms(void) {
  u32 latch = 1193182 * 30 / 1000;
  outb(0x61, (u8)((inb(0x61) & ~0x02) | 0x01));   /* the gate on, the speaker off */
  outb(0x43, 0xB0);                               /* channel 2, both bytes, mode 0 */
  outb(0x42, (u8)latch); outb(0x42, (u8)(latch >> 8));
  uint64_t t0 = rdtsc();
  for (u32 n = 0; !(inb(0x61) & 0x20); n++) if (n > 100000000u) return 0;   /* OUT2 at the count's end */
  return rdtsc() - t0;
}
/* the PIT there and counting: channel 2 started from 0xffff and read twice
 * a moment apart (latched): 1, or 0 (a UEFI machine may have none: Hyper-V's
 * Generation 2, plan-hvweb W10) */
static int pit_counts(void) {
  outb(0x61, (u8)((inb(0x61) & ~0x02) | 0x01));
  outb(0x43, 0xB0); outb(0x42, 0xff); outb(0x42, 0xff);
  u32 r[2];
  for (int k = 0; k < 2; k++) {
    for (volatile int w = 0; w < 20000; w++) {}
    outb(0x43, 0x80);                               /* channel 2's count latched */
    u32 lo = inb(0x42), hi = inb(0x42);
    r[k] = lo | hi << 8;
  }
  return r[0] != r[1] && r[0] != 0xffff;
}
/* ---- no PIT (Hyper-V's Generation 2; --no-pit): the local APIC's timer
 * is the 1 kHz tick, at the PIT's vector (32) with its own EOI (isr), and
 * the TSC the clock. Both timed by, in order: Hyper-V's frequency MSRs
 * (0x40000022 the TSC's, 0x40000023 the local APIC timer's: CPUID
 * 0x40000003's bit 11), the hypervisor's CPUID 0x40000010 (the TSC's and
 * the bus's kHz: VMware's, KVM's), the ACPI PM timer (3579545 Hz, 30 ms of
 * it). The 8259s are masked (where there are any); COM1 is read each tick */
static int apic_ticks;
static const char *apic_clock(void) {
  extern int lapic_up(void); extern void lapic_timer(u32, int, int); extern u32 lapic_count(void);
  extern u32 acpi_pm_port; extern int acpi_pm_32;
  static char how[120];
  uint64_t tsc_hz = 0, apic_hz = 0;
  const char *src = 0;
  u32 a, b, c, d;
  if (!lapic_up()) return "the PIT's ticks (no PIT, and no local APIC)";
  cpuid_(1, &a, &b, &c, &d);
  if (c >> 31) {
    cpuid_(0x40000000u, &a, &b, &c, &d);
    u32 top = a;
    if (b == 0x7263694d && c == 0x666f736f && d == 0x76482074 && top >= 0x40000003u) {   /* "Microsoft Hv" */
      cpuid_(0x40000003u, &a, &b, &c, &d);
      if (a & (1u << 11)) { tsc_hz = rdmsr_(0x40000022u); apic_hz = rdmsr_(0x40000023u); if (tsc_hz && apic_hz) src = "Hyper-V's frequency MSRs"; }
    }
    if (!src && top >= 0x40000010u && top < 0x40000100u) {
      cpuid_(0x40000010u, &a, &b, &c, &d);
      if (a && b) { tsc_hz = (uint64_t)a * 1000; apic_hz = (uint64_t)b * 1000; src = "the hypervisor's CPUID 0x40000010"; }
    }
  }
  if (!src && acpi_pm_port) {
    u32 mask = acpi_pm_32 ? 0xffffffffu : 0xffffffu, want = 3579545u * 30 / 1000, p0, p, dp = 0;
    lapic_timer(0xffffffffu, 32, 0);
    p0 = inl_(acpi_pm_port) & mask;
    uint64_t t0 = rdtsc();
    u32 l0 = lapic_count();
    for (u32 n = 0; n < 50000000u; n++) { p = inl_(acpi_pm_port) & mask; dp = (p - p0) & mask; if (dp >= want) break; }
    uint64_t t1 = rdtsc();
    u32 l1 = lapic_count();
    if (dp >= want) {
      tsc_hz = udiv64_32((t1 - t0) * 3579545ull, dp);
      apic_hz = udiv64_32((uint64_t)(l0 - l1) * 16 * 3579545ull, dp);
      if (tsc_hz && apic_hz) src = "the ACPI PM timer";
    }
  }
  if (!src) return "the PIT's ticks (no PIT, and nothing to time the local APIC by)";
  tsc_per_ms = (u32)udiv64_32(tsc_hz, 1000);
  tsc_at = rdtsc(); tsc_ms = 0;
  outb(0x21, 0xff); outb(0xA1, 0xff);            /* the 8259s, where there are any, quiet */
  apic_ticks = 1;
  lapic_timer((u32)udiv64_32(apic_hz, 16000), 32, 1);
  char *o = how;
  for (const char *t = "the TSC, and the local APIC's timer the tick (no PIT): timed by "; *t; ) *o++ = *t++;
  for (const char *t = src; *t; ) *o++ = *t++;
  *o = 0;
  return how;
}
/* want: 1 the TSC, 0 the ticks, -1 as the CPU suggests. What it chose, for the console */
static const char *clock_init(int want) {
  u32 a, b, c, d, inv = 0, hyp;
  cpuid_(0, &a, &b, &c, &d);
  if (a < 1) return "the PIT's ticks (no CPUID)";
  cpuid_(1, &a, &b, &c, &d);
  if (!(d & 0x10)) return "the PIT's ticks (no TSC)";
  hyp = c >> 31;
  cpuid_(0x80000000u, &a, &b, &c, &d);
  if (a >= 0x80000007u) { cpuid_(0x80000007u, &a, &b, &c, &d); inv = (d >> 8) & 1; }
  if (want == 0 || (want < 0 && !hyp && !inv)) return "the PIT's ticks";
  uint64_t s[3];
  for (int i = 0; i < 3; i++) s[i] = tsc_30ms();
  /* the middle one of three */
  uint64_t m = s[0] > s[1] ? (s[1] > s[2] ? s[1] : (s[0] > s[2] ? s[2] : s[0])) : (s[0] > s[2] ? s[0] : (s[1] > s[2] ? s[2] : s[1]));
  if (m < 30 * 1000) return "the PIT's ticks (the TSC would not time)";
  u32 per = (u32)(m / 30);
  tsc_at = rdtsc(); tsc_ms = ticks_now(); tsc_per_ms = per;
  return hyp ? "the TSC (a hypervisor's)" : "the TSC (invariant)";
}

/* the local time of day from the RTC (CMOS: BCD unless status B says
 * binary, 12-hour unless it says 24), for the display's CLOCK */
static u8 cmos(u8 r) { outb(0x70, r); return inb(0x71); }
i32 plat_clock_secs(void) {
  u8 s, mi, h, b;
  while (cmos(0x0a) & 0x80) ;                 /* not while it updates */
  s = cmos(0x00); mi = cmos(0x02); h = cmos(0x04); b = cmos(0x0b);
  int pm = h & 0x80; h &= 0x7f;
  if (!(b & 4)) { s = (s >> 4) * 10 + (s & 15); mi = (mi >> 4) * 10 + (mi & 15); h = (h >> 4) * 10 + (h & 15); }
  if (!(b & 2)) { if (h == 12) h = 0; if (pm) h += 12; }
  return h * 3600 + mi * 60 + s;
}

/* ---- the date (WORLD_BASE, dev.c world_rd): VMware's host time where it
 * gives it, else the RTC's date and time read once at boot (wall_init), as
 * UTC -- VirtualBox and QEMU keep it so for a Linux guest -- carried on by
 * the millisecond clock. 0 before then, or if the RTC's date is not one ---- */
static u32 wall_s0;            /* the RTC's date at wall_ms0, in seconds since 1970 */
static i64 wall_ms0;           /* plat_now_ms() when it was read */
static u32 bcd(u8 v, u8 b) { return (b & 4) ? v : (u32)(v >> 4) * 10 + (v & 15); }
static void wall_init(void) {
  u8 r[8], q[8], b;
  /* twice the same, outside an update: the RTC's registers are not latched */
  for (int tries = 0; tries < 8; tries++) {
    while (cmos(0x0a) & 0x80) ;
    r[0] = cmos(0x00); r[1] = cmos(0x02); r[2] = cmos(0x04); r[3] = cmos(0x07); r[4] = cmos(0x08); r[5] = cmos(0x09); r[6] = cmos(0x32);
    while (cmos(0x0a) & 0x80) ;
    q[0] = cmos(0x00); q[1] = cmos(0x02); q[2] = cmos(0x04); q[3] = cmos(0x07); q[4] = cmos(0x08); q[5] = cmos(0x09); q[6] = cmos(0x32);
    int same = 1;
    for (int k = 0; k < 7; k++) if (r[k] != q[k]) same = 0;
    if (same) break;
  }
  b = cmos(0x0b);
  int pm = r[2] & 0x80;
  u32 s = bcd(r[0], b), mi = bcd(r[1], b), h = bcd(r[2] & 0x7f, b), d = bcd(r[3], b), mo = bcd(r[4], b), y = bcd(r[5], b), c = bcd(r[6], b);
  if (!(b & 2)) { if (h == 12) h = 0; if (pm) h += 12; }
  y += (c >= 19 && c <= 30) ? c * 100 : 2000;      /* the century register where it has one */
  if (s > 59 || mi > 59 || h > 23 || d < 1 || d > 31 || mo < 1 || mo > 12 || y < 2020 || y > 2105) return;
  /* days since 1970-01-01 (H. Hinnant's days_from_civil) */
  i32 yy = (i32)y - (mo <= 2), era = yy / 400, yoe = yy - era * 400;
  i32 doy = (153 * ((i32)mo + (mo > 2 ? -3 : 9)) + 2) / 5 + (i32)d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  i32 days = era * 146097 + doe - 719468;
  wall_ms0 = plat_now_ms();
  wall_s0 = (u32)days * 86400u + h * 3600 + mi * 60 + s;
}
u32 plat_wall(u32 *ms) {
  uint64_t us;
  if (clock_vmw && vmw_host_us(&us)) {
    uint64_t t = udiv64_32(us, 1000);              /* epoch milliseconds */
    uint64_t sec = udiv64_32(t, 1000);
    *ms = (u32)(t - sec * 1000);
    return (u32)sec;
  }
  if (!wall_s0) { *ms = 0; return 0; }
  u32 since = (u32)(plat_now_ms() - wall_ms0);
  *ms = since % 1000;
  return wall_s0 + since / 1000;
}

/* ---- random numbers (WORLD_BASE): RDSEED, else RDRAND, where CPUID says
 * the processor has them (2: a cryptographic source); else the TSC's low
 * bits mixed (1: weak) ---- */
static int rng_kind = -1;       /* 2 RDSEED, 1 RDRAND, 0 neither */
static int rng_hw(u32 *v) {
  for (int i = 0; i < 32; i++) {
    u32 x; u8 ok;
    if (rng_kind == 2) __asm__ volatile(".byte 0x0f, 0xc7, 0xf8; setc %1" : "=a"(x), "=qm"(ok));   /* rdseed %eax */
    else __asm__ volatile(".byte 0x0f, 0xc7, 0xf0; setc %1" : "=a"(x), "=qm"(ok));                  /* rdrand %eax */
    if (ok) { *v = x; return 1; }
    __builtin_ia32_pause();
  }
  return 0;
}
/* the processor has long mode (CPUID 80000001h EDX bit 29): C4I_LM */
int plat_longmode(void) {
  static int lm = -1;
  if (lm < 0) {
    u32 a, b, c, d;
    lm = 0;
    cpuid_(0x80000000u, &a, &b, &c, &d);
    if (a >= 0x80000001u) { cpuid_(0x80000001u, &a, &b, &c, &d); lm = (d >> 29) & 1; }
  }
  return lm;
}
int plat_random(u32 *v) {
  if (rng_kind < 0) {
    u32 a, b, c, d, k = 0;
    cpuid_(0, &a, &b, &c, &d);
    u32 top = a;
    if (top >= 1) { cpuid_(1, &a, &b, &c, &d); if (c & (1u << 30)) k = 1; }
    if (top >= 7) { cpuid_(7, &a, &b, &c, &d); if (b & (1u << 18)) k = 2; }
    rng_kind = (int)k;
  }
  if (rng_kind && rng_hw(v)) return 2;
  static u32 x = 0x9e3779b9u;
  uint64_t t = rdtsc();
  u32 y = __atomic_add_fetch(&x, (u32)t ^ (u32)(t >> 29), __ATOMIC_RELAXED);
  y ^= y << 13; y ^= y >> 17; y ^= y << 5;
  *v = y;
  return 1;
}

/* ---- input: what the interrupts bring, for the run loop ---- */
static volatile u8 inq[4096];
static volatile u32 inq_head, inq_tail;
static void inq_push(int c) {
  u32 t = inq_tail;
  if (t - inq_head >= sizeof inq) return;
  inq[t % sizeof inq] = (u8)c;
  inq_tail = t + 1;
}
/* COM1's bytes into the queue: from its interrupt (CPU 0), the local APIC's
 * tick (no 8259s), and com1_put on any processor while it waits to send.
 * One at a time (the lock), with interrupts off so that CPU 0's own
 * interrupt never finds it held by the code it interrupted */
static volatile int com1_rx_lk;
static void com1_rx(void) {
  uintptr_t fl;
  __asm__ volatile("pushf; pop %0; cli" : "=r"(fl) : : "memory");
  while (__atomic_exchange_n(&com1_rx_lk, 1, __ATOMIC_ACQUIRE)) __builtin_ia32_pause();
  u8 l;
  for (int n = 0; n < 64 && (l = com1_lsr()) != 0xff && (l & 1); n++) {
    int c = inb(0x3F8);
    com1_bytes++;
    inq_push(c == '\r' ? '\n' : c);
  }
  __atomic_store_n(&com1_rx_lk, 0, __ATOMIC_RELEASE);
  if (fl & 0x200) __asm__ volatile("sti" : : : "memory");
}

/* scancode set 1 to ASCII, unshifted and shifted; Backspace is DEL, as an
 * xterm's is (the c4ix terminfo entry's kbs) */
static const char km_lo[128] = {
  0, 27, '1','2','3','4','5','6','7','8','9','0','-','=', 127, '\t',
  'q','w','e','r','t','y','u','i','o','p','[',']', '\n', 0, 'a','s',
  'd','f','g','h','j','k','l',';','\'','`', 0, '\\','z','x','c','v',
  'b','n','m',',','.','/', 0, '*', 0, ' ', 0 };
static const char km_hi[128] = {
  0, 27, '!','@','#','$','%','^','&','*','(',')','_','+', 127, '\t',
  'Q','W','E','R','T','Y','U','I','O','P','{','}', '\n', 0, 'A','S',
  'D','F','G','H','J','K','L',':','"','~', 0, '|','Z','X','C','V',
  'B','N','M','<','>','?', 0, '*', 0, ' ', 0 };
static int k_shift, k_ctrl, k_caps, k_e0, k_alt;
static volatile int kbd_to_gui;
/* The PC's own keys, whoever has the keyboard:
 *   Ctrl+Alt+Del   restart: C4IX shuts down (SIGTERM, as the power
 *                  button), then the PC resets; pressed again, at once
 *   Ctrl+Alt+F1    the text console on the screen, the keys to it
 *   Ctrl+Alt+F2    the display again */
static volatile int want_reboot, vt_text, vt_back;
static volatile int show_fps;
static int hv;                          /* --hv: VM 0 of the hypervisor (hv.c) */
static int or1k_solo;                   /* --or1k: Linux on OpenRISC the PC's only machine (pc/hvor1k.c, plan B's B1) */
static int hv_loud;
/* the PC's own network card (e1000.c) and the router behind it (nat.c, N4):
 * --no-nic leaves it alone; --nic-ip A.B.C.D/N,GW,DNS gives the address
 * DHCP would */
static int no_nic, nic_bits;
static u32 nic_ip, nic_gw, nic_dns;
/* --control-bridge[=A.B.C.D/N,GW,DNS]: VM 0 on the LAN (docs/c4pc-network.md,
 * "Bridged"), its address given or leased, as `vm net control bridge` */
static int ctl_bridge, ctl_bits;
static u32 ctl_ip, ctl_gw, ctl_dns;
static const char *ip_scan(const char *p, u32 *ip) {
  u32 v = 0;
  for (int k = 0; k < 4; k++) {
    u32 d = 0;
    if (*p < '0' || *p > '9') return 0;
    while (*p >= '0' && *p <= '9') d = d * 10 + (u32)(*p++ - '0');
    v = v << 8 | (d & 255);
    if (k < 3) { if (*p != '.') return 0; p++; }
  }
  *ip = v;
  return p;
}
static void nic_parse(const char *s) {
  u32 ip, gw = 0, dns = 0; int nb = 24;
  if (!(s = ip_scan(s, &ip))) return;
  if (*s == '/') { nb = 0; s++; while (*s >= '0' && *s <= '9') nb = nb * 10 + (*s++ - '0'); }
  if (*s == ',') { if (!(s = ip_scan(s + 1, &gw))) return; }
  if (*s == ',') { if (!ip_scan(s + 1, &dns)) return; }
  nic_ip = ip; nic_bits = nb; nic_gw = gw; nic_dns = dns;
}
static void ctl_parse(const char *s) {
  u32 ip0 = nic_ip, gw0 = nic_gw, dns0 = nic_dns; int nb0 = nic_bits;
  nic_ip = 0;
  nic_parse(s);
  ctl_ip = nic_ip; ctl_bits = nic_bits; ctl_gw = nic_gw; ctl_dns = nic_dns;
  nic_ip = ip0; nic_bits = nb0; nic_gw = gw0; nic_dns = dns0;
}
/* the PC's card (e1000.c, tulip.c): the first that pc_main's init finds */
const struct netcard *netcard;
static void nic_out(const u8 *f, u32 len) { netcard->send(f, len); }
/* the card watched (its watch: reset when a ring stops), from any processor */
static void nic_watch(i64 n) {
  if (netcard->watch(n)) {
    con_puts("c4pc: net: "); con_puts(netcard->name); con_puts(": "); con_puts(*netcard->reason); con_puts(": the card reset (");
    con_dec((i64)netcard->counts[CARD_RESETS]); con_puts(" since the boot)\n");
  }
}
/* the card looked at by a machine's processor (net.c, as it reads its
 * card or sends): CPU 0 runs VM 0 for long slices when it is busy -- under
 * a flood of broadcasts in QEMU, it came to the card once in 2 s, and took
 * 127 frames of 60,000 */
static int nic_take(void) {
  if (!router_on) return 0;
  int n = netcard->poll(net_lan_in);
  nic_watch(plat_now_ms());
  return n;
}
/* what the card has brought, to the router; its timers, a millisecond apart */
static void nic_poll(void) {
  static i64 t;
  if (!router_on) return;
  netcard->poll(net_lan_in);
  i64 n = plat_now_ms();
  if (n != t) { t = n; router_tick(n); dhcp_tick(n); nic_watch(n); }
}                     /* the hypervisor's messages on the screen too (its guests shutting down) */
static volatile int hv_detach;          /* Ctrl+Alt+Home: the screen VM 0's again */
void hv_init(machine *m, double mhz, int mmu_on, int w, int h);
int hv_run(void);
machine *hv_shown(machine *m0);
const u16 *hv_text(machine *m, int *cur);   /* a guest's text screen, if it shows one */
int hv_key(int c);                          /* a key for an attached text guest: 1 if it took it */
void hv_attach(int id);           /* Ctrl+Alt+F11: frames a second, on the screen (screen_fps) */
int hv_attached_info(const char **name, i64 *at);   /* the attached guest, 0 none */
int hv_appcur(void);                        /* its text screen wants ESC O cursor keys: 1, 0; -1 none shown */
static int reboot_after;              /* Ctrl+Alt+Del asked: the PC restarts when C4IX ends */
static volatile u8 scq[256];
static volatile u32 scq_head, scq_tail;
void mouse_byte(u8 b);
static void kbd_sc(u8 sc);
static void kbd_irq(void) {
  if (inb(0x64) & 0x20) { mouse_byte(inb(0x60)); return; }     /* the mouse's byte, after all */
  kbd_sc(inb(0x60));
}
/* a scancode of set 1: the 8042's, or Hyper-V's synthetic keyboard's
 * (pc/hvkbd.c, from the tick), as the 8042 would have given it */
static void kbd_sc(u8 sc) {
  if (kbd_to_gui) { u32 t = scq_tail; if (t - scq_head < sizeof scq) { scq[t % sizeof scq] = sc; scq_tail = t + 1; } return; }
  if (sc == 0xE0) { k_e0 = 1; return; }
  int up = sc & 0x80; sc &= 0x7f;
  int e0 = k_e0; k_e0 = 0;
  if (sc == 0x2A || sc == 0x36) { k_shift = !up; return; }
  if (sc == 0x1D) { k_ctrl = !up; return; }
  if (sc == 0x38) { k_alt = !up; return; }
  if (!up && k_ctrl && k_alt) {
    if (sc == 0x53) { want_reboot++; return; }
    if (sc == 0x3C && vt_text) { vt_text = 0; vt_back = 1; return; }
    if (sc == 0x47 && hv && hv_attached_info(0, 0)) { hv_detach = 1; return; }   /* Home: back to VM 0 from a text guest */
    if (sc == 0x3B) return;
  }
  if (up) return;
  if (sc == 0x3A) { k_caps = !k_caps; return; }
  /* the keys that are not characters, as an xterm sends them (the c4ix
   * terminfo entry's k* capabilities); the cursor keys and Home and End as
   * ESC O A ... while the screen they go to asks for that (ESC [ ? 1 h) */
  const char *seq = 0;
  if (e0 || (sc >= 0x47 && sc <= 0x53)) {
    int app = hv && hv_attached_info(0, 0) ? hv_appcur() : -1;
    if (app < 0) app = pcv.appcur;
    switch (sc) {
      case 0x48: seq = app ? "\033OA" : "\033[A"; break; case 0x50: seq = app ? "\033OB" : "\033[B"; break;
      case 0x4D: seq = app ? "\033OC" : "\033[C"; break; case 0x4B: seq = app ? "\033OD" : "\033[D"; break;
      case 0x47: seq = app ? "\033OH" : "\033[H"; break; case 0x4F: seq = app ? "\033OF" : "\033[F"; break;
      case 0x49: seq = "\033[5~"; break; case 0x51: seq = "\033[6~"; break;
      case 0x52: seq = "\033[2~"; break; case 0x53: seq = "\033[3~"; break;
      case 0x1C: inq_push('\n'); return;
      case 0x35: inq_push('/'); return;
      case 0x4A: inq_push('-'); return;
      case 0x4E: inq_push('+'); return;
    }
  } else if (sc >= 0x3B && sc <= 0x44) {
    static const char *const fk[10] = { "\033OP", "\033OQ", "\033OR", "\033OS", "\033[15~",
                                        "\033[17~", "\033[18~", "\033[19~", "\033[20~", "\033[21~" };
    seq = fk[sc - 0x3B];
  } else if (sc == 0x57) seq = "\033[23~";
  else if (sc == 0x58) seq = "\033[24~";
  else {
    char c = k_shift ? km_hi[sc] : km_lo[sc];
    if (!c) return;
    if (k_caps && c >= 'a' && c <= 'z') c -= 32;
    else if (k_caps && c >= 'A' && c <= 'Z' && k_shift) c += 32;
    if (k_ctrl && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= '_'))) c &= 0x1f;   /* [ \ ] ^ _ with the letters */
    else if (k_ctrl && c == '/') c = 0x1f;   /* as an xterm: / is _'s, 6 is ^'s */
    else if (k_ctrl && c == '6') c = 0x1e;
    if (k_alt) inq_push(27);              /* Alt: an ESC first, as an xterm's meta key does */
    inq_push(c);
    return;
  }
  if (seq) while (*seq) inq_push(*seq++);
}

/* ---- the keyboard to the display: while a program has the display's
 * keys (gui_attached), scancodes go to it as the page's keydown and keyup:
 * the DOM's keyCode, the character typed (0 for none) and the modifiers
 * (1 shift, 2 ctrl, 4 alt); COM1 stays the console's ---- */
int mouse_init(void);
int mouse_pending(void);
void mouse_poll(gui *g);
int screen_init(const void *mb, int w, int h, int nosvga);
int screen_modes(int *w, int *h, int n);
int screen_mode(int w, int h);
void screen_size(int *w, int *h);
void screen_show(gui *g);
void screen_console(const uint16_t *cells, int cur);
int gui_ring(gui *g);
u32 gui_flips(gui *g);
/* set 1 to keyCode: plain, and after E0 */
static const u8 kc[0x59] = {
  0, 27, 49, 50, 51, 52, 53, 54, 55, 56, 57, 48, 189, 187, 8, 9,
  81, 87, 69, 82, 84, 89, 85, 73, 79, 80, 219, 221, 13, 17, 65, 83,
  68, 70, 71, 72, 74, 75, 76, 186, 222, 192, 16, 220, 90, 88, 67, 86,
  66, 78, 77, 188, 190, 191, 16, 106, 18, 32, 20, 112, 113, 114, 115, 116,
  117, 118, 119, 120, 121, 144, 145, 36, 38, 33, 109, 37, 12, 39, 107, 35,
  40, 34, 45, 46, 0, 0, 0, 122, 123 };
static int g_shift, g_ctrl, g_alt, g_caps, g_e0;
static void key_event(gui *g, u8 sc) {
  if (sc == 0xE0) { g_e0 = 1; return; }
  int up = sc & 0x80, e0 = g_e0; sc &= 0x7f; g_e0 = 0;
  if (sc >= sizeof kc) return;
  int code = kc[sc];
  if (e0) {
    if (sc == 0x35) code = 111; else if (sc == 0x5B) code = 91;
    else if (sc == 0x2A || sc == 0x37) return;             /* PrtSc's fake shifts */
  }
  if (!code) return;
  if (code == 16) g_shift = !up;
  if (code == 17) g_ctrl = !up;
  if (code == 18) g_alt = !up;
  if (!up && g_ctrl && g_alt) {
    if (sc == 0x53) { want_reboot++; return; }                   /* Del, or the keypad's */
    if (sc == 0x3B) { vt_text = 1; return; }                     /* F1: the text console */
    if (sc == 0x3C) return;                                      /* F2: the display already */
    if (sc == 0x57) { show_fps = !show_fps; vt_back = 1; return; }  /* F11: frames a second */
    /* Home: back to VM 0 (hv.c) from an attached guest; with none, VM 0's
     * key (Machines lets go of a machine's view with it) */
    if (sc == 0x47 && hv && hv_attached_info(0, 0)) { hv_detach = 1; return; }
  }
  if (code == 20 && !up) g_caps = !g_caps;
  int ch = 0;
  if (!e0 && sc < 0x3A && sc != 0x1D && sc != 0x2A && sc != 0x36 && sc != 0x38) {
    ch = (u8)(g_shift ? km_hi[sc] : km_lo[sc]);
    if (g_caps && ch >= 'a' && ch <= 'z') ch -= 32;
    else if (g_caps && ch >= 'A' && ch <= 'Z' && g_shift) ch += 32;
    if (ch == '\n') ch = 10;
  } else if (e0 && sc == 0x1C) ch = 10;
  else if (e0 && sc == 0x35) ch = '/';
  gui_key(g, !up, code, ch, (g_shift ? 1 : 0) | (g_ctrl ? 2 : 0) | (g_alt ? 4 : 0));
}
/* after a slice: the keys and the mouse to the display, and what it drew
 * to the screen -- or, while no program has it (no ring, no frame flipped
 * this last second), the console's text screen */
static i64 display_ms;                  /* the time this takes, for -s */
u32 pc_screen_frames;                   /* the frames it showed: a present or flip new since the last (hv.c's report) */
static u32 counted; static gui *counted_g;
static void count_frame(gui *g) { u32 c, pr, ev, fl; gui_stats(g, &c, &pr, &ev, &fl); if (pr + fl != counted || g != counted_g) { counted = pr + fl; counted_g = g; pc_screen_frames++; } }
/* An attached guest's frame, put on the screen by the processor that drew
 * it, as it presents (gui.c's hook, under the device lock): the guest's
 * frames reach the screen whatever CPU 0 is doing, and display_tick finds
 * them there. A text console shown (F1), or VM 0's own display: as before */
gui *hv_attached_gui(void);
static void guest_frame(gui *g) {
  if (!hv || vt_text || vt_back || !gui_ring(g) || g != hv_attached_gui()) return;
  i64 t = plat_now_ms();
  count_frame(g);
  screen_show(g);
  display_ms += plat_now_ms() - t;
}
/* Full Screen's bar (docs/c4pc-hypervisor.md, "Machines"): across the top
 * of an attached guest's screen, for 4 s from its attach, and while the
 * pointer rests at the screen's top edge (half a second, then until it
 * leaves the bar), saying Ctrl+Alt+Home, with "Back to Machines": a click
 * there detaches (fs_click, gui.c's click hook, keeps it from the guest).
 * A program that has the pointer (relative motion) gets no top edge: the
 * banner and Ctrl+Alt+Home are its way back */
void screen_bar(const char *text);
int screen_bar_hit(int x, int y, gui *g);
int screen_bar_bottom(gui *g);
static int fs_swallow;
static int fs_click(gui *g, int x, int y, int b, int down) {
  if (b != 0) return 0;
  if (!down) { if (fs_swallow) { fs_swallow = 0; return 1; } return 0; }
  if (!hv || g != hv_attached_gui() || !screen_bar_hit(x, y, g)) return 0;
  fs_swallow = 1; hv_detach = 1;
  return 1;
}
static void fs_bar(gui *g) {
  static int on, ontop, was_id; static i64 top_since;
  const char *name = 0; i64 at = 0;
  int id = hv ? hv_attached_info(&name, &at) : 0;
  { extern int (*gui_click_hook)(gui *, int, int, int, int); gui_click_hook = fs_click; }
  if (!id || g != hv_attached_gui()) { if (on) screen_bar(0); on = ontop = 0; top_since = 0; was_id = 0; return; }
  if (id != was_id) { was_id = id; on = ontop = 0; top_since = 0; }
  i64 now = plat_now_ms();
  int px, py, shape = gui_pointer(g, &px, &py), locked = gui_locked(g);
  if (ontop) { if (locked || py > screen_bar_bottom(g)) ontop = 0; }
  else if (!locked && shape >= 0 && py <= 0) { if (!top_since) top_since = now; if (now - top_since >= 500) ontop = 1; }
  else top_since = 0;
  int want = now - at < 4000 || ontop;
  if (want && !on) {
    char t[96]; int n = 0;
    for (const char *s = name; *s && n < 40; s++) t[n++] = *s;
    for (const char *s = " (vm"; *s; s++) t[n++] = *s;
    t[n++] = (char)('0' + id % 10);
    for (const char *s = "): Ctrl+Alt+Home returns to Machines"; *s; s++) t[n++] = *s;
    t[n] = 0;
    screen_bar(t);
  } else if (!want && on) screen_bar(0);
  on = want;
}
static void display_tick_(machine *m);
/* under the device lock, when there is one: an attached guest's screen,
 * keys and mouse are its processor's too */
static void display_tick(machine *m) { if (eng_lock_fn) eng_lock_fn(1); display_tick_(m); if (eng_lock_fn) eng_lock_fn(-1); }
static void display_tick_(machine *m) {
  gui *g = m->gui;
  i64 t = plat_now_ms();
  kbd_to_gui = gui_attached(g) && !vt_text;
  while (scq_head != scq_tail) { u8 sc = scq[scq_head % sizeof scq]; scq_head++; key_event(g, sc); }
  if (vt_text) { kbd_to_gui = 0; screen_console(pcv.cells, vt_cursor(&pcv)); display_ms += plat_now_ms() - t; return; }
  if (vt_back) { vt_back = 0; g_ctrl = g_alt = 0; gui_redraw_all(g); }
  mouse_poll(g);
  gui_tick(g);
  if (hv) fs_bar(g);
  /* a mode asked for (the desktop's Settings): the screen in it, if it can be */
  { int w, h; if (gui_mode_request(g, &w, &h)) { int ok = screen_mode(w, h); screen_size(&w, &h); gui_mode_now(g, w, h); if (!ok) con_puts("c4pc: the screen has no such mode\n"); } }
  static u32 flips; static i64 flip_at = -100000;
  if (gui_flips(g) != flips) { flips = gui_flips(g); flip_at = t; }
  if (gui_ring(g) || t - flip_at < 1000) {
    count_frame(g);
    screen_show(g);
    /* the display's frames a second (its presents and flips: a game's,
     * or the desktop's, which draws the windowed ones'), a second at a time */
    if (show_fps) {
      static i64 fps_at; static u32 fps_n0; static int fps;
      u32 c, pr, ev, fl; gui_stats(g, &c, &pr, &ev, &fl);
      if (t - fps_at >= 1000) { fps = fps_at ? (int)((pr + fl - fps_n0) * 1000 / (u32)(t - fps_at)) : 0; fps_at = t; fps_n0 = pr + fl; }
      extern void screen_fps(int); screen_fps(fps);
    }
  }
  else {
    /* an attached guest with no display ring: its own text screen (hv.c) */
    int cur; const u16 *cells = hv ? hv_text(m, &cur) : 0;
    if (cells) screen_console(cells, cur); else screen_console(pcv.cells, vt_cursor(&pcv));
  }
  display_ms += plat_now_ms() - t;
}

/* ---- the CPU: GDT, IDT, PIC, PIT ---- */
#ifdef __x86_64__
/* boot64.S's isr_common: every register, then the vector, the error code and the CPU's frame */
struct regs { uint64_t r15, r14, r13, r12, r11, r10, r9, r8, rdi, rsi, rbp, rbx, rdx, rcx, rax, vec, err, eip, cs, eflags, rsp, ss; };
#define GATE_WORDS 4                    /* a long mode gate is 16 bytes */
#else
struct regs { u32 edi, esi, ebp, esp, ebx, edx, ecx, eax, vec, err, eip, cs, eflags; };
#define GATE_WORDS 2
#endif
static u32 gdt[6];
static struct { uint16_t lim; uintptr_t base; } __attribute__((packed)) gdtr, idtr;
static u32 idt[256 * GATE_WORDS];

static void pic_eoi(u32 irq) { if (irq >= 8) outb(0xA0, 0x20); outb(0x20, 0x20); }

void isr(struct regs *r) {
  /* the PC stopping: another processor's NMI is its park (ap.c ap_park_all) */
  if (r->vec == 2) { extern int ap_parking(void), ap_parker(void), plat_self(void); extern void ap_park_here(void); if (ap_parking()) { if (plat_self() != ap_parker()) ap_park_here(); return; } }
  if (r->vec < 32) {
    static const char *names[] = { "divide error", "debug", "NMI", "breakpoint", "overflow", "bound", "invalid opcode",
      "no FPU", "double fault", "FPU segment", "bad TSS", "no segment", "stack fault", "general protection",
      "page fault", "?", "x87 error", "alignment", "machine check", "SIMD" };
    { hvl l; hvt_begin(&l, "c4pc: CPU exception "); hvt_n(&l, (i64)r->vec); hvt_s(&l, " ("); hvt_s(&l, r->vec < 20 ? names[r->vec] : "?");
      hvt_s(&l, ") at eip "); hvt_x(&l, (uint64_t)r->eip); hvt_s(&l, ", error "); hvt_x(&l, (uint64_t)r->err); l.b[l.n] = 0;
      const char *why = l.b; for (int sp = 0; *why && sp < 4; why++) if (*why == ' ') sp++;   /* past "hvt SEQ MS cK " */
      /* in a guest's turn (pc/soft.h): that guest stopped, the PC goes on.
       * Not a double fault, an NMI or a machine check: the processor's own */
      if (r->vec != 2 && r->vec != 8 && r->vec != 18) {
        extern int soft_fail_slice(const char *); extern int plat_self(void);
        static char keep[32][128];           /* (the message outlives this frame: the jump leaves it) */
        int k = plat_self() & 31, n = 0;
        while (why[n] && n < 127) { keep[k][n] = why[n]; n++; }
        keep[k][n] = 0;
        soft_fail_slice(keep[k]);
      }
      hvt_fatal(why); }
    con_puts("\nc4pc: CPU exception ");
    con_dec(r->vec); con_puts(" ("); con_puts(r->vec < 20 ? names[r->vec] : "?");
    con_puts(") at eip "); con_hex((u32)r->eip); con_puts(", error "); con_hex((u32)r->err);
    con_puts(". Halting.\n");
    power_off(71);
  }
  /* the other processors' wake-up IPI (ap.c), and the local APIC's spurious one */
  if (r->vec == 240) { extern void lapic_eoi(void); lapic_eoi(); return; }
  if (r->vec == 255) return;
  /* no PIT (apic_clock): the local APIC's timer is the tick; COM1 read here,
   * the 8259s being quiet (a UART not there reads 0xff) */
  if (r->vec == 32 && apic_ticks) {
    extern void ap_tick(void), pc_lock_sample(void); extern void lapic_eoi(void);
    extern int hvkbd_on, hvkbd_poll(void);
    ticks++; pc_lock_sample(); ap_tick(); hvt_tick();
    if (hvkbd_on) hvkbd_poll();            /* Hyper-V's synthetic keyboard (W10.5) */
    { extern int hvmouse_on, hvmouse_poll(void); if (hvmouse_on) hvmouse_poll(); }   /* ... and mouse */
    if (have_com1) com1_rx();
    lapic_eoi();
    return;
  }
  /* Hyper-V's SINT2 (VMBus, pc/hyperv.c): auto-EOI, and its messages are polled */
  if (r->vec == 241) return;
  u32 irq = (u32)r->vec - 32;
  if (irq == 0) { extern void ap_tick(void), pc_lock_sample(void); extern int hvkbd_on, hvkbd_poll(void); ticks++; pc_lock_sample(); ap_tick(); hvt_tick(); if (hvkbd_on) hvkbd_poll(); { extern int hvmouse_on, hvmouse_poll(void); if (hvmouse_on) hvmouse_poll(); } }
  else if (irq == 1) kbd_irq();
  else if (irq == 12) { u8 st = inb(0x64); if (st & 1) { u8 b = inb(0x60); if (st & 0x20) mouse_byte(b); } }
  else if (irq == 4) com1_rx();
  else if (irq == 3 && have_com2) com2_rx();   /* the debugger's line */
  else if ((int)irq == acpi_irq) acpi_sci();   /* ACPI's: the power button (acpi.c) */
  else if (irq == 7 || irq == 15) {       /* spurious: no EOI for the one that did not happen */
    if (irq == 7) { outb(0x20, 0x0B); if (!(inb(0x20) & 0x80)) return; }
    else { outb(0xA0, 0x0B); if (!(inb(0xA0) & 0x80)) { outb(0x20, 0x20); return; } }
  }
  pic_eoi(irq);
}

static void idt_set(int n, void (*f)(void)) {
  uintptr_t a = (uintptr_t)f;
  idt[n * GATE_WORDS] = ((u32)a & 0xffff) | (0x08 << 16);
  idt[n * GATE_WORDS + 1] = ((u32)a & 0xffff0000) | 0x8E00;
#ifdef __x86_64__
  idt[n * GATE_WORDS + 2] = (u32)((uint64_t)a >> 32);
  idt[n * GATE_WORDS + 3] = 0;
#endif
}

#define STUBS(X) X(0) X(1) X(2) X(3) X(4) X(5) X(6) X(7) X(8) X(9) X(10) X(11) X(12) X(13) X(14) X(15) X(16) X(17) X(18) X(19) \
  X(32) X(33) X(34) X(35) X(36) X(37) X(38) X(39) X(40) X(41) X(42) X(43) X(44) X(45) X(46) X(47) X(240) X(241) X(255)
#define DECL(n) void isr##n(void);
STUBS(DECL)

static void cpu_init(void) {
  /* flat 4 GB code and data, ring 0 */
  gdt[0] = 0; gdt[1] = 0;
#ifdef __x86_64__
  gdt[2] = 0x0000ffff; gdt[3] = 0x00af9a00;   /* long mode code */
#else
  gdt[2] = 0x0000ffff; gdt[3] = 0x00cf9a00;
#endif
  gdt[4] = 0x0000ffff; gdt[5] = 0x00cf9200;
  gdtr.lim = sizeof gdt - 1; gdtr.base = (uintptr_t)gdt;
  gdt_load(&gdtr);
#define SET(n) idt_set(n, isr##n);
  STUBS(SET)
  idtr.lim = sizeof idt - 1; idtr.base = (uintptr_t)idt;
  __asm__ volatile("lidt %0" : : "m"(idtr));
  /* the 8259s: IRQ 0-7 at 0x20, 8-15 at 0x28 */
  outb(0x20, 0x11); outb(0xA0, 0x11);
  outb(0x21, 0x20); outb(0xA1, 0x28);
  outb(0x21, 0x04); outb(0xA1, 0x02);
  outb(0x21, 0x01); outb(0xA1, 0x01);
  outb(0x21, ~(1 | 2 | 4 | 16) & 0xff);   /* PIT, keyboard, the cascade, COM1 */
  outb(0xA1, 0xff);
  /* the PIT: channel 0, rate generator, 1193182 / 1193 ~ 1000 Hz */
  outb(0x43, 0x34); outb(0x40, 1193 & 0xff); outb(0x40, 1193 >> 8);
  /* the x87: every exception masked, rounding to double (fpu.c) */
  uint16_t cw = 0x027F;
  __asm__ volatile("fninit; fldcw %0" : : "m"(cw));
  /* the keyboard's buffer, emptied */
  for (int i = 0; i < 16 && (inb(0x64) & 1); i++) (void)inb(0x60);
}

/* another processor's (ap.c): the kernel's GDT and IDT, the x87 */
/* CPU 0 with nothing to do: hlt, until an interrupt -- or, on several
 * processors, another CPU's request (par.c), whose IPI ends it */
static void idle0(machine *m) {
  if (m->smp && m->smp->par) par_idle0(m->smp);
  else __asm__ volatile("sti; hlt");
}
void cpu_init_ap(void) {
  gdt_load(&gdtr);
  __asm__ volatile("lidt %0" : : "m"(idtr));
  uint16_t cw = 0x027F;
  __asm__ volatile("fninit; fldcw %0" : : "m"(cw));
}

/* ---- multiboot ---- */
struct mb_info { u32 flags, mem_lower, mem_upper, boot_device, cmdline, mods_count, mods_addr, syms[4], mmap_length, mmap_addr; };
struct mb_mod { u32 start, end, string, reserved; };

/* ---- the RAM above 4 GB ----
 * mem_upper (multiboot's) is the memory from 1 MB to the first hole, below
 * 4 GB; a PC with more has the rest above 4 GB (VirtualBox puts what is
 * over 3.5 GB there, VMware what is over 3 GB). The loader's memory map
 * (flags bit 6) says where: its RAM above 4 GB, in whole 2 MB pages, is
 * kept here before the heap is made over the loader's own information.
 * The x86-64 builds map it (2 MB pages, the boot's own tables: boot64.S
 * maps the low 4 GB) and give it to the heap as a second pool, for the
 * machines' arenas (pc/libc.c); the i486 build says what it leaves. */
enum { NHIGH = 16 };
static uint64_t high_at[NHIGH], high_len[NHIGH];
static int nhigh;
static uint64_t high_total;
static void high_find(struct mb_info *mb) {
  if (!(mb->flags & 0x40)) return;
  const u8 *p = (const u8 *)(uintptr_t)mb->mmap_addr, *e = p + mb->mmap_length;
  while (p + 24 <= e) {
    u32 sz, type; uint64_t at, len;
    memcpy(&sz, p, 4); memcpy(&at, p + 4, 8); memcpy(&len, p + 12, 8); memcpy(&type, p + 20, 4);
    if (type == 1 && at + len > (1ull << 32)) {
      uint64_t a = at < (1ull << 32) ? 1ull << 32 : at, z = at + len;
      a = (a + 0x1fffff) & ~0x1fffffull; z &= ~0x1fffffull;
      if (z > a && nhigh < NHIGH) { high_at[nhigh] = a; high_len[nhigh] = z - a; nhigh++; high_total += z - a; }
    }
    p += sz + 4;
  }
}
#ifdef __x86_64__
extern uint64_t boot_pdpt[512];
void pc_malloc_add(void *lo, void *hi);
/* mapped, and the heap's: the MB given it */
static u32 high_add(void) {
  uint64_t given = 0;
  for (int i = 0; i < nhigh; i++) {
    uint64_t a = high_at[i], z = a + high_len[i];
    if (z > (512ull << 30)) z = 512ull << 30;           /* the one PDPT's reach */
    uint64_t at;
    for (at = a; at < z; at += 2u << 20) {
      u32 g = (u32)(at >> 30);
      if (!(boot_pdpt[g] & 1)) {
        u8 *raw = malloc(8192);                         /* a page directory, 4 KB aligned */
        if (!raw) break;
        uint64_t *pd = (uint64_t *)(((uintptr_t)raw + 4095) & ~(uintptr_t)4095);
        memset(pd, 0, 4096);
        boot_pdpt[g] = (uint64_t)(uintptr_t)pd | 3;     /* present, writable */
      }
      ((uint64_t *)(uintptr_t)(boot_pdpt[g] & ~0xfffull))[(at >> 21) & 511] = at | 0x83;   /* 2 MB, writable */
    }
    z = at;
    __asm__ volatile("mov %%cr3, %%rax; mov %%rax, %%cr3" : : : "rax", "memory");
    /* in regions of under 2 GB: a heap block's size is 32 bits */
    for (; a < z; a += 0x7fe00000ull) {
      uint64_t e = z - a > 0x7fe00000ull ? a + 0x7fe00000ull : z;
      pc_malloc_add((void *)(uintptr_t)a, (void *)(uintptr_t)e);
      given += e - a;
    }
  }
  return (u32)(given >> 20);
}
#endif

static void on_byte(machine *m, int b) { (void)m; if (eng_lock_fn) eng_lock_fn(1); from_vm0 = 1; con_put(b); from_vm0 = 0; if (eng_lock_fn) eng_lock_fn(-1); }

/* the command line's words; one in double quotes may have spaces, and
 * \" \' \\ are " ' \ (GRUB's multiboot writes an argument with a space
 * so, and escapes those three: grub.cfg's -e "setup -u") */
static int split_args(char *s, char **argv, int max) {
  int n = 0;
  while (*s && n < max) {
    while (*s == ' ') s++;
    if (!*s) break;
    char *d = s; int q = 0;
    argv[n++] = d;
    while (*s && (q || *s != ' ')) {
      if (*s == '"') { q = !q; s++; continue; }
      if (*s == '\\' && (s[1] == '"' || s[1] == '\\' || s[1] == '\'')) s++;
      *d++ = *s++;
    }
    if (*s) s++;
    *d = 0;
  }
  return n;
}

/* --or1k (plan B's B1): Linux on OpenRISC 1000 (pc/hvor1k.c) the PC's
 * only machine, its kernel and 9p files the modules or1k-kernel, or1k-idx
 * and or1k-blob; its console COM1 and the screen, the keyboard and COM1
 * typing to it. -m: its memory (64 MB) */
static void or1k_out(void *ctx, int c) { (void)ctx; con_put(c); }
static void or1k_log(void *ctx, const char *s) { (void)ctx; con_puts(s); }
static void or1k_solo_run(or1kg_cfg *c, u32 mb) {
  c->mb = mb ? mb : 64; c->out = or1k_out; c->log = or1k_log;
  if (!c->kernel || !c->idx || !c->blob) { con_puts("c4pc: --or1k needs the modules or1k-kernel, or1k-idx and or1k-blob\n"); power_off(76); }
  con_puts("c4pc: Linux on OpenRISC 1000, "); con_dec(c->mb); con_puts(" MB\n");
  if (or1kg_boot(c)) { con_puts("c4pc: the OpenRISC machine did not boot\n"); power_off(77); }
  for (;;) {
    while (inq_head != inq_tail) { int k = inq[inq_head % sizeof inq]; inq_head++; or1kg_key(k); }
    i64 wake = 0;
    int st = or1kg_slice(4, &wake);
    con_flush();
    if (st == STOP_HALT) { con_puts("\nc4pc: the OpenRISC machine stopped\n"); power_off(0); }
    if (st == STOP_SLEEP)
      while (plat_now_ms() < wake && inq_head == inq_tail) __asm__ volatile("sti; hlt");
  }
}

/* c4pc's first line (version.h): its version, the machine's word and the
 * build's ("32-bit", "32-bit, x86-64": c4pc64.elf, "64-bit": c4pcw64.elf),
 * ", hypervisor" with --hv (read from the command line here, before it is
 * parsed), and the commit where the build was given one */
static int cmd_has_word(const char *s, const char *w) {
  while (*s) {
    while (*s == ' ') s++;
    const char *a = s, *b = w;
    while (*a && *a != ' ' && *a == *b) a++, b++;
    if (!*b && (!*a || *a == ' ')) return 1;
    while (*s && *s != ' ') s++;
  }
  return 0;
}
static void say_version(u32 magic, struct mb_info *mb) {
  int hvarg = magic == 0x2BADB002 && (mb->flags & 4) && cmd_has_word((const char *)(uintptr_t)mb->cmdline, "--hv");
  con_puts("c4pc: version " C4PC_VERSION " (");
#ifdef C4PC_W64
  con_puts("64-bit");
#elif defined(__x86_64__)
  con_puts("32-bit, x86-64");
#else
  con_puts("32-bit");
#endif
  if (hvarg) con_puts(", hypervisor");
  con_puts(")");
  if (C4PC_COMMIT[0]) { con_puts(" "); con_puts(C4PC_COMMIT); }
  con_puts("\n");
}

void pc_main(u32 magic, struct mb_info *mb) {
  /* multiboot2 (a UEFI machine's GRUB): its information read into v1's
   * form at once, into c4pc's own buffers (the heap is made over the
   * loader's), and ACPI's RSDP kept, which UEFI has in its own tables */
  static struct mb2_out mb2;
  int by_mb2 = 0;
  if (magic == MB2_MAGIC && mb2_read((const u8 *)mb, &mb2) == 0) {
    mb = (struct mb_info *)&mb2.v1; magic = 0x2BADB002; by_mb2 = 1;
    if (mb2.rsdp_len) { extern const u8 *acpi_rsdp_given; acpi_rsdp_given = mb2.rsdp; }
  }
  com1_init();
  vt_clear(&pcv, 0, 2000);
  cpu_init();
  say_version(magic, mb);
  con_puts(WB == 8 ? "c4pc: the 64-bit c4 machine on a PC\n" : "c4pc: the c4 machine on a PC\n");
  if (magic != 0x2BADB002) { con_puts("c4pc: not started by a multiboot loader\n"); power_off(72); }
  if (by_mb2) {
    con_puts(mb2.efi ? "c4pc: started by multiboot2, on UEFI\n" : "c4pc: started by multiboot2\n");
    /* what the firmware left: the map's usable runs, where the modules are */
    con_puts("c4pc: memory map's usable runs:");
    for (u32 k = 0; k < mb2.v1.mmap_length / sizeof mb2.map[0]; k++)
      if (mb2.map[k].type == 1 && mb2.map[k].len >= (1u << 20)) {
        con_puts(" "); con_hex((u32)mb2.map[k].at); con_puts("+"); con_dec((u32)(mb2.map[k].len >> 20)); con_puts("M");
      }
    con_puts("; modules:");
    for (u32 k = 0; k < mb2.v1.mods_count; k++) { con_puts(" "); con_hex(mb2.mods[k].start); con_puts("-"); con_hex(mb2.mods[k].end); }
    con_puts("\n");
  }

  /* memory: everything above the kernel and its modules, to the top of
   * what the loader says there is */
  u32 lo = (u32)(uintptr_t)_end;
  struct mb_mod *mods = (mb->flags & 8) ? (struct mb_mod *)(uintptr_t)mb->mods_addr : 0;
  u32 nmods = mods ? mb->mods_count : 0;
  for (u32 i = 0; i < nmods; i++) {
    if (mods[i].end > lo) lo = mods[i].end;
    u32 s = mods[i].string;
    if (s) { u32 e = s + (u32)strlen((char *)(uintptr_t)s) + 1; if (e > lo && s >= (u32)(uintptr_t)_end) lo = e; }
  }
  if (mb->flags & 4) { u32 s = mb->cmdline, e = s + (u32)strlen((char *)(uintptr_t)s) + 1; if (e > lo && s >= (u32)(uintptr_t)_end) lo = e; }
  u32 hi = 0x100000 + (mb->flags & 1 ? mb->mem_upper : 0) * 1024u;
  /* multiboot2 (UEFI): the firmware's holes may part the run from 1 MB from
   * the one GRUB put the modules in (OVMF: 1 MB + 7 MB, its own 1 MB at 8
   * MB, then the rest): the heap goes to the end of the usable run it starts
   * in, the map's runs that touch taken as one, below 4 GB */
  if (by_mb2) {
    uint64_t e = 0;
    for (int grew = 1; grew; ) {
      grew = 0;
      for (u32 k = 0; k < mb2.v1.mmap_length / sizeof mb2.map[0]; k++) {
        uint64_t a = mb2.map[k].at, z = a + mb2.map[k].len;
        if (mb2.map[k].type == 1 && a <= (e ? e : lo) && z > (e ? e : lo)) { e = z; grew = 1; }
      }
    }
    if (e > 0xfffff000ull) e = 0xfffff000ull;
    if (e > lo) hi = (u32)e;
  }
  if (hi <= lo + (4u << 20)) { con_puts("c4pc: too little memory\n"); power_off(73); }
  high_find(mb);
  pc_malloc_init((void *)(uintptr_t)lo, (void *)(uintptr_t)hi);
  con_puts("c4pc: "); con_dec((hi - lo) >> 20); con_puts(" MB free above the modules, ");
#ifdef __x86_64__
  u32 high_mb = high_add();
  if (high_mb) { con_dec(high_mb); con_puts(" MB above 4 GB (the machines' memory), "); }
#else
  u32 high_mb = 0;
  if (high_total) { con_dec((u32)(high_total >> 20)); con_puts(" MB above 4 GB left (the x86-64 entries use it), "); }
#endif
  hw_str("memory "); hw_num((hi >> 20) + high_mb); hw_str(" MB\n");
  con_dec(nmods); con_puts(" modules\n");

  __asm__ volatile("sti");

  /* the command line: the loader's own first word is the kernel's path */
  static char cmd[1024];
  cmd[0] = 0;
  if (mb->flags & 4) { const char *s = (const char *)(uintptr_t)mb->cmdline; size_t n = strlen(s); if (n > 1023) n = 1023; memcpy(cmd, s, n); cmd[n] = 0; }
  char *args[64]; int nargs = split_args(cmd, args, 64);
  u32 mb_arena = 0 /* all: below */; i64 maxc = -1; double mhz = -1 /* auto */; int stats = 0, nofpu = 0, fast = 0, realtime = 1, wc = 1, sound = 1, store = 1, store_create = 0, cdrom = 1, acpi = 1, clock_want = -1, no_pit = 0, mmu_on = 0, noaccel = 0, noosaccel = 0, gui_w = 0, gui_h = 0, cpus = 0, quantum = 0, vmware = 1, nosvga = 0, hv_nommu = 0;
  char *pargv[64]; int pargc = 0;
  int debug_com2 = 0, debug_wait = 0;
  int a = 0;
  if (nargs && args[0][0] != '-') a = 1;       /* the kernel's own name */
  for (; a < nargs; a++) {
    if (!strcmp(args[a], "-m") && a + 1 < nargs) { mb_arena = 0; for (char *p = args[++a]; *p; p++) mb_arena = mb_arena * 10 + (u32)(*p - '0'); }
    else if (!strcmp(args[a], "-c") && a + 1 < nargs) { maxc = 0; for (char *p = args[++a]; *p; p++) maxc = maxc * 10 + (*p - '0'); }
    else if (!strcmp(args[a], "-hz") && a + 1 < nargs && !strcmp(args[a + 1], "auto")) { mhz = -1; a++; }
    else if (!strcmp(args[a], "-hz") && a + 1 < nargs) { mhz = 0; for (char *p = args[++a]; *p; p++) mhz = mhz * 10 + (*p - '0'); }
    else if (!strcmp(args[a], "-s")) stats = 1;
    else if (!strcmp(args[a], "--no-fpu")) nofpu = 1;
    else if (!strcmp(args[a], "--debug") && a + 1 < nargs) {    /* the debugger (dbg.c): on COM2, the one line it may have */
      if (!strcmp(args[++a], "com2")) debug_com2 = 1;
      else { con_puts("c4pc: --debug "); con_puts(args[a]); con_puts(": only com2 on a PC\n"); }
    }
    else if (!strcmp(args[a], "--debug-wait")) debug_wait = 1;  /* ... and wait for it to say go */
    else if (!strcmp(args[a], "--debug-mouse")) { extern int mouse_debug; extern void (*gui_trace)(i32, const i32 *, int, int); mouse_debug = 1; gui_trace = trace_event; }
    else if (!strcmp(args[a], "--gui") && a + 1 < nargs) {      /* WxH: a display, by the BGA where GRUB set none */
      char *p = args[++a]; gui_w = 0; gui_h = 0;
      while (*p >= '0' && *p <= '9') gui_w = gui_w * 10 + (*p++ - '0');
      if (*p == 'x') p++;
      while (*p >= '0' && *p <= '9') gui_h = gui_h * 10 + (*p++ - '0');
    }
    else if (!strcmp(args[a], "--no-svga")) nosvga = 1;         /* the BGA or GRUB's framebuffer, not VMware's SVGA II */
    else if (!strcmp(args[a], "--soft-pointer")) { extern int screen_soft_pointer; screen_soft_pointer = 1; }
    else if (!strcmp(args[a], "--no-accel")) noaccel = 1;
    else if (!strcmp(args[a], "--no-osaccel")) noosaccel = 1;
    else if (!strcmp(args[a], "--fast")) fast = 1;
    else if (!strcmp(args[a], "--no-realtime")) realtime = 0;
    else if (!strcmp(args[a], "--no-wc")) wc = 0;
    else if (!strcmp(args[a], "--no-sound")) sound = 0;
    /* the sound card's lead past where it plays (aring.h: 40 ms), and the
     * mix's delay with it (snd.c: the lead + 20 ms) */
    else if (!strcmp(args[a], "--snd-lead") && a + 1 < nargs) {
      u32 ms = 0; for (char *p = args[++a]; *p >= '0' && *p <= '9'; p++) ms = ms * 10 + (u32)(*p - '0');
      if (ms < 10) ms = 10;
      if (ms > 150) ms = 150;
      ar_lead_frames = 44100 * ms / 1000; snd_live_latency_ms = ms + 20;
    }
    else if (!strcmp(args[a], "--store")) store_create = 1;      /* a blank ATA disk may become the store */
    else if (!strcmp(args[a], "--no-store")) store = 0;
    /* the disks' merged writes (dev.c): SECTORS a command at most, 0 none
     * merged (plan-fastdisk D5's measure); and a test's failed one, the Nth */
    /* ... and --blk-plug MS: a write that more could join waits up to MS for them
     * (5 by default; 0: none waits) */
    /* ... --blk-ncq N: N commands in flight on a disk at most (1, the default:
     * one at a time; NCQ, ahci.c: 8), and --blk-fail-ncq N: a test's queue error, by the
     * Nth command started beside another */
    else if ((!strcmp(args[a], "--blk-merge") || !strcmp(args[a], "--blk-fail-merge") || !strcmp(args[a], "--blk-plug") ||
              !strcmp(args[a], "--blk-ncq") || !strcmp(args[a], "--blk-fail-ncq")) && a + 1 < nargs) {
      extern u32 blk_merge_most, blk_fail_merge, blk_plug_ms, blk_ncq_most, ahci_fail_ncq;
      int k = !strcmp(args[a], "--blk-fail-merge") ? 1 : !strcmp(args[a], "--blk-plug") ? 2 :
              !strcmp(args[a], "--blk-ncq") ? 3 : !strcmp(args[a], "--blk-fail-ncq") ? 4 : 0;
      u32 v = 0; for (char *p = args[++a]; *p >= '0' && *p <= '9'; p++) v = v * 10 + (u32)(*p - '0');
      if (k == 1) blk_fail_merge = v; else if (k == 2) blk_plug_ms = v; else if (k == 3) blk_ncq_most = v;
      else if (k == 4) ahci_fail_ncq = v; else blk_merge_most = v;
    }
    else if (!strcmp(args[a], "--no-cdrom")) cdrom = 0;      /* the CD drives left be (cdrom.c): a session libjs can match */
    else if (!strcmp(args[a], "--as-libjs")) world_as_libjs = 1; /* WHOST says libjs (dev.c): a C4IX session libjs's byte for byte */
    else if (!strcmp(args[a], "--hv")) hv = 1;                  /* the hypervisor: this machine VM 0 (hv.c) */
    else if (!strcmp(args[a], "--hv-nommu")) hv_nommu = 1;      /* ... and VM 0 without the MMU: for tests (below) */
    else if (!strcmp(args[a], "--hv-trace") && a + 1 < nargs && args[a + 1][0] >= '0' && args[a + 1][0] <= '3') hvt_level = args[++a][0] - '0';   /* the trace's level (hvt.h) */
    else if (!strcmp(args[a], "--hv-trace-test")) { extern int hvt_test; hvt_test = 1; }   /* vm trace fatal may stop the PC: test-c4pc-hvtrace */
    else if (!strcmp(args[a], "--halt-off")) halt_off = 1;       /* a stop of c4pc's own powers off after its reason is painted */
    else if (!strcmp(args[a], "--or1k")) or1k_solo = 1;         /* (hidden) Linux on OpenRISC, the modules' or1k-* */
    else if (!strcmp(args[a], "--no-nic")) no_nic = 1;          /* the PC's network card left alone (e1000.c) */
    else if (!strcmp(args[a], "--nic-ip") && a + 1 < nargs) nic_parse(args[++a]);   /* A.B.C.D/N,GW,DNS: not DHCP's */
    else if (!strncmp(args[a], "--control-bridge", 16) && (!args[a][16] || args[a][16] == '=')) {
      ctl_bridge = 1;                                        /* VM 0 on the LAN, leased or =A.B.C.D/N,GW,DNS */
      if (args[a][16] == '=') ctl_parse(args[a] + 17);
    }
    else if (!strcmp(args[a], "--no-vmware")) vmware = 0;    /* VMware's backdoor left be (vmware.c) */
    else if (!strcmp(args[a], "--vmware-lb")) vmware = 2;    /* ... its messages 4 bytes at a time, no high-bandwidth port */
    else if (!strcmp(args[a], "--no-acpi")) acpi = 0;        /* ACPI left be (acpi.c): off by the fixed ports, no power button */
    else if (!strcmp(args[a], "--debug-sound")) { extern void (*hda_log)(const char *); hda_log = con_puts; }
    else if (!strcmp(args[a], "--no-pit")) no_pit = 1;     /* as a machine with none: the local APIC's timer (W10.3) */
    else if (!strcmp(args[a], "--clock") && a + 1 < nargs) { a++; clock_want = !strcmp(args[a], "tsc") ? 1 : !strcmp(args[a], "pit") ? 0 : !strcmp(args[a], "vmware") ? 2 : -1; }
    else if (!strcmp(args[a], "--mmu")) mmu_on = 1;
    else if (!strcmp(args[a], "--all-memory")) mmu_all_memory = 1;   /* memory past 768 MB kept, with no user window (mmu.c fit_window) */
    /* several processors (smp.c, par.c): the PC's own, one each, or taking
     * turns on this one where it has no more; all, as many as it has */
    else if (!strcmp(args[a], "--cpus") && a + 1 < nargs) {
      a++; cpus = 0;
      if (!strcmp(args[a], "all")) cpus = 32;
      else for (char *p = args[a]; *p; p++) cpus = cpus * 10 + (*p - '0');
    }
    else if (!strcmp(args[a], "-q") && a + 1 < nargs) { quantum = 0; for (char *p = args[++a]; *p; p++) quantum = quantum * 10 + (*p - '0'); }
    else if (!strcmp(args[a], "--no-mmu")) mmu_on = 0;
    else if (!strcmp(args[a], "--")) { a++; break; }
    else break;
  }

  if (acpi) acpi_init(con_puts);       /* the power button's and off's registers (acpi.c) */
  if (have_com1) con_puts(com1_fifo ? "c4pc: COM1: a 16550A, its FIFOs on\n" : "c4pc: COM1: no FIFO (one byte held, a 16450's): a byte typed while c4pc is busy may be lost; overruns are counted\n");
  int pit_ok = !no_pit && pit_counts();
  con_puts(no_pit ? "c4pc: the PIT: not used (--no-pit)\n" : pit_ok ? "c4pc: the PIT: counting\n" : "c4pc: the PIT: not counting (none there?)\n");
  { const char *how = pit_ok ? clock_init(clock_want == 2 ? -1 : clock_want) : apic_clock();
    con_puts("c4pc: the clock: "); con_puts(how);
    if (tsc_per_ms) { con_puts(", "); con_dec(tsc_per_ms / 1000); con_puts(" MHz"); }
    con_puts("\n"); }
  wall_init();                         /* the date, from the RTC (plat_wall) */

  /* the modules: the program, the drives, the input, the faces (c4fonts.tar:
   * font.c; with none the display draws in the one compiled in) */
  drive *drives[16]; int nd = 0;
  u8 *img = 0; u32 img_len = 0;
  const char *img_name = "c4pc.c4r", *img_path = img_name;   /* ... and as the loader named it: the debugger's client reads it */
  u8 *in = 0; u32 in_len = 0; int have_in = 0;
  or1kg_cfg ocfg; memset(&ocfg, 0, sizeof ocfg);
  for (u32 i = 0; i < nmods; i++) {
    u8 *p = (u8 *)(uintptr_t)mods[i].start; u32 n = mods[i].end - mods[i].start;
    char *s = mods[i].string ? (char *)(uintptr_t)mods[i].string : "";
    /* QEMU passes the whole "-initrd" item as the string: the path, then words */
    char *w[8]; static char buf[16][256];
    size_t sl = strlen(s); if (sl > 255) sl = 255;
    memcpy(buf[i & 15], s, sl); buf[i & 15][sl] = 0;
    int nw = split_args(buf[i & 15], w, 8);
    const char *kind = nw > 1 ? w[1] : nw ? w[0] : "";
    if (!strcmp(kind, "drive") && nd < 16) {
      drive *d = drive_new(0);
      if (nw > 2 && !strcmp(w[2], "rw")) { d->writable = 1; d->sink = 0; }
      int k = drive_add_tar(d, p, n);
      d->kind = nd ? "tar" : "boot"; d->size_kb = d->used_kb = n >> 10;
      con_puts("c4pc: drive "); con_dec(nd); con_puts(": "); con_dec(k); con_puts(" files, ");
      con_dec(n >> 10); con_puts(" KB\n");
      drives[nd++] = d;
    } else if (!strcmp(kind, "stdin")) { in = p; in_len = n; have_in = 1; }
    else if (!strcmp(kind, "fonts")) {
      int k = font_add_tar(p, n);
      con_puts("c4pc: fonts: "); con_dec(k); con_puts(" faces, "); con_dec(n >> 10); con_puts(" KB\n");
    }
    else if (!strcmp(kind, "or1k-kernel")) { ocfg.kernel = p; ocfg.kernel_len = n; }
    else if (!strcmp(kind, "or1k-idx")) { ocfg.idx = p; ocfg.idx_len = n; }
    else if (!strcmp(kind, "or1k-blob")) { ocfg.blob = p; ocfg.blob_len = n; }
    else if (!img) {
      img = p; img_len = n;
      const char *nm = nw ? w[0] : "c4pc.c4r";
      const char *sl2 = strrchr(nm, '/');
      img_name = sl2 ? sl2 + 1 : nm;
      img_path = nm;
    }
  }
  if (or1k_solo) or1k_solo_run(&ocfg, mb_arena);
  if (!img) { con_puts("c4pc: no program: give one as the first module\n"); power_off(74); }
  if (!nd) drives[nd++] = drive_new(0);
  /* a writable drive keeps what is written in RAM: the drive itself is
   * the copy (a sink that does nothing makes it writable) */
  extern void ram_sink(drive *, const char *, blob *);
  for (int i = 0; i < nd; i++) if (drives[i]->writable) drives[i]->sink = ram_sink;
  /* drive 1 kept on a disk (store.c), where C4IX's persist saves, as the
   * page keeps it in IndexedDB: the store's disk, or with --store a blank
   * one made one */
  if (store && nd < 16) {
    extern drive *store_open(int, void (*)(const char *), char *, u32);
    char what[128];
    drive *sd = store_open(store_create, con_puts, what, sizeof what);
    if (sd) {
      for (int i = nd; i > 1; i--) drives[i] = drives[i - 1];
      drives[1] = sd; nd++;
      con_puts("c4pc: drive 1: "); con_puts(what); con_puts("\n");
    }
  }
  /* the IDE controller's DMA (pc/ata.c), for the CD drives and disks below */
  { extern const char *ide_pci_init(void); const char *dma = ide_pci_init();
    if (dma) { con_puts("c4pc: disks and CDs by "); con_puts(dma); con_puts("\n"); } }
  /* the CD drives (cdrom.c), from drive 2 on: drive 1 is the store's
   * place (persist's), an empty read-only one where there is no store */
  /* Hyper-V's synthetic SCSI controller (pc/storvsc.c): a Generation 2
   * VM's disks and DVD drive, which has no IDE (plan-hvweb W10.4) */
  { extern int storvsc_init(void (*)(const char *)); extern const char *storvsc_why;
    if (storvsc_init(con_puts) > 0) { con_puts("c4pc: "); con_puts(storvsc_why); con_puts("\n"); } }
  /* ... and its synthetic keyboard (pc/hvkbd.c, W10.5), where there is no
   * 8042 (its status port reads 0xff): a Generation 1 VM keeps the 8042's */
  if (inb(0x64) == 0xff) {
    extern int hvkbd_init(void); extern const char *hvkbd_why; extern void (*hvkbd_sink)(u8);
    hvkbd_sink = kbd_sc;
    int r = hvkbd_init();
    if (r != 0) { con_puts("c4pc: keyboard: "); con_puts(hvkbd_why); con_puts("\n"); }
    /* ... and its synthetic mouse (pc/hvmouse.c): Generation 2's pointer */
    { extern int hvmouse_init(void); extern const char *hvmouse_why;
      if (hvmouse_init() != 0) { con_puts("c4pc: mouse: "); con_puts(hvmouse_why); con_puts("\n"); } }
  }
  {
    drive *cds[4]; int nc = 0;
    if (cdrom) cdrom_find(cds, &nc, 4, nd < 2 ? 2 : nd, con_puts);
    if (cdrom) {
      extern int storvsc_ncd(void), storvsc_cd_rd(void *, u32, u32, u8 *); extern void *storvsc_cd(int, u32 *, const char **);
      for (int k = 0; k < storvsc_ncd() && nc < 4; k++) {
        u32 blocks; const char *what; void *c = storvsc_cd(k, &blocks, &what);
        if (!blocks) continue;                    /* no disc in it */
        con_puts("c4pc: drive "); con_dec((u32)((nd < 2 ? 2 : nd) + nc)); con_puts(": "); con_puts(what);
        con_puts(", "); con_dec(blocks / 512); con_puts(" MB\n");
        cds[nc++] = cdrom_image(storvsc_cd_rd, c, blocks, what);
      }
    }
    if (nc && nd < 2) { drive *e = drive_new(0); e->kind = "none"; drives[nd++] = e; }
    for (int i = 0; i < nc && nd < 16; i++) drives[nd++] = cds[i];
  }
  /* VMware's (vmware.c): its shared folders and clipboard, a drive after
   * the CDs */
  if (vmware && vmw_detect(vmware == 2)) {
    /* the clock: the host's, on VMware (or --clock vmware: QEMU's vmport) */
    uint64_t us;
    u32 ha, hb, hc, hd;
    cpuid_(0x40000000u, &ha, &hb, &hc, &hd);
    int on_vmware = hb == 0x61774d56u && hc == 0x4d566572u && hd == 0x65726177u;   /* "VMwareVMware" */
    if ((clock_want == 2 || (clock_want < 0 && on_vmware)) && vmw_host_us(&us)) {
      vmw_ms0 = plat_now_ms(); vmw_us0 = us; clock_vmw = 1;
      con_puts("c4pc: the clock: VMware's host time (its TSC is the VM's apparent time)\n");
    } else if (clock_want == 2) {
      extern u32 vmw_time_regs[4];
      con_puts("c4pc: the clock: VMware's host time asked for, not given: GETTIMEFULL EAX EBX EDX ESI");
      for (int k = 0; k < 4; k++) { con_puts(" "); con_dec(vmw_time_regs[k]); }
      con_puts("\n");
    }
    if (nd < 2) { drive *e = drive_new(0); e->kind = "none"; drives[nd++] = e; }
    if (nd < 16) {
      drives[nd++] = vmw_drive();
      con_puts("c4pc: drive "); con_dec(nd - 1); con_puts(": VMware's, its shared folders (hgfs/) and clipboard\n");
    }
  }
  /* the IDE disks but the store's, as block devices (ata.c), then the
   * SATA ones (ahci.c), the virtio ones (virtio.c) and Hyper-V's
   * (storvsc.c), for C4IX's own filesystem (docs/c4ix-ext2.md) */
  static blkdev *blks[8]; int nblk = 0;
  {
    extern int ata_find(blkdev **, int *, int, u32, int);
    extern int ahci_find(blkdev **, int *, int, void (*)(const char *));
    extern u32 store_io; extern int store_slave;
    ata_find(blks, &nblk, 8, store_io, store_slave);
    ahci_find(blks, &nblk, 8, con_puts);
    { extern int virtio_find(blkdev **, int *, int, void (*)(const char *)); virtio_find(blks, &nblk, 8, con_puts); }
    { extern void storvsc_disks(blkdev **, int *, int); storvsc_disks(blks, &nblk, 8); }
    for (int i = 0; i < nblk; i++) {
      con_puts("c4pc: block device "); con_dec(i); con_puts(": "); con_puts(blks[i]->what);
      con_puts(", "); con_dec(blks[i]->sectors / 2048); con_puts(" MB\n");
      hw_str("disk "); hw_num(blks[i]->sectors / 2048); hw_str(" MB, "); hw_str(blks[i]->what); hw_str("\n");
    }
  }

  pargv[pargc++] = (char *)img_name;
  for (; a < nargs && pargc < 63; a++) pargv[pargc++] = args[a];

  /* the clock. Scripted (a stdin module) or --fast, libjs's 20 MHz, so
   * that a run is cycle for cycle libjs's; at the keyboard, unless -hz
   * names one, what this PC keeps up with (engine.c machine_kips): the
   * loop's rate (measured: within a fifth of C4IX's own, under KVM and
   * under TCG), less a quarter, so that the clock mostly keeps time; a
   * machine that falls behind its clock only runs slow */
  int paced = !have_in && !fast;
  if (mhz < 0 && !paced) mhz = 20;
  if (mhz < 0) {
    u32 sz = 16u << 20;                 /* the scratch arena, freed again */
    while (sz > (1u << 20) && sz + (2u << 20) > pc_heap_free_bytes) sz >>= 1;
    u32 k = machine_kips(100, sz);
    u32 hz = (u32)((i64)k * CLOCK_SHARE / 100000);    /* MHz */
    if (hz < 2) hz = 2;
    if (hz > 1000) hz = 1000;
    mhz = hz;
    con_puts("c4pc: "); con_dec(k / 1000); con_puts("M c4 instructions a second here, so a ");
    con_dec(hz); con_puts(" MHz clock (-hz N to choose)\n");
  }
  /* the arena: -m's, or as much of the PC's memory as a power of two
   * fits in, leaving c4pc 160 MB of its own (the drives' unpacked files, 96
   * MB at most; the display's buffers; swap's pages where there is no
   * swap partition), at most 1 GB: C4IX's user window goes above it, and
   * ends by 2 GB (src/c4ix/mmu.c mmu_wbase) */
  int mem_all = !mb_arena;
  if (mem_all) {
    extern u32 pc_heap_free_bytes;
    u32 room = pc_heap_free_bytes >> 20;
    room = room > 160 + 32 ? room - 160 : 32;
    mb_arena = 32;
    /* the 64-bit word's MMU reaches 1 GB of addresses, the window's end
     * among them: 512 MB of memory there (c4ix.h MMU_UWIN_LAST) */
    while (mb_arena * 2 <= room && mb_arena < (WB == 8 ? 512u : 1024u)) mb_arena *= 2;
    /* the hypervisor's VM 0: a quarter of it, at most 256 MB, the rest the guests' */
    /* VM 0's programs reach the hypervisor's window only as root: the MMU's
     * IOPM gives it to root alone (c4pc's mmu.c low_ok, C4IX's mmu_iopm).
     * A VM 0 with no MMU has no user mode at all, and every program it runs
     * could start, stop, type at or give disks to its machines. So --hv
     * wants --mmu (every GRUB entry has both); --hv-nommu is for a test that
     * means it (test-c4pc-answerbuf: a plain VM 0) */
    if (hv && !mmu_on && !hv_nommu)
      plat_fatal("c4pc: --hv needs --mmu: without it every program in VM 0 could command the hypervisor "
                 "(--hv-nommu, for tests, runs it so all the same)");
    if (hv) { u32 c = room / 4 > 256 ? 256 : room / 4; while (mb_arena > 64 && mb_arena > c) mb_arena /= 2; }
  }
  machine *m = machine_new(mb_arena << 20, drives, nd, mhz);
  m->on_byte = on_byte;
  pcv.reply = pcv_reply; pcv.ctx = m;   /* the console answers VM 0 (ESC [ 6 n) */
  m->tty = !have_in;                    /* the keyboard and COM1, echoed (INFO's C4I_TTY); not a scripted stdin */
  m->no_fpu = nofpu;
  if (noaccel) m->accel = 0;
  if (noosaccel) m->osaccel = 0;
  if (mmu_on) mmu_new(m);
  for (int i = 0; i < nblk; i++) m->blk[m->nblk++] = blks[i];
  host_blks = blks; host_nblk = nblk;
  /* swap: the first block device's partition of type 82h (c4si makes one; any disk: IDE, SATA, virtio),
   * else the host's memory, 256 MB of it, or with all the memory
   * C4IX's, as much as c4pc can spare */
  {
    static u8 mbr[512];
    int got = 0;
    for (int i = 0; i < nblk && !got; i++) {
      blkdev *b = blks[i];
      if (b->rw(b, 0, 0, 1, mbr) || mbr[510] != 0x55 || mbr[511] != 0xAA) continue;
      for (int k = 0; k < 4 && !got; k++) {
        u8 *e = mbr + 446 + 16 * k;
        u32 lba = e[8] | (u32)e[9] << 8 | (u32)e[10] << 16 | (u32)e[11] << 24;
        u32 n = e[12] | (u32)e[13] << 8 | (u32)e[14] << 16 | (u32)e[15] << 24;
        if (e[4] != 0x82 || n < 2048 || lba >= b->sectors || n > b->sectors - lba) continue;
        dev_swap_disk(m, b, lba, n);
        got = 1;
        con_puts("c4pc: swap on block device "); con_dec(i); con_puts("'s partition "); con_dec(k + 1);
        con_puts(", "); con_dec(n / 2048); con_puts(" MB\n");
      }
    }
    /* -m N: 256 MB, as libjs's (the tests hold c4pc's boot to its, byte
     * for byte); all the memory C4IX's: what c4pc can spare */
    if (!got && mem_all) {
      extern u32 pc_heap_free_bytes;
      u32 spare = pc_heap_free_bytes > (128u << 20) ? (pc_heap_free_bytes - (128u << 20)) / 4096 : 0;
      m->dv->swap_slots = spare < 196608 ? spare : 196608;   /* to 768 MB, the largest user window (plan-bigva B1) */
    }
  }
  pc_m = m;
  /* the display: the SVGA, the BGA or GRUB's framebuffer (screen.c), at
   * --gui's size or GRUB's */
  if (screen_init(mb, gui_w, gui_h, nosvga)) {
    { extern void screen_halt_font(void); screen_halt_font(); }   /* the letters a stop paints its reason in */
    int w, h; screen_size(&w, &h);
    { extern void screen_describe(void); screen_describe(); }
    if (wc) { extern const char *screen_wc(void); con_puts("c4pc: the framebuffer: "); con_puts(screen_wc()); con_puts("\n"); }
    m->gui = gui_new(m, w, h);
    /* the modes it has, for the desktop's Settings (gui.c MODE) */
    {
      int mw[32], mh[32], n = screen_modes(mw, mh, 32);
      gui_set_modes(m->gui, mw, mh, n, w, h);
      con_puts("c4pc: screen modes");
      for (int i = 0; i < n; i++) { con_puts(" "); con_dec(mw[i]); con_puts("x"); con_dec(mh[i]); }
      con_puts("\n");
    }
    dbg_m = m;
    int mouse = mouse_init();
    if (mouse) outb(0xA1, (u8)(inb(0xA1) & 0xEF));   /* IRQ 12 (the SCI's may be unmasked: acpi.c) */
    int vmouse = mouse && vmw_mouse_init();
    int vbmouse = mouse && !vmouse && vbox_mouse_init();
    con_puts("c4pc: a display of "); con_dec(w); con_puts(" x "); con_dec(h);
    hw_str("display "); hw_num(w); hw_str(" x "); hw_num(h); hw_str("\n");
    con_puts(vmouse ? ", and VMware's absolute mouse (the pointer leaves at the edge)\n" :
             vbmouse ? ", and VirtualBox's absolute mouse (the pointer leaves at the edge)\n" : mouse ? ", and a mouse\n" : ", and no mouse\n");
    pcv.mirror = 0;                     /* graphics: the VGA's text is not shown */
    screen_console(pcv.cells, vt_cursor(&pcv));
    if (hv) { hv_init(m, (double)m->cycles_per_ms / 1000, mmu_on, w, h); extern void (*gui_frame_hook)(gui *); gui_frame_hook = guest_frame; }
  }
  /* the sound card (snd.c), at the keyboard, on a Sound Blaster 16 (sb16.c):
   * scripted or --fast, the machine's clock is not the one it would play to */
  if (paced && sound) {
    snd *s = snd_new(m, 44100, 1);
    const char *how = sb16_init(s);
    if (!how && (how = hda_init(s))) audio_poll = hda_poll;
    /* the Ensoniq AudioPCI: VMware's ES1371 for many guest types (es137x.c) */
    { extern const char *es137x_init(snd *); extern void es137x_poll(void);
      if (!how && (how = es137x_init(s))) audio_poll = es137x_poll; }
    if (how) audio_stop = audio_poll == hda_poll ? hda_stop : audio_poll == sb16_poll ? sb16_stop : es137x_stop;
    if (how) { m->snd = s; audio_on = 1; con_puts("c4pc: sound: "); con_puts(how); con_puts("\n"); hw_str("sound "); hw_str(how); hw_str("\n"); }
    else {
      extern const char *hda_why, *es137x_why;
      con_puts("c4pc: no sound: no Sound Blaster 16 at 220h or 240h; "); con_puts(hda_why);
      con_puts("; "); con_puts(es137x_why); con_puts("\n");
    }
  }
  /* the PC's own network card (e1000.c; else tulip.c, Hyper-V's legacy
   * one; else netvsc.c, Hyper-V's synthetic one over VMBus) behind the
   * router (nat.c): the hypervisor's machines' way out
   * (docs/c4pc-network.md, N4) */
  if (hv && !no_nic) {
    static const struct netcard *const cards[] = { &e1000_card, &tulip_card, &netvsc_card };
    const char *how = 0;
    for (int k = 0; k < 3 && !how; k++) if ((how = cards[k]->init())) netcard = cards[k];
    if (how) {
      con_puts("c4pc: net: "); con_puts(how); con_puts("\n");
      hw_str("nic "); hw_str(how); hw_str("\n");
      router_log = con_puts;
      /* the card is the LAN's way out (net.c): the router's outside and
       * the bridged machines (vm net) share it */
      net_card_mac = netcard->mac;
      net_card_fn = nic_out;
      net_promisc_fn = netcard->promisc;
      net_card_poll_fn = nic_take;
      net_card_info_fn = netcard->info;
      dhcp_out_fn = net_lan_from_router;
      dhcp_changed_fn = net_dhcp_changed;
      dhcp_log_fn = con_puts;
      router_start(netcard->mac, net_lan_from_router, nic_ip, nic_bits, nic_gw, nic_dns);
      if (ctl_bridge) {
        net_set_mode(0, 1, ctl_ip, ctl_bits, ctl_gw, ctl_dns, "control");
        con_puts(ctl_ip ? "c4pc: net: the control machine bridged onto the LAN, its address given\n"
                        : "c4pc: net: the control machine bridged onto the LAN, its address by DHCP\n");
      }
      par_poll_fn = nic_poll;
    } else {
      con_puts("c4pc: no network card of its own: "); con_puts(*e1000_card.why);
      con_puts("; "); con_puts(*tulip_card.why); con_puts("; "); con_puts(*netvsc_card.why); con_puts("\n");
    }
  }
  /* the processors: the PC's others started (ap.c), each the machine's
   * CPU on a processor of its own (par.c); with none, the machine's CPUs
   * take turns on this one (smp.c) */
  /* Under the hypervisor every processor is started: VM 0's CPUs on the
   * first (--cpus N; 2 of 4 or more when it does not say, else 1), the
   * machines on the rest (hv.c hv_pool). The user: the control needs
   * little, the machines want the processors */
  int par = 0, vm0 = 1, npc = 1;
  if (cpus > 1 || hv) {
    extern int ap_start(int, const char **);
    const char *why = "";
    int n = 1;
    u32 mbl = (u32)(uintptr_t)mb;
    if (mbl + sizeof *mb > 0x7000 && mbl < 0x8000) why = "the loader's information is where the processors would start";
    else n = ap_start(hv ? 32 : cpus, &why);
    npc = n;
    vm0 = !hv ? n : cpus >= 1 ? (cpus < n ? cpus : n) : n >= 4 ? 2 : 1;
    if (vm0 > 1) {
      smp_new(m, vm0, quantum);
      par = 1;
      con_puts("c4pc: "); con_dec(vm0); con_puts(" processors, each the machine's CPU on one of the PC's own\n");
    } else if (cpus > 1) {
      smp_new(m, cpus, quantum);
      con_puts("c4pc: "); con_dec(cpus); con_puts(" CPUs taking turns on this processor ("); con_puts(why); con_puts(")\n");
    }
    if (hv) { extern void hv_pool(int, int); hv_pool(vm0, npc); }
  }
  int c4on = par || (hv && npc > vm0) ? npc : 1;
  host_c4on = c4on;
  if (have_in) { for (u32 i = 0; i < in_len; i++) kbd_push(m, in[i]); m->rx_eof = 1; }
  con_puts("c4pc: "); con_dec(m->size >> 20); con_puts(mmu_on ? " MB arena with an MMU" : " MB arena");
  con_puts(mem_all ? " (the PC's memory but c4pc's own; -m N for less), running " : ", running ");
  con_puts(img_name); con_puts("\n");
  if ((uint64_t)(uintptr_t)m->u8 >> 32) con_puts("c4pc: its arena is above 4 GB\n");
  /* the processors: what the firmware lists (the MADT: acpi.c), else what
   * the CPU says of its package, and how many c4pc runs on */
  {
    u32 a, b, c, d, w[12];
    cpuid_(0x80000000u, &a, &b, &c, &d);
    if (a >= 0x80000004u) {
      for (u32 k = 0; k < 3; k++) cpuid_(0x80000002u + k, &w[4 * k], &w[4 * k + 1], &w[4 * k + 2], &w[4 * k + 3]);
      char *s = (char *)w; s[47] = 0;
      while (*s == ' ') s++;
      hw_str("processor "); hw_str(s); hw_str("\n");
    }
    int logical = 0;
    cpuid_(0, &a, &b, &c, &d);
    if (a >= 0xB) { cpuid_(0xB, &a, &b, &c, &d); __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0xB), "c"(1)); logical = (int)(b & 0xffff); }
    if (!logical) { cpuid_(1, &a, &b, &c, &d); logical = (int)((b >> 16) & 0xff); }
    extern int plat_cpus(void);
    extern int acpi_ncpu;
    const char *says = " (the CPU says), c4pc on ";
    if (acpi_ncpu > 0) {
      logical = acpi_ncpu; says = " (the firmware's tables), c4pc on ";
      con_puts("c4pc: the firmware lists "); con_dec(acpi_ncpu); con_puts(" processors; c4pc runs on "); con_dec(c4on); con_puts("\n");
    }
    hw_str("processors "); hw_num(logical > 0 ? logical : 1); hw_str(says); hw_num(c4on); hw_str("\n");
    if (tsc_per_ms) { hw_str("clock "); hw_num(tsc_per_ms / 1000); hw_str(" MHz\n"); }
    if (clock_vmw) hw_str("host VMware\n");
  }
  if (machine_boot(m, img, img_len, pargc, pargv)) power_off(75);
  if (debug_com2) {
    if (!com2_init()) con_puts("c4pc: --debug com2: this PC has no COM2; no debugger\n");
    else {
      dsrv = dbg_attach(m, com2_send, 0, debug_wait, img_path);
      con_puts(debug_wait ? "c4pc: the debugger on COM2, waiting for it\n" : "c4pc: the debugger on COM2\n");
    }
  }
  if (par) par_start(m->smp);

  i64 t0 = plat_now_ms(), parked = 0, idle_ms = 0;
  /* At the keyboard the machine's clock is the real one (--no-realtime:
   * its own, cycles / MHz, stretching when the PC falls behind). Given the
   * cycles' clock and pulled up to the real one only between slices, as
   * libjs's page does, TIME crawled through a frame and then jumped: Duke
   * Nukem 3D said 40 to 240 frames a second, and turned at a speed that
   * jumped with them. Timers (PIT, the display's TICKS) were real already */
  if (paced && realtime) { m->wall = 1; m->wall_base = t0; }
  i64 limit = maxc < 0 ? INT64_MAX : maxc;
  int status;
  for (;;) {
    /* Hyper-V's synthetic keyboard: its first keys said once (where they go,
     * the desktop or a text screen, the serial line does not show) */
    { extern unsigned long long hvkbd_keys, hvkbd_packets[4], hvkbd_unicode; extern u32 hvkbd_last_code, hvkbd_last_info;
      extern int hvkbd_on;
      static int said; static unsigned long long seen; static i64 seen_at;
      if (!said && hvkbd_keys) { said = 1; con_puts("c4pc: keyboard: the first keys came from Hyper-V's synthetic keyboard\n"); }
      /* what it sent, by type, when that changes (at most every 5 s) */
      unsigned long long all = hvkbd_packets[0] + hvkbd_packets[1] + hvkbd_packets[2] + hvkbd_packets[3];
      if (hvkbd_on && all != seen && plat_now_ms() - seen_at > 5000) {
        seen = all; seen_at = plat_now_ms();
        con_puts("c4pc: keyboard: "); con_dec((i64)hvkbd_packets[3]); con_puts(" keystrokes ("); con_dec((i64)hvkbd_unicode);
        con_puts(" characters), "); con_dec((i64)(hvkbd_packets[0] + hvkbd_packets[1] + hvkbd_packets[2])); con_puts(" other packets; ");
        con_dec((i64)hvkbd_keys); con_puts(" keys given on; the last: code "); con_hex(hvkbd_last_code); con_puts(", info "); con_hex(hvkbd_last_info); con_puts("\n");
      } }
    /* Hyper-V's synthetic mouse: its first reports said once, then where the
     * pointer is when that changes (at most every 5 s) */
    { extern int hvmouse_on; extern unsigned long long hvmouse_reports; extern void hvmouse_peek(int *, int *, int *);
      static unsigned long long seen; static i64 seen_at;
      if (hvmouse_on && hvmouse_reports != seen && plat_now_ms() - seen_at > 5000) {
        int x, y, b;
        if (!seen) con_puts("c4pc: mouse: the first reports came from Hyper-V's synthetic mouse\n");
        seen = hvmouse_reports; seen_at = plat_now_ms();
        hvmouse_peek(&x, &y, &b);
        con_puts("c4pc: mouse: "); con_dec((i64)seen); con_puts(" reports; the pointer at "); con_dec(x); con_puts(" "); con_dec(y);
        con_puts(" (of 65535), buttons "); con_dec(b); con_puts("\n");
      } }
    /* COM1's receiver overrun (a byte lost): said once, then at most every 10 s */
    { static u32 said; static i64 said_at;
      u32 o = com1_overruns;
      if (o != said && (!said || plat_now_ms() - said_at > 10000)) {
        said = o; said_at = plat_now_ms();
        con_puts("c4pc: COM1: "); con_dec(o); con_puts(o == 1 ? " byte" : " bytes"); con_puts(" lost so far (the receiver overrun: one came before the last was read), of ");
        con_dec(com1_bytes); con_puts(" taken\n");
      } }
    /* what the keyboard and COM1 brought: cooked as a terminal would,
     * unless a program has the raw keyboard open (cli.js -i) */
    while (inq_head != inq_tail) {
      int c = inq[inq_head % sizeof inq]; inq_head++;
      if (have_in) continue;                  /* scripted: the keys are not the program's */
      if (hv && hv_key(c)) continue;          /* an attached guest's, with a text screen */
      if (c == 4) { m->rx_eof = 1; continue; }
      if (c == 3) { if (m->sigh[2]) m->pending_signal = 2; continue; }
      if (m->raw_kbd > 0) { kbd_push(m, c); continue; }
      if (c == 127 || c == 8) {
        if (m->rx_tail > m->rx_head && m->rx[m->rx_tail - 1] != 10) { m->rx_tail--; con_echo("\b \b"); }
        continue;
      }
      kbd_push(m, c);
      /* echoed, but not a key's escape sequence (ESC [ ... a letter or ~,
       * ESC O and a letter): the screen would take it as one of its own */
      static int esc;
      if (c == 27) esc = 1;
      else if (esc && ((c >= 64 && c <= 126 && c != 91 && !(c == 79 && esc == 1)) || esc > 8)) esc = 0;
      else if (esc) esc++;
      else { char e[2] = { (char)c, 0 }; con_echo(e); }
    }
    /* the power button (acpi.c: its SCI counted it): SIGTERM to the
     * program, which C4IX takes as a shutdown (sched.c); a second press a
     * second later, or a program that takes no SIGTERM, the machine off */
    {
      static i64 pressed;
      i64 now = plat_now_ms();
      /* VMware's requests (vmware.c): its Shut Down Guest, as the button */
      static i64 vmw_at;
      int vmw_halt = 0;
      if (now - vmw_at >= 100) { vmw_at = now; vmw_halt = vmw_poll(); }
      if (vmw_halt) con_puts("\nc4pc: VMware asked the guest to shut down\n");
      /* Ctrl+Alt+Del: C4IX shuts down, and then the PC restarts */
      static int reboot_seen;
      if (want_reboot != reboot_seen) {
        int first = !reboot_seen;
        reboot_seen = want_reboot;
        reboot_after = 1;
        if (!first || !m->sigh[15]) { con_puts("\nc4pc: Ctrl+Alt+Del: restarting now\n"); status = STATUS_REBOOT; break; }
        con_puts("\nc4pc: Ctrl+Alt+Del: C4IX shuts down, then the PC restarts\n");
        m->pending_signal = 15;
      }
      if (acpi_button(now) || vmw_halt) {
        if (!m->sigh[15] || (pressed && now - pressed >= 1000)) { con_puts("\nc4pc: the power button: off\n"); status = 0; break; }
        if (!pressed) { pressed = now ? now : 1; m->pending_signal = 15; }
      }
    }
    con_flush();
    i64 left = limit - machine_clock(m);
    if (left <= 0) { con_puts("c4pc: stopped at cycle budget\n"); status = 9; break; }
    /* someone at the keyboard: slices of 4 simulated milliseconds (as
     * libjs/worker.js's), paced to the machine's own clock (cli.js -i), so
     * that a simulated second takes a real one and top redraws once a
     * second; scripted, or with --fast, as fast as it goes */
    /* the debugger's: stopped, the machine waits for it to say go (the
     * time it waits is parked, not the machine's: dbg.c's guest_pause for
     * its clocks, and parked for the pacing below) */
    if (dsrv) {
      dbg_poll_com2();
      if (!dbg_running(dsrv)) {
        con_flush();
        i64 t = plat_now_ms();
        while (!dbg_running(dsrv) && !m->halted) { __asm__ volatile("sti; hlt"); dbg_poll_com2(); }
        parked += plat_now_ms() - t;
        if (m->halted) { status = m->status; break; }
        continue;
      }
    }
    i64 slice = paced ? (i64)m->cycles_per_ms * 4 : dsrv ? 2000000 : 20000000;
    int r = machine_run(m, left < slice ? left : slice);
    if (dsrv) {
      dbg_poll_com2();
      if (r == STOP_DEBUG) { dbg_stopped(dsrv, 0); continue; }
      if (dbg_pause_req(dsrv) && r != STOP_HALT && !m->halted) { dbg_stopped(dsrv, 1); continue; }
    }
    if (m->snd) audio();
    nic_poll();
    if (m->gui) { display_tick(hv ? hv_shown(m) : m); if (m->snd) audio(); }
    if (hv) { if (hv_detach) { hv_detach = 0; hv_attach(0); } hv_run(); }
    /* -s at the keyboard: every 10 s, on COM1 alone, how the PC kept up */
    if (stats && paced) {
      static i64 rep_at, rep_cyc, rep_disp, rep_idle; static u32 rep_frames;
      i64 now = plat_now_ms();
      if (!rep_at) { rep_at = now; rep_cyc = m->cycle - m->skipped; }
      else if (now - rep_at >= 10000) {
        i64 dt = now - rep_at, ran = m->cycle - m->skipped;
        com1_only = 1;
        con_puts("c4pc: "); con_dec((ran - rep_cyc) / dt); con_puts("k inst/s, ");
        con_dec((display_ms - rep_disp) * 100 / dt); con_puts("% drawing to the screen, ");
        con_dec((idle_ms - rep_idle) * 100 / dt); con_puts("% idle");
        if (m->gui) { con_puts(", "); con_dec((i64)(pc_screen_frames - rep_frames) * 1000 / dt); con_puts(" frames a second shown"); }
        if (m->snd) { con_puts(", "); con_dec(sb16_underruns + hda_underruns + es137x_underruns); con_puts(" sound underruns"); }
        con_puts("\n");
        /* the other processors' requests of CPU 0, since the boot (par.c) */
        if (m->smp && m->smp->par) { static char b[700]; par_stats(m->smp, b, sizeof b); con_puts("c4pc: "); con_puts(b); con_puts("\n"); }
        com1_only = 0;
        rep_at = now; rep_cyc = ran; rep_disp = display_ms; rep_idle = idle_ms; rep_frames = pc_screen_frames;
      }
    }
    /* the parallel engine: CPU 0 parked or halted waits for the others,
     * answering them (par.c) */
    if (par && !m->halted) {
      int k = par_after(m->smp, r, &status);
      if (k == 2) break;
      if (k == 1) continue;
    }
    if (r == STOP_HALT) { status = m->status; break; }
    if (r == STOP_INPUT) {
      if (have_in) { con_puts("c4pc: blocked on input with nothing left to read\n"); status = 8; break; }
      con_flush();
      i64 t = plat_now_ms();
      if (m->snd) audio();
      idle0(m);                               /* until a key, the next tick, or another CPU asking */
      parked += plat_now_ms() - t;
      pc_idle_total += plat_now_ms() - t;
      continue;
    }
    if (paced && m->wall) {
      /* a nap: wait for the real time it asked to wake at, or the PIT's
       * next tick, or input (which ends it early, as an interrupt would) */
      if (r == STOP_SLEEP) {
        con_flush();
        /* the nap's end and the PIT's are on the machine's clock, behind
         * the real one by what the debugger had it stopped (dev.c
         * guest_now_ms): else a stop made every nap after it end at once */
        i64 now = plat_now_ms(), off = dsrv ? now - guest_now_ms(m) : 0, until = t0 + m->nap_until + off;
        if (m->pit_ms && m->pit_next + off < until) until = m->pit_next + off;
        if (until > now + 100) until = now + 100;
        while (plat_now_ms() < until && inq_head == inq_tail && scq_head == scq_tail && !mouse_pending() && !net_waiting(m)) {
          if (m->snd) audio();
          nic_poll();
          /* the hypervisor's guests run while VM 0 naps; their screen is kept */
          if (hv) { int ran = hv_run(); if (m->gui) display_tick(hv_shown(m)); if (hv_detach) { hv_detach = 0; hv_attach(0); } if (ran) continue; }
          idle0(m);
        }
        idle_ms += plat_now_ms() - now;
        pc_idle_total += plat_now_ms() - now;
      }
    } else if (paced) {
      i64 ahead = machine_sim_ms(m) - (plat_now_ms() - t0 - parked);
      if (ahead > 2) {
        con_flush();
        i64 until = plat_now_ms() + (ahead < 100 ? ahead : 100);
        while (plat_now_ms() < until && inq_head == inq_tail && scq_head == scq_tail && !mouse_pending() && !net_waiting(m)) {
          if (m->snd) audio();
          nic_poll();
          idle0(m);
        }
        /* input during a nap: the guest wakes now, and its clock gets only
         * what it slept (libjs/worker.js wake). Kept whole, every pointer
         * move gave it a nap's worth of time, and two clicks a moment apart
         * were seconds apart to the desktop: never a double click */
        if (r == STOP_SLEEP && (inq_head != inq_tail || scq_head != scq_tail || mouse_pending())) {
          i64 a2 = machine_sim_ms(m) - (plat_now_ms() - t0 - parked);
          if (a2 > 0) { i64 cut = a2 < m->nap_ms ? a2 : m->nap_ms; m->sleep_ms -= cut; m->nap_ms -= cut; }
        }
      }
      /* hopelessly behind: stop trying to catch up (worker.js) */
      else if (ahead < -1000) parked += -ahead - 1000;
    }
  }
  con_flush();
  if (dsrv) dbg_exited(dsrv, status);      /* the client told, whatever ended it */
  if (stats) {
    i64 dt = plat_now_ms() - t0;
    i64 ran = m->cycle - m->skipped;
    con_puts("c4pc: "); con_dec(ran); con_puts(" cycles in "); con_dec(dt); con_puts(" ms (");
    con_dec(dt > 0 ? ran / dt : 0); con_puts("k inst/s), status "); con_dec(status); con_puts("\n");
    if (m->gui) { con_puts("c4pc: "); con_dec(display_ms); con_puts(" ms drawing to the screen\n"); }
    if (m->wall) { con_puts("c4pc: "); con_dec(idle_ms); con_puts(" ms idle, on the real clock\n"); }
    con_puts("c4pc: heap "); con_dec(heap_used(m->heap) / 1024); con_puts(" KB in use at exit, ");
    con_dec(heap_peak(m->heap) / 1024); con_puts(" KB at most; host memory free "); con_dec(pc_heap_free_bytes >> 10); con_puts(" KB\n");
  }
  /* the hypervisor's guests still running: shut down cleanly first, each
   * as its power button asks, on the screen's text console; a minute at
   * most, then those left are stopped (hv.c) */
  if (hv) {
    extern int hv_stop_all(void); extern int hv_running(char *, int); extern void hv_stop_rest(void);
    int n = hv_stop_all();
    if (n) {
      static char names[256];
      hv_loud = 1; vt_text = 1;
      con_puts("\nc4pc: hv: the control C4IX has ended; ");
      con_dec(n); con_puts(n == 1 ? " machine is" : " machines are"); con_puts(" shutting down first (a minute at most)\n");
      i64 t1 = plat_now_ms(), said = t1;
      while (hv_running(0, 0) && plat_now_ms() - t1 < 60000) {
        hv_run();
        if (m->gui) screen_console(pcv.cells, vt_cursor(&pcv));
        if (plat_now_ms() - said >= 5000) {
          said = plat_now_ms();
          hv_running(names, sizeof names);
          con_puts("c4pc: hv: still shutting down: "); con_puts(names); con_puts("\n");
        }
      }
      if (hv_running(names, sizeof names)) {
        con_puts("c4pc: hv: not shut down after a minute, so stopped at once: "); con_puts(names); con_puts("\n");
        hv_stop_rest();
      } else con_puts("c4pc: hv: every machine has shut down\n");
      con_flush();
      if (m->gui) screen_console(pcv.cells, vt_cursor(&pcv));
    }
  }
  if (reboot_after && status == 0) status = STATUS_REBOOT;
  /* VM 0's own other CPUs leave their processors first, a second at most
   * (as hv.c's guests'); those that do not are parked by power_off */
  if (par && m->smp) {
    par_shutdown(m->smp);
    i64 t2 = plat_now_ms();
    while (par_aps(m->smp) && plat_now_ms() - t2 < 1000) __builtin_ia32_pause();
    if (par_aps(m->smp)) con_puts("c4pc: VM 0's other CPUs did not stop: parked\n");
  }
  power_off(status);
}

void ram_sink(drive *d, const char *name, blob *b) { (void)d; (void)name; (void)b; }
/* the hypervisor's messages and its guests' consoles (hv.c): the serial line alone */
void hv_out(const char *s) { if (eng_lock_fn) eng_lock_fn(1); com1_only = !hv_loud; con_puts(s); com1_only = 0; if (eng_lock_fn) eng_lock_fn(-1); }
/* a guest's console line: the serial line's, not c4pc's log (each guest
 * keeps its own: hv.c) */
void hv_out_quiet(const char *s) { if (eng_lock_fn) eng_lock_fn(1); log_skip = 1; hv_out(s); log_skip = 0; if (eng_lock_fn) eng_lock_fn(-1); }
/* the hardware lines, and how long CPU 0 was up and idle */
u32 pc_host_info(char *out, u32 max) {
  u32 n = 0;
  for (u32 k = 0; k < hwinfo_n && n < max - 64; k++) out[n++] = hwinfo[k];
  char b[64]; int k = 0;
  i64 up = plat_now_ms(), v;
  const char *t = "uptime "; while (*t) b[k++] = *t++;
  { char d[24]; int j = 0; v = up; do d[j++] = (char)('0' + v % 10); while (v /= 10); while (j) b[k++] = d[--j]; }
  t = "\nidle "; while (*t) b[k++] = *t++;
  { char d[24]; int j = 0; v = pc_idle_total; do d[j++] = (char)('0' + v % 10); while (v /= 10); while (j) b[k++] = d[--j]; }
  b[k++] = '\n';
  for (int j = 0; j < k && n < max - 1; j++) out[n++] = b[j];
  /* the PC's disks' bytes, all and each (ata.c), and each processor's idle ms */
  {
    extern unsigned long long ata_io_rd, ata_io_wr; extern i64 plat_idle_ms(int);
    char l[96];
#define LNUM(x) do { char d_[24]; int j_ = 0; unsigned long long x_ = (x); do d_[j_++] = (char)('0' + x_ % 10); while (x_ /= 10); while (j_) l[q++] = d_[--j_]; } while (0)
#define LSTR(s) do { const char *s_ = (s); while (*s_) l[q++] = *s_++; } while (0)
#define LOUT() do { for (int j_ = 0; j_ < q && n < max - 1; j_++) out[n++] = l[j_]; } while (0)
    int q = 0;
    LSTR("io "); LNUM(ata_io_rd); LSTR(" "); LNUM(ata_io_wr); LSTR("\n"); LOUT();
    for (int i = 0; i < host_nblk; i++) {
      q = 0; LSTR("diskio"); LNUM((unsigned long long)i); LSTR(" "); LNUM(host_blks[i]->io_rd); LSTR(" "); LNUM(host_blks[i]->io_wr); LSTR("\n"); LOUT();
    }
    for (int i = 0; i < host_c4on; i++) {
      q = 0; LSTR("pidle"); LNUM((unsigned long long)i); LSTR(" "); LNUM((unsigned long long)(i ? plat_idle_ms(i) : pc_idle_total)); LSTR("\n"); LOUT();
    }
#undef LNUM
#undef LSTR
#undef LOUT
  }
  out[n] = 0;
  return n;
}
