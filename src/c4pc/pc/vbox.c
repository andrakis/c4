/* vbox.c -- VirtualBox's absolute mouse, through its VMMDev (the PCI
 * function 80EE:CAFE that every VirtualBox VM has): what VMware's
 * vmmouse is to vmware.c. With it the pointer goes in and out of the VM's
 * window as the host's does, and VirtualBox takes the keyboard while its
 * window has the focus, with no click to capture either.
 *
 * VMMDev's requests are structures in memory, each a header {size,
 * version, type, rc, 0, 0} and its own fields, handed over by writing
 * the request's physical address to the port at BAR0; VirtualBox answers
 * before the write returns, its status in rc. c4pc maps the low 4 GB to
 * itself, so a static request's address is its physical one. Three are
 * used: ReportGuestInfo (50) first, as VirtualBox wants; SetMouseStatus
 * (2), "the guest can take absolute positions"; GetMouseStatus (1), the
 * host's flags and the position, 0..0xFFFF across the screen.
 *
 * No interrupt: screen.c's mouse_poll asks for the position when the
 * PS/2 mouse has sent something -- without VMMDEV_MOUSE_NEW_PROTOCOL
 * VirtualBox sends a PS/2 packet as each move's wake-up, and the
 * buttons and the wheel stay the PS/2 mouse's -- and every 10 ms besides.
 * A program that has the pointer (gui_locked: a game) turns the absolute
 * mode off, so the PS/2 mouse's relative motion comes again, as
 * VirtualBox's captured pointer. */
#include "../c4pc.h"
#include "../clib.h"

static inline void outl(u32 p, u32 v) { __asm__ volatile("outl %0,%w1" : : "a"(v), "Nd"(p) : "memory"); }
static inline u32 inl(u32 p) { u32 v; __asm__ volatile("inl %w1,%0" : "=a"(v) : "Nd"(p)); return v; }
static u32 pci_rd(u32 bus, u32 dev, u32 fn, u32 off) {
  outl(0xCF8, 0x80000000u | bus << 16 | dev << 11 | fn << 8 | (off & 0xfc));
  return inl(0xCFC);
}
static void pci_wr(u32 bus, u32 dev, u32 fn, u32 off, u32 v) {
  outl(0xCF8, 0x80000000u | bus << 16 | dev << 11 | fn << 8 | (off & 0xfc));
  outl(0xCFC, v);
}

enum { REQ_GET_MOUSE = 1, REQ_SET_MOUSE = 2, REQ_GUEST_INFO = 50, HDR_VERSION = 0x10001,
       M_GUEST_CAN_ABS = 1, M_HOST_WANTS_ABS = 2 };
typedef struct { u32 size, version, type; i32 rc; u32 r1, r2; } vhdr;
typedef struct { vhdr h; u32 features; i32 x, y; } mreq;
typedef struct { vhdr h; u32 version, ostype; } ireq;
/* aligned so that no request crosses a page */
static volatile mreq mr __attribute__((aligned(64)));
static volatile ireq ir __attribute__((aligned(64)));
static u32 port;
static int on, abs_on;
extern int mouse_debug;                 /* --debug-mouse (screen.c) */
void pc_log(const char *s);
void pc_logn(i64 v);

static i32 submit(volatile vhdr *h, u32 size, u32 type) {
  h->size = size; h->version = HDR_VERSION; h->type = type; h->rc = -1; h->r1 = 0; h->r2 = 0;
  outl(port, (u32)(uintptr_t)h);
  return h->rc;
}
static i32 set_mouse(u32 features) {
  mr.features = features; mr.x = 0; mr.y = 0;
  return submit(&mr.h, sizeof mr, REQ_SET_MOUSE);
}

/* VirtualBox's absolute pointer: 1 if it is there and took the guest's word */
int vbox_mouse_init(void) {
  u32 bus, dev, fn = 0, found = 0;
  for (bus = 0; bus < 256 && !found; bus++)
    for (dev = 0; dev < 32 && !found; dev++) {
      u32 id = pci_rd(bus, dev, 0, 0);
      if (id == (0x80eeu | 0xcafeu << 16)) { found = 1; break; }   /* (dev stays; bus has gone one on) */
    }
  if (!found) return 0;
  bus--;
  u32 bar = pci_rd(bus, dev, fn, 0x10);
  if (!(bar & 1)) return 0;
  port = bar & 0xfffcu;
  pci_wr(bus, dev, fn, 4, pci_rd(bus, dev, fn, 4) | 5);   /* I/O space, bus master (it reads the requests) */
  /* who the guest is, first: VirtualBox refuses the rest until it is told */
  ir.version = 0x00010004u;
#ifdef __x86_64__
  ir.ostype = 0x100;                    /* VBOXOSTYPE_Unknown_x64 */
#else
  ir.ostype = 0;                        /* VBOXOSTYPE_Unknown */
#endif
  i32 rc = submit(&ir.h, sizeof ir, REQ_GUEST_INFO);
  if (rc < 0) { ir.version = 0x00010003u; rc = submit(&ir.h, sizeof ir, REQ_GUEST_INFO); }
  if (mouse_debug) { pc_log("vbox: VMMDev at port "); pc_logn(port); pc_log(", guest info "); pc_logn(rc); pc_log("\n"); }
  if (rc < 0) return 0;
  if ((rc = set_mouse(M_GUEST_CAN_ABS)) < 0) { if (mouse_debug) { pc_log("vbox: set mouse "); pc_logn(rc); pc_log("\n"); } return 0; }
  abs_on = 1;
  on = 1;
  return 1;
}
int vbox_mouse(void) { return on; }
/* the pointer, the absolute mode wanted (WANT: 0 while a program has the
 * pointer): 1 with its place in *X, *Y (0..65535 across the screen); 0
 * where it is relative now (the PS/2 mouse's motion: a program has it,
 * or VirtualBox's mouse integration is off); -1 if VMMDev stopped
 * answering (relative from then on) */
int vbox_mouse_abs(int want, int *x, int *y) {
  if (!on) return 0;
  if (want != abs_on) {
    if (set_mouse(want ? M_GUEST_CAN_ABS : 0) < 0) { on = 0; return -1; }
    abs_on = want;
    if (mouse_debug) pc_log(want ? "vbox: absolute pointer\n" : "vbox: relative pointer (a program has it)\n");
  }
  if (!want) return 0;
  mr.features = 0; mr.x = 0; mr.y = 0;
  i32 rc = submit(&mr.h, sizeof mr, REQ_GET_MOUSE);
  if (rc < 0) { on = 0; return -1; }
  if (!(mr.features & M_HOST_WANTS_ABS)) return 0;
  *x = mr.x < 0 ? 0 : mr.x > 0xffff ? 0xffff : mr.x;
  *y = mr.y < 0 ? 0 : mr.y > 0xffff ? 0xffff : mr.y;
  return 1;
}
