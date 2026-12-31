// ce-bench.mjs - cedb from CES1 against cedb from PostgreSQL, on the same
// builds (plan-cepg P5, docs/codeengine.md "PostgreSQL"). Both cedbs serve
// the same store's builds: one from the store (-b ces1), one from what
// `cedb load` put in PostgreSQL (-b pg). DB is a copy of that store here, for
// the oracle: every answer of both is checked against it.
//
//   node tools/ce/ce-bench.mjs DB --ces1 HOST:PORT --pg HOST:PORT [OPTIONS]
//     --quick            ce-requests.mjs's quick list (and cmpRequests'), not the whole
//     --rounds R         the list asked R times (3): the first is "cold", the rest "warm"
//     --clients N,...    then N clients at once on each backend in turn (1,2,4), each
//                        asking the whole list, for throughput and latency under load
//   --ces1 and --pg may each name several cedbs (HOST:PORT,HOST:PORT): the rounds
//   ask the first, and the clients are spread over all of them. One cedb answers
//   one request at a time over one PostgreSQL connection (one backend), so
//   several cedbs are what lets PostgreSQL use more than one processor.
//     --only ces1|pg     one backend only
//     --label L          what this run is (the machine's shape: "db, 1 CPU")
//     --json FILE        everything measured, for --compare
//     --md FILE          the report (also printed)
//   node tools/ce/ce-bench.mjs --compare A.json B.json [--md FILE]
//                      two runs side by side (1 CPU against 2): medians, p95s, throughput
//
// Where the oracle cannot answer (an image older than libjs/c4r.js reads),
// the backends' answers are compared with each other instead, byte for
// byte: CES1's first one is the reference, which PostgreSQL's must equal.
//
// The latency rounds ask each request of both backends in turn, which first
// changing request by request, so that both see the same machine; each is
// timed from its line sent to its answer read whole. A backend's answers are
// never compared with the other's, only with the oracle's. Wall-clock
// (UTC) start and end of each phase are kept, so that samples taken in the
// machine (ps, free, top) can be laid beside them.

import fs from 'node:fs';
import { isDeepStrictEqual } from 'node:util';
import { Conn } from './ce1.mjs';
import { Oracle } from './ce-oracle.mjs';
import { requests, cmpRequests } from './ce-requests.mjs';

const argv = process.argv.slice(2);
const opt = (k, d = null) => argv.includes(k) ? argv[argv.indexOf(k) + 1] : d;
const md = [];
const say = (s = '') => { md.push(s); console.log(s); };
const verbOf = line => line.split(' ')[0] || '(empty)';
const pct = (xs, p) => { if (!xs.length) return null; const s = [...xs].sort((a, b) => a - b); return s[Math.min(s.length - 1, Math.ceil(p / 100 * s.length) - 1)]; };
const f1 = v => v == null ? '-' : v < 10 ? v.toFixed(2) : v < 100 ? v.toFixed(1) : v.toFixed(0);
const ratio = (a, b) => a == null || b == null || !a ? '-' : (b / a).toFixed(2);

if (argv[0] === '--compare') {
  const [A, B] = [argv[1], argv[2]].map(f => JSON.parse(fs.readFileSync(f, 'utf8')));
  say(`# ce-bench: ${A.label} against ${B.label}`);
  say();
  say(`Medians and p95s of the warm rounds, ms; B/A is B's median over A's.`);
  say();
  for (const be of ['ces1', 'pg']) {
    if (!A.latency[be] || !B.latency[be]) continue;
    say(`## ${be}`);
    say();
    say(`| request | n | ${A.label} median | p95 | ${B.label} median | p95 | B/A |`);
    say('|---|---:|---:|---:|---:|---:|---:|');
    for (const v of Object.keys(A.latency[be].warm)) {
      const a = A.latency[be].warm[v], b = B.latency[be].warm[v];
      if (!b) continue;
      say(`| ${v} | ${a.n} | ${f1(a.median)} | ${f1(a.p95)} | ${f1(b.median)} | ${f1(b.p95)} | ${ratio(a.median, b.median)} |`);
    }
    say(`| all, a round's time (s) | | ${f1(A.latency[be].roundSecs)} | | ${f1(B.latency[be].roundSecs)} | | ${ratio(A.latency[be].roundSecs, B.latency[be].roundSecs)} |`);
    say();
  }
  say('## Clients at once');
  say();
  say(`| backend | clients | ${A.label} req/s | median | p95 | ${B.label} req/s | median | p95 | B/A req/s |`);
  say('|---|---:|---:|---:|---:|---:|---:|---:|---:|');
  for (const a of A.clients) {
    const b = B.clients.find(x => x.backend === a.backend && x.clients === a.clients);
    if (b) say(`| ${a.backend} | ${a.clients} | ${f1(a.rps)} | ${f1(a.median)} | ${f1(a.p95)} | ${f1(b.rps)} | ${f1(b.median)} | ${f1(b.p95)} | ${ratio(a.rps, b.rps)} |`);
  }
  if (opt('--md')) fs.writeFileSync(opt('--md'), md.join('\n') + '\n');
  process.exit(0);
}

const db = argv[0];
const quick = argv.includes('--quick');
const rounds = +(opt('--rounds', '3'));
const clients = (opt('--clients', '1,2,4') || '').split(',').filter(Boolean).map(Number);
const only = opt('--only');
const label = opt('--label', 'this run');
const ends = {};
for (const be of ['ces1', 'pg']) {
  const a = opt('--' + be);
  if (a && (!only || only === be)) ends[be] = a.split(',').map(x => { const [h, p] = x.split(':'); return { host: h, port: +p }; });
}
if (!db || !Object.keys(ends).length || !(rounds >= 1)) {
  console.error('usage: ce-bench.mjs DB --ces1 HOST:PORT --pg HOST:PORT [--quick] [--rounds R] [--clients N,...] [--only ces1|pg] [--label L] [--json FILE] [--md FILE]');
  process.exit(2);
}
const bes = Object.keys(ends);

const o = new Oracle(db);
const R = [...requests(o, { quick, all: false }), ...cmpRequests(o, { quick })];
// the oracle's answers, worked out once
const wants = new Map();
const want = (line, be) => {
  if (!wants.has(line)) { let w = null; try { w = o.answer(line); } catch (e) { w = null; } wants.set(line, w); }
  const w = wants.get(line);
  return w && verbOf(line) === 'PING' && w.status === 200 ? { ...w, body: { ...w.body, backend: be } } : w;
};
// where the oracle cannot answer: CES1's first answer, which every other must equal
const refs = new Map();
const checked = { oracle: 0, between: 0 };
const right = (line, be, got) => {
  const w = want(line, be);
  if (!w) {
    checked.between++;
    if (!refs.has(line)) { if (be !== 'ces1' && bes.includes('ces1')) return null; refs.set(line, got); return true; }
    const r = refs.get(line);
    return got.status === r.status && got.body === r.body;
  }
  checked.oracle++;
  if (got.status !== w.status) return false;
  if (w.status !== 200) return true;
  try { return isDeepStrictEqual(JSON.parse(got.body), w.body); } catch { return false; }
};
const now = () => Number(process.hrtime.bigint()) / 1e6;
const utc = () => new Date().toISOString();

const out = { label, db, quick, rounds, requests: R.length, started: utc(), phases: [], latency: {}, clients: [], wrong: {} };
for (const be of bes) out.wrong[be] = [];
say(`# ce-bench: ${label}`);
say();
say(`${R.length} requests (${quick ? 'the quick list' : 'the whole list'}), ${rounds} round${rounds > 1 ? 's' : ''}; ${bes.map(b => `${b} at ${ends[b].map(e => `${e.host}:${e.port}`).join(' and ')}`).join(', ')}; the store ${db}. Started ${out.started}.`);
say();

// ---- the latency rounds ----
const conns = {};
for (const be of bes) conns[be] = await Conn.open(ends[be][0].host, ends[be][0].port, 600000);
const times = {};                                   // be -> round -> verb -> [ms]
for (const be of bes) times[be] = [];
const roundMs = {};
for (const be of bes) roundMs[be] = [];
for (let r = 0; r < rounds; r++) {
  const ph = { phase: `round ${r + 1}`, start: utc() };
  for (const be of bes) { times[be][r] = {}; roundMs[be][r] = 0; }
  for (let i = 0; i < R.length; i++) {
    const line = R[i];
    const order = (i + r) % 2 ? [...bes].reverse() : bes;
    const gots = {};
    for (const be of order) {
      const t = now();
      let got;
      try { got = await conns[be].ask(line); } catch (e) { console.error(`${be}: ${line}: ${e.message}`); process.exit(1); }
      const ms = now() - t;
      const v = verbOf(line);
      (times[be][r][v] ||= []).push(ms);
      roundMs[be][r] += ms;
      gots[be] = got;
    }
    // CES1's first, so that it is the reference where there is no oracle
    for (const be of [...bes].sort((a, b) => (a === 'ces1' ? -1 : b === 'ces1' ? 1 : 0))) {
      if (!right(line, be, gots[be]) && out.wrong[be].length < 50) out.wrong[be].push(`round ${r + 1}: ${line}: ${gots[be].status} ${gots[be].body.slice(0, 160)}`);
    }
  }
  ph.end = utc();
  out.phases.push(ph);
  console.error(`ce-bench: round ${r + 1} done (${bes.map(b => `${b} ${(roundMs[b][r] / 1000).toFixed(1)} s`).join(', ')})`);
}
for (const be of bes) conns[be].end();

const stats = xs => ({ n: xs.length, median: pct(xs, 50), p95: pct(xs, 95), max: xs.length ? Math.max(...xs) : null, sum: xs.reduce((a, b) => a + b, 0) });
for (const be of bes) {
  const cold = {}, warm = {};
  for (const [v, xs] of Object.entries(times[be][0])) cold[v] = stats(xs);
  const verbs = Object.keys(times[be][0]);
  for (const v of verbs) {
    const xs = [];
    for (let r = rounds > 1 ? 1 : 0; r < rounds; r++) xs.push(...(times[be][r][v] || []));
    warm[v] = stats(xs);
  }
  const warmRounds = rounds > 1 ? roundMs[be].slice(1) : roundMs[be];
  out.latency[be] = { cold, warm, coldSecs: roundMs[be][0] / 1000, roundSecs: warmRounds.reduce((a, b) => a + b, 0) / warmRounds.length / 1000 };
}

out.checked = { ...checked, noOracle: [...wants.values()].filter(w => !w).length };
say(`Checked: ${checked.oracle} answers against the oracle; ${checked.between} (${out.checked.noOracle} requests the oracle cannot answer: an image older than libjs/c4r.js reads) between the backends, CES1's the reference.`);
for (const be of bes) {
  const n = out.wrong[be].length;
  say(n ? `**${be}: ${n}${n === 50 ? '+' : ''} answers not the oracle's**, the first: ${out.wrong[be].slice(0, 3).join('; ')}` : `${be}: every answer the oracle's (${R.length * rounds} of them).`);
}
say();
say(`## Each request kind, warm (${rounds > 1 ? `rounds 2-${rounds}` : 'the one round'}), ms`);
say();
const both = bes.length === 2;
say(`| request | n | ${bes.map(b => `${b} median | p95 | slowest`).join(' | ')}${both ? ' | pg/ces1 |' : ' |'}`);
say(`|---|---:|${bes.map(() => '---:|---:|---:').join('|')}${both ? '|---:|' : '|'}`);
for (const v of Object.keys(out.latency[bes[0]].warm).sort()) {
  const cells = bes.map(b => { const s = out.latency[b].warm[v]; return `${f1(s.median)} | ${f1(s.p95)} | ${f1(s.max)}`; });
  say(`| ${v} | ${out.latency[bes[0]].warm[v].n} | ${cells.join(' | ')}${both ? ` | ${ratio(out.latency.ces1.warm[v].median, out.latency.pg.warm[v].median)} |` : ' |'}`);
}
say(`| **a round, s** | ${R.length} | ${bes.map(b => [f1(out.latency[b].roundSecs), '', ''].join(' | ')).join(' | ')}${both ? ` | ${ratio(out.latency.ces1.roundSecs, out.latency.pg.roundSecs)} |` : ' |'}`);
say();
say(`Cold (round 1, caches as the run found them): ${bes.map(b => `${b} ${f1(out.latency[b].coldSecs)} s`).join(', ')}.`);
say();

// ---- clients at once ----
if (clients.length) {
  say('## Clients at once (each the whole list, in its own order), per backend in turn');
  say();
  say('| backend | cedbs | clients | requests | wall s | req/s | median ms | p95 ms | wrong |');
  say('|---|---:|---:|---:|---:|---:|---:|---:|---:|');
  for (const be of bes) {
    for (const n of clients) {
      const cs = [];
      const ne = Math.min(n, ends[be].length);
      for (let k = 0; k < n; k++) { const e = ends[be][k % ends[be].length]; cs.push(await Conn.open(e.host, e.port, 600000)); }
      const ph = { phase: `${be} ${n} client${n > 1 ? 's' : ''}`, start: utc() };
      const lat = [];
      let wrong = 0;
      const t0 = now();
      await Promise.all(cs.map(async (c, k) => {
        // each client its own rotation of the list, so they are not in step
        const off = Math.floor(k * R.length / n);
        for (let i = 0; i < R.length; i++) {
          const line = R[(i + off) % R.length];
          const t = now();
          const got = await c.ask(line);
          lat.push(now() - t);
          if (right(line, be, got) === false) wrong++;
        }
      }));
      const wall = (now() - t0) / 1000;
      ph.end = utc();
      out.phases.push(ph);
      for (const c of cs) c.end();
      const r = { backend: be, cedbs: ne, clients: n, requests: lat.length, wall, rps: lat.length / wall, median: pct(lat, 50), p95: pct(lat, 95), wrong };
      out.clients.push(r);
      say(`| ${be} | ${ne} | ${n} | ${r.requests} | ${f1(wall)} | ${f1(r.rps)} | ${f1(r.median)} | ${f1(r.p95)} | ${wrong} |`);
      console.error(`ce-bench: ${be}, ${n} client${n > 1 ? 's' : ''}: ${f1(r.rps)} req/s`);
    }
  }
  say();
}
out.ended = utc();
say('Phases (UTC):');
for (const p of out.phases) say(`- ${p.phase}: ${p.start} to ${p.end}`);
if (opt('--json')) fs.writeFileSync(opt('--json'), JSON.stringify(out, null, 1) + '\n');
if (opt('--md')) fs.writeFileSync(opt('--md'), md.join('\n') + '\n');
process.exit(Object.values(out.wrong).some(w => w.length) || out.clients.some(c => c.wrong) ? 1 : 0);
