// test-desktop-longnames.mjs - long file names on the C4IX desktop,
// headless (plan-longnames M4b): Files lists a 255-byte name and a
// folder of 150 bytes holding a file of 204, whose path is 361 bytes;
// it goes into that folder, renames the file and opens it in the Text
// Editor; the IDE opens it from its file box by its whole path, its file
// pane shows the folders above it, and its box lists the folder's long
// name. Files' names were 64-byte slots, its paths 128 bytes, the kit's
// file box 64 and 256, the IDE's paths 128.
//
// It boots as test-desktop.mjs does, the display read back from the text
// the desktop draws. The images are LN_IMAGES (default src/c4bb/images),
// the kernel LN_KERNEL (default its c4ix32.c4r).
//
//   node libjs/tests/test-desktop-longnames.mjs

import { readFileSync, existsSync } from 'node:fs';
import { join } from 'node:path';
import { createMachine, boot } from '../boot.js';
import { STOP } from '../c4m.js';
import { GuiDevice, CMD } from '../gui-device.js';
import { typeBytes } from '../keys.js';
import { fileURLToPath } from 'node:url';

const ROOT = process.env.LN_IMAGES || fileURLToPath(new URL('../../src/c4bb/images/', import.meta.url));
const KERNEL = process.env.LN_KERNEL || join(ROOT, 'c4ix32.c4r');
const SW = 800, SH = 600, TASK_H = 30;
let fail = 0;
const check = (cond, what, extra = '') => {
  console.log(`test-desktop-longnames: ${what} ${cond ? 'OK' : 'FAILED'}${!cond && extra ? '\n  ' + String(extra).slice(0, 1500) : ''}`);
  if (!cond) fail = 1;
  return cond;
};

// the names: N one of 255 bytes in /tmp, D a folder of 150 there, F a
// file of 204 in D (its path 361 bytes), and F2 what Files renames it to
const N = 'n'.repeat(251) + '.txt', D = 'w'.repeat(150), F = 'z'.repeat(200) + '.txt', F2 = 'z'.repeat(200) + 'q.txt';
const DP = '/tmp/' + D, FP = DP + '/' + F, FP2 = DP + '/' + F2;

const index = JSON.parse(readFileSync(join(ROOT, 'disk/index.json'), 'utf8'));
class LazyDisk extends Map {
  constructor(idx) { super(); this.sizes = new Map(idx); }
  has(n) { return super.has(n) || this.sizes.has(n); }
  get(n) {
    if (super.has(n)) return super.get(n);
    if (!this.sizes.has(n)) return undefined;
    const b = new Uint8Array(readFileSync(join(ROOT, 'disk', n)));
    super.set(n, b);
    return b;
  }
}
const gui = new GuiDevice({ w: 640, h: 480 });
const out = [];
const vm = createMachine({ arenaMb: 64, gui, onByte: b => out.push(b),
                          drives: [{ files: new LazyDisk(index), writable: false, sink: null },
                                   { files: new Map(), writable: true, sink: () => {}, remove: () => {} }] });
boot(vm, new Uint8Array(readFileSync(KERNEL)), ['c4ix32.c4r', '--dev']);
const consoleText = () => Buffer.from(out).toString('latin1');

// the last frame presented: its strings, as test-desktop.mjs reads them
// (a partial frame paints over what it covers)
let frame = [], cur = [], presents = 0, gen = 0, clip = null, partial = false;
const within = (r, x, y) => x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
const cut = (a, b) => {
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
    if (t === CMD.RECT && partial) {
      const r = { x: words[i + 2], y: words[i + 3], w: words[i + 4], h: words[i + 5] };
      const v = clip ? cut(r, clip) : r;
      if (v.w > 0 && v.h > 0) cur = cur.filter(s => s.gen === gen || !within(v, s.x, s.y));
    }
    if (t === CMD.TEXT2) {
      const n = words[i + 8];
      let s = '';
      for (let k = 0; k < n; k++) s += String.fromCharCode((words[i + 9 + (k >> 2)] >>> ((k & 3) * 8)) & 0xff);
      if (!partial || !clip || within(clip, words[i + 2], words[i + 3])) cur.push({ x: words[i + 2], y: words[i + 3], s, adv: words[i + 7], gen });
    }
    if (t === CMD.PRESENT) { frame = cur.slice(); presents++; gen++; partial = true; }
    if (t === CMD.SIZE) sized = { w: words[i + 2], h: words[i + 3] };
  }
  if (sized && (sized.w !== gui.w || sized.h !== gui.h)) gui.event({ kind: 'resize', ...sized });
};
const run = (cycles = 2e6) => { const r = vm.run(cycles); pump(); return r; };
const until = (cond, budget = 400) => { for (let i = 0; i < budget; i++) { if (cond()) return true; if (run() === STOP.HALT) return cond(); } return cond(); };
const settle = () => { for (let i = 0; i < 20; i++) run(); return true; };
const screen = () => frame.filter(t => t.y < SH - TASK_H).map(t => t.s.length > 60 ? t.s.slice(0, 20) + `...(${t.s.length})` : t.s).join(' | ');
const has = re => typeof re === 'string' ? frame.some(t => t.s.trimEnd() === re) : frame.some(t => re.test(t.s));
const find = s => frame.filter(t => (typeof s === 'string' ? t.s.trimEnd() === s : s.test(t.s)));
// monospaced text as lines: an editor draws a line in runs, one string
// each, so a run that starts where the last ended joins it
const rows = () => {
  const mono = frame.filter(t => t.adv > 0).sort((a, b) => a.y - b.y || a.x - b.x);
  const o = [];
  for (const t of mono) {
    const q = o[o.length - 1];
    if (q && q.y === t.y && q.adv === t.adv && t.x === q.x + q.s.length * q.adv) q.s += t.s;
    else if (q && q.y === t.y && t.x >= q.x && t.x < q.x + q.s.length * q.adv) continue;
    else o.push({ ...t });
  }
  return o;
};
const shows = re => has(re) || rows().some(t => re.test(t.s));
const ev = e => { gui.event(e); run(3e5); };
const click = (x, y) => { ev({ kind: 'move', x, y, buttons: 0 }); ev({ kind: 'down', x, y, button: 0 }); ev({ kind: 'up', x, y, button: 0 }); };
const clickText = (s, pick = 'last') => {
  const all = find(s);
  const t = pick === 'last' ? all[all.length - 1] : pick(all);
  if (!t) return false;
  click(t.x + 5, t.y + 5);
  return true;
};
const dbl = (s, pick = 'last') => {
  const all = find(s);
  const t = pick === 'last' ? all[all.length - 1] : pick(all);
  if (!t) return false;
  click(t.x + 5, t.y + 5); click(t.x + 5, t.y + 5);
  return true;
};
const key = (ch, mods = 0, code) => {
  const named = { '\n': 13, '\b': 8, ESC: 27, F2: 113, END: 35 };
  const c = code ?? named[ch] ?? ch.toUpperCase().charCodeAt(0);
  ev({ kind: 'keydown', code: c, char: ch === '\n' ? 10 : ch.length === 1 && c !== 8 ? ch.charCodeAt(0) : 0, mods });
};
// printable keys with keyCode 0, as test-desktop.mjs's txt
const txt = s => { for (const ch of s) key(ch, 0, ch === '\n' ? 13 : 0); };
const menu = (title, item) => { clickText(title); until(() => has(item)); return clickText(item); };
const start = item => { click(20, SH - TASK_H + 12); until(() => has('Power Off...')); const ok = clickText(item); settle(); return ok; };
const explorer = () => {
  const t = frame.find(t => /^Files - /.test(t.s) && t.y < SH - TASK_H);
  return t ? { x: t.x - 27, y: t.y - 7 } : null;
};
// Files' list, right of its tree (a name drawn there whole, however much of it shows)
const inList = all => {
  const e = explorer();
  if (!e) return undefined;
  return all.filter(t => t.x > e.x + 200 && t.x < e.x + 600 && t.y > e.y + 60 && t.y < e.y + 420).pop();
};

// ---- boot, the names made from the shell, the desktop ----------------------------
const sh = cmd => {
  const c0 = consoleText().length;
  typeBytes(vm, new TextEncoder().encode(cmd + '\n'));
  until(() => /c4ix@c4ix:\/\$ ?$/.test(consoleText().slice(c0).trimEnd() + ' '));
  return consoleText().slice(c0);
};
check(until(() => consoleText().includes('c4ix@c4ix:/$'), 2000), 'C4IX boots to its shell');
typeBytes(vm, new TextEncoder().encode('wait 4\n'));
until(() => consoleText().includes('[4] done (0)'), 3000);
sh('mkdir /etc');
sh('echo scheme 0 bg -1 wall 1 saver 0 wait 5 > /etc/desktop.cfg');
sh(`echo top > /tmp/${N}`);
sh(`mkdir ${DP}`);
sh(`echo inside the long folder > ${FP}`);
{
  const l = sh(`ls ${DP}`);
  check(l.includes(F) && sh(`cat ${FP}`).includes('inside the long folder'), `the shell makes a ${FP.length}-byte path, and reads it`, l.slice(-400));
}
typeBytes(vm, new TextEncoder().encode('desktop\n'));
check(until(() => consoleText().includes('desktop: running on the display')), 'desktop starts from the console');
check(until(() => gui.w === SW && gui.h === SH && presents > 0 && has(/c4ix@c4ix:\/\$/), 800), 'and draws, its Terminal at a prompt', screen());

// ---- Files ------------------------------------------------------------------------
start('Files');
check(until(() => has('Files - /')), 'Files opens at the root', screen());
dbl('tmp', inList);
check(until(() => has('Files - /tmp') && !!inList(find(N)) && !!inList(find(D))),
  `/tmp lists the 255-byte name and the ${D.length}-byte folder whole`, screen());
dbl(D, inList);
// (a title is cut to its bar's width: the address field shows the path's end)
check(until(() => has(/^Files - \/tmp\/w{20}/) && !!inList(find(F)) && find(/^\/tmp\/w+$/).some(t => t.s.length > 60)),
  `into the folder: its title and address are the path, and it lists the ${F.length}-byte name`, screen());
// Rename (F2): the box holds the whole name; the caret at its end, a q before .txt
clickText(F, inList);
key('F2');
check(until(() => has('Rename') && has('New name:')), 'F2 asks for its new name', screen());
for (let i = 0; i < 4; i++) key('', 0, 37);              // Left, past ".txt"
txt('q');
key('\n');
check(until(() => !!inList(find(F2)) && !inList(find(F))), 'and renames it to a name of 205 bytes', screen());
check(sh(`ls ${DP}`) !== null, 'the shell is still there');
// Enter opens it in the Text Editor (not a source)
clickText(F2, inList);
key('\n');
check(until(() => shows(/inside the long folder/)), 'Enter opens it in the Text Editor, which reads it whole', screen());
key('ESC');
settle();

// ---- the IDE: its file box, by the whole path; its file pane --------------------------
start('IDE');
check(until(() => has('Untitled - IDE')), 'Go > IDE opens', screen());
menu('File', 'Open...');
check(until(() => has('Look in:')), 'File > Open... is the file box', screen());
txt(FP2);
key('\n');
check(until(() => has(/^z{40}/) && shows(/inside the long folder/) && !has('Look in:')),
  `the box takes the ${FP2.length}-byte path typed, and the IDE opens it, titled by its name`, screen());
check(until(() => has(D) && has(F2)), 'its file pane opens the folders above it and shows the long names', screen());
// the box again: it starts in the file's own folder, listing the file
menu('File', 'Open...');
check(until(() => has('Look in:') && find(F2).length >= 2), "File > Open... starts in the file's folder and lists its long name", screen());
key('ESC');
settle();

console.log(fail ? 'test-desktop-longnames: FAILED' : 'test-desktop-longnames: all OK');
process.exit(fail);
