// ce-dbtest.mjs - cedb's answers beside ce-oracle.mjs's (test-ce-db,
// docs/codeengine.md). It connects to a cedb serving DB, sends it its
// requests on one connection, and compares each answer with what the
// oracle works out from the same store: the same status, and for a 200 the
// same JSON value.
//
//   node tools/ce/ce-dbtest.mjs HOST PORT DB [--quick] [--label L] [--backend B]
//     CE_ALL=1   every function decoded and compared (FUNC), not 2,000
//     --backend B   the backend PING is to name (ces1; pg for cedb -b pg)
// Without a connection (test-ce-pg, where the machine has no network to
// this host): the requests written to a file, one a line, for
// "cedb -1 -" to answer there; then its answers, as -1 writes them,
// compared with the oracle's in the same order:
//   node tools/ce/ce-dbtest.mjs --requests FILE DB [--quick]
//   node tools/ce/ce-dbtest.mjs --answers FILE DB [--quick] [--label L] [--backend B]
//
// What is asked is tools/ce/ce-requests.mjs's list: each answered on one
// kept connection, then a request too long, which ends its own.

import net from 'node:net';
import fs from 'node:fs';
import { isDeepStrictEqual } from 'node:util';
import { Oracle } from './ce-oracle.mjs';
import { requests, cmpRequests } from './ce-requests.mjs';

const offline = ['--requests', '--answers'].includes(process.argv[2]) ? process.argv[2] : null;
const [host, port, db] = offline ? [null, null, process.argv[4]] : process.argv.slice(2, 5);
const file = offline ? process.argv[3] : null;
const quick = process.argv.includes('--quick');
const opt = k => process.argv.includes(k) ? process.argv[process.argv.indexOf(k) + 1] : null;
const label = opt('--label') ?? '';
const backend = opt('--backend') ?? 'ces1';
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

if (offline === '--requests') {
  if (R.some(l => l.includes('\n'))) { console.log(`  FAIL  ${label}a request with a newline in it`); process.exit(1); }
  fs.writeFileSync(file, R.join('\n') + '\n', 'latin1');
  console.log(`ce-dbtest: ${R.length} requests written to ${file}`);
  process.exit(0);
}
// the answers a file holds, as cedb -1 writes them: head, JSON, a newline
function* recorded(buf) {
  let at = 0;
  while (at < buf.length) {
    const nl = buf.indexOf(10, at);
    const m = nl < 0 ? null : /^(\d{3}) (\d+)$/.exec(buf.toString('latin1', at, nl));
    if (!m) throw new Error(`not a CE1 head at byte ${at}: ${JSON.stringify(buf.toString('latin1', at, at + 80))}`);
    const len = +m[2];
    yield { status: +m[1], body: buf.toString('latin1', nl + 1, nl + 1 + len) };
    at = nl + 1 + len + 1;
  }
}
const ans = offline ? recorded(fs.readFileSync(file)) : null;

// ---- asked, and compared ----
const c = offline ? null : await Conn.open();
const per = new Map();
let n = 0, wrong = 0, bytes = 0;
const t0 = Date.now();
for (const line of R) {
  const verb = line.split(' ')[0] || '(empty)';
  const t = Date.now();
  let got;
  try {
    if (offline) { const x = ans.next(); if (x.done) throw new Error('no answer for it in the file'); got = x.value; }
    else got = await c.ask(line);
  } catch (e) { bad(`${line}: ${e.message}`); wrong++; break; }
  const dt = Date.now() - t;
  const p = per.get(verb) || { n: 0, ms: 0, max: 0, bytes: 0 };
  p.n++; p.ms += dt; p.max = Math.max(p.max, dt); p.bytes += got.body.length; per.set(verb, p);
  bytes += got.body.length;
  n++;
  const want = o.answer(line);
  // the backend PING names is the one asked of
  if (verb === 'PING' && want.status === 200) want.body = { ...want.body, backend };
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
if (offline) {
  if (!ans.next().done) bad(`${file}: more answers than requests`);
  if (!wrong) ok(`${n} answers (cedb -1 -), every one the oracle's (${(bytes / 1048576).toFixed(1)} MB)`);
  else bad(`${wrong} of ${n} answers not the oracle's`);
  for (const [verb, p] of [...per].sort()) console.log(`        ${verb.padEnd(7)} ${String(p.n).padStart(5)} requests, ${(p.bytes / 1024).toFixed(0)} KB`);
  process.exit(fail);
}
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
