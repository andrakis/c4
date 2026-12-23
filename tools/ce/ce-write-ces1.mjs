// ce-write-ces1.mjs - the code engine's tables (ce-tables.mjs) to a CES1
// build directory in a store (docs/codeengine.md, "Writing"):
//
//   DB/LOCK           taken (created exclusively) for the whole write
//   DB/snap/ID.tmp/   written, each file fsynced, then renamed to DB/snap/ID
//   DB/MANIFEST       rewritten through a temp file, fsync and rename
//
// The same tables always give the same bytes: nothing here reads a clock.

import { openSync, writeSync, fsyncSync, closeSync, mkdirSync, renameSync, rmSync, existsSync, unlinkSync } from 'node:fs';
import { join } from 'node:path';
import { TABLES, BLOBS, HEADER, header, readManifest, MAGIC } from './ces1.mjs';

function writeFileSynced(path, ...bufs) {
  const fd = openSync(path, 'w');
  try { for (const b of bufs) writeSync(fd, b); fsyncSync(fd); } finally { closeSync(fd); }
}
function fsyncDir(dir) { try { const fd = openSync(dir, 'r'); fsyncSync(fd); closeSync(fd); } catch { /* not every fs */ } }

export function encodeTable(name, recs) {
  const t = TABLES[name], nf = t.fields.length;
  const payload = Buffer.alloc(4 * nf * recs.length);
  let p = 0;
  for (const r of recs) for (const f of t.fields) {
    const v = r[f];
    if (!Number.isInteger(v) || v < 0 || v > 0xffffffff) throw new Error(`${name}.${f} = ${v} is not a u32`);
    payload.writeUInt32LE(v, p); p += 4;
  }
  return [header(t.tag, 4 * nf, recs.length, payload, nf), payload];
}

// build: { rev, img_g, bits, made, source, tool } -- build.txt's lines
export function writeCes1(result, db, id, build) {
  mkdirSync(join(db, 'snap'), { recursive: true });
  const lock = join(db, 'LOCK.host');
  let lfd;
  try { lfd = openSync(lock, 'wx'); } catch { throw new Error(`${lock}: another writer has the store`); }
  try {
    const live = readManifest(db);
    if (live.some(b => b.id === id)) throw new Error(`build ${id} is in ${db}/MANIFEST already; builds are never rewritten`);
    const tmp = join(db, 'snap', `${id}.tmp`), fin = join(db, 'snap', String(id));
    rmSync(tmp, { recursive: true, force: true });
    if (existsSync(fin)) rmSync(fin, { recursive: true, force: true });   // not live: an earlier write cut short
    mkdirSync(join(tmp, 'img'), { recursive: true });
    const lines = Object.entries({ id, ...build, images: result.counts.images }).map(([k, v]) => `${k}: ${v}`);
    writeFileSynced(join(tmp, 'build.txt'), Buffer.from(lines.join('\n') + '\n', 'latin1'));
    for (const name of Object.keys(TABLES)) writeFileSynced(join(tmp, TABLES[name].file), ...encodeTable(name, result.tables[name]));
    for (const [name, b] of Object.entries(BLOBS)) {
      const payload = result.blobs[name];
      writeFileSynced(join(tmp, b.file), header(b.tag, b.size, payload.length / b.size, payload, 0), payload);
    }
    result.images.forEach((bytes, i) => writeFileSynced(join(tmp, 'img', `${String(i).padStart(4, '0')}.c4r`), bytes));
    fsyncDir(join(tmp, 'img')); fsyncDir(tmp);
    renameSync(tmp, fin);
    fsyncDir(join(db, 'snap'));
    const man = [MAGIC, ...[...live, { id, dir: `snap/${id}` }].sort((x, y) => x.id - y.id).map(b => `build ${b.id} ${b.dir}`)].join('\n') + '\n';
    writeFileSynced(join(db, 'MANIFEST.tmp'), Buffer.from(man, 'latin1'));
    renameSync(join(db, 'MANIFEST.tmp'), join(db, 'MANIFEST'));
    fsyncDir(db);
    return fin;
  } finally {
    closeSync(lfd);
    if (existsSync(lock)) unlinkSync(lock);
  }
}

export { HEADER };
