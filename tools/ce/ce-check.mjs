#!/usr/bin/env node
// ce-check.mjs - check a code engine store (docs/codeengine.md) against its
// own rules, and, with --images, against the images it was made from as
// libjs/c4r.js reads them.
//
//   node tools/ce/ce-check.mjs DB [--images DIR]
//
// Prints "  ok    ..." and "  FAIL  ..." lines; exit 1 if any fails.

import { readFileSync, existsSync, statSync } from 'node:fs';
import { join } from 'node:path';
import { readSnapshot, readManifest, crc32, NONE, TABLES, FILEFLAG, NAMEKIND, PRIVATE } from './ces1.mjs';
import { readC4r, analyse } from '../../libjs/c4r.js';

const args = process.argv.slice(2);
let db = null, images = null;
for (let i = 0; i < args.length; i++) {
  if (args[i] === '--images') images = args[++i];
  else if (!db) db = args[i];
  else { console.error(`ce-check: unknown argument ${args[i]}`); process.exit(1); }
}
if (!db) { console.error('usage: ce-check.mjs DB [--images DIR]'); process.exit(1); }

let fails = 0;
const ok = (cond, what, detail = '') => {
  if (cond) console.log(`  ok    ${what}`);
  else { fails++; console.log(`  FAIL  ${what}${detail ? ': ' + detail : ''}`); }
  return cond;
};
// the first record where a check fails, for the message
function every(recs, pred) {
  for (let i = 0; i < recs.length; i++) { const m = pred(recs[i], i); if (m) return `record ${i}: ${m}`; }
  return '';
}
const sortedBy = (recs, keys) => every(recs, (r, i) => {
  if (!i) return '';
  const p = recs[i - 1];
  for (const k of keys) { const a = typeof k === 'function' ? k(p) : p[k], b = typeof k === 'function' ? k(r) : r[k]; if (a !== b) return a < b ? '' : `out of order by ${k}`; }
  return '';
});

const builds = readManifest(db);
ok(builds.length > 0, `${db}/MANIFEST names ${builds.length} build(s)`);

for (const b of builds) {
  const dir = join(db, b.dir);
  let s;
  try { s = readSnapshot(dir); } catch (e) { ok(false, `build ${b.id}: read`, e.message); continue; }
  const T = s.tables, n = name => T[name].length;
  const B = `build ${b.id}`;
  ok(+s.build.id === b.id, `${B}: build.txt says id ${s.build.id}`);
  // what compiled it (plan-cegcc), when said: the importers' rules
  {
    const k = s.build, bad = [];
    for (const f of ['compiler', 'cflags']) if (f in k && !/^[ -~]{1,80}$/.test(k[f])) bad.push(f);
    if ('set' in k && !/^[A-Za-z0-9._-]{1,40}$/.test(k.set)) bad.push('set');
    if ('skipped' in k && (k.skipped.length > 2000 || k.skipped.split('; ').some(x => !/^[ -:<-~]{1,200}$/.test(x)))) bad.push('skipped');
    const said = ['compiler', 'cflags', 'set', 'skipped'].filter(f => f in k);
    if (said.length) ok(!bad.length, `${B}: build.txt's ${said.join(', ')} as the importers write them`, bad.join(', '));
  }
  for (const [name, h] of Object.entries(s.headers)) if (crc32(h.payload) !== h.crc) ok(false, `${B}: ${name}'s CRC`);
  ok(Object.values(s.headers).every(h => crc32(h.payload) === h.crc), `${B}: every file's CRC (${Object.keys(s.headers).length} files)`);

  // strings start where a NUL ends
  const str = s.blobs.str;
  const strOk = off => off === 0 || (off < str.length && str[off - 1] === 0);
  ok(str.length > 0 && str[str.length - 1] === 0, `${B}: str.dat ends with a NUL`);
  let strSorted = '';
  for (let p = 0, prev = null; p < str.length;) {
    let e = p; while (str[e] !== 0) e++;
    const cur = str.subarray(p, e);
    if (prev && Buffer.compare(prev, cur) >= 0) { strSorted = `at ${p}`; break; }
    prev = cur; p = e + 1;
  }
  ok(!strSorted, `${B}: str.dat sorted, each name once`, strSorted);

  // ids are positions, and the sort orders hold
  for (const t of ['images', 'files', 'funcs', 'syms']) ok(!every(T[t], (r, i) => (r.id === i ? '' : `id ${r.id}`)), `${B}: ${t} ids are positions (${n(t)})`, every(T[t], (r, i) => (r.id === i ? '' : `id ${r.id}`)));
  const pathOf = off => Buffer.from(s.str(off), 'latin1');
  ok(!every(T.images, (r, i) => (i && Buffer.compare(pathOf(T.images[i - 1].path), pathOf(r.path)) >= 0 ? 'path order' : '')), `${B}: images by path`);
  ok(!sortedBy(T.files, ['path', 'crc']), `${B}: files by (path, crc)`, sortedBy(T.files, ['path', 'crc']));
  for (const [t, keys] of [['imgfiles', ['image', 'file']], ['funcs', ['image', 'start']], ['syms', ['image', 'name', 'valuehi', 'value', 'cls']],
                           ['rows', ['image', 'off']], ['refs', ['image', 'from', 'fromsym', 'at', 'kind', 'target', 'delta']],
                           ['patches', ['image', 'addr']], ['names', ['name', 'what']]]) {
    const m = sortedBy(T[t], keys);
    ok(!m, `${B}: ${t} sorted by (${keys.join(', ')})`, m);
  }
  const idxSorted = (idx, field, table, keys) => {
    const seen = new Uint8Array(table.length);
    let m = every(idx, r => { const v = r[field]; if (v >= table.length || seen[v]) return `${field} ${v}`; seen[v] = 1; return ''; });
    if (!m && idx.length !== table.length) m = `${idx.length} entries for ${table.length}`;
    if (!m) m = sortedBy(idx.map(r => table[r[field]]), keys);
    return m;
  };
  let m = idxSorted(T.rowsline, 'row', T.rows, ['file', 'line', 'image', 'off']);
  ok(!m, `${B}: rows-line.idx is rows by (file, line, image, off)`, m);
  m = idxSorted(T.refsto, 'ref', T.refs, ['kind', 'target', 'image', 'from', 'fromsym', 'at']);
  ok(!m, `${B}: refs-to.idx is refs by (kind, target, ...)`, m);

  // each image's ranges, and its stored copy
  const ranges = [['func0', 'nfunc', 'funcs'], ['row0', 'nrow', 'rows'], ['sym0', 'nsym', 'syms'], ['ref0', 'nref', 'refs'], ['patch0', 'npatch', 'patches']];
  for (const [f0, nf, t] of ranges) {
    let at = 0;
    m = every(T.images, im => {
      if (im[f0] !== at) return `${f0} ${im[f0]}, expected ${at}`;
      for (let k = im[f0]; k < im[f0] + im[nf]; k++) if (T[t][k].image !== im.id) return `${t} ${k} is image ${T[t][k].image}`;
      at += im[nf]; return '';
    });
    if (!m && at !== T[t].length) m = `${at} of ${T[t].length} covered`;
    ok(!m, `${B}: images' ${t} ranges`, m);
  }
  m = every(T.images, im => {
    const p = join(dir, 'img', `${String(im.id).padStart(4, '0')}.c4r`);
    if (!existsSync(p)) return `${p} missing`;
    const bytes = readFileSync(p);
    return bytes.length !== im.size ? `${p}: ${bytes.length} bytes` : crc32(bytes) !== im.crc ? `${p}: CRC` : '';
  });
  ok(!m, `${B}: img/ holds each image whole (${n('images')})`, m);
  m = every(T.images, im => (T.imgfiles.filter(x => x.image === im.id).length === im.nfiles ? '' : 'nfiles'));
  ok(!m, `${B}: images' file counts`, m);

  // references stay in range
  const inRange = (v, max, none = true) => (none && v === NONE) || v < max;
  m = every(T.funcs, f => (!inRange(f.file, n('files')) ? `file ${f.file}` : !strOk(f.name) ? `name ${f.name}` : f.endline < f.line ? 'end line before line' : ''));
  ok(!m, `${B}: functions' files and names`, m);
  m = every(T.rows, r => (!inRange(r.file, n('files'), false) ? `file ${r.file}` : ''));
  ok(!m, `${B}: rows' files`, m);
  m = every(T.syms, r => (!strOk(r.name) ? `name ${r.name}` : ''));
  ok(!m, `${B}: symbols' names`, m);
  m = every(T.refs, r => {
    if (!inRange(r.from, n('funcs')) || !inRange(r.fromsym, n('syms'))) return 'from';
    if ([1, 2, 7, 8].includes(r.kind)) return inRange(r.target, n('funcs')) ? '' : `target ${r.target}`;
    if (r.kind === 3) return r.target < n('syms') ? '' : `target ${r.target}`;
    if (r.kind === 5 || r.kind === 10 || r.kind === 11) return strOk(r.target) ? '' : `target ${r.target}`;
    return r.kind >= 1 && r.kind <= 11 ? '' : `kind ${r.kind}`;
  });
  ok(!m, `${B}: references' targets`, m);
  m = every(T.names, r => {
    const k = r.what >>> 28, id = r.what & 0x0fffffff;
    const e = k === NAMEKIND.image ? T.images[id] : k === NAMEKIND.file ? T.files[id] : k === NAMEKIND.func ? T.funcs[id] : k === NAMEKIND.global ? T.syms[id] : null;
    return !e ? `what ${r.what}` : (e.path ?? e.name) !== r.name ? `name of ${k}:${id}` : '';
  });
  ok(!m, `${B}: names.idx names what it says (${n('names')})`, m);

  // the text: each file's CRC, its line starts
  const text = s.blobs.text, nl = s.blobs.lines.length / 4;
  let line0 = 0, textAt = 0;
  m = every(T.files, f => {
    if (f.line0 !== line0) return `line0 ${f.line0}, expected ${line0}`;
    line0 += f.nlines;
    if (!(f.flags & FILEFLAG.text)) return f.textlen || f.nlines ? 'text without the flag' : '';
    if (f.text !== textAt) return `text at ${f.text}, expected ${textAt}`;
    textAt += f.textlen;
    const t = text.subarray(f.text, f.text + f.textlen);
    if (f.crc && crc32(t) !== f.crc) return 'CRC of its text';
    if (t.length !== f.size) return `${t.length} bytes, its map says ${f.size}`;
    let lines = 0;
    for (let i = 0; i < f.nlines; i++) {
      const st = s.lineStart(f.line0 + i);
      if (st >= Math.max(1, t.length) || (i && t[st - 1] !== 10)) return `line ${i + 1} starts at ${st}`;
      lines++;
    }
    const want = t.length ? t.toString('latin1').split('\n').length - (t[t.length - 1] === 10 ? 1 : 0) : 0;
    return lines !== want ? `${lines} lines, the text has ${want}` : '';
  });
  if (!m && line0 !== nl) m = `${line0} line starts of ${nl}`;
  if (!m && textAt !== text.length) m = `${textAt} of ${text.length} text bytes`;
  ok(!m, `${B}: files' text and line starts (${n('files')} files, ${text.length} bytes)`, m);
  const flags = T.files.reduce((a, f) => { for (const [k, v] of Object.entries(FILEFLAG)) if (f.flags & v) a[k] = (a[k] || 0) + 1; return a; }, {});
  console.log(`        files: ${Object.entries(flags).map(([k, v]) => `${v} ${k}`).join(', ')}`);
  // a file outside the tree, by an absolute path (gcc's libgcc, built elsewhere), may be missing here
  const lost = T.files.filter(f => (f.flags & FILEFLAG.missing) && !s.str(f.path).startsWith('/')).length;
  ok(!flags.changed && !lost, `${B}: no source of the tree changed or missing since it was compiled${flags.missing && !lost ? ` (${flags.missing} outside it, by an absolute path)` : ''}`);

  // nothing private; no games, unless build.txt says the build has them
  // (ce-import --games)
  const games = s.build.games === 'yes';
  m = every([...T.images, ...T.files], r => { const p = s.str(r.path); return (!games && /^games\//.test(p)) || PRIVATE.test(p) ? p : ''; });
  ok(!m, games ? `${B}: games (build.txt: games: yes), nothing private` : `${B}: no game's image or source, nothing private`, m);
  ok(n('locals') === 0, `${B}: locals.rec empty (reserved for D10)`);

  // against the images, as the explorer reads them
  if (images) {
    m = every(T.images, im => {
      const p = join(images, s.str(im.path));
      if (!existsSync(p)) return `${p} missing`;
      const bytes = readFileSync(p);
      if (crc32(bytes) !== im.crc) return `${p} differs from the stored copy`;
      const img = readC4r(new Uint8Array(bytes.buffer, bytes.byteOffset, bytes.length)), a = analyse(img);
      if (a.funcs.length !== im.nfunc) return `${p}: ${a.funcs.length} functions, stored ${im.nfunc}`;
      for (let k = 0; k < a.funcs.length; k++) {
        const f = a.funcs[k], r = T.funcs[im.func0 + k];
        if (f.start !== r.start || f.words !== r.words || f.name !== s.str(r.name)) return `${p}: function ${k} (${f.name})`;
      }
      if (img.symbols.length !== im.nsym) return `${p}: ${img.symbols.length} symbols, stored ${im.nsym}`;
      if (img.smap.rows.length !== im.nrow) return `${p}: ${img.smap.rows.length} rows, stored ${im.nrow}`;
      if (img.patches.length !== im.npatch) return `${p}: ${img.patches.length} patches, stored ${im.npatch}`;
      if (img.code.length !== im.code || img.data.length !== im.data) return `${p}: code or data size`;
      return '';
    });
    ok(!m, `${B}: every image agrees with libjs/c4r.js (${n('images')} images)`, m);
  }
  console.log(`        ${B}: ${n('images')} images, ${n('files')} files, ${n('funcs')} functions, ${n('syms')} symbols, ${n('rows')} rows, ${n('refs')} refs, ${n('patches')} patches`);
}
process.exit(fails ? 1 : 0);
