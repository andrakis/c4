// ce-dbtest.mjs - cedb's answers beside ce-oracle.mjs's (test-ce-db,
// docs/codeengine.md). It connects to a cedb serving DB, sends it its
// requests on one connection, and compares each answer with what the
// oracle works out from the same store: the same status, and for a 200 the
// same JSON value.
//
//   node tools/ce/ce-dbtest.mjs HOST PORT DB [--quick] [--label L]
//     CE_ALL=1   every function decoded and compared (FUNC), not 2,000
//
// What is asked is tools/ce/ce-requests.mjs's list: each answered on one
// kept connection, then a request too long, which ends its own.

import net from 'node:net';
import { isDeepStrictEqual } from 'node:util';
import { Oracle } from './ce-oracle.mjs';
import { requests, cmpRequests } from './ce-requests.mjs';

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

// ---- the requests (ce-requests.mjs) ----
const R = [...requests(o, { quick, all }), ...cmpRequests(o, { quick })];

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
