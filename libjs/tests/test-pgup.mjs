// test-pgup.mjs - saved files across a new system (plan-pgup): what the
// page's visitors have on drive 1 when the page is published again.
//
// C4IX keeps the user's changes on drive 1 (src/c4ix/user/persist.c) and
// lays them over whatever root archive the disk has. Two archives stand in
// for two publishes: OLD, the disk's c4ix-root.tgz with one file more, and
// NEW, the disk's own. NEW's .id is "DIGEST CRC TARSIZE", OLD's "DIGEST
// TARSIZE", as a publish before the CRC (2026-12-28) wrote it. Checked
// here, on the console, drive 1 a Map:
//
//   - a save on OLD: a file of the user's, a change to a file the system
//     ships, a deletion of one; the version stamp (1:c4ix-persist.ver)
//     says format 2, the snapshot, and OLD's id
//   - the next boot on NEW keeps all three, says "system upgraded", names
//     the changed file and the deleted one, and points at Saved Files and
//     Reset Files, on the console and in 1:c4ix-upgrade.txt (the page shows
//     that); its stamp's base is NEW's id now
//   - the boot after says nothing of an upgrade
//   - a drive saved by an older persist (no stamp) is told so too, by the
//     id of the copy kept before the boot
//   - a stale archive: NEW's .id beside OLD's bytes (a browser's cached
//     copy) is read, said, and not kept as NEW, so the next boot with the
//     real NEW unpacks it again; and no upgrade is said for it. OLD
//     always inflates to a size other than NEW's: persist's first test
//   - the same with NEW's .id as a publish before the CRC wrote it (no
//     CRC): the size still tells them apart
//   - a stale archive that inflates to just NEW's size, other bytes (a
//     file of NEW's changed): the CRC tells it, the same way
//   - the disk's own .id is "DIGEST CRC TARSIZE" (build-images.sh)
//
// The kernel skew of a publish (the old site's kernel with the new disk)
// is not here: that kernel stops at vfsload, before persist runs, and
// nothing is saved (plan-pgup's notes).
//
//   node libjs/tests/test-pgup.mjs
//   PGUP_PERSIST=FILE PGUP_IMAGES=DIR ...   another persist, other images (a try-out)

import { readFileSync, existsSync } from 'node:fs';
import { join } from 'node:path';
import { gunzipSync, gzipSync } from 'node:zlib';
import { createHash } from 'node:crypto';
import { createMachine, boot } from '../boot.js';
import { STOP } from '../c4m.js';
import { typeBytes } from '../keys.js';
import { fileURLToPath } from 'node:url';

const ROOT = process.env.PGUP_IMAGES || fileURLToPath(new URL('../../src/c4bb/images/', import.meta.url));
const DISK = join(ROOT, 'disk');
let fail = 0;
const check = (cond, what, extra = '') => {
  console.log(`test-pgup: ${what} ${cond ? 'OK' : 'FAILED'}${!cond && extra ? '\n  ' + String(extra).slice(-2000) : ''}`);
  if (!cond) fail = 1;
  return cond;
};
if (!existsSync(join(DISK, 'c4ix-root.tgz')) || !existsSync(join(DISK, 'index.json'))) {
  console.log('test-pgup: SKIPPED, no disk with c4ix-root.tgz (make c4bb-images builds it)');
  process.exit(0);
}

// ---- the two systems ----
const tarSize = tar => {
  let pos = 0;
  while (pos + 512 <= tar.length && tar[pos]) pos += 512 + Math.ceil(parseInt(tar.subarray(pos + 124, pos + 136).toString('latin1').replace(/\0.*$/s, '').trim() || '0', 8) / 512) * 512;
  return pos;
};
// a ustar header and body for NAME holding TEXT
const entry = (name, text) => {
  const h = Buffer.alloc(512), body = Buffer.from(text);
  h.write(name, 0, 'latin1');
  h.write('0000644\0', 100); h.write('0000000\0', 108); h.write('0000000\0', 116);
  h.write(body.length.toString(8).padStart(11, '0') + '\0', 124); h.write('00000000000\0', 136);
  h[156] = 48; h.write('ustar\0', 257); h.write('00', 263);
  h.fill(32, 148, 156);
  let sum = 0; for (const b of h) sum += b;
  h.write(sum.toString(8).padStart(6, '0') + '\0 ', 148);
  return Buffer.concat([h, body, Buffer.alloc((512 - body.length % 512) % 512)]);
};
// CRC-32 (IEEE, gzip's), as 8 hex digits
const CRCT = Array.from({ length: 256 }, (_, n) => { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1; return c >>> 0; });
const crc32 = b => { let c = 0xFFFFFFFF; for (const x of b) c = CRCT[(c ^ x) & 255] ^ (c >>> 8); return ((c ^ 0xFFFFFFFF) >>> 0).toString(16).padStart(8, '0'); };
// an archive's .id: "DIGEST CRC TARSIZE"; without CRC, an older publish's "DIGEST TARSIZE"
const idOf = (tgz, tar, crc = true) => Buffer.from(`${createHash('sha256').update(tgz).digest('hex').slice(0, 16)} ${crc ? crc32(tar) + ' ' : ''}${tar.length}\n`);
const newTgz = new Uint8Array(readFileSync(join(DISK, 'c4ix-root.tgz')));
const newTar = gunzipSync(newTgz);
// OLD: NEW's members, one file more, and the end. tar pads NEW to its 10 KB
// record, and where that padding is just the file and the end, OLD would
// inflate to NEW's size, and the stale archive below could not be told by
// it (persist's id_fits compares that size): a block more of the end then
const oldBody = Buffer.concat([newTar.subarray(0, tarSize(newTar)), entry('etc/pgup-old-base', 'the old system\n'), Buffer.alloc(1024)]);
const oldTar = oldBody.length === newTar.length ? Buffer.concat([oldBody, Buffer.alloc(512)]) : oldBody;
const oldTgz = new Uint8Array(gzipSync(oldTar));
const OLD = { tgz: oldTgz, id: idOf(oldTgz, oldTar, false) }, NEW = { tgz: newTgz, id: idOf(newTgz, newTar) };
const STALE = { tgz: oldTgz, id: NEW.id }, STALE_NOCRC = { tgz: oldTgz, id: idOf(newTgz, newTar, false) };
// a file each system ships, which the user changes, and one the user deletes
const CHANGED = '/usr/include/README.md', DELETED = '/usr/include/ctype.h';
// SAME: NEW's tar with a byte of CHANGED's changed (the user's copy is laid
// over it, so the boot reads the same), the size NEW's, under NEW's .id
const sameTar = Buffer.from(newTar);
{ let p = 0;
  while (p + 512 <= sameTar.length && sameTar[p]) { const h = sameTar.subarray(p, p + 512), size = parseInt(h.subarray(124, 136).toString('latin1').replace(/\0.*$/s, '').trim() || '0', 8);
    if ('/' + h.subarray(0, 100).toString('latin1').replace(/\0.*$/s, '').replace(/^\.\//, '') === CHANGED && size > 0) { sameTar[p + 512] ^= 1; break; }
    p += 512 + Math.ceil(size / 512) * 512; } }
const SAME = { tgz: new Uint8Array(gzipSync(sameTar)), id: NEW.id };
const members = tar => { const m = new Set(); let p = 0;
  while (p + 512 <= tar.length && tar[p]) { const h = tar.subarray(p, p + 512);
    m.add('/' + h.subarray(0, 100).toString('latin1').replace(/\0.*$/s, '').replace(/^\.\//, ''));
    p += 512 + Math.ceil(parseInt(h.subarray(124, 136).toString('latin1').replace(/\0.*$/s, '').trim() || '0', 8) / 512) * 512; }
  return m; };
if (!check(members(newTar).has(CHANGED) && members(newTar).has(DELETED), `the root archive ships ${CHANGED} and ${DELETED}`)) process.exit(1);
if (!check(sameTar.length === newTar.length && crc32(sameTar) !== crc32(newTar), 'the same-size stale tar is NEW\'s size, with other bytes')) process.exit(1);

class LazyDisk extends Map {
  constructor(sys) {
    super(); this.sizes = new Map(JSON.parse(readFileSync(join(DISK, 'index.json'), 'utf8')));
    this.set('c4ix-root.tgz', sys.tgz);
    this.set('c4ix-root.tgz.id', sys.id);
    // c4ix.sizes: the root archive's size as this one has it, and its .id's (and persist's)
    let sz = Buffer.from(this.get('c4ix.sizes')).toString('latin1').replace(/^\d+ c4ix-root\.tgz$/m, `${sys.tgz.length} c4ix-root.tgz`)
      .replace(/^\d+ c4ix-root\.tgz\.id$/m, `${sys.id.length} c4ix-root.tgz.id`);
    if (process.env.PGUP_PERSIST) {
      const p = new Uint8Array(readFileSync(process.env.PGUP_PERSIST));
      this.set('c4ix-persist.c4r', p);
      sz = sz.replace(/^\d+ c4ix-persist\.c4r$/m, `${p.length} c4ix-persist.c4r`);
    }
    this.set('c4ix.sizes', Buffer.from(sz, 'latin1'));
  }
  has(n) { return super.has(n) || this.sizes.has(n); }
  get(n) {
    if (super.has(n)) return super.get(n);
    if (!this.sizes.has(n)) return undefined;
    const b = new Uint8Array(readFileSync(join(DISK, n)));
    super.set(n, b);
    return b;
  }
}

// C4IX on the console on SYS, drive 1 kept in STORE
function machine(sys, store) {
  const out = [];
  const drives = [{ files: new LazyDisk(sys), writable: false, sink: null },
    { files: new Map(store), writable: true, sink: (n, b) => store.set(n, b.slice()), remove: n => store.delete(n) }];
  const vm = createMachine({ arenaMb: 64, mmu: true, drives, onByte: b => out.push(b) });
  boot(vm, new Uint8Array(readFileSync(join(ROOT, 'c4ix32.c4r'))), ['c4ix32.c4r']);
  let halted = false;
  const text = (from = 0) => Buffer.from(out.slice(from)).toString('latin1');
  const until = (cond, budget = 3000) => { for (let i = 0; i < budget && !halted; i++) { if (cond()) return true; if (vm.run(2e6) === STOP.HALT) halted = true; } return cond(); };
  let seq = 0;
  const sh = (cmds, budget = 3000) => {
    const n0 = out.length, mark = `@@${++seq}@@`;
    typeBytes(vm, new TextEncoder().encode(`${cmds}\necho ${mark}\n`));
    until(() => text(n0).includes(mark + '\n'), budget);
    return text(n0);
  };
  return { sh, text };
}
const said = t => t.split('\n').filter(l => /persist|^  \//.test(l)).join('\n');
const ver = store => store.has('c4ix-persist.ver') ? Buffer.from(store.get('c4ix-persist.ver')).toString('latin1') : '';
const idLine = sys => sys.id.toString('latin1').trim();
const cur = store => store.get('c4ix-persist.cur') && store.get('c4ix-persist.cur')[0] === 98 ? 'b' : 'a';

// ---- a save on the old system ----
const SAVE = `wait 4\nmkdir -p /pgup\necho mine > /pgup/mine.txt\necho changed > ${CHANGED}\nrm ${DELETED}\nsync`;
function oldSave() {
  const store = new Map();
  const t = machine(OLD, store).sh(SAVE);
  return [store, t];
}
const [store, t0] = oldSave();
check(/persist: 3 changes and 1 deletions kept/.test(t0) || /changes and 1 deletions kept/.test(t0), 'a save on the old system keeps the changes and the deletion', said(t0));
check(ver(store) === `c4ix-persist 2\nsnap ${cur(store)}\nbase ${idLine(OLD)}\n`, "the stamp says format 2, the snapshot, and the old system's id", JSON.stringify(ver(store)));

// ---- the new system ----
const LOOK = `wait 4\ncat /pgup/mine.txt\ncat ${CHANGED}\nls ${DELETED}\ncat /etc/pgup-old-base`;
let t = machine(NEW, store).sh(LOOK);
check(/^mine$/m.test(t) && /^changed$/m.test(t) && /ls: .*ctype\.h|cannot|No such/i.test(t.split('\n').filter(l => /ctype/.test(l)).join('\n')),
  "on the new system the user's file, the changed file and the deletion are all kept", said(t) + '\n' + t.slice(-600));
check(!/^the old system$/m.test(t), "and the old system's own file is gone with it");
check(/persist: system upgraded: c4ix-root\.tgz is new since your files were saved/.test(t) &&
  new RegExp(`persist: 1 of your saved files replace files the new system ships:\\n  ${CHANGED.replace(/\./g, '\\.')}\\n`).test(t) &&
  new RegExp(`persist: 1 files it ships are deleted again, as you deleted them before:\\n  ${DELETED.replace(/\./g, '\\.')}\\n`).test(t) &&
  /Saved Files downloads yours; then Reset Files starts clean/.test(t) && !/mine\.txt/.test(t.split('upgraded')[1].split('Reset Files')[0]),
  'the boot says the system was upgraded, names the changed file and the deleted one (not the new file), and points at Saved Files and Reset Files', said(t));
{
  const note = store.has('c4ix-upgrade.txt') ? Buffer.from(store.get('c4ix-upgrade.txt')).toString('latin1') : '';
  check(/^persist: system upgraded: c4ix-root\.tgz is new/.test(note) && note.includes(`  ${CHANGED}\n`) && note.includes(`  ${DELETED}\n`) &&
    /Reset Files starts clean\n$/.test(note), 'the same words are on drive 1, c4ix-upgrade.txt, for the page to show', JSON.stringify(note));
  store.delete('c4ix-upgrade.txt');
}
check(ver(store).includes(`base ${idLine(NEW)}\n`) && ver(store).startsWith('c4ix-persist 2\n'), "the stamp's base is the new system's now", JSON.stringify(ver(store)));
t = machine(NEW, store).sh(LOOK + '\nsync');
check(!/upgraded/.test(t) && !store.has('c4ix-upgrade.txt') && /^mine$/m.test(t) && /changes and 1 deletions kept/.test(t), 'the boot after says nothing of an upgrade, and saves as before', said(t));

// ---- a drive an older persist saved (no stamp) ----
{
  const [s2] = oldSave();
  s2.delete('c4ix-persist.ver');
  const t2 = machine(NEW, s2).sh(LOOK);
  check(/system upgraded/.test(t2) && t2.includes(`  ${CHANGED}\n`) && /^mine$/m.test(t2), 'a drive with no stamp (an older persist\'s) is told of the upgrade too, by the copy kept before', said(t2));
}

// ---- a stale archive: the new .id beside the old bytes ----
// SYS's archive is stale beside its .id: read, the way WHY says, not kept
// as NEW, no upgrade said; and the next boot, with NEW, unpacks it again
function stale(sys, why, what) {
  const [s3] = oldSave();
  const t3 = machine(sys, s3).sh(LOOK);
  const kid = s3.has('c4ix-base.id') ? Buffer.from(s3.get('c4ix-base.id')).toString('latin1') : '';
  check(why.test(t3) && /reload the page in ten minutes/.test(t3) &&
    kid !== idLine(NEW) && kid !== idLine(sys) && !/system upgraded/.test(t3) && /^mine$/m.test(t3),
    what, said(t3) + ` | kept id ${JSON.stringify(kid)}`);
  const t4 = machine(NEW, s3).sh(LOOK);
  check(/files, unpacked onto drive 1/.test(t4) && /system upgraded/.test(t4) && Buffer.from(s3.get('c4ix-base.id')).toString('latin1') === idLine(NEW),
    '... the next boot, with the real archive, unpacks it again and says the upgrade', said(t4));
}
const BYSIZE = /the root archive inflates to \d+ bytes, and its \.id says \d+: an older copy/;
stale(STALE, BYSIZE, 'an archive older than its .id is read, said (its size), not kept as the new one, and no upgrade is said');
stale(STALE_NOCRC, BYSIZE, 'the same where the .id has no CRC (a publish before it): the size tells them apart');
stale(SAME, /the root archive inflates to a tar of CRC [0-9a-f]{8}, and its \.id says [0-9a-f]{8}: an older copy/,
  'an archive of the same size as its .id says, other bytes: the CRC tells it, and it is read, said, not kept, no upgrade said');

// ---- the disk's own id ----
if (!process.env.PGUP_IMAGES) {
  const id = readFileSync(join(DISK, 'c4ix-root.tgz.id'), 'latin1').trim();
  check(id === idLine(NEW), "the disk's c4ix-root.tgz.id is DIGEST CRC TARSIZE (build-images.sh)", `${id} vs ${idLine(NEW)}`);
}

console.log(fail ? 'test-pgup: FAILED' : 'test-pgup: all OK');
process.exit(fail);
