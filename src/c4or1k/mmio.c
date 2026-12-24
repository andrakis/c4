#include "mmio.h"
#include "uart.h"
#include "virtio.h"
#include "virtioblk.h"
#include "eth.h"
#include "cpu.h"

// Top-byte device selector, matching jor1k's own `devices[(addr>>24)&0xFF]`
// switch-like dispatch table -- see mmio.h. Case labels must be plain
// literals under c4lc (`case (UART_MMIO_BASE >> 24) & 0xFF:` doesn't
// parse as a constant expression), so these mirror UART_MMIO_BASE/
// VIRTIO_MMIO_BASE's top bytes by hand rather than computing them.
enum { UART_TOP = 0x90, UART1_TOP = 0x96, VIRTIO_TOP = 0x97, ETH_TOP = 0x92, FB_TOP = 0x91, KBD_TOP = 0x94, BLK_TOP = 0x9C };

// Devices this project doesn't implement (ethernet, framebuffer,
// touchscreen, keyboard, sound, RTC, ATA, ...) probe-and-fail
// gracefully against these unhandled-address fallbacks by design --
// see M4's README notes. Once real Linux is actually running (M5/M6),
// some of those probes recur constantly (an ethernet link-status poll
// timer fires forever in the background), so logging every single
// access -- as M4 did, when this only ever fired a handful of times
// during early boot -- both floods the log and burns real time on
// printf. warned[] reports each *unique* top byte once instead.
int warned[256];

void warn_once(char *what, int top, int addr) {
    if (warned[top]) return;
    warned[top] = 1;
    printf("%s: no device at top byte 0x%x (addr=0x%x) -- further accesses to this device are not logged\n", what, top, addr);
}

// B5 (plan B, c4pc's guest): jor1k's framebuffer (dev/framebuffer.js:
// OpenCores' ocfb, 640x400 RGB565) and keyboard (dev/keyboard.js). The
// framebuffer is guest RAM at fb_addr, which the driver's write of
// register 0x14 says (jor1k's default 16000000 until then); a host shows
// it (pc/hvor1k.c's or1kg_fb). The keyboard is a FIFO of Linux key codes
// (| 0x80 on release), read a byte at a time, its line 5 raised while
// anything waits.
enum { KBD_INTNO = 5, KBD_Q = 64 };
int fb_addr, fb_set;
int kbd_q[KBD_Q];
int kbd_h, kbd_t;

void mmio_reset() {
    int i;
    for (i = 0; i < 256; ++i) warned[i] = 0;
    fb_addr = 16000000; fb_set = 0;
    kbd_h = 0; kbd_t = 0;
}

void kbd_put(int code) {
    if (kbd_t - kbd_h >= KBD_Q) return;
    kbd_q[kbd_t % KBD_Q] = code & 0xFF;
    ++kbd_t;
    cpu_raise_interrupt(KBD_INTNO);
}

int kbd_get() {
    int c;
    if (kbd_h == kbd_t) return 0;
    c = kbd_q[kbd_h % KBD_Q];
    ++kbd_h;
    if (kbd_h == kbd_t) cpu_clear_interrupt(KBD_INTNO);
    return c;
}
int mmio_read8(int addr) {
    int top;
    top = (addr >> 24) & 0xFF;
    switch (top) {
    case UART_TOP: return uart_read8(0, addr & 0xFFFFFF);
    case UART1_TOP: return uart_read8(1, addr & 0xFFFFFF);
    case VIRTIO_TOP: return virtio_read8(addr & 0xFFFFFF);
    case BLK_TOP: if (virtioblk_on()) return virtio_blk_read8(addr & 0xFFFFFF); break;
    case KBD_TOP: return kbd_get();
    }
    warn_once("mmio_read8", top, addr);
    return 0;
}

void mmio_write8(int addr, int val) {
    int top;
    top = (addr >> 24) & 0xFF;
    switch (top) {
    case UART_TOP: uart_write8(0, addr & 0xFFFFFF, val); return;
    case UART1_TOP: uart_write8(1, addr & 0xFFFFFF, val); return;
    case VIRTIO_TOP: virtio_write8(addr & 0xFFFFFF, val); return;
    case BLK_TOP: if (virtioblk_on()) { virtio_blk_write8(addr & 0xFFFFFF, val); return; } break;
    }
    warn_once("mmio_write8", top, addr);
}

int mmio_read32(int addr) {
    int top;
    top = (addr >> 24) & 0xFF;
    switch (top) {
    case VIRTIO_TOP: return virtio_read32(addr & 0xFFFFFF);
    case BLK_TOP: if (virtioblk_on()) return virtio_blk_read32(addr & 0xFFFFFF); break;
    case ETH_TOP: return eth_read32(addr & 0xFFF);
    case FB_TOP: return 0;
    }
    warn_once("mmio_read32", top, addr);
    return 0;
}

void mmio_write32(int addr, int val) {
    int top;
    top = (addr >> 24) & 0xFF;
    switch (top) {
    case VIRTIO_TOP: virtio_write32(addr & 0xFFFFFF, val); return;
    case BLK_TOP: if (virtioblk_on()) { virtio_blk_write32(addr & 0xFFFFFF, val); return; } break;
    case ETH_TOP: eth_write32(addr & 0xFFF, val); return;
    case FB_TOP: if ((addr & 0xFFF) == 0x14) { fb_addr = val; fb_set = 1; } return;
    }
    warn_once("mmio_write32", top, addr);
}
