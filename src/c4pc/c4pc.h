/* c4pc.h -- the c4pc machine: libjs's engine (libjs/c4m.js, boot.js,
 * heap.js, printf.js and c4bb's sim/devices.js, arena.js, loader.js,
 * fpu.js) in C, for a PC with no operating system under it, and for
 * Linux, where the same engine runs as c4pc-host so that it can be held
 * against libjs on the same images (docs/c4pc.md).
 *
 * One CPU, no display or sound yet; an MMU when the platform fits one
 * (mmu.c), as libjs's --mmu does. Every address the guest sees is a byte
 * offset into one arena, as in libjs, or with the MMU on, user mode's
 * goes through the guest's page tables to one.
 *
 * The platform (pc/pc.c, or host.c on Linux) gives the engine a clock,
 * a console and somewhere to wait; the engine gives the platform a
 * machine to run (plat_*, below).
 */
#ifndef C4PC_H
#define C4PC_H

/* a spin lock's wait: x86's PAUSE; elsewhere (the Pi's ARMv6, which has no
 * YIELD) a compiler barrier */
#if defined(__i386__) || defined(__x86_64__)
#define cpu_relax() __builtin_ia32_pause()
#else
#define cpu_relax() __asm__ volatile("" ::: "memory")
#endif
#include <stdint.h>
#include <stddef.h>

typedef int64_t i64;
typedef uint32_t u32;
typedef int32_t i32;
typedef uint8_t u8;
typedef uint16_t u16;
typedef int16_t i16;

/* ---- the machine's word (docs/c4pc-64.md) ----
 * 32 bits, libjs's, as c4pc has always been; or built with C4PC_W64, 64
 * bits, native c4m's (c4m.c): the 64-bit C4IX's machine. A word is what
 * an int is to the guest: its registers, the stack's slots, an address.
 * The arena stays under 4 GB at either size, so an address inside it is a
 * u32 once it is known to be inside. Device registers stay where they
 * are and 32 bits wide: a word read of one is its value sign-extended, a
 * word store keeps the low 32 bits (dev.c, gui.c, snd.c). The MMU (mmu.c)
 * walks tables of words: 1,024 entries of 4 bytes, or 512 of 8. The games'
 * accelerators (games/) are the 32-bit machine's only, so far. */
#ifdef C4PC_W64
typedef int64_t word;
typedef uint64_t uword;
#define WB 8                           /* bytes */
#define WSH 3                          /* log2 WB */
#define WBITS 64
#define C4PC_HAS_MMU 1
#else
typedef int32_t word;
typedef uint32_t uword;
#define WB 4
#define WSH 2
#define WBITS 32
#define C4PC_HAS_MMU 1
#endif
/* ---- two words in one c4pc (plan-mixedword) ----
 * c4pcw64.elf's hypervisor runs 32-bit machines beside its 64-bit ones:
 * the engine's modules (engine, mmu, smp, par, accel, the crypto, the FPU,
 * PRTF, the debugger, the games) are built a second time at the 32-bit
 * word, C4PC_WSECOND, their names w32_... (pc/w32names.h, made from the
 * first copy's), and linked beside the first. The devices, the platform
 * and the hypervisor are one copy, every machine's: a machine is laid out
 * the same at either word (wfield, below), and what of it is its word's
 * the devices reach through its engine's table (struct engops, eng_of).
 * wfield: a word kept in struct machine, which hv.c and the devices read
 * at either word -- the word itself, but 8 bytes in the second copy, as
 * the first's; the CPU-local window stays words, padded to the first's */
#ifdef C4PC_WSECOND
typedef int64_t wfield;
#else
typedef word wfield;
#endif
/* a user address where the MMU's tables may be the 64-bit kind (plan-bigva
 * B2): 64 bits in both of c4pcw64.elf's copies, so that the engines' table
 * (struct engops) is one type for both; a 32-bit-only build's is its word */
#if WB == 8 || defined(C4PC_WSECOND)
typedef uint64_t uva;
#else
typedef uint32_t uva;
#endif
/* a word's bytes, low first, at p */
static inline word word_le(const uint8_t *p) {
  uword v = 0;
  for (int k = 0; k < WB; k++) v |= (uword)p[k] << (8 * k);
  return (word)v;
}

/* ---- opcodes (c4m.js OP) ---- */
enum {
  OP_LEA, OP_IMM, OP_JMP, OP_JSR, OP_BZ, OP_BNZ, OP_ENT, OP_ADJ,
  OP_LEV, OP_LI, OP_LC, OP_SI, OP_SC, OP_PSH,
  OP_OR, OP_XOR, OP_AND, OP_EQ, OP_NE, OP_LT, OP_GT, OP_LE, OP_GE,
  OP_SHL, OP_SHR, OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_MOD,
  OP_OPEN, OP_READ, OP_CLOS, OP_PRTF, OP_MALC, OP_FREE, OP_MSET, OP_MCMP, OP_EXIT,
  OP_PUTC, OP_PUTS, OP_RALC, OP_MCPY, OP_STRC, OP_ITH, OP__OPC, OP__BLT, OP__TRP, OP_OPCD,
  OP__JMP, OP__ADJ, OP_C4CF, OP_C4CY, OP_TIME, OP_SIGH, OP_SIGI, OP_USLP, OP_INFO, OP_OPSL,
  OP_C4IV, OP_FLT, OP_JSRI, OP_JSRS, OP_JMPA, OP_TLEV, OP_DBG,
  OP_CPUI, OP_CPUN, OP_CPUS, OP_CPUH, OP_CAS, OP_XCHG, OP_FADD, OP_CWAI, OP_CWAK, OP_IPI,
  OP_LXI, OP_SXI, OP_TRAW,
  OP_LDL, OP_LDG, OP_PSHL, OP_PSHG, OP_LEAP, OP_IMMP, OP_LIP, OP_ADDL, OP_STL, OP_POPA, OP_FPU,
  OP_LH, OP_LHU, OP_SH, OP_LSR, OP_LCU,
  OP_LW, OP_LWU, OP_SW, OP_SXW,      /* 4-byte access (docs/c4-32bit-access.md) */
  INS_SIZE
};
extern const char OPNAMES[];   /* 5 bytes an opcode, the ROM at 0x200 */

/* ---- the memory map (arena.js) ---- */
#define TLEV_ADDR     0x10
#define CPU_HALT_ADDR 0x18
#define DEV_BASE      0x100
#define DEV_END       0x200
#define OPNAMES_ROM   0x200
#define MEM_BASE      0x1000
#define ARGS_RESERVE  4096
#define NULL_GUARD_OP 0x4c554e00

/* ---- why run() stopped (c4m.js STOP). PARK and CPUHALT are SMP's
 * (smp.c): one CPU waits on a word, or has stopped; SWITCH is the MMU's: the mode changed, and with it
 * the loop to run (mmu.c run). A host that sees it runs on. ---- */
enum { STOP_BUDGET, STOP_HALT, STOP_INPUT, STOP_SLEEP, STOP_PARK, STOP_CPUHALT, STOP_SWITCH,
       STOP_DEBUG /* the debugger's (dbg.c): a breakpoint, before the instruction at pc */ };

enum { TRAP_ILLOP, TRAP_HARD_IRQ, TRAP_SOFT_IRQ, TRAP_SIGNAL, TRAP_SEGV, TRAP_OPV, TRAP_PM, TRAP_DEBUG };

/* ---- capability bits (c4m.js, devices.js) ---- */
#define C4I_C4M   0x2
#define C4I_C4MJS 0x8
#define C4I_HRT   0x10
#define C4I_SIG   0x20
#define C4I_FLT   0x40
#define C4I_PROT  0x80
#define C4I_TRAPH 0x400
#define C4I_PIT   0x800
#define C4I_MBOX  0x2000
#define C4I_FPU   0x10000
#define C4I_DRV   0x40000
#define C4I_MMU   0x80000
#define C4I_ACCEL 0x100000
#define C4I_GUI   0x4000
#define C4I_SND   0x8000
/* the accelerators' numbers (libjs/accel.js, accel.c) */
#define ACC_BASE 0x1000
#define ACC_END  0x2000

/* ---- the block devices: the machine's disks as sectors, a window at
 * 0x540 the kernel's alone (dev.c; docs/c4ix-ext2.md 1) ---- */
#define BLK_BASE 0x540
#define BLK_END  0x560
/* ---- the hypervisor's machine manager (pc/hv.c), with --hv: a window
 * every machine has, user mode's where its IOPM allows the devices ---- */
#define HV_BASE  0x560
#define HV_END   0x580
#define C4I_BLK  0x200000
#define C4I_HV   0x400000                /* the hypervisor's control machine, VM 0 (pc/hv.c, --hv) */
#define C4I_HVG  0x800000                /* a guest of the hypervisor's (its window, to detach) */
/* ---- the network card (net.c, docs/c4pc-network.md): a window the
 * kernel's alone, where the machine is plugged into the hypervisor's switch ---- */
#define NET_BASE 0x580
#define NET_END  0x5a0
#define C4I_NET  0x1000000
/* ---- the world's clock and random numbers (dev.c world_rd; libjs/world.js,
 * docs/c4ix-tls.md): the date and the host's random numbers, a window the
 * kernel's alone, on every machine ---- */
#define WORLD_BASE 0x5a0
#define WORLD_END  0x5c0
#define C4I_WORLD  0x2000000
/* the console is a terminal someone types at (m->tty: c4pc-host -i, the
 * PC's keyboard and COM1): each key typed echoed while cooked, the output
 * out as it comes. Not a scripted run, nor a hypervisor's guest (libjs/c4m.js) */
#define C4I_TTY    0x4000000
/* the PC's processor has long mode (CPUID 80000001h EDX bit 29): it can
 * run c4pc64 and c4pcw64, the x86-64 entries (plat_longmode). The
 * installer offers those entries only where it is set (c4si.c) */
#define C4I_LM     0x8000000
/* WHOST: the program that is the machine, its kind in bits 24-31
 * (version.h WHOST_*) and its version a byte each below (C4PC_WHOST) */
enum { WALL_S = 0x5a0, WALL_MS = 0x5a4, WRANDOM = 0x5a8, WCAPS = 0x5ac, WHOST = 0x5b0 };
enum { WC_CLOCK = 1, WC_RANDOM = 2, WC_STRONG = 4 };
struct machine;
i32 world_rd(struct machine *m, u32 r);
/* --as-libjs: WHOST reads libjs's, so that C4IX's boot says (libjs) and a
 * session is libjs's byte for byte and in its cycles (the tests that hold
 * one to the other: test-c4pc.sh, test-c4pc-mmu.sh, test-c4pc64.sh) */
extern int world_as_libjs;
struct netport; struct machine;
void net_attach(struct machine *m, int id, const char *name);
void net_detach(struct machine *m);
int net_waiting(struct machine *m);
/* ... a port for a machine that is no c4 machine (pc/hvor1k.c) */
struct netport *net_attach_id(int id, const char *name, u8 *mac);
void net_detach_port(struct netport *p);
int net_port_waiting(struct netport *p);
void net_port_send(struct netport *p, const u8 *f, u32 len);
u32 net_port_recv(struct netport *p, u8 *buf, u32 max);
void net_port_counts(struct netport *p, unsigned long long *c);
u32 net_port_ip(struct netport *p);
void net_counts(struct machine *m, unsigned long long *c);
i32 net_rd(struct machine *m, u32 a);
void net_wr(struct machine *m, u32 a, i32 v);
extern void (*net_kick_fn)(int id);
/* the switch's way out (c4pc-host --net): frames for outside, and from it */
extern void (*net_uplink_fn)(const u8 *f, u32 len);
extern unsigned long long net_up_counts[4];
void net_inject(const u8 *f, u32 len);
/* the LAN (bridged machines, vm net): the PC's card (pc.c), frames from it
 * and from the router's outside; a machine's segment, and INFO's lines */
extern void (*net_card_fn)(const u8 *f, u32 len);
extern const u8 *net_card_mac;
extern void (*net_promisc_fn)(int on);
extern unsigned long long net_lan_counts[3];
/* the PC's card looked at from any processor (pc.c: e1000_poll, at most
 * one at a time), as a machine's card is read or sends; its counts, a
 * line of C_NETINFO's ("card e1000 rx R ..."; e1000_info) */
extern int (*net_card_poll_fn)(void);
extern int (*net_card_info_fn)(char *s, int max);
void net_lan_in(const u8 *f, u32 len);
void net_lan_from_router(const u8 *f, u32 len);
int net_set_mode(int id, int seg, u32 ip, int bits, u32 gw, u32 dns, const char *name);
void net_dhcp_changed(int owner, int first);
/* DHCP's client for the LAN's addresses (dhcp.c): the router's (-1) and
 * each bridged machine's, a lease a MAC */
extern void (*dhcp_out_fn)(const u8 *f, u32 len);
extern void (*dhcp_changed_fn)(int owner, int first);
extern void (*dhcp_log_fn)(const char *s);
void dhcp_start(int owner, const u8 *mac, const char *name);
void dhcp_stop(int owner);
void dhcp_rename(int owner, const char *name);
int dhcp_get(int owner, u32 *ip, u32 *mask, u32 *gw, u32 *dns, u32 *mtu, u32 *secs);
int dhcp_in(const u8 *f, u32 len);
void dhcp_tick(i64 now_ms);
void router_lease(void);
void net_forget(int id);
void net_rename(int id, const char *name);
int net_port_info(int id, char *s, int max);
/* the networks (docs/c4pc-network.md, "Networks"): segments with names --
 * 0 nat (10.4.0.0/24), 1 lan (bridged), 2-7 the user's NAT ones */
enum { NNET = 8, NET_NONE = 255 };
int net_def(int idx, const char *name, u32 base, int bits, int outside);
int net_undef(int idx);
int net_info_all(char *s, int max);
int net_port_addr(int id, u32 *ip, int *seg);
/* the router (nat.c, docs/c4pc-network.md N4): the machines' way out
 * through the PC's own card, each NAT network's gateway (10.4.0.254 on nat) */
extern int router_on;
extern const u8 router_mac[6];
extern void (*router_log)(const char *s);
void router_start(const u8 *mac, void (*out)(const u8 *f, u32 len), u32 ip, int bits, u32 gw, u32 dns);
void router_outside(const u8 *f, u32 len);
void router_inside(int seg, const u8 *f, u32 len);
void router_tick(i64 now_ms);
int router_route(int seg, u32 *w);
int router_forward(int proto, int oport, int seg, u32 ip, int port, int del);
int router_info(char *s, int max);
void router_net(int seg, int used, u32 base, int bits, u32 gw, int outside);
void router_net_counts(int seg, unsigned long long *c);
void net_from_router(int seg, const u8 *f, u32 len);
/* the PC's own card (pc/e1000.c, pc/tulip.c) */
const char *e1000_init(void);
int e1000_send(const u8 *f, u32 len);
int e1000_poll(void (*fn)(const u8 *f, u32 len));
int e1000_waiting(void);
int e1000_link(void);
void e1000_promisc(int on);
extern u8 e1000_mac[6];
extern const char *e1000_why;
/* (each card's counts:) frames in, out; bytes in, out; sends dropped (the
 * ring full); frames the card missed (MPC, CSR8) and overruns seen; polls that found every
 * buffer full; frames with errors; rings found stopped, receiving and
 * sending; the card's resets for them (e1000_watch) */
enum { CARD_RX, CARD_TX, CARD_RXB, CARD_TXB, CARD_TXFULL, CARD_MISSED, CARD_OVERRUN, CARD_RXFULL,
       CARD_RXBAD, CARD_RXSTUCK, CARD_TXSTUCK, CARD_RESETS, CARD_NCOUNTS };
extern unsigned long long e1000_counts[CARD_NCOUNTS];
extern const char *e1000_reason;
int e1000_watch(i64 now);
int e1000_info(char *s, int max);
int e1000_on_card(void);
/* the PC's card, whichever it is (pc.c tries e1000_card, then tulip_card):
 * its name for the console and C_NETINFO's card line, and what pc.c and
 * hv.c use of it. netcard is the one found, 0 none */
struct netcard {
  const char *name;
  const char *(*init)(void);            /* its description, 0 not there (*why says why) */
  void (*stop)(void);
  int (*send)(const u8 *f, u32 len);
  int (*poll)(void (*fn)(const u8 *f, u32 len));
  int (*waiting)(void);
  void (*promisc)(int on);
  int (*watch)(i64 now);                /* 1: reset (*reason says why) */
  int (*info)(char *s, int max);
  u8 *mac;
  unsigned long long *counts;           /* CARD_NCOUNTS */
  const char **reason, **why;
};
extern const struct netcard e1000_card, tulip_card, netvsc_card;   /* netvsc: Hyper-V's synthetic one (pc/netvsc.c, W9) */
extern const struct netcard *netcard;
/* the counts as C_NETINFO's card line says them: "card NAME rx R tx T ..." */
static inline int card_info_line(const char *name, const unsigned long long *c, char *s, int max) {
  static const char *names[CARD_NCOUNTS] = { "rx", "tx", "rxbytes", "txbytes", "txfull", "missed", "overruns", "ringfull", "rxbad", "rxstuck", "txstuck", "resets" };
  int k = 0;
  if (max < 400) return 0;
  for (const char *t = "card "; *t; ) s[k++] = *t++;
  for (const char *t = name; *t; ) s[k++] = *t++;
  for (int j = 0; j < CARD_NCOUNTS; j++) {
    s[k++] = ' ';
    for (const char *t = names[j]; *t; ) s[k++] = *t++;
    s[k++] = ' ';
    char b[24]; int m = 0;
    unsigned long long v = c[j];
    do b[m++] = (char)('0' + v % 10); while (v /= 10);
    while (m) s[k++] = b[--m];
  }
  s[k++] = '\n'; s[k] = 0;
  return k;
}
/* the platform's devices, looked at while CPU 0 waits in par.c (pc.c: the card) */
extern void (*par_poll_fn)(void);
typedef struct blkdev {
  u32 sectors; int flags;              /* 512-byte sectors; 1 read-only, 2 removable */
  /* n sectors at lba to or from buf: 0, or -1 */
  int (*rw)(struct blkdev *, int write, u32 lba, u32 n, u8 *buf);
  int (*flush)(struct blkdev *);
  /* a command that does not wait (dev.c's queue): started, 0, or -1 where
   * it cannot be (rw does it then); and the one started looked at: 0 while
   * it runs (WAIT: until it does not), 1 done, -1 failed, a read's sectors
   * in its buf once it is done. 0 for a device that has none */
  int (*start)(struct blkdev *, int write, u32 lba, u32 n, u8 *buf);
  int (*poll)(struct blkdev *, int wait);
  void *ctx;
  char what[48];                       /* for the console */
  u32 most;                            /* the sectors one start takes at most (dev.c's merged writes); 0: BLK_MAX_RUN */
  unsigned long long rd, wr;           /* bytes read and written by a machine's BLK commands (INFO's blkN) */
  unsigned long long io_rd, io_wr;     /* ... by the PC's own driver (ata.c: HOST's diskioN) */
  /* several commands at once (NCQ, ahci.c): up to DEPTH in flight, each
   * by its tag (0 to depth - 1): qstart as start, and qpoll the tags it
   * finds done (WAIT: until one is), FAILED those of them that failed, a
   * read's sectors in its buf. depth 0 or 1: start and poll alone */
  u32 depth;
  int (*qstart)(struct blkdev *, int tag, int write, u32 lba, u32 n, u8 *buf);
  u32 (*qpoll)(struct blkdev *, int wait, u32 *failed);
  /* N sectors at LBA no longer needed (plan-trim: a guest's freed blocks,
   * dev.c's BLK_CMD 4; a virtio-blk disk's VIRTIO_BLK_T_DISCARD): 0 done,
   * or nothing done (a discard is advice: what it covers may still read
   * as before), -1 failed. Called with the disks' lock held, every queued
   * command finished first (blk_take), and never waiting on another
   * machine. 0: the device has none (BLK_FLAGS without BLK_F_DISCARD).
   * Last, so that nothing a driver sets moves */
  int (*discard)(struct blkdev *, u32 lba, u32 n);
  /* a flush that may say "not yet" (plan-spflush fix 4: dev.c's BLK_CMD
   * 11): 0 done, 1 not yet -- what it was told is not all on its disks, and
   * the kernel asks again -- or -1 failed. Never waits on another machine.
   * 0: the device has none (BLK_FLAGS without BLK_F_FLUSHWAIT; BLK_CMD 3 is
   * its flush). Set by hv.c's sparse images, whose writes into holes VM 0
   * makes room for at its own pace */
  int (*flush_try)(struct blkdev *);
} blkdev;

/* ---- the MMU's registers, a window at 0x500 (mmu.c, libjs/mmu.js) ---- */
#define MMU_BASE  0x500
#define MMU_END   0x540
/* ... and its second window, after the world's: MMU_DIRPAGES, MMU_LEVELS,
 * MMU_VTOP, MMU_ASID (mmu.c) */
#define MMU2_BASE 0x5c0
#define MMU2_END  0x5e0
/* a C4IX page table entry's bits the host looks at (src/c4bb/sim/arena.js) */
#define PTE_PIN   0x200
#define PTE_SWAP  0x400
#define PTE_ALIAS 0x100   /* ... a fork's: the running task's directory (tdir) has its frame */
/* ... and a page out's swap slot, its bits from 12: 20 of them in a 4-byte
 * entry, 40 in an 8-byte one (plan-bigva B2) */
#if WB == 8
#define PTE_SLOT_MASK ((uint64_t)0xffffffffffULL)
#else
#define PTE_SLOT_MASK 0xfffffu
#endif

/* ---- a file's bytes: shared by the drive that holds it and every fd
 * open on it, freed when the last lets go (a file the ramdisk brought
 * is never freed: refs < 0) ---- */
/* A file's bytes. One of the boot disk's compressed files (drive.c, a
 * member NAME.c4pcz) has Z, its gzip member where the archive is, and
 * BYTES only once it is first read (blob_ready); USED orders them for
 * letting go, ZSLOT is its place among them. */
typedef struct blob { int refs; u32 len; u8 *bytes; const u8 *z; u32 zlen; u32 used; int zslot; } blob;
int blob_ready(blob *b);           /* its bytes there to read: 1, or 0 (no memory, or not inflating) */
int gz_size(const u8 *z, u32 n, u32 *size);
int gz_inflate(const u8 *z, u32 n, u8 *out, u32 len);
blob *blob_new(u32 len);           /* bytes zeroed */
blob *blob_static(u8 *bytes, u32 len);
void blob_ref(blob *b);
void blob_unref(blob *b);

/* ---- a drive: files by '/'-joined path from its root ---- */
typedef struct drive {
  struct smap *files;              /* name -> blob */
  int writable;
  char **dirs; int ndirs;          /* the search list (DISK_DIRS) */
  void (*sink)(struct drive *, const char *name, blob *);   /* a file written, or 0 */
  void (*remove)(struct drive *, const char *name);
  void *ctx;                       /* the platform's */
  /* a drive whose files are elsewhere (pc/cdrom.c), asked for by name
   * rather than kept in files (dev.c): a file made when it is asked for
   * (a listing, .c4pc-drive), or a file's size and where it is, which is
   * read a range at a time; and the tray, opened, and the disc, looked
   * at again (DISK_EJECT, DISK_RESCAN) */
  blob *(*fetch)(struct drive *, const char *name);
  int (*find)(struct drive *, const char *name, u32 *size, u32 *where);
  u32 (*pread)(struct drive *, u32 where, u32 pos, u8 *buf, u32 n);
  void (*eject)(struct drive *);
  void (*rescan)(struct drive *);
  /* what N:.c4pc-drive says of a drive of files: what it is, its KB in
   * all and free (0: not known) */
  const char *kind; u32 size_kb, used_kb, free_kb;
} drive;

/* string -> pointer, in insertion order of nothing (lookups only) */
typedef struct smap smap;
smap *smap_new(void);
void *smap_get(smap *m, const char *k);
void smap_set(smap *m, const char *k, void *v);   /* v replaces; the old one is the caller's */
void *smap_del(smap *m, const char *k);           /* the old value, or 0 */
int smap_next(smap *m, u32 *i, const char **k, void **v);   /* from *I on (0 first): 1 a key, 0 no more */

/* u32 -> pointer */
typedef struct imap imap;
imap *imap_new(void);
void *imap_get(imap *m, u32 k);
void imap_set(imap *m, u32 k, void *v);
void *imap_del(imap *m, u32 k);
void imap_clear(imap *m, void (*f)(void *));
void imap_free(imap *m, void (*f)(void *));   /* cleared, and the map itself freed */
u32 imap_count(imap *m);                         /* the entries it holds */

/* ---- the heap (heap.js) ---- */
typedef struct heap heap;
heap *heap_new(void);
void heap_reset(heap *h, u32 base, u32 end);
u32 heap_alloc(heap *h, i32 n);
void heap_free(heap *h, u32 p);
u32 heap_realloc(heap *h, u8 *mem, u32 p, i32 n);
void heap_set_high(heap *h, int on);
void heap_set_locked(heap *h, int on); /* every CPU's at once (par.c): under a lock */
u32 heap_largest(heap *h);
i32 heap_release(heap *h, i32 g);
i32 heap_used(heap *h), heap_peak(heap *h), heap_gen(heap *h), heap_released(heap *h);
void heap_set_gen(heap *h, i32 g);
u32 heap_base(heap *h), heap_end(heap *h);

/* ---- the machine ---- */
typedef struct fdent fdent;
typedef struct machine machine;
typedef struct gui gui;

/* ---- the MMU (mmu.c: libjs/mmu.js's Mmu) ---- */
typedef struct mmu {
  machine *m;
  /* translations by virtual page: read, write, fetch -- the physical
   * page or -1 -- and nx, known not runnable; log, the pages filled */
  i32 *rd, *wr, *ex; u8 *nx; i32 *log; u32 nlog;
  i32 cwins[12]; int ncwins;           /* lo, len, off of each code window kept */
  i32 misses, faults;
  int on, general;
  /* words, laid out as the first copy lays them out in the second copy too
   * (wfield): c4pcw64.elf's 32-bit engine runs a 32-bit task on the 64-bit
   * engine's MMU (plan-compat32) */
  wfield ptbr, ksp, iopm, faddr, finfo, fpc;
  wfield s_lo, s_len, s_off, c_lo, c_len, c_off;   /* the stack and code windows */
  wfield pte_at;                       /* probe's: the word the entry was read from */
  wfield fpu_v;
  /* a block opcode a fault stopped part way (block) */
  struct { int has; wfield op, pc, sp, ptbr, d, s, n, k; } part;
  void *jb;                            /* where a fault goes (a c4_jmp_buf), or 0 */
  /* 32-bit tasks on the 64-bit word (plan-compat32; last, so that nothing
   * above moves): w32, the running task's words are 4 bytes (MMU_WMODE),
   * so user mode is the 32-bit engine's loop (mmu_run); pte64 and levels,
   * the shape of the tables that loop walks -- the 64-bit kernel's 8-byte
   * entries, two levels -- where its own are the 32-bit machine's; limit,
   * the pages the arrays above cache (each copy's LIMIT); ktrap, the
   * engine whose frame the kernel reads: a trap from the 32-bit loop is the
   * 64-bit engine's (engine.c trap) */
#if WB == 8 || defined(C4PC_WSECOND)
  int w32, pte64, levels; u32 limit;
  int (*ktrap)(machine *m, int64_t type, int64_t param, int64_t handler);
  /* the 64-bit tables' directory is two pages, 1,024 entries, and the two
   * levels reach 2 GB (MMU_DIRPAGES 2, C4IX's mmu_dir2); 0 at reset: one
   * page, 1 GB, as every kernel before it */
  int dir2;
  /* plan-bigva B2 (64-bit tables only; c4pcw64.elf's 32-bit copy walks
   * them too): levels, 2 or 3 (MMU_LEVELS; above); vtop, the end of user
   * addresses with three, 0 for their reach, 512 GB (MMU_VTOP). Pages past
   * the arrays (limit) are cached in stlb, a 4-way table of STLB_SETS sets
   * made on first use, its entries tagged by a generation of the space's
   * ASID (MMU_ASID): asid the running one, agen each ASID's generation,
   * cgen asid's own now, gen the last handed out, floor the last flush of
   * them all (an entry is good when its gen is cgen and cgen is past
   * floor). tagged: the kernel has written MMU_ASID since the reset, so a
   * PTBR write leaves stlb alone; until then it flushes it, as the arrays */
  uint64_t vtop;
  struct stlb_e { u32 vpn, gen; i32 frame; u32 rights; } *stlb;
  u32 *agen; u32 asid, cgen, gen, floor; int tagged;
#endif
} mmu;

struct machine {
  /* the arena: size is the machine's memory, as asked (-m); it is held in
   * a power of two, and wmask makes every word index one inside that
   * (libjs's typed arrays read 0 past the end instead) */
  u8 *u8; word *w; u32 size, wmask, stack_top;
  /* registers */
  wfield pc, sp, bp, a, mode;
  i64 cycle, skipped;
  wfield trap_handler, cycle_interval, cycle_handler, trap_pc, trap_restores_interval;
  int b_fired; i64 b_next_irq;
  wfield sigh[64];                 /* signal handlers, 0..63 */
  wfield pending_signal;
  i64 missed_traps;
  wfield tt, tp, hnd, jmode, jinterval;
  i32 irq_hold;
  int no_fpu;
  /* the accelerators' loader (INFO's C4I_ACCEL; --no-accel) and the OS
   * modules' switch (--no-osaccel, ACC_OS): accel.c */
  int accel, osaccel;
  /* INFO as native c4m's, no devices announced (c4pc-host --c4m) */
  int c4m_info;
  /* INFO's C4I_TTY: the console is a terminal someone types at (CPU 0's, m->dv) */
  int tty;
  /* the display, when one is fitted (gui.c): the registers at 0x400-0x47F */
  gui *gui;
  /* the sound card, when one is fitted (snd.c): the registers at 0x480-0x4FF */
  struct snd *snd;
  i32 fpu_v;
  i32 rom_stores;
  heap *heap;
  /* symbols for STRC: code address and name, sorted */
  struct sym { u32 addr; char *name; } *syms; int nsyms;

  /* ---- the devices (devices.js Devices) ---- */
  int halted; i32 status;
  int rom_reported;
  i32 heap_base_reg, heap_end_reg;
  u32 img_code, img_data, img_bss, img_end;
  u32 stack_base, stack_top_reg; int stack_guard;
  /* the keyboard: bytes waiting, and end of input */
  u8 *rx; u32 rx_head, rx_tail, rx_cap;
  int rx_eof, rx_starved, raw_kbd;
  i64 sleep_ms; i64 nap_ms;
  /* wall: TIME is the real clock, ms since wall_base (plat_now_ms), and a
   * nap ends at nap_until on it (pc.c, at the keyboard); else TIME is
   * cycles / MHz plus what was slept, the same every run */
  int wall; i64 wall_base, nap_until;
  u32 cycles_per_ms;
  i64 t0;
  /* the debugger's pauses (dbg.c), left out of the real-time clocks:
   * their ms summed, and when the one now on began (pausing); read
   * under pause_seq, odd while they change (dev.c) */
  i64 paused_ms, pause_at; int pausing; u32 pause_seq;
  i32 pit_ms, pit_armed; i64 pit_next;
  i32 mbox_irq;
  /* drives */
  drive **drives; int ndrives; int drive;
  /* fds */
  imap *fds; i32 next_fd;
  i32 disk_flags, disk_fd, disk_addr, disk_result, opname_result;
  i32 uart_tx_addr, uart_tx_result;
  i64 uart_activity, disk_activity;
  /* the console tap */
  int tap_on; u8 *tap_buf; u32 tap_len, tap_cap; i64 tap_dropped; i32 tap_addr, tap_result;
  u8 *tap_in; u32 tap_in_len, tap_in_pos; int tap_in_on;
  /* swap */
  imap *swap_pages; u32 swap_slots; u32 swap_addr; i32 swap_result;
  unsigned long long swap_rd, swap_wr;  /* bytes to and from its swap device (INFO's last blkN, "swap") */
  /* swap on a disk's partition (dev_swap_disk): its device, first sector,
   * and a bit a slot for those written there since the boot's reset */
  blkdev *swap_dev; u32 swap_lba; u32 *swap_on;
  volatile int swap_lk;                /* the swap's pages, which every CPU reaches (par.c) */
  /* the block devices (BLK_*): fitted, selected, the next command's */
  blkdev *blk[8]; int nblk, blk_sel;
  u32 blk_lba, blk_nsect, blk_addr; i32 blk_result;
  struct bq *bq;                       /* its commands that do not wait (dev.c, BLK_CMD 0x100 on), or 0 */
  int reset_requested;
  /* the console sink */
  void (*on_byte)(machine *, int b);
  /* the hypervisor's window (pc/hv.c, HV_BASE), where c4pc runs --hv:
   * its registers' reader and writer, and this machine's id (0 VM 0) */
  i32 (*hv_rd)(machine *, u32); void (*hv_wr)(machine *, u32, i32); int hv_id;
  struct netport *net;                 /* its network card's port on the switch (net.c), or 0 */
  /* the MMU when one is fitted (mmu_new); vm while the user loop runs,
   * which makes the loads and stores translate. The user window (c4m.js
   * kpa): where user addresses start, 0 for none, and udir the kernel's
   * map of them; tdir the running task's own directory, which has the
   * page where the kernel's map marks one PTE_ALIAS (kernel_phys). dma_ctx: the user task's MMU while its load or store is
   * at a device, which checks the addresses it is given (arena.js dmaCtx) */
  mmu *mmu; int vm; u32 uwin, udir, tdir; mmu *dma_ctx;

  /* ---- several CPUs (smp.c: libjs/smp.js, par.js) ----
   * Every CPU is a machine of its own over the same arena, heap and
   * devices, as libjs's are Machines over one Devices: dv is the machine
   * whose device fields (halted to on_byte above, the symbols) are the
   * machine's -- CPU 0's, and a lone CPU's own. Everything else here is
   * the CPU's: its registers, trap state, MMU. */
  machine *dv;
  struct smp *smp;
  int cpu_id, cpu_state;               /* CPU_OFF ... (smp.c) */
  int acc_k;                           /* the accelerators' hold and scratch: the PC processor's it runs on (accel.h) */
#ifndef C4PC_WSECOND
  word local[64];                      /* the CPU-local window, 64 words from 0x800 */
#else
  word local[64] __attribute__((aligned(8)));   /* (where the first copy's 8-byte words have it, */
  word local_pad[64];                  /* and as long) */
#endif
  volatile int ipi_pending;
  int ipi_at_trap;                     /* for tests: an IPI only as a trap enters its handler */
  wfield wait_addr, wait_val; i32 cpu_status;
  i64 wake_at;
  /* the parallel engine's (par.c): a CPU other than 0, which asks CPU 0
   * for the devices and takes none of their interrupts; and serving,
   * while CPU 0 runs its request on this machine */
  int par_ap, serving;
  /* the debugger (dbg.c), while one is attached: its state, its
   * breakpoints' page table (a byte a 4 KB page), and the pc this CPU
   * runs once without looking (the breakpoint it stopped at). Last, so
   * that no field the loops use moves */
  struct dbgst *dbgp; const u8 *dbg_bpk, *dbg_bpu; wfield dbg_skip; int dbg_skip_on;
  /* its watchpoints (plan D5): the page tables of the pages watched for
   * writes and for reads while there are any (else 0: the slow paths'
   * one test), the same always (the debug loops'), a byte that says an
   * access or a catch waits for the next look, what is writing now if not
   * an instruction (DBG_HOW_*), and the branch ring (DBG_RING words) */
  const u8 *dbg_wpw, *dbg_wpr, *dbg_wtw, *dbg_wtr;
  volatile u8 dbg_wst;
  int dbg_how; wfield dbg_howarg;
  word *dbg_ring;
  /* wmask for 4-byte words: what the 32-bit engine indexes the arena by.
   * The same as wmask on a 32-bit machine; on a 64-bit one twice its words
   * and one, so that c4pcw64.elf's 32-bit engine reaches all of a 64-bit
   * machine's arena when it runs a 32-bit task there (plan-compat32). Last,
   * as the debugger's are, so that nothing above moves. Only where there
   * are two words (the 32-bit machine's own builds have it not) */
#if WB == 8 || defined(C4PC_WSECOND)
  u32 wmask4;
#endif
};

/* the swap's lock: its pages, and its registers, are every CPU's own to
 * use on the parallel engine (C4IX holds a lock of its own around a
 * command, src/c4ix/mmu.c mmu_sop) */
static inline void swap_lock(machine *m) {
  while (__atomic_exchange_n(&m->dv->swap_lk, 1, __ATOMIC_ACQUIRE))
    while (__atomic_load_n(&m->dv->swap_lk, __ATOMIC_RELAXED)) cpu_relax();
}
static inline void swap_unlock(machine *m) { __atomic_store_n(&m->dv->swap_lk, 0, __ATOMIC_RELEASE); }

/* ---- several CPUs (smp.c) ---- */
#define C4I_SMP 0x100
#define C4I_PAR 0x20000                  /* libjs's: the CPUs run at once, a thread each */
#define LOCAL_BASE 0x800
#define LOCAL_END  (0x800 + 64 * WB)       /* 0x900, or at 64 bits 0xA00 */
enum { CPU_OFF, CPU_RUN, CPU_WAIT, CPU_SLEEP, CPU_HALT };
typedef struct smp {
  int n; i32 quantum;
  machine **cpu;                       /* cpu[0] is the boot CPU, the hosts' */
  i64 cycle;                           /* the machine's time: the round robin's (smp.js) */
  int running;
  struct par *par;                     /* the parallel engine (par.c), or 0: simulated */
  volatile i32 time_ms;                /* par: the machine's time as CPU 0 last published it */
  /* a round the debugger stopped (dbg.c), to go on with: its CPU, where
   * that CPU's quantum began, and the round's sums so far (smp_run) */
  int kept, kept_k, kept_ran, kept_waiting, kept_inputs, kept_sleepers, kept_sleep;
  i64 kept_most, kept_before;
} smp;
typedef struct par par;
/* n CPUs on m0's machine, a quantum of instructions each in turn */
smp *smp_new(machine *m0, int n, i32 quantum);
int smp_run(smp *s, i64 max_cycles);
int smp_op(machine *m, word op);        /* CPUI ... IPI, on the CPU that runs it */
int smp_atomic(machine *m, word op);    /* CAS, XCHG, FADD: with CPUs or without */
i64 machine_clock(machine *m);         /* the machine's cycles: the round robin's with CPUs */
void smp_cpu_reset(machine *m);        /* as at power-on, and when a CPU is started */
/* the parallel engine (par.c): the CPUs other than 0 on the host's own,
 * how many the machine then has */
int par_start(smp *s);
int par_start_on(smp *s, const int *procs);   /* CPU k on processor procs[k] (hv.c's guests) */
int par_aps(smp *s);                          /* CPUs past 0 still in their loops */
void par_pause(smp *s, int on);
void par_wait0(smp *s, int ms);
int par_ap_take(int pk);                       /* a pool processor runs the guest CPU it was given */
int par_run0(smp *s, i64 max_cycles);
int par_op(machine *m, word op);
int par_sys(machine *m, word op);       /* a STOP, or -1 for sys's own way */
word par_rd32(machine *m, u32 a);
void par_wr(machine *m, u32 a, i32 v, int w8);
void par_emit(machine *m, const u8 *b, u32 n);
i64 par_clock(smp *s);
/* after CPU 0's run stopped with r: 0 carry on, 1 run again, 2 over (*status) */
int par_after(smp *s, int r, i32 *status);
void par_shutdown(smp *s);
void par_idle0(smp *s);
i32 snd_ahead(struct snd *s, const u32 *qa, const i32 *qv, u32 h, u32 t, u32 mask);   /* AHEAD from another CPU, with its posted writes (par.c) */
void par_stats(smp *s, char *buf, u32 len);   /* -s: a line on the other CPUs' requests and waits */                /* CPU 0 with nothing to do: until a request or an interrupt */
/* what the platform gives the parallel engine: CPU k started on fn(k)
 * (0 if it cannot be); a wait on CPU k until *kick is not seen, or ms
 * pass (ms < 0: no limit); and a kick, which adds one and ends a wait */
int plat_cpus(void);
int plat_cpu_start(int k, void (*fn)(int));
void plat_wait(int k, volatile int *kick, int seen, int ms);
void plat_kick(int k, volatile int *kick);

machine *machine_new(u32 arena_bytes, drive **drives, int ndrives, double mhz);
extern int mmu_all_memory;          /* --all-memory: a 64-bit machine keeps memory past 768 MB, with no window (mmu.c) */
extern int mmu_dma_transit;         /* --dma-transit N: every Nth device check of a task's memory refused, as if its page moved (mmu.c) */
extern u32 mmu_dma_refused;         /* ... how many were */
/* the image, its arguments: the trampoline set up, the heap laid out (boot.js) */
int machine_boot(machine *m, const u8 *image, u32 len, int argc, char **argv);
int machine_run(machine *m, i64 max_cycles);
/* how fast the interpreter runs here: c4 instructions a millisecond,
 * timed for ms milliseconds on a loop of a scratch machine with an arena
 * of bytes (c4pc -hz auto) */
u32 machine_kips(int ms, u32 bytes);
void machine_emit(machine *m, const u8 *b, u32 n);
void machine_emits(machine *m, const char *s);
void machine_stacktrace(machine *m);
i64 machine_sim_ms(machine *m);
void kbd_push(machine *m, int b);
int kbd_pending(machine *m);

/* devices (dev.c) */
i32 dev_read32(machine *m, u32 addr);
void dev_write32(machine *m, u32 addr, i32 val);
i32 dev_disk_open(machine *m, u32 name_addr);
i32 blk_read32(machine *m, u32 addr);  /* the block devices' window (BLK_BASE) */
void blk_write32(machine *m, u32 addr, i32 val);
extern volatile int blk_abusy;         /* commands that do not wait, queued or running: */
void blk_apump(void);                  /* ... looked in on at the engines' boundaries */
void dev_blk_hold(int on);             /* the disks' lock, the queue emptied first (cdrom.c's DMA) */
void dev_blk_forget(machine *m);       /* a machine's commands finished and dropped (hv.c release) */
int dev_blk_flush(blkdev **blks, int n);   /* ... and the devices' own caches written out: 0, or -1 */
i32 dev_disk_read(machine *m, i32 len);
int dev_opcode_by_name(const char *name);
void dev_con_bytes(machine *m, const u8 *b, u32 n);
/* the bytes at addr up to a NUL, at most max, as a C string (static buffer
 * of the caller's) */
u32 dma_cstring(machine *m, uword addr, char *out, u32 max);

/* the MMU (mmu.c) */
mmu *mmu_new(machine *m);              /* fitted, off until the guest turns it on */
void mmu_free(machine *m);             /* ... and its tables given back (a halted guest: pc/hv.c release) */
void mmu_reset(mmu *u);
void mmu_rethrow(mmu *u);              /* the fault u has recorded, raised (par.c) */
int mmu_run(mmu *u, i64 max_cycles);
/* plan-compat32: the 32-bit engine's user loop on a 64-bit machine's MMU,
 * in c4pcw64.elf and c4pc-host64w (its name there w32_mmu_run_compat;
 * where there is no 32-bit copy, none, and MMU_WMODE stays 0) */
int mmu_run_compat(mmu *u, i64 max_cycles);
/* the arena by 4-byte words in the 32-bit copy (wmask4); by words else */
#ifdef C4PC_WSECOND
#define ENG_WMASK(m) ((m)->wmask4)
#else
#define ENG_WMASK(m) ((m)->wmask)
#endif
word mmu_read32(mmu *u, word x);       /* its registers, kernel mode's */
void mmu_write32(mmu *u, word x, word v);
/* user mode's loads and stores for sys(), the FPU, OPCD: a fault goes to
 * the innermost catch (u->jb) */
word mmu_ld32(mmu *u, word x);
word mmu_ld8(mmu *u, word x);
word mmu_ld4(mmu *u, word x);        /* LW's 4 bytes, sign-extended (docs/c4-32bit-access.md) */
void mmu_st4(mmu *u, word x, word v);  /* SW's */
/* the physical page at va for a read or a write, or the fault (accel.c) */
word mmu_frame(mmu *u, word va, int write);
void mmu_st32(mmu *u, word x, word v);
word mmu_phys(mmu *u, word x);       /* an atomic's word: its physical address, or a fault */
void mmu_st8(mmu *u, word x, word v);
int mmu_block(mmu *u, word op);         /* MSET, MCMP, MCPY in user mode */
word mmu_peek(mmu *u, word pc);
i64 mmu_dma_check(mmu *u, uva addr, i32 len, int write, int pin);
/* the kernel's map of user addresses (arena.js pteWord, kernelPte, kernelPhys) */
i64 pte_word(machine *m, u32 dir, uva va);
word kernel_pte(machine *m, u32 udir, uva x);
i64 kernel_phys(machine *m, u32 udir, uva x, int pin);

/* the engine's, for mmu.c and the devices: a word's load and store at
 * any address (m_ld32 and m_st32 are their names on the 32-bit machine) */
word m_ldw(machine *m, word x);
void m_stw(machine *m, word x, word v);
#define m_ld32 m_ldw
#define m_st32 m_stw
int eng_trap(machine *m, word type, word param, word handler);
int eng_halt(machine *m, i32 status);
i32 eng_ld8(machine *m, word x);
void eng_st8(machine *m, word x, word v);
word eng_guard_lo(machine *m);
/* an accelerator (accel.c): a STOP, or -1 for a number nobody has */
int accel_op(machine *m, word op);
int eng_sys(machine *m, word op);
int accel_fast(machine *m, word op);   /* the c4str accelerators from the run loops (accel.c) */
i64 eng_boundary(machine *m, i64 cycle, i64 next_irq);
int eng_need_checks(machine *m);
void eng_opv_trap(machine *m, word op);
int eng_run_plain(machine *m, i64 max_cycles);
int eng_run_plain_dbg(machine *m, i64 max_cycles);   /* ... with the debugger's looks (dbg.c) */
/* ---- the debugger (dbg.c: libjs/dbg.js and dbg-server.js) ---- */
typedef struct dbgst dbgst;
dbgst *dbg_attach(machine *m, void (*send)(void *ctx, const char *s, u32 n), void *ctx, int wait, const char *path);
int  dbg_run(machine *m, i64 max_cycles);
int  dbg_at_k(machine *m, word pc, word sp, word bp, word a, i64 cycle, word ipc);
int  dbg_at_u(machine *m, word pc, word sp, word bp, word a, i64 cycle, word ipc);   /* ... a task's virtual pc (mmu.c) */
void mmu_forget(mmu *u);                 /* the arrays emptied: a watchpoint's frames go the slow way (dbg.c) */
int  mmu_run_dbg(mmu *u, i64 max_cycles);
void dbg_feed(dbgst *d, const u8 *b, u32 n);
int  dbg_running(dbgst *d);            /* the host's loop may run the machine */
int  dbg_pause_req(dbgst *d);          /* ... and, between runs: the client asked it to stop */
void dbg_stopped(dbgst *d, int pause); /* a run ended STOP_DEBUG (0), or the host stopped it for pause (1) */
void dbg_exited(dbgst *d, int status);
void dbg_client_new(dbgst *d);
void dbg_client_gone(dbgst *d);
/* watchpoints (D5): CPU m is about to read (acc 2) or write (acc 1) n
 * bytes at physical pa -- a word or less (dbg_wacc), any run
 * (dbg_wrange); how: what does it, past an instruction's own access */
enum { DBG_HOW_INSN, DBG_HOW_MSET, DBG_HOW_MCPY, DBG_HOW_MCMP, DBG_HOW_READ, DBG_HOW_DISK, DBG_HOW_NET, DBG_HOW_DEV,
       DBG_HOW_SWAP, DBG_HOW_ACCEL, DBG_HOW_ATOMIC };
void dbg_wacc(machine *m, uword pa, u32 n, int acc, int how);
void dbg_wrange(machine *m, uword pa, uword n, int acc, int how);
/* catches (D5): one of the machine's halts, or DBG, stopped at instead.
 * dbg_catching: does the debugger want this one; dbg_caught: it is the
 * stop at m's next look, and what it held back (DBG_AFTER_*, with its
 * arguments) is done at m's next run (eng_after) */
enum { DBG_C_WILD, DBG_C_GUARD, DBG_C_TLEV, DBG_C_ROM, DBG_C_DBG, DBG_NCATCH };
enum { DBG_AFTER_NONE, DBG_AFTER_WILD, DBG_AFTER_GUARD, DBG_AFTER_TLEV };
int  dbg_catching(machine *m, int what);
void dbg_caught(machine *m, int what, word addr, int after, const word *args, int nargs);
int  eng_after(machine *m, int kind, const word *args);
#define DBG_RING 131                     /* 64 (from, to), the next pair's word, how many, the last pc */
int  accel_op_name(word op, char *out, int max);   /* "os/c4ix op 3", for the debugger */
/* the parallel engine's side (par.c, plan-debugger.md 3.4) */
int  dbg_step_cpu(machine *m);           /* one instruction on m, on its own thread */
void dbg_resume_cpu(machine *m);         /* m runs its first instruction without a look */
int  par_dbg_stopping(smp *s);           /* a CPU stopped: every CPU is to park */
int  par_dbg_stop_all(smp *s, int *late, int nlate);   /* ... and wait until they have; how many did not */
void par_dbg_go(smp *s);
int  par_dbg_step(smp *s, int k, int *res);           /* 0: done on CPU k's thread, its STOP in *res; -1 not parked, -2 not running, -3 no answer */
int  par_dbg_state(smp *s, int k);       /* 0 off, 1 run, 2 wait, 3 halt, 4 busy (not parked) */
void par_dbg_unpark0(smp *s);
void eng_rom_store(machine *m, word x, word v);
word eng_bus_rd32(machine *m, u32 a);
i32 eng_bus_rd8s(machine *m, u32 a);
void eng_bus_wr32(machine *m, u32 a, word v);
void eng_bus_wr4(machine *m, u32 a, word v);   /* SW's 4 bytes below 0x1000 at 64 bits */
void eng_bus_wr8(machine *m, u32 a, i32 v);
static inline int has_operand(word i) {
  return i <= OP_ADJ || i == OP_JSRI || i == OP_JSRS || (i >= OP_LDL && i <= OP_IMMP) || i == OP_STL;
}
static inline int is_plain_op(word i) {
  return (i >= OP_LEV && i <= OP_MOD) || i == OP__JMP || i == OP__ADJ || i == OP_C4CY ||
         i == OP_JMPA || i == OP_LIP || i == OP_ADDL || i == OP_POPA || (i >= OP_LH && i <= OP_SXW);
}
/* the ROM a guest never stores to: below 0x20, and the opcode names */
static inline int is_rom(word x, word n) {
  i64 lo = x, hi = lo + n;
  return (lo < 0x20 && hi > 0) || (lo < OPNAMES_ROM + (i64)(INS_SIZE * 5) && hi > OPNAMES_ROM);
}

/* the formatter (fmt.c): PRTF's bytes for fmt and its words */
typedef struct obuf { u8 *b; u32 n, cap; } obuf;
void ob_put(obuf *o, int c);
void ob_puts(obuf *o, const char *s);
void fmt_format(obuf *out, const u8 *fmt, u32 fmtlen, const word *args, int nargs,
                u32 (*str)(void *ctx, uword addr, const u8 **p), void *ctx);

/* the FPU (fpu.c) */
word fpu_float(word op, word a, word b);
/* a double's sub-op on plain memory: a, b and r byte addresses in mem (a
 * the operand itself for 23 and 25) */
int fpu_double_plain(u8 *mem, word op, word a, uword b, uword r, word *res);
int fpu_op(machine *m, uword sp, word *res);   /* 0: no such sub-op */
word flt_op(machine *m, uword sp);
float f32_of(i32 bits);
i32 bits_of_f32(float f);

/* the drives (drive.c) */
/* swap on a disk (dev.c): NSECT sectors at LBA of B, 8 a page, instead
 * of the host's memory; and a page put out, as the kernel reaches it
 * while it is out (0: a slot never written, unless CREATE) */
void dev_swap_disk(machine *m, blkdev *b, u32 lba, u32 nsect);
u8 *swap_page(machine *m, u32 slot, int create);
drive *drive_new(int writable);
void drive_put(drive *d, const char *name, blob *b);       /* takes the reference */
/* a ustar archive's files onto a drive, by their paths (the PC's ramdisk) */
int drive_add_tar(drive *d, u8 *tar, u32 len);

/* ---- what the platform gives ---- */
i64 plat_now_ms(void);                 /* a real millisecond clock */
double plat_now_us(void);              /* ... and in microseconds, for the sound card */
/* the machine's real-time clocks (wall-clock TIME, RTC_MS, the PIT, the
 * display's TICKS, the sound's clock): the platform's, less the debugger's
 * pauses, and standing still in one (dev.c, plan-debugger D6) */
i64 guest_now_ms(machine *m);
double guest_now_us(machine *m);
void guest_pause(machine *m, int on);
i32 plat_clock_secs(void);             /* the local time of day, in seconds since midnight */
u32 plat_wall(u32 *ms);                /* the date: seconds since 1970 UTC (0: none), *ms past it */
int plat_longmode(void);               /* 1: the CPU has long mode (C4I_LM) */
int plat_random(u32 *v);               /* 32 random bits: 2 from a cryptographic source, 1 weak */

/* ---- the display (gui.c) ---- */
gui *gui_new(machine *m, int w, int h);
int gui_put565(gui *g, const u8 *p, int w, int h);   /* a frame of RGB565, big-endian (pc/hvor1k.c) */
void gui_release(gui *g);                            /* its canvas and itself freed (a halted guest) */
i32 gui_read32(gui *g, u32 a);
void gui_write32(gui *g, u32 a, i32 v);
i32 gui_rd(gui *g, machine *m, u32 a);          /* ... as machine M's CPU, whose task's space the device reaches */
void gui_wr(gui *g, machine *m, u32 a, i32 v);
int gui_irq_pending(gui *g);
void gui_irq_taken(gui *g);
void gui_tick(gui *g);
void gui_mouse(gui *g, int dx256, int dy256, int buttons, int wheel);
void gui_mouse_at(gui *g, int x, int y, int buttons);
void gui_size(gui *g, int *w, int *h);  /* the display's, in its pixels */
int gui_locked(gui *g);                 /* a program has the pointer (relative motion) */
/* VMware's backdoor (pc/vmware.c): its absolute mouse, copy and paste,
 * GuestRPC's requests and the shared folders, as a drive */
int vmw_detect(int no_hb);
int vmw_present(void);
int vmw_mouse_init(void);
int vmw_mouse(void);
int vmw_mouse_poll(gui *g, int locked);
/* VirtualBox's absolute mouse, through its VMMDev (pc/vbox.c) */
int vbox_mouse_init(void);
int vbox_mouse(void);
int vbox_mouse_abs(int want, int *x, int *y);
struct drive *vmw_drive(void);
int vmw_poll(void);
int vmw_host_us(uint64_t *us);
void gui_key(gui *g, int down, int code, int ch, int mods);
void gui_focus(gui *g, int on);
void gui_let_go(gui *g);       /* every key and button it was told is down, let go */
int gui_attached(gui *g);
int gui_wants_mouse(gui *g);   /* a ring that asked for the mouse's moves */
u32 *gui_front(gui *g, int *w, int *h);
int gui_take_dirty(gui *g, int *x0, int *y0, int *x1, int *y1);
void gui_redraw_all(gui *g);
int gui_thumb(gui *g, u32 *out, int w, int h);   /* the canvas shown, scaled (hv.c THUMB) */
int gui_pointer(gui *g, int *x, int *y);
void gui_stats(gui *g, u32 *commands, u32 *presents, u32 *events, u32 *flips);
void gui_rings(gui *g, u32 *commands, uint64_t *cwords, u32 *events, uint64_t *ewords);
/* the screen's modes (pc.c: screen.c's), the one it is in; one the guest
 * asked for (MODE), taken; the screens: which is shown, how many switches */
void gui_set_modes(gui *g, const int *w, const int *h, int n, int cw, int ch);
int gui_mode_request(gui *g, int *w, int *h);
void gui_mode_now(gui *g, int w, int h);
int gui_screen(gui *g);
u32 gui_switches(gui *g);
/* memory as a device reaches it (dev.c), and a space's own (mmu.c) */
i64 dev_dma(machine *m, uword addr, i32 len, int write, int pin);
u32 dev_dma_read(machine *m, uword addr, u32 len, u8 *out);
u32 dev_dma_write(machine *m, uword addr, const u8 *b, u32 len);
int dev_dma_probe(machine *m, uword addr, u32 len, int write);   /* a user task's: its page fault now */
i64 mmu_dma_space(machine *m, u32 ptbr, uva addr, i32 len, int write);
word mmu_ptbr(mmu *u);
/* ---- a machine's engine (engops.c; plan-mixedword) ----
 * what the devices, the platform and the hypervisor ask of a machine's
 * own engine, its word's: the first copy's (eng_ops), or in c4pcw64.elf
 * the 32-bit copy's (w32_eng_ops) for a 32-bit guest. Every type here is
 * the same at either word: a word as i64, an address as u32 */
struct engops {
  int wb, wsh, wbits;                  /* the word's bytes, their log2, its bits */
  machine *(*machine_new)(u32 arena_bytes, drive **drives, int ndrives, double mhz);
  int (*machine_boot)(machine *m, const u8 *image, u32 len, int argc, char **argv);
  int (*machine_run)(machine *m, i64 max_cycles);
  mmu *(*mmu_new)(machine *m);
  smp *(*smp_new)(machine *m0, int n, i32 quantum);
  int (*par_start_on)(smp *s, const int *procs);
  int (*par_aps)(smp *s);
  void (*par_pause)(smp *s, int on);
  void (*par_wait0)(smp *s, int ms);
  int (*par_ap_take)(int pk);
  int (*par_after)(smp *s, int r, i32 *status);
  void (*par_shutdown)(smp *s);
  i64 (*machine_clock)(machine *m);
  /* user addresses: uva, one type in both copies (plan-bigva B2) */
  i64 (*kernel_phys)(machine *m, u32 udir, uva x, int pin);
  i64 (*kernel_pte)(machine *m, u32 udir, uva x);
  i64 (*mmu_dma_check)(mmu *u, uva addr, i32 len, int write, int pin);
  i64 (*mmu_dma_space)(machine *m, u32 ptbr, uva addr, i32 len, int write);
  i64 (*mmu_ptbr)(mmu *u);
  void (*dbg_wacc)(machine *m, uint64_t pa, u32 n, int acc, int how);
  void (*dbg_wrange)(machine *m, uint64_t pa, uint64_t n, int acc, int how);
  void (*mmu_free)(machine *m);
};
extern const struct engops eng_ops;    /* this copy's */
/* M's engine: its word's. engops.c's own (weak) is eng_ops; the
 * hypervisor's (pc/hv.c) is its guest's */
const struct engops *eng_of(machine *m);
void plat_fatal(const char *msg);      /* never returns */
/* CD drives (cdrom.c): the PC's, from base on (pc.c); and an ISO image's (c4pc-host --cdrom) */
int cdrom_find(drive **drives, int *nd, int max, int base, void (*log)(const char *));
drive *cdrom_image(int (*rd)(void *, u32, u32, u8 *), void *ctx, u32 blocks, const char *what);

/* the little of libc the engine uses: the PC build has its own (pc/libc.c) */
void *xmalloc(size_t n);               /* zeroed; fatal when there is none */
void *xmalloc_arena(size_t n);         /* the same, for a machine's arena: above 4 GB on a PC that has it (pc/libc.c) */
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
void xfree(void *p);
/* the device lock (engine.c): set by pc/hv.c while guests run on
 * processors of their own; eng_lock_mark/back undo what a fault jumped
 * past (mmu.c's catches, par.c's) */
extern void (*eng_lock_fn)(int on);
extern int (*eng_lock_depth_fn)(void);
int eng_lock_mark(void);
void eng_lock_back(int depth);
#endif
