// wsdbg.mjs - ?debug=ws (docs/debugger.md, the page; a D8 follow-up of
// ~/gate/plans/plan-debugger.md): the debugger of a machine in a page,
// reached the way c4pc-host's and cli.js's are, by c4dbg or VS Code on a
// TCP port of this host. serve.mjs hands a WebSocket upgrade on /dbg here:
// the page (web/app.js) is one end, and a port on 127.0.0.1 the other
// (/dbg?port=N asks for N; else any free one). One client at a time, as
// cli.js has it.
//
// The WebSocket's messages are JSON text, both ways:
//   page -> here   { t: 'd', d }        the debugger's server's bytes (latin1)
//   here -> page   { t: 'port', port }  where the clients connect
//                  { t: 'come' }        a client connected
//                  { t: 'gone' }        ... and went (the page has its
//                                       breakpoints cleared, and the machine
//                                       runs on: the worker's dbg-client)
//                  { t: 'd', d }        the client's bytes
//                  { t: 'error', message }
// The page's going closes the port, and any client on it.

import { createHash } from 'node:crypto';
import { createServer } from 'node:net';

const GUID = '258EAFA5-E914-47DA-95CA-C5AB0DC85B11';

// a WebSocket text frame, from the server: not masked
function frame(text) {
  const p = Buffer.from(text, 'utf8'), n = p.length;
  const h = n < 126 ? Buffer.from([0x81, n])
    : n < 65536 ? Buffer.from([0x81, 126, n >> 8, n & 255])
    : Buffer.concat([Buffer.from([0x81, 127]), (() => { const b = Buffer.alloc(8); b.writeBigUInt64BE(BigInt(n)); return b; })()]);
  return Buffer.concat([h, p]);
}

export function dbgUpgrade(req, sock, head, log = m => console.log(m)) {
  const key = req.headers['sec-websocket-key'];
  if (!key) { sock.end('HTTP/1.1 400 Bad Request\r\n\r\n'); return; }
  const accept = createHash('sha1').update(key + GUID).digest('base64');
  sock.write(['HTTP/1.1 101 Switching Protocols', 'Upgrade: websocket', 'Connection: Upgrade', `Sec-WebSocket-Accept: ${accept}`, '', ''].join('\r\n'));
  sock.setNoDelay(true);
  const send = m => { if (!sock.destroyed) sock.write(frame(JSON.stringify(m))); };
  let client = null, closed = false;

  // the port the clients come to
  const want = Number(new URLSearchParams(req.url.split('?')[1] || '').get('port')) || 0;
  const srv = createServer(c => {
    if (client) { c.end(); return; }
    client = c;
    c.setNoDelay(true);
    send({ t: 'come' });
    c.on('data', d => send({ t: 'd', d: d.toString('latin1') }));
    c.on('error', () => {});
    c.on('close', () => { if (client === c) { client = null; send({ t: 'gone' }); } });
  });
  srv.on('error', e => send({ t: 'error', message: `port ${want}: ${e.message}` }));
  srv.listen(want, '127.0.0.1', () => {
    const port = srv.address().port;
    send({ t: 'port', port });
    log(`c4m.js: a page's debugger on 127.0.0.1:${port} (?debug=ws): node tools/c4dbg.mjs --port ${port}`);
  });

  // the page's frames: masked, maybe several in a read, maybe one over several
  let buf = head && head.length ? Buffer.from(head) : Buffer.alloc(0), text = '';
  const close = () => {
    if (closed) return;
    closed = true;
    srv.close();
    if (client) client.destroy();
    sock.destroy();
  };
  sock.on('data', d => {
    buf = Buffer.concat([buf, d]);
    while (buf.length >= 2) {
      const fin = buf[0] & 128, op = buf[0] & 15, masked = buf[1] & 128;
      let n = buf[1] & 127, at = 2;
      if (n === 126) { if (buf.length < 4) return; n = buf.readUInt16BE(2); at = 4; }
      else if (n === 127) { if (buf.length < 10) return; n = Number(buf.readBigUInt64BE(2)); at = 10; }
      const mask = masked ? buf.subarray(at, at + 4) : null;
      if (masked) at += 4;
      if (buf.length < at + n) return;
      const p = Buffer.from(buf.subarray(at, at + n));
      buf = buf.subarray(at + n);
      if (mask) for (let i = 0; i < p.length; i++) p[i] ^= mask[i & 3];
      if (op === 8) { close(); return; }
      if (op === 9) { sock.write(Buffer.concat([Buffer.from([0x8a, p.length]), p])); continue; }   // ping: pong
      if (op === 1 || op === 0) {
        text += p.toString('utf8');
        if (!fin) continue;
        let m;
        try { m = JSON.parse(text); } catch { m = null; }
        text = '';
        if (m && m.t === 'd' && client) client.write(Buffer.from(String(m.d), 'latin1'));
      }
    }
  });
  sock.on('error', close);
  sock.on('close', close);
}
