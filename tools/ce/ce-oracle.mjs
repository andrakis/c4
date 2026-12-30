// ce-oracle.mjs - what cedb answers, worked out in JavaScript from the
// same store (docs/codeengine.md, "cedb's requests"). test-ce-db sends
// cedb its requests and compares each answer with this one's, so the two
// are the definition of the requests together: this one reads the whole
// snapshot into memory (ces1.mjs) and decodes code with libjs/c4r.js, the
// static explorer's own reader, where cedb reads records one at a time and
// decodes with its own C.
//
//   const o = new Oracle(db);  o.answer('FUNCS image=3 q=main')  ->  { status, body }
//
// body is the answer as a JavaScript value (an error is { error }).

import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { readSnapshot, readManifest, NONE, REF } from './ces1.mjs';
import { readC4r, analyse, insnText } from '../../libjs/c4r.js';

export const MAXCOUNT = 500, DEFCOUNT = 50;
const NAMEKINDS = ['', 'image', 'file', 'func', 'global'];
const nul = v => (v === NONE ? null : v);
const sgn = v => v | 0;
const bytesCmp = (a, b) => Buffer.compare(Buffer.from(a, 'latin1'), Buffer.from(b, 'latin1'));
const ucmp = (a, b) => (a < b ? -1 : a > b ? 1 : 0);

// plan-cegcc: a function's key, as two builds' functions are matched by it:
// its name up to the first dot (gcc's clones f.constprop.0, f.isra.0,
// f.part.0 and f.cold are f's), a \x01, and its source file's path (or nothing)
export const baseName = n => n.split('.')[0];
export function funcKey(sn, f) {
  return `${baseName(sn.str(f.name))}\x01${f.file === NONE ? '' : sn.str(sn.tables.files[f.file].path)}`;
}

class Bad extends Error { constructor(status, msg) { super(msg); this.status = status; } }
const bad = m => { throw new Bad(400, m); };
const notFound = m => { throw new Bad(404, m); };

// "VERB k=v k=v", the values %-escaped
export function parseRequest(line) {
  const parts = line.split(' ');
  const verb = parts.shift();
  const args = {};
  for (const p of parts) {
    const eq = p.indexOf('=');
    if (eq <= 0) bad(`not key=value: ${p}`);
    const k = p.slice(0, eq);
    if (k in args) bad(`${k} given twice`);
    args[k] = p.slice(eq + 1).replace(/%([0-9A-Fa-f]{2})/g, (_, h) => String.fromCharCode(parseInt(h, 16)));
  }
  return { verb, args };
}

// the first position in 0..n whose key is not below (less(i) false from there on)
function lower(n, less) {
  let lo = 0, hi = n;
  while (lo < hi) { const m = (lo + hi) >> 1; if (less(m)) lo = m + 1; else hi = m; }
  return lo;
}
// function F's instructions in A (analyse's, in offset order): [first, past the last]
function insnRun(a, f) {
  const at = off => lower(a.insns.length, j => a.insns[j].off < off);
  return [at(f.start), at(f.start + f.words)];
}

// a name filter: "^abc" a prefix, else a part anywhere; "" everything
function matcher(q) {
  if (!q) return () => true;
  if (q[0] === '^') { const p = q.slice(1); return s => s.startsWith(p); }
  return s => s.includes(q);
}

export class Oracle {
  constructor(db) {
    this.db = db;
    this.live = readManifest(db);
    this.snaps = new Map();
  }

  snap(id) {
    let s = this.snaps.get(id);
    if (!s) {
      const b = this.live.find(x => x.id === id);
      s = readSnapshot(join(this.db, b.dir));
      s.analysed = new Map();
      this.snaps.set(id, s);
    }
    return s;
  }

  // an image decoded by c4r.js, once
  analysed(s, image) {
    let a = s.analysed.get(image);
    if (!a) {
      const bytes = readFileSync(join(s.dir, 'img', `${String(image).padStart(4, '0')}.c4r`));
      a = analyse(readC4r(new Uint8Array(bytes.buffer, bytes.byteOffset, bytes.length)));
      s.analysed.set(image, a);
    }
    return a;
  }

  answer(line) {
    try {
      return { status: 200, body: this.answer_(line) };
    } catch (e) {
      if (e instanceof Bad) return { status: e.status, body: { error: e.message } };
      throw e;
    }
  }

  answer_(line) {
    const { verb, args } = parseRequest(line);
    const used = new Set();
    const num = (k, def) => {
      used.add(k);
      if (!(k in args)) { if (def === undefined) bad(`${verb} needs ${k}=`); return def; }
      if (!/^[0-9]{1,10}$/.test(args[k]) || +args[k] > 0x7fffffff) bad(`${k}=${args[k]} is not a number`);
      return +args[k];
    };
    const str = (k, def) => { used.add(k); return k in args ? args[k] : def; };
    const done = () => { for (const k of Object.keys(args)) if (!used.has(k)) bad(`${verb} takes no ${k}=`); };
    const page = () => {
      const start = num('start', 0), count = num('count', DEFCOUNT);
      if (count > MAXCOUNT) bad(`count is at most ${MAXCOUNT}`);
      return { start, count };
    };
    const newest = this.live.length ? Math.max(...this.live.map(b => b.id)) : -1;

    if (verb === 'PING') { done(); return { cedb: 1, backend: 'ces1', build: newest < 0 ? null : newest }; }
    if (verb === 'BUILDS') {
      done();
      return {
        builds: [...this.live].sort((x, y) => x.id - y.id).map(b => {
          const o = { id: b.id };
          for (const l of readFileSync(join(this.db, b.dir, 'build.txt'), 'latin1').split('\n')) {
            const m = /^([a-z_]+): (.*)$/.exec(l);
            if (m && m[1] !== 'id') o[m[1]] = m[2];
          }
          return o;
        }),
      };
    }

    const known = ['IMAGES', 'FILES', 'FUNCS', 'FUNC', 'SOURCE', 'LINE', 'AT', 'REFS', 'XREF', 'SEARCH', 'STATS', 'MATCH', 'CMP', 'OPS'];
    if (!known.includes(verb)) bad(`no such request: ${verb}`);
    const build = num('build', newest);
    if (!this.live.some(b => b.id === build)) notFound(`no build ${build}`);
    const s = this.snap(build), T = s.tables;
    const image = k => { const i = num(k); if (i >= T.images.length) notFound(`no image ${i}`); return T.images[i]; };
    const funcAt = (im, off) => {
      if (off < 0 || off >= im.code) return null;
      const k = lower(im.nfunc, j => T.funcs[im.func0 + j].start <= off) - 1;
      return k >= 0 ? im.func0 + k : null;
    };
    const rowAt = (im, off) => {
      const k = lower(im.nrow, j => T.rows[im.row0 + j].off <= off) - 1;
      return k >= 0 ? im.row0 + k : -1;
    };
    const refObj = r => ({ image: r.image, from: nul(r.from), fromsym: nul(r.fromsym), at: r.at, kind: r.kind, target: nul(r.target), delta: sgn(r.delta) });
    const funcObj = f => ({ id: f.id, name: s.str(f.name), start: f.start, words: f.words, file: nul(f.file), line: f.line,
                            endline: f.endline, flags: f.flags, nth: f.nth });
    // the function's instructions as c4r.js decodes and names them (a's are
    // in offset order, so the function's are a run found by binary search)
    const insnsOf = f => {
      const a = this.analysed(s, f.image), fn = a.funcs[f.id - T.images[f.image].func0];
      const [lo, hi] = insnRun(a, f);
      return a.insns.slice(lo, hi).map(ins => ({ ins, fn, a }));
    };
    // the references to (kind, target), in refs-to.idx's order
    const refsTo = (kind, target) => {
      const RT = T.refsto, at = j => T.refs[RT[j].ref];
      const below = r => r.kind < kind || (r.kind === kind && r.target < target);
      const out = [];
      for (let j = lower(RT.length, j => below(at(j))); j < RT.length && at(j).kind === kind && at(j).target === target; j++) out.push(at(j));
      return out;
    };
    const getFunc = () => { const id = num('func'); if (id >= T.funcs.length) notFound(`no function ${id}`); return T.funcs[id]; };

    // plan-cegcc C2: another live build, and an image's functions as two builds are compared by them
    const otherBuild = () => { const ob = num('other'); return ob; };
    const liveOr404 = ob => { if (!this.live.some(x => x.id === ob)) notFound(`no build ${ob}`); return this.snap(ob); };
    const imageByPath = (sn, path) => { const k = sn.tables.images.findIndex(im => sn.str(im.path) === path); return k; };
    // (kept per build and image: a large image's pages ask for the same sides)
    const side = (sn, im, decode) => {
      sn.sides ??= new Map();
      const memo = `${im.id} ${decode}`;
      if (sn.sides.has(memo)) return sn.sides.get(memo);
      const a = decode ? this.analysed(sn, im.id) : null;
      const fs = sn.tables.funcs.slice(im.func0, im.func0 + im.nfunc).map(f => {
        const name = sn.str(f.name), run = a ? insnRun(a, f) : [0, 0];
        return { f, id: f.id, name, words: f.words, key: funcKey(sn, f), insns: run[1] - run[0] };
      });
      fs.sort((x, y) => bytesCmp(x.key, y.key) || x.id - y.id);
      const sd = { im, fs, total: fs.reduce((t, x) => t + x.insns, 0) };
      sn.sides.set(memo, sd);
      return sd;
    };
    const sum = sd => ({ code: sd.im.code, data: sd.im.data, memsz: sd.im.memsz, funcs: sd.fs.length, insns: sd.total });

    switch (verb) {
      case 'MATCH': {
        used.add('func'); used.add('image');
        if (('func' in args) === ('image' in args)) bad('MATCH takes func= or image=');
        if ('image' in args) {
          const im = image('image'), ob = otherBuild(); done();
          const so = liveOr404(ob), k = imageByPath(so, s.str(im.path));
          return { build, image: im.id, other: ob, match: k < 0 ? null : k };
        }
        const id = num('func'), ob = otherBuild(); done();
        const so = liveOr404(ob);
        if (id >= T.funcs.length) notFound(`no function ${id}`);
        const f = T.funcs[id], key = funcKey(s, f), k = imageByPath(so, s.str(T.images[f.image].path));
        const items = k < 0 ? [] : side(so, so.tables.images[k], false).fs.filter(x => x.key === key).map(x => ({
          id: x.f.id, name: x.name, start: x.f.start, words: x.f.words, file: nul(x.f.file), line: x.f.line,
          endline: x.f.endline, flags: x.f.flags, nth: x.f.nth }));
        return { build, func: id, other: ob, image: k < 0 ? null : k, items };
      }
      case 'CMP': {
        const im = image('image'), ob = otherBuild(), { start, count } = page(); done();
        const so = liveOr404(ob), k = imageByPath(so, s.str(im.path));
        if (k < 0) notFound('no image of that path in the other build');
        const A = side(s, im, true), B = side(so, so.tables.images[k], true);
        const keys = [...new Set([...A.fs, ...B.fs].map(x => x.key))].sort(bytesCmp);
        const entry = x => ({ id: x.id, name: x.name, words: x.words, insns: x.insns });
        const group = fs => { const g = new Map(); for (const x of fs) { if (!g.has(x.key)) g.set(x.key, []); g.get(x.key).push(entry(x)); } return g; };
        const GA = group(A.fs), GB = group(B.fs);
        const items = keys.slice(start, start + count).map(key => {
          const [name, file] = key.split('\x01');
          return { name, file: file === '' ? null : file, a: GA.get(key) || [], b: GB.get(key) || [] };
        });
        return { build, image: im.id, other: ob, oimage: k, a: sum(A), b: sum(B), total: keys.length, start, items };
      }
      case 'OPS': {
        const f = (() => { const id = num('func'); done(); if (id >= T.funcs.length) notFound(`no function ${id}`); return T.funcs[id]; })();
        const counts = new Map();
        for (const { ins } of insnsOf(f)) { const op = ins.filler ? '.word' : ins.name; counts.set(op, (counts.get(op) || 0) + 1); }
        const ops = [...counts].map(([op, n]) => ({ op, n })).sort((x, y) => y.n - x.n || bytesCmp(x.op, y.op));
        return { build, func: f.id, ops };
      }
      case 'IMAGES': {
        const m = matcher(str('q', '')), { start, count } = page(); done();
        const all = T.images.filter(im => m(s.str(im.path)));
        return {
          build, total: all.length, start,
          items: all.slice(start, start + count).map(im => ({
            id: im.id, path: s.str(im.path), size: im.size, crc: im.crc, bits: im.bits, code: im.code, data: im.data,
            memsz: im.memsz, entry: im.entry, funcs: im.nfunc, rows: im.nrow, syms: im.nsym, refs: im.nref,
            patches: im.npatch, files: im.nfiles,
          })),
        };
      }
      case 'FILES': {
        const im = image('image'); done();
        return {
          build, image: im.id,
          items: T.imgfiles.filter(x => x.image === im.id).map(x => {
            const f = T.files[x.file];
            return { id: f.id, path: s.str(f.path), size: f.size, crc: f.crc, flags: f.flags, lines: f.nlines };
          }),
        };
      }
      case 'FUNCS': {
        const im = image('image'), m = matcher(str('q', '')), sort = str('sort', 'addr'), { start, count } = page(); done();
        if (!['addr', 'name', 'size'].includes(sort)) bad(`sort is addr, name or size`);
        let all = T.funcs.slice(im.func0, im.func0 + im.nfunc).filter(f => m(s.str(f.name)));
        if (sort === 'name') all = all.sort((x, y) => ucmp(x.name, y.name) || ucmp(x.id, y.id));
        if (sort === 'size') all = all.sort((x, y) => ucmp(y.words, x.words) || ucmp(x.id, y.id));
        return { build, image: im.id, total: all.length, start, items: all.slice(start, start + count).map(funcObj) };
      }
      case 'FUNC': {
        // with start= or count=, a page of the listing: its instructions, and
        // the rows from the first of them to the next after them
        const id = num('id'), paged = 'start' in args || 'count' in args, pg = paged ? page() : null; done();
        if (id >= T.funcs.length) notFound(`no function ${id}`);
        const f = T.funcs[id], im = T.images[f.image];
        const byAt = new Map();
        for (let k = im.ref0; k < im.ref0 + im.nref; k++) if (T.refs[k].from === id) byAt.set(T.refs[k].at, T.refs[k]);
        const insns = insnsOf(f).map(({ ins, fn, a }) => {
          const o = { off: ins.off, op: ins.filler ? '.word' : ins.name, text: insnText(a, ins, fn) };
          const r = byAt.get(ins.off);
          if (r) { o.kind = r.kind; o.target = nul(r.target); o.delta = sgn(r.delta); }
          if (r && r.kind === REF.stub) o.name = s.str(r.target);
          else if (ins.ref && ins.ref.kind === 'label') o.label = ins.ref.off;
          return o;
        });
        const end = f.start + f.words;
        let shown = insns, from = f.start, to = end;
        if (paged) {
          const a = Math.min(pg.start, insns.length), b = Math.min(a + pg.count, insns.length);
          shown = insns.slice(a, b);
          from = a < insns.length ? insns[a].off : end;
          to = b < insns.length ? insns[b].off : end;
        }
        const rows = [];
        for (let k = im.row0; k < im.row0 + im.nrow; k++) {
          const r = T.rows[k];
          if (r.off >= from && r.off < to) rows.push({ off: r.off, file: nul(r.file), line: r.line });
        }
        if (paged) return { build, ...funcObj(f), image: f.image, total: insns.length, first: pg.start, insns: shown, rows };
        return { build, ...funcObj(f), image: f.image, insns, rows };
      }
      case 'SOURCE': {
        const id = num('file'), first = num('start', 1), count = num('count', MAXCOUNT); done();
        if (count > MAXCOUNT) bad(`count is at most ${MAXCOUNT}`);
        if (id >= T.files.length) notFound(`no file ${id}`);
        const f = T.files[id];
        if (!(f.flags & 1)) notFound(`no text stored for file ${id}`);
        const text = [];
        for (let n = Math.max(first, 1); n < first + count && n <= f.nlines; n++) {
          const a = s.lineStart(f.line0 + n - 1), b = n < f.nlines ? s.lineStart(f.line0 + n) : f.textlen;
          let t = s.blobs.text.subarray(f.text + a, f.text + b);
          if (t.length && t[t.length - 1] === 10) t = t.subarray(0, t.length - 1);
          text.push(t.toString('latin1'));
        }
        return { build, file: id, path: s.str(f.path), lines: f.nlines, start: first, text };
      }
      case 'LINE': {
        const file = num('file'), line = num('line'), img = num('image', -1); done();
        if (file >= T.files.length) notFound(`no file ${file}`);
        if (img >= T.images.length) notFound(`no image ${img}`);
        const items = [], RL = T.rowsline;
        const key = r => [r.file, r.line, img >= 0 ? r.image : 0];
        const want = [file, line, img >= 0 ? img : 0];
        const cmp = (x, y) => ucmp(x[0], y[0]) || ucmp(x[1], y[1]) || ucmp(x[2], y[2]);
        const lo = lower(RL.length, j => cmp(key(T.rows[RL[j].row]), want) < 0);
        for (let j = lo; j < RL.length && cmp(key(T.rows[RL[j].row]), want) === 0; j++) {
          const row = RL[j].row, r = T.rows[row];
          const im = T.images[r.image];
          const next = row + 1 < T.rows.length && T.rows[row + 1].image === r.image ? T.rows[row + 1].off : im.code;
          items.push({ image: r.image, func: funcAt(im, r.off), from: r.off, to: next });
        }
        return { build, file, line, items };
      }
      case 'AT': {
        const im = image('image'), off = num('off'); done();
        const k = off < im.code ? rowAt(im, off) : -1;
        return { build, image: im.id, off, func: funcAt(im, off),
                 row: k >= 0 ? { off: T.rows[k].off, file: nul(T.rows[k].file), line: T.rows[k].line } : null };
      }
      case 'REFS': {
        const f = getFunc(); done();
        const im = T.images[f.image];
        const out = T.refs.slice(im.ref0, im.ref0 + im.nref).filter(r => r.from === f.id).map(refObj);
        const inn = [];
        for (const kind of [REF.call, REF.taken, REF.code, REF.dfunc]) inn.push(...refsTo(kind, f.id).map(refObj));
        return { build, func: f.id, out, in: inn };
      }
      case 'XREF': {
        const kind = num('kind'), target = num('target'), { start, count } = page(); done();
        const all = refsTo(kind, target);
        return { build, kind, target, total: all.length, start, items: all.slice(start, start + count).map(refObj) };
      }
      case 'SEARCH': {
        const m = matcher(str('q', '')), kind = str('kind', ''), { start, count } = page(); done();
        const kn = kind ? NAMEKINDS.indexOf(kind) : 0;
        if (kind && kn <= 0) bad(`kind is image, file, func or global`);
        const all = T.names.filter(n => (!kn || n.what >>> 28 === kn) && m(s.str(n.name)));
        return { build, total: all.length, start,
                 items: all.slice(start, start + count).map(n => ({ kind: NAMEKINDS[n.what >>> 28], id: n.what & 0xfffffff, name: s.str(n.name) })) };
      }
      case 'STATS': {
        used.add('func'); used.add('image');
        if (('func' in args) === ('image' in args)) bad('STATS takes func= or image=');
        if ('func' in args) {
          const f = getFunc(); done();
          const im = T.images[f.image], counts = new Map();
          for (const { ins } of insnsOf(f)) {
            const k = rowAt(im, ins.off);
            const file = k >= 0 ? T.rows[k].file : NONE, line = k >= 0 ? T.rows[k].line : 0;
            const key = `${file} ${line}`;
            counts.set(key, (counts.get(key) || 0) + 1);
          }
          const lines = [...counts].map(([key, n]) => { const [file, line] = key.split(' ').map(Number); return { file, line, n }; })
            .sort((x, y) => ucmp(x.file, y.file) || ucmp(x.line, y.line))
            .map(x => ({ file: nul(x.file), line: x.line, insns: x.n }));
          return { build, func: f.id, lines };
        }
        const im = image('image'); done();
        const a = this.analysed(s, im.id);
        return { build, image: im.id, funcs: T.funcs.slice(im.func0, im.func0 + im.nfunc).map(f => {
          const [lo, hi] = insnRun(a, f);
          return { func: f.id, insns: hi - lo };
        }) };
      }
    }
    return null;
  }
}

// node ce-oracle.mjs DB 'REQUEST' ...: the answers, as cedb -1 prints them
if (process.argv[1] && process.argv[1].endsWith('ce-oracle.mjs')) {
  const o = new Oracle(process.argv[2]);
  for (const l of process.argv.slice(3)) { const { status, body } = o.answer(l); console.log(status, JSON.stringify(body)); }
}
