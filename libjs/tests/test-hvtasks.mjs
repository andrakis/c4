// test-hvtasks.mjs -- a guest's tasks in libjs's hypervisor (hv.js's TASKS,
// 52: docs/c4pc-vmtop.md, plan-vmtop V1), under node, with no C4IX: VM 0's
// side (HvControl) and a guest's (HvGuest) on one block, as the page's and
// cli.js's are, a guest's memory a plain array. Checks, as
// test-c4pc-tasks.sh does with c4pc's hv.c:
//   - VM 0's read before any put: the header alone (HVT1, 32 bytes, the
//     state, 32 bits, put 0), the guest marked wanted and a wake posted; a
//     second read soon after posts none
//   - the guest's ask (A1 0): 0 before VM 0 asked, 1 after; its put by a call
//     record (one store, hvcall.h's): 1 (still wanted); at once again: -1
//   - VM 0 reads it back cleaned: an escape-named task's name and command
//     line '?' for each byte not printable, its state letter '?', the bytes
//     after a name's NUL 0; the age is now - put
//   - refused (-1, the record kept): too short, too long, not TSK1, more
//     tasks than its length holds; VM 0's form of the call (nothing written to
//     the guest), another id, VM 0's own (0), a buffer under the header
//   - a read into fewer bytes: that many
//   - paused: the record kept, the state 4; halted: dropped (put 0)
//   - the guest's register calls leave RES as it was (its kernel's)
//   node libjs/tests/test-hvtasks.mjs
import { HvControl, HvGuest, C, S, W } from '../hv.js';

const ok = (c, m) => { console.log(`${c ? 'ok  ' : 'FAIL'}  ${m}`); if (!c) process.exitCode = 1; return c; };
const sleep = ms => new Promise(r => setTimeout(r, ms));

const posts = [];
const hv = new HvControl({ post: m => posts.push(m) }, {});
// VM 0's memory: a buffer at 0x10000
const vm0 = new Uint8Array(1 << 17);
hv.rdBytes = (a, n) => a + n <= vm0.length ? vm0.slice(a, a + n) : null;
hv.wrBytes = (a, b) => { if (a + b.length > vm0.length) return 0; vm0.set(b, a); return b.length; };
const cmd = (c, a0 = 0, a1 = 0, a2 = 0, a3 = 0) => hv.command(c, new Int32Array([a0, a1, a2, a3, 0]));

// guest 1, running, its HvGuest on the same block; its memory a plain array
hv.vms[1] = { state: S.RUN, name: 'g', args: '', mb: 64, cpus: 1, runId: 1 };
Atomics.store(hv.slots[1].w, W.RUNID, 1);
const mem = new Uint8Array(1 << 16);
const arena = {
  dmaRead: (a, n) => mem.slice(a, a + n),
  dmaWrite: (a, b) => { mem.set(b, a); return b.length; },
};
const g = new HvGuest(hv.sab, 1, 1, () => {});
g.attach({ arena });
// the guest's call by a record at 0x100 (one store: 0x80000000 | ADDR >> 2), its answer
function gcall(c, a0, a1, a2 = 0) {
  const r = new Int32Array([c, a0, a1, a2, 0, -1234567890]);
  mem.set(new Uint8Array(r.buffer), 0x100);
  g.write32(0x574, (0x80000000 | (0x100 >> 2)) | 0);
  return new Int32Array(mem.slice(0x100 + 20, 0x100 + 24).buffer)[0];
}

// a record of three tasks at 0x1000 in the guest's memory (tasksprobe.c's)
const REC = 0x1000, HEAD = 64, ENTRY = 128;
function record(n, magic = 'TSK1') {
  const r = new Uint8Array(HEAD + n * ENTRY), d = new DataView(r.buffer);
  r.set([...magic].map(c => c.charCodeAt(0)));
  d.setUint16(4, HEAD, true); d.setUint16(6, ENTRY, true); d.setUint32(8, n, true); d.setUint32(12, n, true);
  d.setUint32(16, 123456, true); d.setUint32(24, 1, true);
  const task = (k, id, st, uid, name, cmd) => {
    const e = HEAD + k * ENTRY;
    d.setInt32(e, id, true); d.setInt32(e + 4, 1, true); d.setInt32(e + 8, id, true); r[e + 12] = st.charCodeAt(0);
    d.setInt32(e + 16, uid, true);
    r.set([...name].map(c => c.charCodeAt(0)).slice(0, 16), e + 56);
    r.set([...cmd].map(c => c.charCodeAt(0)).slice(0, 56), e + 72);
  };
  task(0, 1, 'S', 0, 'init', '/sbin/init');
  if (n > 0) { r[HEAD + 56 + 5] = 27; r[HEAD + 56 + 6] = 88; }   // past the name's NUL
  if (n > 1) task(1, 7, 'R', 1000, 'spin', 'spin --forever');
  if (n > 2) task(2, 9, 'X', 0, '\x1b[31mevil\x07', 'evil \x1b]0;pwned\x07 \x9bend');
  return r;
}
const putRec = (r, len = r.length) => { mem.fill(0, REC, REC + 30000 > mem.length ? mem.length : REC + 30000); mem.set(r, REC); return gcall(C.TASKS, REC, len); };

// VM 0's read of guest ID into LEN bytes at 0x10000: the answer, the header, the entries
function read(id, len = 24608) {
  vm0.fill(0xa5, 0x10000, 0x10000 + 24608);
  const r = cmd(C.TASKS, id, 0x10000, len);
  if (r < 32) return { r };
  const b = vm0.slice(0x10000, 0x10000 + r), d = new DataView(b.buffer);
  const out = { r, magic: String.fromCharCode(...b.slice(0, 4)), hlen: d.getUint32(4, true), state: d.getUint32(8, true),
    bits: d.getUint32(12, true), put: Number(d.getBigUint64(16, true)), now: Number(d.getBigUint64(24, true)), tasks: [] };
  if (r >= 32 + HEAD) {
    const e0 = 32, n = d.getUint32(e0 + 8, true);
    for (let k = 0; k < n && 32 + HEAD + (k + 1) * ENTRY <= r; k++) {
      const e = 32 + HEAD + k * ENTRY;
      const txt = (at, len) => { const s = b.slice(at, at + len), z = s.indexOf(0); return { s: String.fromCharCode(...s.slice(0, z < 0 ? len : z)), tail0: z >= 0 && s.slice(z).every(x => !x) }; };
      const nm = txt(e + 56, 16), cl = txt(e + 72, 56);
      out.tasks.push({ id: d.getInt32(e, true), state: String.fromCharCode(b[e + 12]), uid: d.getInt32(e + 16, true), name: nm.s, cmd: cl.s,
        tail0: nm.tail0 && cl.tail0 && !b[e + 13] && !b[e + 14] && !b[e + 15] });
    }
  }
  return out;
}

ok(gcall(C.TASKS, 0, 0) === 0, "the guest's ask before VM 0 asked: 0, not wanted");
let h = read(1);
ok(h.r === 32 && h.magic === 'HVT1' && h.hlen === 32 && h.state === S.RUN && h.bits === 32 && h.put === 0 && Math.abs(h.now - Date.now()) < 2000,
  `VM 0's read before any put: the header alone (${h.r} bytes, ${h.magic}, state ${h.state}, ${h.bits} bits, put ${h.put})`);
ok(posts.filter(m => m.op === 'wake' && m.id === 1).length === 1, 'the guest woken (a wake posted)');
read(1);
ok(posts.filter(m => m.op === 'wake').length === 1, 'a second read while it is wanted: no second wake');
ok(gcall(C.TASKS, 0, 0) === 1, "the guest's ask after: 1, wanted");
const rec3 = record(3);
ok(putRec(rec3) === 1, 'the put, by a call record: 1 (still wanted)');
ok(putRec(rec3) === -1, 'the put again at once: -1 (250 ms between puts)');
h = read(1);
const t = h.tasks || [];
ok(h.r === 32 + HEAD + 3 * ENTRY && h.put > 0 && h.now - h.put >= 0 && h.now - h.put < 2000, `VM 0's read: ${h.r} bytes, put ${h.now - h.put} ms ago`);
ok(t.length === 3 && t[0].name === 'init' && t[1].name === 'spin' && t[1].uid === 1000 && t[1].state === 'R' && t[1].cmd === 'spin --forever',
  `the tasks as put: ${t.map(x => `${x.id} ${x.state} ${x.uid} ${x.name}`).join(', ')}`);
ok(t[2] && t[2].name === '?[31mevil?' && t[2].cmd === 'evil ?]0;pwned? ?end' && t[2].state === '?',
  `the escapes cleaned: name ${JSON.stringify(t[2] && t[2].name)} cmd ${JSON.stringify(t[2] && t[2].cmd)} state ${t[2] && t[2].state}`);
ok(t.length === 3 && t.every(x => x.tail0), "past each name's and command line's NUL, and the state's three bytes: 0");
await sleep(300);
ok(putRec(rec3, 63) === -1 && putRec(rec3, 24577) === -1, 'too short (63) and too long (24577): -1');
ok(putRec(record(3, 'TSK2')) === -1, 'not TSK1: -1');
ok(putRec(rec3, HEAD + 2 * ENTRY) === -1, 'three tasks in the length of two: -1');
h = read(1);
ok(h.tasks && h.tasks.length === 3 && h.tasks[1].name === 'spin', 'after the refused ones, the record kept');
mem.fill(0xa5, 0x4000, 0x5000);
ok(gcall(C.TASKS, 1, 0x4000, 4096) === -1 && mem.slice(0x4000, 0x5000).every(x => x === 0xa5),
  "the guest asking in VM 0's form (an id, a buffer): -1, nothing written to it");
ok(gcall(C.INFO, 1, 0x4000, 256) === -1, "the guest asking another machine's INFO: -1");
ok(read(0).r === -1 && read(5).r === -1 && read(99).r === -1 && read(1, 31).r === -1, "VM 0's read of VM 0, of a free id, of 99, into 31 bytes: -1");
h = read(1, 40);
ok(h.r === 40 && vm0[0x10000 + 40] === 0xa5, 'a read into 40 bytes: 40 written, no more');
// a guest's register call (an older kernel's way): RES as it was
g.win[4] = 77; g.win[0] = 0; g.win[1] = 0; g.write32(0x574, C.TASKS);
ok(g.win[4] === 77, "the guest's TASKS by the registers: RES as it was");
// paused: kept
hv.vms[1].state = S.PAUSE;
h = read(1);
ok(h.state === S.PAUSE && h.tasks && h.tasks.length === 3 && h.put > 0, 'paused: the state 4, the record kept');
// halted: dropped
hv.vms[1].state = S.RUN;
Atomics.store(hv.slots[1].w, W.HALTED, 1);
hv.halted(1);
h = read(1);
ok(h.state === S.HALT && h.r === 32 && h.put === 0, `halted: the state 3, the record dropped (${h.r} bytes, put ${h.put})`);
