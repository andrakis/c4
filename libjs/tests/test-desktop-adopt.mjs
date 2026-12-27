// test-desktop-adopt.mjs - a window gives its pipes only to its own
// processes (term.c, term_adopt and in_tree), headless, node.
//
// window.h's O op asks the Terminal a program runs in for a window of its
// own, for a task the op names, which then gets that window's pipes as its
// stdin and stdout (SYS_FDGIVE). src/c4ix/tests/adoptask.c sends the op.
// Two Terminals: the first, A, names the second's shell -- not one of its
// own processes -- and no window opens, and the second Terminal answers as
// before; then a program in A's background names itself, and gets its
// window, as a game run with & does.
//
// DESK: a desktop to put on the disk over the images' own (this tree's,
// built apart); without it the images' is used. adoptask.c4r is built here
// with c4sc-host32. MB (default 64), DBASE.
//
//   node libjs/tests/test-desktop-adopt.mjs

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
  console.log(`test-desktop-adopt: ${what} ${cond ? 'OK' : 'FAILED'}${!cond && extra ? '\n  ' + String(extra).slice(-1500) : ''}`);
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
  put(n, b) { super.set(n, b); if (this.sizes.has(n)) this.sizes.set(n, b.length); }
}
const files = new LazyDisk(index);
if (process.env.DESK) {
  files.put('c4ix-desktop.c4r', new Uint8Array(readFileSync(process.env.DESK)));
  // the size the VFS takes it at (c4ix.sizes)
  const lines = new TextDecoder().decode(files.get('c4ix.sizes')).split('\n');
  const k = lines.findIndex(l => l.endsWith(' c4ix-desktop.c4r'));
  if (k >= 0) lines[k] = `${files.get('c4ix-desktop.c4r').length} c4ix-desktop.c4r`;
  files.put('c4ix.sizes', new TextEncoder().encode(lines.join('\n')));
}
{
  const T = join(TREE, '.c4pc/adopt-' + process.pid), cc = join(TREE, 'c4sc-host32'), ld = join(TREE, 'c4rlink32');
  if (!existsSync(cc) || !existsSync(ld)) { console.log('test-desktop-adopt: no c4sc-host32 or c4rlink32 (make c4sc-host32 c4rlink32)'); process.exit(1); }
  mkdirSync(T, { recursive: true });
  execFileSync(cc, ['-c', '400000', 'compile', '-O', '-c', '-I', join(TREE, 'src/c4ix/include'), join(TREE, 'src/c4ix/tests/adoptask.c'), join(T, 'adoptask.c4o')], { stdio: 'ignore' });
  execFileSync(ld, [join(T, 'adoptask.c4o'), '-l', join(ROOT, 'disk/c4ix-libc4ix.c4s'), '-o', join(T, 'adoptask.c4r')], { stdio: 'ignore' });
  files.set('adoptask.c4r', new Uint8Array(readFileSync(join(T, 'adoptask.c4r'))));
}
const drives = [{ files, writable: false, sink: null }];
const SW = 800, SH = 600, TASK_H = 30;
const gui = new GuiDevice({ w: SW, h: SH });
const out = [];
vm = createMachine({ arenaMb: MB, mmu: true, gui, drives, onByte: b => out.push(b) });
boot(vm, new Uint8Array(readFileSync(join(ROOT, 'c4ix32.c4r'))), ['c4ix32.c4r']);
const consoleText = () => Buffer.from(out).toString('latin1');

// the screen's strings, a partial frame's laid over the last (test-desktop's way)
let frame = [], cur = [], partial = false, gen = 0, clip = null;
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
      if (!partial || !clip || within(clip, words[i + 2], words[i + 3])) cur.push({ x: words[i + 2], y: words[i + 3], s, gen });
    }
    if (t === CMD.PRESENT) { frame = cur.slice(); gen++; partial = true; }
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
const key = ch => {
  const c = ch === '\n' ? 13 : ch.toUpperCase().charCodeAt(0);
  ev({ kind: 'keydown', code: c, char: ch === '\n' ? 10 : ch.charCodeAt(0), mods: 0 });
};
const type = s => { for (const ch of s) key(ch); };
const click = (x, y) => { ev({ kind: 'move', x, y, buttons: 0 }); ev({ kind: 'down', x, y, button: 0 }); ev({ kind: 'up', x, y, button: 0 }); };
const has = re => frame.some(t => re.test(t.s));
const screenText = () => frame.map(t => t.s.trimEnd()).filter(Boolean).join(' | ');
const bad = () => /page fault|killed|panic|nothing is at/.test(consoleText());
// the Terminals' shells, by their titles ("Terminal - task N"), and their taskbar buttons
const terms = () => [...new Set(frame.filter(t => t.y < SH - TASK_H).map(t => /^Terminal - task (\d+)/.exec(t.s)).filter(Boolean).map(m => +m[1]))];
const button = re => { const t = frame.filter(x => x.y >= SH - TASK_H && re.test(x.s.trimEnd())).pop(); if (t) click(t.x + 5, t.y + 5); return !!t; };

check(until(() => consoleText().includes('c4ix@c4ix:/$'), 3000), `C4IX boots in ${MB} MB, MMU on`);
const unpack = (/unpacking c4ix-root\.tgz in the background as task (\d+)/.exec(consoleText()) || [])[1];
if (unpack) sh(`wait ${unpack}`);
sh('mkdir /etc');
sh('echo scheme 0 bg -1 wall 1 saver 0 wait 5 > /etc/desktop.cfg');
sh('cp adoptask.c4r /tmp/adoptask.c4r');
sh('chmod 755 /tmp/adoptask.c4r');
typeBytes(vm, new TextEncoder().encode('desktop\n'));
check(until(() => consoleText().includes('desktop: running on the display'), 3000), 'the desktop starts', consoleText().slice(-600));
check(until(() => has(/c4ix@c4ix:\/\$/) && terms().length === 1, 1500), 'its Terminal has a prompt', screenText());
const a = terms()[0];
// a second Terminal, from Go
click(20, SH - TASK_H + 12);
until(() => frame.some(t => t.s.trimEnd() === 'Terminal' && t.y > SH / 3 && t.y < SH - TASK_H), 400);
{ const t = frame.filter(t => t.s.trimEnd() === 'Terminal').pop(); if (t) click(t.x + 5, t.y + 5); }
check(until(() => terms().length === 2, 1500), 'a second Terminal opens from Go', screenText());
const b = terms().find(p => p !== a);

// A names B's shell: not one of A's own processes
button(new RegExp(`^Terminal - task ${a}`)); settle();
type(`/tmp/adoptask.c4r ${b} Stolen\n`);
settle(300);
check(!has(/cannot run it/), 'adoptask runs', screenText());
check(!has(/^Stolen$/), `a program in Terminal ${a} naming task ${b} (Terminal ${b}'s shell) gets no window`, screenText());
button(new RegExp(`^Terminal - task ${b}`)); settle();
type('echo b-is-fine\n');
check(until(() => has(/^b-is-fine/), 900), `and Terminal ${b}'s shell still has its own pipes: it answers`, screenText());

// a program in A's background naming itself: its window, as ever
button(new RegExp(`^Terminal - task ${a}`)); settle();
type('/tmp/adoptask.c4r self Adopted &\n');
check(until(() => has(/^Adopted$/) && has(/^adopted: here/), 1500), 'a program in the background naming itself gets its window, and writes there', screenText());
check(!bad() && !has(/cannot run it/), 'nothing was killed or faulted, and adoptask ran each time', consoleText().split('\n').filter(l => /page fault|killed|panic/.test(l)).join('\n'));

console.log(fail ? 'test-desktop-adopt: FAILED' : 'test-desktop-adopt: passed');
process.exit(fail);
