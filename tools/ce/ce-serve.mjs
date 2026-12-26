// ce-serve.mjs - the code engine's page on this host, for working on it and
// looking at it in a browser (docs/codeengine.md, "The page"): what ce on
// serves in C4IX, with cedb's answers from ce-oracle.mjs.
//
//   node tools/ce/ce-serve.mjs DB [PORT]     (PORT 8080, 0 any free one; the page at /ce/)
//
// src/c4ix/ce/www at /ce/; /api/ through ceapi, src/c4ix/ce/api.lisp run
// by the native c4sp (./c4sp) as httpd -A runs it, one request at a time,
// to fake-cedb.mjs --db DB, which answers from the store as cedb would.

import { createServer } from 'node:http';
import { spawn } from 'node:child_process';
import { readFileSync, existsSync } from 'node:fs';
import { join, dirname, normalize } from 'node:path';
import { fileURLToPath } from 'node:url';
import { start } from './fake-cedb.mjs';

const HERE = dirname(fileURLToPath(import.meta.url)), TOP = join(HERE, '..', '..');
const WWW = join(TOP, 'src', 'c4ix', 'ce', 'www');
const [db, port = '8080'] = process.argv.slice(2);
if (!db) { console.error('usage: ce-serve.mjs DB [PORT]'); process.exit(2); }
const cedb = await start('db', db, 0);
const api = spawn(join(TOP, 'c4sp'), [join(TOP, 'src', 'c4ix', 'ce', 'api.lisp')],
  { env: { ...process.env, CEDB: `127.0.0.1:${cedb.port}` }, stdio: ['pipe', 'pipe', 'inherit'] });
api.on('close', code => { console.error(`ce-serve: ceapi ended (${code})`); process.exit(1); });

// ceapi's answers, "STATUS LEN [TYPE]\n" and LEN bytes, one per request in order
let buf = Buffer.alloc(0);
const waiting = [];
api.stdout.on('data', d => {
  buf = Buffer.concat([buf, d]);
  for (;;) {
    const nl = buf.indexOf(10);
    if (nl < 0) break;
    const m = /^(\d{3}) (\d+)(?: (\S+))?$/.exec(buf.toString('latin1', 0, nl));
    if (!m) { console.error('ce-serve: ceapi wrote', JSON.stringify(buf.toString('latin1', 0, 80))); process.exit(1); }
    if (buf.length < nl + 1 + +m[2]) break;
    const body = buf.subarray(nl + 1, nl + 1 + +m[2]);
    buf = buf.subarray(nl + 1 + +m[2]);
    waiting.shift()({ status: +m[1], type: m[3] || 'application/json', body });
  }
});
let chain = Promise.resolve();
const ask = path => (chain = chain.then(() => new Promise(res => { waiting.push(res); api.stdin.write(`GET ${path}\n`); })));

const TYPES = { html: 'text/html', js: 'text/javascript', css: 'text/css' };
const srv = createServer(async (req, res) => {
  const url = req.url;
  if (url === '/api' || url.startsWith('/api/') || url.startsWith('/api?')) {
    const a = await ask(url);
    res.writeHead(a.status, { 'Content-Type': a.type, 'Content-Length': a.body.length });
    return res.end(a.body);
  }
  if (url === '/ce') { res.writeHead(301, { Location: '/ce/' }); return res.end(); }
  const p = url.split('?')[0];
  const f = p.startsWith('/ce/') ? normalize(join(WWW, p.slice(4) || 'index.html')) : null;
  if (!f || !f.startsWith(WWW) || !existsSync(f)) { res.writeHead(404); return res.end('not here\n'); }
  res.writeHead(200, { 'Content-Type': TYPES[f.split('.').pop()] || 'application/octet-stream' });
  res.end(readFileSync(f));
}).listen(+port, () => console.log(`ce-serve: http://localhost:${srv.address().port}/ce/ (cedb's answers from ${db}, on ${cedb.port})`));
