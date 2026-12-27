// ce-remote-check.mjs - a running code engine checked from this host
// (docs/codeengine.md, "Deploying"): the page and every endpoint of the
// quick list asked at its address, each answer the one ce-oracle.mjs gives
// from the store the deployment was given.
//
//   node tools/ce/ce-remote-check.mjs [http://]HOST[:PORT] STORE [options]
//
// STORE  the store's folder (its MANIFEST and snap/), or a tar of one (the
//        recipe's ce-store.tar), unpacked under --work and removed after.
//        A build tree is imported first: tools/ce/ce-import.mjs.
// What is asked, through the deployment's httpd:
//   /api/ping       a 200, cedb 1, the store's newest build
//   /api/builds     the store's, each build's commit and time (never sampled)
//   /ce/ and its files, each the bytes of --www's (not with --no-www)
//   the quick list  test-c4pc-ce's requests (ce-apitest.mjs http), every
//                   build's, each answer the oracle's: status, JSON type
//                   and value
// Options:
//   --build N     that build's list only     --every K   every Kth request
//   --www DIR     the page's files (src/c4ix/ce/www)     --no-www
//   --timeout S   a request's longest wait (30)          --label L
//   --work DIR    where a tar is unpacked (the system's temporary folder)
// Prints ok/FAIL lines; exit 0 if all passed, 1 if not, 2 for a bad call.

import http from 'node:http';
import { spawnSync } from 'node:child_process';
import { existsSync, statSync, readFileSync, readdirSync, mkdtempSync, rmSync } from 'node:fs';
import { join, dirname } from 'node:path';
import { tmpdir } from 'node:os';
import { fileURLToPath } from 'node:url';
import { storeRequests, judge } from './ce-apitest.mjs';
import { Oracle } from './ce-oracle.mjs';

const TOP = join(dirname(fileURLToPath(import.meta.url)), '..', '..');
const argv = process.argv.slice(2);
const flag = name => { const i = argv.indexOf(name); if (i < 0) return false; argv.splice(i, 1); return true; };
const opt = (name, d) => { const i = argv.indexOf(name); if (i < 0) return d; const v = argv[i + 1]; argv.splice(i, 2); return v; };
const noWww = flag('--no-www');
const www = opt('--www', join(TOP, 'src', 'c4ix', 'ce', 'www')), work = opt('--work', tmpdir());
const label = opt('--label', ''), every = +opt('--every', '1'), timeout = +opt('--timeout', '30') * 1000;
const only = opt('--build', null);
const usage = () => { console.error('usage: ce-remote-check.mjs [http://]HOST[:PORT] STORE [--build N] [--every K] [--www DIR | --no-www] [--timeout S] [--work DIR] [--label L]'); process.exit(2); };
if (argv.length !== 2 || !(every >= 1) || !(timeout > 0) || (only !== null && !/^\d+$/.test(only))) usage();
const m = /^(?:http:\/\/)?([^/:]+)(?::(\d+))?\/?$/.exec(argv[0]);
if (!m) usage();
const host = m[1], port = +(m[2] || 80), where = `http://${host}:${port}`;

let fail = 0;
const ok = s => console.log(`  ok    ${label}${s}`);
const bad = s => { fail = 1; console.log(`  FAIL  ${label}${s}`); };
const secs = t => `${((Date.now() - t) / 1000).toFixed(1)} s`;
const json = s => { try { return JSON.parse(s); } catch { return undefined; } };

// the store: a folder as it is, a tar unpacked
let db = argv[1], tmp = null;
if (!existsSync(db)) { console.error(`ce-remote-check: no ${db}`); process.exit(2); }
if (!statSync(db).isDirectory()) {
  tmp = mkdtempSync(join(work, 'ce-remote-'));
  const t = spawnSync('tar', ['-xf', db, '-C', tmp], { stdio: ['ignore', 'ignore', 'pipe'] });
  if (t.status !== 0) { rmSync(tmp, { recursive: true, force: true }); console.error(`ce-remote-check: ${db}: not a tar: ${t.stderr}`); process.exit(2); }
  db = tmp;
  if (!existsSync(join(db, 'MANIFEST'))) {
    const sub = readdirSync(db).map(n => join(db, n)).filter(p => existsSync(join(p, 'MANIFEST')));
    if (sub.length === 1) db = sub[0];
  }
}
const done = code => { if (tmp) rmSync(tmp, { recursive: true, force: true }); process.exit(code); };
if (!existsSync(join(db, 'MANIFEST'))) { console.error(`ce-remote-check: ${argv[1]}: no MANIFEST, not a store`); done(2); }
const o = new Oracle(db);
if (!o.live.length) { console.error(`ce-remote-check: ${argv[1]}: a store with no builds`); done(2); }
const newest = Math.max(...o.live.map(b => b.id));

// one kept connection, as the page's browser would have
const agent = new http.Agent({ keepAlive: true, maxSockets: 1 });
let conns = 0;
const get = path => new Promise(res => {
  const t0 = Date.now();
  const r = http.get({ host, port, path, agent, timeout }, resp => {
    const b = [];
    resp.on('data', d => b.push(d));
    resp.on('end', () => res({ status: resp.statusCode, type: resp.headers['content-type'], raw: Buffer.concat(b), ms: Date.now() - t0 }));
    resp.on('error', e => res({ status: 0, raw: Buffer.from(e.message), ms: Date.now() - t0 }));
  });
  r.on('socket', so => { if (!so.counted) { so.counted = true; conns++; } });
  r.on('timeout', () => r.destroy(new Error(`no answer in ${timeout / 1000} s`)));
  r.on('error', e => res({ status: 0, raw: Buffer.from(e.message), ms: Date.now() - t0 }));
}).then(g => ({ ...g, body: g.raw.toString('latin1') }));

console.log(`ce-remote-check: ${where}, the store ${argv[1]} (build${o.live.length > 1 ? 's' : ''} ${o.live.map(b => b.id).join(', ')})`);
const t0 = Date.now();

// 1. there at all, and the store's
const p = await get('/api/ping');
const pb = json(p.body);
if (p.status === 0) { bad(`/api/ping: nothing answers at ${where}: ${p.body}`); agent.destroy(); done(1); }
if (p.status === 200 && pb && pb.cedb === 1 && pb.build === newest) ok(`/api/ping: cedb ${pb.cedb}, backend ${pb.backend}, build ${pb.build}, the store's newest (${p.ms} ms)`);
else bad(`/api/ping: wanted a 200 with cedb 1 and build ${newest}; got ${p.status} ${p.body.slice(0, 160)}`);
// the builds, each with its commit and time: this store's, not another's
const bl = await get('/api/builds');
const bwhy = judge(o, { line: 'BUILDS' }, bl, true);
if (!bwhy) ok(`/api/builds: the store's ${o.live.length} (${json(bl.body).builds.map(b => `${b.id} ${(b.rev || '?').slice(0, 8)}`).join(', ')})`);
else bad(`/api/builds: ${bwhy}: ${bl.body.slice(0, 160)}`);

// 2. the page
if (noWww) console.log('  ---   the page not asked (--no-www)');
else if (!existsSync(www)) console.log(`  ---   the page not asked: no ${www}`);
else {
  const files = readdirSync(www).filter(n => statSync(join(www, n)).isFile()).sort();
  let wrong = 0, bytes = 0;
  for (const n of ['', ...files]) {
    const g = await get(`/ce/${n}`);
    const want = readFileSync(join(www, n || 'index.html'));
    bytes += g.raw.length;
    if (g.status !== 200) { wrong++; bad(`/ce/${n}: ${g.status} ${g.body.slice(0, 120)}`); }
    else if (!g.raw.equals(want)) { wrong++; bad(`/ce/${n}: ${g.raw.length} bytes, not ${join(www, n || 'index.html')}'s ${want.length}`); }
  }
  if (!wrong) ok(`the page: /ce/ and ${files.length} files (${files.join(' ')}), each ${www}'s bytes (${(bytes / 1024).toFixed(0)} KB)`);
}

// 3. every build's quick list
const builds = only !== null ? [+only] : o.live.map(b => b.id).sort((x, y) => x - y);
let slow = { ms: -1 };
for (const b of builds) {
  if (!o.live.find(x => x.id === b)) { bad(`build ${b}: not in the store`); continue; }
  const t = Date.now();
  // an oracle of its own for each build: what one has read and decoded is
  // let go before the next (four builds of a whole disk filled node's heap)
  const ob = new Oracle(db);
  const { list } = await storeRequests(db, b === newest && only === null ? null : b, ob);
  const some = list.filter((_, i) => i % every === 0);
  let wrong = 0, bytes = 0;
  for (const x of some) {
    const g = await get(x.req.slice(4));
    bytes += g.raw.length;
    if (g.ms > slow.ms) slow = { ms: g.ms, req: x.req.slice(4) };
    const why = g.status === 0 ? g.body : judge(ob, x, g, true);
    if (why && wrong++ < 10) bad(`${x.req.slice(4)}: ${why}: ${g.body.slice(0, 160)}`);
  }
  if (wrong > 10) bad(`build ${b}: ${wrong - 10} more not the oracle's`);
  if (!wrong) ok(`build ${b}: ${some.length} requests${every > 1 ? ` (every ${every}th)` : ''}, every answer the oracle's (${(bytes / 1048576).toFixed(1)} MB in ${secs(t)})`);
}
agent.destroy();
if (slow.ms >= 0) console.log(`  ---   the slowest: ${slow.req}, ${slow.ms} ms; ${conns} connection${conns === 1 ? '' : 's'} in all`);
console.log(`ce-remote-check: ${fail ? 'FAILED' : 'OK'} (${where}, ${secs(t0)})`);
done(fail);
