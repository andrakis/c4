// test-desktop-bgwin.mjs - programs run in the background from the
// desktop's Terminal, several at once, each in a window of its own, each
// taking keys there and ending there, with nothing killed or faulted.
//
// A background job asks for a window (window.c, win_open: the O op) and
// the desktop gives it that window's pipes (term.c, term_adopt). The
// desktop draws a windowed program's frames from the program's own pages,
// lent to it (SYS_MAPFROM), until it sees by the pipe that the program has
// gone. On 2026-12-27 a program that ended had its pages freed at once
// (task_shed, 9b8fd7ec), before the desktop's last draw of its window: the
// display's read of them faulted and the desktop was killed, its last
// picture left on the screen, so that no window took a key after it
// (test-desktop's net &). That fault needed the timing of test-desktop's
// long run, and this test, though in its order, did not meet it on that
// kernel (eight DBASEs): test-c4ix-lent.sh is the one that catches it,
// every time. This one keeps what the person sees: windows of several
// background programs at once, each taking keys, each going as its
// program ends -- by Esc, by Ctrl-C, by q in the Terminal, and as the
// desktop's own child from Run... -- and the desktop alive after.
//
// Date is the machine's time here (DBASE, ms since 1970, plus the machine's
// milliseconds): libjs reads the host's clock only through Date, so a run
// is the same each time, and a failure here comes back the same way.
//
// Three `net &` typed at once. Each Net window, the top one first: a key
// (n, a new game) draws a new picture, and Esc ends it and its window
// goes. Then net in the Terminal's own canvas ended by q and by Ctrl-C,
// each followed by a net & checked for a key; then test-desktop's order
// (Run... net and Ctrl-C, net in the Terminal and q, net &). Then the
// Terminal still runs a command; nothing was killed or faulted.
//
// MB (default 64), N (default 3), DBASE.
//
//   node libjs/tests/test-desktop-bgwin.mjs

import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { createMachine, boot } from '../boot.js';
import { STOP } from '../c4m.js';
import { GuiDevice, CMD } from '../gui-device.js';
import { typeBytes } from '../keys.js';
import { fileURLToPath } from 'node:url';

const ROOT = process.env.IMAGES || fileURLToPath(new URL('../../src/c4bb/images/', import.meta.url));
const MB = Number(process.env.MB || 64), N = Number(process.env.N || 3);
const RealDate = Date, BASE = Number(process.env.DBASE || 1798700000000);
let vm = null;
const now = () => BASE + (vm ? Math.floor(vm.dev.simMs()) : 0);
globalThis.Date = class extends RealDate {
  constructor(...a) { if (a.length) super(...a); else super(now()); }
  static now() { return now(); }
};
let fail = 0;
const check = (cond, what, extra = '') => {
  console.log(`test-desktop-bgwin: ${what} ${cond ? 'OK' : 'FAILED'}${!cond && extra ? '\n  ' + String(extra).slice(-1500) : ''}`);
  if (!cond) fail = 1;
  return cond;
};

const vfs = readFileSync(join(ROOT, 'disk/c4ix.vfs.txt'), 'utf8');
if (!/^\s*net: (?:ilink|symlink)/m.test(vfs)) {
  console.log('test-desktop-bgwin: the Puzzles are not on the disk (games/README.md): skipped');
  process.exit(0);
}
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
}
const store = new Map();
const drives = [{ files: new LazyDisk(index), writable: false, sink: null },
  { files: store, writable: true, sink: (n, b) => store.set(n, b), remove: n => store.delete(n) }];
const SW = 800, SH = 600, TASK_H = 30;
const gui = new GuiDevice({ w: SW, h: SH });
const out = [];
vm = createMachine({ arenaMb: MB, mmu: true, gui, drives, onByte: b => out.push(b) });
boot(vm, new Uint8Array(readFileSync(join(ROOT, 'c4ix32.c4r'))), ['c4ix32.c4r']);
const consoleText = () => Buffer.from(out).toString('latin1');

// The screen: the strings of what is presented, a partial frame's (a
// rectangle drawn again) laid over the last, as test-desktop keeps them;
// the programs' 8-bit frames (GUI_BLIT8) counted
let frame = [], cur = [], partial = false, gen = 0, clip = null, rgbFrames = 0;
// each picture the desktop blits, by where it goes: a window's place
const rgbAt = [];
const within = (r, x, y) => x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
const cutr = (a, b) => {
  const x = Math.max(a.x, b.x), y = Math.max(a.y, b.y);
  return { x, y, w: Math.min(a.x + a.w, b.x + b.w) - x, h: Math.min(a.y + a.h, b.y + b.h) - y };
};
const pump = () => {
  const words = gui.drain();
  let sized = null;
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
      if (!partial || !clip || within(clip, words[i + 2], words[i + 3])) cur.push({ x: words[i + 2], y: words[i + 3], s, gen });
    }
    if (t === CMD.PRESENT) { frame = cur.slice(); gen++; partial = true; }
    if (t === CMD.SIZE) sized = { w: words[i + 2], h: words[i + 3] };
    if (t === CMD.RGB) { rgbFrames++; rgbAt.push(words.slice(i + 2, i + 6).join(',')); }
  }
  if (sized && (sized.w !== gui.w || sized.h !== gui.h)) gui.event({ kind: 'resize', ...sized });
};
let halted = false;
const run = () => { const r = vm.run(2e6); if (r === STOP.HALT || vm.dev.halted) halted = true; pump(); };
const until = (cond, budget = 400) => { for (let i = 0; i < budget && !halted; i++) { if (cond()) return true; run(); } return cond(); };
const sh = cmd => {
  const c0 = consoleText().length;
  typeBytes(vm, new TextEncoder().encode(cmd + '\n'));
  until(() => /c4ix@c4ix:\/\$ ?$/.test(consoleText().slice(c0).trimEnd() + ' '), 3000);
};
// keys and clicks as test-desktop gives them (a keydown alone; Ctrl+C is
// key('c', 2, 67))
const ev = e => { gui.event(e); vm.run(3e5); pump(); };
const key = (ch, mods = 0, code) => {
  const named = { '\n': 13, ESC: 27 };
  const c = code ?? named[ch] ?? ch.toUpperCase().charCodeAt(0);
  ev({ kind: 'keydown', code: c, char: ch === '\n' ? 10 : ch.length === 1 ? ch.charCodeAt(0) : 0, mods });
};
const type = s => { for (const ch of s) key(ch); };
const click = (x, y) => { ev({ kind: 'move', x, y, buttons: 0 }); ev({ kind: 'down', x, y, button: 0 }); ev({ kind: 'up', x, y, button: 0 }); };
// the last drawn (the topmost), or with FIRST the first (a window's title, not its taskbar button)
const clickText = (s, first) => { const all = frame.filter(t => t.s.trimEnd() === s); const t = first ? all[0] : all.pop(); if (t) click(t.x + 5, t.y + 5); return !!t; };
const has = re => frame.some(t => re.test(t.s));
// a Net window's button on the taskbar, one a window
const nets = () => frame.filter(t => t.s.trimEnd() === 'Net' && t.y >= SH - TASK_H).length;
const bad = () => /page fault|killed|panic|nothing is at/.test(consoleText());
const badLines = () => consoleText().split('\n').filter(l => /page fault|killed|panic|nothing is at/.test(l)).join('\n');

check(until(() => consoleText().includes('c4ix@c4ix:/$'), 3000), `C4IX boots in ${MB} MB, MMU on`);
const unpack = (/unpacking c4ix-root\.tgz in the background as task (\d+)/.exec(consoleText()) || [])[1];
if (unpack) sh(`wait ${unpack}`);
// no screen saver: headless, an idle machine would reach it
sh('mkdir /etc');
sh('echo scheme 0 bg -1 wall 1 saver 0 wait 5 > /etc/desktop.cfg');
typeBytes(vm, new TextEncoder().encode('desktop\n'));
check(until(() => consoleText().includes('desktop: running on the display'), 3000), 'the desktop starts', consoleText().slice(-600));
check(until(() => has(/c4ix@c4ix:\/\$/), 1500), 'its Terminal has a prompt', frame.map(t => t.s).join(' | '));

// all of them at once, on one line: each its own window
const f0 = rgbFrames;
type(Array(N).fill('net &').join(' ') + '\n');
// N windows, and a picture blitted in each one's place. Not a count of
// blits: a window drawn again as another opens over it is one more, and
// how many there are is the timing's -- N + 1 asked for, gate g23
// (ce96376d) had 3, one each; at bdbe72e5 4 to 6 over 36 DBASEs, some
// of them before the third window had drawn at all
const drawn = () => new Set(rgbAt.slice(f0)).size;
check(until(() => nets() === N && drawn() >= N, 4000) && !bad(), `${N} background programs started at once, each in a window of its own`,
  `${nets()} windows, ${drawn()} of them drawn (${rgbFrames - f0} blits)\n` + badLines());
// each, the top one first: a key draws in it, and Esc ends it
for (let k = N; k >= 1 && !bad(); k--) {
  until(() => false, 200);
  const n0 = rgbFrames;
  key('n');
  check(until(() => rgbFrames > n0, 1500) && !bad(), `window ${N - k + 1} of ${N}: a key reaches its program, which draws`,
    `${rgbFrames - n0} frames\n` + badLines());
  key('ESC');
  check(until(() => nets() === k - 1, 1500) && !bad(), `and Esc ends it, and its window goes (${k - 1} left)`, `${nets()} windows\n` + badLines());
}
// In the Terminal's own canvas, as its foreground job, ended while its
// picture is still the Terminal's -- by q, and by Ctrl-C in the middle of
// what it was doing -- and a background one straight after (test-desktop's
// order, where the desktop was killed): several times over
for (let k = 1; k <= 2 * N && !bad(); k++) {
  until(() => false, 300);
  const g0 = rgbFrames;
  type('net\n');
  until(() => rgbFrames > g0 + 1, 3000);
  const how = k % 2 ? 'q' : 'Ctrl-C';
  if (how === 'q') key('q'); else key('c', 2, 67);
  check(until(() => has(/c4ix@c4ix:\/\$ *$/), 1500) && !bad(), `net in the Terminal, ended by ${how} (${k} of ${2 * N}): the Terminal is back`, badLines());
  const g1 = rgbFrames;
  type('net &\n');
  check(until(() => nets() === 1 && rgbFrames > g1, 3000) && !bad(), `and net & after it, in a window of its own`, `${nets()} windows\n` + badLines());
  until(() => false, 300);
  const g2 = rgbFrames;
  key('n');
  check(until(() => rgbFrames > g2, 1500) && !bad(), `which a key reaches`, `${rgbFrames - g2} frames\n` + badLines());
  key('ESC');
  check(until(() => nets() === 0, 1500) && !bad(), `and Esc ends`, `${nets()} windows\n` + badLines());
}
// test-desktop's own order: net from Go > Run... (the desktop's child, in a
// window), ended by Ctrl-C; net in the Terminal, ended by q; net & after
// it, a key to it, and Esc. Each round as many times
for (let k = 1; k <= N && !bad(); k++) {
  click(20, SH - TASK_H + 12);
  until(() => has(/^Run\.\.\./), 400);
  clickText('Run...');
  until(() => has(/Program to run/), 400);
  let g = rgbFrames;
  type('net'); key('\n');
  check(until(() => rgbFrames > g && nets() === 1, 3000) && !bad(), `round ${k}: net from Run..., in a window`, `${nets()} windows\n` + badLines());
  key('c', 2, 67);
  check(until(() => nets() === 0, 1500) && !bad(), `Ctrl-C ends it, and its window`, `${nets()} windows\n` + badLines());
  clickText('Terminal - task ' + ((/Terminal - task (\d+)/.exec(frame.map(t => t.s).join('\n')) || [])[1]), true);
  until(() => false, 200);
  g = rgbFrames;
  type('net\n');
  until(() => rgbFrames > g + 1, 3000);
  key('q');
  check(until(() => has(/c4ix@c4ix:\/\$ *$/), 1500) && !bad(), `net in the Terminal, q`, badLines());
  g = rgbFrames;
  type('net &\n');
  check(until(() => nets() === 1 && rgbFrames > g, 3000) && !bad(), `net & after it, in a window of its own`, `${nets()} windows\n` + badLines());
  until(() => false, 300);
  g = rgbFrames;
  key('n');
  check(until(() => rgbFrames > g, 1500) && !bad(), `which a key reaches`, `${rgbFrames - g} frames\n` + badLines());
  key('ESC');
  check(until(() => nets() === 0, 1500) && !bad(), `and Esc ends`, `${nets()} windows\n` + badLines());
}
// the Terminal, on top again, still runs what is typed: the desktop is alive
until(() => false, 300);
type('echo still-here\n');
check(until(() => has(/^still-here/), 1500), 'the Terminal runs a command after them', frame.map(t => t.s).join(' | ').slice(-600));
check(!bad(), 'nothing was killed and nothing faulted', badLines());
console.log(`test-desktop-bgwin: ${fail ? 'FAILED' : 'OK'}`);
process.exit(fail);
