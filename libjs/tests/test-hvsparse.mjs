// test-hvsparse.mjs -- a sparse guest image in libjs (plan-2gb A5 in the
// browser: hv.js spCall, pcdisk.js SP and XmapDisk), under node, with no
// C4IX: hv.js's window as VM 0's vm drives it, and a guest's disk on a
// worker thread of its own, as the page's guests have. This plays VM 0's
// `vm sparse` helper (C_ALLOC_ASK, then C_ALLOC_DONE with the piece's
// extents, as SYS_FALLOC and SYS_FMAP give them) and checks:
//   - C_DISK of no extents (a sparse image none of whose blocks are made)
//     taken; C_SPARSE: 128 (VM 0, and an id with no disk: -2)
//   - zeros written into a hole ask nothing and read back zeros
//   - a write into a hole waits for its piece, then lands where VM 0 said;
//     the disk's table (a start after this one) has it
//   - a write from an image's start onward asks for pieces ahead too
//   - VM 0's disk full (-28): the guest waits, the log says paused, vm
//     resume (C_RESUME) asks again and the write goes on
//   - vm stop while it waits for a full disk: that write refused
//   - a helper of another disk (an old generation) is told no
//   - c4pc's discard calls (plan-trim: C_TRIMON 45, C_PUNCH_ASK 46,
//     C_PUNCH_DONE 47) answered -1, which vm takes for "none here", and the
//     guest's disk never says it takes discards (BLK_FLAGS 0x200), a BLK_CMD
//     4 refused: libjs's sparse images give nothing back, and need not
//   node libjs/tests/test-hvsparse.mjs
import { Worker } from 'node:worker_threads';
import { HvControl, C, S } from '../hv.js';
import { SECTOR, SP_PIECE, SP, SPS, XmapDisk } from '../pcdisk.js';
import { BlockDevices } from '../blk.js';

const ok = (c, m) => { console.log(`${c ? 'ok  ' : 'FAIL'}  ${m}`); if (!c) process.exitCode = 1; return c; };
const sleep = ms => new Promise(r => setTimeout(r, ms));

const MB = 2047, SECTORS = MB * 2048;
const log = [];
const hv = new HvControl({ post() {} }, { onLog: s => log.push(s) });
hv.disk = { sab: null, sectors: 4 << 20, client: null };
// VM 0's memory: the helper's extents table, at address 0x1000
let mem = new Uint8Array(0);
hv.rdBytes = (addr, len) => addr === 0x1000 && len <= mem.length ? mem.slice(0, len) : null;
const cmd = (c, a0 = 0, a1 = 0, a2 = 0, a3 = 0) => hv.command(c, new Int32Array([a0, a1, a2, a3, 0]));

// guest 1, made, given a disk of no extents
hv.vms[1] = { state: S.MADE, name: 'g', args: '', mb: 64, cpus: 1 };
ok(cmd(C.DISK, 1, 0x1000, 0, SECTORS) === 0, 'C_DISK with no extents: a sparse image none of whose blocks are made, taken');
const v = hv.vms[1];
ok(v.sp && v.sp.w && v.disk.table.length === 0, '... its sparse channel made, its table empty');
ok(cmd(C.SPARSE, 0) === -2 && cmd(C.SPARSE, 3) === -2, "C_SPARSE of VM 0, and of an id with no disk: -2 (vm's \"sparse here\")");
ok(cmd(C.SPARSE, 1) === SP_PIECE, `C_SPARSE of the guest: its piece, ${SP_PIECE} sectors`);
v.state = S.RUN;
const gen = cmd(C.SPGEN, 1);
// c4pc's discards (plan-trim): not here. -1, not -2: vm's helper goes on
ok(cmd(45, 1, 8) === -1 && cmd(46, 1, gen, 0x1000) === -1 && cmd(47, 1, 0, 0) === -1,
  "c4pc's discard calls (45-47, plan-trim): -1, none here (vm's helper goes on serving pieces)");
{
  const bd = new BlockDevices([new XmapDisk({ read: n => new Uint8Array(n * SECTOR), write() {}, flush() {} }, new Int32Array(0), SECTORS)]);
  bd.write32(0x544, 0);
  const fl = bd.read32(0x54c);
  bd.write32(0x550, 0); bd.write32(0x554, 8); bd.write32(0x55c, 4);
  ok(!(fl & 0x200) && bd.read32(0x55c) === -1, `a sparse disk's BLK_FLAGS without discards (0x${fl.toString(16)}), BLK_CMD 4 refused`);
}

// piece P at disk sector BASE + P * 128, in two extents (as 1 KB blocks a
// run apart might be): the helper's answer
const BASE = 100000;
function answer(p, split = true) {
  const lo = p * SP_PIECE, half = SP_PIECE / 2;
  const t = split ? [lo, 0, BASE + lo, half, lo + half, 0, BASE + lo + half, half] : [lo, 0, BASE + lo, SP_PIECE];
  mem = new Uint8Array(new Int32Array(t).buffer);
  return cmd(C.ALLOC_DONE, 1, p, 0x1000, t.length / 4);
}
// the helper: every ask answered, unless FULL (then -28) -- as vm sparse polls
let full = false, asks = [], helping = true;
(async () => {
  while (helping) {
    let p;
    while ((p = cmd(C.ALLOC_ASK, 1, gen)) >= 0) {
      asks.push(p);
      if (full) { mem = new Uint8Array(0); cmd(C.ALLOC_DONE, 1, p, 0, -28); }
      else answer(p, p % 2 === 0);
    }
    await sleep(5);
  }
})();

// the guest's disk on a thread of its own: a fake PC disk (a Map of
// sectors) under its XmapDisk
const guest = new Worker(`
  const { parentPort, workerData } = require('node:worker_threads');
  import(workerData.pcdisk).then(({ XmapDisk, SECTOR }) => {
    const disk = new Map();
    const client = { read(lba, n) { const o = new Uint8Array(n * SECTOR); for (let k = 0; k < n; k++) { const b = disk.get(lba + k); if (b) o.set(b, k * SECTOR); } return o; },
                     write(lba, b) { for (let k = 0; k < b.length / SECTOR; k++) disk.set(lba + k, b.slice(k * SECTOR, (k + 1) * SECTOR)); }, flush() {} };
    const x = new XmapDisk(client, new Int32Array(0), workerData.sectors, new Int32Array(workerData.sab));
    parentPort.on('message', m => {
      try {
        if (m.op === 'write') { x.write(m.lba, new Uint8Array(m.n * SECTOR).fill(m.fill)); parentPort.postMessage({ ok: true, asked: x.spAsked }); }
        else if (m.op === 'read') { const b = x.read(m.lba, m.n); parentPort.postMessage({ ok: true, first: b[0], last: b[b.length - 1], asked: x.spAsked, keys: [...disk.keys()].filter(k => k >= m.lba + 100000 && k < m.lba + m.n + 100000).length }); }
      } catch (e) { parentPort.postMessage({ ok: false, err: e.message }); }
    });
    parentPort.postMessage({ ready: true });
  });`, { eval: true, workerData: { pcdisk: new URL('../pcdisk.js', import.meta.url).href, sectors: SECTORS, sab: v.sp.w.buffer } });
const replies = [];
guest.on('message', m => replies.push(m));
async function ask(m, ms = 5000) {
  const n = replies.length;
  if (m) guest.postMessage(m);
  for (const end = Date.now() + ms; Date.now() < end && replies.length === n; ) await sleep(5);
  return replies.length > n ? replies[n] : null;
}
await ask(null);

try {
  let r = await ask({ op: 'write', lba: 5000, n: 16, fill: 0 });
  ok(r && r.ok && r.asked === 0 && asks.length === 0, 'zeros into a hole: nothing asked of VM 0');
  r = await ask({ op: 'read', lba: 5000, n: 16 });
  ok(r && r.ok && r.first === 0 && r.last === 0, '... they read back zeros');

  r = await ask({ op: 'write', lba: 1000 * SP_PIECE + 10, n: 8, fill: 0xab });
  ok(r && r.ok && asks.length === 1 && asks[0] === 1000, `a write into a hole: its piece (1000) asked, made, then written (${asks.join(',')})`);
  r = await ask({ op: 'read', lba: 1000 * SP_PIECE + 10, n: 8 });
  ok(r && r.ok && r.first === 0xab && r.last === 0xab && r.keys === 8, '... read back, from where VM 0 put the piece');
  const t = v.disk.table;
  ok(t.length === 8 && t[0] === 1000 * SP_PIECE && t[2] === BASE + 1000 * SP_PIECE && t[4] === 1000 * SP_PIECE + 64,
    `... the disk's table has the piece's two extents (a start after this one maps it): ${Array.from(t).join(' ')}`);

  // from the image's start onward: the next pieces too (16 a time)
  asks = [];
  for (let p = 0; p < 3; p++) await ask({ op: 'write', lba: p * SP_PIECE, n: SP_PIECE, fill: 1 + p });
  r = await ask({ op: 'read', lba: 0, n: 3 * SP_PIECE });
  ok(r && r.ok && r.first === 1 && r.last === 3, '3 pieces written from the start, read back');
  ok(asks.length === 16 + 0 || asks.length === 1 + 16, `... pieces asked ahead as it went on: ${asks.length} asks for 3 pieces written (${asks.slice(0, 20).join(',')})`);
  ok(cmd(C.SPHELD, 1) === 0, '... nothing waiting now (C_SPHELD 0)');

  // VM 0's disk full: the guest waits
  full = true; asks = [];
  const pend = ask({ op: 'write', lba: 500000, n: 4, fill: 7 }, 3000);
  await sleep(300);
  ok(log.some(l => /vm1 g: paused, VM 0's disk is full \(28\): vm resume g once there is room/.test(l)), "VM 0's disk full: the log says the guest is paused");
  ok(cmd(C.SPHELD, 1) >= 1, `... C_SPHELD: ${cmd(C.SPHELD, 1)} piece waiting`);
  ok(cmd(C.ALLOC_ASK, 1, gen) === -1, '... and not asked again until vm resume');
  full = false;
  ok(cmd(C.RESUME, 1) === 0, 'vm resume g (running, waiting on its disk): taken');
  r = await pend;
  ok(r && r.ok, '... its pieces asked again, made, and the write done');
  r = await ask({ op: 'read', lba: 500000, n: 4 });
  ok(r && r.ok && r.first === 7, '... read back');

  // vm stop while it waits for a full disk: refused, so it can stop
  full = true;
  const pend2 = ask({ op: 'write', lba: 900000, n: 4, fill: 9 }, 3000);
  await sleep(300);
  cmd(C.STOP, 1, 1);
  r = await pend2;
  ok(r && !r.ok && /past the image's blocks/.test(r.err), `vm stop while it waits on a full disk: that write refused (${r && r.err})`);
  full = false;

  // a helper of another disk's (an old generation): told no
  ok(cmd(C.ALLOC_ASK, 1, gen + 99) === -2, "C_ALLOC_ASK from another disk's helper: -2");
  // a piece's answer that is not the piece: asked again, not taken
  v.sp.asked.add(42); Atomics.store(v.sp.w, SP.ST, SPS.WANT); v.sp.w[SP.MB] = 42; v.sp.w[SP.N] = 1;
  mem = new Uint8Array(new Int32Array([42 * SP_PIECE, 0, 5, 100]).buffer);
  ok(cmd(C.ALLOC_DONE, 1, 42, 0x1000, 1) === -1 && log.some(l => /were not the piece's: asked again/.test(l)), "an answer short of the piece: refused, asked again");
  Atomics.store(v.sp.w, SP.ST, SPS.IDLE);
} finally {
  helping = false;
  await guest.terminate();
}
