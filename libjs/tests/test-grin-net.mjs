// test-grin-net.mjs - grin's network windows (plan-c4dos-net.md N5),
// headless, as test-grin.mjs drives grin.
//
// Two machines in this process, on one cable (two NetCards whose ports
// hand each other their frames): A, the page's C4DOS disk with grin
// (libjs/images/dos), and with NET.SYS and its programs and grin's network
// applications laid over it here (\NET, \GRIN; CONFIG.SYS's DEVICE=NET.SYS);
// and B, a C4DOS of no display whose AUTOEXEC.BAT serves one HTTP answer
// with NC (NC -l -f RESP.TXT 80: what it sends is the whole answer, head
// and body). A is 10.4.0.6, B 10.4.0.7. Then, in grin:
//   - Program Manager has the Network group (NET.SYS is loaded: without, pm_hide hides its items);
//   - Network Status shows the card and its address;
//   - Ping pings B, and its replies come;
//   - Download fetches B's 64 KB onto B: (the home drive), every byte;
//   - Control Panel's Network: an address of one's own, kept in GRIN.INI and
//     applied (the dialog's Now: line says so); Renew, the card's again;
//   - System Update: the version, and Check running UPDATE in a DOS Prompt;
//   - File Transfer: logged in to B's FTPD, a file got, the 64 KB put back;
//   - FTP Server: grin serving B: (writable), B's FTP getting and putting.
//
//   node libjs/tests/test-grin-net.mjs    (make test-grin-net builds what it needs)

import { readFileSync, existsSync, readdirSync } from 'node:fs';
import { join } from 'node:path';
import { createMachine, boot } from '../boot.js';
import { STOP } from '../c4m.js';
import { GuiDevice, CMD } from '../gui-device.js';
import { NetCard } from '../net.js';
import { fileURLToPath } from 'node:url';

const ROOT = fileURLToPath(new URL('../../', import.meta.url));
const DISK = join(ROOT, 'libjs/images/dos');
const DOSNET = join(ROOT, '.dosnet'), APPS = join(ROOT, '.grinapp');
const NETAPPS = ['nstatus', 'nping', 'ndown', 'nftp', 'nftpd'];
let fail = 0;
const check = (cond, what, extra = '') => {
  console.log(`test-grin-net: ${what} ${cond ? 'OK' : 'FAILED'}${!cond && extra ? '\n  ' + String(extra).slice(-1500) : ''}`);
  if (!cond) fail = 1;
  return cond;
};
for (const f of [join(DISK, 'index.json'), join(DISK, 'GRIN/grin.c4r'), join(DOSNET, 'NET.SYS'), ...NETAPPS.map(a => join(APPS, a + '.c4r'))])
  if (!existsSync(f)) { console.log(`test-grin-net: ${f} is missing (make test-grin-net builds it)`); process.exit(1); }

const enc = s => new TextEncoder().encode(s);
const dec = b => Buffer.from(b).toString('latin1');

// ---- A's disk: the page's, read when first opened, with the network laid over it --------
const index = JSON.parse(readFileSync(join(DISK, 'index.json'), 'utf8'));
class LazyDisk extends Map {
  constructor(idx) { super(); this.sizes = new Map(idx); }
  has(n) { return super.has(n) || this.sizes.has(n); }
  get(n) {
    if (super.has(n)) return super.get(n);
    if (!this.sizes.has(n)) return undefined;
    const b = new Uint8Array(readFileSync(join(DISK, n)));
    super.set(n, b);
    return b;
  }
}
const files = new LazyDisk(index);
const netFiles = readdirSync(DOSNET).filter(n => n === 'NET.SYS' || n.endsWith('.c4r'));
for (const n of netFiles) files.set('NET/' + n, new Uint8Array(readFileSync(join(DOSNET, n))));
files.set('NET/c4dos.dir', enc([...netFiles, 'c4dos.dir'].join('\n') + '\n'));
for (const a of NETAPPS) files.set(`GRIN/${a}.c4r`, new Uint8Array(readFileSync(join(APPS, a + '.c4r'))));
files.set('GRIN/c4dos.dir', enc(dec(files.get('GRIN/c4dos.dir')).replace(/\n?$/, '\n') + NETAPPS.map(a => a + '.c4r').join('\n') + '\n'));
files.set('c4dos.dir', enc(dec(files.get('c4dos.dir')).replace(/\n?$/, '\n') + 'NET/\n'));
// (the page's disk has had them since N6; a disk from before, not)
if (!/NET\.SYS/i.test(dec(files.get('config.sys'))))
  files.set('config.sys', enc(dec(files.get('config.sys')).replace(/(DEVICE=CLOCK\.SYS[^\n]*\n)/i, '$1DEVICE=\\NET\\NET.SYS\n')));
if (!/PATH [^\n]*\\NET/i.test(dec(files.get('autoexec.bat'))))
  files.set('autoexec.bat', enc(dec(files.get('autoexec.bat')).replace(/PATH \\GRIN;\\BIN/i, 'PATH \\GRIN;\\BIN;\\NET')));

// ---- B's: C4DOS, NET.SYS, NC, and the HTTP answer it serves ----------------------------
const body = new Uint8Array(65536);
for (let k = 0; k < body.length; k++) body[k] = (k * 7 + (k >> 9)) & 255;
const serve = enc('a file B serves over FTP\r\n'.repeat(200));
const resp = new Uint8Array([...enc(`HTTP/1.1 200 OK\r\nContent-Length: ${body.length}\r\nConnection: close\r\n\r\n`), ...body]);
const bFiles = new Map([
  ['c4dos32.c4r', files.get('c4dos32.c4r')], ['NET.SYS', files.get('NET/NET.SYS')], ['nc.c4r', files.get('NET/nc.c4r')],
  ['ftpd.c4r', files.get('NET/ftpd.c4r')], ['ftp.c4r', files.get('NET/ftp.c4r')], ['ping.c4r', files.get('NET/ping.c4r')],
  ['RESP.TXT', resp], ['SERVE.TXT', serve], ['HELLO.TXT', enc('hello over ftp\r\n')],
  ['BFTP.TXT', enc('open 10.4.0.6\r\nanonymous\r\nguest\r\nls\r\nget GOT.BIN\r\nput HELLO.TXT\r\nbye\r\n')],
  ['config.sys', enc('DEVICE=CLOCK.SYS\r\nDEVICE=CONSOLE.SYS FLUSH\r\nDEVICE=RAMDISK.SYS SIZE=1048576\r\nDEVICE=NET.SYS\r\n')],
  // the HTTP answer for Download; FTPD for File Transfer; then FTP to A's FTP
  // Server window, which it keeps trying (-r:30, once a second) until A's
  // window has started and listens
  ['autoexec.bat', enc('@ECHO OFF\r\nNC -v -l -f RESP.TXT 80\r\nFTPD -w -n 1\r\nFTP -r:30 -s:BFTP.TXT\r\n')],
  ['c4dos.dir', enc('c4dos32.c4r\nNET.SYS\nnc.c4r\nftpd.c4r\nftp.c4r\nping.c4r\nRESP.TXT\nSERVE.TXT\nHELLO.TXT\nBFTP.TXT\nconfig.sys\nautoexec.bat\nc4dos.dir\n')],
]);

// ---- the cable ---------------------------------------------------------------------------
const portA = { onframe: null, send: f => { if (portB.onframe) portB.onframe(f.slice()); } };
const portB = { onframe: null, send: f => { if (portA.onframe) portA.onframe(f.slice()); } };
const cardA = new NetCard(portA, 5), cardB = new NetCard(portB, 6);

// drive B: as the page keeps it (test-grin.mjs's)
const store = new Map();
const homeDrive = () => ({
  files: new Map([...store].map(([n, b]) => [n, b.slice()])), writable: true,
  sink: (n, b) => store.set(n, b.slice()), remove: n => store.delete(n),
});
const gui = new GuiDevice({ w: 640, h: 480 });
const out = [], bout = [];
const vm = createMachine({ arenaMb: 256, mhz: 400, gui, net: cardA, drives: [{ files, writable: false, sink: null }, homeDrive()], onByte: b => out.push(b) });
const vmB = createMachine({ arenaMb: 32, mhz: 400, net: cardB, drives: [{ files: bFiles, writable: false, sink: null }], onByte: b => bout.push(b) });
boot(vm, files.get('c4dos32.c4r'), ['c4dos32.c4r']);
boot(vmB, bFiles.get('c4dos32.c4r'), ['c4dos32.c4r']);
const text = () => dec(out), btext = () => dec(bout);

// ---- the screen (test-grin.mjs's reader, cut down) ---------------------------------------
let frame = [], cur = [], rects = [], curRects = [], gen = 0, clip = null, partial = false;
const within = (r, x, y) => x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
const pump = () => {
  const words = gui.drain();
  for (let i = 0; words && i < words.length; i += words[i]) {
    const t = words[i + 1];
    if (t === CMD.CLEAR) { cur = []; curRects = []; partial = false; }
    if (t === CMD.CLIP) clip = { x: words[i + 2], y: words[i + 3], w: words[i + 4], h: words[i + 5] };
    if (t === CMD.NOCLIP) clip = null;
    if (t === CMD.RECT) {
      const r = { x: words[i + 2], y: words[i + 3], w: words[i + 4], h: words[i + 5], rgb: words[i + 6], gen };
      if (partial && r.w > 0 && r.h > 0) cur = cur.filter(s => s.gen === gen || !within(r, s.x, s.y));
      curRects.push(r);
    }
    if (t === CMD.TEXT2) {
      const n = words[i + 8];
      let s = '';
      for (let k = 0; k < n; k++) s += String.fromCharCode((words[i + 9 + (k >> 2)] >>> ((k & 3) * 8)) & 0xff);
      if (!partial || !clip || within(clip, words[i + 2], words[i + 3])) cur.push({ x: words[i + 2], y: words[i + 3], s, gen });
    }
    if (t === CMD.PRESENT) { frame = cur.slice(); rects = curRects.slice(); gen++; partial = true; }
  }
};
let halted = false;
const run = (cycles = 2e6) => {
  const r = vm.run(cycles);
  vmB.run(cycles / 2);
  pump();
  if (r === STOP.HALT) halted = true;
  return r;
};
const until = (cond, budget = 1500) => { for (let i = 0; i < budget && !halted; i++) { if (cond()) return true; run(); } return cond(); };
const settle = () => { for (let i = 0; i < 20; i++) run(); };
const has = s => frame.some(t => (typeof s === 'string' ? t.s.trimEnd() === s : s.test(t.s)));
const find = s => frame.filter(t => (typeof s === 'string' ? t.s.trimEnd() === s : s.test(t.s)));
const ev = e => { gui.event(e); run(3e5); };
const click = (x, y) => { ev({ kind: 'move', x, y, buttons: 0 }); ev({ kind: 'down', x, y, button: 0 }); ev({ kind: 'up', x, y, button: 0 }); };
const at = s => { const all = find(s); return all[all.length - 1]; };
const clickText = s => { const t = at(s); if (!t) return false; click(t.x + 5, t.y + 5); settle(); return true; };
const key = (code, ch = 0) => { ev({ kind: 'keydown', code, char: ch, mods: 0 }); ev({ kind: 'keyup', code, char: ch, mods: 0 }); settle(); };
// a key's code as the page's keyboard gives it: '.' is 190 (46 would be
// Delete), the rest their own character's
const typeRaw = s => { for (const c of s) key(c === '.' ? 190 : c.charCodeAt(0), c.charCodeAt(0)); };
const runCmd = cmd => {
  clickText('File'); until(() => has('Run...'));
  clickText('Run...');
  if (!until(() => has('Command Line:'))) return false;
  typeRaw(cmd); key(13);
  return true;
};
const screen = () => JSON.stringify(frame.map(t => t.s));
// a window closed from its control-menu box (test-grin.mjs's closeBox), found
// by its title: the smallest rectangle (but a window's height) round its title's first text, so
// that Program Manager's menu is in sight again
const BORDER = 4;
const closeWin = title => {
  const t = find(title)[0];
  if (!t) return false;
  const r = rects.filter(q => q.x < t.x && q.x + q.w > t.x && q.y <= t.y && q.y > t.y - 30 && q.h > 100).sort((p, q) => p.h * p.w - q.h * q.w)[0];
  if (!r) { console.log(`test-grin-net: (no window round ${title} at ${t.x},${t.y}: ${JSON.stringify(rects.filter(q => Math.abs(q.y - t.y) < 40 && q.w > 100).slice(0, 12))})`); return false; }
  click(r.x + BORDER + 9, r.y + BORDER + 9); settle();
  if (until(() => has('Close'), 200)) clickText('Close');
  if (!until(() => !has(title), 200)) { console.log(`test-grin-net: (${title} not closed from ${JSON.stringify(r)}: ${screen()})`); return false; }
  return true;
};

// ---- grin, with the network ----------------------------------------------------------------
check(until(() => has('Program Manager'), 4000), 'grin comes up, with NET.SYS loaded', text());
check(/NET\.SYS +c4net driver[^]*installed: 52:54:00:c4:00:05 +10\.4\.0\.6\/24/.test(text()), "... NET.SYS: the card's MAC and 10.4.0.6/24", text());
check(until(() => has('Network')), "Program Manager has the Network group (NET.SYS is loaded)", screen());

runCmd('NSTATUS');
check(until(() => has('Card: 52:54:00:c4:00:05, link up') && has(/^Address: 10\.4\.0\.6\/24 \(the card's\)/)), 'Network Status: the card and its address', screen());
closeWin('Network Status');

runCmd('NPING 10.4.0.7');
check(until(() => has('Start')), 'Ping opens');
clickText('Start');
check(until(() => has(/^Reply from 10\.4\.0\.7: seq 2,/), 3000), 'Ping: replies from B', screen());
clickText('Stop');
check(until(() => has(/received, 0% lost$/)), '... and Stop sums them up', screen());
closeWin('Ping');

runCmd('NDOWN http://10.4.0.7/ B:GOT.BIN');
check(until(() => has('Download')), 'Download opens');
clickText('Download');
check(until(() => has(/^Done: 65536 bytes to B:GOT\.BIN/), 4000), 'Download: 64 KB from B', screen() + '\n--- B:\n' + btext());
const got = store.get('GOT.BIN') || store.get('got.bin');
check(got && got.length === body.length && got.every((v, k) => v === body[k]), '... onto B:, every byte', got ? got.length : 'none on B:');
closeWin('Download');

// Control Panel's Network: an address of one's own, then the card's again
runCmd('CONTROL');
check(until(() => has('Settings')), 'Control Panel opens');
clickText('Settings'); until(() => has('Network...'));
clickText('Network...');
check(until(() => has('Use this address:') && has(/^Card: 52:54:00:c4:00:05, link up/)), "Control Panel's Network: the card, and the choice", screen());
clickText('Use this address:');
// a prefix NET.SYS would not take: refused, and said why
const pre = at('/');
click(pre.x + 20, pre.y + 5); settle();
key(35); for (let k = 0; k < 4; k++) key(8);
typeRaw('31');
clickText('OK');
check(until(() => has(/^The prefix is 8 to 30/)) && has('Use this address:'), '... OK refuses a prefix of 31, and says why', screen());
click(pre.x + 20, pre.y + 5); settle();
key(35); for (let k = 0; k < 4; k++) key(8);
typeRaw('24');
const addr = at('Address:');
click(addr.x + 100, addr.y + 5); settle();
key(35); for (let k = 0; k < 20; k++) key(8);
typeRaw('10.4.0.9');
clickText('OK');
const ini = store.get('GRIN.INI') || store.get('grin.ini');
check(ini && /netfixed=1/.test(dec(ini)) && /netip=10\.4\.0\.9/.test(dec(ini)), '... OK: kept in GRIN.INI', ini ? dec(ini) : 'no GRIN.INI on B:');
clickText('Settings'); until(() => has('Network...'));
clickText('Network...');
check(until(() => has(/^Now: 10\.4\.0\.9\/24 \(its own\)/)), '... and applied: the address in use is its own', screen());
clickText('Renew');
check(until(() => has(/^Now: 10\.4\.0\.6\/24 \(the card's\)/)), "... Renew: the card's address again", screen());
const ini2 = store.get('GRIN.INI') || store.get('grin.ini');
check(ini2 && /netfixed=0/.test(dec(ini2)), '... and GRIN.INI says so', ini2 ? dec(ini2) : 'none');
clickText('Cancel');

// Control Panel's System Update (N8): this C4DOS's version; Check runs
// UPDATE /CHECK in a DOS Prompt, its answer shown (on this cable no
// repository answers: what it says is UPDATE's own)
clickText('Settings'); until(() => has('System Update...'));
clickText('System Update...');
check(until(() => has(/^This is C4DOS 1\.1\./)), "Control Panel's System Update: this C4DOS's version", screen());
clickText('Check');
check(until(() => has(/UPDATE: /), 8000), '... Check: UPDATE /CHECK in a DOS Prompt, its answer shown', screen());
typeRaw('EXIT'); key(13); settle();
clickText('Close');

// File Transfer: B's FTPD, a file got from it, the downloaded 64 KB put to it
const same = (a, b) => a && b && a.length === b.length && a.every((v, k) => v === b[k]);
runCmd('NFTP 10.4.0.7');
check(until(() => has('Connect')), 'File Transfer opens');
clickText('Connect');
check(until(() => has('SERVE.TXT') && has(/^10\.4\.0\.7: \d+ files\./), 4000), "File Transfer: logged in to B's FTPD, its files listed", screen() + '\n--- B:\n' + btext());
clickText('SERVE.TXT');
clickText('Get');
check(until(() => has(/^Got SERVE\.TXT: 5200 bytes/), 3000) && same(store.get('SERVE.TXT'), serve), '... Get: SERVE.TXT onto B:, every byte', screen());
const putf = at('Put file:');
click(putf.x + 100, putf.y + 5); settle();
typeRaw('B:GOT.BIN');
clickText('Put');
check(until(() => has(/^Put GOT\.BIN: 65536 bytes/), 4000) && /FTPD: received \/GOT\.BIN, 65536 bytes/.test(btext()), "... Put: the downloaded 64 KB to B's FTPD", screen() + '\n--- B:\n' + btext());
clickText('Disconnect');
closeWin('File Transfer');

// FTP Server: grin serving B:, writable; B's FTP gets GOT.BIN and puts HELLO.TXT
runCmd('NFTPD');
check(until(() => has('Start')), 'FTP Server opens');
clickText('Let clients write here (upload, delete)');
clickText('Start');
check(until(() => has(/^Serving B:\/ at ftp:\/\/10\.4\.0\.6\/, uploads allowed/)), 'FTP Server: serving B:, writable', screen());
check(until(() => /ftp: 65536 bytes received/.test(btext()) && store.has('HELLO.TXT'), 8000), "... B's FTP gets GOT.BIN from it, and puts HELLO.TXT", btext());
check(same(store.get('HELLO.TXT'), enc('hello over ftp\r\n')), '... HELLO.TXT onto B:, every byte', store.get('HELLO.TXT') ? dec(store.get('HELLO.TXT')) : 'none');
check(until(() => has(/^received \/HELLO\.TXT, 16 bytes/)), "... and the window's log says so", screen());
clickText('Stop');
check(until(() => has('Stopped.')), '... Stop');

console.log(fail ? 'test-grin-net: FAILED' : 'test-grin-net: all passed');
process.exit(fail);
