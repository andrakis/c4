// test-desktop-appwin.mjs - app windows: a program's own windows on the
// desktop (include/wkapp.h, src/c4ix/user/desktop/appwin.c;
// plan-native-windows N2), headless, node with the display decoded here.
//
// src/c4ix/examples/appdemo.c is run from the desktop's Terminal. It asks for a
// connection (op A on its stdout), opens a window with a menu bar and a
// 32-bit surface in its own memory, and says every event it hears on the
// Terminal, a line each. Checked: its window, menu bar and surface drawn
// (GUI_BLIT32, the device's RGB); a present of one rectangle draws only
// that; a menu closed over it draws it again with no word to the program;
// menu picks (a greyed item gives none, a shortcut is drawn); the wheel, a
// click, a double click, a pop-up; the pointer it asks for; an 8-bit
// surface scaled; a surface it could not lend refused and read at once; the
// clipboard both ways; a second window; a resize, told once it holds still;
// the whole screen and back; focus; its close box asked of it; and a program
// ended by Ctrl-C has its windows closed, the desktop alive and nothing
// killed or faulted. Then window.h's programs (N3): bounce, built by c4cc from the
// new window.c, in a window of its own, in the background too, and with
// WIN_CANVAS=1 in the Terminal's canvas; and a `window` game from Run...,
// whose bare window hands over to its app window, reaped when it quits.
// Then widgets (N4): a toolbar, a field the desktop edits, tabs, a status
// line, scroll bars, and the pane left for the surface, in its own coordinates.
// Then dialogs (N5): the kit's message, input and file boxes, and a form
// dialog of two pages, modal to its window alone.
//
// APPWIN_BUILD: a folder with c4ix-desktop.c4r, libc4ix.c4s, libgui.c4s and
// appdemo.c4r built from this tree (as ~/gate/natwin/n2build.sh makes them),
// put on the disk over the images' own; without it the images' are used and
// appdemo.c4r is built here with c4sc-host32. MB (default 64), DBASE.
//
//   node libjs/tests/test-desktop-appwin.mjs

import { readFileSync, existsSync, mkdirSync } from 'node:fs';
import { join } from 'node:path';
import { execFileSync } from 'node:child_process';
import { createMachine, boot } from '../boot.js';
import { STOP } from '../c4m.js';
import { GuiDevice, CMD } from '../gui-device.js';
import { typeBytes } from '../keys.js';
import { fileURLToPath } from 'node:url';

const TREE = fileURLToPath(new URL('../../', import.meta.url));
const ROOT = process.env.IMAGES || join(TREE, 'src/c4bb/images/');
const BUILD = process.env.APPWIN_BUILD;
const MB = Number(process.env.MB || 64);
const RealDate = Date, BASE = Number(process.env.DBASE || 1798700000000);
let vm = null;
const now = () => BASE + (vm ? Math.floor(vm.dev.simMs()) : 0);
globalThis.Date = class extends RealDate {
  constructor(...a) { if (a.length) super(...a); else super(now()); }
  static now() { return now(); }
};
let fail = 0;
const check = (cond, what, extra = '') => {
  console.log(`test-desktop-appwin: ${what} ${cond ? 'OK' : 'FAILED'}${!cond && extra ? '\n  ' + String(extra).slice(-1500) : ''}`);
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
if (BUILD) {
  files.put('c4ix-desktop.c4r', new Uint8Array(readFileSync(join(BUILD, 'c4ix-desktop.c4r'))));
  files.put('c4ix-libc4ix.c4s', new Uint8Array(readFileSync(join(BUILD, 'libc4ix.c4s'))));
  files.put('c4ix-libgui.c4s', new Uint8Array(readFileSync(join(BUILD, 'libgui.c4s'))));
  files.set('appdemo.c4r', new Uint8Array(readFileSync(join(BUILD, 'appdemo.c4r'))));
  // the sizes the VFS takes lazy files at (c4ix.sizes), these with theirs
  const lines = new TextDecoder().decode(files.get('c4ix.sizes')).split('\n');
  for (const [n, f] of [['c4ix-window.h', 'src/c4ix/include/window.h'], ['usr/src/c4ix/include/window.h', 'src/c4ix/include/window.h'],
                        ['usr/src/c4ix/include/window.c', 'src/c4ix/include/window.c']])
    files.put(n, new Uint8Array(readFileSync(join(TREE, f))));
  for (const n of ['c4ix-desktop.c4r', 'c4ix-libc4ix.c4s', 'c4ix-libgui.c4s', 'c4ix-window.h', 'usr/src/c4ix/include/window.h', 'usr/src/c4ix/include/window.c']) {
    const k = lines.findIndex(l => l.endsWith(' ' + n));
    if (k >= 0) lines[k] = `${files.get(n).length} ${n}`;
  }
  files.put('c4ix.sizes', new TextEncoder().encode(lines.join('\n')));
  // ... and /usr's, which its directories list with their sizes (vfsload's hostdir: .c4ix-dir)
  const dir = 'usr/src/c4ix/include/.c4ix-dir';
  const dl = new TextDecoder().decode(files.get(dir)).split('\n');
  for (const n of ['window.c', 'window.h']) {
    const k = dl.findIndex(l => l.endsWith(' ' + n));
    if (k >= 0) dl[k] = `${files.get('usr/src/c4ix/include/' + n).length} ${n}`;
  }
  files.put(dir, new TextEncoder().encode(dl.join('\n')));
} else {
  const T = join(TREE, '.c4pc/appwin'), cc = join(TREE, 'c4sc-host32'), ld = join(TREE, 'c4rlink32');
  if (!existsSync(cc) || !existsSync(ld)) { console.log('test-desktop-appwin: no c4sc-host32 or c4rlink32 (make c4sc-host32 c4rlink32)'); process.exit(1); }
  mkdirSync(T, { recursive: true });
  execFileSync(cc, ['-c', '400000', 'compile', '-O', '-c', '-I', join(TREE, 'src/c4ix/include'), join(TREE, 'src/c4ix/examples/appdemo.c'), join(T, 'appdemo.c4o')], { stdio: 'ignore' });
  execFileSync(ld, [join(T, 'appdemo.c4o'), '-l', join(ROOT, 'disk/c4ix-libc4ix.c4s'), '-o', join(T, 'appdemo.c4r')], { stdio: 'ignore' });
  files.set('appdemo.c4r', new Uint8Array(readFileSync(join(T, 'appdemo.c4r'))));
}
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
// test-desktop keeps them); every picture drawn from a program's memory (the
// device's RGB: x, y, w, h, dw, dh), every pointer shape set, every black fill
let frame = [], cur = [], partial = false, gen = 0, clip = null;
let rgbs = [], cursors = [], blacks = [], lastDrawn = [], frames = [];
// what appdemo said, each line numbered by it: number -> line, whenever the Terminal drew it
const log = new Map();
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
      if (words[i + 6] === 0) blacks.push(r);
    }
    if (t === CMD.TEXT2) {
      const n = words[i + 8];
      let s = '';
      for (let k = 0; k < n; k++) s += String.fromCharCode((words[i + 9 + (k >> 2)] >>> ((k & 3) * 8)) & 0xff);
      if (!partial || !clip || within(clip, words[i + 2], words[i + 3])) cur.push({ x: words[i + 2], y: words[i + 3], s, gen });
      for (const m of s.matchAll(/appdemo: (\d+) ([^]*?)(?=appdemo: \d+ |$)/g)) if (!log.has(+m[1])) log.set(+m[1], m[2].trimEnd());
    }
    if (t === CMD.PRESENT) { lastDrawn = cur.filter(x => x.gen === gen); frames.push(lastDrawn); frame = cur.slice(); gen++; partial = true; }
    if (t === CMD.RGB) rgbs.push({ x: words[i + 2], y: words[i + 3], w: words[i + 4], h: words[i + 5], dw: words[i + 6], dh: words[i + 7] & 0xffff });
    if (t === CMD.CURSOR) cursors.push(words[i + 2]);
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
  // as a browser's keydown has them: . , - / are 190 188 189 191 (their ASCII codes are Delete and the like)
  const named = { '\n': 13, ESC: 27, '.': 190, ',': 188, '-': 189, '/': 191 };
  const c = code ?? named[ch] ?? ch.toUpperCase().charCodeAt(0);
  ev({ kind: 'keydown', code: c, char: ch === '\n' ? 10 : ch.length === 1 ? ch.charCodeAt(0) : 0, mods });
  ev({ kind: 'keyup', code: c, char: ch === '\n' ? 10 : ch.length === 1 ? ch.charCodeAt(0) : 0, mods });
};
const type = s => { for (const ch of s) key(ch); };
const move = (x, y) => ev({ kind: 'move', x, y, buttons: 0 });
const click = (x, y, button = 0) => { move(x, y); ev({ kind: 'down', x, y, button }); ev({ kind: 'up', x, y, button }); };
const clickText = (s, first) => { const all = frame.filter(t => t.s.trimEnd() === s); const t = first ? all[0] : all.pop(); if (t) click(t.x + 5, t.y + 5); return !!t; };
const has = re => frame.some(t => typeof re === 'string' ? t.s.trimEnd() === re : re.test(t.s));
const taskBtn = re => { const t = frame.filter(x => x.y >= SH - TASK_H && re.test(x.s.trimEnd())).pop(); if (t) click(t.x + 5, t.y + 5); return !!t; };
// what appdemo said: anything, or since MARK (its last number then)
const mark = () => Math.max(0, ...log.keys());
const said = (re, since = 0) => [...log].some(([n, l]) => n > since && re.test(l));
const count = re => [...log.values()].filter(l => re.test(l)).length;
const logText = () => [...log].map(([n, l]) => `${n} ${l}`).slice(-12).join(' | ');
const bad = () => /page fault|killed|panic|nothing is at/.test(consoleText());
const badLines = () => consoleText().split('\n').filter(l => /page fault|killed|panic|nothing is at/.test(l)).join('\n');
const screenText = () => frame.map(t => t.s.trimEnd()).filter(Boolean).join(' | ');

check(until(() => consoleText().includes('c4ix@c4ix:/$'), 3000), `C4IX boots in ${MB} MB, MMU on`);
const unpack = (/unpacking c4ix-root\.tgz in the background as task (\d+)/.exec(consoleText()) || [])[1];
if (unpack) sh(`wait ${unpack}`);
sh('mkdir /etc');
sh('echo scheme 0 bg -1 wall 1 saver 0 wait 5 > /etc/desktop.cfg');
sh('cp appdemo.c4r /tmp/appdemo.c4r');
sh('chmod 755 /tmp/appdemo.c4r');
// appdemo as a game whose desktop.apps line says `window` (Run... starts it in a bare window)
sh('mkdir -p /usr/games/bin');
sh('cp appdemo.c4r /usr/games/bin/appdemo.c4r');
sh('chmod 755 /usr/games/bin/appdemo.c4r');
sh("echo 'Tools|AppDemo|appdemo|window' >> /etc/desktop.apps");
typeBytes(vm, new TextEncoder().encode('desktop\n'));
check(until(() => consoleText().includes('desktop: running on the display'), 3000), 'the desktop starts', consoleText().slice(-600));
check(until(() => has(/c4ix@c4ix:\/\$/), 1500), 'its Terminal has a prompt', screenText());

// ---- the window, its menu bar and its surface ----
const r0 = rgbs.length;
type('/tmp/appdemo.c4r\n');
check(until(() => said(/connected caps 1/), 3000) && !bad(), 'appdemo connects, and the display has BLIT32 (caps 1)', logText() + '\n' + badLines());
check(until(() => has(/^AppDemo$/) && has(/^File$/) && has(/^View$/), 1500), 'its window opens, titled, with its menu bar', screenText());
check(until(() => rgbs.slice(r0).some(r => r.w === 320 && r.h === 200), 1500), 'its 320x200 surface is drawn from its memory (BLIT32)', JSON.stringify(rgbs.slice(r0)));
check(until(() => said(/size 1 320 200/) && said(/read 1 0/), 1500), 'it hears its size, and that its frame was read', screenText());
const surf = rgbs.slice(r0).find(r => r.w === 320 && r.h === 200) || { x: 0, y: 0 };
const cx = surf.x, cy = surf.y;          // the client area's corner on the screen
settle();

// ---- a damaged rectangle, alone ----
key('d');
settle(8);                               // the key's own redraw (the kit draws all for a key)
let n0 = rgbs.length;
check(until(() => rgbs.slice(n0).some(r => r.w === 10 && r.h === 10), 1500), 'a present of one rectangle is drawn', JSON.stringify(rgbs.slice(n0)));
settle(20);
const dr = rgbs.slice(n0);
// (what follows it is the Terminal under the window, which shows the program's next line)
check(dr.length >= 1 && dr[0].w === 10 && dr[0].h === 10 && dr[0].x === cx + 20 && dr[0].y === cy + 20,
  'only that 10x10 rectangle is read and drawn, at its place', JSON.stringify(dr));

// ---- drawn again with no word to it: a menu opened over it and closed ----
settle();
const reads0 = count(/^read /);
n0 = rgbs.length;
check(clickText('File', true) && until(() => has(/^Count/) && has(/Ctrl\+K/), 600), 'its File menu drops down, a shortcut at the right', screenText());
check(has(/Greyed Item/) && has(/Checked Item/), 'with the greyed and the checked items', screenText());
key('ESC');
check(until(() => rgbs.length > n0 && !has(/^Count/), 600), 'closed, the window is drawn again from its surface', JSON.stringify(rgbs.slice(n0)));
settle();
check(count(/^read /) === reads0, 'and the program was asked nothing (no new present, no read)', logText());

// ---- menu picks ----
clickText('File', true); until(() => has(/^Greyed Item/), 600);
clickText('Greyed Item'); settle();
check(!said(/^menu 1 0 3/), 'a greyed item cannot be picked');
clickText('File', true); until(() => has(/^Count/), 600);
clickText('Count');
check(until(() => said(/menu 1 0 0/), 600), 'File > Count reaches it as menu 0, item 0', screenText());

// ---- the mouse ----
click(cx + 50, cy + 40);
check(until(() => said(/mouse 1 50 40 0 1/) && said(/mouse 2 50 40 0 0/), 600), 'a click in it, in its own coordinates', logText());
click(cx + 50, cy + 40);
check(until(() => said(/mouse 4 50 40 0/), 600), 'and a second, a double click', screenText());
ev({ kind: 'wheel', x: cx + 60, y: cy + 60, dy: 1 });
check(until(() => said(/wheel 1/), 600), 'the wheel over it', screenText());
click(cx + 70, cy + 70, 2);
check(until(() => has(/^One$/) && has(/^Two$/), 600), 'a right click: its pop-up menu', screenText());
clickText('Two');
check(until(() => said(/menu 1 200 1/), 600), 'Two picked, as menu 200, item 1', screenText());

// ---- its pointer ----
key('p'); settle();
const c0 = cursors.length;
move(cx + 30, cy + 30); move(cx + 31, cy + 31);
check(until(() => cursors.slice(c0).includes(3), 300), 'over it, the hand it asked for', JSON.stringify(cursors.slice(c0)));
move(cx - 40, cy + 30);

// ---- 8 bits, scaled; and a surface it could not lend ----
n0 = rgbs.length;
key('8');
check(until(() => rgbs.slice(n0).some(r => r.w === 160 && r.h === 100 && r.dw === 320 && r.dh === 200), 600), 'an 8-bit surface, scaled to the window (BLIT8)', JSON.stringify(rgbs.slice(n0)));
key('3'); settle();
const b0 = blacks.length;
key('b');
check(until(() => said(/read 1 2/), 600), 'a surface at an address it cannot lend: refused, and read at once', screenText());
check(until(() => blacks.slice(b0).some(r => r.x === cx && r.y === cy), 300), 'and the window is black, nothing read from there', JSON.stringify(blacks.slice(b0)));
key('3'); settle();

// ---- the clipboard ----
key('c'); key('v');
check(until(() => said(/paste appdemo-clip/), 600), 'the clipboard: what it copied comes back as a paste', screenText());

// ---- a second window ----
n0 = rgbs.length;
key('n');
check(until(() => has(/^AppDemo Two$/) && rgbs.slice(n0).some(r => r.w === 160 && r.dw === 200), 900), 'a second window of the same program', screenText());

// ---- resized, told once it holds still ----
// the first window again (its title), then its corner dragged 80 right and 40 down
taskBtn(/^AppDemo$/); settle();
const gx = cx + 320 - 3, gy = cy + 200 - 3;
move(gx, gy); ev({ kind: 'down', x: gx, y: gy, button: 0 });
move(gx + 40, gy + 20); move(gx + 80, gy + 40);
ev({ kind: 'up', x: gx + 80, y: gy + 40, button: 0 });
n0 = rgbs.length;
check(until(() => said(/^size 1 400 240/), 900), 'dragged bigger, it is told its new size once', logText());
settle(40);
check([...log.values()].filter(l => /^size 1 /.test(l)).length === 2, 'once: not each size it passed through', logText());
check(until(() => rgbs.slice(n0).some(r => r.w === 400 && r.h === 240), 900), 'and draws a surface that size', JSON.stringify(rgbs.slice(n0)));

// ---- the whole screen, and back ----
n0 = rgbs.length;
const fr0 = frames.length;
key('f');
check(until(() => said(new RegExp(`size 1 ${SW} ${SH}`)) || rgbs.slice(n0).some(r => r.x === 0 && r.y === 0 && r.w === SW && r.h === SH), 900),
  'on the whole screen: its client area is the screen', JSON.stringify(rgbs.slice(n0)));
settle(100);
key('x'); settle(10);                    // a key: a frame of everything
const onTask = fr => fr.some(t => t.y >= SH - TASK_H);
check(rgbs.slice(n0).some(r => r.x === 0 && r.y === 0 && r.w === SW && r.h === SH) && !frames.slice(fr0 + 3).some(onTask),
  'drawn over all of it, no taskbar', JSON.stringify(frames.slice(fr0 + 3).filter(onTask).map(fr => fr.map(t => t.s))).slice(0, 600));
const fr1 = frames.length;
const mf = mark();
key('g');
check(until(() => said(/^size 1 400 240/, mf), 900), 'and back: its size before', logText());
key('x'); settle(10);
check(frames.slice(fr1).some(onTask), 'the taskbar again', frames.length - fr1);

// ---- focus ----
settle();
taskBtn(/^Terminal/);
check(until(() => said(/focus 1 0/), 600), 'focus lost to the Terminal is told', screenText());

// ---- its close box: asked of it, and it ends ----
taskBtn(/^AppDemo$/); settle();
const win = rgbs.filter(r => r.w === 400 && r.h === 240).pop() || { x: cx, y: cy };
click(win.x + 400 - 10, win.y - 30);
check(until(() => said(/close asked 1/), 900) && until(() => said(/done/), 900), 'its close box is asked of it, and it ends', screenText());
check(until(() => !has(/^AppDemo$/) && !has(/^AppDemo Two$/), 900), 'its windows are gone with it', screenText());

// ---- ended by Ctrl-C: its window goes, and the desktop goes on ----
type('/tmp/appdemo.c4r\n');
check(until(() => has(/^AppDemo$/), 3000), 'run again', screenText());
taskBtn(/^Terminal/); settle();
key('c', 2, 67);
check(until(() => !has(/^AppDemo$/), 1500), 'Ctrl-C in its Terminal ends it, and its window closes', screenText());
type('echo still-here\n');
check(until(() => has(/^still-here/), 1500) && !bad(), 'the desktop goes on; nothing was killed or faulted', badLines());

// ---- window.h's programs (window.c, plan-native-windows N3) ----
// bounce, built inside C4IX by c4cc from the disk's window.c: a window of its
// own beside the Terminal; with WIN_CANVAS=1 the Terminal's canvas, as before
const bounceBtn = () => frame.some(t => t.y >= SH - TASK_H && /^Bounce/.test(t.s.trimEnd()));
// the Terminal's own button, under its own title: not while it is bounce's canvas
const termBtn = () => frame.some(t => t.y >= SH - TASK_H && /^Terminal - task/.test(t.s.trimEnd()));
// (the Terminal has the keys: a click on its taskbar button would minimise it)
settle();
// (from /usr/src's copies, the tree's: /usr/include's are the root archive's, the images')
type('c4cc -o /tmp/bounce.c4r /usr/src/c4ix/include/window.h /usr/src/c4ix/include/window.c /usr/src/c4ix/examples/bounce.c\n');
check(until(() => has(/c4cc: wrote \d+ bytes to ramfs:\/tmp\/bounce.c4r/), 3000), 'c4cc compiles bounce.c against the new window.c', screenText());
type('/tmp/bounce.c4r\n');
check(until(() => has(/Bounce - compiled inside C4IX/) && has('Click me') && bounceBtn() && termBtn(), 1500),
  'bounce (window.h) opens a window of its own, a button on the taskbar, the Terminal a terminal', screenText());
clickText('Click me');
const sameRow = (label, value) => { const l = frame.filter(t => t.s === label)[0]; return !!l && frame.some(t => t.s === value && Math.abs(t.y - l.y) < 3 && t.x > l.x); };
check(until(() => sameRow('Button clicks:', '1'), 400), 'its button counts a click', screenText());
key('q');
check(until(() => !bounceBtn() && has(/bounce: \d+ frames, 1 clicks/), 900), 'q ends it, its window and button gone', screenText());
type('WIN_CANVAS=1 /tmp/bounce.c4r\n');
check(until(() => has(/Bounce - compiled inside C4IX/) && has('Click me') && bounceBtn(), 1500) && !termBtn(), 'WIN_CANVAS=1: the Terminal is its canvas, as before (no window of its own)', screenText());
key('q');
check(until(() => !has('Click me') && termBtn(), 900), 'q gives the Terminal back', screenText());
type('/tmp/bounce.c4r &\n');
check(until(() => bounceBtn() && has('Click me'), 1500), 'run in the background, a window of its own too', screenText());
settle();                                // (a new window has the keys)
key('q');
check(until(() => !bounceBtn(), 900), 'and q ends it', screenText());

// ---- a game in a window of its own (desktop.apps `window`): the bare window hands over ----
settle();
click(20, SH - TASK_H + 12);
check(until(() => has(/^Run\.\.\./), 400), 'Go opens', screenText());
clickText('Run...');
until(() => has(/^Run$/) || has(/Open:/), 400);
type('appdemo\n');
check(until(() => has(/^AppDemo$/), 3000), 'Run... appdemo, a `window` game: its app window opens', screenText());
settle(60);
check(!frame.some(t => t.y >= SH - TASK_H && /^appdemo/.test(t.s.trimEnd())), 'and the bare window it was started in has gone', screenText());
settle();
clickText('File', true); until(() => has(/^Quit$/), 600);
clickText('Quit');
check(until(() => !has(/^AppDemo$/), 1500) && !bad(), 'File > Quit ends it, and its window goes', screenText());
// into the Terminal, by its prompt, so that it has the keys
{ const pr = frame.filter(t => /^c4ix@c4ix:\/\$/.test(t.s)).pop(); if (pr) click(pr.x + 5, pr.y + 5); settle(); }
type('ps\n');
check(until(() => has(/^\s*\d+.*(sleep|wait|run|ready).*desktop/) || has(/tasks,/), 900) && !has(/zombie.*appdemo/), 'it was reaped: no zombie left', screenText());

// ---- widgets (plan-native-windows N4): rows, a field, tabs, scroll bars ----
// a fresh appdemo, its lines read anew (Ctrl-L: the old ones are not drawn again)
key('l', 2, 76); settle();
log.clear();
const w0 = rgbs.length;
type('/tmp/appdemo.c4r\n');
check(until(() => said(/^connected/) && rgbs.slice(w0).some(r => r.w === 320 && r.h === 200), 3000), 'appdemo again, for its widgets', logText());
const ws = rgbs.slice(w0).find(r => r.w === 320 && r.h === 200);
const wx = ws.x, wy = ws.y;            // its client area's corner
settle();
const w1 = rgbs.length;
key('w');
check(until(() => has(/^about:blank/) && has(/^Ready/) && has(/^One$/) && has(/^Two$/), 900), 'a toolbar with a field, tabs and a status line', screenText());
// the pane: 320 less the bar down its side, 200 less two rows above (28, 24), one below (20) and the bar across
check(until(() => said(/^size 1 304 112/), 900), 'the pane is what is left: its size told (304x112)', logText());
check(until(() => rgbs.slice(w1).some(r => r.x === wx && r.y === wy + 52 && r.w === 304 && r.h === 112), 900), 'and its surface is drawn there, under the rows', JSON.stringify(rgbs.slice(w1)));
settle();
click(wx + 4 + 13, wy + 14);
check(until(() => said(/^widget 1 1 0/), 600), 'Back pressed: its widget, WV_PRESS', logText());
let m4 = mark();
click(wx + 34 + 13, wy + 14);
settle(30);
check(!said(/^widget 2 /, m4), 'a greyed button gives nothing', logText());
key('l');                              // appdemo gives its field the keys
settle(20);
m4 = mark();
type('xyz\n');
check(until(() => said(/^widget 10 2 0 \[about:blankxyz\]/, m4), 600), 'the field, given the keys, is edited by the desktop; Enter sends its text', logText());
check(!said(/^key /, m4), 'and the program heard none of those keys', logText());
key('l'); settle(20);
m4 = mark();
key('q'); key('ESC');
check(until(() => said(/^widget 10 3 0 \[about:blankq\]/, m4), 600) && !said(/^done/), 'Esc gives the keys back, with the text; q went to the field, not the program', logText());
clickText('Two');
check(until(() => said(/^widget 12 4 1/), 600), 'a tab picked: WV_TAB, its number', logText());
{ const plus = frame.filter(t => t.s.trimEnd() === '+').pop(); if (plus) click(plus.x + 3, plus.y + 4); }
check(until(() => said(/^widget 12 6 0/), 600), 'the tabs\' + : WV_TABNEW', logText());
click(wx + 304 + 8, wy + 52 + 112 - 8);
check(until(() => said(/^scroll 0 1/), 600), 'the bar down the side, its arrow: scroll 0 to 1', logText());
click(wx + 304 - 8, wy + 52 + 112 + 8);
check(until(() => said(/^scroll 1 1/), 600), 'the bar across, its arrow: scroll 1 to 1', logText());
click(wx + 10, wy + 52 + 10);
check(until(() => said(/^mouse 1 10 10 0 1/), 600), 'a click in the pane, in the pane\'s own coordinates', logText());
const g0 = gen;
settle(200);
check(gen - g0 > 5, `the throbber turns, drawn again by itself (${gen - g0} frames)`);
// ---- dialogs (plan-native-windows N5) ----
key('m');
check(until(() => has(/^Really\?/) && has(/^Yes$/), 900), 'a message box it asked for, Yes and No', screenText());
clickText('Yes');
check(until(() => said(/^dialog 30 1 \[\]/), 600), 'Yes: its answer, WE_DIALOG result 1', logText());
key('i');
check(until(() => has(/^Your name:/), 900), 'an input box', screenText());
type('def\n');
check(until(() => said(/^dialog 31 1 \[abcdef\]/), 600), 'its text comes back with the answer', logText());
key('o');
check(until(() => has(/^Open$/), 900), 'the file box', screenText());
type('appdemo.c4r\n');
check(until(() => said(/^dialog 32 1 \[\/tmp\/appdemo\.c4r\]/), 900), 'a name typed in it: the path chosen comes back', logText());
key('k');
check(until(() => has(/^Settings$/) && has(/^Home page$/) && has(/^about:welcome/) && has(/^Load images$/) && has(/^General$/) && has(/^Content$/), 900),
  'a form dialog: its pages, a field and a check box', screenText());
let m5 = mark();
click(wx + 10, wy + 52 + 10);
settle(30);
check(!said(/^mouse /, m5), 'modal to its window: a click in the window under it reaches nobody', logText());
clickText('Load images');
clickText('Content');
check(until(() => has(/^Font size$/) && has(/^Normal$/) && has(/^Minimum size$/) && has(/^Desktop$/), 600), 'its second page: a drop, a number field, radios', screenText());
clickText('Desktop');
clickText('OK');
check(until(() => said(/^dialog 33 1 \[1=about:welcome;2=0;3=1;4=9;5=1;\]/), 900), 'OK: every value, the check box and the radio as changed', logText());
key('k');
until(() => has(/^Home page$/), 900);
key('ESC');
check(until(() => said(/^dialog 33 0 /, m5), 600) && !has(/^Home page$/), 'Esc: Cancel, and the form is gone', logText());

key('q');
check(until(() => said(/^done/), 900) && !bad(), 'q ends it; nothing killed or faulted', logText());

console.log(fail ? 'test-desktop-appwin: FAILED' : 'test-desktop-appwin: passed');
process.exit(fail);
