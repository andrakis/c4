// ces1.mjs - the code engine's store, format CES1 (docs/codeengine.md):
// its tables, their fields, the file header, CRC-32, and a reader.
//
// A build is a directory of files, each a 32-byte header and a payload.
// Record files (.rec) and index files (.idx) are arrays of little-endian
// u32 fields; blobs (.dat, lines.idx) are bytes or u32s. Every number is
// a u32, read byte by byte, so one store reads the same at 32 and 64 bits
// and here.

import { readFileSync, existsSync } from 'node:fs';
import { join } from 'node:path';

export const MAGIC = 'CES1';
export const VERSION = 1;
export const NONE = 0xffffffff;
export const HEADER = 32;

// Each table: its file, its tag, and its fields (one u32 each), in order.
// The comment says what a record is sorted by; ids are positions in that
// order, so any backend that sorts the same way gives the same ids.
export const TABLES = {
  // by path bytes
  images:  { file: 'images.rec', tag: 'IMGS', fields: ['id', 'path', 'size', 'crc', 'bits', 'code', 'data', 'memsz', 'entry',
                                                       'func0', 'nfunc', 'row0', 'nrow', 'sym0', 'nsym', 'ref0', 'nref',
                                                       'patch0', 'npatch', 'nfiles'] },
  // by (path bytes, crc)
  files:   { file: 'files.rec', tag: 'FILE', fields: ['id', 'path', 'size', 'crc', 'flags', 'text', 'textlen', 'line0', 'nlines'] },
  // by (image, file): the files an image's map names
  imgfiles:{ file: 'imgfiles.rec', tag: 'IMGF', fields: ['image', 'file'] },
  // by (image, start)
  funcs:   { file: 'funcs.rec', tag: 'FUNC', fields: ['id', 'image', 'start', 'words', 'name', 'file', 'line', 'endline', 'flags', 'nth'] },
  // by (image, name bytes, value, value_hi, class)
  syms:    { file: 'syms.rec', tag: 'SYMS', fields: ['id', 'image', 'name', 'cls', 'attrs', 'type', 'value', 'valuehi'] },
  // by (image, off)
  rows:    { file: 'rows.rec', tag: 'ROWS', fields: ['image', 'off', 'file', 'line'] },
  // by (image, from, fromsym, at, kind, target, delta)
  refs:    { file: 'refs.rec', tag: 'REFS', fields: ['image', 'from', 'fromsym', 'at', 'kind', 'target', 'delta'] },
  // by (image, addr, type, val)
  patches: { file: 'patch.rec', tag: 'PTCH', fields: ['image', 'addr', 'type', 'val'] },
  // reserved for the debugger's D10 SVAR; by (func, bpoff)
  locals:  { file: 'locals.rec', tag: 'LOCL', fields: ['func', 'name', 'bpoff', 'type'] },
  // indexes: positions in another table
  rowsline:{ file: 'rows-line.idx', tag: 'RLIX', fields: ['row'] },        // rows by (file, line, image, off)
  refsto:  { file: 'refs-to.idx', tag: 'RTIX', fields: ['ref'] },          // refs by (kind, target, image, from, at)
  names:   { file: 'names.idx', tag: 'NAME', fields: ['name', 'what'] },   // by (name bytes, what): what = kind << 28 | id
};
// blobs: bytes (str, text) and u32s (lines)
export const BLOBS = {
  str:   { file: 'str.dat', tag: 'STRS', size: 1 },
  text:  { file: 'text.dat', tag: 'TEXT', size: 1 },
  lines: { file: 'lines.idx', tag: 'LINE', size: 4 },
};

// names.idx kinds
export const NAMEKIND = { image: 1, file: 2, func: 3, global: 4 };
// refs.rec kinds: from code (an instruction's operand) ...
export const REF = { call: 1, taken: 2, global: 3, string: 4, extern: 5, data: 6, code: 7,
  // ... and from initialised data (a pointer in a global)
                     dfunc: 8, ddata: 9, dextern: 10,
  // ... and a call c4rlink left out (a STUB chunk): the ADJ 0 or IMM it became
                     stub: 11 };
export const REFNAME = Object.fromEntries(Object.entries(REF).map(([k, v]) => [v, k]));
// funcs.rec flags
export const FFLAG = { made: 1, static: 2, mapped: 4 };
// files.rec flags
export const FILEFLAG = { text: 1, pseudo: 2, missing: 4, changed: 8 };

// IEEE CRC-32, as libarc's and gzip's
const CRCT = new Uint32Array(256);
for (let n = 0; n < 256; n++) {
  let c = n;
  for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
  CRCT[n] = c >>> 0;
}
export function crc32(bytes, crc = 0) {
  let c = ~crc >>> 0;
  for (let i = 0; i < bytes.length; i++) c = CRCT[(c ^ bytes[i]) & 255] ^ (c >>> 8);
  return ~c >>> 0;
}

// the header: magic, tag, version, record bytes, count, payload CRC, fields, 0
export function header(tag, recsize, count, payload, nfields) {
  const h = Buffer.alloc(HEADER);
  h.write(MAGIC, 0, 'latin1');
  h.write(tag, 4, 'latin1');
  h.writeUInt32LE(VERSION, 8);
  h.writeUInt32LE(recsize, 12);
  h.writeUInt32LE(count, 16);
  h.writeUInt32LE(crc32(payload), 20);
  h.writeUInt32LE(nfields, 24);
  return h;
}

export function parseHeader(buf, where) {
  if (buf.length < HEADER) throw new Error(`${where}: shorter than a header`);
  const h = {
    magic: buf.toString('latin1', 0, 4), tag: buf.toString('latin1', 4, 8),
    version: buf.readUInt32LE(8), recsize: buf.readUInt32LE(12), count: buf.readUInt32LE(16),
    crc: buf.readUInt32LE(20), nfields: buf.readUInt32LE(24),
  };
  if (h.magic !== MAGIC) throw new Error(`${where}: not CES1 (magic ${JSON.stringify(h.magic)})`);
  if (h.version !== VERSION) throw new Error(`${where}: version ${h.version}, not ${VERSION}`);
  if (HEADER + h.recsize * h.count !== buf.length) throw new Error(`${where}: ${buf.length} bytes, header says ${HEADER + h.recsize * h.count}`);
  return h;
}

// A table's records as an array of objects (fields by name)
export function decodeTable(name, buf, where) {
  const t = TABLES[name], h = parseHeader(buf, where);
  if (h.tag !== t.tag) throw new Error(`${where}: tag ${h.tag}, not ${t.tag}`);
  if (h.recsize !== 4 * t.fields.length || h.nfields !== t.fields.length) throw new Error(`${where}: ${h.nfields} fields of ${h.recsize} bytes`);
  const out = new Array(h.count), nf = t.fields.length;
  let p = HEADER;
  for (let i = 0; i < h.count; i++) {
    const r = {};
    for (let f = 0; f < nf; f++, p += 4) r[t.fields[f]] = buf.readUInt32LE(p);
    out[i] = r;
  }
  return { header: h, recs: out };
}

// A whole build directory, read into memory (the checker's and the
// oracle's way; cedb reads by record, from disk)
export function readSnapshot(dir) {
  const s = { dir, build: {}, tables: {}, headers: {}, blobs: {} };
  for (const line of readFileSync(join(dir, 'build.txt'), 'latin1').split('\n')) {
    const m = /^([a-z_]+): (.*)$/.exec(line);
    if (m) s.build[m[1]] = m[2];
  }
  for (const [name, t] of Object.entries(TABLES)) {
    const p = join(dir, t.file);
    const buf = readFileSync(p);
    const { header: h, recs } = decodeTable(name, buf, p);
    s.tables[name] = recs; s.headers[name] = { ...h, payload: buf.subarray(HEADER) };
  }
  for (const [name, b] of Object.entries(BLOBS)) {
    const p = join(dir, b.file);
    const buf = readFileSync(p);
    const h = parseHeader(buf, p);
    if (h.tag !== b.tag || h.recsize !== b.size) throw new Error(`${p}: tag ${h.tag} of ${h.recsize}-byte items`);
    s.headers[name] = { ...h, payload: buf.subarray(HEADER) };
    s.blobs[name] = buf.subarray(HEADER);
  }
  s.str = off => {
    const b = s.blobs.str;
    let e = off; while (e < b.length && b[e] !== 0) e++;
    return b.toString('latin1', off, e);
  };
  s.lineStart = i => s.blobs.lines.readUInt32LE(4 * i);
  return s;
}

// The live builds a store's MANIFEST names: [{ id, dir }]
export function readManifest(db) {
  const p = join(db, 'MANIFEST');
  if (!existsSync(p)) return [];
  const lines = readFileSync(p, 'latin1').split('\n');
  if (lines[0] !== MAGIC) throw new Error(`${p}: not a CES1 manifest`);
  return lines.slice(1).filter(l => l).map(l => {
    const m = /^build (\d+) (\S+)$/.exec(l);
    if (!m) throw new Error(`${p}: bad line ${JSON.stringify(l)}`);
    return { id: +m[1], dir: m[2] };
  });
}

// The private games' images, refused by name wherever they turn up
export const PRIVATE = /bloodreg|rottreg/i;
