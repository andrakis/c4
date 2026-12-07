// test-pcdisk.mjs -- the hypervisor's PC disk in the browser (pcdisk.js):
// the sparse store keeps only chunks with something in them, gives a
// chunk back when it is zeroed, packs its file at the next open, and says
// so when the storage refuses a write; the server answers a client on
// another thread; an image's extents read and write as a disk of its own.
import { ChunkStore, DiskClient, XmapDisk, makeDiskSab, readExtents, CHUNK, SECTOR } from '../pcdisk.js';
import { Worker } from 'node:worker_threads';
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

const ok = (c, m) => { console.log(`${c ? 'ok  ' : 'FAIL'}  ${m}`); if (!c) process.exitCode = 1; };
// a file in memory; QUOTA: the most bytes it may hold (the browser's quota)
function memFile(quota = Infinity) {
  let b = new Uint8Array(0);
  return {
    read(u8, at) { u8.fill(0); if (at < b.length) u8.set(b.subarray(at, Math.min(b.length, at + u8.length))); },
    write(u8, at) {
      if (at + u8.length > quota) throw new Error('QuotaExceededError');
      if (at + u8.length > b.length) { const n = new Uint8Array(at + u8.length); n.set(b); b = n; }
      b.set(u8, at);
    },
    size: () => b.length, truncate(n) { b = b.slice(0, n); }, flush() {},
  };
}
const sectors = 64 * 2048;                 // 64 MB
const fill = (n, v) => new Uint8Array(n * SECTOR).fill(v);

let map = memFile(), dat = memFile();
let s = new ChunkStore(map, dat, sectors);
ok(s.usage().chunks === 0, 'a new disk keeps nothing');
ok(s.write(0, 256, new Uint8Array(256 * SECTOR)), 'zeros written (mkfs, vm mkdisk)');
ok(s.usage().chunks === 0 && dat.size() === 0, '... and still nothing kept');
ok(s.write(1000, 2, fill(2, 7)), 'two sectors of 7s');
ok(s.usage().chunks === 1 && dat.size() === CHUNK, '... one chunk kept');
const r = new Uint8Array(4 * SECTOR); s.read(999, 4, r);
ok(r[0] === 0 && r[SECTOR] === 7 && r[3 * SECTOR - 1] === 7 && r[3 * SECTOR] === 0, 'read back around them');
s.write(5000, 1, fill(1, 9)); s.write(9000, 1, fill(1, 3));
ok(s.usage().chunks === 3, 'three chunks');
// zeroing the middle chunk's sector gives the chunk back (the rest of it was zeros)
s.write(5000, 1, fill(1, 0));
ok(s.usage().chunks === 2 && s.free.length === 1, 'zeroed: its chunk given back');
s.write(20000, 1, fill(1, 5));
ok(s.usage().chunks === 3 && s.free.length === 0 && dat.size() === 3 * CHUNK, 'a new chunk takes the hole');
s.write(20000, 1, fill(1, 0)); s.write(1000, 2, fill(2, 0));
ok(s.usage().chunks === 1, 'two more zeroed');
// opened again: packed, the file cut short, what was kept still there
s = new ChunkStore(map, dat, sectors);
ok(dat.size() === CHUNK && s.usage().chunks === 1, 'reopened: packed into one chunk');
s.read(9000, 1, r.subarray(0, SECTOR));
ok(r[0] === 3 && r[SECTOR - 1] === 3, '... and its sector still there');
// the browser's quota: a write it refuses fails, and nothing is half kept
let qs = new ChunkStore(memFile(), memFile(2 * CHUNK), sectors);
ok(qs.write(0, 1, fill(1, 1)) && qs.write(SECTOR * 0 + 200, 1, fill(1, 1)), 'two chunks fit the quota');
ok(!qs.write(400, 1, fill(1, 1)), 'a third is refused');
ok(qs.usage().chunks === 2 && qs.top === 2, '... and nothing of it kept');

// the server on a thread of its own, a client here
const dir = mkdtempSync(join(tmpdir(), 'pcdisk-'));
const sab = makeDiskSab();
const w = new Worker(new URL('../diskworker.js', import.meta.url), { workerData: { sab, dir, mb: 64 } });
const ready = await new Promise(res => w.once('message', res));
ok(ready.type === 'ready' && ready.sectors === 64 * 2048, `the server is up (${ready.kind})`);
const c = new DiskClient(sab, 0, ready.sectors);
const big = new Uint8Array(600 * SECTOR); for (let k = 0; k < big.length; k++) big[k] = (k * 7) & 255;
c.write(3000, big);
ok(c.read(3000, 600).every((v, k) => v === ((k * 7) & 255)), '600 sectors written and read back through the channel');
// an image's extents: sectors 0-99 at 3000, 100-199 at 10000
const table = new Int32Array([0, 0, 3000, 100, 100, 0, 10000, 100]);
const x = new XmapDisk(new DiskClient(sab, 1, ready.sectors), table, 200);
ok(x.read(0, 1)[0] === 0 && x.read(99, 1)[0] === ((99 * 512 * 7) & 255), "the image's first extent is the disk's sectors at 3000");
x.write(150, fill(1, 42));
ok(c.read(10050, 1)[0] === 42, '... its sector 150 is the disk\'s 10050');
ok(readExtents(c, table, 512 * 2).length === 1024, 'readExtents: the bytes asked');
const u = c.usage();
ok(u && u.bytes > 0 && u.sectors === 64 * 2048, `usage: ${u && u.bytes} bytes kept`);
w.terminate();
rmSync(dir, { recursive: true, force: true });
