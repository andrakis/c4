// test-desktop-termcap.mjs - what the desktop's Terminal tells the programs
// it runs about itself, and its cursor, as they see it (docs/c4ix-
// terminal.md). The user's report of 2026-12-27: in a Terminal btop drew
// ASCII graphs in 16 colours and vim showed no cursor, where over ssh both
// were right.
//
// - The Terminal draws its cursor (a cell wide, 2 pixels tall at the cell's
//   foot, textgrid.c tg_draw) where the cursor is, hides it for CSI ? 25 l
//   (DECTCEM) and shows it again for CSI ? 25 h.
// - What it runs has TERM=c4ix-256color (term.c term_type) and no COLORTERM,
//   and that entry is in the terminfo database (ncurses's port).
// - vim's cursor is drawn where vim's ruler says it is, once vim has drawn.
// - btop (ports/btop) is not in its tty mode: braille in its graphs (the
//   Terminal's 2 by 2 dots) and more colours than the 16. Its log says so.
//   Before, libc's ttyname said /dev/tty for the Terminal's pipes, which btop
//   takes for a Linux text console.
//
// Each check is skipped, and says so, when the disk lacks the program (vim,
// btop: the ports, ports/README.md).
//
// IMAGES (default src/c4bb/images), MB (default 64), DBASE.
//
//   node libjs/tests/test-desktop-termcap.mjs

import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { createMachine, boot } from '../boot.js';
import { STOP } from '../c4m.js';
import { GuiDevice, CMD } from '../gui-device.js';
import { typeBytes } from '../keys.js';
import { fileURLToPath } from 'node:url';

const ROOT = process.env.IMAGES || fileURLToPath(new URL('../../src/c4bb/images/', import.meta.url));
const MB = Number(process.env.MB || 64);
// the machine's time (libjs reads the host's clock only through Date): the same run each time
const RealDate = Date, BASE = Number(process.env.DBASE || 1798700000000);
let vm = null;
const now = () => BASE + (vm ? Math.floor(vm.dev.simMs()) : 0);
globalThis.Date = class extends RealDate {
  constructor(...a) { if (a.length) super(...a); else super(now()); }
  static now() { return now(); }
};
let fail = 0;
const check = (cond, what, extra = '') => {
  console.log(`test-desktop-termcap: ${what} ${cond ? 'OK' : 'FAILED'}${!cond && extra ? '\n  ' + String(extra).slice(-1500) : ''}`);
  if (!cond) fail = 1;
  return cond;
};
const skip = what => console.log(`test-desktop-termcap: ${what}: skipped`);

const vfs = readFileSync(join(ROOT, 'disk/c4ix.vfs.txt'), 'utf8');
const onDisk = name => new RegExp(`^\\s*${name}: `, 'm').test(vfs);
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
const SW = 800, SH = 600, CW = 8, CH = 16;
const gui = new GuiDevice({ w: SW, h: SH });
const out = [];
vm = createMachine({ arenaMb: MB, mmu: true, gui, drives, onByte: b => out.push(b) });
boot(vm, new Uint8Array(readFileSync(join(ROOT, 'c4ix32.c4r'))), ['c4ix32.c4r']);
const consoleText = () => Buffer.from(out).toString('latin1');

// The Terminal as last drawn: each frame presented that drew the Terminal
// again (its black background, all of it: term_draw) -- its strings and its
// rectangles, in the order drawn. Frames of the taskbar alone are passed over.
let frame = [], rects = [], cur = [], curRects = [];
const pump = () => {
  const words = gui.drain();
  for (let i = 0; words && i < words.length; i += words[i]) {
    const t = words[i + 1];
    if (t === CMD.CLEAR) { cur = []; curRects = []; }
    if (t === CMD.RECT) curRects.push({ x: words[i + 2], y: words[i + 3], w: words[i + 4], h: words[i + 5], rgb: words[i + 6] });
    if (t === CMD.TEXT2) {
      const n = words[i + 8];
      let s = '';
      for (let k = 0; k < n; k++) s += String.fromCharCode((words[i + 9 + (k >> 2)] >>> ((k & 3) * 8)) & 0xff);
      cur.push({ x: words[i + 2], y: words[i + 3], rgb: words[i + 4], adv: words[i + 7], s });
    }
    if (t === CMD.PRESENT) {
      if (curRects.some(r => r.rgb === 0 && r.w > 500 && r.h > 300)) { frame = cur; rects = curRects; }
      cur = []; curRects = [];
    }
  }
};
let halted = false;
const run = () => { const r = vm.run(2e6); if (r === STOP.HALT || vm.dev.halted) halted = true; pump(); };
const until = (cond, budget = 400) => { for (let i = 0; i < budget && !halted; i++) { if (cond()) return true; run(); } return cond(); };
const sh = cmd => {
  const c0 = consoleText().length;
  typeBytes(vm, new TextEncoder().encode(cmd + '\n'));
  until(() => /c4ix@c4ix:\/\$ ?$/.test(consoleText().slice(c0).trimEnd() + ' '), 3000);
};
const ev = e => { gui.event(e); vm.run(3e5); pump(); };
// keys as test-desktop gives them (a keydown alone, its character with it)
const key = (ch, mods = 0) => {
  const named = { '\n': 13, ESC: 27 };
  const c = named[ch] ?? ch.toUpperCase().charCodeAt(0);
  ev({ kind: 'keydown', code: c, char: ch === '\n' ? 10 : ch.length === 1 ? ch.charCodeAt(0) : 0, mods });
};
const type = s => { for (const ch of s) key(ch); };
const termText = s => frame.filter(t => t.adv === CW && (typeof s === 'string' ? t.s.trimEnd() === s : s.test(t.s)));
const has = re => termText(re).length > 0;
const screen = () => frame.filter(t => t.adv === CW).sort((a, b) => a.y - b.y || a.x - b.x).map(t => t.s.trimEnd()).join('\n');
// the machine run on a while (true, to go on a condition)
const idle = (n = 60) => { until(() => false, n); return true; };
// the cursor as drawn: a cell wide, 2 tall, inside the Terminal's black
// background. Not anything that size elsewhere in the frame: the taskbar's
// CPU meter is 8 wide and 2 tall at 11-17% (shell.c), and a frame that
// draws the Terminal may draw the taskbar too
const termBg = () => rects.find(r => r.rgb === 0 && r.w > 500 && r.h > 300);
const cursors = () => {
  const b = termBg();
  return rects.filter(r => r.w === CW && r.h === 2 && b &&
    r.x >= b.x && r.x + r.w <= b.x + b.w && r.y >= b.y && r.y + r.h <= b.y + b.h);
};
const bad = () => /page fault|killed|panic/.test(consoleText());

check(until(() => consoleText().includes('c4ix@c4ix:/$'), 3000), `C4IX boots in ${MB} MB, MMU on`);
const unpack = (/unpacking c4ix-root\.tgz in the background as task (\d+)/.exec(consoleText()) || [])[1];
if (unpack) sh(`wait ${unpack}`);
// no screen saver: headless, an idle machine would reach it
sh('mkdir /etc');
sh('echo scheme 0 bg -1 wall 1 saver 0 wait 5 > /etc/desktop.cfg');
typeBytes(vm, new TextEncoder().encode('desktop\n'));
check(until(() => consoleText().includes('desktop: running on the display'), 3000), 'the desktop starts', consoleText().slice(-600));
check(until(() => has(/c4ix@c4ix:\/\$/), 1500), 'its Terminal has a prompt', screen());

// The grid's first cell: the shell's first line is row 0, the prompt's first
// character column 0. A cell's text is drawn a pixel below its top
// (tg_draw), and the cursor 3 pixels above its foot
const X0 = termText(/^c4ix@c4ix:/)[0].x;
const first = frame.filter(t => t.adv === CW && t.x === X0).sort((a, b) => a.y - b.y)[0];
const Y0 = first.y - 1;
const cell = (r, c) => ({ x: X0 + c * CW, y: Y0 + r * CH + CH - 3 });
const at = (r, c) => cursors().some(q => q.x === cell(r, c).x && q.y === cell(r, c).y);
const rowOf = t => (t.y - 1 - Y0) / CH;
const lastPrompt = () => termText(/^c4ix@c4ix:\/\$/).sort((a, b) => b.y - a.y)[0];
const atPrompt = () => { const p = lastPrompt(); return p && at(rowOf(p), 13); };   // "c4ix@c4ix:/$ " is 13
check(atPrompt() && cursors().length === 1, 'the cursor is drawn after the prompt', JSON.stringify(cursors()));

// ---- TERM and COLORTERM
type('echo "$TERM, $COLORTERM."\n');
check(until(() => has('c4ix-256color, .') && atPrompt(), 800), 'what a Terminal runs has TERM=c4ix-256color and no COLORTERM', screen());
type('ls /usr/share/terminfo/c\n');
check(until(() => has(/(^|\s)c4ix-256color(\s|$)/) && atPrompt(), 800), 'and its terminfo entry is on the disk', screen());

// ---- DECTCEM: ESC [ ? 25 l hides the cursor, ESC [ ? 25 h shows it
type("printf '\\033[?25l'\n");
check(until(() => has(/printf/) && lastPrompt() && rowOf(lastPrompt()) > rowOf(termText(/printf/).pop()), 800) && idle() && cursors().length === 0,
  'CSI ? 25 l: the cursor is hidden', JSON.stringify(cursors()) + '\n' + screen());
type('echo still hidden\n');
check(until(() => has('still hidden'), 800) && idle() && cursors().length === 0, 'and stays hidden as more is written', JSON.stringify(cursors()));
type("printf '\\033[?25h'\n");
check(until(() => atPrompt(), 800) && cursors().length === 1, 'CSI ? 25 h: it is drawn again, after the prompt', JSON.stringify(cursors()) + '\n' + screen());
type('clear\n');
until(() => atPrompt() && rowOf(lastPrompt()) === 0, 800);

// ---- vim's cursor, where its ruler says, once it has drawn
if (!onDisk('vim')) skip('vim is not on the disk');
else {
  type('vim /tmp/termcap.txt\n');
  const ruler = re => termText(re).some(t => rowOf(t) === 24);
  check(until(() => frame.filter(t => /^~/.test(t.s)).length > 20 && ruler(/0,0-1\s+All/), 4000) && idle(200) && at(0, 0),
    'vim: its cursor is drawn at row 1, column 1', JSON.stringify(cursors()) + '\n' + screen());
  type('ihello');
  key('ESC');
  check(until(() => has(/^hello/) && ruler(/1,5\s+All/), 1500) && idle(200) && at(0, 4) && cursors().length === 1,
    'after ihello and Esc: at row 1, column 5', JSON.stringify(cursors()) + '\n' + screen());
  type('oworld!');
  key('ESC');
  check(until(() => has(/^world!/) && ruler(/2,6\s+All/), 1500) && idle(200) && at(1, 5) && cursors().length === 1,
    'after o, world! and Esc: at row 2, column 6', JSON.stringify(cursors()) + '\n' + screen());
  type(':qa!\n');
  check(until(() => atPrompt(), 1500), 'vim quits, the cursor after the prompt again', screen());
}

// ---- btop: not its tty mode
if (!onDisk('btop')) skip('btop is not on the disk');
else {
  // its config and its log in /tmp (a Terminal's shell has no HOME)
  type('export HOME=/tmp\n');
  until(() => atPrompt(), 400);
  type('export XDG_STATE_HOME=/tmp\n');
  until(() => atPrompt(), 400);
  type('btop --debug\n');
  // its boxes drawn (their titles), then a few updates
  until(() => has(/proc/) && has(/mem/) && cursors().length === 0, 6000);
  idle(400);
  const dots = rects.filter(r => r.w === 2 && r.h === 2).length;
  const vga = new Set([0x000000, 0xaa0000, 0x00aa00, 0xaa5500, 0x0000aa, 0xaa00aa, 0x00aaaa, 0xc0c0c0,
    0x555555, 0xff5555, 0x55ff55, 0xffff55, 0x5555ff, 0xff55ff, 0x55ffff, 0xffffff]);
  const colours = new Set([...rects.map(r => r.rgb), ...frame.filter(t => t.adv === CW).map(t => t.rgb)]);
  const beyond = [...colours].filter(c => !vga.has(c)).length;
  // in its tty mode (before 2026-12-27) the frame had 2 dots and 2 colours
  // past the 16, the window's own; out of it, some 300 dots and 20 colours
  check(has(/proc/) && dots >= 50, `btop: braille in its graphs (${dots} dots)`, screen());
  check(beyond >= 8, `btop: colours past the 16 (${beyond} of ${colours.size})`, [...colours].map(c => c.toString(16)).join(' '));
  key('q');
  check(until(() => atPrompt(), 1500), 'q quits btop', screen());
  type('grep -c "TTY mode enabled: 0" /tmp/btop.log\n');
  check(until(() => has(/^1\s*$/) && atPrompt(), 800), 'its log: "TTY mode enabled: 0"', screen());
}

check(!bad(), 'nothing faulted or was killed', consoleText().split('\n').filter(l => /page fault|killed|panic/.test(l)).join('\n'));
console.log(`test-desktop-termcap: ${fail ? 'FAILED' : 'all OK'}`);
process.exit(fail);
