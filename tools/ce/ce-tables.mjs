// ce-tables.mjs - a build's images to the code engine's tables
// (docs/codeengine.md). The tables are rows in memory, in the order and
// with the ids the format defines; ce-write-ces1.mjs stores them, and a
// writer for another database would take the same rows.
//
// The images are read with libjs/c4r.js, the Code Explorer's own reader,
// so the tables say what the static explorer shows.

import { readFileSync, readdirSync, statSync, existsSync } from 'node:fs';
import { join, relative } from 'node:path';
import { readC4r, analyse, SCLASS, ATTR } from '../../libjs/c4r.js';
import { OP } from '../../libjs/c4m.js';
import { NONE, REF, FFLAG, FILEFLAG, NAMEKIND, PRIVATE, crc32 } from './ces1.mjs';

const bytesCmp = (a, b) => Buffer.compare(Buffer.from(a, 'latin1'), Buffer.from(b, 'latin1'));
const tupleCmp = keys => (x, y) => { for (const k of keys) { if (x[k] !== y[k]) return x[k] < y[k] ? -1 : 1; } return 0; };
// a 64-bit value as two u32s
function split64(v) {
  const b = BigInt.asUintN(64, BigInt(Math.trunc(v)));
  return [Number(b & 0xffffffffn), Number(b >> 32n)];
}
const u32 = v => split64(v)[0];

function listImages(dir) {
  const out = [];
  const walk = d => {
    for (const n of readdirSync(d).sort()) {
      const p = join(d, n), st = statSync(p);
      if (st.isDirectory()) walk(p);
      else if (/\.c4[rsl]$/.test(n)) out.push(relative(dir, p).split('\\').join('/'));
    }
  };
  walk(dir);
  return out.sort(bytesCmp);
}

// opts: images (dir), src (the tree the maps' paths are relative to),
// skipGames (skip, saying so, an image whose map names games/), games
// (import such an image; a private game's still skipped, saying so),
// leave (paths below images to skip, saying so: --skip), say (log)
export function buildTables(opts) {
  const say = opts.say || (() => {});
  const skipped = [];
  const skip = (path, why) => { skipped.push({ path, why }); say(`skip ${path}: ${why}`); };
  const leave = new Set(opts.leave || []);
  const imgs = [], all = listImages(opts.images);
  for (const p of leave) if (!all.includes(p)) throw new Error(`--skip ${p}: no such image below ${opts.images}`);
  for (const path of all) {
    if (leave.has(path)) { skip(path, 'left out (--skip)'); continue; }
    if (PRIVATE.test(path)) {
      if (!opts.skipGames && !opts.games) throw new Error(`${path}: a private game's image; refused`);
      skip(path, 'a private game'); continue;
    }
    const bytes = readFileSync(join(opts.images, path));
    let img;
    try { img = readC4r(new Uint8Array(bytes.buffer, bytes.byteOffset, bytes.length)); }
    catch (e) { skip(path, `not read: ${e.message}`); continue; }
    if (!img.smap || !img.smap.files) { skip(path, 'no source map'); continue; }
    const g = img.smap.files.find(f => /^games\//.test(f.path));
    if (g && !opts.games) {
      if (!opts.skipGames) throw new Error(`${path}: its map names ${g.path}; games are refused`);
      skip(path, `a game (its map names ${g.path})`); continue;
    }
    imgs.push({ path, bytes, img, a: analyse(img) });
  }

  // ---- the source files, by (path, crc) ----
  const fileKey = f => `${f.path}\0${f.crc === null ? '' : f.crc}`;
  const fmap = new Map();
  for (const im of imgs) for (const f of im.img.smap.files) if (!fmap.has(fileKey(f))) fmap.set(fileKey(f), { path: f.path, size: f.size, crc: f.crc });
  const files = [...fmap.values()].sort((x, y) => bytesCmp(x.path, y.path) || ((x.crc ?? -1) - (y.crc ?? -1)));
  files.forEach((f, i) => { f.id = i; fmap.set(fileKey(f), f); });
  const textParts = [], lineStarts = [];
  let textOff = 0;
  for (const f of files) {
    f.flags = 0; f.text = 0; f.textlen = 0; f.line0 = lineStarts.length; f.nlines = 0;
    if (f.path.startsWith('<')) { f.flags |= FILEFLAG.pseudo; continue; }
    const p = join(opts.src, f.path);
    if (!existsSync(p)) { f.flags |= FILEFLAG.missing; say(`file ${f.path}: not under ${opts.src}`); continue; }
    const t = readFileSync(p);
    if (f.crc !== null && crc32(t) !== f.crc) { f.flags |= FILEFLAG.changed; say(`file ${f.path}: changed since it was compiled`); continue; }
    f.flags |= FILEFLAG.text; f.text = textOff; f.textlen = t.length;
    textParts.push(t); textOff += t.length;
    if (t.length) {
      lineStarts.push(0);
      for (let i = 0; i < t.length - 1; i++) if (t[i] === 10) lineStarts.push(i + 1);
    }
    f.nlines = lineStarts.length - f.line0;
  }

  // ---- strings: every name and path, sorted, so offsets order as names do ----
  const strs = new Set(['']);
  for (const im of imgs) {
    strs.add(im.path);
    for (const f of im.a.funcs) strs.add(f.name);
    for (const s of im.img.symbols) strs.add(s.name);
  }
  for (const f of files) strs.add(f.path);
  // extern operands' names (refs), collected below as they are made
  const externName = r => (r.sym ? r.sym.name : r.name.replace(/\+\d+$/, ''));
  for (const im of imgs) {
    for (const ins of im.a.insns) if (ins.ref && ins.ref.kind === 'extern') strs.add(externName(ins.ref));
    for (const ins of im.a.insns) if (ins.stub !== undefined) strs.add(ins.stub);
    for (const d of im.a.dataRefs) if (d.target.kind === 'extern') strs.add(d.target.name);
  }
  const strList = [...strs].sort(bytesCmp);
  const strOff = new Map();
  let so = 0;
  const strBufs = [];
  for (const s of strList) { strOff.set(s, so); const b = Buffer.from(s + '\0', 'latin1'); strBufs.push(b); so += b.length; }
  const S = s => strOff.get(s);

  // ---- per image ----
  const T = { images: [], files: [], imgfiles: [], funcs: [], syms: [], rows: [], refs: [], patches: [], locals: [] };
  imgs.forEach((im, id) => {
    const { img, a } = im;
    const rec = { id, path: S(im.path), size: im.bytes.length, crc: crc32(im.bytes), bits: img.wordBits,
                  code: img.code.length, data: img.data.length, memsz: img.memsz, entry: u32(img.entry) };
    const sm = img.smap;
    const fid = i => { const f = sm.files[i]; return f ? fmap.get(fileKey(f)).id : NONE; };

    // files the map names
    const ifs = [...new Set(sm.files.map((_, i) => fid(i)))].sort((x, y) => x - y);
    for (const f of ifs) T.imgfiles.push({ image: id, file: f });
    rec.nfiles = ifs.length;

    // rows
    const rows = sm.rows.map(r => ({ image: id, off: r.off, file: fid(r.file), line: r.line }))
      .sort(tupleCmp(['off', 'file', 'line']));
    rec.row0 = T.rows.length; rec.nrow = rows.length;
    for (const r of rows) T.rows.push(r);

    // functions, in start order (analyse's)
    const smf = new Map(sm.funcs.map(m => [m.start, m]));
    const fbase = T.funcs.length;
    const funcId = new Map();
    let rk = 0;
    a.funcs.forEach((f, k) => {
      funcId.set(f, fbase + k);
      while (rk < rows.length && rows[rk].off < f.start) rk++;
      let file = NONE, line = 0, end = 0;
      const m = smf.get(f.start);
      if (m) { file = fid(m.file); line = m.line; }
      for (let j = rk; j < rows.length && rows[j].off < f.end; j++) {
        const r = rows[j];
        if (file === NONE && r.line > 0) { file = r.file; line = r.line; }
        if (r.file === file && r.line > end) end = r.line;
      }
      if (end < line) end = line;
      const flags = (f.made ? FFLAG.made : 0) | (f.sym && (f.sym.attrs & ATTR.STATIC) ? FFLAG.static : 0) | (m ? FFLAG.mapped : 0);
      T.funcs.push({ id: fbase + k, image: id, start: f.start, words: f.words, name: S(f.name), file, line, endline: end,
                     flags, nth: f.dups ? f.nth : 0 });
    });
    rec.func0 = fbase; rec.nfunc = a.funcs.length;

    // symbols, by (name, value, class); globals get their ids for refs
    const syms = img.symbols.map(s => { const [lo, hi] = split64(s.value); return { s, image: id, name: S(s.name), cls: s.cls, attrs: s.attrs >>> 0, type: u32(s.type), value: lo, valuehi: hi }; })
      .sort(tupleCmp(['name', 'valuehi', 'value', 'cls', 'attrs', 'type']));
    const sbase = T.syms.length, symId = new Map();
    syms.forEach((r, k) => { r.id = sbase + k; symId.set(r.s, r.id); const { s, ...rest } = r; T.syms.push(rest); });
    rec.sym0 = sbase; rec.nsym = syms.length;

    // references: every operand that names something, and every pointer
    // in initialised data
    const refs = [];
    for (const ins of a.insns) {
      const r = ins.ref;
      if ((!r && ins.stub === undefined) || ins.filler) continue;
      const f = a.funcOf(ins.off), from = f ? funcId.get(f) : NONE;
      const add = (kind, target, delta = 0) => refs.push({ image: id, from, fromsym: NONE, at: ins.off, kind, target: u32(target), delta: u32(delta) });
      // a call c4rlink left out: what it called, by name (its code is gone)
      if (ins.stub !== undefined) { add(REF.stub, S(ins.stub)); continue; }
      if (r.kind === 'func') add(ins.op === OP.JSR ? REF.call : REF.taken, funcId.get(r.func));
      else if (r.kind === 'code') add(REF.code, r.func ? funcId.get(r.func) : NONE, r.func ? r.off - r.func.start : r.off);
      else if (r.kind === 'data') {
        if (r.global) add(REF.global, symId.get(r.global.sym), r.delta);
        else if (r.str !== undefined) add(REF.string, r.off);
        else add(REF.data, r.off);
      } else if (r.kind === 'extern') add(REF.extern, S(externName(r)), ins.patch ? ins.patch.val : 0);
    }
    for (const d of a.dataRefs) {
      const fromsym = d.global ? symId.get(d.global.sym) : NONE, t = d.target;
      const add = (kind, target, delta = 0) => refs.push({ image: id, from: NONE, fromsym, at: u32(d.addr), kind, target: u32(target), delta: u32(delta) });
      if (t.kind === 'func') add(REF.dfunc, t.func ? funcId.get(t.func) : NONE, t.func ? t.off - t.func.start : t.off);
      else if (t.kind === 'data') add(REF.ddata, t.off);
      else add(REF.dextern, S(t.name));
    }
    refs.sort(tupleCmp(['from', 'fromsym', 'at', 'kind', 'target', 'delta']));
    rec.ref0 = T.refs.length; rec.nref = refs.length;
    for (const r of refs) T.refs.push(r);

    // the patch table, for naming operands when code is decoded
    const pts = img.patches.map(p => ({ image: id, addr: u32(p.addr), type: u32(p.type), val: u32(p.val) }))
      .sort(tupleCmp(['addr', 'type', 'val']));
    rec.patch0 = T.patches.length; rec.npatch = pts.length;
    for (const r of pts) T.patches.push(r);

    T.images.push(rec);
  });

  for (const f of files) T.files.push({ id: f.id, path: S(f.path), size: f.size, crc: f.crc ?? 0, flags: f.flags,
                                        text: f.text, textlen: f.textlen, line0: f.line0, nlines: f.nlines });

  // ---- indexes ----
  T.rowsline = T.rows.map((r, i) => ({ i, ...r })).sort(tupleCmp(['file', 'line', 'image', 'off', 'i'])).map(r => ({ row: r.i }));
  T.refsto = T.refs.map((r, i) => ({ i, ...r })).sort(tupleCmp(['kind', 'target', 'image', 'from', 'fromsym', 'at', 'i'])).map(r => ({ ref: r.i }));
  const names = [];
  const what = (k, id) => ((k << 28) | id) >>> 0;
  T.images.forEach(r => names.push({ name: r.path, what: what(NAMEKIND.image, r.id) }));
  T.files.forEach(r => names.push({ name: r.path, what: what(NAMEKIND.file, r.id) }));
  T.funcs.forEach(r => names.push({ name: r.name, what: what(NAMEKIND.func, r.id) }));
  T.syms.forEach(r => { if (r.cls === SCLASS.Glo && !(r.attrs & ATTR.EXTERN)) names.push({ name: r.name, what: what(NAMEKIND.global, r.id) }); });
  T.names = names.sort(tupleCmp(['name', 'what']));
  if (T.funcs.length >= 1 << 28 || T.syms.length >= 1 << 28) throw new Error('too many functions or symbols for names.idx');

  const lines = Buffer.alloc(4 * lineStarts.length);
  lineStarts.forEach((v, i) => lines.writeUInt32LE(v, 4 * i));
  return {
    tables: T,
    blobs: { str: Buffer.concat(strBufs), text: Buffer.concat(textParts), lines },
    images: imgs.map(im => im.bytes),
    skipped,
    counts: { images: imgs.length, files: files.length, funcs: T.funcs.length, syms: T.syms.length, rows: T.rows.length,
              refs: T.refs.length, patches: T.patches.length, text: textOff },
  };
}
