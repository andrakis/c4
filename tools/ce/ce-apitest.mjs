// ce-apitest.mjs - ceapi (src/c4ix/ce/api.lisp) run by the native c4sp, and
// its answers checked (docs/codeengine.md, M1.4).
//
//   node tools/ce/ce-apitest.mjs cases FILE
//       test-ce-lisp: each case of FILE (tools/ce/api-cases.txt) through
//       ceapi to fake-cedb --echo: the request ceapi made of cedb, or the
//       status it answered itself. Then with nothing at CEDB: 502.
//   node tools/ce/ce-apitest.mjs write DIR DB
//       test-ce-db: the requests for the store DB, as httpd passes them on,
//       into DIR: api-req.txt (ce-requests.mjs's quick list as endpoints,
//       and a few of ceapi's own), and for timing api-funcs.req (a list of
//       the image with the most functions), api-func.req (the largest
//       function) and api-none.req (nothing).
//   node tools/ce/ce-apitest.mjs run HOST:PORT DB OUT
//       test-ce-db: api-req.txt's requests through ceapi to the cedb at
//       HOST:PORT, each answer compared with ce-oracle.mjs's: the same
//       status, and for a 200 the same JSON value. ceapi's output is
//       written to OUT whole, for the machine's own run to match.
//   node tools/ce/ce-apitest.mjs http HOST:PORT DB
//       test-codeengine: the same requests through httpd at HOST:PORT
//       (/api/, ceapi as its pipe child, cedb), one kept connection, each
//       answer the oracle's. --every K: every Kth request only.
//       --pings N: N requests of /api/ping instead, each a 200.
//       --build N: build N's requests (by default the newest's).
//   --c4sp BIN (./c4sp)  --api FILE (src/c4ix/ce/api.lisp)  --label L
//
// Imported (ce-remote-check.mjs), it runs none of these: storeRequests,
// judge, endpoint and ENDPOINTS are what it gives.

import { spawn } from 'node:child_process';
import { readFileSync, writeFileSync, mkdirSync } from 'node:fs';
import { isDeepStrictEqual } from 'node:util';
import { join, resolve } from 'node:path';
import { pathToFileURL } from 'node:url';

const main = !!process.argv[1] && import.meta.url === pathToFileURL(resolve(process.argv[1])).href;
const argv = main ? process.argv.slice(2) : [];
const opt = (name, d) => { const i = argv.indexOf(name); if (i < 0) return d; const v = argv[i + 1]; argv.splice(i, 2); return v; };
const c4sp = opt('--c4sp', './c4sp'), api = opt('--api', 'src/c4ix/ce/api.lisp'), label = opt('--label', '');
const every = +opt('--every', '1'), pings = +opt('--pings', '0'), build = opt('--build', null);
const [mode, ...rest] = argv;
let fail = 0;
const ok = m => console.log(`  ok    ${label}${m}`);
const bad = m => { fail = 1; console.log(`  FAIL  ${label}${m}`); };

export const ENDPOINTS = ['ping', 'builds', 'images', 'files', 'funcs', 'func', 'source', 'line', 'at', 'refs', 'xref', 'search', 'stats',
                          'match', 'cmp', 'ops'];

// ceapi run once over these requests: its answers, [{status, body}], and its whole output
function ceapi(reqs, cedb) {
  return new Promise((res, rej) => {
    const p = spawn(c4sp, [api], { env: { ...process.env, CEDB: cedb }, stdio: ['pipe', 'pipe', 'inherit'] });
    const out = [];
    p.stdout.on('data', d => out.push(d));
    const t = setTimeout(() => p.kill(), 900000);
    p.on('error', rej);
    p.on('close', code => {
      clearTimeout(t);
      const all = Buffer.concat(out), got = [];
      let at = 0;
      while (at < all.length) {
        const nl = all.indexOf(10, at);
        const m = nl < 0 ? null : /^(\d{3}) (\d+)$/.exec(all.toString('latin1', at, nl));
        if (!m || nl + 1 + +m[2] > all.length) { got.push({ status: 0, body: `not an answer: ${JSON.stringify(all.toString('latin1', at, at + 80))}` }); break; }
        got.push({ status: +m[1], body: all.toString('latin1', nl + 1, nl + 1 + +m[2]) });
        at = nl + 1 + +m[2];
      }
      res({ code, got, all });
    });
    p.stdin.on('error', () => {});
    p.stdin.end(Buffer.from(reqs.map(r => r + '\n').join(''), 'latin1'));
  });
}

const json = s => { try { return JSON.parse(s); } catch { return undefined; } };

// a CE1 request as the endpoint httpd would pass on, or null if it has none
export function endpoint(line) {
  const [verb, ...args] = line.split(' ');
  if (!/^[A-Z]+$/.test(verb) || !ENDPOINTS.includes(verb.toLowerCase())) return null;
  return `GET /api/${verb.toLowerCase()}${args.length ? '?' + args.join('&') : ''}`;
}

// the store's requests: [{req, line}], line the CE1 request ceapi should
// make; build B's (null: the newest's), of the oracle O if given
export async function storeRequests(db, build = null, o = null) {
  const { Oracle } = await import('./ce-oracle.mjs');
  const { requests, cmpRequests, biggest } = await import('./ce-requests.mjs');
  o = o || new Oracle(db);
  const list = [];
  // and, of the newest's list, a store's compare requests (plan-cegcc; none in a store with no set)
  const cmp = build === null ? cmpRequests(o, { quick: true }) : [];
  for (const line of [...requests(o, { quick: true, build: build === null ? null : +build }), ...cmp]) { const req = endpoint(line); if (req) list.push({ req, line }); }
  const bq = build === null ? '' : `&build=${build}`, bl = build === null ? '' : ` build=${build}`;
  list.push({ req: `GET /api/search?q=c4ix+h${bq}`, line: `SEARCH q=c4ix%20h${bl}` },
            { req: `GET /api/funcs?image=0&&q=ma&count=3&${bq}`, line: `FUNCS image=0 q=ma count=3${bl}` });
  return { o, list, big: biggest(o) };
}

// why the answer G ({status, body, type}) to X is not the oracle O's, or
// null; type: a 200's Content-Type must be JSON too (through httpd)
export function judge(o, x, g, type = false) {
  const want = o.answer(x.line);
  const b = json(g.body);
  if (g.status !== want.status) return `status ${g.status}, the oracle's ${want.status} ${JSON.stringify(want.body).slice(0, 120)}`;
  if (b === undefined) return 'not JSON';
  if (type && !/^application\/json/.test(g.type || '')) return `type ${g.type}`;
  if (want.status !== 200 ? typeof b.error !== 'string' : !isDeepStrictEqual(b, want.body)) return 'not the oracle\'s';
  return null;
}

if (!main) {
  // imported: nothing run
} else if (mode === 'cases') {
  const { start } = await import('./fake-cedb.mjs');
  const fake = await start('echo');
  const cases = [];
  for (const raw of readFileSync(rest[0], 'latin1').split('\n')) {
    if (!raw || raw[0] === '#') continue;
    const tab = raw.indexOf('\t');
    const unx = s => s.replace(/\\x([0-9a-fA-F]{2})/g, (_, h) => String.fromCharCode(parseInt(h, 16)));
    const req = raw.slice(0, tab) === '(empty)' ? '' : unx(raw.slice(0, tab));
    const want = unx(raw.slice(tab + 1));
    cases.push({ req, want });
  }
  const { code, got } = await ceapi(cases.map(c => c.req), `127.0.0.1:${fake.port}`);
  let wrong = 0;
  cases.forEach((c, i) => {
    const g = got[i] || { status: 0, body: 'no answer' };
    const b = json(g.body);
    let why = null;
    if (c.want[0] === '>') {
      const line = c.want.slice(2);
      if (g.status !== 200 || !b || b.got !== line) why = `wanted cedb asked ${JSON.stringify(line)}`;
    } else {
      const st = +c.want.slice(2);
      if (g.status !== st) why = `wanted ${st}`;
      else if (st === 200 && !(b && Array.isArray(b.endpoints) && isDeepStrictEqual(b.endpoints, ENDPOINTS))) why = 'wanted the endpoints';
      else if (st !== 200 && !(b && typeof b.error === 'string')) why = 'wanted {"error"}';
    }
    if (why && wrong++ < 10) bad(`${JSON.stringify(c.req)}: ${why}; got ${g.status} ${g.body.slice(0, 160)}`);
  });
  if (got.length !== cases.length && wrong++ < 10) bad(`${cases.length} requests, ${got.length} answers`);
  if (code !== 0) bad(`ceapi ended with ${code}`);
  if (!wrong && code === 0) ok(`ceapi's routes: ${cases.length} requests to fake-cedb --echo, each as tools/ce/api-cases.txt says`);
  fake.close();
  // nothing there
  const none = await ceapi(['GET /api/ping', 'GET /api/funcs?image=1'], '127.0.0.1:1');
  if (none.got.length === 2 && none.got.every(g => g.status === 502 && typeof json(g.body)?.error === 'string')) ok('cedb not answering: 502, and the next request 502 too');
  else bad(`cedb not answering: ${JSON.stringify(none.got).slice(0, 200)}`);
} else if (mode === 'write') {
  const [dir, db] = rest;
  const { list, big } = await storeRequests(db, build === null ? null : +build);
  mkdirSync(dir, { recursive: true });
  writeFileSync(join(dir, 'api-req.txt'), list.map(x => x.req + '\n').join(''), 'latin1');
  writeFileSync(join(dir, 'api-funcs.req'), `GET /api/funcs?image=${big.image}&count=50\n`.repeat(20));
  writeFileSync(join(dir, 'api-func.req'), `GET /api/func?id=${big.func}\n`.repeat(10));
  writeFileSync(join(dir, 'api-none.req'), '');
  console.log(`ce-apitest: ${list.length} requests; image ${big.image} has the most functions, function ${big.func} is the largest`);
} else if (mode === 'run') {
  const [cedb, db, out] = rest;
  const { o, list } = await storeRequests(db, build === null ? null : +build);
  const t0 = Date.now();
  const { code, got, all } = await ceapi(list.map(x => x.req), cedb);
  writeFileSync(out, all);
  let wrong = 0;
  list.forEach((x, i) => {
    const g = got[i] || { status: 0, body: 'no answer' };
    const why = judge(o, x, g);
    if (why && wrong++ < 10) bad(`${x.req}: ${why}: ${g.body.slice(0, 160)}`);
  });
  if (got.length !== list.length) bad(`${list.length} requests, ${got.length} answers`);
  if (code !== 0) bad(`ceapi ended with ${code}`);
  if (!wrong && got.length === list.length && code === 0)
    ok(`ceapi (native c4sp) to cedb: ${list.length} requests, every answer the oracle's (${(all.length / 1048576).toFixed(1)} MB in ${((Date.now() - t0) / 1000).toFixed(1)} s)`);
} else if (mode === 'http') {
  const [hp, db] = rest;
  const http = await import('node:http');
  const [host, port] = hp.split(':');
  const agent = new http.Agent({ keepAlive: true, maxSockets: 1 });
  let conns = 0;
  const get = path => new Promise((res, rej) => {
    const r = http.get({ host, port: +port, path, agent, timeout: 120000 }, resp => {
      const b = [];
      resp.on('data', d => b.push(d));
      resp.on('end', () => res({ status: resp.statusCode, type: resp.headers['content-type'], body: Buffer.concat(b).toString('latin1') }));
    });
    r.on('socket', so => { if (!so.counted) { so.counted = true; conns++; } });
    r.on('timeout', () => r.destroy(new Error(`${path}: no answer in 120 s`)));
    r.on('error', rej);
  });
  const t0 = Date.now();
  if (pings) {
    let wrong = 0;
    for (let i = 0; i < pings; i++) {
      const g = await get('/api/ping');
      if ((g.status !== 200 || !json(g.body)) && wrong++ < 5) bad(`/api/ping: ${g.status} ${g.body.slice(0, 120)}`);
    }
    if (!wrong) ok(`${pings} requests of /api/ping through httpd, each a 200 (${((Date.now() - t0) / 1000).toFixed(1)} s, ${conns} connection${conns === 1 ? '' : 's'})`);
  } else {
    const { o, list } = await storeRequests(db, build === null ? null : +build);
    const some = list.filter((_, i) => i % every === 0);
    let wrong = 0, bytes = 0;
    for (const x of some) {
      let g;
      try { g = await get(x.req.slice(4)); } catch (e) { g = { status: 0, body: e.message }; }
      bytes += g.body.length;
      const why = judge(o, x, g, true);
      if (why && wrong++ < 10) bad(`${x.req}: ${why}: ${g.body.slice(0, 160)}`);
    }
    if (!wrong) ok(`through httpd: ${some.length} requests${every > 1 ? ` (every ${every}th)` : ''}, every answer the oracle's ` +
                   `(${(bytes / 1048576).toFixed(1)} MB in ${((Date.now() - t0) / 1000).toFixed(1)} s, ${conns} connection${conns === 1 ? '' : 's'})`);
  }
  agent.destroy();
} else {
  console.error('usage: ce-apitest.mjs cases FILE | write DIR DB | run HOST:PORT DB OUT | http HOST:PORT DB');
  process.exit(2);
}
if (main) process.exit(fail);
