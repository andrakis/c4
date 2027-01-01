// ce1.mjs - a CE1 connection to cedb (docs/codeengine.md, "CE1"): requests
// one after another on it, each answer read whole. ce-dbtest.mjs and
// ce-bench.mjs ask cedb through it.
//
//   const c = await Conn.open(host, port);   await c.ask('PING')  -> { status, body }
//   c.end();  c.closed

import net from 'node:net';

export class Conn {
  constructor(sock) {
    this.sock = sock; this.buf = Buffer.alloc(0); this.waiting = null; this.closed = false;
    sock.on('data', d => { this.buf = Buffer.concat([this.buf, d]); this.pump(); });
    sock.on('close', () => { this.closed = true; this.pump(); });
    sock.on('error', () => { this.closed = true; this.pump(); });
  }
  static open(host, port, timeout = 120000) {
    return new Promise((res, rej) => {
      const s = net.connect(+port, host, () => res(new Conn(s)));
      s.once('error', rej);
      s.setTimeout(timeout, () => s.destroy(new Error(`no answer in ${timeout / 1000} s`)));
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
