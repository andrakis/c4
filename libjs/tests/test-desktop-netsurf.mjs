// test-desktop-netsurf.mjs - NetSurf on the C4IX desktop, in an app window of
// its own (ports/netsurf/frontends/c4ix; plan-native-windows N7), headless,
// node with the display decoded here.
//
// NetSurf is started from the desktop's Terminal, in the background, on a
// page of the test's. What the display draws from NetSurf's memory (RGB, the
// device's answer to BLIT32) is kept as a picture of the screen, so the
// page's colours can be read where they are drawn. Checked: its window,
// titled by the page, with its menu bar (File, Edit, View, Navigate, Help),
// its toolbar's address field, its status line and its scroll bar; the page
// drawn in the pane; Navigate > Back greyed with no history; a click on a link
// loads the other page (title, field, pixels) and Back is no longer grey;
// the wheel scrolls the page (the rows drawn again, further down); a resize
// lays it out again at the new width; Back on the toolbar and Alt+Right go
// back and forward; the right button's menu opens the link in a new window,
// which Ctrl+W closes; Ctrl+L and a location typed; idle, it draws nothing and runs almost nothing (System
// Monitor's Interval); File > Quit closes its window and leaves no task.
// Then N8's: tabs (Ctrl+T, the tabs' row, one picked, Ctrl+Tab, Ctrl+W, a
// link's middle click in a tab behind); a download of what it cannot show,
// to ~/Downloads, and Save Link As, each the same bytes as the file, and
// the Downloads window listing them; a bookmark, and the Bookmarks, Global
// History and Local History windows drawn; Settings, a form of four pages,
// its home page written to ~/.netsurf/Choices and kept when NetSurf starts
// again, with the bookmark. Then from Go > Accessories, as a person starts
// it: its own window, on that home page; Ctrl+Q, and no task left.
//
// NS_BUILD: a folder with c4ix-netsurf.c4r built from this tree (as
// ~/gate/natwin/n7/n7build.sh makes it), put on the disk over the images'
// own; without it the images' is used. NS_DESKTOP: a folder with this
// tree's c4ix-desktop.c4r, libc4ix.c4s and libgui.c4s (n2build.sh), the
// same. MB (default 160), DBASE.
//
//   node libjs/tests/test-desktop-netsurf.mjs

import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { createMachine, boot } from '../boot.js';
import { STOP } from '../c4m.js';
import { GuiDevice, CMD } from '../gui-device.js';
import { typeBytes } from '../keys.js';
import { fileURLToPath } from 'node:url';

const TREE = fileURLToPath(new URL('../../', import.meta.url));
const ROOT = process.env.IMAGES || join(TREE, 'src/c4bb/images/');
const BUILD = process.env.NS_BUILD;
const MB = Number(process.env.MB || 160);
const RealDate = Date, BASE = Number(process.env.DBASE || 1798700000000);
let vm = null;
const now = () => BASE + (vm ? Math.floor(vm.dev.simMs()) : 0);
globalThis.Date = class extends RealDate {
  constructor(...a) { if (a.length) super(...a); else super(now()); }
  static now() { return now(); }
};
let fail = 0;
const t0 = RealDate.now();
const check = (cond, what, extra = '') => {
  console.log(`test-desktop-netsurf: ${what} ${cond ? 'OK' : 'FAILED'}${!cond && extra ? '\n  ' + String(extra).slice(-1500) : ''}`);
  if (!cond) fail = 1;
  return cond;
};

const index = JSON.parse(readFileSync(join(ROOT, 'disk/index.json'), 'utf8'));
class LazyDisk extends Map {
  constructor(idx) { super(); this.sizes = new Map(idx.map(e => [e[0], e[1]])); }
  has(n) { return super.has(n) || this.sizes.has(n); }
  get(n) {
    if (super.has(n)) return super.get(n);
    if (!this.sizes.has(n)) return undefined;
    const b = new Uint8Array(readFileSync(join(ROOT, 'disk', n)));
    super.set(n, b);
    return b;
  }
  // a file in place of the images' own, its size with it
  put(n, b) { super.set(n, b); if (this.sizes.has(n)) this.sizes.set(n, b.length); }
}
const files = new LazyDisk(index);
if (!files.has('c4ix-netsurf.c4r')) { console.log('test-desktop-netsurf: the images have no NetSurf (make c4bb-images)'); process.exit(1); }
if (BUILD) {
  files.put('c4ix-netsurf.c4r', new Uint8Array(readFileSync(join(BUILD, 'c4ix-netsurf.c4r'))));
  // the size the VFS takes the lazy file at (c4ix.sizes)
  const lines = new TextDecoder().decode(files.get('c4ix.sizes')).split('\n');
  const k = lines.findIndex(l => l.endsWith(' c4ix-netsurf.c4r'));
  if (k >= 0) lines[k] = `${files.get('c4ix-netsurf.c4r').length} c4ix-netsurf.c4r`;
  files.put('c4ix.sizes', new TextEncoder().encode(lines.join('\n')));
}
if (process.env.NS_DESKTOP) {
  const D = process.env.NS_DESKTOP;
  const lines = new TextDecoder().decode(files.get('c4ix.sizes')).split('\n');
  for (const [n, f] of [['c4ix-desktop.c4r', 'c4ix-desktop.c4r'], ['c4ix-libc4ix.c4s', 'libc4ix.c4s'], ['c4ix-libgui.c4s', 'libgui.c4s']]) {
    files.put(n, new Uint8Array(readFileSync(join(D, f))));
    const k = lines.findIndex(l => l.endsWith(' ' + n));
    if (k >= 0) lines[k] = `${files.get(n).length} ${n}`;
  }
  files.put('c4ix.sizes', new TextEncoder().encode(lines.join('\n')));
}
// the pages: A, a red block and a blue link to B; B, yellow for 400 rows, then green
const enc = s => new TextEncoder().encode(s);
files.set('nstest-a.html', enc('<html><head><title>Page A</title></head><body style="margin:0;background:#ffffff">' +
  '<div style="width:200px;height:80px;background:#ff0000"></div>' +
  '<a href="nstest-b.html" style="display:block;width:300px;height:60px;background:#0000ff;color:#ffffff">Go to page B</a>' +
  '<a href="nstest.png" style="display:block;width:300px;height:40px;background:#00ffff">Download</a>' +
  '</body></html>\n'));
// what it downloads: 4,096 bytes no image (a PNG this build cannot show)
const blob = new Uint8Array(4096);
for (let k = 0, v = 7; k < blob.length; k++) { v = (v * 1103515245 + 12345) >>> 0; blob[k] = v >>> 24; }
files.set('nstest.png', blob);
files.set('nstest-b.html', enc('<html><head><title>Page B</title></head><body style="margin:0;background:#ffffff">' +
  '<div style="height:400px;background:#ffff00"></div><div style="height:2000px;background:#00ff00"></div>' +
  '</body></html>\n'));
const store = new Map();
const drives = [{ files, writable: false, sink: null },
  { files: store, writable: true, sink: (n, b) => store.set(n, b), remove: n => store.delete(n) }];
const SW = 800, SH = 600, TASK_H = 30;
const gui = new GuiDevice({ w: SW, h: SH });
const out = [];
vm = createMachine({ arenaMb: MB, mmu: true, gui, drives, onByte: b => out.push(b) });
boot(vm, new Uint8Array(readFileSync(join(ROOT, 'c4ix32.c4r'))), ['c4ix32.c4r']);
const consoleText = () => Buffer.from(out).toString('latin1');

// The screen's strings (a partial frame's laid over the last, as
// test-desktop keeps them), each with its colour; every picture drawn from a
// program's memory (the device's RGB) and, laid on a picture of the screen,
// its pixels
let frame = [], cur = [], partial = false, gen = 0, clip = null;
let rgbs = [];
const screen = new Uint32Array(SW * SH);
const within = (r, x, y) => x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
const cutr = (a, b) => {
  const x = Math.max(a.x, b.x), y = Math.max(a.y, b.y);
  return { x, y, w: Math.min(a.x + a.w, b.x + b.w) - x, h: Math.min(a.y + a.h, b.y + b.h) - y };
};
const pump = () => {
  const words = gui.drain();
  for (let i = 0; words && i < words.length; i += words[i]) {
    const t = words[i + 1];
    if (t === CMD.CLEAR) { cur = []; partial = false; }
    if (t === CMD.CLIP) clip = { x: words[i + 2], y: words[i + 3], w: words[i + 4], h: words[i + 5] };
    if (t === CMD.NOCLIP) clip = null;
    if (t === CMD.RECT) {
      const r = { x: words[i + 2], y: words[i + 3], w: words[i + 4], h: words[i + 5] };
      const v = clip ? cutr(r, clip) : r;
      if (partial && v.w > 0 && v.h > 0) cur = cur.filter(s => s.gen === gen || !within(v, s.x, s.y));
    }
    if (t === CMD.TEXT2) {
      const n = words[i + 8];
      let s = '';
      for (let k = 0; k < n; k++) s += String.fromCharCode((words[i + 9 + (k >> 2)] >>> ((k & 3) * 8)) & 0xff);
      if (!partial || !clip || within(clip, words[i + 2], words[i + 3])) cur.push({ x: words[i + 2], y: words[i + 3], rgb: words[i + 4] >>> 0, s, gen });
    }
    if (t === CMD.PRESENT) { frame = cur.slice(); gen++; partial = true; }
    if (t === CMD.RGB) {
      const x = words[i + 2], y = words[i + 3], w = words[i + 4], h = words[i + 5], dw = words[i + 6], dh = words[i + 7] & 0xffff;
      rgbs.push({ x, y, w, h, dw, dh });
      if ((dw === 0 || dw === w) && (dh === 0 || dh === h))
        for (let r = 0; r < h; r++) for (let c = 0; c < w; c++) {
          const sx = x + c, sy = y + r;
          if (sx >= 0 && sy >= 0 && sx < SW && sy < SH) screen[sy * SW + sx] = words[i + 8 + r * w + c] & 0xffffff;
        }
    }
  }
};
let halted = false;
const run = () => { const r = vm.run(2e6); if (r === STOP.HALT || vm.dev.halted) halted = true; pump(); };
const until = (cond, budget = 400) => { for (let i = 0; i < budget && !halted; i++) { if (cond()) return true; run(); } return cond(); };
const settle = (n = 60) => until(() => false, n);
const sh = cmd => {
  const c0 = consoleText().length;
  typeBytes(vm, new TextEncoder().encode(cmd + '\n'));
  until(() => /c4ix@c4ix:\/\$ ?$/.test(consoleText().slice(c0).trimEnd() + ' '), 3000);
};
const ev = e => { gui.event(e); vm.run(3e5); pump(); };
const key = (ch, mods = 0, code) => {
  const named = { '\n': 13, ESC: 27, '.': 190, ',': 188, '-': 189, '/': 191, ':': 186 };
  const c = code ?? named[ch] ?? ch.toUpperCase().charCodeAt(0);
  const chr = ch === '\n' ? 10 : ch.length === 1 ? ch.charCodeAt(0) : 0;
  ev({ kind: 'keydown', code: c, char: chr, mods });
  ev({ kind: 'keyup', code: c, char: chr, mods });
  // the modifier let go too (the desktop takes them from the keys: a click
  // after Ctrl+W would be a Ctrl+click)
  if (mods) ev({ kind: 'keyup', code: mods & 2 ? 17 : mods & 4 ? 18 : 16, char: 0, mods: 0 });
};
const type = s => { for (const ch of s) key(ch); };
const move = (x, y) => ev({ kind: 'move', x, y, buttons: 0 });
const click = (x, y, button = 0) => { move(x, y); ev({ kind: 'down', x, y, button }); ev({ kind: 'up', x, y, button }); };
const textOf = s => frame.filter(t => t.s.trimEnd() === s);
const clickText = (s, first) => { const all = textOf(s); const t = first ? all[0] : all.pop(); if (t) click(t.x + 5, t.y + 5); return !!t; };
const has = re => frame.some(t => typeof re === 'string' ? t.s.trimEnd() === re : re.test(t.s));
const taskBtn = re => { const t = frame.filter(x => x.y >= SH - TASK_H && re.test(x.s.trimEnd())).pop(); if (t) click(t.x + 5, t.y + 5); return !!t; };
const bad = () => /page fault|killed|panic|nothing is at/.test(consoleText());
const badLines = () => consoleText().split('\n').filter(l => /page fault|killed|panic|nothing is at/.test(l)).join('\n');
const screenText = () => frame.map(t => t.s.trimEnd()).filter(Boolean).join(' | ');
const hex = v => '#' + v.toString(16).padStart(6, '0');
const RED = 0xff0000, BLUE = 0x0000ff, YELLOW = 0xffff00, GREEN = 0x00ff00;

check(until(() => consoleText().includes('c4ix@c4ix:/$'), 3000), `C4IX boots in ${MB} MB, MMU on`);
const unpack = (/unpacking c4ix-root\.tgz in the background as task (\d+)/.exec(consoleText()) || [])[1];
if (unpack) sh(`wait ${unpack}`);
sh('mkdir /etc');
sh('echo scheme 0 bg -1 wall 1 saver 0 wait 5 > /etc/desktop.cfg');
sh('cp nstest-a.html /tmp/nstest-a.html');
sh('cp nstest-b.html /tmp/nstest-b.html');
sh('cp nstest.png /tmp/nstest.png');
// a home of its own: ~/.netsurf and ~/Downloads under it
sh('mkdir -p /tmp/home');
sh('export HOME=/tmp/home');
typeBytes(vm, new TextEncoder().encode('desktop\n'));
check(until(() => consoleText().includes('desktop: running on the display'), 3000), 'the desktop starts', consoleText().slice(-600));
check(until(() => has(/c4ix@c4ix:\/\$/), 1500), 'its Terminal has a prompt', screenText());

// ---- its window: the page, the menus, the toolbar, the status line ----
let r0 = rgbs.length;
const s0 = RealDate.now();
type('netsurf -w 560 -h 380 file:///tmp/nstest-a.html &\n');
check(until(() => has(/^File$/) && has(/^Navigate$/) && has(/^Help$/), 6000) && !bad(),
  'NetSurf opens a window of its own, with its menu bar', screenText() + '\n' + badLines() + consoleText().slice(-400));
check(until(() => has(/^Page A - NetSurf$/), 6000), 'titled by its page', screenText());
// the pane: the biggest picture drawn from its memory since
const pane = () => rgbs.slice(r0).reduce((a, r) => (r.w * r.h > a.w * a.h ? r : a), { x: 0, y: 0, w: 0, h: 0 });
const px = (x, y) => { const p = pane(); return screen[(p.y + y) * SW + p.x + x]; };
const lastPane = () => rgbs.filter(r => r.w >= 500 && r.h >= 200).pop() || { x: 0, y: 0, w: 0, h: 0 };
const qx = (x, y) => { const p = lastPane(); return screen[(p.y + y) * SW + p.x + x]; };
// a line of the Terminal's, run there, and a word it says when it is true
// (FOCUS: the Terminal brought to the front first; not when it is there,
// as its taskbar button would minimise it)
const shellSays = (cmd, word, focus = true) => {
  if (focus) { taskBtn(/^Terminal/); settle(20); }
  type(cmd + ' && echo ' + word + '\n');
  return until(() => has(word), 900);
};
check(until(() => px(10, 10) === RED && px(10, 100) === BLUE, 3000), 'the page is drawn in it, from its memory (BLIT32): the red block, the blue link',
  JSON.stringify(pane()) + ' ' + hex(px(10, 10)) + ' ' + hex(px(10, 100)));
console.log(`test-desktop-netsurf: (page A drawn after ${((RealDate.now() - s0) / 1000).toFixed(1)} s)`);
check(has(/^Edit$/) && has(/^View$/), 'File, Edit, View, Navigate and Help', screenText());
check(until(() => has('file:///tmp/nstest-a.html'), 600), 'its address field shows the page', screenText());
let P = pane();
check(P.w > 500 && P.w < 560 && P.h > 280 && P.h < 352, `the pane is the window less the toolbar, status line and scroll bar (${P.w}x${P.h})`, JSON.stringify(P));
const cx = P.x, cy = P.y - 28;              // the client area's corner: the toolbar above the pane
settle(30);

// ---- Navigate: Back greyed, with nothing to go back to ----
const greyOf = label => { const t = textOf(label).pop(); return t ? t.rgb : -1; };
clickText('Navigate', true);
check(until(() => has(/^Back$/) && has(/^Home$/), 600), 'the Navigate menu drops down', screenText());
const homeRgb = greyOf('Home'), backRgb0 = greyOf('Back');
check(backRgb0 !== -1 && backRgb0 !== homeRgb, `with Back greyed (${hex(backRgb0)}, Home ${hex(homeRgb)})`, screenText());
key('ESC');
settle(20);

// ---- a link clicked: the other page ----
r0 = rgbs.length;
click(P.x + 50, P.y + 110);
check(until(() => has(/^Page B - NetSurf$/), 6000), 'a click on the link loads page B: the title', screenText());
check(until(() => has('file:///tmp/nstest-b.html'), 600), 'the field', screenText());
check(until(() => px(10, 10) === YELLOW, 3000), 'and its yellow is drawn', hex(px(10, 10)));
settle(30);
clickText('Navigate', true);
until(() => has(/^Back$/), 600);
const backRgb1 = greyOf('Back');
check(backRgb1 === homeRgb, `Back is no longer greyed (${hex(backRgb1)})`, screenText());
key('ESC');
settle(20);

// ---- the wheel ----
P = pane();
ev({ kind: 'wheel', x: P.x + 100, y: P.y + 100, dy: 12 });
check(until(() => px(10, 10) === GREEN && px(10, P.h - 5) === GREEN, 3000), 'the wheel scrolls it: the top is green now (12 steps, 480 rows)', hex(px(10, 10)));
ev({ kind: 'wheel', x: P.x + 100, y: P.y + 100, dy: -3 });
check(until(() => px(10, 10) === YELLOW && px(10, 150) === GREEN, 3000), 'and back up 3: yellow at the top, green further down', hex(px(10, 10)) + ' ' + hex(px(10, 150)));
settle(30);

// ---- resized: laid out at the new width ----
const gx = cx + 560 - 3, gy = cy + 380 - 3;
r0 = rgbs.length;
move(gx, gy); ev({ kind: 'down', x: gx, y: gy, button: 0 });
move(gx + 40, gy + 20); move(gx + 80, gy + 40);
ev({ kind: 'up', x: gx + 80, y: gy + 40, button: 0 });
check(until(() => pane().w === P.w + 80 && pane().h === P.h + 40, 3000), `dragged 80x40 bigger, it draws a pane that size (${pane().w}x${pane().h})`, JSON.stringify(rgbs.slice(r0).slice(-6)));
check(until(() => px(P.w + 60, 10) === YELLOW || px(P.w + 60, 10) === GREEN, 3000), 'the page laid out across the new width', hex(px(P.w + 60, 10)));
P = pane();
settle(30);

// ---- Back and Forward ----
r0 = rgbs.length;
click(cx + 4 + 13, cy + 14);                 // the toolbar's first button
check(until(() => has(/^Page A - NetSurf$/), 6000), 'Back on the toolbar: page A again', screenText());
check(until(() => px(10, 10) === RED, 3000), 'drawn', hex(px(10, 10)));
settle(30);

// ---- the right button's menu: the link in a new window ----
click(P.x + 50, P.y + 110, 2);
check(until(() => has(/^Open Link in New Window$/) && has(/^Copy Link$/) && has(/^Reload$/), 600), 'a right click on the link: its menu, the link\'s and the page\'s', screenText());
clickText('Open Link in New Window');
check(until(() => has(/^Page B - NetSurf$/) && has(/^Page A - NetSurf$/), 6000), 'Open Link in New Window: a second window, on page B', screenText());
settle(30);
key('w', 2);                                 // Ctrl+W, the new window's (it has the keys)
check(until(() => !has(/^Page B - NetSurf$/) && has(/^Page A - NetSurf$/), 3000), 'Ctrl+W closes it, the first left', screenText());
// (the first has the focus again: its taskbar button would minimise it)
if (!has(/^Navigate$/)) taskBtn(/^Page A - NetSurf$/);
settle(30);
r0 = rgbs.length;
r0 = rgbs.length;
key('', 4, 39);                              // Alt+Right
check(until(() => has(/^Page B - NetSurf$/), 6000), 'Alt+Right: forward to page B', screenText());
settle(30);

// ---- a location typed ----
r0 = rgbs.length;
key('l', 2);                                 // Ctrl+L: the field, empty, has the keys
settle(20);
type('file:///tmp/nstest-a.html\n');
check(until(() => has(/^Page A - NetSurf$/), 6000), 'Ctrl+L, a location typed and Enter: page A', screenText());
check(until(() => px(10, 10) === RED, 3000), 'drawn', hex(px(10, 10)));
settle(60);

// ---- tabs (N8) ----
key('t', 2);                                 // Ctrl+T: a tab on the home page
check(until(() => has(/^Welcome to NetSurf - NetSurf$/) && has(/^Page A$/) && has(/^Welcome to NetSurf$/), 6000),
  'Ctrl+T: a new tab, in front, on the home page, and the tabs\' row: Page A, Welcome to NetSurf', screenText());
settle(30);
clickText('Page A');
check(until(() => has(/^Page A - NetSurf$/), 600), 'Page A\'s tab picked: its title', screenText());
check(until(() => qx(10, 10) === RED && qx(10, 100) === BLUE, 3000), 'and its page drawn, under the tabs', hex(qx(10, 10)) + ' ' + JSON.stringify(lastPane()));
key('', 2, 9);                               // Ctrl+Tab
check(until(() => has(/^Welcome to NetSurf - NetSurf$/), 600), 'Ctrl+Tab: the next tab', screenText());
key('w', 2);                                 // Ctrl+W
check(until(() => has(/^Page A - NetSurf$/) && !has(/^Welcome to NetSurf$/), 900), 'Ctrl+W closes the tab: one left, and no tabs\' row', screenText());
settle(30);
{ const p = lastPane(); click(p.x + 50, p.y + 110, 1); }   // the middle button on the link
check(until(() => has(/^Page B$/) && has(/^Page A$/), 6000), 'a middle click on the link: page B in a tab of its own', screenText());
check(has(/^Page A - NetSurf$/), 'behind: page A still in front', screenText());
clickText('Page B');
check(until(() => has(/^Page B - NetSurf$/) && qx(10, 10) === YELLOW, 3000), 'picked, page B is drawn', hex(qx(10, 10)));
key('w', 2);
check(until(() => has(/^Page A - NetSurf$/) && !has(/^Page B$/), 900), 'and closed', screenText());
settle(60);

// ---- downloads (N8) ----
r0 = rgbs.length;
{ const p = lastPane(); click(p.x + 50, p.y + 160); }      // the third link: what it cannot show
check(until(() => has(/^Downloads$/) && has(/^nstest\.png$/), 6000), 'what it cannot show is downloaded: the Downloads window lists it', screenText());
check(until(() => has(/^4,096 bytes, saved to .*\/Downloads\/nstest\.png$/), 3000), 'saved to ~/Downloads, 4,096 bytes', screenText());
check(shellSays('cmp /tmp/nstest.png $HOME/Downloads/nstest.png', 'DL-SAME-1'), 'the same bytes as the file', screenText());
// (and the check can fail: a file that differs says nothing)
type('cmp /tmp/nstest.png /tmp/nstest-a.html && echo NEVER-SAID\n');
settle(60);
check(!has('NEVER-SAID') && has(/\/tmp\/home\/Downloads\/nstest\.png$/), 'a file that differs: cmp fails, and it went to $HOME/Downloads', screenText());
taskBtn(/^Page A - NetSurf$/);
settle(30);
{ const p = lastPane(); click(p.x + 50, p.y + 110, 2); }
check(until(() => has(/^Save Link As\.\.\.$/), 600), 'the link\'s menu has Save Link As...', screenText());
clickText('Save Link As...');
check(until(() => has(/^Save$/) || has(/nstest-b\.html/), 900), 'the file box, for its name', screenText());
key('\n');
check(until(() => has(/^nstest-b\.html$/) && has(/saved to .*\/Downloads\/nstest-b\.html$/), 6000), 'saved where the box said, and listed', screenText());
check(shellSays('cmp /tmp/nstest-b.html $HOME/Downloads/nstest-b.html', 'DL-SAME-2'), 'the same bytes as the page', screenText());
taskBtn(/^Downloads$/);
settle(20);
key('ESC');
check(until(() => !has(/^nstest\.png$/), 600), 'Esc closes the Downloads window', screenText());
taskBtn(/^Page A - NetSurf$/);
settle(30);

// ---- bookmarks and history (N8) ----
key('d', 2);                                 // Ctrl+D
check(until(() => has('Bookmarked'), 600), 'Ctrl+D bookmarks the page', screenText());
const coreWin = (keys, title) => {
  const n0 = rgbs.length;
  keys();
  const ok = until(() => has(new RegExp(`^${title}$`)) && rgbs.slice(n0).some(r => r.w > 300 && r.w < 500 && r.h > 150), 3000);
  const r = rgbs.slice(n0).filter(r => r.w > 300 && r.w < 500 && r.h > 150).pop();
  // drawn by the core: not one colour
  let colours = new Set();
  if (r) for (let y = 0; y < r.h; y += 3) for (let x = 0; x < r.w; x += 3) colours.add(screen[(r.y + y) * SW + r.x + x]);
  check(ok && colours.size > 2, `${title}: its window, drawn by the core (${colours.size} colours)`, screenText());
  key('ESC');
  check(until(() => !has(new RegExp(`^${title}$`)), 600), `and Esc closes it`, screenText());
  if (!has(/^Navigate$/)) taskBtn(/^Page A - NetSurf$/);
  settle(20);
};
coreWin(() => key('b', 2), 'Bookmarks');
coreWin(() => key('h', 2), 'Global History');
coreWin(() => { clickText('Navigate', true); until(() => has(/^Local History$/), 600); clickText('Local History'); }, 'Local History');

// ---- Settings (N8) ----
// NetSurf's Edit menu: on the row of its Navigate (the Terminal has one too)
{ const nav = textOf('Navigate').pop(); const e = nav && frame.filter(t => t.s.trimEnd() === 'Edit' && Math.abs(t.y - nav.y) <= 2).pop(); if (e) click(e.x + 5, e.y + 5); }
until(() => has(/^Settings\.\.\.$/), 600);
clickText('Settings...');
check(until(() => has(/^Settings$/) && has(/^General$/) && has(/^Content$/) && has(/^Privacy$/) && has(/^Network$/) && has(/^Home page$/), 900),
  'Edit > Settings...: a form of four pages, General first', screenText());
{
  const f = textOf('about:welcome').pop();
  if (f) click(f.x + 5, f.y + 5);
  key('', 0, 35);                            // End
  for (let k = 0; k < 20; k++) key('', 0, 8);
  type('file:///tmp/nstest-b.html');
}
clickText('Content');
check(until(() => has(/^Load images$/) && has(/^Font size \(points\)$/), 600), 'its Content page: images, font sizes', screenText());
clickText('OK');
check(until(() => !has(/^Home page$/), 600), 'OK closes it', screenText());
check(shellSays('grep -q homepage_url:file:///tmp/nstest-b.html $HOME/.netsurf/Choices', 'CHOICES-OK'), 'the home page is written to ~/.netsurf/Choices', screenText());
taskBtn(/^Page A - NetSurf$/);
settle(30);

// ---- idle: nothing drawn, almost nothing run ----
r0 = rgbs.length;
const ms0 = vm.dev.simMs();
until(() => vm.dev.simMs() - ms0 > 5000, 6000);
check(rgbs.length === r0, `idle for ${((vm.dev.simMs() - ms0) / 1000).toFixed(1)} s, it draws nothing`, JSON.stringify(rgbs.slice(r0).slice(0, 4)));
key('ESC', 3, 27);                           // Ctrl+Shift+Esc: System Monitor
check(until(() => has('System Monitor') && has('Interval'), 1500), 'System Monitor opens', screenText());
settle(200);
{
  const row = frame.filter(t => /^(c4ix-netsurf(\.c4r)?|netsurf) *$/.test(t.s)).pop();
  const head = frame.filter(t => t.s.trim() === 'Interval').pop();
  // the row's cell nearest the Interval heading (the columns are right-aligned or left: either end)
  const cells = row ? frame.filter(t => Math.abs(t.y - row.y) <= 2 && t !== row) : [];
  const dist = t => Math.min(Math.abs(t.x - head.x), Math.abs(t.x + 8 * t.s.trimEnd().length - (head.x + 8 * 8)));
  const near = head ? cells.slice().sort((a, b) => dist(a) - dist(b))[0] : null;
  const cell = near && /^[0-9,.]+[kM]?$/.test(near.s.trim()) ? near.s.trim() : null;
  console.log(`test-desktop-netsurf: (its row: ${cells.map(t => t.s.trim()).join(' | ')})`);
  // the machine runs some 200 million a second; under 1%, under 2M
  const n = cell == null ? NaN : parseFloat(cell.replace(/,/g, '')) * (/M$/.test(cell) ? 1e6 : /k$/.test(cell) ? 1e3 : 1);
  check(row && n < 2e6, `NetSurf idle: ${cell} run in the last second (under 1%)`, frame.filter(t => Math.abs(t.y - (row ? row.y : -9)) <= 2 || /Interval|netsurf/.test(t.s)).map(t => `${t.x},${t.y}:${t.s.trim()}`).join(' | '));
}
key('', 4, 115);                             // Alt+F4 closes System Monitor
settle(30);

// ---- Quit: no window, no task ----
taskBtn(/^Page A - NetSurf$/);
settle(20);
clickText('File', true);
until(() => has(/^Quit$/), 600);
clickText('Quit');
check(until(() => !has(/^Page A - NetSurf$/) && !has(/^Navigate$/), 3000), 'File > Quit: its window closes', screenText());
taskBtn(/^Terminal/);
settle(30);
type('ps > /tmp/ps.txt\n');
settle(60);
type('grep -q netsurf /tmp/ps.txt || echo NS-GONE\n');
check(until(() => has('NS-GONE'), 900), 'and no task is left', screenText());
check(shellSays('grep -q nstest-a.html $HOME/.netsurf/Hotlist', 'HOTLIST-OK', false), 'the bookmark was kept, in ~/.netsurf/Hotlist', screenText());
type('netsurf -w 560 -h 380 &\n');
check(until(() => has(/^Page B - NetSurf$/), 6000), 'started again with no page named: the home page Settings gave', screenText());
key('q', 2);
check(until(() => !has(/^Page B - NetSurf$/), 3000), 'Ctrl+Q', screenText());
taskBtn(/^Terminal/);
settle(30);

// ---- from Go > Accessories, as a person starts it (desktop.apps `window`) ----
click(20, SH - TASK_H + 12);
until(() => has('Exit Desktop'), 300);
{ const a = textOf('Accessories')[0]; if (a) move(a.x + 5, a.y + 5); }
check(until(() => has('Web Browser (NetSurf)'), 300), 'Go > Accessories has Web Browser (NetSurf)', screenText());
r0 = rgbs.length;
clickText('Web Browser (NetSurf)');
check(until(() => has(/^Page B - NetSurf$/) && has(/^Navigate$/), 6000) && !bad(),
  'from there it opens its own window, on its home page', screenText() + '\n' + badLines());
check(until(() => pane().w > 700, 3000), `its pane drawn from its memory (${pane().w}x${pane().h})`, JSON.stringify(pane()));
settle(30);
key('q', 2);                                 // Ctrl+Q
check(until(() => !has(/^Page B - NetSurf$/) && !has(/^Navigate$/), 3000), 'Ctrl+Q quits it', screenText());
settle(30);
taskBtn(/^Terminal/);                        // (System Monitor, still open, had the focus)
settle(20);
type('ps > /tmp/ps.txt\n');
settle(60);
type('grep -q netsurf /tmp/ps.txt || echo NS-GONE-2\n');
check(until(() => has('NS-GONE-2'), 900), 'and no task is left', screenText());

// ---- Files: a web page opens in NetSurf (N9) ----
click(20, SH - TASK_H + 12);
until(() => has('Exit Desktop'), 300);
clickText('Files');
check(until(() => has(/^Files - \/$/), 900), 'Files opens', screenText());
const dbl = s => { const t = textOf(s).pop(); if (t) { click(t.x + 5, t.y + 5); click(t.x + 5, t.y + 5); } return !!t; };
until(() => has('tmp'), 300);
dbl('tmp');
check(until(() => has(/^Files - \/tmp$/) && has('nstest-a.html'), 900), 'its /tmp lists the page', screenText());
check(has('Web Page'), 'as a Web Page', screenText());
dbl('nstest-a.html');
check(until(() => has(/^Page A - NetSurf$/) && has(/^Navigate$/), 6000), 'a double click on it: NetSurf shows it, in its own window', screenText());
key('q', 2);
check(until(() => !has(/^Page A - NetSurf$/), 3000), 'Ctrl+Q', screenText());
settle(30);

check(!bad(), 'nothing killed or faulted', badLines());
check(!has(/netsurf_lwc_iterator/), 'and nothing of the core\'s left over when it ended (its leak warnings)', screenText());

console.log(`test-desktop-netsurf: (${((RealDate.now() - t0) / 1000).toFixed(0)} s)`);
console.log(fail ? 'test-desktop-netsurf: FAILED' : 'test-desktop-netsurf: passed');
process.exit(fail);
