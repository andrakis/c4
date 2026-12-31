// gui-device.js - the display, host side.
//
// A guest draws by writing command frames into a ring in its own memory
// and ringing a bell; the host reads events (mouse, keys) back into a
// second ring. Both rings are exactly c4bb's mailbox format
// (src/c4bb/sim/mbox.js, include/c4bb_mbox.h): the guest hands the device
// one region, the first half carries events to the guest and the second
// half carries commands to the host. HostMailbox is used unchanged.
//
// Registers, one word each, in the window bus.js routes here:
//
//   0x400 CAPS     r    bit0 command ring, bit1 events, bit2 framebuffer, bit3 text
//   0x404 W        r/w  width (a write asks the page to resize)
//   0x408 H        r/w  height
//   0x40C RINGLEN  w    region length in bytes; write before RING
//   0x410 RING     w    region base; lays out both rings. 0 detaches.
//   0x414 BELL     w    1 = flush, 2 = present. r: 1 when events are waiting
//   0x418 EVMASK   r/w  1 move, 2 buttons, 4 keys, 8 resize/focus, 16 wheel,
//                       32 relative motion while the mouse is locked
//   0x41C IRQ      r/w  1 = raise HARD_IRQ(3) through the cycle handler on an event
//   0x420 MOUSE    r    (x << 16) | y
//   0x424 BUTTONS  r    button bitmask
//   0x428 TICKS    r    host milliseconds since the device was made
//   0x42C DROPPED  r    events lost to a full ring
//   0x430 FB       r/w  framebuffer base: pixels in guest memory, 0x00RRGGBB
//   0x434 FBPITCH  r/w  bytes from one row to the next (0 = width * 4)
//   0x438 FBFLIP   w    (w << 16) | h: copy that many pixels to the display,
//                       scaled to fill it, then present
//   0x43C FBMODE   r/w  0 = row-major (pixel x,y at base + y*pitch + x*4);
//                       1 = column-major (at base + x*pitch + y*4, pitch
//                       defaulting to h * 4), so a program that draws in
//                       columns -- a raycaster -- can fill each one with a
//                       single memcpy. The page transposes with a canvas
//                       transform, which costs nothing.
//
//   0x440 CLOCK    r    the host's local time of day, in seconds since midnight
//
//   0x444 SCREEN   r/w  the screen shown (0-3). A write puts the one shown
//                       away -- its rings, size, framebuffer, event mask,
//                       pointer shape, the keys it was told are down (let
//                       go now, and its focus) -- and brings that one back
//                       as it was, or a new one. The kernel's (C4IX sys.c,
//                       "The display"): a screen for each program that has
//                       the whole display, so a game parked by Alt+Tab
//                       comes back drawing. The page has one canvas: told
//                       the screen's size and pointer again, and the
//                       screen's next frame fills it (c4pc keeps each
//                       screen's canvas and pictures too)
//   0x448 SCRDROP  w    screen n, put away, forgotten (its program is gone)
//   0x44C SWITCH   r/w  w: 1 watch for Alt+Tab, 0 not; either clears it.
//                       r: 1 when Alt+Tab was pressed while watched for,
//                       which then goes no further
//   0x450 MODE     r/w  the screen's mode, (w << 16) | h, where the platform
//                       has modes of its own (c4pc's PC: VMware's SVGA II,
//                       the BGA); 0 here, where the page scales the display
//   0x454 MODEIX   w    which of the modes MODEWH reads
//   0x458 MODEWH   r    that mode, (w << 16) | h; 0 past the last (here, always)
//
// CAPS also says 16, the screens; 32, modes (never here).
//
// In the frames the host makes (FB, FBREF) the height word carries the
// mode in bits 16 and up: h | (mode << 16).
//
// The bell is synchronous: writing it drains the command ring into a
// host-side queue on the spot, inside the store instruction. So a guest
// whose ring fills rings the bell and carries on -- it never has to wait
// for the host to come round, which on a single-threaded host it could
// not do. The Worker ships the queue to the page after each slice.
//
// Announced, never probed: guests test __c4_info() & C4I_GUI (0x4000)
// before touching 0x400, because on native c4m those addresses are just
// memory.

import { HostMailbox } from '../src/c4bb/sim/mbox.js';
import { DmaSpace, FAULT, dmaPhys } from './mmu.js';

export const GUI = {
  CAPS: 0x400, W: 0x404, H: 0x408, RINGLEN: 0x40c, RING: 0x410, BELL: 0x414,
  EVMASK: 0x418, IRQ: 0x41c, MOUSE: 0x420, BUTTONS: 0x424, TICKS: 0x428, DROPPED: 0x42c,
  FB: 0x430, FBPITCH: 0x434, FBFLIP: 0x438, FBMODE: 0x43c, CLOCK: 0x440,
  SCREEN: 0x444, SCRDROP: 0x448, SWITCH: 0x44c, MODE: 0x450, MODEIX: 0x454, MODEWH: 0x458,
};
export const CAPS_SCREENS = 16, CAPS_MODES = 32, CAPS_BLIT32 = 128;
const NSCREENS = 4, KEY_TAB = 9, MOD_ALT = 4;
// what a screen is: SCREEN puts these away and brings them back
const SCREEN_STATE = ['w', 'h', 'ringLen', 'ringBase', 'ringSpace', 'mbox', 'evmask', 'irqOn', 'irqCount',
                      'fbBase', 'fbPitch', 'fbMode', 'unclipped', 'cursor', 'keys'];
export const CMD = {
  CLEAR: 1, RECT: 2, RECTO: 3, LINE: 4, CIRCLE: 5, TEXT: 6, PIXEL: 7, PRESENT: 8,
  SIZE: 9, IMGDEF: 10, IMG: 11, CLIP: 12, NOCLIP: 13,
  TEXT2: 14,            // [x, y, rgb, size, font, advance, n, chars]: 0 mono, 1 sans, 2 sans bold,
                        // 3 Courier, 4 Lucida (mono), 5 Verdana, 6 its bold, 7 serif, 8 its bold
  CURSOR: 15,           // [shape]: the pointer over the display, GUI_PTR_* -- no frame needed
  GUEST: 17,            // [id, x, y, w, h]: hypervisor machine id's screen scaled into x, y, w x h
                        // (CAPS 64, the page's VM 0 alone: Machines' view, hvhub.js viewSource)
  BLIT8: 16,            // [x, y, w, h, src, pitch, pal, dw, dh]: w x h bytes at src (pitch a
                        // row) through the 256 words 0x00RRGGBB at pal, drawn scaled to dw x dh.
                        // The host reads both when the bell rings and sends RGB in its place
  BLIT32: 18,           // [x, y, w, h, src, pitch, dw, dh]: w x h pixels 0x00RRGGBB at src, 4 bytes
                        // each in either word (pitch a row, both whole pixels), drawn scaled to
                        // dw x dh (0: as they are); RGB in its place, as BLIT8 (CAPS 128)
  FB: 100,              // host-made: [w, h, ...pixels], from FBFLIP
  FBREF: 101,           // host-made, shared path: [w, h]; the pixels are in the triple buffer (shared.js)
  RGB: 102,             // host-made, from BLIT8: [x, y, w, h, dw, dh, ...w*h pixels 0x00RRGGBB];
                        // with the device's abgr option, dh | RGB_ABGR and the pixels as the
                        // page's ImageData holds them (a little-endian word: 0xAABBGGRR)
};
export const RGB_ABGR = 0x10000;
export const EV = { MOVE: 1, DOWN: 2, UP: 3, KEYDOWN: 4, KEYUP: 5, RESIZE: 6, FOCUS: 7, WHEEL: 8, REL: 9 };
const MASK = { [EV.MOVE]: 1, [EV.DOWN]: 2, [EV.UP]: 2, [EV.KEYDOWN]: 4, [EV.KEYUP]: 4,
               [EV.RESIZE]: 8, [EV.FOCUS]: 8, [EV.WHEEL]: 16, [EV.REL]: 32 };
const QUEUE_LIMIT = 8 << 20;             // words of undelivered commands before dropping
// what a command before a frame that covers the display still matters for:
// the state it sets for the commands after it (display.js keeps the same)
const STATE = new Set([CMD.SIZE, CMD.IMGDEF, CMD.CLIP, CMD.NOCLIP, CMD.CURSOR]);

export class GuiDevice {
  constructor(opts = {}) {
    this.fitted = true;
    this.w = opts.w || 640;
    this.h = opts.h || 480;
    this.machine = null;
    this.arena = null;
    this.ringLen = 0;
    this.ringBase = 0;
    this.mbox = null;
    this.evmask = 2 | 4 | 8;
    this.irqOn = 0;
    this.irqCount = 0;
    this.mouseX = 0; this.mouseY = 0; this.buttons = 0;
    this.dropped = 0;
    this.queue = [];                     // drained command words: [len, type, ...payload]
    this.chunks = [];                    // earlier queues and framebuffer frames, in order
    this.queued = 0;                     // words in chunks
    this.fbBase = 0; this.fbPitch = 0; this.fbMode = 0; this.flips = 0; this.flipMs = 0;
    this.fbShared = opts.fbShared || null;   // shared.js FbProducer, when the page is isolated
    // For the page (worker.js): BLIT8's pixels made in the page's order
    // (RGB_ABGR), and what is still queued when a frame covering the
    // display comes is dropped -- the page would draw it and cover it
    this.abgr = !!opts.abgr;
    this.dropCovered = !!opts.dropCovered;
    this.unclipped = true;               // no CLIP narrower than the display is in force
    this.lut = new Int32Array(256);
    this.coveredDrops = 0;               // frames dropped so
    this.sizeReq = null;
    this.sizeOut = null;                 // a screen switch's SIZE, not yet drained: [its words, where]
    this.t0 = Date.now();
    this.commands = 0; this.presents = 0; this.events = 0; this.lostCommands = 0;
    this.cursor = 0;                     // the last CURSOR, shown again when the screen comes back
    this.keys = new Set();               // the keys it was told are down
    this.screen = 0; this.saved = [];    // the screens put away (SCREEN)
    this.swArmed = 0; this.swReq = 0; this.swTab = 0; this.switches = 0;
  }

  attach(machine) {
    this.machine = machine;
    this.arena = machine.arena;
  }

  read32(addr) {
    switch (addr) {
      case GUI.CAPS: return 1 | 2 | 4 | 8 | CAPS_SCREENS | CAPS_BLIT32 | (this.capsGuest ? 64 : 0);
      case GUI.FB: return this.fbBase;
      case GUI.FBPITCH: return this.fbPitch;
      case GUI.FBMODE: return this.fbMode;
      case GUI.W: return this.w;
      case GUI.H: return this.h;
      case GUI.RINGLEN: return this.ringLen;
      case GUI.RING: return this.ringBase;
      case GUI.BELL: return this.mbox && !this.mbox.inboxEmpty() ? 1 : 0;
      case GUI.EVMASK: return this.evmask;
      case GUI.IRQ: return this.irqOn;
      case GUI.MOUSE: return ((this.mouseX & 0xffff) << 16) | (this.mouseY & 0xffff);
      case GUI.BUTTONS: return this.buttons;
      // the real clock, less the debugger's pauses (devices.js pause, D6)
      case GUI.TICKS: { const dev = this.machine && this.machine.dev;
        return (Date.now() - this.t0 - (dev && dev.pausedSoFar ? dev.pausedSoFar() : 0)) | 0; }
      case GUI.DROPPED: return this.dropped;
      case GUI.CLOCK: { const d = new Date(); return d.getHours() * 3600 + d.getMinutes() * 60 + d.getSeconds(); }
      case GUI.SCREEN: return this.screen;
      case GUI.SWITCH: return this.swReq;
      default: return 0;
    }
  }

  write32(addr, v) {
    switch (addr) {
      case GUI.W: this.w = Math.max(1, Math.min(4096, v | 0)); this.sizeReq = { w: this.w, h: this.h }; this.resized(); return;
      case GUI.H: this.h = Math.max(1, Math.min(4096, v | 0)); this.sizeReq = { w: this.w, h: this.h }; this.resized(); return;
      case GUI.RINGLEN: this.ringLen = v | 0; return;
      case GUI.RING: {
        const base = v | 0;
        if (!base) { this.ringBase = 0; this.mbox = null; return; }
        // Two rings of at least a few frames each, inside the arena, on
        // word boundaries. Anything else detaches rather than letting the
        // host write through a wild pointer.
        const len = this.ringLen & ~7;
        if ((base & 3) || len < 256) { this.ringBase = 0; this.mbox = null; return; }
        // the task's own memory to write, or its page fault; where it is
        // in memory, which is where the host reads and writes the rings
        const pa = this.arena.dma(base, len, true);
        if (pa < 0x1000 || pa + len > this.arena.size) {
          this.ringBase = 0; this.mbox = null; return;
        }
        this.ringBase = base;
        // whose: the frames the host drains on its own (drain) are
        // checked against the space that attached the ring
        this.ringSpace = this.arena.dmaCtx ? this.arena.dmaCtx.ptbr : 0;
        this.mbox = new HostMailbox(this.arena, { base: pa, len });
        return;
      }
      case GUI.BELL:
        this.pull();
        return;
      case GUI.EVMASK: this.evmask = v | 0; return;
      case GUI.FB: this.fbBase = v | 0; return;
      case GUI.FBPITCH: this.fbPitch = v | 0; return;
      case GUI.FBMODE: this.fbMode = v & 1; return;
      case GUI.FBFLIP: this.flip((v >>> 16) & 0xffff, v & 0xffff); return;
      case GUI.IRQ: this.irqOn = v ? 1 : 0; return;
      case GUI.SCREEN: this.screenTo(v | 0); return;
      case GUI.SCRDROP: if (v >= 0 && v < NSCREENS && v !== this.screen) this.saved[v] = null; return;
      case GUI.SWITCH: this.swArmed = v & 1; this.swReq = 0; return;
      default: return;
    }
  }

  // The one shown put away (the keys it was told are down let go, and its
  // focus), screen N's brought back, or a new one the display's size; the
  // page told its size and pointer, and the next frame is its
  screenTo(n) {
    if (n < 0 || n >= NSCREENS || n === this.screen) return;
    this.pull();
    for (const code of this.keys) this.post(EV.KEYUP, [code, 0, 0]);
    this.keys = new Set();
    for (let b = 0; b < 3; b++) if ((this.buttons >> b) & 1) this.post(EV.UP, [this.mouseX, this.mouseY, b]);
    this.post(EV.FOCUS, [0]);
    const keep = {};
    for (const k of SCREEN_STATE) keep[k] = this[k];
    this.saved[this.screen] = keep;
    const back = this.saved[n];
    if (back) {
      for (const k of SCREEN_STATE) this[k] = back[k];
      this.saved[n] = null;
      // its ring still its program's, where it was: a program that gave the
      // display way and freed its ring meanwhile, with the frames someone
      // else's now, has it dropped -- the kernel's detach (mmu.c) is of the
      // screen shown alone (2026-12-18, the review)
      if (this.mbox && this.ringSpace &&
          dmaPhys(this.arena.i32, this.arena.size, this.ringSpace, this.ringBase, this.mbox.len, true) !== this.mbox.base) {
        this.ringBase = 0; this.mbox = null;
      }
    }
    else {
      this.ringLen = 0; this.ringBase = 0; this.ringSpace = 0; this.mbox = null; this.evmask = 2 | 4 | 8;
      this.irqOn = 0; this.irqCount = 0; this.fbBase = 0; this.fbPitch = 0; this.fbMode = 0;
      this.unclipped = true; this.cursor = 0; this.keys = new Set();
    }
    this.screen = n;
    this.switches++;
    this.sizeOut = [this.queue, this.queue.length];
    this.queue.push(4, CMD.SIZE, this.w, this.h, 3, CMD.CURSOR, this.cursor);
    this.post(EV.FOCUS, [1]);
  }

  // The guest's own size, written after a screen switch whose SIZE is
  // still queued: that SIZE says the new size. The page takes the
  // frames, then the size asked for (worker.js flushDisplay), so the
  // switch's SIZE, with the size of the screen before it, came after
  // and put the canvas back to that size, and the guest was told so:
  // gui at 640x480 drawn at the desktop's 800x600 when it took the
  // display and set its size between two drains (test-desktop on a
  // busy host, 2026-12-27)
  resized() {
    const s = this.sizeOut;
    if (s) { s[0][s[1] + 2] = this.w; s[0][s[1] + 3] = this.h; }
  }

  // an event into the ring, as event() sends one
  post(type, payload) {
    if (!this.mbox || !(this.evmask & MASK[type])) return;
    this.events++;
    if (!this.mbox.send(type, payload)) { this.dropped++; return; }
    if (type === EV.KEYDOWN) this.keys.add(payload[0]);
    else if (type === EV.KEYUP) this.keys.delete(payload[0]);
    if (this.irqOn) this.irqCount++;
  }

  // Take every command the guest has written.
  pull() {
    if (!this.mbox) return;
    let frames;
    try { frames = this.mbox.drain(); }
    catch { this.mbox.layout(); return; }          // a corrupt ring: start it over
    let presented = false;
    for (const f of frames) {
      if (f.type === CMD.BLIT8 || f.type === CMD.BLIT32) { this.blit8Checked(f.payload, f.type); continue; }
      if (f.type === CMD.CLIP) { const [x, y, w, h] = f.payload; this.unclipped = x <= 0 && y <= 0 && x + w >= this.w && y + h >= this.h; }
      else if (f.type === CMD.NOCLIP) this.unclipped = true;
      else if (f.type === CMD.CURSOR) this.cursor = f.payload[0] | 0;
      if (this.queued + this.queue.length + 2 + f.payload.length > QUEUE_LIMIT) { this.lostCommands++; continue; }
      this.queue.push(2 + f.payload.length, f.type);
      for (let i = 0; i < f.payload.length; i++) this.queue.push(f.payload[i]);
      this.commands++;
      if (f.type === CMD.PRESENT) { this.presents++; presented = true; }
    }
    // A finished frame goes out now, whichever CPU rang (the worker's
    // flushDisplay), not when CPU 0's slice ends: at 400 MHz a slice is
    // 6.4M cycles, 50 ms on a host running 130M a second, and the page,
    // which shows only the newest, saw every third frame a game made.
    if (presented && this.onPresent) this.onPresent();
  }

  // Everything queued since the last call, as one Int32Array of
  // [len, type, ...payload] frames, or null. The ring is emptied too, so
  // a guest that wrote frames and never rang still gets them drawn.
  drain() {
    this.pull();
    this.seal();
    if (!this.chunks.length) return null;
    const words = new Int32Array(this.queued);
    let at = 0;
    for (const c of this.chunks) { words.set(c, at); at += c.length; }
    this.chunks = []; this.queued = 0;
    this.sizeOut = null;
    return words;
  }

  // Words drain() handed out that the shared ring had no room for: they
  // go back at the front, ahead of anything queued since, so order holds.
  putBack(words) {
    if (!words.length) return;
    const c = words.slice();
    this.chunks.unshift(c); this.queued += c.length;
  }

  // Close off the commands queued so far as one chunk, keeping order with
  // the framebuffer frames that go between them.
  seal() {
    if (!this.queue.length) return;
    const c = Int32Array.from(this.queue);
    if (this.sizeOut && this.sizeOut[0] === this.queue) this.sizeOut = [c, this.sizeOut[1]];
    this.queue = [];
    this.chunks.push(c); this.queued += c.length;
  }

  // A framebuffer frame: w x h pixels from guest memory, copied now (the
  // guest may start the next frame the moment the store completes), and
  // queued behind every command written before it. The page draws it
  // scaled to the display and presents.
  flip(w, h) {
    const t0 = performance.now();
    try { this.flipInner(w, h); } finally { this.flipMs += performance.now() - t0; }
  }

  flipInner(w, h) {
    this.pull();
    if (!w || !h || !this.fbBase) return;
    // Copied as `lines` runs of `run` words, `pitch` bytes apart: rows for
    // row-major, columns for column-major.
    const mode = this.fbMode;
    const lines = mode ? w : h, run = mode ? h : w;
    const pitch = this.fbPitch || run * 4;
    const hm = h | (mode << 16);
    if ((this.fbBase & 3) || (pitch & 3)) return;
    // One run of memory, which the shared path hands on as it is; a
    // framebuffer that is not one (under C4IX's MMU a block's frames come
    // from anywhere, and the kernel may have found no run to make it one)
    // is copied a line at a time instead, each a page at a time
    // (arena.dmaRead), each page still the task's to read or its fault
    let base;
    try { base = this.arena.dma(this.fbBase, (lines - 1) * pitch + run * 4, false); }
    catch (e) { if (e !== FAULT) throw e; base = -2; }
    if (base !== -2 && (base < 0x1000 || base + (lines - 1) * pitch + run * 4 > this.arena.size)) return;
    const n = w * h;
    // Shared path: one copy into the triple buffer, and a small marker in
    // the command stream where the frame belongs.
    if (base !== -2 && this.fbShared && this.fbShared.publish(this.arena.i32, base, pitch, run, lines, w, hm)) {
      this.queue.push(4, CMD.FBREF, w, hm);
      this.flips++;
      return;
    }
    if (this.queued + this.queue.length + n + 4 > QUEUE_LIMIT) { this.lostCommands++; return; }
    const c = new Int32Array(4 + n);
    c[0] = 4 + n; c[1] = CMD.FB; c[2] = w; c[3] = hm;
    const i32 = this.arena.i32;
    for (let y = 0; y < lines; y++) {
      if (base === -2) {
        const b = this.arena.dmaRead((this.fbBase + y * pitch) >>> 0, run * 4);
        if (b.length < run * 4) return;
        c.set(new Int32Array(b.buffer, b.byteOffset, run), 4 + y * run);
        continue;
      }
      const row = (base + y * pitch) >> 2;
      c.set(i32.subarray(row, row + run), 4 + y * run);
    }
    this.seal();
    // A framebuffer frame covers the whole display, so one still waiting
    // with nothing after it is simply out of date: replace it.
    const last = this.chunks[this.chunks.length - 1];
    if (last && last[1] === CMD.FB) { this.chunks.pop(); this.queued -= last.length; this.skippedFlips = (this.skippedFlips | 0) + 1; }
    this.chunks.push(c); this.queued += c.length;
    this.flips++;
  }

  // BLIT8: an 8-bit image and its palette, read from guest memory now --
  // the guest may draw its next frame the moment the bell's store is done
  // -- and queued as 32-bit pixels in the command stream, in order.
  // A window's game or emulator draws in 8 bits; converting here costs
  // the guest nothing.
  // A BLIT8 the bell's store brought in is checked as that task's
  // (arena.dma, its fault); one the host drains on its own, against the
  // space that attached the ring, and dropped if that refuses it
  blit8Checked(p, type = CMD.BLIT8) {
    const a = this.arena;
    if (a.dmaCtx || !this.ringSpace) { this.blitOf(p, type); return; }
    if (!this.ringDma) this.ringDma = new DmaSpace(a);
    this.ringDma.ptbr = this.ringSpace;
    // (the pins: kernel mode's UDIR as the CPU at the device has it)
    this.ringDma.udir = a.kudir ? a.kudir() : a.udir;
    a.dmaCtx = this.ringDma;
    try { this.blitOf(p, type); }
    catch (e) { if (e !== FAULT) throw e; this.lostCommands++; }
    finally { a.dmaCtx = null; }
  }

  // The palette is read whole and the picture a row at a time, each a page
  // at a time as arena.dmaRead does: under C4IX's MMU a program's memory
  // is frames from anywhere, one run only by chance, and a compositor that
  // borrowed a game's canvas (SYS_MAPFROM) cannot have it made one. Each
  // page is still checked against the space at it, and a refusal is its
  // fault, as before. The pixels are looked up where they lie in memory,
  // not copied out first; with no MMU and no window in the way a row is
  // one run.
  blitOf(p, type) { if (type === CMD.BLIT32) this.blit32(p); else this.blit8(p); }

  // BLIT32: w x h pixels of 0x00RRGGBB at src, 4 bytes each whatever the
  // program's word (plan-native-windows: a 32-bit program's surface on a
  // 64-bit desktop needs no flag), read where they lie as blit8 reads its
  // bytes -- a page at a time through a space, a swapped page from the
  // host's copy -- and queued as RGB, which needs no palette. src and pitch
  // are whole pixels, so no page boundary splits one.
  blit32(p) {
    const [x, y, w, h, src, pitch, dw, dh] = p;
    const a = this.arena;
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || pitch < w * 4 || (src & 3) || (pitch & 3)) return;
    const n = w * h;
    if (this.queued + this.queue.length + 8 + n > QUEUE_LIMIT) { this.lostCommands++; return; }
    const c = new Int32Array(8 + n);
    c[0] = 8 + n; c[1] = CMD.RGB; c[2] = x; c[3] = y; c[4] = w; c[5] = h; c[6] = dw;
    c[7] = this.abgr ? (dh > 0 ? Math.min(dh, 0xffff) : 0) | RGB_ABGR : dh;
    const u8 = a.u8, size = a.size, abgr = this.abgr;
    for (let j = 0, k = 8; j < h; j++) {
      let va = (src + j * pitch) >>> 0, left = w * 4;
      const flat = !a.dmaCtx && !(a.uwin && va >= a.uwin);
      while (left > 0) {
        const r = flat ? left : Math.min(left, 4096 - (va & 4095));
        let buf = u8, at = flat ? va : a.dma(va, r, false, false);
        if (at < 0 || at + r > size) {
          if (flat) return;                  // past the end of memory
          const s = a.dmaSwapped(va);        // put out to swap: the host's copy
          if (!s) return;
          if (s.page) { buf = s.page; at = va & 4095; }
          else { for (let e = k + (r >> 2); k < e;) c[k++] = abgr ? 0xff000000 | 0 : 0; left -= r; va = (va + r) >>> 0; continue; }
        }
        if (!((buf.byteOffset + at) & 3)) {
          const v32 = new Int32Array(buf.buffer, buf.byteOffset + at, r >> 2);
          if (abgr) for (let i = 0; i < v32.length; i++) {
            const v = v32[i];
            c[k++] = 0xff000000 | ((v & 0xff) << 16) | (v & 0xff00) | ((v >> 16) & 0xff);
          }
          else for (let i = 0; i < v32.length; i++) c[k++] = v32[i] & 0xffffff;
        } else {
          for (const e = at + r; at < e; at += 4) {
            const v = buf[at] | (buf[at + 1] << 8) | (buf[at + 2] << 16);
            c[k++] = abgr ? 0xff000000 | ((v & 0xff) << 16) | (v & 0xff00) | ((v >> 16) & 0xff) : v;
          }
        }
        left -= r; va = (va + r) >>> 0;
      }
    }
    if (this.dropCovered && this.unclipped && x <= 0 && y <= 0 &&
        x + (dw > 0 ? dw : w) >= this.w && y + (dh > 0 ? dh : h) >= this.h) this.dropQueued();
    this.seal();
    this.chunks.push(c); this.queued += c.length;
    this.commands++;
  }

  blit8(p) {
    const [x, y, w, h, src, pitch, pal, dw, dh] = p;
    const a = this.arena;
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || pitch < w || (pal & 3)) return;
    const n = w * h;
    if (this.queued + this.queue.length + 8 + n > QUEUE_LIMIT) { this.lostCommands++; return; }
    const pb = a.dmaRead(pal, 1024);
    if (pb.length < 1024) return;
    const colours = new Int32Array(pb.buffer, pb.byteOffset, 256);
    let lut = colours;
    if (this.abgr) {
      lut = this.lut;
      for (let i = 0; i < 256; i++) {
        const v = colours[i];
        lut[i] = 0xff000000 | ((v & 0xff) << 16) | (v & 0xff00) | ((v >> 16) & 0xff);
      }
    }
    const c = new Int32Array(8 + n);
    c[0] = 8 + n; c[1] = CMD.RGB; c[2] = x; c[3] = y; c[4] = w; c[5] = h; c[6] = dw;
    c[7] = this.abgr ? (dh > 0 ? Math.min(dh, 0xffff) : 0) | RGB_ABGR : dh;
    const u8 = a.u8, size = a.size;
    for (let j = 0, k = 8; j < h; j++) {
      let va = (src + j * pitch) >>> 0;
      const flat = !a.dmaCtx && !(a.uwin && va >= a.uwin);
      for (let i = 0; i < w;) {
        const r = flat ? w : Math.min(w - i, 4096 - (va & 4095));
        let buf = u8, at = flat ? va : a.dma(va, r, false, false);
        if (at < 0 || at + r > size) {
          if (flat) return;                  // past the end of memory
          const s = a.dmaSwapped(va);        // put out to swap: the host's copy
          if (!s) return;
          if (s.page) { buf = s.page; at = va & 4095; }
          else { for (let e = k + r; k < e;) c[k++] = lut[0]; i += r; va = (va + r) >>> 0; continue; }
        }
        for (const e = at + r; at < e; at++) c[k++] = lut[buf[at]];
        i += r; va = (va + r) >>> 0;
      }
    }
    // a frame over the whole display, unclipped: whatever is queued
    // before it would only be drawn to be covered
    if (this.dropCovered && this.unclipped && x <= 0 && y <= 0 &&
        x + (dw > 0 ? dw : w) >= this.w && y + (dh > 0 ? dh : h) >= this.h) this.dropQueued();
    this.seal();
    this.chunks.push(c); this.queued += c.length;
    this.commands++;
  }

  // Drop every queued command but those setting state for later ones
  // (STATE): a frame that covers the display is next. The page would
  // draw them and cover them, or, behind (a background tab, a full
  // ring), would take them in with this one and show only this one.
  dropQueued() {
    this.seal();
    if (!this.chunks.length) return;
    const keep = [], s = this.sizeOut;
    let at = -1;
    for (const ch of this.chunks) {
      for (let i = 0; i < ch.length && ch[i] >= 2; i += ch[i]) {
        const t = ch[i + 1];
        if (s && ch === s[0] && i === s[1]) at = keep.length;
        if (STATE.has(t)) for (let k = 0; k < ch[i]; k++) keep.push(ch[i + k]);
        else if (t === CMD.RGB || t === CMD.FB || t === CMD.FBREF) this.coveredDrops++;
      }
    }
    this.chunks = keep.length ? [Int32Array.from(keep)] : [];
    this.queued = keep.length;
    this.sizeOut = at >= 0 ? [this.chunks[0], at] : null;
  }

  takeSizeRequest() {
    const r = this.sizeReq;
    this.sizeReq = null;
    return r;
  }

  // An event from the page: { kind, x, y, button, buttons, code, char, mods, w, h, dy, focus,
  // dx } -- a locked mouse's move carries dx and dy too: GUI_EV_REL for a
  // guest that asked for it, the move (x, y inside the display) for the rest
  event(m) {
    const x = m.x | 0, y = m.y | 0;
    let type, payload;
    switch (m.kind) {
      case 'move':
        if (m.locked && (this.evmask & MASK[EV.REL])) { type = EV.REL; payload = [m.dx | 0, m.dy | 0, m.buttons | 0]; }
        else { type = EV.MOVE; payload = [x, y, m.buttons | 0]; }
        break;
      case 'down':    type = EV.DOWN;    payload = [x, y, m.button | 0]; break;
      case 'up':      type = EV.UP;      payload = [x, y, m.button | 0]; break;
      case 'keydown':
        // Alt+Tab while the kernel watches for it (SWITCH): its, not the program's
        if ((m.code | 0) === KEY_TAB && (m.mods & MOD_ALT) && this.swArmed) { this.swReq = 1; this.swTab = 1; return; }
        type = EV.KEYDOWN; payload = [m.code | 0, m.char | 0, m.mods | 0]; break;
      case 'keyup':
        if ((m.code | 0) === KEY_TAB && this.swTab) { this.swTab = 0; return; }
        type = EV.KEYUP;   payload = [m.code | 0, m.char | 0, m.mods | 0]; break;
      case 'resize':  type = EV.RESIZE;  payload = [m.w | 0, m.h | 0]; this.w = m.w | 0; this.h = m.h | 0; break;
      case 'focus':   type = EV.FOCUS;   payload = [m.focus ? 1 : 0]; break;
      case 'wheel':   type = EV.WHEEL;   payload = [x, y, m.dy | 0]; break;
      default: return;
    }
    if (type <= EV.UP || type === EV.WHEEL || type === EV.REL) { this.mouseX = x; this.mouseY = y; }
    if (type === EV.MOVE || type === EV.REL) this.buttons = m.buttons | 0;
    if (type === EV.DOWN) this.buttons |= 1 << (m.button | 0);
    if (type === EV.UP) this.buttons &= ~(1 << (m.button | 0));
    this.post(type, payload);
  }

  irqPending() { return this.irqCount > 0; }
  irqTaken() { this.irqCount = 0; }

  stats() {
    return { w: this.w, h: this.h, attached: !!this.mbox, commands: this.commands,
             presents: this.presents, events: this.events, dropped: this.dropped,
             lostCommands: this.lostCommands, flips: this.flips, flipMs: Math.round(this.flipMs),
             coveredDrops: this.coveredDrops, screen: this.screen, switches: this.switches };
  }
}
