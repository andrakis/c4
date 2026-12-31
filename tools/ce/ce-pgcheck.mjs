// ce-pgcheck.mjs - what a CES1 store's builds must look like in PostgreSQL
// once `cedb load` has copied them (plan-cepg P2, test-ce-pg): for each
// build and table a line "CHK TABLE BUILD COUNT MD5", MD5 over the table's
// rows as text, in id (or position) order. It writes the SQL that makes the
// same lines in the database (for psql -At), and the lines themselves,
// worked out here from the store with ces1.mjs.
//
//   node tools/ce/ce-pgcheck.mjs DB --sql FILE --want FILE [--gone N]... [--part BYTES] BUILD...
//     --gone N: build N expected out of the database (cedb drop): its lines
//     have count 0, and the blob and text counts leave out what only it used
//     --part BYTES: the parts cedb load cut images and patch tables into (1 MB):
//     each blob's line is the MD5 of its parts' MD5s

import { readFileSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { createHash } from 'node:crypto';
import { readSnapshot, readManifest } from './ces1.mjs';

const args = process.argv.slice(2);
const db = args[0];
let sqlOut = null, wantOut = null, part = 1048576;
const gone = new Set(), builds = [];
for (let i = 1; i < args.length; i++) {
  if (args[i] === '--sql') sqlOut = args[++i];
  else if (args[i] === '--want') wantOut = args[++i];
  else if (args[i] === '--gone') gone.add(+args[++i]);
  else if (args[i] === '--part') part = +args[++i];
  else builds.push(+args[i]);
}
if (!db || !sqlOut || !wantOut || !builds.length) { console.error('usage: ce-pgcheck.mjs DB --sql FILE --want FILE [--gone N]... BUILD...'); process.exit(2); }

const md5 = b => createHash('md5').update(b).digest('hex');
// a blob as ce_blobparts holds it: the MD5 of its parts' MD5s (an empty blob one empty part)
const blobHash = b => { const h = []; let at = 0; do { h.push(md5(b.subarray(at, at + part))); at += part; } while (at < b.length); return md5(h.join(':')); };
const partsSql = col => `(SELECT md5(string_agg(md5(x.bytes), ':' ORDER BY x.part)) FROM ce_blobparts x WHERE x.id = i.${col})`;
const s32 = v => String(v | 0);                       // a u32 as cedb load stores it: sign-extended
const live = readManifest(db);
const snap = id => readSnapshot(join(db, live.find(b => b.id === id).dir));

// the checks: [table, the SQL's row text (PostgreSQL), the order, and the row text here]
const checks = [
  ['images', "concat_ws(',', id, path, size, crc, bits, code, data, memsz, entry, func0, nfunc, row0, nrow, sym0, nsym, ref0, nref, patch0, npatch, nfiles)", 'id', 'ce_images',
    (s, r) => [r.id, s.str(r.path), ...['size', 'crc', 'bits', 'code', 'data', 'memsz', 'entry', 'func0', 'nfunc', 'row0', 'nrow', 'sym0', 'nsym', 'ref0', 'nref', 'patch0', 'npatch', 'nfiles'].map(k => s32(r[k]))].join(','), 'images'],
  ['files', "concat_ws(',', id, path, size, crc, flags, textlen, nlines)", 'id', 'ce_files',
    (s, r) => [r.id, s.str(r.path), s32(r.size), s32(r.crc), s32(r.flags), s32(r.textlen), s32(r.nlines)].join(','), 'files'],
  ['imgfiles', "concat_ws(',', image, file)", 'image, file', 'ce_imgfiles', (s, r) => `${s32(r.image)},${s32(r.file)}`, 'imgfiles'],
  ['funcs', "concat_ws(',', id, image, start, words, name, file, line, endline, flags, nth, base)", 'id', 'ce_funcs',
    (s, r) => { const n = s.str(r.name); return [r.id, s32(r.image), s32(r.start), s32(r.words), n, s32(r.file), s32(r.line), s32(r.endline), s32(r.flags), s32(r.nth), n.split('.')[0]].join(','); }, 'funcs'],
  ['syms', "concat_ws(',', id, image, name, cls, attrs, type, value, valuehi)", 'id', 'ce_syms',
    (s, r) => [r.id, s32(r.image), s.str(r.name), s32(r.cls), s32(r.attrs), s32(r.type), s32(r.value), s32(r.valuehi)].join(','), 'syms'],
  ['rows', "concat_ws(',', pos, image, off, file, line)", 'pos', 'ce_rows', (s, r, i) => [i, s32(r.image), s32(r.off), s32(r.file), s32(r.line)].join(','), 'rows'],
  ['refs', "concat_ws(',', pos, image, fromfunc, fromsym, at, kind, target, delta)", 'pos', 'ce_refs',
    (s, r, i) => [i, s32(r.image), s32(r.from), s32(r.fromsym), s32(r.at), s32(r.kind), s32(r.target), s32(r.delta)].join(','), 'refs'],
  ['names', "concat_ws(',', pos, name, what)", 'pos', 'ce_names', (s, r, i) => [i, s.str(r.name), s32(r.what)].join(','), 'names'],
];

const sql = [], want = [];
const line = (t, b, n, h) => `CHK ${t} ${b} ${n} ${n ? h : '-'}`;
const usedBlobs = new Set(), usedTexts = new Set();      // keys of what the builds still there use
for (const b of builds) {
  const s = snap(b), T = s.tables, out = gone.has(b);
  for (const [name, row, order, table, here, tname] of checks) {
    sql.push(`SELECT 'CHK ${name} ${b} ' || count(*) || ' ' || coalesce(md5(string_agg(${row}, E'\\n' ORDER BY ${order})), '-') FROM ${table} WHERE build = ${b};`);
    const recs = T[tname];
    want.push(out ? line(name, b, 0, '') : line(name, b, recs.length, md5(Buffer.from(recs.map((r, i) => here(s, r, i)).join('\n'), 'latin1'))));
  }
  // each image's blob, its patch table's, and each stored source text with its line starts
  sql.push(`SELECT 'CHK imgblob ${b} ' || count(*) || ' ' || coalesce(md5(string_agg(${partsSql('blob')}, ',' ORDER BY i.id)), '-') FROM ce_images i WHERE i.build = ${b};`);
  sql.push(`SELECT 'CHK patchblob ${b} ' || count(*) || ' ' || coalesce(md5(string_agg(${partsSql('patches')}, ',' ORDER BY i.id)), '-') FROM ce_images i WHERE i.build = ${b};`);
  sql.push(`SELECT 'CHK texts ${b} ' || count(*) || ' ' || coalesce(md5(string_agg(md5(t.body) || ':' || array_to_string(t.lines, ' '), ',' ORDER BY f.id)), '-') FROM ce_files f JOIN ce_texts t ON t.id = f.textid WHERE f.build = ${b};`);
  sql.push(`SELECT 'CHK build ${b} ' || count(*) || ' ' || coalesce(md5(string_agg(info, '')), '-') FROM ce_builds WHERE id = ${b};`);
  // the strings references name by handle (external names, stubs: kinds 5, 10, 11), each once
  sql.push(`SELECT 'CHK strs ${b} ' || count(*) || ' ' || coalesce(md5(string_agg(s || ',' || name, E'\\n' ORDER BY s)), '-') FROM ce_strs WHERE build = ${b};`);
  const hs = [...new Set(T.refs.filter(r => r.kind === 5 || r.kind === 10 || r.kind === 11).map(r => r.target | 0))].sort((x, y) => x - y);
  const imgs = T.images.map(im => readFileSync(join(s.dir, 'img', `${String(im.id).padStart(4, '0')}.c4r`)));
  const patches = T.images.map(im => {
    const p = Buffer.alloc(12 * im.npatch);
    for (let j = 0; j < im.npatch; j++) { const r = T.patches[im.patch0 + j]; p.writeUInt32LE(r.addr, 12 * j); p.writeUInt32LE(r.type, 12 * j + 4); p.writeUInt32LE(r.val, 12 * j + 8); }
    return p;
  });
  const texts = T.files.filter(f => f.flags & 1).map(f => {
    const body = s.blobs.text.subarray(f.text, f.text + f.textlen);
    const lines = []; for (let k = 0; k < f.nlines; k++) lines.push(s.lineStart(f.line0 + k));
    return { f, body, lines };
  });
  if (out) {
    want.push(line('imgblob', b, 0, ''), line('patchblob', b, 0, ''), line('texts', b, 0, ''), line('build', b, 0, ''), line('strs', b, 0, ''));
  } else {
    want.push(line('imgblob', b, imgs.length, md5(imgs.map(blobHash).join(','))));
    want.push(line('patchblob', b, patches.length, md5(patches.map(blobHash).join(','))));
    want.push(line('texts', b, texts.length, md5(texts.map(t => md5(t.body) + ':' + t.lines.join(' ')).join(','))));
    want.push(line('build', b, 1, md5(readFileSync(join(s.dir, 'build.txt')))));
    want.push(line('strs', b, hs.length, md5(Buffer.from(hs.map(h => `${h},${s.str(h >>> 0)}`).join('\n'), 'latin1'))));
    T.images.forEach((im, k) => { usedBlobs.add(`0 ${im.crc | 0} ${im.size | 0}`); usedBlobs.add(`1 ${md5(patches[k])} ${patches[k].length}`); });
    for (const t of texts) usedTexts.add(`${t.f.crc | 0} ${t.f.textlen}`);
  }
}
// the shared tables' sizes: one blob per distinct image (kind, CRC, size) and patch table, one text per (CRC, size)
sql.push(`SELECT 'CHK blobs all ' || count(*) || ' -' FROM ce_blobparts WHERE part = 0;`);
sql.push(`SELECT 'CHK textrows all ' || count(*) || ' -' FROM ce_texts;`);
want.push(`CHK blobs all ${usedBlobs.size} -`, `CHK textrows all ${usedTexts.size} -`);
writeFileSync(sqlOut, sql.join('\n') + '\n');
writeFileSync(wantOut, want.join('\n') + '\n');
console.log(`ce-pgcheck: ${want.length} checks of builds ${builds.join(', ')}${gone.size ? ` (${[...gone].join(', ')} out)` : ''}`);
