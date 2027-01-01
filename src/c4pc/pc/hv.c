/* hv.c -- c4pc as a hypervisor (docs/c4pc-hypervisor.md): with --hv the
 * machine pc.c boots is VM 0, the control C4IX, and it may make others --
 * c4 machines of their own, each with its arena, display and drives --
 * start and stop them, and attach to one, which then has the screen, the
 * keyboard and the mouse until it detaches (Ctrl+Alt+Home, or `detach` in
 * a C4IX guest) and VM 0 has them again.
 *
 * The machine manager: a window in every machine's page 0 (HV_BASE),
 * user mode's where the MMU's IOPM allows the devices (C4IX's `vm`
 * command, uioperm). A command is its arguments (A0..A3), then CMD; RES
 * answers. VM 0 alone makes, starts, stops and attaches; any machine may
 * ask its id and detach.
 *
 * The guests run on CPU 0's thread, in turn with VM 0: a slice of 4 ms of
 * each runnable guest after each of VM 0's (hv_run, and while VM 0 naps).
 * A guest naps as VM 0 does (STOP_SLEEP: its nap's end on the real clock).
 * Its console is the serial line's, a line at a time ("vm1 NAME: ..."),
 * and the PC's log (pc.c: VM 0 reads it, LOG); it is also a text screen
 * of its own (vterm.h), which an attached guest with no display ring has
 * on the PC's screen, the keyboard typing to it (hv_key), as C4IX in
 * text mode, C4KE or C4DOS's prompt are.
 * Its accelerators are on (2026-11-24): their state is a CPU's, held for
 * an operation alone (accel.h's acc_hold and scratch, by m->cpu_id), and
 * a guest's CPU 0 runs in turn with VM 0's on CPU 0's thread, never at
 * once. Its swap is an image of VM 0's (SWAP, 20), or none.
 */
#include "../c4pc.h"
#include "../clib.h"
#include "vterm.h"
#include "../snd.h"
#include "hvor1k.h"
#include "tiles.h"
#include "hvt.h"
#include "soft.h"

extern u32 pc_heap_free_bytes;
int pc_room(u32 bytes, u32 spare);      /* pc/libc.c: above 4 GB, or below with SPARE left */

enum { HV_MAX = 8 };
enum { R_ID = 0x560, R_A0 = 0x564, R_A1 = 0x568, R_A2 = 0x56c, R_A3 = 0x570, R_CMD = 0x574, R_RES = 0x578, R_COUNT = 0x57c };
enum { C_NAME = 1, C_MB = 2, C_ARGS = 3, C_NEW = 4, C_START = 5, C_STOP = 6, C_ATTACH = 7, C_DETACH = 8,
       C_STATE = 9, C_INFO = 10, C_DELETE = 11, C_DISK = 12, C_ATTACHED = 13, C_CDROM = 14, C_SEND = 15,
       C_THUMB = 16, C_LOG = 17, C_PAUSE = 18, C_RESUME = 19, C_SWAP = 20, C_HOST = 21, C_PLACE = 22,
       C_FORWARD = 23, C_NETMODE = 24, C_BOOTMAP = 25, C_NETDEF = 26, C_NETDEL = 27, C_NETINFO = 28,
       C_HOSTSYS = 29,                  /* the hypervisor's own system: here Linux on OpenRISC alone (pc/hvor1k.c) */
       C_MYNAME = 30,
       C_RENAME = 31, C_SETHOST = 32, C_INPUT = 33, C_VIEW = 34, C_VIEWREQ = 35, C_BOOTDEV = 36,
       C_OR1KMAP = 37,                  /* a Linux on OpenRISC's file on VM 0's disk, by its extents */
       C_SCREEN = 38,                   /* a screen's changes as tiles, for hvweb's view (tiles.h) */
       C_SPARSE = 39, C_ALLOC_ASK = 40, C_ALLOC_DONE = 41, C_SPHELD = 42,   /* sparse images (plan-2gb A5) */
       C_SPRESET = 43, C_SPGEN = 44,
       C_TRIMON = 45, C_PUNCH_ASK = 46, C_PUNCH_DONE = 47,      /* a sparse image's discards (plan-trim) */
       C_SETUP = 48,                    /* a machine made from one record (plan-spflush) */
       C_HOME = 49, C_HOMEGET = 50, C_HOMEGEN = 51,     /* a C4DOS guest's home drive, B: (home_*) */
       C_TASKS = 52,                    /* a guest's tasks, for VM 0's vmtop (docs/c4pc-vmtop.md) */
       C_TRACE = 53 };                  /* the trace (hvt.h): its level, or its lines (vm trace) */
enum { S_FREE, S_MADE, S_RUN, S_HALT, S_PAUSE };
/* what a machine is: c4m's (K_C4), or Linux on OpenRISC 1000 (K_OR1K, plan
 * B: pc/hvor1k.c's c4or1k; it has no machine, m is 0). One K_OR1K runs at a
 * time: c4or1k's state is its files' globals */
enum { K_C4, K_OR1K };
static const char *STATE_NAME[] = { "free", "made", "running", "halted", "paused" };

typedef struct vm {
  int state; char name[32]; u32 mb; char args[256];
  char host[65];                       /* what it calls itself (SETHOST), or "" */
  u8 *img; u32 img_len; u8 *tar; u32 tar_len;
  machine *m; drive *drives[4];
  drive *home; u8 *home_tar;           /* its home drive, B: (HOME), and the tar it was given from */
  volatile u32 home_gen;               /* ... changed: its files written or removed since (HOMEGEN) */
  blkdev *disk;                        /* its hd0, a file of VM 0's (hv_disk) */
  blkdev *swap;                        /* its swap: a file of VM 0's, or 0 */
  struct xmap *cd; u32 cd_blocks;      /* its CD, an ISO file of VM 0's */
  drive *pc_cd;                        /* ... or VM 0's CD drive, shared */
  i64 nap_until; int status;
  i64 paused_at;                       /* S_PAUSE: when (its clock stops then, and goes on from there) */
  char line[200]; int ll;              /* its console's line, being gathered */
  vterm vt;                            /* its console as a text screen */
  char log[16384]; u32 logn;           /* its console, kept (LOG) */
  int mmu;                             /* 1 an MMU, 2 none, 0 as c4pc's --mmu says */
  int cpus;                            /* its CPUs, taking turns (smp.c): 1 to 8 */
  int bootdisk;                        /* BOOTDEV: from its next start its disk's (--root BOOTROOT, no archive) */
  volatile int sp_req;                 /* its sparse disk's MBs held: pause it at its slice's end (sp_tick) */
  int sp_pause;                        /* paused so: 1 until they are fewer, 2 VM 0's disk full (vm resume) */
  i64 sp_said;                         /* its sparse pause last told of (sp_tick, past 30 s) */
  char bootroot[16];                   /* ... the partition c4si put it on: hd0p1 where it said none */
  int cpu;                             /* the PC processor it runs on: one of the pool's, or 0 (hv_run) */
  volatile int on;                     /* the processor running its slice now, or -1: a move (hv_move)
                                        * takes effect between slices, never two processors at once */
  volatile int fin;                    /* halted on its processor: hv_run, on 0, finishes it */
  int par, procs[8];                   /* several CPUs, each on a processor of its own (par.c): procs[k] CPU k's */
  u64 rep_cyc;                         /* its instructions at the last report */
  u32 rep_frames;                      /* its display's presents and flips then */
  u32 tseq;                            /* its text screen's changes (VIEW's count) */
  u32 *last; int last_w, last_h;       /* its screen, kept every 2 s while it runs (not when blank): THUMB's once it halts */
  u32 last_seq;                        /* its frame count at that keep */
  i64 slept_at, idle_ms;               /* napping since (0: not), and its naps' time all told (INFO's idleN) */
                                       /* (its window's arguments: wins, by its CPU) */
  int kind;                            /* K_C4, K_OR1K */
  int stop_req;                        /* K_OR1K: vm stop asked; its next turn ends it */
  u8 *okern, *oidx, *oblob;            /* K_OR1K: its kernel and 9p root's index, read from the CD at start; */
  u32 okern_n, oidx_n, oblob_n;        /* (oblob 0: a packed set's blob, read when Linux opens a file:) */
  drive *ocd; u32 oblob_where, oblob_size;   /* ... on the CD drive ocd, or */
  struct xmap *omap[3]; u32 omap_len[3];     /* ... a copy on VM 0's disk (vm images' /vm/images/or1k): kernel, index, blob */
  u8 kq[512]; volatile u32 kq_h, kq_t; /* K_OR1K: bytes typed at it (vm send), given it on its own processor */
  struct netport *port;                /* K_OR1K: its ethoc's port on the switch (net_attach_id) */
  gui *og;                             /* K_OR1K: its display (no ring: its framebuffer, gui_put565) */
  i64 fb_at;                           /* ... drawn last */
  u8 sq[256]; volatile u32 sq_h, sq_t; /* K_OR1K: key codes for its keyboard (Machines' view), as kq */
  const struct engops *e;              /* K_C4: its engine, its word's (eng_for); 0 until made */
  u8 *tk; u32 tk_len;                  /* TASKS: its kernel's last task record, cleaned (tk_clean); 0 bytes: none */
  i64 tk_put, tk_want;                 /* ... when it was put (0: none), and VM 0 wants them until (plat_now_ms) */
  int hvt_first;                       /* started, its first slice not yet run (the trace's "first slice") */
} vm;
static vm vms[HV_MAX];                 /* [0]: the control machine, VM 0 */
static void tk_drop(vm *g);            /* (a guest's tasks dropped: C_TASKS, below) */
/* a guest's display: its machine's, or a Linux on OpenRISC's own */
static gui *vgui(vm *v) { return v->m ? v->m->gui : v->og; }
static machine *ctl;
static int attached, hv_mmu, hv_w, hv_h;
static double hv_mhz;
static char pend_name[32], pend_args[256];
static u32 pend_mb = 64;
static int pend_mmu, pend_cpus = 1, pend_kind;
static int stopping;                   /* hv_stop_all: a guest that asks to restart halts instead */
/* The PC's processors the machines run on (hv_pool, from pc.c): pool_lo
 * to pool_hi - 1, a worker on each (guest_ap) running the guests given it
 * in turn, as hv_run does on processor 0 when there are none. VM 0's CPUs
 * have the processors below. What the machines share -- devices, the
 * console, the disks, this file's tables -- is under the device lock
 * (engine.c) then; a guest's halt is finished on processor 0 (hv_run) */
static int pool_lo, pool_hi;
static volatile int ap_kick[32];
static void lk(int on) { if (eng_lock_fn) eng_lock_fn(on); }
static void wake(int k) { if (k > 0) plat_kick(k, &ap_kick[k]); }
/* the machine of VM 0's whose command this is: its memory is read and
 * written through it, as the task that asked sees it -- with VM 0 on
 * several processors, CPU 0's own machine had another task's space */
static machine *cm;
void hv_out(const char *s);            /* pc.c: to the serial line alone */

static void outn(i64 v) { char b[24]; int k = 0; uint64_t x = v < 0 ? (uint64_t)-v : (uint64_t)v; do b[k++] = (char)('0' + x % 10); while (x /= 10); if (v < 0) b[k++] = '-'; char o[24]; int n = 0; while (k) o[n++] = b[--k]; o[n] = 0; hv_out(o); }

/* ---- the trace (hvt.h; docs/c4pc-hypervisor.md "The trace") ----
 * The ring is plain memory: a line's room is taken by one atomic add, so
 * a processor that stopped mid-line holds nothing up. Not static: the
 * debugger reads hvt_ring and hvt_len by name, as a dump can */
volatile int hvt_level = 1;
int hvt_test;                           /* --hv-trace-test: vm trace fatal stops the PC (test-c4pc-hvtrace) */
static i64 hvt_fatal_at;               /* ... in a while: when (vm trace fatal SECONDS) */
enum { HVT_RING = 65536 };
char hvt_ring[HVT_RING];
volatile u32 hvt_len;                  /* bytes written all told: the ring holds the last HVT_RING */
static volatile u32 hvt_seq;
static u32 hvt_polled;                 /* polled commands not recorded (below level 3) */
static volatile i32 hvt_in_cmd, hvt_in_id;   /* the command being done now (0: none), its A0 */
static volatile i64 hvt_in_at;             /* ... since (the stall watch says what processor 0 is in) */
static volatile u32 hvt_beats[32];     /* each processor's loop, gone round (hvt_beat) */
extern int plat_self(void);
extern int pc_arena_soft;
u32 pc_heap_low_largest(void), pc_heap_high_largest(void), pc_heap_largest_nolock(int high);
extern uint64_t pc_heap_high_bytes;
void hvt_s(hvl *l, const char *s) { while (s && *s && l->n < (int)sizeof l->b - 2) l->b[l->n++] = *s++; }
void hvt_n(hvl *l, i64 v) {
  char t[24]; int k = 0; uint64_t x = v < 0 ? (uint64_t)-v : (uint64_t)v;
  do t[k++] = (char)('0' + x % 10); while (x /= 10);
  if (v < 0) t[k++] = '-';
  while (k && l->n < (int)sizeof l->b - 2) l->b[l->n++] = t[--k];
}
void hvt_x(hvl *l, uint64_t v) {
  hvt_s(l, "0x");
  int d = 60; while (d > 0 && !((v >> d) & 15)) d -= 4;
  for (; d >= 0 && l->n < (int)sizeof l->b - 2; d -= 4) l->b[l->n++] = "0123456789abcdef"[(v >> d) & 15];
}
void hvt_mb(hvl *l, uint64_t b) {
  if (b >= (1u << 20)) { hvt_n(l, (i64)(b >> 20)); hvt_s(l, " MB"); } else { hvt_n(l, (i64)(b >> 10)); hvt_s(l, " KB"); }
}
void hvt_begin(hvl *l, const char *ev) {
  l->n = 0;
  hvt_s(l, "hvt "); hvt_n(l, (i64)__atomic_add_fetch(&hvt_seq, 1, __ATOMIC_RELAXED));
  hvt_s(l, " "); hvt_n(l, plat_now_ms()); hvt_s(l, " c"); hvt_n(l, plat_self()); hvt_s(l, " "); hvt_s(l, ev);
}
/* the heap, as the arenas see it. NOLOCK: the PC stopping, or the tick --
 * the allocator's lock may be held by a processor that never lets go */
static void heap_(hvl *l, int nolock) {
  hvt_s(l, "; heap: low free "); hvt_mb(l, pc_heap_free_bytes);
  hvt_s(l, ", largest "); hvt_mb(l, nolock ? pc_heap_largest_nolock(0) : pc_heap_low_largest());
  hvt_s(l, "; high free "); hvt_mb(l, pc_heap_high_bytes);
  hvt_s(l, ", largest "); hvt_mb(l, nolock ? pc_heap_largest_nolock(1) : pc_heap_high_largest());
}
void hvt_heap(hvl *l) { heap_(l, 0); }
static void hvt_put(const hvl *l) {
  u32 at = __atomic_fetch_add(&hvt_len, (u32)l->n, __ATOMIC_RELAXED);
  for (int k = 0; k < l->n; k++) hvt_ring[(at + (u32)k) % HVT_RING] = l->b[k];
}
void hvt_end(hvl *l) {
  if (hvt_level <= 0) return;
  l->b[l->n++] = '\n';
  hvt_put(l);
  /* COM1 under the device lock, so that a line is not cut by the
   * console's (con_put's under it too); the PC stopping writes without */
  if (hvt_level >= 2) { lk(1); pc_com1_raw(l->b, l->n); lk(-1); }
}
void hvt_say(const char *ev, const char *s) { if (hvt_level <= 0) return; hvl l; hvt_begin(&l, ev); hvt_s(&l, " "); hvt_s(&l, s); hvt_end(&l); }
static void raw_s(const char *s) { int n = 0; while (s[n]) n++; pc_com1_raw(s, n); }
/* the ring's last LINES lines, raw to COM1 (the PC stopping, a stall) */
static void hvt_dump(int lines) {
  u32 end = hvt_len, have = end < HVT_RING ? end : HVT_RING, from = end - have;
  u32 k = end; int n = 0;
  while (k > from && n <= lines) { k--; if (hvt_ring[k % HVT_RING] == '\n') n++; }
  if (n > lines) k++;
  raw_s("hvt: the trace's last lines:\n");
  char b[256]; int bn = 0;              /* (a line at a time: each a line of its own on COM1) */
  for (; k < end; k++) { b[bn++] = hvt_ring[k % HVT_RING]; if (b[bn - 1] == '\n' || bn == (int)sizeof b) { pc_com1_raw(b, bn); bn = 0; } }
  if (bn) pc_com1_raw(b, bn);
  raw_s("hvt: (end of the trace)\n");
}
/* the ring's last LINES lines into OUT (MAX bytes at most), each as "  SEQ
 * MS cK ..." cut at 120 characters: the stopped PC's screen (pc.c
 * pc_halt_show). No lock: the ring is plain memory. How many bytes */
int hvt_tail(char *out, int max, int lines) {
  u32 end = hvt_len, have = end < HVT_RING ? end : HVT_RING, from = end - have, k = end;
  int n = 0, seen = 0;
  while (k > from && seen <= lines) { k--; if (hvt_ring[k % HVT_RING] == '\n') seen++; }
  if (seen > lines) k++;
  if (k == end) { const char *no = "  (no trace lines: vm trace 0, or nothing done yet)\n"; while (*no && n < max - 1) out[n++] = *no++; return n; }
  int col = 0;
  for (; k < end && n < max - 2; k++) {
    char c = hvt_ring[k % HVT_RING];
    if (col == 0) { out[n++] = ' '; out[n++] = ' '; col = 2; if (k + 4 < end && hvt_ring[k % HVT_RING] == 'h' && hvt_ring[(k + 3) % HVT_RING] == ' ') { k += 3; continue; } }
    if (c == '\n') { out[n++] = '\n'; col = 0; continue; }
    if (col < 120 && n < max - 2) { out[n++] = c; col++; }
  }
  return n;
}
/* what stops the PC: its reason through the trace, whatever its level,
 * then the last lines and the heap on COM1 -- the only place a halted PC
 * can still be read from (Hyper-V's screen is processor 0's loop's) */
void hvt_fatal(const char *why) {
  static volatile int once;
  if (__atomic_exchange_n(&once, 1, __ATOMIC_SEQ_CST)) return;
  hvl l; hvt_begin(&l, "fatal: "); hvt_s(&l, why); heap_(&l, 1);
  l.b[l.n++] = '\n';
  hvt_put(&l);
  hvt_dump(64);
}
void hvt_beat(int k) { if (k >= 0 && k < 32) hvt_beats[k]++; }
static const char *CMD_NAME[] = { "?", "NAME", "MB", "ARGS", "NEW", "START", "STOP", "ATTACH", "DETACH", "STATE", "INFO",
  "DELETE", "DISK", "ATTACHED", "CDROM", "SEND", "THUMB", "LOG", "PAUSE", "RESUME", "SWAP", "HOST", "PLACE", "FORWARD",
  "NETMODE", "BOOTMAP", "NETDEF", "NETDEL", "NETINFO", "HOSTSYS", "MYNAME", "RENAME", "SETHOST", "INPUT", "VIEW",
  "VIEWREQ", "BOOTDEV", "OR1KMAP", "SCREEN", "SPARSE", "ALLOC_ASK", "ALLOC_DONE", "SPHELD", "SPRESET", "SPGEN", "TRIMON",
  "PUNCH_ASK", "PUNCH_DONE", "SETUP", "HOME", "HOMEGET", "HOMEGEN", "TASKS", "TRACE" };
/* processor 0's tick (pc.c's isr, every ms): once when its loop -- VM 0's
 * and the guests' turns there -- has not gone round for 10 s: each
 * processor's beats and whether it sleeps, who holds the device lock, the
 * heap, the last lines. Raw, no lock taken: it runs in an interrupt, and
 * what it tells of may hold any lock */
void hvt_tick(void) {
  static u32 last_beat, said; static i64 since;
  if (hvt_level <= 0 || plat_self() != 0) return;
  i64 now = plat_now_ms();
  u32 b = hvt_beats[0];
  if (b != last_beat || !since) { last_beat = b; since = now; said = 0; return; }
  if (said || now - since < 10000) return;
  said = 1;
  extern int pc_lock_owner(void), pc_cpu_sleeping(int);
  hvl l; hvt_begin(&l, "stall: processor 0's loop has not gone round for 10 s; beats");
  for (int k = 0; k < 32; k++) if (hvt_beats[k] || k == 0) { hvt_s(&l, " c"); hvt_n(&l, k); hvt_s(&l, " "); hvt_n(&l, hvt_beats[k]); if (pc_cpu_sleeping(k)) hvt_s(&l, "z"); }
  hvt_s(&l, "; the device lock: "); { int o = pc_lock_owner(); if (o < 0) hvt_s(&l, "free"); else { hvt_s(&l, "processor "); hvt_n(&l, o); } }
  { i32 c = hvt_in_cmd; if (c > 0 && c <= C_TRACE) { hvt_s(&l, "; in "); hvt_s(&l, CMD_NAME[c]); hvt_s(&l, " "); hvt_n(&l, hvt_in_id); hvt_s(&l, " for "); hvt_n(&l, now - hvt_in_at); hvt_s(&l, " ms"); } }
  heap_(&l, 1);
  l.b[l.n++] = '\n';
  hvt_put(&l);
  pc_com1_raw(l.b, l.n);
  hvt_dump(32);
}
/* the commands asked again and again (hvweb, vmtop, vm list, a sparse
 * disk's helper, a guest's kernel; VM 0's BOOTDEV, which every vm run
 * asks): counted, not recorded, below level 3 */
static int polled(i32 c, int me) {
  if (c == C_BOOTDEV && !me) return 1;
  switch (c) {
    case C_STATE: case C_INFO: case C_ATTACHED: case C_THUMB: case C_LOG: case C_HOST: case C_NETINFO: case C_MYNAME:
    case C_SETHOST: case C_INPUT: case C_VIEW: case C_VIEWREQ: case C_SCREEN: case C_ALLOC_ASK: case C_ALLOC_DONE:
    case C_SPHELD: case C_SPGEN: case C_PUNCH_ASK: case C_PUNCH_DONE: case C_HOMEGEN: case C_TASKS: case C_TRACE: return 1;
  }
  return 0;
}
/* a line about guest ID: "EV vmID NAME" and the rest to come */
static void hvt_vm(hvl *l, const char *ev, int id) {
  hvt_begin(l, ev); hvt_s(l, " vm"); hvt_n(l, id);
  if (id >= 0 && id < HV_MAX) { hvt_s(l, " "); hvt_s(l, id ? vms[id].name : "control"); }
}

/* ---- failing softly (soft.h) ----
 * Each processor's innermost section; plat_fatal (pc.c) jumps to it */
static soft *soft_cur[32];
static int soft_me(void) { int k = plat_self(); return k >= 0 && k < 32 ? k : 0; }
void soft_push(soft *x, int kind, int id, int log_on) {
  int k = soft_me();
  x->kind = kind; x->id = id; x->lock = eng_lock_mark(); x->log_on = log_on; x->over = 0; x->dead = 0; x->why = 0; x->n = 0;
  x->prev = soft_cur[k]; soft_cur[k] = x;
}
void soft_pop(soft *x) {
  for (soft **q = &soft_cur[soft_me()]; *q; q = &(*q)->prev) if (*q == x) { *q = x->prev; return; }
}
void soft_undo(soft *x) {
  for (u32 i = 0; i < x->n; i++) if (x->log[i]) { void *b = x->log[i]; x->log[i] = 0; free(b); }
  x->n = 0;
  soft_pop(x);
}
static void soft_jump(soft *x, const char *why) {
  soft_cur[soft_me()] = x;             /* (the failed ones inside it: gone, their blocks left) */
  x->dead = 1; x->why = why;
  c4_longjmp(x->jb, 1);
}
/* Every long jump (the MMU's faults, the accelerators', these): the
 * sections on its way out, deeper than where it lands, are left. The
 * engine leaves a command by one when the command's answer page faults
 * (answer_buf), and a section left on the chain would be a dead frame's */
void c4_longjmp_raw(c4_jmp_buf b, int v) __attribute__((noreturn));
void c4_longjmp(c4_jmp_buf b, int v) {
  uintptr_t to = (uintptr_t)b[sizeof(void *) == 8 ? 6 : 4];     /* its stack (pc/boot64.S, boot.S c4_setjmp) */
  soft **q = &soft_cur[soft_me()];
  while (*q && (uintptr_t)*q < to) *q = (*q)->prev;
  c4_longjmp_raw(b, v);
}
void soft_fail(const char *why) {
  soft *x = soft_cur[soft_me()];
  while (x && x->dead) x = x->prev;
  if (x) soft_jump(x, why);
}
int soft_fail_slice(const char *why) {
  soft *x = soft_cur[soft_me()];
  while (x && (x->dead || x->kind != SOFT_SLICE)) x = x->prev;
  if (!x) return 0;
  soft_jump(x, why);
  return 1;
}
void soft_took(void *b) {
  soft *x = soft_cur[soft_me()];
  if (!x || !x->log_on || x->dead) return;
  if (x->n < SOFT_LOG) x->log[x->n++] = b; else x->over = 1;
}
void soft_gave(void *b) {
  for (soft *x = soft_cur[soft_me()]; x; x = x->prev)
    if (x->log_on) for (u32 i = x->n; i-- > 0;) if (x->log[i] == b) { x->log[i] = x->log[--x->n]; x->log[x->n] = 0; return; }
}
/* vm trace fail KIND N [ID] (--hv-trace-test): the Nth allocation from now
 * in a section of KIND (and ID: the command's number, the guest's id)
 * fails, as if there were no memory; vm trace fault ID: guest ID's next
 * turn runs an undefined instruction (a CPU exception in c4pc) */
static volatile int inj_kind, inj_id, inj_fault;
static volatile i32 inj_n;
int soft_inject(void) {
  if (!inj_n) return 0;
  soft *x = soft_cur[soft_me()];
  if (!x || x->dead || x->kind != inj_kind || (inj_id && x->id != inj_id)) return 0;
  if (__atomic_sub_fetch(&inj_n, 1, __ATOMIC_SEQ_CST) != 0) return 0;
  hvt_say("inject:", "an allocation fails on purpose (vm trace fail)");
  return 1;
}
static const char *SOFT_KIND[] = { "?", "command", "start", "turn" };
/* what a failed section says, on the serial line and in the trace */
static void soft_said(soft *x, const char *what, const char *then) {
  hv_out("c4pc: hv: "); hv_out(what); hv_out(": "); hv_out(x->why ? x->why : "?"); hv_out("; "); hv_out(then); hv_out(" (the PC goes on)\n");
  hvl l; hvt_begin(&l, "soft: "); hvt_s(&l, SOFT_KIND[x->kind]); hvt_s(&l, " "); hvt_s(&l, what); hvt_s(&l, ": "); hvt_s(&l, x->why ? x->why : "?");
  hvt_s(&l, "; "); hvt_s(&l, then); if (x->over) hvt_s(&l, "; (some of what it took left: too many to give back)"); hvt_heap(&l); hvt_end(&l);
}
/* guest V's turn failed (SOFT_SLICE): it is stopped, as `vm stop -f` stops
 * it; hv_run finishes it (its memory given back) */
static void slice_failed(vm *v, soft *x) {
  eng_lock_back(x->lock);
  __asm__ volatile("sti");             /* (from a CPU exception's handler: interrupts off) */
  char what[48] = "vm"; int n = 2; int id = (int)(v - vms);
  what[n++] = (char)('0' + id % 10); what[n++] = ' ';
  for (const char *q = v->name; *q && n < 46; q++) what[n++] = *q;
  what[n] = 0;
  if (v->m) { v->m->halted = 1; v->m->status = 70; }
  soft_said(x, what, "it is stopped, status 70");
  soft_pop(x);
}

static int vm_of(machine *m) { int id = m->dv->hv_id; return id >= 0 && id < HV_MAX ? id : 0; }

/* ---- a guest's engine (plan-mixedword) ----
 * A guest's machine is its word's engine's (struct engops): VM 0's is this
 * c4pc's own (eng_ops). The devices reach a machine's through eng_of, by
 * the id its window says (hv_id, set as soon as it is made) */
static const struct engops *E(vm *v) { return v->e ? v->e : &eng_ops; }
#ifdef C4PC_MIXED
/* c4pcw64.elf: the 32-bit engine too, a second copy of the engine's
 * modules (tools/c4pc-w32.sh), for 32-bit guests beside 64-bit ones. Each
 * copy says where it lays out a machine (engops.c eng_layout): held
 * against each other at hv_init, they must be the same, else no 32-bit
 * guest is made (w32_off) */
extern const struct engops w32_eng_ops;
extern const u32 eng_layout[], w32_eng_layout[];
extern const u32 eng_layout_n, w32_eng_layout_n;
static int w32_off;
#endif
const struct engops *eng_of(machine *m) {
  if (!m) return &eng_ops;
  int id = m->dv->hv_id;
  return id > 0 && id < HV_MAX && vms[id].e ? vms[id].e : &eng_ops;
}
/* the engine for kernel image IMG: the one of its word (its header's byte
 * 4); this c4pc's own for any other, whose machine_boot says it is not
 * of its word */
static const struct engops *eng_for(const u8 *img, u32 len) {
#ifdef C4PC_MIXED
  if (len >= 5 && img[4] == 32 && !w32_off) return &w32_eng_ops;
#endif
  (void)img; (void)len;
  return &eng_ops;
}
/* a CPU of a guest's of several, given to processor K: every engine's */
static int ap_take(int k) {
#ifdef C4PC_MIXED
  if (w32_eng_ops.par_ap_take(k)) return 1;
#endif
  return eng_ops.par_ap_take(k);
}
/* the words this hypervisor's machines may have (HOST's "words") */
static const char *words_line(void) {
#ifdef C4PC_MIXED
  if (!w32_off) return "words 32 64\n";
  return "words 64\n";
#else
  return WBITS == 64 ? "words 64\n" : "words 32\n";
#endif
}

/* a guest's console, a line at a time on the serial line */
void hv_out_quiet(const char *s);       /* pc.c: to the serial line, not c4pc's log */
static void glog(vm *v, const char *s) { while (*s) { v->log[v->logn % sizeof v->log] = *s++; v->logn++; } }
/* a character onto its text screen, counted (Machines redraws its view when the count moves) */
static void vput(vm *v, int c) { vt_put(&v->vt, c); v->tseq++; }
/* what its text screen says back (ESC [ 6 n): typed, to the guest's program */
static void vt_answer(void *ctx, const char *s, int n) { vm *v = (vm *)ctx; while (v->m && n-- > 0) kbd_push(v->m, (u8)*s++); }
static void vm_byte(int id, int b) {
  vm *v = &vms[id];
  vput(v, b);
  if (b == '\r') return;
  v->log[v->logn % sizeof v->log] = (char)b; v->logn++;
  if (b != '\n' && v->ll < (int)sizeof v->line - 1) { v->line[v->ll++] = (char)b; return; }
  v->line[v->ll] = 0;
  { void (*o)(const char *) = hv_out_quiet;
    o("vm"); { char d[8]; int k = 0, x = id; do d[k++] = (char)('0' + x % 10); while (x /= 10); char e[8]; int j = 0; while (k) e[j++] = d[--k]; e[j] = 0; o(e); }
    o(" "); o(v->name); o(": "); o(v->line); o("\n"); }
  v->ll = 0;
}

static void guest_byte(machine *m, int b) { vm_byte(vm_of(m), b); }

static i32 hv_rd(machine *m, u32 a);
static void hv_wr(machine *m, u32 a, i32 val);

/* a string at ADDR in VM 0's memory, into OUT (at most N - 1 bytes) */
static void ctl_string(u32 addr, char *out, u32 n) {
  u32 k = dma_cstring(cm ? cm : ctl, addr, out, n - 1);
  out[k < n ? k : n - 1] = 0;
}
/* LEN bytes at ADDR in VM 0's memory, copied: 0 if they cannot be */
static u8 *ctl_copy(u32 addr, u32 len) {
  if (!len || len > (256u << 20) || pc_heap_free_bytes < len + (64u << 20)) return 0;
  u8 *p = xmalloc(len);
  if (dev_dma_read(cm ? cm : ctl, addr, len, p) != len) { xfree(p); return 0; }
  return p;
}

/* ---- a C4DOS guest's home drive, B: (2026-12-27). C4DOS's disk says
 * DRIVES.SYS HOME=B:, which the page gives it from the browser's store; a
 * hypervisor guest had A: (its boot archive) and the CD alone, and DOS said
 * it had no home. Now vm up gives it one (HOME): a drive of files that can
 * be written, made of /vm/NAME/home.tar, and vm's helper (vm home) takes
 * its files back as a tar (HOMEGET) whenever they changed (HOMEGEN) and
 * writes VM 0's file. Its memory: what the guest writes, held until the
 * machine is taken out (DELETE) ---- */
enum { HOME_MAX = 64u << 20 };          /* a home's tar, at most */
static void home_changed(drive *d) { int id = (int)(uintptr_t)d->ctx; if (id > 0 && id < HV_MAX) vms[id].home_gen++; }
static void home_sink(drive *d, const char *name, blob *b) { (void)name; (void)b; home_changed(d); }
static void home_remove(drive *d, const char *name) { (void)name; home_changed(d); }
static void tar_octal(u8 *f, int w, u32 v) {
  f[w - 1] = 0;
  for (int k = w - 2; k >= 0; k--) { f[k] = (u8)('0' + (v & 7)); v >>= 3; }
}
/* the home drive's files as a ustar, into OUT (0: none, its size alone): its
 * size, -1 a file's bytes not to be had */
static i64 home_tar_make(drive *d, u8 *out) {
  u32 i = 0; const char *k; void *v; i64 n = 0;
  while (smap_next(d->files, &i, &k, &v)) {
    blob *b = v;
    size_t kl = strlen(k);
    if (!b || kl == 0 || kl > 255) continue;
    if (!blob_ready(b)) return -1;
    if (out) {
      u8 *h = out + n;
      memset(h, 0, 512);
      /* a name past 100 bytes: its directories in ustar's prefix */
      size_t cut = 0;
      if (kl > 100) { for (size_t j = kl - 100; j < kl && j <= 155; j++) if (k[j - 1] == '/') { cut = j; break; } if (!cut) continue; }
      memcpy(h, k + cut, kl - cut);
      if (cut) memcpy(h + 345, k, cut - 1);
      tar_octal(h + 100, 8, 0644); tar_octal(h + 108, 8, 0); tar_octal(h + 116, 8, 0);
      tar_octal(h + 124, 12, b->len); tar_octal(h + 136, 12, 0);
      h[156] = '0'; memcpy(h + 257, "ustar", 6); h[263] = '0'; h[264] = '0';
      memset(h + 148, ' ', 8);
      u32 sum = 0; for (int j = 0; j < 512; j++) sum += h[j];
      tar_octal(h + 148, 7, sum); h[155] = ' ';
      memcpy(h + 512, b->bytes, b->len);
      memset(h + 512 + b->len, 0, (512 - (b->len & 511)) & 511);
    }
    n += 512 + (((i64)b->len + 511) & ~(i64)511);
  }
  if (out) memset(out + n, 0, 1024);
  return n + 1024;
}

/* ---- a guest's disk or CD: a file of VM 0's on an IDE disk, as the
 * sectors its ext2 keeps it in (C4IX's SYS_FMAP: `vm` gives them as
 * extents). Read and written on the PC's disk directly, with no turn of
 * VM 0's; VM 0 leaves the file alone while the guest runs (`vm` sees to
 * it). An extent: its first sector in the image, the disk (VM 0's hdN,
 * the PC's block device N), its first sector there, how many; a hole
 * reads zeros ---- */
/* A sparse image (plan-2gb A5, vm create's default; C_SPARSE): a write into
 * a hole -- an MB of the image VM 0's file has no blocks for yet -- goes
 * into a buffer of that whole MB here, zeros around it, and is done. VM 0
 * is asked for the MB (C_ALLOC_ASK: vm's helper, polling), makes its
 * blocks without writing them (SYS_FALLOC) and gives their extents
 * (C_ALLOC_DONE); the buffer is written there, where the MB had none
 * before, and the extents merged into the map. The guest's disk commands
 * cannot wait for VM 0 -- dev.c's queue is one for every disk, and VM 0
 * may share the guest's processor -- so the guest never waits: with
 * SP_SOFT pieces held, or VM 0's disk full, it is paused at its slice's end
 * (sp_tick) until they are written (full: "paused, VM 0's disk is full",
 * and vm resume asks again); a flush with MBs held pauses it until they
 * are on the disk. Reads of a held MB come from its buffer */
/* ("an MB" above and below: a piece of SP_SECT sectors, 64 KB, which VM 0
 * makes at a time: a 200 GB guest's mkfs writes a group's bitmaps every
 * 128 MB, 1600 pieces, 100 MB of VM 0's disk, where whole MBs were 1.6 GB.
 * Zeros written into a hole leave it one -- it reads as zeros -- so mkfs's
 * zeroed inode tables cost nothing.) Held: 16 MB before a pause, 64 at most */
/* (and 24 MB held across every guest pauses the one adding to it; 40 MB, or
 * memory not to be had, refuses the write, which the log says) */
enum { SP_SECT = 128, SP_SOFT = 256, SP_HARD = 512, SP_ALL_SOFT = 384, SP_ALL_HARD = 640 };
static volatile int sp_all;             /* pieces held, every guest's */
static u32 sp_gens;                     /* a disk's generation: each C_DISK's own */
enum { SP_FREE, SP_WANT, SP_ASKED, SP_FULL };
struct spend { u32 mb; int st; u8 *buf; };
/* A sparse image's discards (plan-trim; dev.c BLK_CMD 4): the guest's
 * ext2 says which of its blocks it freed. What the map has there, in whole
 * blocks of VM 0's file (tspb sectors, C_TRIMON), is cut out of it -- the
 * guest reads zeros there from now on, and a write there is a hole's,
 * held as any -- and queued as a punch (pq): vm's helper asks for it
 * (C_PUNCH_ASK), frees the file's blocks (SYS_FPUNCH) and says so
 * (C_PUNCH_DONE). A held piece in the range is freed where it is wholly
 * inside and not yet asked for, else the range's part of it zeroed, and
 * not punched: its blocks may be being made (fstrim, later, gets it).
 * The rule that keeps VM 0's file and the map one: a piece is never asked
 * for while a punch over it waits or runs (C_ALLOC_ASK), and a punch is
 * queued only for what the map had and no piece holds, so no block a
 * punch frees is one the map has or a piece's write will go to. A full
 * queue leaves the rest of the discard undone (a discard is advice); a
 * disk given again (C_DISK) waits until the queue is empty, as it waits
 * for what is held. Every range is checked against the image's sectors
 * before anything is cut, and none wraps (u64) */
enum { SP_PQ = 1024 };
enum { PQ_QUEUED = 1, PQ_ASKED = 2 };
struct sppunch { u32 lo, n; int st; };
struct xmap { u32 n, sectors; u32 *e;                 /* e: 4 words an extent */
  int id;                                             /* the guest's whose disk it is (C_DISK) */
  struct spend *pend; volatile int held; int flushing;      /* sparse: its MBs held (SP_HARD) */
  u32 gen;                                            /* C_DISK's: a helper of another image's is told no */
  u32 tspb; struct sppunch *pq; int npq;              /* discards (above): VM 0's sectors a block, the punches */
  unsigned long long trimmed;                         /* sectors cut out of the map by discards */
  u32 ndisc, nfreed, nzeroed;                         /* discards, held pieces they freed, and zeroed part of */
  volatile i64 asked_at;                              /* when VM 0's helper last asked (C_ALLOC_ASK, C_PUNCH_ASK): it polls every 10 ms */
  int silent; };                                      /* its silence said (sp_silent) */
static struct xmap *sp_map(int id);
static struct xmap *xmap_new(u32 table, u32 n, u32 sectors) {
  if (n > (1u << 20) || (!n && !sectors)) return 0;   /* none: a sparse image not yet written */
  struct xmap *x = xmalloc(sizeof *x);
  x->n = n; x->sectors = sectors;
  x->e = xmalloc((size_t)n * 16);
  /* the table is VM 0's words, 4 an extent: at 32 bits the u32s
   * themselves; the 64-bit hypervisor's (C4PC_W64) each a word, its low
   * half the number (vm's ints: test-c4pc-ce) */
  u32 len = n * 4 * (u32)sizeof(word);
  u8 *t = sizeof(word) == 4 ? (u8 *)x->e : xmalloc(len);
  if (dev_dma_read(cm ? cm : ctl, table, len, t) != len) { if (t != (u8 *)x->e) xfree(t); xfree(x->e); xfree(x); return 0; }
  if (t != (u8 *)x->e) { for (u32 k = 0; k < 4 * n; k++) x->e[k] = (u32)((word *)t)[k]; xfree(t); }
  for (u32 k = 0; k < n; k++)
    if (x->e[4 * k + 1] >= (u32)ctl->nblk || x->e[4 * k + 2] + x->e[4 * k + 3] < x->e[4 * k + 2] ||
        x->e[4 * k + 2] + x->e[4 * k + 3] > ctl->blk[x->e[4 * k + 1]]->sectors) { xfree(x->e); xfree(x); return 0; }
  return x;
}
/* guest V paused now, by what its sparse disk holds (a write's own call, or
 * VM 0's answer): its next slice (4 ms at most from now) is not run. sp_tick
 * would come too late -- it runs on processor 0, VM 0's, which may be busy
 * a second or more, while a guest on its own processor fills its buffers at
 * the speed of memory. A guest of several CPUs is left to sp_tick (par_pause).
 * This runs where the write is done -- the guest's processor, or any at an
 * engine's boundary (dev.c blk_apump) -- without the device lock that orders
 * processor 0's changes of state (C_PAUSE, C_STOP, sp_tick, a halt): so
 * S_RUN to S_PAUSE by compare-and-swap, as theirs out of S_RUN are, and not
 * over a stop (C_STOP marks the machine halted before it resumes it).
 * paused_at is set before: no one reads it while it runs */
/* a guest its sparse disk may pause: a C4 one not halted, a Linux one
 * (plan or1k-sparse P2) not finished */
static int sp_live(vm *v) { return v->kind == K_OR1K ? !v->fin : v->m && !v->m->halted; }
static void sp_pause_now(vm *v) {
  v->sp_req = 1;
  if (v->par || !sp_live(v) || __atomic_load_n(&v->state, __ATOMIC_ACQUIRE) != S_RUN) return;
  v->paused_at = plat_now_ms();
  int run = S_RUN;
  if (__atomic_compare_exchange_n(&v->state, &run, S_PAUSE, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE) && !v->sp_pause) v->sp_pause = 1;
}
/* processor 0's S_RUN to S_PAUSE (C_PAUSE, sp_tick): 1 if it was running */
static int pause_run(vm *v) {
  int run = S_RUN;
  if (!__atomic_compare_exchange_n(&v->state, &run, S_PAUSE, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return 0;
  v->paused_at = plat_now_ms();
  if (v->par) E(v)->par_pause(v->m->smp, 1);
  return 1;
}
/* sparse: MB's held slot, or -1 */
static int sp_find(struct xmap *x, u32 mb) {
  for (int k = 0; k < SP_HARD; k++) if (x->pend[k].st != SP_FREE && x->pend[k].mb == mb) return k;
  return -1;
}
/* ... one made for it, its buffer zeros: VM 0 to be asked for it. -1 with
 * SP_HARD held (the guest paused at SP_SOFT, so a slice's writes past it) */
static int sp_take(struct xmap *x, u32 mb) {
  int k = 0;
  while (k < SP_HARD && x->pend[k].st != SP_FREE) k++;
  if (k == SP_HARD || sp_all >= SP_ALL_HARD) {
    hv_out("c4pc: hv: a sparse disk's writes: "); outn((k == SP_HARD ? SP_HARD : sp_all) * SP_SECT / 2048);
    hv_out(k == SP_HARD ? " MB held, VM 0 not answering: refused\n" : " MB held by every guest: refused\n");
    vms[x->id].sp_req = 1;
    return -1;
  }
  /* zeros; and no memory is no stop of the PC (xmalloc's), but a refusal */
  u8 *b = calloc(1, (size_t)SP_SECT * 512);
  if (!b) { hv_out("c4pc: hv: no memory to hold a sparse disk's write: refused\n"); vms[x->id].sp_req = 1; return -1; }
  x->pend[k].buf = b;
  x->pend[k].mb = mb; x->pend[k].st = SP_WANT;
  ++sp_all;
  if (++x->held >= SP_SOFT || sp_all >= SP_ALL_SOFT) sp_pause_now(&vms[x->id]);
  return k;
}
/* N bytes at P all zero: 1 */
static int sp_zeros(const u8 *p, size_t n) {
  size_t i = 0;
  while (i + 8 <= n) { u64 w; memcpy(&w, p + i, 8); if (w) return 0; i += 8; }
  while (i < n) if (p[i++]) return 0;
  return 1;
}
/* N sectors at LBA of the image: 0, or -1 */
static int xmap_rw(struct xmap *x, int write, u32 lba, u32 n, u8 *buf) {
  if (lba >= x->sectors || n > x->sectors - lba) return -1;
  while (n) {
    u32 lo = 0, hi = x->n;
    while (hi - lo > 1) { u32 mid = (lo + hi) / 2; if (x->e[4 * mid] <= lba) lo = mid; else hi = mid; }
    u32 *e = x->e + 4 * lo, k;
    if (x->n && lba >= e[0] && lba < e[0] + e[3]) {
      k = e[0] + e[3] - lba; if (k > n) k = n;
      blkdev *b = ctl->blk[e[1]];
      if (b->rw(b, write, e[2] + (lba - e[0]), k, buf)) return -1;
    } else {
      /* a hole: up to the next extent, and the MB's end; a held MB's buffer (sparse) */
      u32 next = !x->n ? x->sectors : lba < e[0] ? e[0] : (lo + 1 < x->n ? x->e[4 * (lo + 1)] : x->sectors);
      k = next - lba; if (k > n) k = n;
      u32 mb = lba / SP_SECT, left = (mb + 1) * SP_SECT - lba;
      if (k > left) k = left;
      int s = x->pend ? sp_find(x, mb) : -1;
      if (write) {
        /* zeros into a hole: it reads so already (mkfs's inode tables) */
        if (s < 0 && sp_zeros(buf, (size_t)k * 512)) { lba += k; n -= k; buf += (size_t)k * 512; continue; }
        if (!x->pend || (s < 0 && (s = sp_take(x, mb)) < 0)) return -1;
        memcpy(x->pend[s].buf + (size_t)(lba % SP_SECT) * 512, buf, (size_t)k * 512);
      } else if (s >= 0) memcpy(buf, x->pend[s].buf + (size_t)(lba % SP_SECT) * 512, (size_t)k * 512);
      else memset(buf, 0, (size_t)k * 512);
    }
    lba += k; n -= k; buf += (size_t)k * 512;
  }
  return 0;
}
typedef struct { blkdev b; struct xmap *x; } xblk;
static int xblk_rw(blkdev *b, int write, u32 lba, u32 n, u8 *buf) { return xmap_rw(((xblk *)b)->x, write, lba, n, buf); }
/* the guest's flush is a flush of the disks its sectors are on (dev.c has
 * the disks' lock, the commands that do not wait finished): until
 * 2026-12-18 there was none, and it was told its writes were safe */
static int xblk_flush(blkdev *b) {
  struct xmap *x = ((xblk *)b)->x;
  if (x->held) { x->flushing = 1; sp_pause_now(&vms[x->id]); }   /* sparse: its held MBs first (sp_tick resumes it) */
  u32 done = 0; int r = 0;
  for (u32 k = 0; k < x->n; k++) {
    u32 d = x->e[4 * k + 1];
    if (d >= 32 || (done >> d & 1)) continue;
    done |= 1u << d;
    if (ctl->blk[d]->flush && ctl->blk[d]->flush(ctl->blk[d])) r = -1;
  }
  return r;
}
/* sparse: does [LO, HI) of the image meet a queued or asked punch: 1 or 0 */
static int sp_punching(struct xmap *x, u32 lo, u32 hi) {
  for (int k = 0; x->pq && k < SP_PQ; k++)
    if (x->pq[k].st && x->pq[k].lo < hi && lo < x->pq[k].lo + x->pq[k].n) return 1;
  return 0;
}
static void sp_merge(struct xmap *x, u32 lo, u32 hi, const u32 *t, u32 ne);
static int sp_mapped(struct xmap *x, u32 s, u32 max, u32 *run);
/* [LO, HI) of the image queued as a punch, merged with a queued one it
 * touches: 1, or 0 where the queue is full */
static int sp_punch_add(struct xmap *x, u32 lo, u32 hi) {
  int fr = -1;
  for (int k = 0; k < SP_PQ; k++) {
    struct sppunch *p = &x->pq[k];
    if (!p->st) { if (fr < 0) fr = k; continue; }
    if (p->st == PQ_QUEUED && p->lo + p->n == lo) { p->n += hi - lo; return 1; }
    if (p->st == PQ_QUEUED && hi == p->lo) { p->lo = lo; p->n += hi - lo; return 1; }
  }
  if (fr < 0) return 0;
  x->pq[fr].lo = lo; x->pq[fr].n = hi - lo; x->pq[fr].st = PQ_QUEUED; x->npq++;
  return 1;
}
/* [LO, HI) cut from the map and queued as a punch, where the queue has
 * room: what of it the map had alone matters, and only that is queued */
static void sp_cut(struct xmap *x, u32 lo, u32 hi) {
  u32 at = lo;
  while (at < hi) {
    u32 run;
    int m = sp_mapped(x, at, hi - at, &run);
    if (!m) { at += run; continue; }
    if (!sp_punch_add(x, at, at + run)) return;
    sp_merge(x, at, at + run, 0, 0);
    x->trimmed += run;
    at += run;
  }
}
/* the guest's discard (dev.c BLK_CMD 4, the disks' lock held): above */
static int xblk_discard(blkdev *b, u32 lba, u32 n) {
  struct xmap *x = ((xblk *)b)->x;
  u32 spb = x->tspb;
  if (!spb || !x->pq || !x->pend) return 0;
  if (!n || lba >= x->sectors || n > x->sectors - lba) return -1;   /* (dev.c's check, again: nothing past the image) */
  x->ndisc++;
  /* whole blocks of VM 0's file only */
  u64 lo = ((u64)lba + spb - 1) / spb * spb, hi = ((u64)lba + n) / spb * spb;
  if (hi > x->sectors) hi = x->sectors;
  if (lo >= hi) return 0;
  /* the pieces held there (SP_SECT sectors each, block-aligned: spb divides it) */
  for (int k = 0; k < SP_HARD; k++) {
    struct spend *p = &x->pend[k];
    if (p->st == SP_FREE) continue;
    u64 pl = (u64)p->mb * SP_SECT, ph = pl + SP_SECT;
    if (ph <= lo || pl >= hi) continue;
    if (pl >= lo && ph <= hi && p->st != SP_ASKED) {
      xfree(p->buf); p->buf = 0; p->st = SP_FREE;
      x->held--; sp_all--; x->nfreed++;
      continue;
    }
    x->nzeroed++;
    u64 zl = pl > lo ? pl : lo, zh = ph < hi ? ph : hi;
    memset(p->buf + (size_t)(zl - pl) * 512, 0, (size_t)(zh - zl) * 512);
  }
  /* the rest, a piece at a time, cut where no piece is held */
  u64 at = lo;
  while (at < hi) {
    u64 pe = (at / SP_SECT + 1) * SP_SECT, e = pe < hi ? pe : hi;
    if (sp_find(x, (u32)(at / SP_SECT)) < 0) sp_cut(x, (u32)at, (u32)e);
    at = e;
  }
  return 0;
}
/* ... and a flush that may say not yet (dev.c BLK_CMD 11: plan-spflush fix
 * 4): pieces still held, 1, and the guest is NOT paused for it -- its
 * kernel asks again, and says its sync failed after a while; nothing held
 * is dropped, and written when VM 0 makes room. Else the disks' flush, as
 * xblk_flush */
static int xblk_flush_try(blkdev *b) {
  struct xmap *x = ((xblk *)b)->x;
  if (x->held) return 1;
  u32 done = 0; int r = 0;
  for (u32 k = 0; k < x->n; k++) {
    u32 d = x->e[4 * k + 1];
    if (d >= 32 || (done >> d & 1)) continue;
    done |= 1u << d;
    if (ctl->blk[d]->flush && ctl->blk[d]->flush(ctl->blk[d])) r = -1;
  }
  return r;
}
static blkdev *xmap_blk(struct xmap *x, const char *name) {
  xblk *d = xmalloc(sizeof *d);
  memset(d, 0, sizeof *d);
  d->b.sectors = x->sectors; d->b.flags = 0; d->b.rw = xblk_rw; d->b.flush = xblk_flush; d->b.ctx = x; d->x = x;
  d->b.flush_try = xblk_flush_try;
  const char *t = "a file of VM 0's: ";
  int k = 0;
  while (*t && k < 47) d->b.what[k++] = *t++;
  while (*name && k < 47) d->b.what[k++] = *name++;
  d->b.what[k] = 0;
  return &d->b;
}
/* the CD's 2048-byte blocks */
static int xmap_cd_rd(void *ctx, u32 lba, u32 n, u8 *buf) { return xmap_rw(ctx, 0, lba * 4, n * 4, buf); }

/* a halted guest's memory given back: its arena and its screen's canvas
 * (the machine itself, small, is kept for its counts: the engine has no
 * free of the rest), so that starting it again, or another, has the room */
static void release(vm *v) {
  machine *m = v->m;
  if (!m || !m->u8) return;
  dev_blk_forget(m);
  /* what it wrote is on the disks, however it ended (a C4IX that shut down
   * has asked for it already) */
  if (m->dv->nblk && dev_blk_flush(m->dv->blk, m->dv->nblk)) { hv_out("c4pc: hv: "); hv_out(v->name); hv_out("'s disks could not be flushed\n"); }
  net_detach(m);
  xfree(m->u8); m->u8 = 0;
  /* its MMUs' tables, CPU 0's and the others' (4-9 MB each): kept, every
   * start's leaked, and walled off its arena's hole (engine.c machine_new) */
  { const struct engops *e = E(v);
    if (m->smp) for (int k = 1; k < m->smp->n; k++) if (m->smp->cpu[k]->mmu) e->mmu_free(m->smp->cpu[k]);
    if (m->mmu) e->mmu_free(m); }
  if (m->gui) { extern void gui_release(gui *g); gui_release(m->gui); m->gui = 0; }
  if (m->snd) { snd_free(m->snd); m->snd = 0; }
  hvl l; hvt_vm(&l, "released", (int)(v - vms)); hvt_s(&l, ": its memory given back"); hvt_heap(&l); hvt_end(&l);
}
/* the pool's processor with the fewest machines on it, or 0 */
/* the pool's processors a guest of several CPUs has to itself (its CPU k
 * on procs[k]): owner[k] its id */
static int owner[32];
static int guests_on(int k, int id) {
  int n = 0;
  for (int j = 1; j < HV_MAX; j++) if (j != id && vms[j].cpu == k && (vms[j].state == S_RUN || vms[j].state == S_PAUSE)) n++;
  return n;
}
static int excl = -1;                   /* the attached machine's processor, its own (place_attached), or -1 */
static int pick_cpu(int id) {
  if (pool_hi <= pool_lo) return 0;
  int best = 0, bn = 1 << 30;
  for (int k = pool_lo; k < pool_hi; k++) {
    if (owner[k] && owner[k] != id) continue;
    int n = guests_on(k, id) + (k == excl ? 1000 : 0);     /* the attached machine's: only if nothing else is left */
    if (n < bn) { bn = n; best = k; }
  }
  return best;                          /* 0: every one is another's alone (hv_run, on 0) */
}
/* N processors of the pool with nothing on them, for guest ID's CPUs: 1
 * and PROCS, or 0 (they take turns on one, as with no pool) */
static int claim(int id, int n, int *procs) {
  int got = 0;
  for (int k = pool_lo; k < pool_hi && got < n; k++)
    if ((!owner[k] || owner[k] == id) && !guests_on(k, id)) procs[got++] = k;
  if (got < n) return 0;
  for (int i = 0; i < n; i++) owner[procs[i]] = id;
  return 1;
}
static void unclaim(int id) { for (int k = 0; k < 32; k++) if (owner[k] == id) owner[k] = 0; }
/* a slice of guest V's, on processor K: 1 if it is K's to run now -- no
 * other processor is running it, and it is K's (ANY: whoever's it is,
 * for processor 0 finishing a halt). Its accelerators' place follows
 * it (accel.h acc_k), so that a move between slices takes nothing along */
static u32 slices_waited;               /* a slice skipped: its machine still running elsewhere (INFO) */
static int slice_take(vm *v, int k, int any) {
  int none = -1;
  if (!__atomic_compare_exchange_n(&v->on, &none, k, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) { slices_waited++; return 0; }
  if (!any && v->cpu != k) { __atomic_store_n(&v->on, -1, __ATOMIC_RELEASE); return 0; }
  machine *m = v->m;
  if (m) {
    m->acc_k = k;
    if (m->smp && !v->par) for (int i = 0; i < m->smp->n; i++) m->smp->cpu[i]->acc_k = k;
  }
  return 1;
}
static void slice_done(vm *v) { __atomic_store_n(&v->on, -1, __ATOMIC_RELEASE); }
/* guest ID onto processor K -- 0, or one of the pool's that no guest of
 * several CPUs has to itself -- from its next slice (PLACE, 22). A guest
 * whose CPUs have processors of their own (par) stays: 0, or -1 */
static int hv_move(int id, int k) {
  if (id <= 0 || id >= HV_MAX) return -1;
  vm *v = &vms[id];
  if ((v->state != S_RUN && v->state != S_PAUSE) || v->par || !v->m) return -1;
  if (k != 0 && (k < pool_lo || k >= pool_hi)) return -1;
  if (k && owner[k] && owner[k] != id) return -1;
  int was = v->cpu;
  if (was == k) return 0;
  lk(1);
  v->cpu = k;
  v->nap_until = 0;
  lk(-1);
  wake(k); wake(was);
  { hvl l; hvt_vm(&l, "moved", id); hvt_s(&l, " from processor "); hvt_n(&l, was); hvt_s(&l, " to "); hvt_n(&l, k); hvt_end(&l); }
  hv_out("c4pc: hv: vm"); outn(id); hv_out(" "); hv_out(v->name); hv_out(" moved from processor "); outn(was);
  hv_out(" to "); outn(k); hv_out("\n");
  return 0;
}
/* The placement (2026-12-03, docs/c4pc-hypervisor.md "Moving a guest"):
 * the attached machine has a pool processor to itself -- measured in
 * QEMU, its own processor gave a game the most frames, more than
 * processor 0 (VM 0's loop, the screen and the mixing share that) and
 * four times what a processor shared with a busy guest gave -- and the
 * others are spread over the rest, again at each attach, detach, start
 * and halt. `vm place off` (PLACE with A0 0) leaves them where they are */
static int place_auto = 1;
/* may guest J be moved by the placement: running or paused, one CPU or
 * several taking turns, not the attached one */
static int movable(int j) {
  vm *v = &vms[j];
  return (v->state == S_RUN || v->state == S_PAUSE) && !v->par && v->m && !v->fin && j != attached;
}
/* the pool processor, not K and not another's alone, with the fewest
 * machines on it (the attached one's last), or 0 */
static int quietest(int k) {
  int best = 0, bn = 1 << 30;
  for (int j = pool_lo; j < pool_hi; j++) {
    if (j == k || owner[j]) continue;
    int n = guests_on(j, 0) + (j == excl ? 1000 : 0);
    if (n < bn) { bn = n; best = j; }
  }
  return best;
}
/* the others spread: while some processor (0 counting VM 0 as one) has
 * two more than the quietest pool processor, one of its movable guests
 * goes there. The attached machine's processor is left out */
static void rebalance(void) {
  if (!place_auto || pool_hi <= pool_lo) return;
  for (int round = 0; round < 2 * HV_MAX; round++) {
    int q = quietest(-1);
    if (!q || q == excl) return;
    int qn = guests_on(q, 0), from = -1, fn = 0;
    for (int k = 0; k < pool_hi; k++) {
      if (k && k < pool_lo) continue;                     /* VM 0's other CPUs' */
      if (k == excl || (k && owner[k])) continue;
      int n = guests_on(k, 0) + (k == 0 ? 1 : 0);
      if (n > fn) { fn = n; from = k; }
    }
    if (from < 0 || fn - qn < 2) return;
    int who = 0;
    for (int j = 1; j < HV_MAX && !who; j++) if (vms[j].cpu == from && movable(j)) who = j;
    if (!who || hv_move(who, q)) return;
  }
}
/* guest ID attached: a pool processor of its own -- an empty one, or
 * the one it is on (or the quietest) with the others moved off it */
static void place_attached(int id) {
  excl = -1;
  if (!place_auto || pool_hi <= pool_lo) return;
  vm *g = &vms[id];
  if (id && !g->par && g->m) {
    int k = g->cpu;
    if (k < pool_lo || k >= pool_hi || guests_on(k, id)) {
      int e = 0;
      for (int j = pool_lo; j < pool_hi && !e; j++) if (!owner[j] && !guests_on(j, id)) e = j;
      if (e) k = e;
      else if (k < pool_lo || k >= pool_hi) k = pick_cpu(id);
      if (k && k != g->cpu) hv_move(id, k);
    }
    if (k >= pool_lo && k < pool_hi) {
      excl = k;
      for (int j = 1; j < HV_MAX; j++)
        if (j != id && vms[j].cpu == k && movable(j)) hv_move(j, quietest(k));
    }
  }
  rebalance();
}
/* ARGS as a machine that boots from its disk has them (BOOTDEV): --root
 * ROOT first, any other --root and its word left out, every other word
 * as it was, into OUT (256) */
static void boot_args(const char *args, const char *root, char *out) {
  int n = 0;
  const char *r = "--root ";
  while (*r) out[n++] = *r++;
  for (r = root; *r && n < 40; r++) out[n++] = *r;
  for (const char *p = args; *p;) {
    while (*p == ' ') p++;
    if (!*p) break;
    const char *w = p;
    while (*p && *p != ' ') p++;
    if (p - w == 6 && !memcmp(w, "--root", 6)) { while (*p == ' ') p++; while (*p && *p != ' ') p++; continue; }
    if (n + 1 + (p - w) >= 255) break;
    out[n++] = ' ';
    while (w < p) out[n++] = *w++;
  }
  out[n] = 0;
}
/* a root device's name as BOOTDEV takes it: letters and digits, 1 to 15
 * (hd0p1) */
static int root_ok(const char *r) {
  int n = 0;
  for (; r[n]; n++) if (n >= 15 || !((r[n] >= 'a' && r[n] <= 'z') || (r[n] >= '0' && r[n] <= '9'))) return 0;
  return n > 0;
}
/* the asks BOOTDEV has had that VM 0 has not taken yet (vm.cfg is its, on
 * its disk): a machine's name, 1 its disk (and the root) or 2 its archive.
 * Kept by the name, so a machine deleted and made again (Machines' Start,
 * vm up) is still asked for */
enum { BOOTQ = 8 };
static struct { char name[32]; int dev; char root[16]; } bootq[BOOTQ];
static void bootq_put(const char *name, int dev, const char *root) {
  int k = 0, free_k = -1;
  for (; k < BOOTQ; k++) {
    if (bootq[k].dev && !strcmp(bootq[k].name, name)) break;
    if (!bootq[k].dev && free_k < 0) free_k = k;
  }
  if (k == BOOTQ) k = free_k >= 0 ? free_k : 0;
  memcpy(bootq[k].name, name, sizeof bootq[k].name);
  memcpy(bootq[k].root, root, sizeof bootq[k].root);
  bootq[k].dev = dev;
}

/* ---- Linux on OpenRISC 1000 (plan B, pc/hvor1k.c): a guest with no
 * machine. Its kernel and 9p root (the base set) are read whole from VM 0's
 * CD drive at its start, /boot/or1k on the C4PC disc; its console is a
 * guest's (vm_byte); bytes typed at it wait in kq for its own processor ---- */
void hv_attach(int id);
static void kq_push(vm *v, int c) {
  u32 t = v->kq_t;
  if (t - v->kq_h >= sizeof v->kq) return;
  v->kq[t % sizeof v->kq] = (u8)c;
  __atomic_store_n(&v->kq_t, t + 1, __ATOMIC_RELEASE);
}
static int view_id;                    /* (a tentative definition: the guest Machines drew last, below) */
static void sq_push(vm *v, int c) {
  u32 t = v->sq_t;
  if (t - v->sq_h >= sizeof v->sq) return;
  v->sq[t % sizeof v->sq] = (u8)c;
  __atomic_store_n(&v->sq_t, t + 1, __ATOMIC_RELEASE);
}
/* a DOM key code (Machines' INPUT) as a Linux key code: jor1k's
 * dev/keyboard.js kc2kc, which its kernel's keyboard driver reads */
static const u8 KC2KC[230] = {
  0, 0, 0, 0, 0, 0, 0, 0, 14, 15, 0, 0, 0, 28, 0, 0,
  42, 29, 56, 119, 58, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0,
  57, 104, 109, 107, 102, 105, 103, 106, 108, 0, 0, 0, 0, 110, 111, 0,
  11, 2, 3, 4, 5, 6, 7, 8, 9, 10, 0, 39, 0, 13, 0, 0,
  0, 30, 48, 46, 32, 18, 33, 34, 35, 23, 36, 37, 38, 50, 49, 24,
  25, 16, 19, 31, 20, 22, 47, 17, 45, 21, 44, 0, 0, 0, 0, 0,
  82, 79, 80, 81, 75, 76, 77, 71, 72, 73, 55, 77, 0, 12, 83, 181,
  59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 87, 88, 0, 0, 0, 0,
  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
  69, 70, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 12, 0, 0,
  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 39, 13, 51, 12, 52, 53,
  40, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 26, 43, 27, 40, 0,
  0, 0, 0, 0, 0, 0,
};
static void or1k_files_free(vm *v) {
  xfree(v->okern); xfree(v->oidx); xfree(v->oblob);
  v->okern = v->oidx = v->oblob = 0; v->okern_n = v->oidx_n = v->oblob_n = 0;
}
static void or1k_out(void *ctx, int c) { vm *v = ctx; lk(1); vm_byte((int)(v - vms), c); lk(-1); }
static void or1k_log(void *ctx, const char *s) {
  vm *v = ctx;
  hv_out("c4pc: hv: vm"); outn((int)(v - vms)); hv_out(" "); hv_out(v->name); hv_out(": or1k: "); hv_out(s);
}
/* N bytes at OFF of file K of guest V's copy on VM 0's disk (omap[K]),
 * the disks' lock taken a chunk at a time (as C_BOOTMAP) */
static int omap_read(vm *v, int k, u32 off, u32 n, u8 *dst) {
  struct xmap *x = v->omap[k];
  if (!x || off > v->omap_len[k] || n > v->omap_len[k] - off) return -1;
  u8 *s = xmalloc(128 * 512);
  int bad = 0;
  while (n && !bad) {
    u32 lba = off / 512, skip = off % 512, c = n > 128 * 512 - skip ? 128 * 512 - skip : n;
    u32 ns = (skip + c + 511) / 512;
    dev_blk_hold(1);
    bad = xmap_rw(x, 0, lba, ns, s);
    dev_blk_hold(0);
    memcpy(dst, s + skip, c);
    dst += c; off += c; n -= c;
  }
  xfree(s);
  return bad ? -1 : 0;
}
static void omap_free(vm *v) {
  for (int k = 0; k < 3; k++) if (v->omap[k]) { xfree(v->omap[k]->e); xfree(v->omap[k]); v->omap[k] = 0; }
}
/* N bytes at OFF of guest CTX's blob, from the CD, 64 KB at a time with
 * the device lock taken for each (the drive is VM 0's too); or from its
 * copy on VM 0's disk */
static int or1k_cd_blob(void *ctx, u32 off, u32 n, u8 *dst) {
  vm *v = ctx;
  if (v->omap[2]) return omap_read(v, 2, off, n, dst);
  if (!v->ocd || off > v->oblob_size || n > v->oblob_size - off) return -1;
  for (u32 k = 0; k < n;) {
    u32 c = n - k > 65536 ? 65536 : n - k;
    lk(1);
    u32 got = v->ocd->pread(v->ocd, v->oblob_where, off + k, dst + k, c);
    lk(-1);
    if (got != c) return -1;
    k += c;
  }
  return 0;
}
/* guest CTX's disk (C_DISK's, vm.cfg's disk: its /home), N sectors at
 * LBA, the disks' lock taken a piece at a time; WRITE 2 flushes it */
static int or1k_disk_rw(void *ctx, int write, u32 lba, u32 n, u8 *buf) {
  vm *v = ctx;
  blkdev *b = v->disk;
  if (!b) return -1;
  if (write == 2) { dev_blk_hold(1); int r = b->flush ? b->flush(b) : 0; dev_blk_hold(0); return r; }
  while (n) {
    u32 c = n > 128 ? 128 : n;
    dev_blk_hold(1);
    int r = b->rw(b, write, lba, c, buf);
    dev_blk_hold(0);
    if (r) return -1;
    lba += c; n -= c; buf += (size_t)c * 512;
  }
  return 0;
}
/* NAME on drive D, whole: 0, or -1 not there, -2 not read */
static int cd_whole(drive *d, const char *name, u8 **out, u32 *n) {
  u32 size, where;
  if (!d->find || !d->pread || d->find(d, name, &size, &where)) return -1;
  u8 *b = xmalloc(size ? size : 1);
  for (u32 off = 0; off < size;) {
    u32 k = size - off > 65536 ? 65536 : size - off;
    if (d->pread(d, where, off, b + off, k) != k) { xfree(b); return -2; }
    off += k;
  }
  *out = b; *n = size;
  return 0;
}
static int start_or1k(int id) {
  vm *v = &vms[id];
  for (int j = 1; j < HV_MAX; j++)
    if (j != id && vms[j].kind == K_OR1K && (vms[j].state == S_RUN || vms[j].state == S_PAUSE)) {
      hv_out("c4pc: hv: vm"); outn(id); hv_out(" "); hv_out(v->name); hv_out(": one Linux on OpenRISC at a time for now ("); hv_out(vms[j].name); hv_out(" runs)\n");
      return -4;
    }
  /* its memory: a power of two, 32 to 512 MB (plan-or1kpg's pair: 512) */
  u32 mb = 32;
  while (mb < v->mb && mb < 512) mb <<= 1;
  if (pc_heap_free_bytes < ((mb + 48) << 20)) { hv_out("c4pc: hv: no room for vm"); outn(id); hv_out("'s memory\n"); return -2; }
  drive *cd = 0;
  for (int k = 0; k < ctl->dv->ndrives && !cd; k++) {
    drive *d = ctl->dv->drives[k]; u32 sz, wh;
    if (d->rescan && d->find && !d->find(d, "boot/or1k/vmlinux.gz", &sz, &wh)) cd = d;
  }
  if (!cd && !v->omap[0]) { hv_out("c4pc: hv: vm"); outn(id); hv_out(" "); hv_out(v->name); hv_out(": no C4PC disc with Linux on OpenRISC (/boot/or1k) in a CD drive, and no copy in /vm/images/or1k (vm images)\n"); return -5; }
  or1k_files_free(v);
  /* its set: the full one (bash, gcc, python, X ...), or with args
   * fs=base busybox and /etc alone; packed (mkbootfs.js --packed), so the
   * blob stays on the CD and a file is read when Linux first opens it */
  const char *set = "full";
  for (const char *q = v->args; *q; q++) if (!strncmp(q, "fs=base", 7)) set = "base";
  char ip[40], bp[40];
  memcpy(ip, "boot/or1k/", 10); memcpy(ip + 10, set, 4); memcpy(ip + 14, ".idx", 5);
  memcpy(bp, "boot/or1k/", 10); memcpy(bp + 10, set, 4); memcpy(bp + 14, ".blob", 6);
  v->ocd = cd;
  int from_disk = v->omap[0] && v->omap[1] && v->omap[2];
  if (from_disk) {
    /* the copy on VM 0's disk (vm up gave its extents): the kernel and the index whole */
    v->okern_n = v->omap_len[0]; v->oidx_n = v->omap_len[1];
    v->okern = xmalloc(v->okern_n ? v->okern_n : 1); v->oidx = xmalloc(v->oidx_n ? v->oidx_n : 1);
    if (omap_read(v, 0, 0, v->okern_n, v->okern) || omap_read(v, 1, 0, v->oidx_n, v->oidx)) {
      or1k_files_free(v);
      hv_out("c4pc: hv: vm"); outn(id); hv_out(" "); hv_out(v->name); hv_out(": /vm/images/or1k did not read whole\n");
      return -5;
    }
  } else if (!cd || cd_whole(cd, "boot/or1k/vmlinux.gz", &v->okern, &v->okern_n) || cd_whole(cd, ip, &v->oidx, &v->oidx_n) ||
      !cd->find || cd->find(cd, bp, &v->oblob_size, &v->oblob_where)) {
    or1k_files_free(v);
    hv_out("c4pc: hv: vm"); outn(id); hv_out(" "); hv_out(v->name); hv_out(": /boot/or1k on the CD did not read whole\n");
    return -5;
  }
  vt_init(&v->vt, 0);
  v->vt.reply = vt_answer; v->vt.ctx = v;
  v->m = 0; v->on = -1; v->nap_until = 0; v->ll = 0; v->fin = 0; v->slept_at = 0; v->idle_ms = 0; v->rep_cyc = 0; v->rep_frames = 0;
  v->stop_req = 0; v->kq_h = v->kq_t = 0; v->sq_h = v->sq_t = 0; v->par = 0;
  if (!v->og) v->og = gui_new(0, 640, 400);   /* black until its framebuffer is drawn: its text screen shows */
  v->fb_at = 0;
  or1kg_cfg c = { mb, v->okern, v->okern_n, v->oidx, v->oidx_n, 0, 0, or1k_cd_blob, or1k_out, or1k_log, v, 0, {0} };
  /* its ethoc on the switch, as a c4 machine's card (net_attach): nat by
   * default, vm net's; its lease asks as its name */
  v->port = c.net = net_attach_id(id, v->name, c.mac);
  if (v->disk) { c.blk_sectors = v->disk->sectors; c.blk_rw = or1k_disk_rw; }
  v->host[0] = 0;
  dhcp_rename(id, v->name);
  if (or1kg_boot(&c)) { net_detach_port(v->port); v->port = 0; or1k_files_free(v); hv_out("c4pc: hv: vm"); outn(id); hv_out(" did not boot\n"); return -3; }
  v->cpu = pick_cpu(id);
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  __atomic_store_n(&v->state, S_RUN, __ATOMIC_RELEASE);
  glog(v, "c4pc: started\n");
  hv_out("c4pc: hv: vm"); outn(id); hv_out(" "); hv_out(v->name); hv_out(" started, Linux on OpenRISC 1000, "); outn(mb); hv_out(" MB, its ");
  hv_out(set); hv_out(from_disk ? " set from VM 0's disk (/vm/images/or1k)" : " set from the CD");
  if (v->disk) { hv_out(", its /home on a disk of "); outn(v->disk->sectors / 2048); hv_out(" MB"); }
  if (v->cpu) { hv_out(", on processor "); outn(v->cpu); }
  else if (pool_hi > pool_lo) hv_out(", on processor 0 in turn with VM 0");
  hv_out("\n");
  wake(v->cpu);
  return 0;
}
/* one turn of the OpenRISC guest V, on its processor, no lock held */
static int or1k_turn(vm *v) {
  if (v->stop_req) return STOP_HALT;
  while (v->kq_h != __atomic_load_n(&v->kq_t, __ATOMIC_ACQUIRE)) { or1kg_key(v->kq[v->kq_h % sizeof v->kq]); v->kq_h++; }
  while (v->sq_h != __atomic_load_n(&v->sq_t, __ATOMIC_ACQUIRE)) { or1kg_scancode(v->sq[v->sq_h % sizeof v->sq]); v->sq_h++; }
  /* its framebuffer onto its display: 20 times a second while Machines
   * shows it, else each second (the thumbnail) */
  { i64 now = plat_now_ms(); int id = (int)(v - vms);
    if (now - v->fb_at >= (view_id == id || attached == id ? 50 : 1000)) {
      int w, h; const u8 *fb = or1kg_fb(&w, &h);
      v->fb_at = now;
      if (fb && v->og) { lk(1); gui_put565(v->og, fb, w, h); lk(-1); }
    } }
  i64 wake_ms = 0;
  int r = or1kg_slice(4, &wake_ms);
  if (r == STOP_SLEEP && or1kg_net_waiting()) r = STOP_BUDGET;          /* a frame came meanwhile */
  if (r == STOP_SLEEP) { v->nap_until = wake_ms; v->slept_at = plat_now_ms(); }
  else v->nap_until = 0;
  return r;
}
/* its end, on processor 0 (hv_run_) */
static void or1k_halted(int id) {
  vm *v = &vms[id];
  or1kg_stop();
  /* what it wrote is on the disk, however it ended */
  if (v->disk && v->disk->flush) { dev_blk_hold(1); if (v->disk->flush(v->disk)) { hv_out("c4pc: hv: "); hv_out(v->name); hv_out("'s disk could not be flushed\n"); } dev_blk_hold(0); }
  net_detach_port(v->port); v->port = 0;
  or1k_files_free(v);
  if (v->og) { gui_release(v->og); v->og = 0; }   /* its screen kept (keep_frames' last) */
  v->state = S_HALT; v->status = 0; v->stop_req = 0;
  if (v->ll) vm_byte(id, '\n');
  hv_out("c4pc: hv: vm"); outn(id); hv_out(" "); hv_out(v->name); hv_out(" halted\n");
  glog(v, "c4pc: halted\n");
  if (attached == id) hv_attach(0);
  unclaim(id);
}

static int start(int id) {
  vm *v = &vms[id];
  if (v->state != S_MADE && v->state != S_HALT) return -1;
  v->sp_pause = 0; v->sp_req = 0;      /* (a sparse disk's pause was the run before's) */
  { struct xmap *sx = sp_map(id); if (sx) sx->flushing = 0; }
  tk_drop(v);                          /* (its tasks were the run before's) */
  if (v->kind == K_OR1K) return start_or1k(id);
  /* its arena (a power of two: machine_new) above 4 GB, where the PC has
   * memory there (c4pc64), or below with 48 MB left for c4pc */
  u32 need = 1u << 20;
  while (need < (v->mb << 20) && need < (1u << 31)) need <<= 1;
  { hvl l; hvt_vm(&l, "start", id); hvt_s(&l, ": "); hvt_n(&l, v->mb); hvt_s(&l, " MB, its arena "); hvt_mb(&l, need);
    hvt_s(&l, ", cpus "); hvt_n(&l, v->cpus); hvt_s(&l, v->bootdisk ? ", from its disk" : ", from its archive"); hvt_heap(&l); hvt_end(&l); }
  /* from here on in a section of its own (soft.h): anything it cannot
   * take undoes what it took and attached, and the start answers -2 */
  soft x;
  machine *volatile mv = 0;
  volatile int netted = 0, claimed = 0;
  if (SOFT_TRY(&x, SOFT_START, id, 1)) {
    eng_lock_back(x.lock);
    pc_arena_soft = 0;
    if (claimed) unclaim(id);
    machine *fm = mv;
    if (fm) {
      if (netted) net_detach(fm);
      if (fm->gui) { extern void gui_release(gui *g); gui_release(fm->gui); fm->gui = 0; }
      if (fm->snd) { snd_free(fm->snd); fm->snd = 0; }
    }
    v->drives[0] = 0; if (!v->home) v->drives[1] = 0; v->drives[2] = 0;
    /* the arena taken ahead and not yet taken by its machine: given back
     * first (free takes it off the log), never twice */
    extern void pc_arena_drop(void);
    pc_arena_drop();
    soft_undo(&x);                       /* (the arena, its machine, its tables, its drives) */
    char what[48] = "the start of vm"; int n = 15;
    what[n++] = (char)('0' + id % 10); what[n++] = ' ';
    for (const char *q = v->name; *q && n < 46; q++) what[n++] = *q;
    what[n] = 0;
    soft_said(&x, what, "it is not started (-2), what it took given back");
    return -2;
  }
  /* its arena first, before its drives and its machine take anything:
   * the hole a halted guest's arena left is often just its size */
  extern int pc_arena_ahead(size_t); extern void pc_arena_drop(void);
  if (pc_heap_free_bytes < (16u << 20) || !pc_room(need, 48u << 20) || !pc_arena_ahead(need)) {
    hv_out("c4pc: hv: no room for vm"); outn(id); hv_out("'s memory\n");
    hvl l; hvt_vm(&l, "start", id); hvt_s(&l, ": no room for its arena"); hvt_heap(&l); hvt_end(&l);
    soft_pop(&x);
    return -2;
  }
  v->drives[0] = drive_new(0);
  if (v->tar && !v->bootdisk) drive_add_tar(v->drives[0], v->tar, v->tar_len);
  v->drives[0]->kind = "boot";
  int nd = 1;
  if (v->home) { v->drives[1] = v->home; nd = 2; }   /* B:, its home (HOME) */
  if (v->cd || v->pc_cd) {
    if (!v->home) { v->drives[1] = drive_new(0); v->drives[1]->kind = "none"; }
    v->drives[2] = v->pc_cd ? v->pc_cd : cdrom_image(xmap_cd_rd, v->cd, v->cd_blocks, "an ISO of VM 0's");
    nd = 3;
  }
  const struct engops *e = E(v);
  /* its arena asked softly: none is "no room", never the PC stopped */
  pc_arena_soft = 1;
  machine *m = e->machine_new(v->mb << 20, v->drives, nd, hv_mhz);
  pc_arena_soft = 0;
  pc_arena_drop();                      /* (not taken: not its size) */
  if (!m) {
    hv_out("c4pc: hv: no room for vm"); outn(id); hv_out("'s memory (no one block of it free)\n");
    hvl l; hvt_vm(&l, "start", id); hvt_s(&l, ": its arena not taken"); hvt_heap(&l); hvt_end(&l);
    v->drives[0] = 0; if (!v->home) v->drives[1] = 0; v->drives[2] = 0;
    soft_undo(&x);
    return -2;
  }
  mv = m;
  { hvl l; hvt_vm(&l, "start", id); hvt_s(&l, ": arena at "); hvt_x(&l, (uint64_t)(uintptr_t)m->u8); hvt_s(&l, ", "); hvt_n(&l, e->wbits); hvt_s(&l, "-bit engine");
    hvt_s(&l, ", drives "); hvt_n(&l, nd); if (v->disk) { hvt_s(&l, ", disk "); hvt_mb(&l, (uint64_t)v->disk->sectors * 512); }
    if (v->swap) { hvt_s(&l, ", swap "); hvt_mb(&l, (uint64_t)v->swap->sectors * 512); } if (v->cd || v->pc_cd) hvt_s(&l, ", a CD");
    hvt_end(&l); }
  m->dv->hv_id = id;                    /* its engine, from here on (eng_of) */
  m->on_byte = guest_byte;
  m->accel = m->osaccel = 1;
  m->dv->swap_slots = 0;
  if (v->swap) { extern void dev_swap_disk(machine *, blkdev *, u32, u32); dev_swap_disk(m, v->swap, 0, v->swap->sectors); }
  if (v->disk) m->blk[m->nblk++] = v->disk;
  if (v->mmu == 1 || (!v->mmu && hv_mmu)) e->mmu_new(m);
  /* a sound card of its own where VM 0 has one, its clock the real one
   * (m->wall, below): heard while it is attached (hv_snd_fill). Before
   * smp_new, whose CPUs share it */
  if (ctl->snd) m->snd = snd_new(m, 44100, 1);
  /* several CPUs: each on a processor of the pool's, when that many are
   * free (par.c); else they take turns on one (smp.c, machine_run) */
  int procs[8], gotp = 0;
  if (v->cpus > 1) {
    e->smp_new(m, v->cpus, 0);
    if (pool_hi > pool_lo) gotp = claim(id, v->cpus, procs);
    claimed = gotp;
  }
  /* its processor; its CPUs, in turns there, hold their accelerators'
   * writes in that processor's place (accel.h acc_k), apart from VM 0's */
  v->cpu = gotp ? procs[0] : pick_cpu(id);
  { hvl l; hvt_vm(&l, "start", id); hvt_s(&l, ": mmu "); hvt_s(&l, m->mmu ? "yes" : "no");
    hvt_s(&l, gotp ? "; its CPUs on processors" : "; processor "); if (gotp) for (int k = 0; k < v->cpus; k++) { hvt_s(&l, " "); hvt_n(&l, procs[k]); } else hvt_n(&l, v->cpu);
    hvt_s(&l, "; placement "); hvt_s(&l, place_auto ? "auto" : "off"); hvt_s(&l, "; the pool "); hvt_n(&l, pool_lo); hvt_s(&l, "-"); hvt_n(&l, pool_hi - 1);
    hvt_s(&l, ", on each:"); for (int k = pool_lo; k < pool_hi; k++) { hvt_s(&l, " "); hvt_n(&l, k); hvt_s(&l, ":"); hvt_n(&l, guests_on(k, id)); if (owner[k]) { hvt_s(&l, "/vm"); hvt_n(&l, owner[k]); } }
    hvt_heap(&l); hvt_end(&l); }
  m->acc_k = v->cpu;
  if (m->smp) for (int k = 0; k < m->smp->n; k++) m->smp->cpu[k]->acc_k = gotp ? procs[k] : v->cpu;
  m->gui = gui_new(m, hv_w, hv_h);
  vt_init(&v->vt, 0);
  v->vt.reply = vt_answer; v->vt.ctx = v;
  m->dv->hv_rd = hv_rd; m->dv->hv_wr = hv_wr; m->dv->hv_id = id;
  net_attach(m, id, v->name);           /* its network card, on the switch (net.c) */
  netted = 1;
  v->host[0] = 0;                       /* it has not said what it calls itself */
  dhcp_rename(id, v->name);
  m->wall = 1; m->wall_base = plat_now_ms();
  /* its arguments: the image's name, then the words of ARGS */
  static char abuf[256]; static char *argv[24];
  if (v->bootdisk) {
    boot_args(v->args, v->bootroot, abuf);
    hv_out("c4pc: hv: vm"); outn(id); hv_out(" "); hv_out(v->name); hv_out(" starts from its disk: "); hv_out(abuf); hv_out("\n");
  }
  else memcpy(abuf, v->args, sizeof abuf);
  int argc = 0;
  argv[argc++] = "c4ix.c4r";
  for (char *p = abuf; *p && argc < 23;) {
    while (*p == ' ') *p++ = 0;
    if (!*p) break;
    argv[argc++] = p;
    while (*p && *p != ' ') p++;
  }
  argv[argc] = 0;
  { hvl l; hvt_vm(&l, "start", id); hvt_s(&l, ": booting its image, "); hvt_mb(&l, v->img_len); hvt_s(&l, ", args"); for (int k = 1; k < argc; k++) { hvt_s(&l, " "); hvt_s(&l, argv[k]); } hvt_end(&l); }
  if (e->machine_boot(m, v->img, v->img_len, argc, argv)) {
    soft_pop(&x);                       /* (what it took: release's, below) */
    unclaim(id); hv_out("c4pc: hv: vm"); outn(id); hv_out(" did not boot\n"); hvt_say("start", "did not boot");
    { machine *was = v->m; v->m = m; release(v); v->m = was; }   /* its arena given back (until 2027-01-01 kept for good) */
    return -3;
  }
  soft_pop(&x);                         /* started: what it took is the guest's */
  v->par = 0;
  if (gotp) {
    /* its CPUs past 0 started on theirs, waiting for C4IX to start them */
    hvt_say("start", "par_start_on: its CPUs past 0 to their processors");
    e->par_start_on(m->smp, procs);
    v->par = 1;
    for (int k = 0; k < v->cpus && k < 8; k++) v->procs[k] = procs[k];
    for (int k = 1; k < v->cpus && k < 8; k++) wake(procs[k]);   /* each takes its CPU (par_ap_take) */
  }
  v->m = m; v->on = -1; v->nap_until = 0; v->ll = 0; v->fin = 0; v->slept_at = 0; v->idle_ms = 0; v->rep_cyc = 0; v->rep_frames = 0;
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  __atomic_store_n(&v->state, S_RUN, __ATOMIC_RELEASE);     /* its processor's worker may take it now */
  glog(v, "c4pc: started\n");
  { hvl l; hvt_vm(&l, "started", id); hvt_s(&l, ": running, on processor "); hvt_n(&l, v->cpu); hvt_heap(&l); hvt_end(&l); }
  v->hvt_first = 1;                     /* (its first slice not seen yet: hvt "first slice") */
  hv_out("c4pc: hv: vm"); outn(id); hv_out(" "); hv_out(v->name); hv_out(" started, "); outn(v->mb); hv_out(" MB");
  if ((uint64_t)(uintptr_t)m->u8 >> 32) hv_out(" above 4 GB");
  if (v->par) {
    hv_out(", its CPUs on processors ");
    for (int k = 0; k < v->cpus; k++) { if (k) hv_out(k == v->cpus - 1 ? " and " : ", "); outn(v->procs[k]); }
  } else if (v->cpu) {
    hv_out(", on processor "); outn(v->cpu);
    if (v->cpus > 1) { hv_out(" ("); outn(v->cpus); hv_out(" CPUs taking turns: not that many processors free)"); }
  } else if (pool_hi > pool_lo) {
    hv_out(", on processor 0 in turn with VM 0: every processor of the machines' is another machine's alone");
    if (v->cpus > 1) { hv_out(" ("); outn(v->cpus); hv_out(" CPUs taking turns)"); }
  }
  hv_out("\n");
  wake(v->cpu);
  return 0;
}

static void hv_attach_(int id);
static i64 attached_at;                /* when the attached guest was attached (pc.c's bar) */
/* the attached guest (0 none), its name and when it was attached: pc.c's
 * Full Screen bar, and its Ctrl+Alt+Home (a key of VM 0's when none is) */
int hv_attached_info(const char **name, i64 *at) {
  if (!attached || vms[attached].state != S_RUN) return 0;
  if (name) *name = vms[attached].name;
  if (at) *at = attached_at;
  return attached;
}
/* whether the attached guest's text screen wants the cursor keys as ESC O A
 * (pc.c kbd_irq): 1 or 0, or -1 when no guest's text screen has the keys */
static int text_shown(vm *v);
int hv_appcur(void) {
  if (!attached || vms[attached].state != S_RUN || !text_shown(&vms[attached])) return -1;
  return vms[attached].vt.appcur;
}
/* under the device lock: the guest's screen is redrawn while it may be
 * drawing on its own processor (pc.c's Ctrl+Alt+Home calls it unlocked) */
void hv_attach(int id) { lk(1); hv_attach_(id); lk(-1); }
static void hv_attach_(int id) {
  if (id < 0 || id >= HV_MAX) return;
  if (id && (vms[id].state != S_RUN || !vms[id].m || !vms[id].m->gui)) return;
  if (attached == id) return;
  attached = id;
  if (id) attached_at = plat_now_ms();
  place_attached(id);
  machine *m = id ? vms[id].m : ctl;
  extern void screen_full(void);
  if (m->gui) gui_redraw_all(m->gui);
  screen_full();
  hv_out("c4pc: hv: the screen is vm"); outn(id); hv_out("'s"); if (id) { hv_out(" ("); hv_out(vms[id].name); hv_out(")"); }
  hv_out(id ? "; Ctrl+Alt+Home returns to Machines\n" : "\n");
}
/* the guest whose view in Machines holds the keys (INPUT 6), or 0: heard as
 * an attached one is (plan-mixedword X6: a game played in the view) */
static int keys_id;
/* the card's next n frames (pc/aring.h): the attached guest's mix while
 * one is attached, else the one whose view holds the keys, VM 0's (s0)
 * else. The mixes not heard are made too, into nothing, so that their
 * events are applied and their clocks kept, and none piles up to be heard
 * late */
void hv_snd_fill(snd *s0, int16_t *out, u32 n, u32 ahead) {
  static int16_t junk[2 * 1024];
  snd *heard = s0;
  int k = keys_id;
  if (attached && vms[attached].state == S_RUN && vms[attached].m && vms[attached].m->snd) heard = vms[attached].m->snd;
  else if (k > 0 && k < HV_MAX && vms[k].state == S_RUN && vms[k].m && vms[k].m->snd) heard = vms[k].m->snd;
  for (int id = 0; id < HV_MAX; id++) {
    snd *s = id ? (vms[id].state == S_RUN && vms[id].m ? vms[id].m->snd : 0) : s0;
    if (!s || s == heard) continue;
    for (u32 d = 0; d < n;) { u32 k = n - d < 1024 ? n - d : 1024; snd_fill_ahead(s, junk, k, ahead + d); d += k; }
  }
  snd_fill_ahead(heard, out, n, ahead);
}
/* an attached guest's display, or 0 */
gui *hv_attached_gui(void) { return attached && vms[attached].state == S_RUN && vms[attached].m ? vms[attached].m->gui : 0; }
/* the machine the screen, keyboard and mouse are: VM 0's or an attached guest's */
machine *hv_shown(machine *m0) {
  if (attached && vms[attached].state == S_RUN && vms[attached].m && vms[attached].m->gui) return vms[attached].m;
  return m0;
}

/* does guest V show its text screen: no program has its display (no ring,
 * nothing flipped) */
int gui_ring(gui *g);
u32 gui_flips(gui *g);
static int text_shown(vm *v) { gui *g = vgui(v); return g && !gui_ring(g) && !gui_flips(g); }
const u16 *hv_text(machine *m, int *cur) {
  int id = vm_of(m);
  if (!id || !ctl || m == ctl || vms[id].state != S_RUN || !text_shown(&vms[id])) return 0;
  *cur = vt_cursor(&vms[id].vt);
  return vms[id].vt.cells;
}
/* a key from the PC's keyboard, for the attached guest if it shows its text
 * screen: given to it as a terminal would (echoed, backspace taken back,
 * ^C its SIGINT, ^D its end of input), unless it reads the keys raw */
static int hv_key_(int c);
int hv_key(int c) {
  lk(1);
  int r = hv_key_(c);
  if (r && attached) wake(vms[attached].cpu);
  lk(-1);
  return r;
}
static int text_key(vm *v, int c);
static int hv_key_(int c) {
  if (!attached || vms[attached].state != S_RUN || !text_shown(&vms[attached])) return 0;
  return text_key(&vms[attached], c);
}
/* C, typed at guest V's text screen */
static int text_key(vm *v, int c) {
  machine *g = v->m;
  v->nap_until = 0;
  if (v->kind == K_OR1K) { kq_push(v, c); return 1; }
  if (g->raw_kbd > 0) { kbd_push(g, c); return 1; }
  if (c == 4) { g->rx_eof = 1; return 1; }
  if (c == 3) { if (g->sigh[2]) g->pending_signal = 2; return 1; }
  if (c == 127 || c == 8) {
    if (g->rx_tail > g->rx_head && g->rx[g->rx_tail - 1] != 10) { g->rx_tail--; vput(v, '\b'); vput(v, ' '); vput(v, '\b'); }
    return 1;
  }
  kbd_push(g, c);
  /* echoed, but not an arrow's or Home's escape sequence (ESC [ ... a letter or ~, ESC O and a letter) */
  static int esc;
  if (c == 27) esc = 1;
  else if (esc && ((c >= 64 && c <= 126 && c != 91 && !(c == 79 && esc == 1)) || esc > 8)) esc = 0;   /* ESC [ or ESC O, then up to its last */
  else if (esc) esc++;
  else vput(v, c);
  return 1;
}

/* ---- Machines' view of a machine (docs/c4pc-hypervisor.md, "Machines"):
 * its screen drawn into VM 0's display by the display itself (gui.c's
 * GUEST, through guest_pixels), its frame count and size (VIEW), keys and
 * the mouse typed there (INPUT), and its screen kept while it runs, shown
 * once it has halted (THUMB) ---- */
static u32 frame_count(vm *v) {
  u32 c, pr, ev, fl;
  if (!vgui(v)) return v->tseq;
  gui_stats(vgui(v), &c, &pr, &ev, &fl);
  return pr + fl + v->tseq;
}
/* guest ID's text screen as pixels, 640 x 400, drawn again only when it changed */
static u32 *tpix; static int tpix_id = -1; static u32 tpix_seq;
static const u32 *text_pixels(int id) {
  extern void screen_text_pixels(const u16 *cells, int cur, u32 *out);
  if (!tpix) tpix = xmalloc((size_t)640 * 400 * 4);
  /* the count read before the drawing: a character put meanwhile (the guest
   * on its own processor) leaves the count ahead, so the next ask draws again */
  u32 seq = vms[id].tseq;
  if (tpix_id != id || tpix_seq != seq) {
    screen_text_pixels(vms[id].vt.cells, vt_cursor(&vms[id].vt), tpix);
    tpix_id = id; tpix_seq = seq;
  }
  return tpix;
}
/* gui.c's GUEST, on VM 0's display: the pixels of guest ID's screen as it
 * last showed (running or paused), and its size; the rectangle it is drawn
 * into kept for INFO 0's "view" (make test-c4pc-view) */
static int view_id, view_x, view_y, view_w, view_h; static u32 view_frames;
/* hvweb's viewers (SCREEN, tiles.h): what each was last sent; the buffer a
 * message is packed in before it goes to VM 0; what packing costs */
enum { NVIEW = 4 };
static tview tviews[NVIEW];
/* each viewer's own: the frame copied under the device lock, and the
 * message packed from it after (plan-hvweb risk 2); busy while it packs,
 * the lock let go: a second ask of the same viewer meanwhile is refused */
static u8 *sbuf[NVIEW]; static u32 sbuf_len[NVIEW];
static u32 *scopy[NVIEW]; static size_t scopy_len[NVIEW];
static volatile int sbusy[NVIEW];
/* SCREEN's text form (W8, A1 | 0x200): each viewer's last cells sent, whose
 * machine's, and its cursor; ok 0 sends them all again */
static u16 tcells[NVIEW][VT_CELLS]; static int tcell_ok[NVIEW], tcell_id[NVIEW], tcell_cur[NVIEW];
/* a text screen's message for viewer SLOT: the head "HVT1", columns, rows,
 * frame, runs, flags (1 more: never; 2 text; 4 anew; 8 the cursor moved),
 * then the cursor (its cell, VT_CELLS hidden) and 0; then each run: row,
 * column, cells (1-80), and its cells, 2 bytes each (the character, CP437,
 * then its colours, foreground | background << 4). Its length, 0 no room. The
 * cells are kept as sent only once it reached the viewer (*commit) */
enum { TX_HEAD = 20 };
static u32 text_pack(int slot, int id, const u16 *cells, int cur, u32 frame, u8 *out, u32 max, u16 *keep) {
  int anew = !tcell_ok[slot] || tcell_id[slot] != id, runs = 0, r, c;
  u32 pos = TX_HEAD;
  if (max < TX_HEAD) return 0;
  for (r = 0; r < VT_ROWS; r++) {
    const u16 *row = cells + r * VT_COLS, *old = tcells[slot] + r * VT_COLS;
    for (c = 0; c < VT_COLS; ) {
      if (!anew && row[c] == old[c]) { c++; continue; }
      /* a run: the cells that differ, and gaps of 3 or fewer between them */
      int e = c + 1, same = 0;
      while (e < VT_COLS) {
        if (anew || row[e] != old[e]) { same = 0; e++; continue; }
        if (++same > 3) break;
        e++;
      }
      e -= same > 3 ? 3 : same;
      int n = e - c;
      if (pos + 3 + 2 * (u32)n > max) return 0;
      out[pos++] = (u8)r; out[pos++] = (u8)c; out[pos++] = (u8)n;
      for (int k = 0; k < n; k++) { out[pos++] = (u8)(row[c + k] & 255); out[pos++] = (u8)(row[c + k] >> 8); }
      runs++;
      c = e;
    }
  }
  memcpy(out, "HVT1", 4);
  out[4] = VT_COLS; out[5] = 0; out[6] = VT_ROWS; out[7] = 0;
  out[8] = (u8)frame; out[9] = (u8)(frame >> 8); out[10] = (u8)(frame >> 16); out[11] = (u8)(frame >> 24);
  out[12] = (u8)runs; out[13] = (u8)(runs >> 8);
  out[14] = (u8)(2 | (anew ? 4 : 0) | (anew || cur != tcell_cur[slot] ? 8 : 0)); out[15] = 0;
  out[16] = (u8)cur; out[17] = (u8)(cur >> 8); out[18] = out[19] = 0;
  memcpy(keep, cells, sizeof tcells[0]);
  return pos;
}
/* SCREEN's memory: none is no screen (-1), never c4pc's end (xmalloc's) */
static void *screen_alloc(size_t n) { return calloc(1, n); }
static void screen_free(void *p) { free(p); }
static u32 screen_last_us, screen_max_us;
static u32 screen_lock_last_us, screen_lock_max_us;   /* ... of it, under the device lock (the copy) */
static uint64_t screen_lock_sum_us, screen_sum_us;    /* both summed over the asks that packed (ms in INFO) */
static u32 screen_packed;
static int guest_pixels(gui *g, int id, int x, int y, int w, int h, const u32 **px, int *pw, int *ph) {
  if (!ctl || g != ctl->gui || id <= 0 || id >= HV_MAX) return -1;
  vm *v = &vms[id];
  if ((v->state != S_RUN && v->state != S_PAUSE) || !vgui(v)) return -1;
  view_id = id; view_x = x; view_y = y; view_w = w; view_h = h; view_frames++;
  if (text_shown(v)) { *px = text_pixels(id); *pw = 640; *ph = 400; return 0; }
  *px = gui_front(vgui(v), pw, ph);
  return *px && *pw > 0 && *ph > 0 ? 0 : -1;
}
/* every 2 s, each running guest's screen, if it changed and is not one
 * colour, kept at 320 x 240 at most: what Machines shows of it once it has
 * halted (its arena and display are freed then, and the screen at a
 * shutdown's end is a blank one) */
enum { KEEP_W = 320, KEEP_H = 240 };
static void keep_frames(void) {
  static i64 at;
  i64 now = plat_now_ms();
  if (now - at < 2000) return;
  at = now;
  for (int id = 1; id < HV_MAX; id++) {
    vm *v = &vms[id];
    if (v->state != S_RUN || !vgui(v)) continue;
    u32 seq = frame_count(v);
    if (v->last && seq == v->last_seq) continue;
    v->last_seq = seq;
    int sw, sh; const u32 *src;
    if (text_shown(v)) { src = text_pixels(id); sw = 640; sh = 400; }
    else src = gui_front(vgui(v), &sw, &sh);
    if (!src || sw <= 0 || sh <= 0) continue;
    int w = KEEP_W, h = (int)((i64)KEEP_W * sh / sw);
    if (h > KEEP_H) { h = KEEP_H; w = (int)((i64)KEEP_H * sw / sh); }
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    u32 *t = xmalloc((size_t)w * h * 4);
    int blank = 1;
    for (int yy = 0; yy < h; yy++) {
      const u32 *row = src + (size_t)((i64)yy * sh / h) * sw;
      for (int xx = 0; xx < w; xx++) { u32 p = row[(i64)xx * sw / w] & 0xffffff; t[yy * w + xx] = p; if (p != t[0]) blank = 0; }
    }
    if (blank) { xfree(t); continue; }
    if (v->last) xfree(v->last);
    v->last = t; v->last_w = w; v->last_h = h;
  }
}
/* a key typed in Machines' view of a guest at its text screen: as the
 * PC's keyboard gives it one (pc.c kbd_irq), to text_key */
static void text_input(vm *v, int code, int ch, int mods) {
  static const char *const fk[12] = { "\033OP", "\033OQ", "\033OR", "\033OS", "\033[15~", "\033[17~",
                                      "\033[18~", "\033[19~", "\033[20~", "\033[21~", "\033[23~", "\033[24~" };
  const char *seq = 0;
  int c = ch, app = v->vt.appcur;
  switch (code) {
    case 38: seq = app ? "\033OA" : "\033[A"; break; case 40: seq = app ? "\033OB" : "\033[B"; break;
    case 39: seq = app ? "\033OC" : "\033[C"; break; case 37: seq = app ? "\033OD" : "\033[D"; break;
    case 36: seq = app ? "\033OH" : "\033[H"; break; case 35: seq = app ? "\033OF" : "\033[F"; break;
    case 33: seq = "\033[5~"; break; case 34: seq = "\033[6~"; break;
    case 45: seq = "\033[2~"; break; case 46: seq = "\033[3~"; break;
    case 8: c = 127; break; case 13: c = 10; break; case 9: c = 9; break; case 27: c = 27; break;
  }
  if (code >= 112 && code <= 123) seq = fk[code - 112];
  if (seq) { while (*seq) text_key(v, *seq++); return; }
  if (c <= 0 || c > 255) return;
  if ((mods & 2) && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) c &= 0x1f;
  if (mods & 4) text_key(v, 27);        /* Alt: an ESC first */
  text_key(v, c);
}
/* VM 0's words at ADDR (VIEW's size): N of them */
static void put_words(u32 addr, const i32 *w, int n) {
  u8 b[16 * WB];
  memset(b, 0, sizeof b);
  for (int k = 0; k < n && k < 16; k++) memcpy(b + (size_t)k * WB, &w[k], 4);
  dev_dma_write(cm ? cm : ctl, addr, b, (u32)n * WB);
}
static char view_req[32];             /* VIEWREQ: the machine `vm view` asked Machines to show */

static i32 info(int id, u32 addr, u32 len) {
  if (id < 0 || id >= HV_MAX) return -1;
  vm *v = &vms[id];
  char b[3072]; int n = 0;
#define PUT(s) do { const char *q_ = (s); while (*q_ && n < (int)sizeof b - 1) b[n++] = *q_++; } while (0)
#define NUM(x) do { char t_[24]; int k_ = 0; uint64_t x_ = (uint64_t)(x); do t_[k_++] = (char)('0' + x_ % 10); while (x_ /= 10); while (k_ && n < (int)sizeof b - 1) b[n++] = t_[--k_]; } while (0)
  PUT("id "); NUM(id); PUT("\nname "); PUT(id ? v->name : "control"); PUT("\nstate "); PUT(id ? STATE_NAME[v->state] : "running");
  PUT("\nmb "); NUM(id ? v->mb : ctl->size >> 20);
  if (id && v->m) { PUT("\ncycles "); NUM((uint64_t)v->m->cycle); }
  if (id && v->kind == K_OR1K) {
    PUT("\nsystem linux-openrisc1000");
    if (v->port) {
      unsigned long long c[5]; u32 ip = net_port_ip(v->port);
      net_port_counts(v->port, c);
      PUT("\nnet "); NUM(c[0]); PUT(" "); NUM(c[1]); PUT(" "); NUM(c[2]); PUT(" "); NUM(c[3]); PUT(" "); NUM(c[4]);
      PUT("\nnetip "); NUM(ip >> 24); PUT("."); NUM(ip >> 16 & 255); PUT("."); NUM(ip >> 8 & 255); PUT("."); NUM(ip & 255);
    }
    if (v->state == S_RUN) { PUT("\ncycles "); NUM(or1kg_instructions()); PUT("\ncpu0 "); NUM(or1kg_instructions());
      PUT("\nidle0 "); NUM(v->idle_ms + (v->slept_at ? plat_now_ms() - v->slept_at : 0)); }
  }
  if (id && (v->state == S_RUN || v->state == S_PAUSE)) {
    PUT("\nprocessor "); NUM(v->cpu);
    /* each CPU's: its own (par), or all on the one */
    for (int k = 0; k < v->cpus && k < 8; k++) { PUT("\ncpuproc"); NUM(k); PUT(" "); NUM(v->par ? v->procs[k] : v->cpu); }
  }
  /* each CPU's instructions so far (Machines' Load): the guest's, or VM 0's */
  { machine *cm = id ? v->m : ctl;
    if (cm && cm->smp) for (int k = 0; k < cm->smp->n && k < 16; k++) { PUT("\ncpu"); NUM(k); PUT(" "); NUM((uint64_t)cm->smp->cpu[k]->cycle); }
    else if (cm) { PUT("\ncpu0 "); NUM((uint64_t)cm->cycle); } }
  if (id && v->state == S_HALT) { PUT("\nstatus "); NUM((u32)v->status); }
  if (id) {
    PUT("\nmmu "); PUT(v->mmu == 1 || (!v->mmu && hv_mmu) ? "yes" : "no"); PUT("\ncpus "); NUM(v->cpus > 0 ? v->cpus : 1);
    /* its word: its engine's (VM 0's, this c4pc's own, is said last: vm's
     * buffer of 512 bytes has VM 0's long answer's start) */
    if (v->kind == K_C4) { PUT("\nbits "); NUM(v->e ? v->e->wbits : WBITS); }
  }
  else {
    PUT("\ncpus "); NUM(ctl->smp ? ctl->smp->n : 1); PUT("\nsliceswaited "); NUM(slices_waited); PUT("\nplacement "); PUT(place_auto ? "auto" : "off");
    /* the last guest's screen VM 0's display drew (Machines' view), where, and how many times */
    if (view_id) { PUT("\nview "); NUM(view_id); PUT(" "); NUM((u32)view_x); PUT(" "); NUM((u32)view_y); PUT(" "); NUM((u32)view_w); PUT(" "); NUM((u32)view_h); }
    PUT("\nviewframes "); NUM(view_frames);
    /* its display's rings: commands and their words, events and theirs (gui_rings) */
    if (ctl->gui) { u32 rc, re; uint64_t rw, rew; gui_rings(ctl->gui, &rc, &rw, &re, &rew);
      PUT("\nring "); NUM(rc); PUT(" "); NUM(rw); PUT(" "); NUM(re); PUT(" "); NUM(rew); }
    /* SCREEN (hvweb's view): asks, tiles, bytes, and the last and longest ask's time under the lock, in us */
    { u32 c = 0, t = 0; u64 by = 0;
      for (int k = 0; k < NVIEW; k++) { c += tviews[k].calls; t += tviews[k].tiles; by += tviews[k].bytes; }
      PUT("\nscreenpack "); NUM(c); PUT(" "); NUM(t); PUT(" "); NUM(by); PUT(" "); NUM(screen_last_us); PUT(" "); NUM(screen_max_us);
      PUT("\nscreenlock "); NUM(screen_lock_last_us); PUT(" "); NUM(screen_lock_max_us);
      PUT(" "); NUM((u32)(screen_lock_sum_us / 1000)); PUT(" "); NUM((u32)(screen_sum_us / 1000)); PUT(" "); NUM(screen_packed); }
  }
  if (id && vgui(v)) { u32 rc, re; uint64_t rw, rew; gui_rings(vgui(v), &rc, &rw, &re, &rew);
    PUT("\nring "); NUM(rc); PUT(" "); NUM(rw); PUT(" "); NUM(re); PUT(" "); NUM(rew); }
  if (id && v->last) { PUT("\nkept "); NUM((u32)v->last_w); PUT(" "); NUM((u32)v->last_h); }
  if (id && v->state == S_RUN) { PUT("\nscreen "); PUT(text_shown(v) ? "text" : "display"); }
  /* its network card (net.c): frames in and out, bytes in and out, dropped;
   * the address it was given (Machines' Network) */
  { machine *nm = id ? (v->state == S_RUN || v->state == S_PAUSE ? v->m : 0) : ctl;
    if (nm && nm->dv->net) {
      unsigned long long c[5]; u32 ip = (u32)net_rd(nm, NET_BASE + 0xc);
      net_counts(nm, c);
      PUT("\nnet "); NUM(c[0]); PUT(" "); NUM(c[1]); PUT(" "); NUM(c[2]); PUT(" "); NUM(c[3]); PUT(" "); NUM(c[4]);
      PUT("\nnetip "); NUM(ip >> 24); PUT("."); NUM(ip >> 16 & 255); PUT("."); NUM(ip >> 8 & 255); PUT("."); NUM(ip & 255);
    } }
  /* its memory, swap, block devices and idle (Machines' Load tabs) */
  { machine *im = id ? (v->state == S_RUN || v->state == S_PAUSE ? v->m : 0) : ctl;
    if (im && im->u8 && im->heap) {
      PUT("\nheap "); NUM((heap_end(im->heap) - heap_base(im->heap)) / 1024);
      PUT("\nheapused "); NUM((u32)heap_used(im->heap) / 1024);
      u32 used = 0;
      if (im->dv->swap_dev && im->dv->swap_on)
        for (u32 w = 0; w < (im->dv->swap_slots + 31) / 32; w++) for (u32 x = im->dv->swap_on[w]; x; x &= x - 1) used++;
      used += imap_count(im->dv->swap_pages);
      PUT("\nswapslots "); NUM(im->dv->swap_slots); PUT("\nswapused "); NUM(used > im->dv->swap_slots ? im->dv->swap_slots : used);
      int k = 0;
      for (; k < im->nblk; k++) {
        blkdev *bd = im->blk[k];
        PUT("\nblk"); NUM(k); PUT(" "); NUM(bd->rd); PUT(" "); NUM(bd->wr); PUT(" "); NUM((uint64_t)bd->sectors * 512); PUT(" hd"); NUM(k);
      }
      if (im->dv->swap_dev) { PUT("\nblk"); NUM(k); PUT(" "); NUM(im->dv->swap_rd); PUT(" "); NUM(im->dv->swap_wr); PUT(" "); NUM((uint64_t)im->dv->swap_slots * 4096); PUT(" swap"); }
      int nc = im->smp ? im->smp->n : 1;
      extern i64 plat_idle_ms(int); extern i64 pc_idle_total;
      for (k = 0; k < nc && k < 16; k++) {
        PUT("\nidle"); NUM(k); PUT(" ");
        if (id && v->par) NUM(plat_idle_ms(v->procs[k]));
        else if (id) NUM(v->idle_ms + (v->slept_at ? plat_now_ms() - v->slept_at : 0));
        else NUM(k == 0 ? pc_idle_total : ctl->smp && ctl->smp->par ? plat_idle_ms(k) : pc_idle_total);
      }
    } }
  /* its port on the switch, running or not: inside (NAT) or the LAN, its MAC (vm net) */
  { char nb[200]; if (net_port_info(id, nb, sizeof nb) > 0) { PUT("\n"); PUT(nb); } }
  PUT("\nattached "); PUT(attached == id ? "yes" : "no"); PUT("\n");
  if (!id) { PUT("bits "); NUM(WBITS); PUT("\n"); }
  /* the router's (nat.c), last, so a short buffer loses only them: "nic",
   * "nat" (flows, frames, drops) and a "forward" line each */
  if (!id) { static char rb[1600]; if (router_info(rb, sizeof rb) > 0) PUT(rb); }
#undef PUT
#undef NUM
  b[n] = 0;
  if ((u32)n + 1 > len) n = (int)len - 1;
  if (n < 0) return -1;
  dev_dma_write(cm ? cm : ctl, addr, (const u8 *)b, (u32)n + 1);
  return n;
}

/* ---- sparse images' calls (plan-2gb A5, above xmap_rw) ---- */
static struct xmap *sp_map(int id) {
  if (id <= 0 || id >= HV_MAX || !vms[id].disk || vms[id].disk->rw != xblk_rw) return 0;
  return ((xblk *)vms[id].disk)->x;
}
/* VM 0's disk was full: its MBs asked for again */
static void sp_again(int id) {
  struct xmap *x = sp_map(id);
  if (!x || !x->pend) return;
  for (int k = 0; k < SP_HARD; k++) if (x->pend[k].st == SP_FULL) x->pend[k].st = SP_WANT;
}
/* in the old map, is sector S of the image on a disk: 1 or 0, and *RUN how
 * many from it are so (to MAX) */
static int sp_mapped(struct xmap *x, u32 s, u32 max, u32 *run) {
  u32 lo = 0, hi = x->n;
  if (!x->n) { *run = max; return 0; }
  while (hi - lo > 1) { u32 mid = (lo + hi) / 2; if (x->e[4 * mid] <= s) lo = mid; else hi = mid; }
  u32 *e = x->e + 4 * lo, k;
  if (s >= e[0] && s < e[0] + e[3]) { k = e[0] + e[3] - s; *run = k < max ? k : max; return 1; }
  u32 next = s < e[0] ? e[0] : (lo + 1 < x->n ? x->e[4 * (lo + 1)] : x->sectors);
  k = next - s; *run = k < max ? k : max; return 0;
}
/* the map with NE extents T (in [LO, HI) of the image, sorted) put in place
 * of what it had there: extents across LO or HI cut */
static void sp_merge(struct xmap *x, u32 lo, u32 hi, const u32 *t, u32 ne) {
  u32 cap = x->n + ne + 2, m = 0, k;
  u32 *o = xmalloc((size_t)cap * 16);
  int put = 0;
  for (k = 0; k <= x->n; k++) {
    u32 *e = k < x->n ? x->e + 4 * k : 0;
    if (!put && (!e || e[0] + e[3] > lo)) {
      /* what is before LO of this one, then the new ones */
      if (e && e[0] < lo) { o[4 * m] = e[0]; o[4 * m + 1] = e[1]; o[4 * m + 2] = e[2]; o[4 * m + 3] = lo - e[0]; m++; }
      for (u32 j = 0; j < ne; j++) { memcpy(o + 4 * m, t + 4 * j, 16); m++; }
      put = 1;
    }
    if (!e) break;
    if (e[0] + e[3] <= lo) { memcpy(o + 4 * m, e, 16); m++; continue; }
    if (e[0] >= hi) { memcpy(o + 4 * m, e, 16); m++; continue; }
    if (e[0] + e[3] > hi) {            /* what is past HI of it */
      u32 cut = hi - e[0];
      o[4 * m] = hi; o[4 * m + 1] = e[1]; o[4 * m + 2] = e[2] + cut; o[4 * m + 3] = e[3] - cut; m++;
    }
  }
  xfree(x->e); x->e = o; x->n = m;
}
static i32 sp_call(i32 c, i32 *a) {
  struct xmap *x = sp_map(a[0]);
  if (!x) return -2;
  vm *v = &vms[a[0]];
  /* A0's disk is sparse: its holes' writes held (VM 0's vm, at vm up) */
  /* ... its piece's sectors (vm's helper asks VM 0's file for that many at a time) */
  if (c == C_SPARSE) { if (!x->pend) x->pend = xmalloc(SP_HARD * sizeof *x->pend); if (!x->asked_at) x->asked_at = plat_now_ms(); return SP_SECT; }
  if (c == C_SPHELD) return x->held + x->npq;     /* (its punches too: vm drains them as well) */
  if (c == C_SPGEN) return (i32)x->gen;
  /* its pieces left asked (a helper gone mid-piece) or full (VM 0's disk
   * was) wanted again, a pause for the disk full ended with them: before
   * vm serves them itself (sp_drain). How many are held */
  if (c == C_SPRESET) {
    if (!x->pend) return 0;
    dev_blk_hold(1);
    for (int k = 0; k < SP_HARD; k++) if (x->pend[k].st == SP_ASKED || x->pend[k].st == SP_FULL) x->pend[k].st = SP_WANT;
    for (int k = 0; x->pq && k < SP_PQ; k++) if (x->pq[k].st == PQ_ASKED) x->pq[k].st = PQ_QUEUED;
    dev_blk_hold(0);
    if (v->sp_pause == 2) v->sp_pause = 1;
    return x->held + x->npq;
  }
  if (!x->pend) return -1;
  /* discards on (plan-trim, above xblk_discard): A1, VM 0's sectors a
   * block of the image's file, a power of two that divides a piece. The
   * guest's disk says it takes them (BLK_F_DISCARD) from now on */
  if (c == C_TRIMON) {
    u32 spb = (u32)a[1];
    if (!spb || (spb & (spb - 1)) || SP_SECT % spb) return -1;
    dev_blk_hold(1);
    if (!x->pq) x->pq = xmalloc(SP_PQ * sizeof *x->pq);
    x->tspb = spb;
    vms[a[0]].disk->discard = xblk_discard;
    dev_blk_hold(0);
    return 0;
  }
  /* the next punch: its first sector and count at A2 (VM 0's words): 1,
   * 0 none, -2 another disk's helper */
  if (c == C_PUNCH_ASK) {
    if (a[1] && (u32)a[1] != x->gen) return -2;
    x->asked_at = plat_now_ms();
    if (!x->npq) return 0;
    word t[2];
    int r = 0;
    dev_blk_hold(1);
    for (int k = 0; x->pq && k < SP_PQ; k++)
      if (x->pq[k].st == PQ_QUEUED) { x->pq[k].st = PQ_ASKED; t[0] = (word)x->pq[k].lo; t[1] = (word)x->pq[k].n; r = 1; break; }
    dev_blk_hold(0);
    if (r && dev_dma_write(cm ? cm : ctl, (u32)a[2], (const u8 *)t, (u32)sizeof t) != (u32)sizeof t) {
      dev_blk_hold(1);
      for (int k = 0; k < SP_PQ; k++) if (x->pq[k].st == PQ_ASKED && x->pq[k].lo == (u32)t[0]) x->pq[k].st = PQ_QUEUED;
      dev_blk_hold(0);
      return -1;
    }
    return r;
  }
  /* the punch at sector A1 done (A2 < 0: not: its blocks stay VM 0's
   * file's, which no map has, until a write there makes them again) */
  if (c == C_PUNCH_DONE) {
    int r = -1;
    dev_blk_hold(1);
    for (int k = 0; x->pq && k < SP_PQ; k++)
      if (x->pq[k].st == PQ_ASKED && x->pq[k].lo == (u32)a[1]) { x->pq[k].st = 0; x->npq--; r = 0; break; }
    dev_blk_hold(0);
    return r;
  }
  /* the next MB it wants made: its number, or -1 */
  if (c == C_ALLOC_ASK) {
    if (a[1] && (u32)a[1] != x->gen) return -2;   /* another disk's helper: this is not its image */
    x->asked_at = plat_now_ms();
    if (!x->held) return -1;                      /* nothing held: no lock taken */
    dev_blk_hold(1);
    int r = -1;
    /* (not a piece a punch is over: its blocks would be made, then freed) */
    for (int k = 0; k < SP_HARD; k++)
      if (x->pend[k].st == SP_WANT && !sp_punching(x, x->pend[k].mb * SP_SECT, x->pend[k].mb * SP_SECT + SP_SECT)) {
        x->pend[k].st = SP_ASKED; r = (i32)x->pend[k].mb; break;
      }
    dev_blk_hold(0);
    return r;
  }
  /* A1 made, its A3 extents at A2 (VM 0's words, 4 an extent, as C_DISK's):
   * its buffer written where the MB had no blocks, the map merged. A3 < 0:
   * not made (-28: VM 0's disk is full: the guest paused) */
  u32 mb = (u32)a[1], lo = mb * SP_SECT, hi = lo + SP_SECT;
  if (hi > x->sectors) hi = x->sectors;
  dev_blk_hold(1);
  int s = sp_find(x, mb);
  if (s < 0 || x->pend[s].st != SP_ASKED) { dev_blk_hold(0); return -1; }
  if (a[3] < 0) {
    x->pend[s].st = SP_FULL;
    dev_blk_hold(0);
    if (v->sp_pause != 2) {
      v->sp_pause = 2; sp_pause_now(v);
      hv_out("vm"); outn(a[0]); hv_out(" "); hv_out(v->name);
      if (a[3] == -28) { hv_out(": paused, VM 0's disk is full (28): vm resume "); hv_out(v->name); hv_out(" once there is room\n"); }
      else { hv_out(": paused, VM 0 could not make its disk's blocks (error "); outn(-a[3]); hv_out("): vm resume "); hv_out(v->name); hv_out(" to try again\n"); }
    }
    return 0;
  }
  struct xmap *nx = xmap_new((u32)a[2], (u32)a[3], x->sectors);
  int bad = !nx || !nx->n;
  for (u32 k = 0; nx && k < nx->n; k++)
    if (nx->e[4 * k] < lo || nx->e[4 * k + 3] > hi - nx->e[4 * k] || (k && nx->e[4 * k] < nx->e[4 * k - 4] + nx->e[4 * k - 1])) bad = 1;
  /* the MB whole, on the disk where it says */
  for (u32 k = 0, at = lo; !bad && k < nx->n; at = nx->e[4 * k] + nx->e[4 * k + 3], k++) if (nx->e[4 * k] != at) bad = 1;
  if (!bad && nx->n && nx->e[4 * (nx->n - 1)] + nx->e[4 * (nx->n - 1) + 3] != hi) bad = 1;
  if (bad) {
    x->pend[s].st = SP_WANT;           /* asked again */
    dev_blk_hold(0);
    if (nx) { xfree(nx->e); xfree(nx); }
    hv_out("c4pc: hv: vm"); outn(a[0]); hv_out(": VM 0's blocks for a sparse MB were not the MB's: asked again\n");
    return -1;
  }
  /* the buffer where the old map had no blocks: it is the guest's since */
  u8 *b = x->pend[s].buf;
  int err = 0;
  for (u32 at = lo; at < hi && !err; ) {
    u32 run;
    if (sp_mapped(x, at, hi - at, &run)) { at += run; continue; }
    for (u32 q = at; q < at + run && !err; ) {     /* where the new map has it */
      u32 r2; u32 k = 0;
      while (k + 1 < nx->n && nx->e[4 * (k + 1)] <= q) k++;
      u32 *e = nx->e + 4 * k;
      r2 = e[0] + e[3] - q; if (r2 > at + run - q) r2 = at + run - q;
      blkdev *d = ctl->blk[e[1]];
      if (d->rw(d, 1, e[2] + (q - e[0]), r2, b + (size_t)(q - lo) * 512)) err = 1;
      q += r2;
    }
    at += run;
  }
  if (err) {
    x->pend[s].st = SP_WANT;
    dev_blk_hold(0);
    xfree(nx->e); xfree(nx);
    hv_out("c4pc: hv: vm"); outn(a[0]); hv_out(": a sparse MB could not be written: asked again\n");
    return -1;
  }
  sp_merge(x, lo, hi, nx->e, nx->n);
  xfree(nx->e); xfree(nx);
  xfree(b); x->pend[s].buf = 0; x->pend[s].st = SP_FREE;
  x->held--; sp_all--;
  dev_blk_hold(0);
  return 0;
}

/* paused guest ID running again: its clock (real time, m->wall; a Linux
 * guest's, hvor1k.c's time 0) and its nap moved on by the pause, so that
 * the pause is no time to it */
static void unpause(int id) {
  vm *v = &vms[id];
  i64 d = plat_now_ms() - v->paused_at;
  if (v->kind == K_OR1K) or1kg_paused_ms(d);
  else v->m->wall_base += d;
  if (v->nap_until) v->nap_until += d;
  v->slept_at = 0;
  if (v->par) E(v)->par_pause(v->m->smp, 0);
  __atomic_store_n(&v->state, S_RUN, __ATOMIC_RELEASE);   /* (a guest moves it only out of S_RUN) */
  wake(v->cpu);
}
static void resume(int id) {
  unpause(id);
  hv_out("c4pc: hv: vm"); outn(id); hv_out(" "); hv_out(vms[id].name); hv_out(" resumed\n");
}

/* ---- a guest's tasks (C_TASKS, docs/c4pc-vmtop.md) ----
 * A guest's kernel puts a record of its tasks into its own slot here, while
 * VM 0 wants them; VM 0's vmtop reads it behind a header of the
 * hypervisor's own: the machine's state and word, when it was put and the
 * time now, by this clock -- so a paused or hung guest's tasks show their
 * age, whatever the guest says. The record is the guest's: checked and its
 * names and command lines cleaned here before it is kept, so nothing that
 * reads it trusts the guest's bytes (a name's terminal escapes, say) */
enum { TK_HDR = 32, TK_MIN = 64, TK_MAX = 24576, TK_HEAD = 64, TK_ENTRY = 128, TK_MAXT = 128,
       TK_GAP = 250,                    /* ms between a guest's puts, at least */
       TK_EVERY = 1000,                 /* ... and between those it is asked for */
       TK_WANT = 5000 };                /* a VM 0 ask wants them for so long */
static u32 tk_g16(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8; }
static u32 tk_g32(const u8 *p) { return tk_g16(p) | tk_g16(p + 2) << 16; }
static void tk_p32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }
static void tk_p64(u8 *p, u64 v) { tk_p32(p, (u32)v); tk_p32(p + 4, (u32)(v >> 32)); }
/* a name or command line of N bytes: printable ASCII up to its first NUL
 * (each other byte '?'), NULs after it, its last byte NUL */
static void tk_text(u8 *p, u32 n) {
  u32 k = 0;
  for (; k < n && p[k]; k++) if (p[k] < 32 || p[k] > 126) p[k] = '?';
  for (; k < n; k++) p[k] = 0;
  p[n - 1] = 0;
}
/* the record R of LEN bytes checked and cleaned in place: the bytes to keep
 * (its head and entries), or 0 if it is not one */
static u32 tk_clean(u8 *r, u32 len) {
  if (len < TK_MIN || memcmp(r, "TSK1", 4)) return 0;
  u32 head = tk_g16(r + 4), entry = tk_g16(r + 6), n = tk_g32(r + 8);
  if (head < TK_HEAD || entry < TK_ENTRY || n > TK_MAXT || head + n * entry > len) return 0;
  for (u32 k = 0; k < n; k++) {
    u8 *e = r + head + k * entry;
    if (!strchr("RSDTZ", e[12]) || !e[12]) e[12] = '?';
    e[13] = e[14] = e[15] = 0;
    tk_text(e + 56, 16);
    tk_text(e + 72, 56);
  }
  return head + n * entry;
}
/* a guest's answer: 1 VM 0 wants its tasks (and, asked with no record, its
 * last put is TK_EVERY old), 0 not */
static i32 tk_wanted(vm *g, i64 now, int asking) {
  if (g->tk_want <= now) return 0;
  return !asking || !g->tk_put || now - g->tk_put >= TK_EVERY;
}
/* guest G's record dropped (it stopped, it starts again, it is deleted) */
static void tk_drop(vm *g) { g->tk_len = 0; g->tk_put = 0; g->tk_want = 0; }

/* the window's arguments and answer, a set for each CPU of each machine:
 * with VM 0 on several processors, Machines asking once a second on one
 * CPU wrote its arguments between those of `vm up` on another, and a
 * guest started with 4 MB and 8 CPUs */
static i32 wins[HV_MAX][32][5];
static i32 *win(machine *m) { return wins[vm_of(m)][m->cpu_id & 31]; }
static i32 win_args[4];
/* the answer buffer command C writes into (its address and the size its
 * caller says it has, capped as the command caps it): 1, or 0 if it writes
 * none. command() probes it before anything else, so a page of the asker's
 * not there yet faults before the command acts: C4IX maps it and runs the
 * store again, and the command runs once. A command that writes an answer
 * says so here */
static int answer_buf(i32 c, const i32 *a, int me, u32 *addr, u32 *len) {
  u32 n = 0, at = 0;
  switch (c) {
    case C_MYNAME: at = (u32)a[0]; n = (u32)a[1]; break;
    case C_INFO: at = (u32)a[1]; n = (u32)a[2]; break;
    case C_NETINFO: at = (u32)a[0]; n = (u32)a[1] > 4096 ? 4096 : (u32)a[1]; break;
    case C_LOG: at = (u32)a[0]; n = (u32)a[1] > 32769 ? 32769 : (u32)a[1]; break;
    case C_HOST: at = (u32)a[0]; n = (u32)a[1] > 4096 ? 4096 : (u32)a[1]; break;
    case C_THUMB:
      if (a[2] <= 0 || a[3] <= 0 || a[2] > 640 || a[3] > 480) return 0;
      at = (u32)a[1]; n = (u32)a[2] * (u32)a[3] * WB; break;
    case C_VIEW: if (!a[1]) return 0; at = (u32)a[1]; n = 4 * WB; break;
    case C_SCREEN: at = (u32)a[2]; n = a[3] < 0 ? 0 : (u32)a[3] > (4u << 20) ? 4u << 20 : (u32)a[3]; break;
    case C_HOMEGET: at = (u32)a[1]; n = a[2] < 0 ? 0 : (u32)a[2] > HOME_MAX ? HOME_MAX : (u32)a[2]; break;
    case C_BOOTDEV: if (me != 0) return 0; at = (u32)a[0]; n = (u32)a[1] > 64 ? 64 : (u32)a[1]; break;
    case C_VIEWREQ: if (a[1]) return 0; at = (u32)a[0]; n = (u32)a[2] > 64 ? 64 : (u32)a[2]; break;
    case C_TASKS: if (me != 0) return 0; at = (u32)a[1]; n = a[2] < 0 ? 0 : (u32)a[2] > TK_HDR + TK_MAX ? TK_HDR + TK_MAX : (u32)a[2]; break;
    case C_TRACE: if (a[0] != -1) return 0; at = (u32)a[1]; n = a[2] < 0 ? 0 : (u32)a[2] > 65536 ? 65536 : (u32)a[2]; break;
    default: return 0;
  }
  *addr = at; *len = n;
  return n > 0;
}
/* a machine made, in the first free slot: NAME ("guest" if none), its
 * kernel's ARGS, MB, MMU, CPUS, KIND, its image's ILEN bytes at IMG and its
 * boot archive's TLEN at TAR in VM 0's memory (C_NEW's, C_SETUP's). The id;
 * -2 no memory for its files, -3 no free slot */
static i32 new_machine(const char *name, const char *args, u32 mb, int mmu, int cpus, int kind, u32 img, u32 ilen, u32 tar, u32 tlen) {
  int id = 1;
  while (id < HV_MAX && vms[id].state != S_FREE) id++;
  if (id == HV_MAX) return -3;
  vm *g = &vms[id];
  memset(g, 0, sizeof *g);
  g->kind = kind;
  if (g->kind != K_OR1K && !(g->img = ctl_copy(img, ilen))) { hvl l; hvt_vm(&l, "make", id); hvt_s(&l, ": no memory for its image, "); hvt_mb(&l, ilen); hvt_heap(&l); hvt_end(&l); return -2; }
  if (g->kind != K_OR1K) g->e = eng_for(g->img, ilen);   /* its engine: its kernel's word's */
  if (tlen && !(g->tar = ctl_copy(tar, tlen))) { xfree(g->img); g->img = 0; hvl l; hvt_vm(&l, "make", id); hvt_s(&l, ": no memory for its archive, "); hvt_mb(&l, tlen); hvt_heap(&l); hvt_end(&l); return -2; }
  g->img_len = ilen; g->tar_len = tlen;
  memcpy(g->name, name[0] ? name : "guest", sizeof g->name < sizeof pend_name ? sizeof g->name : sizeof pend_name);
  g->name[sizeof g->name - 1] = 0;
  memcpy(g->args, args, sizeof g->args < sizeof pend_args ? sizeof g->args : sizeof pend_args);
  g->args[sizeof g->args - 1] = 0;
  g->mb = mb; g->mmu = mmu; g->cpus = cpus;
  g->state = S_MADE;
  if (g->kind == K_OR1K) g->cpus = 1;
  hv_out("c4pc: hv: vm"); outn(id); hv_out(" "); hv_out(g->name); hv_out(" made\n");
  { hvl l; hvt_vm(&l, "made", id); hvt_s(&l, ": "); hvt_n(&l, mb); hvt_s(&l, " MB, cpus "); hvt_n(&l, cpus);
    hvt_s(&l, ", image "); hvt_mb(&l, ilen); if (g->e) { hvt_s(&l, " ("); hvt_n(&l, g->e->wbits); hvt_s(&l, "-bit)"); }
    hvt_s(&l, ", archive "); hvt_mb(&l, tlen); hvt_heap(&l); hvt_end(&l); }
  return id;
}
/* command C with ARGS (four words): the window's own (A0-A3), or a call
 * record's (hv_record) */
static i32 command_a(machine *m, i32 c, const i32 *args);
static i32 command_x(machine *m, i32 c, const i32 *args);
static i32 command(machine *m, i32 c) { return command_a(m, c, win(m)); }
/* each command through the trace: what was asked, by whom, the answer
 * and how long it took (the polled ones counted, below level 3) */
/* how a command that failed is undone: 2, the hypervisor's books (vms[],
 * the machine being made) put back as they were and what it took given
 * back -- it changes nothing else; 1, what it took given back -- it changes
 * nothing; 0, what it took left (it may have linked it in elsewhere: the
 * switch's, a disk's queue), the books as they are. Each answers -2 */
static int undo_how(i32 c) {
  switch (c) {
    case C_NAME: case C_MB: case C_ARGS: case C_NEW: case C_SETUP: case C_DISK: case C_SWAP: case C_CDROM:
    case C_BOOTMAP: case C_OR1KMAP: case C_HOME: return 2;
    case C_STATE: case C_INFO: case C_THUMB: case C_LOG: case C_HOST: case C_NETINFO: case C_HOMEGET: case C_VIEW: return 1;
  }
  return 0;
}
static vm undo_vms[HV_MAX];
static char undo_name[32], undo_args[256];
static u32 undo_mb; static int undo_mmu, undo_cpus, undo_kind;
static i32 command_a(machine *m, i32 c, const i32 *args) {
  int me = vm_of(m);
  int traced = hvt_level > 0 && !(hvt_level < 3 && polled(c, me));
  if (hvt_level > 0 && !traced) hvt_polled++;
  i64 t0 = plat_now_ms();
  i32 a0 = args[0], a1 = args[1], a2 = args[2], a3 = args[3];
  if (traced) { hvt_in_at = t0; hvt_in_id = a0; hvt_in_cmd = c; }
  int how = undo_how(c);
  if (how == 2) {
    memcpy(undo_vms, vms, sizeof vms); memcpy(undo_name, pend_name, sizeof undo_name); memcpy(undo_args, pend_args, sizeof undo_args);
    undo_mb = pend_mb; undo_mmu = pend_mmu; undo_cpus = pend_cpus; undo_kind = pend_kind;
  }
  soft x; i32 r;
  if (SOFT_TRY(&x, SOFT_CMD, c, how > 0)) {
    eng_lock_back(x.lock);
    if (how == 2) {
      /* only the slots it could have changed: one free then (a machine
       * being made), and A0's when it was not running -- a running guest's
       * is another processor's to change meanwhile */
      for (int j = 1; j < HV_MAX; j++)
        if (undo_vms[j].state == S_FREE || (j == a0 && undo_vms[j].state != S_RUN && undo_vms[j].state != S_PAUSE)) memcpy(&vms[j], &undo_vms[j], sizeof vms[j]);
      memcpy(pend_name, undo_name, sizeof undo_name); memcpy(pend_args, undo_args, sizeof undo_args);
      pend_mb = undo_mb; pend_mmu = undo_mmu; pend_cpus = undo_cpus; pend_kind = undo_kind;
    }
    if (how) soft_undo(&x); else soft_pop(&x);
    char what[40] = "the command "; int n = 12;
    for (const char *q = c > 0 && c <= C_TRACE ? CMD_NAME[c] : "?"; *q && n < 38; q++) what[n++] = *q;
    what[n] = 0;
    soft_said(&x, what, how == 2 ? "refused (-2), the books as they were" : how ? "refused (-2)" : "refused (-2), what it took left");
    r = -2;
  } else {
    r = command_x(m, c, args);
    soft_pop(&x);
  }
  hvt_in_cmd = 0;
  if (!traced) return r;
  hvl l; hvt_begin(&l, "cmd ");
  hvt_s(&l, c > 0 && c <= C_TRACE ? CMD_NAME[c] : "?"); hvt_s(&l, "("); hvt_n(&l, c); hvt_s(&l, ")");
  if (me) { hvt_s(&l, " from vm"); hvt_n(&l, me); }
  hvt_s(&l, " "); hvt_n(&l, a0); hvt_s(&l, " "); hvt_n(&l, a1); hvt_s(&l, " "); hvt_n(&l, a2); hvt_s(&l, " "); hvt_n(&l, a3);
  if (c == C_NAME) { hvt_s(&l, " '"); hvt_s(&l, pend_name); hvt_s(&l, "'"); }
  if (a0 > 0 && a0 < HV_MAX && c != C_NAME && c != C_MB && c != C_ARGS && c != C_TRACE) { hvt_s(&l, " ("); hvt_s(&l, vms[a0].name); hvt_s(&l, " "); hvt_s(&l, STATE_NAME[vms[a0].state]); hvt_s(&l, ")"); }
  hvt_s(&l, " -> "); hvt_n(&l, r);
  hvt_s(&l, " ("); hvt_n(&l, plat_now_ms() - t0); hvt_s(&l, " ms)");
  hvt_end(&l);
  return r;
}
static i32 command_x(machine *m, i32 c, const i32 *args) {
  int me = vm_of(m);
  cm = m;
  vm *v = &vms[me]; (void)v;
  i32 *a = win_args;
  memcpy(a, args, sizeof win_args);
  /* its answer's pages first: a fault now, not after it acted (answer_buf);
   * a buffer that is not memory at all (a plain machine's, past its end:
   * the probe refuses it) is -1, and the command not done */
  { u32 at, n; if (answer_buf(c, a, me, &at, &n) && !dev_dma_probe(m, at, n, 1)) return -1; }
  if (c == C_DETACH) { hv_attach(0); return 0; }
  if (c == C_ATTACHED) return attached;
  /* the asker's name (vm create's; VM 0 "control"), NUL and all, at A0 of
   * its memory, A1 bytes at most: its length, or -1. C4IX's hostname */
  if (c == C_MYNAME) {
    const char *s = me ? vms[me].name : "control";
    u32 n = 0;
    while (n < sizeof vms[0].name - 1 && s[n]) n++;
    if (a[1] <= (i32)n) return -1;
    return dev_dma_write(m, (u32)a[0], (const u8 *)s, n + 1) == n + 1 ? (i32)n : -1;
  }
  /* the asker's hostname, A1 bytes at A0 of its memory (C4IX says it at
   * boot and when it changes): what its DHCP lease asks as from now on */
  if (c == C_SETHOST) {
    char h[sizeof vms[0].host];
    if (a[1] < 1 || a[1] >= (i32)sizeof h || dev_dma_read(m, (u32)a[0], (u32)a[1], (u8 *)h) != (u32)a[1]) return -1;
    for (i32 k = 0; k < a[1]; k++) if ((u8)h[k] <= 32 || (u8)h[k] >= 127) return -1;
    h[a[1]] = 0;
    memcpy(vms[me].host, h, (size_t)a[1] + 1);
    dhcp_rename(me, vms[me].host);
    return 0;
  }
  /* the asker's own boot device from its next start (a guest's installer
   * asks at its end, `vm boot disk` in it): A0 1 its disk (no boot archive,
   * --root hd0p1), 2 its boot archive, as it was made. Only its own: the
   * machine is the one asking, never one it names. Its restart (82) starts
   * it so at once; VM 0 is told (BOOTDEV from it, below), to say it in
   * vm.cfg for the starts after */
  if (c == C_BOOTDEV && me != 0) {
    /* A1 the root device's name in the asker's memory, A2 its length (0:
     * none, hd0p1). Nothing the asker gives says which machine: me is
     * vm_of(m), the machine whose CPU wrote CMD */
    char r[16] = "hd0p1";
    if (a[0] != 1 && a[0] != 2) return -1;
    if (a[0] == 1 && a[1]) {
      if (a[2] < 1 || a[2] > 15 || dev_dma_read(m, (u32)a[1], (u32)a[2], (u8 *)r) != (u32)a[2]) return -1;
      r[a[2]] = 0;
      if (!root_ok(r)) return -1;
    }
    vms[me].bootdisk = a[0] == 1;
    memcpy(vms[me].bootroot, r, sizeof r);
    bootq_put(vms[me].name, a[0], r);
    hv_out("c4pc: hv: vm"); outn(me); hv_out(" "); hv_out(vms[me].name);
    if (a[0] == 1) { hv_out(" boots from its disk ("); hv_out(r); hv_out(") from its next start\n"); }
    else hv_out(" boots from its archive from its next start\n");
    return 0;
  }
  /* a guest's own tasks (its kernel's, docs/c4pc-vmtop.md): A1 0 asks if
   * VM 0 wants them; else A1 bytes of a task record at A0 of its memory,
   * put into its own slot -- the machine is the one asking, never one it
   * names, and nothing is copied out to it. 1 VM 0 wants them (asked within
   * TK_WANT), 0 not; -1 not a record, a length out of range, or a put
   * within TK_GAP of the last (the old record kept) */
  if (c == C_TASKS && me != 0) {
    static u8 tk_in[TK_MAX];             /* (under the device lock, as every command) */
    vm *g = &vms[me];
    i64 now = plat_now_ms();
    if (!a[1]) return tk_wanted(g, now, 1);
    if (a[1] < TK_MIN || a[1] > TK_MAX || (g->tk_put && now - g->tk_put < TK_GAP)) return -1;
    if (dev_dma_read(m, (u32)a[0], (u32)a[1], tk_in) != (u32)a[1]) return -1;
    u32 n = tk_clean(tk_in, (u32)a[1]);
    if (!n) return -1;
    if (!g->tk) g->tk = xmalloc(TK_MAX);
    memcpy(g->tk, tk_in, n);
    g->tk_len = n; g->tk_put = now;
    return tk_wanted(g, now, 0);
  }
  if (me != 0) return -1;              /* the rest are the control machine's */
  /* the trace (hvt.h): A0 0-3 its level (the old one back); -1 its last
   * A2 bytes at most into A1 of VM 0's memory (how many); -2 its level;
   * -3 emptied; -4 how many polled commands it did not record */
  if (c == C_TRACE) {
    if (a[0] >= 0 && a[0] <= 3) { int was = hvt_level; hvt_level = a[0]; hvl l; hvt_begin(&l, "level "); hvt_n(&l, a[0]); hvt_end(&l); return was; }
    if (a[0] == -2) return hvt_level;
    if (a[0] == -3) { hvt_len = 0; hvt_polled = 0; return 0; }
    if (a[0] == -4) return (i32)hvt_polled;
    if (a[0] == -9 && hvt_test && a[1] > 0) { hvt_fatal_at = plat_now_ms() + (i64)a[1] * 1000; return 0; }   /* in A1 s (hv_run: a guest may be attached by then) */
    if (a[0] == -9 && hvt_test) { extern void plat_fatal_hard(const char *); plat_fatal_hard("c4pc: hv: stopped by vm trace fatal (--hv-trace-test)"); }
    if (a[0] == -10 && hvt_test && a[1] >= SOFT_CMD && a[1] <= SOFT_SLICE && a[2] > 0) { inj_kind = a[1]; inj_id = a[3]; inj_n = a[2]; return 0; }
    if (a[0] == -11 && hvt_test && a[1] > 0 && a[1] < HV_MAX) { inj_fault = a[1]; return 0; }
    if (a[0] != -1 || a[2] <= 0) return -1;
    u32 end = hvt_len, have = end < HVT_RING ? end : HVT_RING, n = (u32)a[2] < have ? (u32)a[2] : have;
    static char out[HVT_RING];
    for (u32 k = 0; k < n; k++) out[k] = hvt_ring[(end - n + k) % HVT_RING];
    return dev_dma_write(m, (u32)a[1], (const u8 *)out, n) == n ? (i32)n : -1;
  }
  switch (c) {
    case C_NAME: ctl_string((u32)a[0], pend_name, sizeof pend_name); return 0;
    /* A0 MB of memory; A1 its MMU: 1 one, 2 none, 0 as c4pc's --mmu */
    case C_MB: pend_mb = a[0] < 4 ? 4 : (u32)a[0] > 1024 ? 1024 : (u32)a[0]; pend_mmu = a[1] == 1 || a[1] == 2 ? a[1] : 0;
      pend_cpus = a[2] < 1 ? 1 : a[2] > 8 ? 8 : a[2]; return 0;
    case C_ARGS: ctl_string((u32)a[0], pend_args, sizeof pend_args); return 0;
    /* vm.cfg's kernel host:SYSTEM (and boot host:...): the next C_NEW's
     * system is the hypervisor's own -- here linux-openrisc1000 alone */
    /* a Linux on OpenRISC machine's file A0's byte 1 (0 its kernel, 1 its
     * index, 2 its blob) on VM 0's disk: guest A0's byte 0, A2 extents at
     * A1 (C_DISK's table), A3 bytes. Read at its start (the blob as Linux
     * opens files) in place of the CD's */
    case C_OR1KMAP: {
      int id = a[0] & 255, k = a[0] >> 8 & 255;
      if (id <= 0 || id >= HV_MAX || k > 2 || vms[id].kind != K_OR1K || vms[id].state == S_RUN || vms[id].state == S_FREE) return -1;
      struct xmap *x = xmap_new((u32)a[1], (u32)a[2], ((u32)a[3] + 511) / 512);
      if (!x) return -2;
      vm *g = &vms[id];
      if (g->omap[k]) { xfree(g->omap[k]->e); xfree(g->omap[k]); }
      g->omap[k] = x; g->omap_len[k] = (u32)a[3];
      return 0;
    }
    case C_HOSTSYS: {
      char k[32];
      k[0] = 0;
      if (a[0]) ctl_string((u32)a[0], k, sizeof k);
      if (strcmp(k, "linux-openrisc1000")) return -1;
      pend_kind = K_OR1K;
      return 0;
    }
    case C_NEW: {
      i32 id = new_machine(pend_name, pend_args, pend_mb, pend_mmu, pend_cpus, pend_kind, (u32)a[0], (u32)a[1], (u32)a[2], (u32)a[3]);
      pend_name[0] = 0; pend_args[0] = 0; pend_mb = 64; pend_mmu = 0; pend_cpus = 1; pend_kind = K_C4;
      return id == -3 ? -1 : id;
    }
    /* A machine made from one record (plan-spflush): C_NAME, C_MB, C_ARGS,
     * C_HOSTSYS and C_NEW stage it across five calls, and two programs
     * making machines at once (vm up beside vm autostart, or hvweb's) could
     * mix them. A0 is the address of 12 of VM 0's words: the name's address,
     * MB, the MMU (as C_MB's), CPUs, the arguments' address, the kernel's
     * host system's address (0: none), the image's address and bytes, the
     * boot archive's address and bytes, 1 if a host system is wanted, and
     * the boot archive's host system's address (C_HOSTSYS's A1: libjs's;
     * none here, as C_HOSTSYS reads only A0). All of
     * it read before anything is made (a page not there is the asker's fault
     * now). The id; -2 no memory for its files, -3 no free slot, -4 the record
     * or its host system not to be had. (An older c4pc answers -1: vm then
     * stages it as before.) The staged C_NAME... of others are left alone */
    case C_SETUP: {
      u32 wb = (u32)eng_of(m)->wb;
      u8 r[12 * 8];
      u32 w[12];
      char nm[sizeof pend_name], ag[sizeof pend_args], hs[32];
      if ((wb != 4 && wb != 8) || dev_dma_read(m, (u32)a[0], 12 * wb, r) != 12 * wb) return -4;
      for (int k = 0; k < 12; k++) memcpy(&w[k], r + (u32)k * wb, 4);
      nm[0] = ag[0] = hs[0] = 0;
      if (w[0]) ctl_string(w[0], nm, sizeof nm);
      if (w[4]) ctl_string(w[4], ag, sizeof ag);
      if (w[5]) ctl_string(w[5], hs, sizeof hs);
      int kind = K_C4;
      if (w[10]) { if (strcmp(hs, "linux-openrisc1000")) return -4; kind = K_OR1K; }
      u32 mb = (i32)w[1] < 4 ? 4 : w[1] > 1024 ? 1024 : w[1];
      int mmu = w[2] == 1 || w[2] == 2 ? (int)w[2] : 0, cpus = (i32)w[3] < 1 ? 1 : w[3] > 8 ? 8 : (int)w[3];
      return new_machine(nm, ag, mb, mmu, cpus, kind, w[6], w[7], w[8], w[9]);
    }
    case C_START: return a[0] > 0 && a[0] < HV_MAX ? start(a[0]) : -1;
    /* vm rename: guest A0 is called the string at A1 from now on -- its
     * MYNAME, the name the others ping it by, and its lease's until it
     * says its own. Running or not. 0; -1 no machine or name, -2 taken */
    case C_RENAME: {
      char nm[sizeof vms[0].name];
      if (a[0] <= 0 || a[0] >= HV_MAX || vms[a[0]].state == S_FREE) return -1;
      ctl_string((u32)a[1], nm, sizeof nm);
      if (!nm[0] || !strcmp(nm, "control")) return -1;
      for (int k = 1; k < HV_MAX; k++) if (k != a[0] && vms[k].state != S_FREE && !strcmp(vms[k].name, nm)) return -2;
      vm *g = &vms[a[0]];
      hv_out("c4pc: hv: vm"); outn(a[0]); hv_out(" "); hv_out(g->name); hv_out(" is now "); hv_out(nm); hv_out("\n");
      memcpy(g->name, nm, sizeof nm);
      net_rename(a[0], g->name);
      if (!g->host[0]) dhcp_rename(a[0], g->name);
      return 0;
    }
    /* bytes typed at a running guest's console (`vm send`), or a paused
     * one's, which has them when it runs again (a sparse disk's guest is
     * paused a moment while VM 0 catches up: plan-2gb A5) */
    case C_SEND: {
      if (a[0] <= 0 || a[0] >= HV_MAX || (vms[a[0]].state != S_RUN && vms[a[0]].state != S_PAUSE) || a[2] < 0 || a[2] > 4096) return -1;
      char b[4096];
      if (dev_dma_read(cm ? cm : ctl, (u32)a[1], (u32)a[2], (u8 *)b) != (u32)a[2]) return -1;
      if (vms[a[0]].kind == K_OR1K) for (i32 k = 0; k < a[2]; k++) kq_push(&vms[a[0]], (u8)b[k]);
      else for (i32 k = 0; k < a[2]; k++) kbd_push(vms[a[0]].m, (u8)b[k]);
      vms[a[0]].nap_until = 0;
      wake(vms[a[0]].cpu);
      return a[2];
    }
    case C_STOP: {
      if (a[0] <= 0 || a[0] >= HV_MAX || (vms[a[0]].state != S_RUN && vms[a[0]].state != S_PAUSE)) return -1;
      if (vms[a[0]].kind == K_OR1K) {
        vms[a[0]].stop_req = 1; vms[a[0]].nap_until = 0;
        vms[a[0]].sp_pause = 0; sp_again(a[0]);
        { struct xmap *sx = sp_map(a[0]); if (sx) sx->flushing = 0; }
        if (vms[a[0]].state == S_PAUSE) resume(a[0]);   /* its stop is its next slice's */
        wake(vms[a[0]].cpu); return 0;
      }
      /* a sparse disk's pause over: what it held full asked for again */
      vms[a[0]].sp_pause = 0; sp_again(a[0]);
      { struct xmap *sx = sp_map(a[0]); if (sx) sx->flushing = 0; }
      machine *g = vms[a[0]].m;
      /* SIGTERM, as the power button: C4IX shuts down; or at once (A1).
       * Before the resume: a write's pause (sp_pause_now) is not one of a
       * halted machine's, and a C4IX shutting down may pause again (it writes) */
      if (a[1] || !g->sigh[15]) { g->halted = 1; g->status = 0; }
      else g->pending_signal = 15;
      { hvl l; hvt_vm(&l, "stop", a[0]); hvt_s(&l, a[1] ? ": at once (-f)" : !g->sigh[15] ? ": at once (no SIGTERM handler)" : ": SIGTERM, to shut down");
        hvt_s(&l, "; on processor "); hvt_n(&l, vms[a[0]].cpu); if (vms[a[0]].par) hvt_s(&l, " (its CPUs on their own)"); hvt_end(&l); }
      __atomic_thread_fence(__ATOMIC_SEQ_CST);
      if (vms[a[0]].state == S_PAUSE) resume(a[0]);
      vms[a[0]].nap_until = 0;
      wake(vms[a[0]].cpu);
      return 0;
    }
    case C_ATTACH:
      /* Linux on OpenRISC has its window in Machines, not the PC's screen (yet) */
      if (a[0] > 0 && a[0] < HV_MAX && vms[a[0]].kind == K_OR1K) {
        hv_out("c4pc: hv: vm"); outn(a[0]); hv_out(" "); hv_out(vms[a[0]].name); hv_out(": Linux on OpenRISC is shown in Machines' window, not attached\n");
        return -1;
      }
      hv_attach(a[0]); return attached == a[0] ? 0 : -1;
    /* guest A0 onto processor A1 (hv_move) */
    case C_PLACE:
      if (a[0] == 0) {
        place_auto = a[1] != 0;
        hv_out(place_auto ? "c4pc: hv: placement auto: the attached machine on a processor of its own\n" : "c4pc: hv: placement off: machines stay where they are\n");
        if (place_auto) place_attached(attached); else excl = -1;
        return 0;
      }
      return hv_move(a[0], a[1]);
    /* a port of the PC's outside address to machine A2's port A3 (the
     * router, nat.c): A0 the protocol (6 TCP, 17 UDP), +256 to take the
     * forward of A1 away; A1 the outside port, not one of 40000-59999 */
    case C_FORWARD: {
      int del = a[0] >> 8 & 1, proto = a[0] & 255;
      if (a[2] < 0 || a[2] >= HV_MAX) return -1;
      /* the machine's address on its network (a NAT one, not host-only) */
      u32 fip = 0x0a040001u + (u32)a[2]; int fseg = 0;
      if (!del && net_port_addr(a[2], &fip, &fseg) < 0) { fip = 0x0a040001u + (u32)a[2]; fseg = 0; }
      int r = router_forward(proto, a[1], fseg, fip, a[3], del);
      if (!r) {
        hv_out("c4pc: hv: "); hv_out(del ? "no forward of " : "forward ");
        hv_out(proto == 6 ? "tcp " : "udp "); outn(a[1]);
        if (!del) { hv_out(" to vm"); outn(a[2]); hv_out(":"); outn(a[3]); }
        hv_out("\n");
      }
      return r;
    }
    /* vm net: machine A0's byte 0 onto network A0's byte 1 -- 0 nat,
     * 1 the LAN (bridged), 2-7 vm network's, 255 none (unplugged) -- on
     * the LAN at A1/A0's byte 2 with gateway A2, DNS A3 (A1 0: by DHCP).
     * The machine sees it at once (net.c's STATUS 4) */
    case C_NETMODE: {
      int id = a[0] & 255, seg = a[0] >> 8 & 255, bits = a[0] >> 16 & 255;
      if (id >= HV_MAX || (id && vms[id].state == S_FREE) || (seg >= NNET && seg != NET_NONE)) return -1;
      /* a lease asks as what the machine calls itself, if it has said */
      int r = net_set_mode(id, seg, (u32)a[1], bits, (u32)a[2], (u32)a[3], vms[id].host[0] ? vms[id].host : id ? vms[id].name : "control");
      if (!r) {
        hv_out("c4pc: hv: vm"); outn(id);
        hv_out(seg == NET_NONE ? " unplugged (no network)" : seg == 1 ? " bridged onto the LAN" : seg ? " on network " : " inside, behind the router (NAT)");
        if (seg > 1 && seg != NET_NONE) outn(seg);
        if (seg == 1 && a[1]) { u32 ip = (u32)a[1]; hv_out(", "); for (int k = 3; k >= 0; k--) { outn(ip >> (8 * k) & 255); hv_out(k ? "." : "/"); } outn(bits); }
        else if (seg == 1) hv_out(", its address by DHCP");
        hv_out("\n");
      }
      return r;
    }
    /* vm network: NAT network A0's byte 0 (255: a new one, or the one
     * named) called the string at A2, A1/A0's byte 1, its way out on (A0's
     * byte 2 1) or not (host-only). Its index; -1 bad, -2 full, -3 overlaps */
    case C_NETDEF: {
      char nm[16];
      nm[0] = 0;
      if (a[2]) ctl_string((u32)a[2], nm, sizeof nm);
      int r = net_def(a[0] & 255, nm, (u32)a[1], a[0] >> 8 & 255, a[0] >> 16 & 1);
      if (r >= 0) {
        u32 ip = (u32)a[1];
        hv_out("c4pc: hv: network "); outn(r); hv_out(" "); hv_out(nm[0] ? nm : "nat"); hv_out(" ");
        for (int k = 3; k >= 0; k--) { outn(ip >> (8 * k) & 255); hv_out(k ? "." : "/"); } outn(a[0] >> 8 & 255);
        hv_out(a[0] >> 16 & 1 ? ", its way out on\n" : ", host-only\n");
      }
      return r;
    }
    /* network A0 gone: 0; -1 no such one (or built in), -2 a machine is on it */
    case C_NETDEL: {
      int r = net_undef(a[0]);
      if (!r) { hv_out("c4pc: hv: network "); outn(a[0]); hv_out(" deleted\n"); }
      return r;
    }
    /* every network and port, a line each (net.c's net_info_all), at A0 in
     * VM 0's memory, A1 bytes at most: its length, or -1 */
    case C_NETINFO: {
      static char nib[4096];
      int n = net_info_all(nib, sizeof nib);
      if (n <= 0 || a[1] <= 0) return -1;
      if (n + 1 > a[1]) n = a[1] - 1;
      nib[n] = 0;
      dev_dma_write(cm ? cm : ctl, (u32)a[0], (const u8 *)nib, (u32)n + 1);
      return n;
    }
    case C_STATE: return a[0] >= 0 && a[0] < HV_MAX ? (a[0] ? vms[a[0]].state : S_RUN) : -1;
    case C_INFO: return info(a[0], (u32)a[1], (u32)a[2]);
    /* a running guest's screen scaled to A2 x A3, a word a pixel at A1 in
     * VM 0's memory (C4IX's Machines shows it) */
    case C_THUMB: {
      /* (a machine not running: its kept screen, if it has one, and RES 1) */
      int kept = a[0] > 0 && a[0] < HV_MAX && vms[a[0]].state != S_RUN && vms[a[0]].state != S_PAUSE && vms[a[0]].last;
      if (!kept && (a[0] == 0 ? !ctl->gui : (a[0] < 0 || a[0] >= HV_MAX || (vms[a[0]].state != S_RUN && vms[a[0]].state != S_PAUSE) || !vgui(&vms[a[0]])))) return -1;
      if (a[2] <= 0 || a[3] <= 0 || a[2] > 640 || a[3] > 480) return -1;
      u32 n = (u32)a[2] * (u32)a[3];
      u32 *px = xmalloc((size_t)n * 4);
      if (kept) {
        vm *g = &vms[a[0]];
        for (i32 y = 0; y < a[3]; y++) for (i32 x = 0; x < a[2]; x++)
          px[(u32)y * (u32)a[2] + (u32)x] = g->last[(u32)(y * g->last_h / a[3]) * (u32)g->last_w + (u32)(x * g->last_w / a[2])];
      } else if (a[0] && text_shown(&vms[a[0]])) {
        /* its text screen: drawn at 640 x 400, then scaled as gui_thumb scales */
        extern void screen_text_pixels(const u16 *cells, int cur, u32 *out);
        u32 *t = xmalloc((size_t)640 * 400 * 4);
        screen_text_pixels(vms[a[0]].vt.cells, vt_cursor(&vms[a[0]].vt), t);
        for (i32 y = 0; y < a[3]; y++) for (i32 x = 0; x < a[2]; x++)
          px[(u32)y * (u32)a[2] + (u32)x] = t[(u32)(y * 400 / a[3]) * 640 + (u32)(x * 640 / a[2])];
        xfree(t);
      } else if (gui_thumb(a[0] ? vgui(&vms[a[0]]) : ctl->gui, px, a[2], a[3]) < 0) { xfree(px); return -1; }
#if WB == 4
      u32 got = dev_dma_write(cm ? cm : ctl, (u32)a[1], (const u8 *)px, n * 4);
#else
      u8 *wb = xmalloc((size_t)n * WB);
      memset(wb, 0, (size_t)n * WB);
      for (u32 k = 0; k < n; k++) memcpy(wb + (size_t)k * WB, &px[k], 4);
      u32 got = dev_dma_write(cm ? cm : ctl, (u32)a[1], wb, n * WB) / (WB / 4);
      xfree(wb);
#endif
      xfree(px);
      return got == n * 4 ? kept : -1;
    }
    /* keys and the mouse typed in Machines' view of running guest A0: A1
     * 1 a key down, 2 up (A2 the key's code | its modifiers << 16, A3 its
     * character), 3 the mouse at A2's x | y << 16 in the guest's pixels
     * with A3's buttons, 4 the wheel (A2 its direction, A3 the buttons),
     * 5 the locked mouse's motion (A2 dx | dy << 16, 16 bits each,
     * signed; A3 the buttons), 6 the view has the keys or not (A2): let
     * go, every key and button it held is let go. A guest at its text
     * screen takes the keys as a terminal (text_key) */
    case C_INPUT: {
      /* VM 0's own display, from hvweb's view (plan-hvweb W3): its keys and
       * mouse as the PC's own give them (pc.c key_event, mouse_poll). Only
       * VM 0 asks anything here, so no guest types at VM 0 */
      if (a[0] == 0) {
        gui *gg = ctl->gui;
        if (!gg) return -1;
        if (a[1] == 1 || a[1] == 2) gui_key(gg, a[1] == 1, a[2] & 0xffff, a[3], (a[2] >> 16) & 0xff);
        else if (a[1] == 3) gui_mouse_at(gg, a[2] & 0xffff, (a[2] >> 16) & 0xffff, a[3] & 7);
        else if (a[1] == 4) gui_mouse(gg, 0, 0, a[3] & 7, a[2] > 0 ? 1 : -1);
        else if (a[1] == 5) gui_mouse(gg, (int)(int16_t)(a[2] & 0xffff) * 256, (int)(int16_t)((u32)a[2] >> 16) * 256, a[3] & 7, 0);
        else if (a[1] == 6) { if (!a[2]) gui_let_go(gg); gui_focus(gg, a[2] != 0); }
        else return -1;
        return 0;
      }
      if (a[0] <= 0 || a[0] >= HV_MAX) return -1;
      vm *g = &vms[a[0]];
      if (g->state != S_RUN || !vgui(g)) return -1;
      gui *gg = vgui(g);
      /* Linux on OpenRISC: its text console, or its keyboard (Linux key
       * codes, jor1k's table); no mouse */
      if (g->kind == K_OR1K) {
        if (a[1] == 1 || a[1] == 2) {
          int code = a[2] & 0xffff, mods = (a[2] >> 16) & 0xff;
          if (text_shown(g)) { if (a[1] == 1) text_input(g, code, a[3], mods); }
          else if (code < (int)sizeof KC2KC && KC2KC[code]) {
            /* a shifted character (mods 1) with its Shift around it, unless it is Shift */
            int sh = (mods & 1) && code != 16;
            if (a[1] == 1) { if (sh) sq_push(g, 42); sq_push(g, KC2KC[code]); }
            else { sq_push(g, KC2KC[code] | 0x80); if (sh) sq_push(g, 42 | 0x80); }
          }
        }
        g->nap_until = 0;
        wake(g->cpu);
        return 0;
      }
      if (a[1] == 1 || a[1] == 2) {
        int code = a[2] & 0xffff, mods = (a[2] >> 16) & 0xff;
        if (text_shown(g)) { if (a[1] == 1) text_input(g, code, a[3], mods); }
        else gui_key(gg, a[1] == 1, code, a[3], mods);
      }
      else if (a[1] == 3) gui_mouse_at(gg, a[2] & 0xffff, (a[2] >> 16) & 0xffff, a[3] & 7);
      else if (a[1] == 4) gui_mouse(gg, 0, 0, a[3] & 7, a[2] > 0 ? 1 : -1);
      else if (a[1] == 5) gui_mouse(gg, (int)(int16_t)(a[2] & 0xffff) * 256, (int)(int16_t)((u32)a[2] >> 16) * 256, a[3] & 7, 0);
      else if (a[1] == 6) { if (!a[2]) gui_let_go(gg); gui_focus(gg, a[2] != 0); keys_id = a[2] ? (int)a[0] : keys_id == a[0] ? 0 : keys_id; }
      else return -1;
      g->nap_until = 0;
      wake(g->cpu);
      return 0;
    }
    /* guest A0's frame count (presents, flips and its text screen's
     * changes: Machines draws its view again when it moves), or -1 when
     * it is not running or paused; at A1 (if not 0) four words: its
     * screen's width and height, then 1 a text screen, 2 the kept one (it
     * has halted), 4 a program has its pointer (relative motion), 8 paused */
    case C_VIEW: {
      if (a[0] <= 0 || a[0] >= HV_MAX) return -1;
      vm *g = &vms[a[0]];
      int live = (g->state == S_RUN || g->state == S_PAUSE) && vgui(g);
      if (a[1]) {
        i32 o[4] = {0, 0, 0, 0};
        if (live) {
          if (text_shown(g)) { o[0] = 640; o[1] = 400; o[2] = 1; }
          else { int w, h; gui_size(vgui(g), &w, &h); o[0] = w; o[1] = h; if (gui_locked(vgui(g))) o[2] |= 4; }
          if (g->state == S_PAUSE) o[2] |= 8;
        } else if (g->last) { o[0] = g->last_w; o[1] = g->last_h; o[2] = 2; }
        put_words((u32)a[1], o, 4);
      }
      return live ? (i32)(frame_count(g) & 0x7fffffff) : -1;
    }
    /* hvweb's view (plan-hvweb W2, tiles.h): machine A0's screen (0 VM 0's
     * own display) as viewer A1 (0-3; | 0x100, anew) was last sent it: the
     * tiles that changed, packed into A3 bytes at A2 of VM 0's memory. The
     * message's length, or -1 (no screen, a viewer or a size out of range).
     * The frame is copied under the device lock, then compared and packed
     * after letting it go (risk 2: 44 ms held, W4): INFO 0's screenpack is
     * an ask's whole time, screenlock the part held */
    case C_SCREEN: {
      int slot = a[1] & 0xff, id = a[0], w = 0, h = 0, text = 0;
      const u32 *px = 0;
      u32 frame, n, c0, pr, ev, fl;
      if (slot >= NVIEW || (a[1] & ~0x3ff) || id < 0 || id >= HV_MAX || a[3] < T_HEAD || a[3] > (4 << 20)) return -1;
      if (sbusy[slot]) return -1;              /* this viewer's last ask still packing */
      tview *tv = &tviews[slot];
      if (a[1] & 0x100) { if (tv->last) screen_free(tv->last); tv->last = 0; tv->id = -1; tcell_ok[slot] = 0; }
      /* the text form (W8): a guest at its text screen, as cells */
      if ((a[1] & 0x200) && id > 0 && (vms[id].state == S_RUN || vms[id].state == S_PAUSE) && vgui(&vms[id]) && text_shown(&vms[id])) {
        static u16 keep[VT_CELLS];
        static u8 tb[TX_HEAD + VT_ROWS * (3 + 2 * VT_COLS)];
        int cur = vt_cursor(&vms[id].vt);
        /* the pixels' view of this slot sends anew when it is asked for again */
        if (tv->last) { screen_free(tv->last); tv->last = 0; tv->id = -1; }
        u32 n = text_pack(slot, id, vms[id].vt.cells, cur, frame_count(&vms[id]), tb, (u32)a[3] < sizeof tb ? (u32)a[3] : sizeof tb, keep);
        if (!n || dev_dma_write(cm ? cm : ctl, (u32)a[2], tb, n) != n) { tcell_ok[slot] = 0; return -1; }
        memcpy(tcells[slot], keep, sizeof keep);
        tcell_ok[slot] = 1; tcell_id[slot] = id; tcell_cur[slot] = cur;
        tv->calls++; tv->bytes += n;
        return (i32)n;
      }
      tcell_ok[slot] = 0;
      double t_ask = plat_now_us();
      int grown = 0;
    look:
      if (id == 0) {
        if (!ctl->gui) return -1;
        px = gui_front(ctl->gui, &w, &h);
        gui_stats(ctl->gui, &c0, &pr, &ev, &fl);
        frame = pr + fl;
      } else {
        vm *g = &vms[id];
        if ((g->state != S_RUN && g->state != S_PAUSE) || !vgui(g)) return -1;
        if (text_shown(g)) { px = text_pixels(id); w = 640; h = 400; text = 1; }
        else px = gui_front(vgui(g), &w, &h);
        frame = frame_count(g);
      }
      if (!px || w <= 0 || h <= 0) return -1;
      size_t need = (size_t)w * (size_t)h;
      /* this viewer's buffers too small (its first ask, a bigger screen):
       * made with the lock let go -- zeroing megabytes is milliseconds --
       * then the frame looked at again, as it may have changed meanwhile */
      if (sbuf_len[slot] < (u32)a[3] || scopy_len[slot] < need) {
        if (grown) return -1;
        grown = 1;
        sbusy[slot] = 1;
        int made = 1;
        { int d = eng_lock_mark(); eng_lock_back(0);
          if (sbuf_len[slot] < (u32)a[3]) {
            if (sbuf[slot]) screen_free(sbuf[slot]);
            sbuf_len[slot] = (sbuf[slot] = screen_alloc((size_t)a[3])) ? (u32)a[3] : 0;
            if (!sbuf[slot]) made = 0;
          }
          if (made && scopy_len[slot] < need) {
            if (scopy[slot]) screen_free(scopy[slot]);
            scopy_len[slot] = (scopy[slot] = screen_alloc(need * 4)) ? need : 0;
            if (!scopy[slot]) made = 0;
          }
          while (eng_lock_mark() < d) lk(1); }
        sbusy[slot] = 0;
        if (!made) return -1;
        goto look;
      }
      /* the frame, copied while it is still the guest's to draw on: all
       * that is done under the lock */
      double t0 = plat_now_us();
      memcpy(scopy[slot], px, need * 4);
      machine *dm = cm ? cm : ctl;             /* cm is the next command's once the lock is let go */
      sbusy[slot] = 1;
      screen_lock_last_us = (u32)(plat_now_us() - t0);
      if (screen_lock_last_us > screen_lock_max_us) screen_lock_max_us = screen_lock_last_us;
      /* compared and packed with the lock let go: every other machine's
       * devices go on meanwhile */
      { int d = eng_lock_mark(); eng_lock_back(0);
        n = tiles_pack(tv, id, scopy[slot], w, h, text, frame, sbuf[slot], (u32)a[3], screen_alloc, screen_free);
        while (eng_lock_mark() < d) lk(1); }
      sbusy[slot] = 0;
      screen_last_us = (u32)(plat_now_us() - t_ask);
      if (screen_last_us > screen_max_us) screen_max_us = screen_last_us;
      screen_lock_sum_us += screen_lock_last_us; screen_sum_us += screen_last_us; screen_packed++;
      if (!n) return -1;
      /* not written (a page of VM 0's not there yet: C4IX maps it and runs the
       * command's store again): what was packed never reached the viewer, so it
       * is forgotten, and the ask again sends the screen anew, not nothing */
      if (dev_dma_write(dm, (u32)a[2], sbuf[slot], n) != n) { screen_free(tv->last); tv->last = 0; tv->id = -1; return -1; }
      return (i32)n;
    }
    /* `vm view NAME` (A1 1: the name at A0) asks Machines to show a
     * machine; Machines takes the ask (A1 0: into A0, A2 bytes at most;
     * its length, 0 for none) */
    /* a guest's BOOTDEV ask, for vm.cfg: "NAME disk ROOT" or "NAME archive",
     * NUL and all, at A0 of VM 0's memory (A1 bytes at most): its length,
     * or 0 none, -1 too small; A2 1 leaves it asked (Machines looks each
     * second, and leaves it to vm boots), 0 takes it */
    case C_BOOTDEV: {
      int k = 0;
      while (k < BOOTQ && !bootq[k].dev) k++;
      if (k == BOOTQ) return 0;
      char t[64]; u32 n = 0;
      for (const char *q = bootq[k].name; *q && n < 31; q++) t[n++] = *q;
      t[n++] = ' ';
      for (const char *q = bootq[k].dev == 1 ? "disk" : "archive"; *q; q++) t[n++] = *q;
      if (bootq[k].dev == 1) { t[n++] = ' '; for (const char *q = bootq[k].root; *q && n < 47; q++) t[n++] = *q; }
      t[n] = 0;
      if (a[1] <= (i32)n) return -1;
      dev_dma_write(cm ? cm : ctl, (u32)a[0], (const u8 *)t, n + 1);
      if (!a[2]) bootq[k].dev = 0;
      return (i32)n;
    }
    case C_VIEWREQ: {
      if (a[1]) { ctl_string((u32)a[0], view_req, sizeof view_req); return 0; }
      u32 n = 0;
      while (n < sizeof view_req && view_req[n]) n++;
      if (!n) return 0;
      if (a[2] <= (i32)n) return -1;
      dev_dma_write(cm ? cm : ctl, (u32)a[0], (const u8 *)view_req, n + 1);
      view_req[0] = 0;
      return (i32)n;
    }
    /* the PC's log (pc.c), its last A1 bytes at most, at A0 in VM 0's
     * memory, ended by a 0: how many */
    case C_LOG: {
      /* A2: 0 c4pc's own, 1 VM 0's console, ID + 1 guest ID's */
      extern u32 pc_log_copy(char *out, u32 max, int which);
      if (a[1] < 2 || a[2] < 0 || a[2] > HV_MAX) return -1;
      u32 max = (u32)a[1] - 1 > 32768 ? 32768 : (u32)a[1] - 1;
      char *b = xmalloc(max + 1);
      u32 n;
      if (a[2] <= 1) n = pc_log_copy(b, max, a[2]);
      else {
        vm *g = &vms[a[2] - 1];
        u32 have = g->logn < sizeof g->log ? g->logn : (u32)sizeof g->log;
        n = have < max ? have : max;
        for (u32 k = 0; k < n; k++) b[k] = g->log[(g->logn - n + k) % sizeof g->log];
      }
      b[n] = 0;
      dev_dma_write(cm ? cm : ctl, (u32)a[0], (const u8 *)b, n + 1);
      xfree(b);
      return (i32)n;
    }
    /* a running guest paused: it runs no more, its clock stopped, until
     * resumed; its memory and screen are kept (not yet onto a disk) */
    case C_PAUSE: {
      /* a Linux guest too (plan or1k-sparse P1): its slices, on processor 0
       * or its own, are not run until it is resumed; its console's keys and
       * its keyboard's queue meanwhile, a frame for it waits on the switch
       * (dropped once its port's queue is full) */
      if (a[0] <= 0 || a[0] >= HV_MAX || !pause_run(&vms[a[0]])) return -1;
      if (attached == a[0]) hv_attach(0);
      hv_out("c4pc: hv: vm"); outn(a[0]); hv_out(" "); hv_out(vms[a[0]].name); hv_out(" paused\n");
      return 0;
    }
    case C_RESUME:
      if (a[0] <= 0 || a[0] >= HV_MAX || vms[a[0]].state != S_PAUSE) return -1;
      if (vms[a[0]].sp_pause == 2) sp_again(a[0]);    /* VM 0's disk was full: its held MBs asked for again */
      vms[a[0]].sp_pause = 0;
      resume(a[0]);
      return 0;
    /* sparse images (plan-2gb A5, above xmap_rw): VM 0's alone */
    case C_SPARSE: case C_ALLOC_ASK: case C_ALLOC_DONE: case C_SPHELD: case C_SPRESET: case C_SPGEN:
    case C_TRIMON: case C_PUNCH_ASK: case C_PUNCH_DONE:
      if (me) return -1;
      return sp_call(c, a);
    /* what c4pc found of the PC (pc.c: processor, memory, disks, display,
     * sound) and CPU 0's time up and idle, "key value" lines, at A0 */
    case C_HOST: {
      extern u32 pc_host_info(char *out, u32 max);
      if (a[1] < 2) return -1;
      u32 max = (u32)a[1] > 4096 ? 4096 : (u32)a[1];
      char *b = xmalloc(max);
      u32 n = pc_host_info(b, max);
      /* Linux on OpenRISC, its kernel and files on the C4PC disc (vm create's) */
      if (n && b[n - 1] != '\n' && n + 1 < max) b[n++] = '\n';
      if (n + 8 < max) { memcpy(b + n, "or1k cd\n", 8); n += 8; b[n] = 0; }
      /* the words its machines may have: vm create's bits= (plan-mixedword) */
      { const char *w = words_line(); u32 wl = (u32)strlen(w); if (n + wl < max) { memcpy(b + n, w, wl); n += wl; b[n] = 0; } }
      dev_dma_write(cm ? cm : ctl, (u32)a[0], (const u8 *)b, n + 1);
      xfree(b);
      return (i32)n;
    }
    /* guest A0's tasks, as its kernel last put them (above), into A1 of VM
     * 0's memory, A2 bytes there: the hypervisor's header (docs/c4pc-vmtop.md:
     * HVT1, its state and word, when they were put, 0 none, and now), then
     * the record, as much as fits. A running guest is wanted for TK_WANT
     * from now, and woken if it naps, so that its kernel puts them. The
     * bytes written; -1 no such machine (VM 0's own are its SYS_CPUSTAT),
     * A2 under the header */
    case C_TASKS: {
      if (a[0] <= 0 || a[0] >= HV_MAX || vms[a[0]].state == S_FREE || a[2] < TK_HDR) return -1;
      vm *g = &vms[a[0]];
      i64 now = plat_now_ms();
      if (g->state == S_RUN && g->kind == K_C4) {
        int was = g->tk_want > now;
        g->tk_want = now + TK_WANT;
        if (!was) { g->nap_until = 0; wake(g->cpu); }   /* (already wanted: its kernel is putting them) */
      }
      u8 h[TK_HDR];
      memset(h, 0, sizeof h);
      memcpy(h, "HVT1", 4);
      tk_p32(h + 4, TK_HDR);
      tk_p32(h + 8, (u32)g->state);
      tk_p32(h + 12, g->kind == K_OR1K ? 32 : (u32)E(g)->wb * 8);
      tk_p64(h + 16, g->tk_len ? (u64)g->tk_put : 0);
      tk_p64(h + 24, (u64)now);
      u32 n = TK_HDR + g->tk_len;
      if (n > (u32)a[2]) n = (u32)a[2];
      if (dev_dma_write(m, (u32)a[1], h, TK_HDR) != TK_HDR) return -1;
      if (n > TK_HDR && dev_dma_write(m, (u32)a[1] + TK_HDR, g->tk, n - TK_HDR) != n - TK_HDR) return -1;
      return (i32)n;
    }
    case C_DELETE: {
      if (a[0] <= 0 || a[0] >= HV_MAX || vms[a[0]].state == S_RUN || vms[a[0]].state == S_PAUSE) return -1;
      if (sp_map(a[0]) && sp_map(a[0])->held) return -3;   /* sparse: its writes not yet on VM 0's disk */
      vm *g = &vms[a[0]];
      if (g->tk) { xfree(g->tk); g->tk = 0; }
      tk_drop(g);
      release(g);
      or1k_files_free(g);
      omap_free(g);
      if (g->last) { xfree(g->last); g->last = 0; }
      xfree(g->img); xfree(g->tar);
      g->img = g->tar = 0; g->m = 0;     /* (its machine, halted, is not freed: the engine has no free) */
      /* its home drive: vm took its files first (vm up, vm home); the drive
       * itself, as a machine's, is not freed (its blobs may be the tar's) */
      g->home = 0; g->home_gen = 0;      /* (home_tar kept with it: the drive's files may point into it) */
      g->state = S_FREE;
      net_forget(a[0]);                  /* a new machine with its id starts inside (NAT) */
      { hvl l; hvt_vm(&l, "deleted", a[0]); hvt_heap(&l); hvt_end(&l); }
      return 0;
    }
    /* machine A0's home drive, B: (home_*, VM 0's alone, the machine made
     * and not started): A2 bytes of a tar at A1 in VM 0's memory, its files
     * (0 bytes: none yet). 0; -1 not so; -2 no memory, or past HOME_MAX */
    case C_HOME: {
      if (me != 0 || a[0] <= 0 || a[0] >= HV_MAX || vms[a[0]].state != S_MADE || vms[a[0]].home) return -1;
      u32 len = (u32)a[2];
      if (a[2] < 0 || len > HOME_MAX) return -2;
      vm *g = &vms[a[0]];
      u8 *t = 0;
      if (len && !(t = ctl_copy((u32)a[1], len))) return -2;
      drive *d = drive_new(1);
      int n = len ? drive_add_tar(d, t, len) : 0;
      d->kind = "home"; d->sink = home_sink; d->remove = home_remove; d->ctx = (void *)(uintptr_t)a[0];
      g->home = d; g->home_tar = t; g->home_gen = 0;
      hv_out("c4pc: hv: vm"); outn(a[0]); hv_out(" "); hv_out(g->name); hv_out("'s home drive B:, "); outn(n); hv_out(" files\n");
      return 0;
    }
    /* machine A0's home drive as a tar into A1 of VM 0's memory, A2 bytes
     * there: its size (A2 0: its size alone); -1 no home; -2 more than A2 */
    case C_HOMEGET: {
      if (me != 0 || a[0] <= 0 || a[0] >= HV_MAX || !vms[a[0]].home) return -1;
      i64 n = home_tar_make(vms[a[0]].home, 0);
      if (n < 0 || n > HOME_MAX) return -2;
      if (!a[2]) return (i32)n;
      if (n > a[2]) return -2;
      u8 *t = xmalloc((size_t)n);
      home_tar_make(vms[a[0]].home, t);
      u32 w = dev_dma_write(m, (u32)a[1], t, (u32)n);
      xfree(t);
      return w == (u32)n ? (i32)n : -1;
    }
    /* how many times machine A0's home files changed (written or removed)
     * since it was given: vm home writes /vm/NAME/home.tar when it moves.
     * -1 no home */
    case C_HOMEGEN: return me == 0 && a[0] > 0 && a[0] < HV_MAX && vms[a[0]].home ? (i32)(vms[a[0]].home_gen & 0x7fffffff) : -1;
    /* machine A0's boot archive, A3 bytes, read here from the disk where
     * VM 0's file keeps it (A1 a table of A2 extents, as C_DISK's): at the
     * disk's pace, the disks' lock taken a chunk at a time, not copied out
     * of VM 0's memory as C_NEW's is (a 90 MB copy out of a VM 0 still
     * booting left a guest an archive with no manifest, 2026-12-06) */
    case C_BOOTMAP: {
      if (a[0] <= 0 || a[0] >= HV_MAX || vms[a[0]].state != S_MADE || vms[a[0]].tar) return -1;
      u32 len = (u32)a[3], sectors = (len + 511) / 512;
      if (!len || len > (256u << 20) || pc_heap_free_bytes < len + (64u << 20)) return -2;
      struct xmap *x = xmap_new((u32)a[1], (u32)a[2], sectors);
      if (!x) return -2;
      u8 *p = xmalloc((size_t)sectors * 512);
      int bad = 0;
      for (u32 s = 0; s < sectors && !bad; s += 256) {
        u32 n = sectors - s < 256 ? sectors - s : 256;
        dev_blk_hold(1);
        bad = xmap_rw(x, 0, s, n, p + (size_t)s * 512);
        dev_blk_hold(0);
      }
      u32 nx = x->n;
      xfree(x->e); xfree(x);
      if (bad) { xfree(p); return -3; }
      /* what was read, to set beside crc32 of the file in VM 0; not a tar
       * (no ustar header first) is refused, and vm asks again (a guest
       * once started with an archive it could not read, 2026-12-06) */
      int tar = len > 262 && !memcmp(p + 257, "ustar", 5);
      u32 crc = 0xffffffffu;
      for (u32 k = 0; k < len; k++) { crc ^= p[k]; for (int j = 0; j < 8; j++) crc = crc & 1 ? 0xEDB88320u ^ (crc >> 1) : crc >> 1; }
      crc ^= 0xffffffffu;
      static const char hx[] = "0123456789abcdef";
      char cs[9];
      for (int j = 0; j < 8; j++) cs[j] = hx[(crc >> (28 - 4 * j)) & 15];
      cs[8] = 0;
      hv_out("c4pc: hv: vm"); outn(a[0]); hv_out("'s boot archive read from the disk: "); outn(len); hv_out(" bytes in ");
      outn(nx); hv_out(" extents, crc32 "); hv_out(cs); hv_out(tar ? ", a tar\n" : ", NOT a tar: refused\n");
      if (!tar) { xfree(p); return -4; }
      vms[a[0]].tar = p; vms[a[0]].tar_len = len;
      return 0;
    }
    case C_DISK: case C_CDROM: case C_SWAP: {
      if (a[0] <= 0 || a[0] >= HV_MAX || vms[a[0]].state == S_RUN || vms[a[0]].state == S_FREE) return -1;
      if (c == C_CDROM && !a[2]) {
        /* VM 0's first CD drive (`vm cdrom ID pc`): both read the disc */
        for (int k = 0; k < ctl->dv->ndrives; k++)
          if (ctl->dv->drives[k]->rescan)   /* a CD drive (cdrom.c: the only drives that look again) */ { vms[a[0]].pc_cd = ctl->dv->drives[k]; vms[a[0]].cd = 0; return 0; }
        return -2;
      }
      if (c == C_DISK && sp_map(a[0]) && (sp_map(a[0])->held || sp_map(a[0])->npq)) return -3;   /* its writes (or punches) not yet on VM 0's disk */
      struct xmap *x = xmap_new((u32)a[1], (u32)a[2], (u32)a[3]);
      if (!x) return -2;
      x->id = a[0]; x->gen = ++sp_gens;
      if (c == C_DISK) vms[a[0]].disk = xmap_blk(x, vms[a[0]].name);
      else if (c == C_SWAP) vms[a[0]].swap = xmap_blk(x, vms[a[0]].name);
      else { vms[a[0]].cd = x; vms[a[0]].cd_blocks = (u32)a[3] / 4; }
      return 0;
    }
  }
  return -1;
}

static i32 hv_rd(machine *m, u32 a) {
  i32 *w = win(m);
  switch (a) {
    case R_ID: return vm_of(m);
    case R_A0: return w[0]; case R_A1: return w[1]; case R_A2: return w[2]; case R_A3: return w[3];
    case R_RES: return w[4];
    case R_COUNT: return HV_MAX;
  }
  return 0;
}
/* ---- a call in one store (plan-spflush) ----
 * A command by the window's registers is five stores and a load (A0-A3,
 * CMD, RES), each a store of its own: a task preempted among them -- every
 * 0.2 ms on C4IX -- may find another task's call between them on its
 * processor, or go on on another processor, whose window has another's
 * arguments, and its command then runs with arguments it never gave (vm's
 * sparse helper told "not your disk", and gone). So CMD may instead be
 * given a call record's address, as 0x80000000 | ADDR >> 2: six of the
 * asker's words { command, A0, A1, A2, A3, result } at ADDR, read here,
 * the command run with them, its answer put in the record's last word. One
 * store: nothing comes between. The record is read, and its last word
 * looked at for writing, before the command acts: a page not there yet is
 * the task's fault then and the store is run again, and the command once.
 * The window's A0-A3 and RES are not touched (a task that uses them may be
 * halfway through). An older c4pc runs no command for such a CMD (-1 in
 * RES) and writes no answer: callers try a record first (hvcall.h) */
/* (the asker's words: its engine's, 4 or 8 bytes -- a 32-bit guest beside
 * 64-bit ones, plan-mixedword -- each the low half the number at 8, as
 * the extents' tables are) */
static void hv_record(machine *m, u32 at) {
  u32 wb = (u32)eng_of(m)->wb;
  u8 rec[6 * 8];
  i32 args[4], c;
  if (wb != 4 && wb != 8) return;
  if (dev_dma_read(m, at, 6 * wb, rec) != 6 * wb) return;
  if (!dev_dma_probe(m, at + 5 * wb, wb, 1)) return;
  memcpy(&c, rec, 4);                   /* (little-endian: a word's low half first) */
  if (c < 0) return;                    /* (no record of records) */
  for (int k = 0; k < 4; k++) memcpy(&args[k], rec + (1 + k) * wb, 4);
  i32 r = command_a(m, c, args);
  u8 out[8];
  int64_t r64 = r;                      /* the answer as a word: sign-extended at 8 */
  memcpy(out, &r64, 8);
  dev_dma_write(m, at + 5 * wb, out, wb);
}
static void hv_wr(machine *m, u32 a, i32 val) {
  i32 *w = win(m);
  switch (a) {
    case R_A0: w[0] = val; return; case R_A1: w[1] = val; return;
    case R_A2: w[2] = val; return; case R_A3: w[3] = val; return;
    /* MYNAME and SETHOST are the guest kernel's, which may come between a
     * task's own command and its read of RES: they leave RES as it was (and
     * a guest's TASKS, its kernel's too) */
    case R_CMD:
      if (val < 0) { hv_record(m, ((u32)val & 0x7FFFFFFFu) << 2); return; }
      { i32 r = command(m, val); if (val != C_MYNAME && val != C_SETHOST && !(val == C_TASKS && vm_of(m))) w[4] = r; return; }
  }
}

/* a frame for machine ID (net.c): a guest napping wakes, as `vm send` wakes
 * it (VM 0's nap loop, pc.c, looks at its card itself) */
static void hv_net_kick(int id) {
  if (id <= 0 || id >= HV_MAX || vms[id].state != S_RUN) return;
  vms[id].nap_until = 0;
  wake(vms[id].cpu);
}
/* --hv: M is VM 0, the control machine */
void hv_init(machine *m, double mhz, int mmu_on, int w, int h) {
#ifdef C4PC_MIXED
  if (eng_layout_n != w32_eng_layout_n || memcmp(eng_layout, w32_eng_layout, eng_layout_n * sizeof eng_layout[0])) {
    w32_off = 1;
    hv_out("c4pc: hv: the 32-bit engine lays a machine out otherwise than the 64-bit one: no 32-bit machines\n");
  }
#endif
  ctl = m; hv_mhz = mhz; hv_mmu = mmu_on; hv_w = w; hv_h = h;
  m->dv->hv_rd = hv_rd; m->dv->hv_wr = hv_wr; m->dv->hv_id = 0;
  net_kick_fn = hv_net_kick;
  net_attach(m, 0, "control");          /* VM 0's network card: 10.4.0.1 on the machines' switch */
  { extern int (*gui_guest_hook)(gui *, int, int, int, int, int, const u32 **, int *, int *); extern machine *gui_guest_ctl;
    gui_guest_hook = guest_pixels; gui_guest_ctl = m; }   /* Machines' view: GUEST on VM 0's display */
  vms[0].state = S_RUN;
  hv_out("c4pc: hv: the hypervisor: this machine is VM 0, the control; `vm` makes others\n");
}

/* a turn for each runnable guest: 1 if any ran */
void pc_audio(void);                    /* pc.c: the card under VM 0's, polled */
/* a pool processor's worker: its guests' slices in turn, napping until the
 * soonest wakes (or it is kicked: started, resumed, typed at, stopped) */
static void guest_ap(int k) {
  for (;;) {
    /* a CPU of a guest's of several, given to this processor: run until its end */
    {
      soft x; int took;
      if (SOFT_TRY(&x, SOFT_SLICE, 0, 0)) {
        /* a CPU of a guest of several, on its own processor here: that guest stopped */
        vm *g = 0;
        for (int id = 1; id < HV_MAX && !g; id++) if (vms[id].par) for (int j = 1; j < vms[id].cpus && j < 8; j++) if (vms[id].procs[j] == k) g = &vms[id];
        if (g) slice_failed(g, &x); else { eng_lock_back(x.lock); __asm__ volatile("sti"); soft_said(&x, "a guest's CPU", "no guest of this processor's found"); soft_pop(&x); }
        continue;
      }
      took = ap_take(k);
      soft_pop(&x);
      if (took) { hvl l; hvt_begin(&l, "a guest's CPU ended its run on processor "); hvt_n(&l, k); hvt_end(&l); continue; }
    }
    hvt_beat(k);
    int seen = __atomic_load_n(&ap_kick[k], __ATOMIC_SEQ_CST), ran = 0;
    i64 now = plat_now_ms(), soon = now + 100;
    for (int id = 1; id < HV_MAX; id++) {
      vm *v = &vms[id];
      if (v->cpu != k || __atomic_load_n(&v->state, __ATOMIC_ACQUIRE) != S_RUN || v->fin) continue;
      if (v->kind == K_OR1K) {
        if (v->nap_until > now && !v->stop_req && v->kq_h == v->kq_t) { if (v->nap_until < soon) soon = v->nap_until; continue; }
        if (!slice_take(v, k, 0)) continue;
        if (v->slept_at) { v->idle_ms += now - v->slept_at; v->slept_at = 0; }
        int r = or1k_turn(v);
        ran = 1;
        if (r == STOP_HALT) { lk(1); v->fin = 1; lk(-1); }       /* hv_run finishes it */
        slice_done(v);
        now = plat_now_ms();
        continue;
      }
      machine *m = v->m;
      if (!m->halted && v->nap_until > now) { if (v->nap_until < soon) soon = v->nap_until; continue; }
      if (!slice_take(v, k, 0)) continue;
      if (v->slept_at) { v->idle_ms += now - v->slept_at; v->slept_at = 0; }
      if (v->hvt_first) { v->hvt_first = 0; hvl l; hvt_vm(&l, "first slice", id); hvt_s(&l, " on processor "); hvt_n(&l, k); hvt_end(&l); }
      int r, again = 0;
      soft x;
      if (SOFT_TRY(&x, SOFT_SLICE, id, 0)) { slice_failed(v, &x); r = STOP_HALT; }
      else {
        if (inj_fault == id) { inj_fault = 0; __asm__ volatile("ud2"); }
        r = m->halted ? STOP_HALT : E(v)->machine_run(m, (i64)m->cycles_per_ms * 4);
        /* its CPU 0 of several on processors of their own: napping or parked
         * while the others run, it waits here answering them (par.c, as pc.c's
         * loop does for VM 0's) */
        if (v->par && r != STOP_HALT && !m->halted) {
          i32 st = 0;
          int pk = E(v)->par_after(m->smp, r, &st);
          if (pk == 2) { m->halted = 1; m->status = st; r = STOP_HALT; }
          else if (pk == 1) again = 1;
        }
        soft_pop(&x);
      }
      ran = 1;
      lk(1);
      if (m->gui) gui_tick(m->gui);
      if (r == STOP_HALT || m->halted) v->fin = 1;           /* hv_run finishes it */
      else if (again) v->nap_until = 0;
      else if (r == STOP_SLEEP && net_waiting(m)) v->nap_until = 0;   /* a frame came meanwhile (net.c) */
      else if (r == STOP_SLEEP) { v->nap_until = m->wall_base + m->nap_until; v->slept_at = plat_now_ms(); }
      else if (r == STOP_INPUT) { v->nap_until = now + 10; v->slept_at = plat_now_ms(); }
      lk(-1);
      slice_done(v);
      now = plat_now_ms();
    }
    if (!ran) {
      i64 ms = soon - plat_now_ms();
      /* a guest's CPU 0 of several here: its others answered meanwhile */
      smp *ps = 0; const struct engops *pe = 0;
      for (int id = 1; id < HV_MAX; id++)
        if (vms[id].cpu == k && vms[id].par && __atomic_load_n(&vms[id].state, __ATOMIC_ACQUIRE) == S_RUN && !vms[id].fin) { ps = vms[id].m->smp; pe = E(&vms[id]); }
      if (ms > 0 && ps) pe->par_wait0(ps, (int)(ms > 10 ? 10 : ms));
      else if (ms > 0) plat_wait(k, &ap_kick[k], seen, (int)(ms > 100 ? 100 : ms));
    }
  }
}
/* the pool (pc.c, before VM 0 boots): processors LO to HI - 1 */
void hv_pool(int lo, int hi) {
  if (!ctl || hi <= lo || lo < 1 || hi > 32) return;
  extern void pc_lock(int); extern int pc_lock_depth(void);
  eng_lock_fn = pc_lock; eng_lock_depth_fn = pc_lock_depth;
  pool_lo = lo; pool_hi = hi;
  for (int k = lo; k < hi; k++) plat_cpu_start(k, guest_ap);
  hv_out(hi - 1 > lo ? "c4pc: hv: the machines on processors " : "c4pc: hv: the machines on processor "); outn(lo);
  if (hi - 1 > lo) { hv_out(" to "); outn(hi - 1); }
  hv_out(", VM 0 on "); hv_out(lo > 1 ? "those below\n" : "processor 0\n");
}

static int hv_run_(void);
int hv_run(void) {
  if (!ctl) return 0;
  lk(1);
  int r = hv_run_();
  lk(-1);
  return r;
}
/* every 30 s with a pool, on c4pc's log: the device lock's account, and
 * each running guest's instructions a second and how its sound kept up */
static void report(void) {
  static i64 at;
  i64 now = plat_now_ms();
  if (pool_hi <= pool_lo) return;
  if (!at) { at = now; char b[8]; extern int pc_lock_report(char *, int); pc_lock_report(b, sizeof b); return; }
  if (now - at < 30000) return;
  i64 dt = now - at; at = now;
  extern int pc_lock_report(char *, int);
  static char b[600];
  if (pc_lock_report(b, sizeof b)) { hv_out("c4pc: hv: the device lock, the last 30 s: "); hv_out(b); hv_out("\n"); }
  /* the PC's card, when it took or sent anything: its frames, and what it
   * lost (e1000.c's or tulip.c's counts, those of vm network's card line) */
  if (netcard) {
    static unsigned long long c0[CARD_NCOUNTS];
    unsigned long long *c = netcard->counts;
    if ((c[CARD_RX] != c0[CARD_RX] || c[CARD_TX] != c0[CARD_TX] || c[CARD_RESETS] != c0[CARD_RESETS])) {
      hv_out("c4pc: hv: the PC's card, the last 30 s: "); outn((i64)(c[CARD_RX] - c0[CARD_RX])); hv_out(" frames in, ");
      outn((i64)(c[CARD_TX] - c0[CARD_TX])); hv_out(" out; "); outn((i64)(c[CARD_MISSED] - c0[CARD_MISSED])); hv_out(" missed, every buffer full ");
      outn((i64)(c[CARD_RXFULL] - c0[CARD_RXFULL])); hv_out(" times, "); outn((i64)(c[CARD_TXFULL] - c0[CARD_TXFULL])); hv_out(" sends dropped, ");
      outn((i64)(c[CARD_RESETS] - c0[CARD_RESETS])); hv_out(" resets\n");
      for (int k = 0; k < CARD_NCOUNTS; k++) c0[k] = c[k];
    }
  }
  /* (VM 0's sound: the card's own line, aring.h) */
  /* the frames a second each display drew (its presents and flips), and
   * the screen showed (pc.c: display_tick's that found a new one) */
  { extern u32 pc_screen_frames; static u32 shown0; static int primed;
    u32 pr, fl, c, ev, f0 = 0;
    if (ctl->gui) { gui_stats(ctl->gui, &c, &pr, &ev, &fl); f0 = pr + fl; }
    if (primed) {
      hv_out("c4pc: hv: frames a second: the screen showed "); outn((i64)(pc_screen_frames - shown0) * 1000 / dt);
      hv_out(" (vm"); outn(attached); hv_out("'s); vm0 drew "); outn((i64)(f0 - vms[0].rep_frames) * 1000 / dt);
      for (int id = 1; id < HV_MAX; id++) {
        vm *v = &vms[id];
        if (v->state != S_RUN || !v->m || !v->m->gui) continue;
        gui_stats(v->m->gui, &c, &pr, &ev, &fl);
        hv_out(", vm"); outn(id); hv_out(" "); outn((i64)(pr + fl - v->rep_frames) * 1000 / dt);
        v->rep_frames = pr + fl;
      }
      hv_out("\n");
    } else
      for (int id = 1; id < HV_MAX; id++) if (vms[id].state == S_RUN && vms[id].m && vms[id].m->gui) { gui_stats(vms[id].m->gui, &c, &pr, &ev, &fl); vms[id].rep_frames = pr + fl; }
    primed = 1; shown0 = pc_screen_frames; vms[0].rep_frames = f0;
  }
  for (int id = 1; id < HV_MAX; id++) {
    vm *v = &vms[id];
    if (v->state != S_RUN || !v->m) continue;
    u64 c = (u64)v->m->cycle;
    if (v->m->smp) { c = 0; for (int k = 0; k < v->m->smp->n; k++) c += (u64)v->m->smp->cpu[k]->cycle; }
    u64 d = c >= v->rep_cyc ? c - v->rep_cyc : 0;
    int first = !v->rep_cyc;
    v->rep_cyc = c;
    if (first) continue;
    hv_out("c4pc: hv: vm"); { char t[12]; int k = 0, x = id; do t[k++] = (char)('0' + x % 10); while (x /= 10); char o[12]; int j = 0; while (k) o[j++] = t[--k]; o[j] = 0; hv_out(o); }
    hv_out(" "); hv_out(v->name); hv_out(": ");
    { char t[24]; int k = 0; u64 x = d / (u64)dt; do t[k++] = (char)('0' + x % 10); while (x /= 10); char o[24]; int j = 0; while (k) o[j++] = t[--k]; o[j] = 0; hv_out(o); }
    hv_out("k instructions a second");
    if (v->m->snd) {
      u32 n, most, rs;
      snd_lateness(v->m->snd, &n, &most, &rs);
      char o[80]; int j = 0;
      const char *p = ", its sound: ";
      while (*p) o[j++] = *p++;
      u32 vals[3] = { n, most, rs }; const char *w[3] = { " events late (most ", " ms), ", " resyncs" };
      for (int q = 0; q < 3; q++) {
        char t[12]; int k = 0; u32 x = vals[q]; do t[k++] = (char)('0' + x % 10); while (x /= 10);
        while (k) o[j++] = t[--k];
        for (p = w[q]; *p; ) o[j++] = *p++;
      }
      o[j] = 0;
      hv_out(o);
      if (attached == id) hv_out(" (heard)");
    }
    hv_out("\n");
  }
}
/* sparse disks (plan-2gb A5): a guest that asked (sp_req) paused, and one
 * paused so until its MBs are fewer (or none, after a flush) resumed */
/* a sparse pause past 30 s, told every 30 s: what is held and how, and the
 * discards' punches (plan-trim's soak: a flush that never ended) */
static void sp_tell(int id, vm *v, struct xmap *x) {
  i64 now = plat_now_ms();
  if (v->state != S_PAUSE || now - v->paused_at < 30000 || now - v->sp_said < 30000) return;
  v->sp_said = now;
  int st[4] = { 0 }, pq[3] = { 0 };
  for (int k = 0; k < SP_HARD; k++) if (x->pend[k].st >= 0 && x->pend[k].st < 4) st[x->pend[k].st]++;
  for (int k = 0; x->pq && k < SP_PQ; k++) if (x->pq[k].st >= 0 && x->pq[k].st < 3) pq[x->pq[k].st]++;
  hv_out("c4pc: hv: vm"); outn(id); hv_out(" sparse pause "); outn((now - v->paused_at) / 1000);
  hv_out(" s: sp_pause "); outn(v->sp_pause); hv_out(" flushing "); outn(x->flushing); hv_out(" held "); outn(x->held);
  hv_out(" (want "); outn(st[SP_WANT]); hv_out(" asked "); outn(st[SP_ASKED]); hv_out(" full "); outn(st[SP_FULL]);
  hv_out(") all "); outn(sp_all); hv_out("; punches "); outn(x->npq); hv_out(" (queued "); outn(pq[PQ_QUEUED]);
  hv_out(" asked "); outn(pq[PQ_ASKED]); hv_out("); discards "); outn(x->ndisc); hv_out(", pieces freed "); outn(x->nfreed);
  hv_out(", zeroed "); outn(x->nzeroed); hv_out(", trimmed "); outn((i64)x->trimmed); hv_out(" sectors; its helper last asked ");
  if (x->asked_at) { outn((now - x->asked_at) / 1000); hv_out(" s ago\n"); } else hv_out("never\n");
  for (int k = 0, said = 0; k < SP_HARD && said < 4; k++)
    if (x->pend[k].st != SP_FREE) {
      hv_out("c4pc: hv:   piece "); outn(x->pend[k].mb); hv_out(" st "); outn(x->pend[k].st);
      hv_out(" under a punch "); outn(sp_punching(x, x->pend[k].mb * SP_SECT, x->pend[k].mb * SP_SECT + SP_SECT)); hv_out("\n");
      said++;
    }
}
/* a helper that stopped asking (plan-spflush): ID's sparse disk holds what
 * VM 0 has not made (pieces, punches), and its helper -- polling every 10
 * ms while it lives -- has not asked for 5 s. Said once, with what waits
 * and how to start one again, and said again when one asks: a helper gone
 * leaves its machine paused for good, and that was silent */
enum { SP_SILENT_MS = 5000 };
static void sp_silent(int id) {
  struct xmap *x = sp_map(id);
  if (!x || !x->pend) return;
  i64 now = plat_now_ms(), at = x->asked_at;
  int waits = x->held > 0 || x->npq > 0;
  if (x->silent && now - at < SP_SILENT_MS) {
    x->silent = 0;
    hv_out("vm"); outn(id); hv_out(" "); hv_out(vms[id].name); hv_out(": its sparse disk's helper in VM 0 asks again\n");
    return;
  }
  if (x->silent || !waits || !at || now - at < SP_SILENT_MS) return;
  x->silent = 1;
  hv_out("vm"); outn(id); hv_out(" "); hv_out(vms[id].name); hv_out(": VM 0's helper for its sparse disk has not asked for ");
  outn((now - at) / 1000); hv_out(" s: "); outn(x->held); hv_out(" pieces and "); outn(x->npq);
  hv_out(" punches wait in the hypervisor (vm helper "); hv_out(vms[id].name); hv_out(" starts one)\n");
}
static void sp_tick(void) {
  for (int id = 1; id < HV_MAX; id++) sp_silent(id);
  for (int id = 1; id < HV_MAX; id++) {
    vm *v = &vms[id];
    struct xmap *x = v->sp_req || v->sp_pause ? sp_map(id) : 0;
    if (!x) { v->sp_req = 0; continue; }
    if (x->pend) sp_tell(id, v, x);
    if (v->sp_req && sp_live(v) && pause_run(v) && !v->sp_pause) v->sp_pause = 1;
    v->sp_req = 0;
    if (v->sp_pause == 1 && v->state == S_PAUSE && (x->flushing ? !x->held : x->held < SP_SOFT / 2 && sp_all < SP_ALL_SOFT / 2)) {
      x->flushing = 0; v->sp_pause = 0;
      unpause(id);
    }
  }
}
static int hv_run_(void) {
  int busy = 0;
  hvt_beat(0);
  if (hvt_fatal_at && plat_now_ms() >= hvt_fatal_at) { extern void plat_fatal_hard(const char *); hvt_fatal_at = 0; plat_fatal_hard("c4pc: hv: stopped by vm trace fatal (--hv-trace-test)"); }
  i64 now = plat_now_ms();
  report();
  sp_tick();
  keep_frames();
  for (int id = 1; id < HV_MAX; id++) {
    vm *v = &vms[id];
    if (v->state != S_RUN) continue;
    if (v->kind == K_OR1K) {
      if (v->cpu) { if (!v->fin || !slice_take(v, 0, 1)) continue; v->fin = 0; or1k_halted(id); continue; }
      if (v->nap_until > now && !v->stop_req && v->kq_h == v->kq_t) continue;
      if (!slice_take(v, 0, 0)) continue;
      if (v->slept_at) { v->idle_ms += now - v->slept_at; v->slept_at = 0; }
      int d = eng_lock_mark(); eng_lock_back(0);
      int r = or1k_turn(v);
      while (eng_lock_mark() < d) lk(1);
      busy = 1;
      if (r == STOP_HALT) { or1k_halted(id); continue; }
      slice_done(v);
      continue;
    }
    machine *m = v->m;
    /* on a processor of its own: here only to be finished, once halted */
    if (v->cpu) { if (!v->fin || !slice_take(v, 0, 1)) continue; v->fin = 0; m->halted = 1; }
    if (!m->halted && v->nap_until > now) continue;
    if (!v->cpu && !m->halted && !slice_take(v, 0, 0)) continue;
    if (v->slept_at && !v->cpu) { v->idle_ms += now - v->slept_at; v->slept_at = 0; }
    /* its slice without the device lock, as on the pool's processors
     * (guest_ap): held, it kept every other machine's devices waiting */
    int r;
    if (m->halted) r = STOP_HALT;
    else {
      if (v->hvt_first) { v->hvt_first = 0; hvl l; hvt_vm(&l, "first slice", id); hvt_s(&l, " on processor 0"); hvt_end(&l); }
      int d = eng_lock_mark(); eng_lock_back(0);
      soft x;
      if (SOFT_TRY(&x, SOFT_SLICE, id, 0)) { slice_failed(v, &x); r = STOP_HALT; }
      else {
        if (inj_fault == id) { inj_fault = 0; __asm__ volatile("ud2"); }
        r = E(v)->machine_run(m, (i64)m->cycles_per_ms * 4);
        soft_pop(&x);
      }
      while (eng_lock_mark() < d) lk(1);
    }
    busy = 1;
    pc_audio();                     /* the card kept fed between guests' slices */
    if (m->gui) gui_tick(m->gui);
    if (r == STOP_HALT || m->halted) {
      v->state = S_HALT; v->status = m->status;
      tk_drop(v);                     /* its tasks gone with it */
      if (v->ll) guest_byte(m, '\n');
      hv_out("c4pc: hv: vm"); outn(id); hv_out(" "); hv_out(v->name); hv_out(" halted, status "); outn(v->status); hv_out("\n");
      { hvl l; hvt_vm(&l, "halted", id); hvt_s(&l, ": status "); hvt_n(&l, v->status); if (v->par) hvt_s(&l, "; its other CPUs told to stop"); hvt_end(&l); }
      glog(v, v->status == 82 ? "c4pc: halted to restart\n" : "c4pc: halted\n");
      int back = attached == id;
      if (back) hv_attach(0);
      if (v->par) {
        /* its other CPUs leave their processors, the device lock let go
         * meanwhile (a slice of theirs may want it) */
        E(v)->par_shutdown(m->smp);
        int d = eng_lock_mark();
        eng_lock_back(0);
        i64 t0 = plat_now_ms();
        while (E(v)->par_aps(m->smp) && plat_now_ms() - t0 < 3000) __builtin_ia32_pause();
        while (eng_lock_mark() < d) lk(1);
        if (E(v)->par_aps(m->smp)) { hv_out("c4pc: hv: vm"); outn(id); hv_out("'s other CPUs did not stop: its memory kept\n"); hvt_say("halted", "its other CPUs did not stop in 3 s: its memory KEPT (never given back)"); v->par = 0; unclaim(id); continue; }
        v->par = 0;
      }
      unclaim(id);
      release(v);
      rebalance();
      /* 82, C4IX's restart (reboot; C4DOS's REBOOT, c4sh's reboot): it
       * starts again, unless VM 0 is shutting the machines down */
      if (v->status == 82 && !stopping) {
        hv_out("c4pc: hv: vm"); outn(id); hv_out(" "); hv_out(v->name); hv_out(" restarting\n");
        if (start(id) == 0 && back) hv_attach(id);
      }
      continue;
    }
    if (r == STOP_SLEEP && net_waiting(m)) v->nap_until = 0;
    else if (r == STOP_SLEEP) { v->nap_until = m->wall_base + m->nap_until; v->slept_at = plat_now_ms(); }
    else if (r == STOP_INPUT) { v->nap_until = now + 10; v->slept_at = plat_now_ms(); }
    slice_done(v);                      /* (a halted one keeps it: start() gives it back) */
  }
  return busy;
}
/* VM 0 has ended (C4IX shut down or restarted, however it was asked):
 * every guest still running is asked to shut down as its power button
 * asks (SIGTERM; a paused one resumed first, one that takes no SIGTERM
 * stopped), and pc.c runs them until they halt. How many were asked */
int hv_stop_all(void) {
  int n = 0;
  if (!ctl) return 0;
  stopping = 1;
  if (attached) hv_attach(0);
  for (int id = 1; id < HV_MAX; id++) {
    vm *v = &vms[id];
    if (v->state == S_PAUSE) resume(id);
    if (v->state != S_RUN) continue;
    if (v->kind == K_OR1K) v->stop_req = 1;
    else if (v->m->sigh[15]) v->m->pending_signal = 15; else { v->m->halted = 1; v->m->status = 0; }
    v->nap_until = 0;
    wake(v->cpu);
    n++;
  }
  return n;
}
/* how many guests run still; NAMES (if not 0) has their names, ", " between */
int hv_running(char *names, int len) {
  int n = 0, k = 0;
  for (int id = 1; id < HV_MAX; id++) {
    if (vms[id].state != S_RUN) continue;
    if (names && k < len - 40) {
      if (n) { names[k++] = ','; names[k++] = ' '; }
      for (const char *p = vms[id].name; *p && k < len - 8; p++) names[k++] = *p;
    }
    n++;
  }
  if (names) names[k] = 0;
  return n;
}
/* those that did not halt in time: stopped at once */
void hv_stop_rest(void) {
  for (int id = 1; id < HV_MAX; id++)
    if (vms[id].state == S_RUN && vms[id].kind == K_OR1K) { vms[id].stop_req = 1; vms[id].nap_until = 0; }
    else if (vms[id].state == S_RUN) { vms[id].m->halted = 1; vms[id].m->status = 0; }
  hv_run();
}

/* the soonest a napping guest wakes (ms, the real clock), or -1 */
i64 hv_next_wake(void) {
  i64 best = -1;
  for (int id = 1; id < HV_MAX; id++)
    if (vms[id].state == S_RUN && !vms[id].cpu && (best < 0 || vms[id].nap_until < best)) best = vms[id].nap_until;
  return best;
}
int hv_on(void) { return ctl != 0; }
