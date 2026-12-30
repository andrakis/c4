// test-gui.mjs - the display device, headless.
//
// Boots gui-demo.c4r on a machine with a GuiDevice fitted (no page: the
// command frames are decoded here), feeds it a mouse move, a click and
// two keys, and checks what comes out: RECT/TEXT/PRESENT frames, the
// text following the mouse, the events echoed to the console, and the
// program quitting on q.

import { readFileSync } from 'node:fs';
import { createMachine, boot } from '../boot.js';
import { STOP } from '../c4m.js';
import { GuiDevice, CMD, GUI, RGB_ABGR } from '../gui-device.js';

const IMG = new URL('../../src/c4bb/images/gui-demo.c4r', import.meta.url);
let fail = 0;
const check = (cond, what, extra = '') => {
  console.log(`test-gui: ${what} ${cond ? 'OK' : 'FAILED'}${!cond && extra ? '\n  ' + extra : ''}`);
  if (!cond) fail = 1;
};

const gui = new GuiDevice({ w: 640, h: 480 });
const out = [];
const vm = createMachine({ arenaMb: 16, gui, onByte: b => out.push(b) });
vm.dev.rxEof = true;
boot(vm, new Uint8Array(readFileSync(IMG)), ['gui-demo.c4r', '200']);

const counts = {};
const texts = [];
let presents = 0;
const decode = words => {
  for (let i = 0; i < words.length; i += words[i]) {
    const type = words[i + 1];
    counts[type] = (counts[type] || 0) + 1;
    if (type === CMD.PRESENT) presents++;
    if (type === CMD.TEXT) {
      const n = words[i + 6];
      let s = '';
      for (let k = 0; k < n; k++) s += String.fromCharCode((words[i + 7 + (k >> 2)] >>> ((k & 3) * 8)) & 0xff);
      texts.push({ x: words[i + 2], y: words[i + 3], s });
    }
  }
};
const text = () => Buffer.from(out).toString('latin1');

// Run slice by slice, as the Worker does, and inject events part way.
let r, slices = 0;
for (; slices < 10000; slices++) {
  r = vm.run(320000);
  const f = gui.drain();
  if (f) decode(f);
  if (r === STOP.HALT) break;
  if (presents === 5 && !gui.injected) {
    gui.injected = true;
    gui.event({ kind: 'move', x: 300, y: 200, buttons: 0 });
    gui.event({ kind: 'down', x: 300, y: 200, button: 0 });
    gui.event({ kind: 'up', x: 300, y: 200, button: 0 });
    gui.event({ kind: 'keydown', code: 75, char: 107, mods: 0 });   // k
  }
  if (presents === 20 && !gui.quit) {
    gui.quit = true;
    gui.event({ kind: 'keydown', code: 81, char: 113, mods: 0 });   // q
  }
}

check(r === STOP.HALT && vm.dev.status === 0, 'the demo exits cleanly', `stop ${r}, status ${vm.dev.status}`);
check(text().includes('gui: fitted, 640x480'), 'it sees the display', text());
check(counts[CMD.CLEAR] >= 20 && counts[CMD.RECT] >= 20 && counts[CMD.LINE] > 100, `it draws (${counts[CMD.CLEAR]} clears, ${counts[CMD.RECT]} rects, ${counts[CMD.LINE]} lines)`);
check(presents >= 20 && presents < 200, `it presents frames (${presents}) and quits on q before its limit`);
check(texts.some(t => t.s === 'hello from c4m' && t.x === 316 && t.y === 194), 'the text follows the mouse to (300,200)');
check(text().includes('gui: click at 300,200'), 'a click comes back to the program');
check(text().includes("gui: key 75 'k'") && text().includes("gui: key 81 'q'"), 'keys come back to the program');
check(gui.dropped === 0 && gui.lostCommands === 0, 'nothing dropped either way');

// ---- the framebuffer, and events by interrupt ------------------------
{
  const FB = new URL('../../src/c4bb/images/fb-demo.c4r', import.meta.url);
  const g = new GuiDevice({ w: 640, h: 480 });
  const o = [];
  const m = createMachine({ arenaMb: 16, gui: g, onByte: b => o.push(b) });
  m.dev.rxEof = true;
  boot(m, new Uint8Array(readFileSync(FB)), ['fb-demo.c4r', '100']);
  let flips = 0, first = null, sent = false, rr;
  for (let i = 0; i < 20000; i++) {
    rr = m.run(320000);
    const f = g.drain();
    if (f) for (let k = 0; k < f.length; k += f[k]) {
      if (f[k + 1] !== CMD.FB) continue;
      flips++;
      if (!first) first = f.slice(k, k + f[k]);
    }
    if (rr === STOP.HALT) break;
    if (flips >= 3 && !sent) {
      sent = true;
      g.event({ kind: 'move', x: 100, y: 60, buttons: 0 });
      g.event({ kind: 'keydown', code: 81, char: 113, mods: 0 });      // q
    }
  }
  const t = Buffer.from(o).toString('latin1');
  check(rr === STOP.HALT && m.dev.status === 0, 'fb-demo exits cleanly', t);
  check(first && first[2] === 320 && first[3] === 240, 'a framebuffer frame is 320x240');
  // frame 0 is a pure function of x and y (t = 0), crosshair aside
  const px = (x, y) => first[4 + y * 320 + x];
  const want = (x, y) => ((x & 255) << 16) | (((y + y) & 255) << 8) | ((x ^ y) & 255);
  check(first && px(10, 20) === want(10, 20) && px(300, 7) === want(300, 7) && px(160, 120) === 0xffffff,
        'its pixels are the ones the guest computed');
  const irq = /(\d+) event interrupts, (\d+) keys/.exec(t);
  check(irq && +irq[1] >= 1 && +irq[2] === 1, `events arrive by interrupt (${irq && irq[0]})`, t);
  check(flips < 100, `q ended it after ${flips} flips`);
}
// ---- BLIT8, made on the host -----------------------------------------
// A 40x8 picture at an address whose rows cross a page, and its palette:
// in the guest's colours (0x00RRGGBB), and with the page's abgr option
// in ImageData's order, flagged in dh; read in place, and read a page at
// a time through the window (arena.uwin, as kernel mode hands a device a
// user address), the same either way.
{
  const g = new GuiDevice({ w: 640, h: 480 });
  const m = createMachine({ arenaMb: 4, gui: g });
  const a = m.arena, src = 0x20000 - 100, pitch = 64, pal = 0x30000;
  for (let i = 0; i < 256; i++) a.i32[(pal >> 2) + i] = (i << 16) | ((255 - i) << 8) | (i ^ 0x5a);
  for (let y = 0; y < 8; y++) for (let x = 0; x < 40; x++) a.u8[src + y * pitch + x] = (x * 7 + y * 13) & 255;
  const want = (x, y) => { const i = (x * 7 + y * 13) & 255; return (i << 16) | ((255 - i) << 8) | (i ^ 0x5a); };
  const abgr = v => (0xff000000 | ((v & 0xff) << 16) | (v & 0xff00) | ((v >> 16) & 0xff)) | 0;
  const one = (dev, s) => { dev.blit8([5, 6, 40, 8, s, pitch, pal, 80, 16]); const f = dev.drain(); return f; };
  let f = one(g, src);
  let ok = f && f[1] === CMD.RGB && f[4] === 40 && f[5] === 8 && f[7] === 16;
  for (let y = 0; ok && y < 8; y++) for (let x = 0; x < 40; x++) if (f[8 + y * 40 + x] !== want(x, y)) { ok = false; break; }
  check(ok, 'BLIT8 comes out as 0x00RRGGBB pixels by default');
  const g2 = new GuiDevice({ w: 640, h: 480, abgr: true });
  g2.attach(m);
  f = one(g2, src);
  ok = f && f[1] === CMD.RGB && f[7] === (16 | RGB_ABGR);
  for (let y = 0; ok && y < 8; y++) for (let x = 0; x < 40; x++) if (f[8 + y * 40 + x] !== abgr(want(x, y))) { ok = false; break; }
  check(ok, 'with abgr, in ImageData order and flagged');
  a.uwin = 0x100000;                     // the window: user address uwin + off is off
  const f2 = one(g2, a.uwin + src);
  a.uwin = 0;
  check(f2 && f2.length === f.length && f2.every((v, i) => v === f[i]), 'read a page at a time, the same pixels');
}

// ---- BLIT32, made on the host (plan-native-windows N1) -----------------
// A 40x8 surface of 32-bit pixels (0x00RRGGBB, junk in the top byte) whose
// rows cross a page: out as RGB pixels, top byte gone; in the page's order
// with abgr; read a page at a time through the window the same; a part of it
// (a damaged rectangle) by its own src and size; drawn scaled when asked; and
// refused when src or pitch is not whole pixels, or the pitch is short.
{
  const g = new GuiDevice({ w: 640, h: 480 });
  const m = createMachine({ arenaMb: 4, gui: g });
  const a = m.arena, src = 0x20000 - 160, pitch = 48 * 4;
  const px = (x, y) => (((x * 7 + y * 13) & 255) << 16) | ((x * 3) << 8) | (y * 29 & 255);
  for (let y = 0; y < 8; y++) for (let x = 0; x < 40; x++) a.i32[(src + y * pitch + x * 4) >> 2] = px(x, y) | (0x5a << 24);
  const abgr = v => (0xff000000 | ((v & 0xff) << 16) | (v & 0xff00) | ((v >> 16) & 0xff)) | 0;
  const one = (dev, p) => { dev.blit32(p); return dev.drain(); };
  let f = one(g, [5, 6, 40, 8, src, pitch, 0, 0]);
  let ok = f && f[1] === CMD.RGB && f[2] === 5 && f[3] === 6 && f[4] === 40 && f[5] === 8 && f[6] === 0 && f[7] === 0;
  for (let y = 0; ok && y < 8; y++) for (let x = 0; x < 40; x++) if (f[8 + y * 40 + x] !== px(x, y)) { ok = false; break; }
  check(ok, 'BLIT32 comes out as RGB, 0x00RRGGBB, the top byte dropped');
  check((g.read32(GUI.CAPS) & 128) === 128, 'CAPS says BLIT32 (128)');
  const g2 = new GuiDevice({ w: 640, h: 480, abgr: true });
  g2.attach(m);
  const f1 = one(g2, [5, 6, 40, 8, src, pitch, 80, 16]);
  ok = f1 && f1[1] === CMD.RGB && f1[6] === 80 && f1[7] === (16 | RGB_ABGR);
  for (let y = 0; ok && y < 8; y++) for (let x = 0; x < 40; x++) if (f1[8 + y * 40 + x] !== abgr(px(x, y))) { ok = false; break; }
  check(ok, 'with abgr, in ImageData order, scaled as asked and flagged');
  a.uwin = 0x100000;
  const f2 = one(g2, [5, 6, 40, 8, a.uwin + src, pitch, 80, 16]);
  a.uwin = 0;
  check(f2 && f2.length === f1.length && f2.every((v, i) => v === f1[i]), 'read a page at a time, the same pixels');
  // a damaged rectangle: columns 10-29 of rows 2-5, by its own src
  const f3 = one(g, [15, 8, 20, 4, src + 2 * pitch + 10 * 4, pitch, 0, 0]);
  ok = f3 && f3[4] === 20 && f3[5] === 4;
  for (let y = 0; ok && y < 4; y++) for (let x = 0; x < 20; x++) if (f3[8 + y * 20 + x] !== px(x + 10, y + 2)) { ok = false; break; }
  check(ok, 'a part of a surface by its own src and size');
  const refused = [[0, 0, 40, 8, src + 2, pitch, 0, 0], [0, 0, 40, 8, src, pitch + 2, 0, 0], [0, 0, 40, 8, src, 39 * 4, 0, 0], [0, 0, 0, 8, src, pitch, 0, 0]];
  check(refused.every(p => { const r = one(g, p); return !r || !r.length; }), 'refused: src or pitch not whole pixels, a short pitch, no width');
}

// ---- frames that would only be covered -------------------------------
// With dropCovered, a BLIT8 over the whole display drops what is queued
// before it but the state (CLIP, NOCLIP, IMGDEF, SIZE, CURSOR); one that
// does not cover it, or comes inside a narrower clip, drops nothing.
{
  const g = new GuiDevice({ w: 320, h: 200, abgr: true, dropCovered: true });
  const m = createMachine({ arenaMb: 4, gui: g });
  const pal = 0x30000, src = 0x20000;
  const types = f => { const t = []; for (let i = 0; f && i < f.length; i += f[i]) t.push(f[i + 1]); return t.join(','); };
  const queue = (...cmds) => { for (const c of cmds) g.queue.push(c.length + 1, ...c); };
  queue([CMD.RECT, 0, 0, 10, 10, 1], [CMD.CURSOR, 2], [CMD.PRESENT]);
  g.blit8([0, 0, 160, 100, src, 160, pal, 320, 200]);
  queue([CMD.PRESENT]);
  g.blit8([0, 0, 160, 100, src, 160, pal, 320, 200]);
  queue([CMD.PRESENT]);
  check(types(g.drain()) === `${CMD.CURSOR},${CMD.RGB},${CMD.PRESENT}` && g.coveredDrops === 1,
        'a frame over the display replaces what was queued, but the state');
  queue([CMD.RECT, 0, 0, 10, 10, 1], [CMD.PRESENT]);
  g.blit8([10, 0, 160, 100, src, 160, pal, 300, 200]);
  check(types(g.drain()) === `${CMD.RECT},${CMD.PRESENT},${CMD.RGB}`, 'one that does not cover it keeps it');
  g.queue.push(6, CMD.CLIP, 0, 0, 100, 100);
  g.unclipped = false;                   // as pull() leaves it after that CLIP from the ring
  queue([CMD.RECT, 0, 0, 10, 10, 1]);
  g.blit8([0, 0, 160, 100, src, 160, pal, 320, 200]);
  check(types(g.drain()) === `${CMD.CLIP},${CMD.RECT},${CMD.RGB}`, 'nor one inside a narrower clip');
}

// ---- a size set just after a screen switch ------------------------------
// A switch (GUI_SCREEN) queues the new screen's SIZE, the display's size
// then; a program that sets its own before the queue is drained has that
// size sent, not the one before it -- the page sized the canvas back to
// the desktop's 800x600 under gui's 640x480, which was told so (the
// desktop's test on a busy host, 2026-12-27). Once drained, a size goes
// as a size asked for (takeSizeRequest), and what was handed out stays.
{
  const g = new GuiDevice({ w: 800, h: 600 });
  const sizes = f => { const s = []; for (let i = 0; f && i < f.length; i += f[i]) if (f[i + 1] === CMD.SIZE) s.push(f[i + 2] + 'x' + f[i + 3]); return s.join(' '); };
  g.write32(GUI.SCREEN, 1); g.write32(GUI.W, 640); g.write32(GUI.H, 480);
  check(sizes(g.drain()) === '640x480' && g.w === 640 && g.h === 480, 'a size set after a screen switch is the size it sends');
  g.write32(GUI.SCREEN, 0);
  const back = g.drain();
  g.write32(GUI.W, 1024); g.write32(GUI.H, 768);
  check(sizes(back) === '800x600' && sizes(g.drain()) === '' && JSON.stringify(g.takeSizeRequest()) === '{"w":1024,"h":768}',
        'one set after the drain goes as a size asked for, and what was drained stays');
  g.write32(GUI.SCREEN, 2); g.seal(); g.queue.push(2, CMD.PRESENT); g.write32(GUI.W, 320); g.write32(GUI.H, 200);
  check(sizes(g.drain()) === '320x200', 'and so with the switch already closed off in a chunk');
}

// ---- a command over half the ring, with the ring's head in its middle ----
// gui-wrap.c steers the head to where the command cannot fit before the
// end and the wrap and the command are more than the ring, twelve times:
// gui_frame dropped each of them before c9681e6 (the desktop's picture
// at 1024x768 with 8-byte words). All twelve must reach the display.
{
  const g = new GuiDevice({ w: 320, h: 200 });
  const o = [];
  const m = createMachine({ arenaMb: 4, gui: g, onByte: b => o.push(b) });
  m.dev.rxEof = true;
  boot(m, new Uint8Array(readFileSync(new URL('../../src/c4bb/images/gui-wrap.c4r', import.meta.url))), ['gui-wrap.c4r']);
  let rr, defs = 0;
  const count = f => { for (let i = 0; f && i < f.length; i += f[i]) if (f[i + 1] === CMD.IMGDEF && f[i + 3] === 20 && f[i + 4] === 15) defs++; };
  for (let s = 0; s < 1000; s++) { rr = m.run(320000); count(g.drain()); if (rr === STOP.HALT) break; }
  const t = Buffer.from(o).toString('latin1');
  check(rr === STOP.HALT && m.dev.status === 0 && t.includes('gui-wrap: 12 of 12 sent') && defs === 12,
        `commands over half the ring, sent mid-ring: all 12 reach the display (${defs})`, t);
}

process.exit(fail);
