// test-desktop-hv.mjs - Machines' Create VM on the hypervisor's control
// machine's desktop (docs/c4pc-hypervisor.md), headless.
//
// Boots C4IX as VM 0 of libjs's hypervisor (hv.js; no guest is started,
// so the host starts none) with a display, and starts the desktop, which
// opens Machines when the hypervisor is there. Its Create VM form: the
// Name box as long as the number boxes, what each field takes beside it,
// a Network list (nat and lan, each said what it is), and how to install
// C4IX once the machine is made under the buttons (c4si, then a restart:
// c4si has it boot from its disk). A machine made from it
// on lan (vm create ... net=lan, in a Terminal), then its name given again:
// refused, in red beside the Name and in the status line. Backspace, as
// the PC's keyboard gives it (DEL), takes a digit back in Memory. Summary
// is the machine's screen under a line of its state and the Sharp box; the
// Status box is on its own tab.
// The screen is read back as test-desktop.mjs reads it: the strings of the
// last frame presented, clicked by the text drawn on them.
//
//   node libjs/tests/test-desktop-hv.mjs     (IMAGES: the images' directory)

import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { createMachine, boot } from '../boot.js';
import { STOP } from '../c4m.js';
import { GuiDevice, CMD } from '../gui-device.js';
import { typeBytes } from '../keys.js';
import { HvControl } from '../hv.js';
import { HvNet, newChannel } from '../hvnet.js';

const ROOT = process.env.IMAGES || fileURLToPath(new URL('../../src/c4bb/images/', import.meta.url));
const SW = 800, SH = 600;
let fail = 0;
const check = (cond, what, extra = '') => {
  console.log(`test-desktop-hv: ${what} ${cond ? 'OK' : 'FAILED'}${!cond && extra ? '\n  ' + String(extra).slice(0, 1500) : ''}`);
  if (!cond) fail = 1;
  return cond;
};

// the disk, read from the host as the machine opens each file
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
// the hypervisor: VM 0's window, its systems the build's (vm create writes
// host:c4ix), a switch with nat and lan; no guest is started here
const systems = { c4ix: { image: join(ROOT, 'c4ix32.c4r'), disk: join(ROOT, 'disk') } };
const host = { systems, hostInfo: () => ['host node (test-desktop-hv)', 'images host'], post() {}, end() {} };
const hvc = new HvControl(host, { mhz: 200, memMb: 1024, vm0Mb: 64, capMb: 512 });
hvc.net = new HvNet(newChannel(), '', () => {});

const gui = new GuiDevice({ w: 640, h: 480 });
const out = [];
const vm = createMachine({ arenaMb: 64, gui, hv: hvc, onByte: b => out.push(b),
                          drives: [{ files: new LazyDisk(index), writable: false, sink: null }] });
boot(vm, new Uint8Array(readFileSync(join(ROOT, 'c4ix32.c4r'))), ['c4ix32.c4r']);
const consoleText = () => Buffer.from(out).toString('latin1');

// The screen: the strings of the last frame presented. A frame that does
// not begin with CLEAR paints over part of the one before: a rectangle it
// fills, inside its clip, covers the strings under it.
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
      if (!partial || !clip || within(clip, words[i + 2], words[i + 3]))
        cur.push({ x: words[i + 2], y: words[i + 3], s, rgb: words[i + 4], font: words[i + 6], gen });
    }
    if (t === CMD.PRESENT) { frame = cur.slice(); presents++; gen++; partial = true; }
    if (t === CMD.SIZE) sized = { w: words[i + 2], h: words[i + 3] };
  }
  if (sized && (sized.w !== gui.w || sized.h !== gui.h)) gui.event({ kind: 'resize', ...sized });
};
const run = (cycles = 2e6) => { const r = vm.run(cycles); pump(); return r; };
const until = (cond, budget = 400) => { for (let i = 0; i < budget; i++) { if (cond()) return true; if (run() === STOP.HALT) return cond(); } return cond(); };
const settle = () => { for (let i = 0; i < 20; i++) run(); return true; };
const screen = () => frame.map(t => t.s).join('\n');
const has = re => typeof re === 'string' ? frame.some(t => t.s.trimEnd() === re) : frame.some(t => re.test(t.s));
const find = s => frame.filter(t => (typeof s === 'string' ? t.s.trimEnd() === s : s.test(t.s)));
const one = s => find(s).pop();
const ev = e => { gui.event(e); run(3e5); };
const click = (x, y) => { ev({ kind: 'move', x, y, buttons: 0 }); ev({ kind: 'down', x, y, button: 0 }); ev({ kind: 'up', x, y, button: 0 }); };
const clickText = (s, dx = 5, dy = 5) => { const t = one(s); if (!t) return false; click(t.x + dx, t.y + dy); return true; };
const key = (ch, code) => {
  const c = code ?? (ch === '\n' ? 13 : ch === '\b' ? 8 : ch.toUpperCase().charCodeAt(0));
  ev({ kind: 'keydown', code: c, char: ch === '\n' ? 10 : c !== 8 ? ch.charCodeAt(0) : 0, mods: 0 });
};
const type = s => { for (const ch of s) key(ch); };
const sh = cmd => {
  const c0 = consoleText().length;
  typeBytes(vm, new TextEncoder().encode(cmd + '\n'));
  until(() => /c4ix@control:\/\$ ?$/.test(consoleText().slice(c0).trimEnd() + ' '));
  return consoleText().slice(c0);
};

// ---- boot VM 0, start the desktop ----------------------------------------------
check(until(() => consoleText().includes('c4ix@control:/$'), 2000), 'C4IX boots as the hypervisor\'s control machine', consoleText().slice(-400));
sh('mkdir /etc');
sh('echo scheme 0 bg -1 wall 1 saver 0 wait 5 > /etc/desktop.cfg');
typeBytes(vm, new TextEncoder().encode('desktop\n'));
check(until(() => consoleText().includes('desktop: running on the display')), 'desktop starts from the console');
check(until(() => gui.w === SW && gui.h === SH && has('Create VM'), 800), 'it opens Machines, with Create VM', screen());

// ---- Create VM's form ---------------------------------------------------------------
clickText('Create VM');
settle();
check(until(() => has('Installing C4IX on its disk, once it is made')), 'Create VM shows its form', screen());
// the form's labels: at its title's left (Create VM, bold), not the page's under it
const label = s => {
  const title = frame.filter(t => t.s.trimEnd() === 'Create VM' && t.font === 2).pop();
  return frame.filter(t => t.s.trimEnd() === s && title && t.x === title.x).pop();
};
const nameL = label('Name'), memL = label('Memory (MB)');
const nameH = one(/^letters, digits, - and _/), memH = one(/^16 to 1024 MB$/), diskH = one(/^0 to 1048575 MB \(1 TB\): 512 or more to install C4IX/);
check(nameL && nameH && memH && Math.abs(nameH.y - nameL.y) < 4 && nameH.x === memH.x,
  'the Name box is as long as the number boxes, what it takes beside it', JSON.stringify({ nameL, nameH, memH }));
check(memL && memH && Math.abs(memH.y - memL.y) < 4 && diskH && one(/^0 to 2048 MB: where C4IX's MMU/),
  'each number field says what it takes beside it (memory, disk, swap)', screen());
const nat = () => one(/^nat: behind c4pc's router/), lan = () => one(/^lan: on the PC's own LAN/);
check(label('Network') && nat() && lan() && nat().font !== lan().font,
  'a Network list, nat chosen, nat and lan each said what it is (the chosen one bold)', screen());
check(has(/^1\. Start it, .*type c4si in a Terminal/) && has(/^2\. Restart it: c4si has it boot from its disk from then on\.$/),
  'under the buttons: c4si in it, then a restart (c4si has it boot from its disk)', screen());
check(!has(/^A name of letters, digits/), 'the old words at the bottom are gone');

// lan, from the list; then a name, and Create
const natFont = nat().font;
const netL = label('Network');
const natItem = frame.filter(t => t.s.trimEnd() === 'nat' && Math.abs(t.y - netL.y) < 6).pop();
check(natItem && (click(natItem.x + 5, natItem.y + 5), settle(), true) && clickText('lan') && settle() && lan().font === natFont,
  'lan chosen from the list: its words bold now', screen());
type('web');
settle();
check(one(/^letters, digits, - and _/) && !has(/there is a machine of that name already/), 'web, a new name: not edged, its words as before', screen());
// a disk of 16 MB, for Status's line of what it takes of VM 0's disk
const diskF = () => { const h = one(/^0 to 1048575 MB \(1 TB\)/) || one(/^0 to \d+ MB/); return h && frame.filter(t => /^\d+$/.test(t.s.trimEnd()) && Math.abs(t.y - h.y) < 6 && t.x < h.x).pop(); };
const d0 = diskF();
// no PC disk here (/vm in VM 0's memory): no sparse disks, so no disk
// unless one is asked for (with the PC disk, 2047 MB sparse; c4pc's 2048)
check(d0 && d0.s.trimEnd() === '0', 'the Hard disk field starts at 0 here (no PC disk: no sparse disks)', JSON.stringify(d0));
check(d0 && (click(d0.x + 2, d0.y + 5), ev({ kind: 'keydown', code: 35, char: 0, mods: 0 }), ev({ kind: 'keydown', code: 8, char: 127, mods: 0 }),
  type('16'), settle(), diskF() && diskF().s.trimEnd() === '16'), 'the Hard disk field: 16 typed', JSON.stringify(diskF()));
clickText('Create');
check(until(() => has(/vm\/web\/vm\.cfg made/), 1500), 'Create runs vm create in a Terminal: /vm/web made', screen());

// the same name again: refused
clickText('Machines', 5, 5);
settle();
check(until(() => has(/^web: being made in a Terminal/)), 'Machines says it is being made', screen());
check(clickText('Create VM') && until(() => has('Installing C4IX on its disk, once it is made')), 'Create VM again', screen());
type('web');
settle();
check(has('there is a machine of that name already'), 'web again: "there is a machine of that name already" beside the Name', screen());
clickText('Create');
settle();
check(has(/^Not made: there is a machine web already\. Choose another name\.$/) && has('Installing C4IX on its disk, once it is made'),
  'Create: not made, the status line says why, the form stays', screen());
key('ESC', 27);
settle();

// Backspace in a number field: the PC's keyboard gives it as DEL (127),
// which the number fields refused as a character that is no digit
check(clickText('Create VM') && until(() => has('Installing C4IX on its disk, once it is made')), 'Create VM a third time', screen());
const memNow = () => {
  const h = one(/^16 to 1024 MB$/);
  return h && frame.filter(t => /^\d+$/.test(t.s.trimEnd()) && Math.abs(t.y - h.y) < 6 && t.x < h.x).pop();
};
const m0 = memNow();
const typed = m0 && (click(m0.x + 2, m0.y + 5), ev({ kind: 'keydown', code: 35, char: 0, mods: 0 }), key('7'), settle(), memNow());
const back = typed && (ev({ kind: 'keydown', code: 8, char: 127, mods: 0 }), settle(), memNow());
check(m0 && typed && back && typed.s.trimEnd() === m0.s.trimEnd() + '7' && back.s.trimEnd() === m0.s.trimEnd(),
  'Memory: a 7 typed, then Backspace (DEL, as the PC\'s keyboard gives it) takes it back',
  JSON.stringify({ m0: m0 && m0.s, typed: typed && typed.s, back: back && back.s }));
key('ESC', 27);
settle();

// Summary: the machine's screen with a line of its state and the scale's
// box over it; the Status box on a tab of its own
check(until(() => has('web')) && clickText('web') && settle() && has('Sharp: whole-number scale') && !has('Start at boot'),
  'Summary: a line of web\'s state, Sharp, the screen; not the Status box', screen());
check(clickText('Status') && settle() && has('Start at boot') && has('CPU, a second') && !has('Sharp: whole-number scale'),
  'the Status tab: the Status box and the CPU', screen());
// web's 16 MB disk: here /vm is in VM 0's memory, so no disk of VM 0's holds it
// (on c4pc's: "16 of 16 MB on VM 0's disk, N MB free", vm info's figures)
check(has('Its image') && has("16 MB, not on a disk of VM 0's"), "Status: its image, 16 MB, not on a disk of VM 0's", screen());

console.log(fail ? 'test-desktop-hv: FAILURES' : 'test-desktop-hv: all OK');
process.exit(fail);
