// ce-dbtest.mjs - cedb's answers beside ce-oracle.mjs's (test-ce-db,
// docs/codeengine.md). It connects to a cedb serving DB, sends it its
// requests on one connection, and compares each answer with what the
// oracle works out from the same store: the same status, and for a 200 the
// same JSON value.
//
//   node tools/ce/ce-dbtest.mjs HOST PORT DB [--quick] [--label L]
//     CE_ALL=1   every function decoded and compared (FUNC), not 2,000
//
// What is asked: every image's files and functions in every order, a
// sample of functions decoded (and the largest), source pages, lines to
// code, offsets to functions and rows, references both ways, names,
// instruction counts, and requests that must fail: each answered on one
// kept connection, then a request too long, which ends its own.

import net from 'node:net';
import { isDeepStrictEqual } from 'node:util';
import { Oracle } from './ce-oracle.mjs';

const [host, port, db] = process.argv.slice(2, 5);
const quick = process.argv.includes('--quick');
const label = process.argv.includes('--label') ? process.argv[process.argv.indexOf('--label') + 1] : '';
const all = process.env.CE_ALL === '1';
let fail = 0;
const ok = m => console.log(`  ok    ${label}${m}`);
const bad = m => { fail = 1; console.log(`  FAIL  ${label}${m}`); };

// ---- a CE1 connection: requests one after another, each answer read whole ----
class Conn {
  constructor(sock) {
    this.sock = sock; this.buf = Buffer.alloc(0); this.waiting = null; this.closed = false;
    sock.on('data', d => { this.buf = Buffer.concat([this.buf, d]); this.pump(); });
    sock.on('close', () => { this.closed = true; this.pump(); });
    sock.on('error', () => { this.closed = true; this.pump(); });
  }
  static open() {
    return new Promise((res, rej) => {
      const s = net.connect(+port, host, () => res(new Conn(s)));
      s.once('error', rej);
      s.setTimeout(120000, () => s.destroy(new Error('no answer in 120 s')));
    });
  }
  pump() {
    if (!this.waiting) return;
    const nl = this.buf.indexOf(10);
    if (nl >= 0) {
      const m = /^(\d{3}) (\d+)( \S+)?$/.exec(this.buf.toString('latin1', 0, nl));
      if (!m) { const w = this.waiting; this.waiting = null; w.rej(new Error(`not a CE1 head: ${JSON.stringify(this.buf.toString('latin1', 0, Math.min(nl, 80)))}`)); return; }
      const len = +m[2];
      if (this.buf.length >= nl + 1 + len) {
        const body = this.buf.toString('latin1', nl + 1, nl + 1 + len);
        this.buf = this.buf.subarray(nl + 1 + len);
        const w = this.waiting; this.waiting = null;
        w.res({ status: +m[1], body });
        return;
      }
    }
    if (this.closed) { const w = this.waiting; this.waiting = null; w.rej(new Error('the connection closed')); }
  }
  ask(line) {
    return new Promise((res, rej) => { this.waiting = { res, rej }; this.sock.write(line + '\n', 'latin1'); this.pump(); });
  }
  end() { this.sock.end(); }
}

const o = new Oracle(db);
const b = o.live.at(-1);
const s = o.snap(b.id), T = s.tables;
const stride = (n, k) => Math.max(1, Math.floor(n / k));
const sample = (n, k) => { const out = []; for (let i = 0; i < n; i += stride(n, k)) out.push(i); return out; };

// ---- the requests ----
const R = [];
R.push('PING', 'BUILDS', 'IMAGES', 'IMAGES count=500', 'IMAGES q=c4ix-s', 'IMAGES q=^c4ix-b start=1 count=2', `IMAGES build=${b.id} q=%5Ec4ix-h`);
const imgs = quick ? sample(T.images.length, 8) : T.images.map((_, i) => i);
for (const i of imgs) {
  R.push(`FILES image=${i}`, `FUNCS image=${i} count=500`, `FUNCS image=${i} sort=name count=40`, `FUNCS image=${i} sort=size count=20 start=3`);
  if (!quick) R.push(`FUNCS image=${i} q=main`, `FUNCS image=${i} q=^u sort=name`);
}
const nf = T.funcs.length;
const fids = all ? T.funcs.map((_, i) => i) : sample(nf, quick ? 200 : 2000);
const biggest = T.funcs.reduce((m, f) => (f.words > T.funcs[m].words ? f.id : m), 0);
if (!quick) fids.push(biggest);
for (const id of fids) R.push(`FUNC id=${id}`);
const texts = T.files.filter(f => f.flags & 1);
for (const f of texts.filter((_, k) => k % stride(texts.length, quick ? 10 : 60) === 0)) {
  R.push(`SOURCE file=${f.id}`);
  if (f.nlines > 600) R.push(`SOURCE file=${f.id} start=${f.nlines - 10} count=20`);
}
for (const k of sample(T.rows.length, quick ? 30 : 200)) {
  const r = T.rows[k];
  R.push(`LINE file=${r.file === 0xffffffff ? 0 : r.file} line=${r.line}`);
  R.push(`AT image=${r.image} off=${r.off + 1}`);
}
R.push(`LINE file=${T.rows[0].file} line=${T.rows[0].line} image=${T.rows[0].image}`, 'AT image=0 off=0', 'AT image=0 off=999999999');
const callers = new Map();
for (const r of T.refs) if (r.kind === 1) callers.set(r.target, (callers.get(r.target) || 0) + 1);
const mostCalled = [...callers].reduce((m, x) => (x[1] > m[1] ? x : m), [0, 0])[0];
for (const id of [...sample(nf, quick ? 30 : 200), mostCalled]) R.push(`REFS func=${id}`);
for (const k of sample(T.refs.length, quick ? 20 : 100)) {
  const r = T.refs[k];
  if (r.target !== 0xffffffff) R.push(`XREF kind=${r.kind} target=${r.target}`, `XREF kind=${r.kind} target=${r.target} start=1 count=3`);
}
R.push('SEARCH q=^main', 'SEARCH q=main kind=func count=500', 'SEARCH q=^c4ix kind=image', 'SEARCH q=printf', 'SEARCH q=%5Eu start=5 count=10',
       'SEARCH kind=global q=^e', 'SEARCH start=10000 count=500', 'SEARCH q=^', 'SEARCH q=^zzzzzz', 'SEARCH kind=file q=.h');
for (const id of sample(nf, quick ? 20 : 100)) R.push(`STATS func=${id}`);
const small = T.images.map((im, i) => [i, im.code]).sort((x, y) => x[1] - y[1]).slice(0, quick ? 1 : 3);
for (const [i] of small) R.push(`STATS image=${i}`);
const pseudo = T.files.find(f => !(f.flags & 1));
R.push('FOO', 'FUNC', `FUNC id=${nf}`, 'FUNC id=abc', 'FUNC id=1 id=2', 'IMAGES count=501', 'IMAGES bogus=1', 'FUNCS image=0 sort=xyz',
       `FUNCS image=${T.images.length}`, 'build=1', 'FUNC id=1 build=99', 'STATS', 'STATS func=1 image=1', 'SEARCH kind=thing', 'PING x=1',
       'FUNC id=99999999999', 'FUNC id=-1', 'SOURCE file=0 count=501', 'XREF kind=1', 'IMAGES q', '');
if (pseudo) R.push(`SOURCE file=${pseudo.id}`);

// ---- asked, and compared ----
const c = await Conn.open();
const per = new Map();
let n = 0, wrong = 0, bytes = 0;
const t0 = Date.now();
for (const line of R) {
  const verb = line.split(' ')[0] || '(empty)';
  const t = Date.now();
  let got;
  try { got = await c.ask(line); } catch (e) { bad(`${line}: ${e.message}`); wrong++; break; }
  const dt = Date.now() - t;
  const p = per.get(verb) || { n: 0, ms: 0, max: 0, bytes: 0 };
  p.n++; p.ms += dt; p.max = Math.max(p.max, dt); p.bytes += got.body.length; per.set(verb, p);
  bytes += got.body.length;
  n++;
  const want = o.answer(line);
  let body;
  try { body = JSON.parse(got.body); } catch (e) { bad(`${line}: not JSON: ${got.body.slice(0, 200)}`); wrong++; continue; }
  if (got.status !== want.status) {
    if (wrong++ < 10) bad(`${line}: status ${got.status} ${got.body.slice(0, 200)}; the oracle's ${want.status} ${JSON.stringify(want.body).slice(0, 200)}`);
    continue;
  }
  if (want.status !== 200) {
    if (typeof body.error !== 'string') { if (wrong++ < 10) bad(`${line}: ${got.status} without {"error"}: ${got.body.slice(0, 200)}`); }
    continue;
  }
  if (!isDeepStrictEqual(body, want.body)) {
    if (wrong++ < 10) {
      // the first place they part
      const a = JSON.stringify(body), w = JSON.stringify(want.body);
      let i = 0; while (i < a.length && a[i] === w[i]) i++;
      bad(`${line}: differs at ${i}: cedb ...${a.slice(Math.max(0, i - 80), i + 120)}\n        oracle ...${w.slice(Math.max(0, i - 80), i + 120)}`);
    }
  }
}
const secs = (Date.now() - t0) / 1000;
if (!wrong) ok(`${n} requests on one connection, every answer the oracle's (${(bytes / 1048576).toFixed(1)} MB in ${secs.toFixed(1)} s)`);
else bad(`${wrong} of ${n} answers not the oracle's`);
for (const [verb, p] of [...per].sort()) console.log(`        ${verb.padEnd(7)} ${String(p.n).padStart(5)} requests, ${(p.ms / p.n).toFixed(0).padStart(5)} ms each, slowest ${p.max} ms, ${(p.bytes / 1024).toFixed(0)} KB`);

// a request longer than 4096 bytes: 400, and its connection ended
try {
  const got = await c.ask('SEARCH q=' + 'x'.repeat(5000));
  if (got.status === 400) ok('a request longer than 4096 bytes: 400'); else bad(`a request too long: ${got.status}`);
  await new Promise(r => setTimeout(r, 500));
  if (c.closed) ok('... and its connection ended'); else bad('a request too long: the connection still open');
} catch (e) { bad(`a request too long: ${e.message}`); }
c.end();

// a second connection while a first is open: both served
try {
  const a = await Conn.open(), b2 = await Conn.open();
  const [x, y] = await Promise.all([a.ask('PING'), b2.ask('IMAGES count=1')]);
  if (x.status === 200 && y.status === 200) ok('two connections at once, both answered'); else bad(`two connections: ${x.status} ${y.status}`);
  a.end(); b2.end();
} catch (e) { bad(`two connections: ${e.message}`); }
process.exit(fail);
