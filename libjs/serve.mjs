#!/usr/bin/env node
// serve.mjs - serve the repo root for the c4m.js page.
//
//   node libjs/serve.mjs [PORT] [--isolate] [--relay HOST:PORT]
//
// The page is libjs/web/index.html. It has to be served from the repo
// ROOT, because the Worker imports ../src/c4bb/sim/... and the page
// fetches images from src/c4bb/images. python3 -m http.server from the
// root works just as well; this exists for --isolate, which adds the two
// headers that make a page cross-origin isolated (and SharedArrayBuffer
// available). With them the display takes the shared-memory path
// (shared.js: a command ring and a framebuffer triple buffer); without
// them it posts messages.
//
// /dbg is the debugger of a page booted with ?debug=ws (wsdbg.mjs): a
// WebSocket from the page, and a port on 127.0.0.1 here that c4dbg or VS
// Code attaches to, as to cli.js's --debug PORT; it is logged, and the
// page shows it.
//
// A directory asked for with ?ls is its listing, as JSON: [{name, dir,
// size}]. The Code Explorer (explore.html) finds images and sources so.
//
// /relay is a network relay (libjs/net.js RelayPort) on the page's own
// origin (?relay=/relay): a WebSocket asked for there is passed, as it is, to a jor1k
// relay (websockproxy) at --relay HOST:PORT, else $C4_RELAY, else
// 127.0.0.1:8086 -- the bytes piped both ways, so the page gets the
// relay on its own origin (wss:// when it is https) wherever it is served.
// websockproxy in docker on this machine (docs/c4pc-network.md):
//   docker run -d --restart unless-stopped --privileged -p 127.0.0.1:8086:80 \
//     --name c4relay benjamincburns/jor1k-relay:latest

import { createServer } from 'node:http';
import { connect } from 'node:net';
import { readFile, readdir, stat } from 'node:fs/promises';
import { extname, join, normalize } from 'node:path';
import { networkInterfaces } from 'node:os';
import { proxyUrl } from '../src/c4bb/tools/proxy-domain.mjs';
import { dbgUpgrade } from './wsdbg.mjs';
import { fileURLToPath } from 'node:url';

const ROOT = fileURLToPath(new URL('..', import.meta.url));
const args = process.argv.slice(2);
const PORT = Number(args.find(a => /^\d+$/.test(a)) || process.env.LIBJS_PORT || 8472);
const ISOLATE = args.includes('--isolate');
const RELAY = args.includes('--relay') ? args[args.indexOf('--relay') + 1] : process.env.C4_RELAY || '127.0.0.1:8086';

const TYPES = {
  '.html': 'text/html; charset=utf-8', '.js': 'text/javascript', '.mjs': 'text/javascript',
  '.css': 'text/css', '.json': 'application/json', '.txt': 'text/plain; charset=utf-8',
  '.c': 'text/plain; charset=utf-8', '.h': 'text/plain; charset=utf-8',
  '.uc': 'text/plain', '.hwd': 'text/plain', '.svg': 'image/svg+xml', '.png': 'image/png',
};

// a WebSocket's upgrade on /relay: the request again, to the relay, and
// then whatever either side sends
function relayUpgrade(relay, req, sock, head) {
  if (req.url.split('?')[0] !== '/relay' || !relay) { sock.end('HTTP/1.1 404 Not Found\r\n\r\n'); return; }
  const m = /^(?:wss?:\/\/)?([^:/]+)(?::(\d+))?/.exec(relay);
  const host = m ? m[1] : '127.0.0.1';
  const up = connect(Number(m && m[2]) || 80, host);
  const lines = ['GET / HTTP/1.1'];
  for (let k = 0; k < req.rawHeaders.length; k += 2)
    if (!/^host$/i.test(req.rawHeaders[k])) lines.push(`${req.rawHeaders[k]}: ${req.rawHeaders[k + 1]}`);
  lines.push(`Host: ${host}`);
  const from = req.socket.remoteAddress;
  if (from && !req.headers['x-forwarded-for']) lines.push(`X-Forwarded-For: ${from}`);
  up.on('connect', () => {
    up.write(lines.join('\r\n') + '\r\n\r\n');
    if (head && head.length) up.write(head);
    up.pipe(sock); sock.pipe(up);
  });
  const end = () => { up.destroy(); sock.destroy(); };
  up.on('error', () => { if (!sock.destroyed) sock.end('HTTP/1.1 502 Bad Gateway\r\n\r\n'); end(); });
  sock.on('error', end);
  up.on('close', end); sock.on('close', end);
}

export function makeServer(root = ROOT, isolate = ISOLATE, relay = RELAY) {
  const server = createServer(async (req, res) => {
    let p = join(root, normalize(decodeURIComponent(req.url.split('?')[0])));
    if (!p.startsWith(root)) { res.writeHead(403); res.end(); return; }
    try {
      if ((await stat(p)).isDirectory()) {
        if (new URLSearchParams(req.url.split("?")[1] || "").has("ls")) {
          const ents = await readdir(p, { withFileTypes: true });
          const list = await Promise.all(ents.filter(e => !e.name.startsWith('.')).map(async e => ({
            name: e.name, dir: e.isDirectory(),
            size: e.isDirectory() ? 0 : (await stat(join(p, e.name)).catch(() => ({ size: 0 }))).size,
          })));
          list.sort((x, y) => x.name.localeCompare(y.name));
          res.writeHead(200, { 'content-type': 'application/json', 'cache-control': 'no-store' });
          res.end(JSON.stringify(list));
          return;
        }
        // without the slash, the page's relative URLs would name the directory above it
        const [path, query] = req.url.split('?');
        if (!path.endsWith('/')) {
          res.writeHead(302, { location: path.replace(/^\/+/, '/') + '/' + (query === undefined ? '' : '?' + query) });
          res.end();
          return;
        }
        p = join(p, 'index.html');
      }
      const body = await readFile(p);
      const h = { 'content-type': TYPES[extname(p)] || 'application/octet-stream', 'cache-control': 'no-store' };
      if (isolate) {
        h['cross-origin-opener-policy'] = 'same-origin';
        h['cross-origin-embedder-policy'] = 'require-corp';
      }
      res.writeHead(200, h);
      res.end(body);
    } catch { res.writeHead(404); res.end(); }
  });
  server.on('upgrade', (req, sock, head) => req.url.split('?')[0] === '/dbg' ? dbgUpgrade(req, sock, head)
    : relayUpgrade(relay, req, sock, head));
  return server;
}

if (import.meta.url === `file://${process.argv[1]}`) {
  makeServer().listen(PORT, '0.0.0.0', () => {
    const lan = Object.values(networkInterfaces()).flat()
      .find(n => n && n.family === 'IPv4' && !n.internal)?.address;
    console.log(`c4m.js: http://localhost:${PORT}/libjs/web/`);
    if (lan) console.log(`        http://${lan}:${PORT}/libjs/web/`);
    const proxy = proxyUrl(PORT);
    if (proxy) console.log(`        ${proxy}/libjs/web/`);
    if (ISOLATE) console.log('        (cross-origin isolated)');
    console.log(`        /relay: the relay at ${RELAY}`);
    console.log('        /dbg: ?debug=ws pages\' debuggers, each on a port here');
  });
}
