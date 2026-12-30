// fake-pg.mjs - a PostgreSQL server's protocol 3.0, enough of it to check
// pgwire.c (test-pgwire, plan-cepg P1): no SQL, a few statements known by
// their text. The user picks the authentication: trust, md5u (MD5,
// password "secret"), clear (cleartext, "pw"), scram (SCRAM-SHA-256, which
// pgwire refuses). The database "chunky" sends every answer a few bytes at
// a time.
//
//   const s = await start();  s.port ... s.close()
//   statements: SELECT 1 | SELECT rows | SELECT many | SELECT big | SELECT notice |
//               SELECT two; SELECT 1 | BAD | (empty) | COPY t FROM STDIN | SELECT copy |
//               COPY u FROM STDIN (asked by a plain query) | DROP (the connection cut) |
//               SELECT badrow | SELECT baddesc (answers not well made)

import net from 'node:net';
import { createHash } from 'node:crypto';

const md5 = b => createHash('md5').update(b).digest('hex');
export const SALT = Buffer.from([0x01, 0xfe, 0x7f, 0x80]);
// the rows of SELECT rows: an id, a name (one NULL, a quote, a byte past 127), a bytea
export const ROWS = [
  ['1', 'one', '\\x00ff41'], ['2', null, '\\x'], ['3', "it's", '\\x0a0d'], ['4', 'caf\xe9', '\\x7f80'], ['5', '', null],
];
export const MANY = 20000;
export const BIG = 300000;
const bigValue = () => Buffer.from(Array.from({ length: BIG }, (_, i) => 97 + (i % 26)));

function msg(type, body) {
  const h = Buffer.alloc(type ? 5 : 4);
  if (type) { h[0] = type.charCodeAt(0); h.writeInt32BE(body.length + 4, 1); } else h.writeInt32BE(body.length + 4, 0);
  return Buffer.concat([h, body]);
}
const cstr = s => Buffer.concat([Buffer.from(s, 'latin1'), Buffer.from([0])]);
const i16 = v => { const b = Buffer.alloc(2); b.writeInt16BE(v); return b; };
const i32 = v => { const b = Buffer.alloc(4); b.writeInt32BE(v); return b; };
const rowDesc = names => msg('T', Buffer.concat([i16(names.length), ...names.map(n => Buffer.concat([cstr(n), i32(0), i16(0), i32(25), i16(-1), i32(-1), i16(0)]))]));
const dataRow = vals => msg('D', Buffer.concat([i16(vals.length), ...vals.map(v => {
  if (v === null) return i32(-1);
  const b = Buffer.isBuffer(v) ? v : Buffer.from(v, 'latin1');
  return Buffer.concat([i32(b.length), b]);
})]));
const done = tag => msg('C', cstr(tag));
const ready = () => msg('Z', Buffer.from('I'));
const error = (sev, code, m) => msg('E', Buffer.concat([cstr('S' + sev), cstr('V' + sev), cstr('C' + code), cstr('M' + m), Buffer.from([0])]));

export function start() {
  return new Promise(res => {
    const conns = new Set();
    const srv = net.createServer(sock => {
      conns.add(sock);
      sock.on('close', () => conns.delete(sock));
      sock.on('error', () => {});
      let buf = Buffer.alloc(0), started = false, user = '', db = '', authed = false, copying = null, lastCopy = Buffer.alloc(0);
      // what is sent: whole, or (database chunky) 1-7 bytes at a time
      const out = [];
      let pumping = false;
      const send = (...bs) => {
        const b = Buffer.concat(bs);
        if (db !== 'chunky') { sock.write(b); return; }
        for (let i = 0; i < b.length;) { const n = 1 + ((i * 7 + 3) % 7); out.push(b.subarray(i, i + n)); i += n; }
        if (!pumping) { pumping = true; const p = () => { if (!out.length) { pumping = false; return; } sock.write(out.shift()); setImmediate(p); }; p(); }
      };
      const welcome = () => {
        authed = true;
        send(msg('R', i32(0)), msg('S', Buffer.concat([cstr('server_version'), cstr('17.12')])),
             msg('S', Buffer.concat([cstr('client_encoding'), cstr('SQL_ASCII')])), msg('K', Buffer.concat([i32(4242), i32(99)])), ready());
      };
      const query = sql => {
        if (sql === 'SELECT 1') return send(rowDesc(['?column?']), dataRow(['1']), done('SELECT 1'), ready());
        if (sql === 'SELECT rows') return send(rowDesc(['id', 'name', 'blob']), ...ROWS.map(dataRow), done('SELECT 5'), ready());
        if (sql === 'SELECT many') {
          const rs = [];
          for (let i = 0; i < MANY; i++) rs.push(dataRow([String(i), i % 97 ? 'r' + i : null]));
          return send(rowDesc(['n', 'r']), ...rs, done(`SELECT ${MANY}`), ready());
        }
        if (sql === 'SELECT big') return send(rowDesc(['big']), dataRow([bigValue()]), done('SELECT 1'), ready());
        if (sql === 'SELECT notice') return send(msg('N', Buffer.concat([cstr('SNOTICE'), cstr('C00000'), cstr('Mhello'), Buffer.from([0])])), rowDesc(['x']), dataRow(['n']), done('SELECT 1'), ready());
        if (sql === 'SELECT two; SELECT 1') return send(rowDesc(['a', 'b']), dataRow(['x', 'y']), dataRow(['z', 'w']), done('SELECT 2'), rowDesc(['?column?']), dataRow(['1']), done('SELECT 1'), ready());
        if (sql === 'BAD') return send(error('ERROR', '42601', 'syntax error at or near "BAD"'), ready());
        if (sql === '') return send(msg('I', Buffer.alloc(0)), ready());
        if (sql === 'COPY t FROM STDIN' || sql === 'COPY u FROM STDIN') { copying = []; return send(msg('G', Buffer.concat([Buffer.from([0]), i16(2), i16(0), i16(0)]))); }
        if (sql === 'SELECT copy') return send(rowDesc(['copy']), dataRow([lastCopy]), done('SELECT 1'), ready());
        if (sql === 'DROP') { sock.destroy(); return; }
        // answers not well made: a value's length past its DataRow; a RowDescription with fewer fields than it says
        if (sql === 'SELECT badrow') return send(rowDesc(['x']), msg('D', Buffer.concat([i16(1), i32(50), Buffer.from('short')])), done('SELECT 1'), ready());
        if (sql === 'SELECT baddesc') return send(msg('T', Buffer.concat([i16(3), cstr('only'), i32(0), i16(0), i32(25), i16(-1), i32(-1), i16(0)])), ready());
        return send(error('ERROR', '42P01', `fake-pg does not know: ${sql}`), ready());
      };
      sock.on('data', d => {
        buf = Buffer.concat([buf, d]);
        for (;;) {
          if (!started) {
            if (buf.length < 4) return;
            const n = buf.readInt32BE(0);
            if (buf.length < n) return;
            const body = buf.subarray(4, n); buf = buf.subarray(n);
            if (body.readInt32BE(0) !== 196608) { sock.destroy(); return; }
            const kv = body.subarray(4).toString('latin1').split('\0');
            for (let i = 0; i + 1 < kv.length; i += 2) { if (kv[i] === 'user') user = kv[i + 1]; if (kv[i] === 'database') db = kv[i + 1]; }
            started = true;
            if (user === 'trust') welcome();
            else if (user === 'md5u') send(msg('R', Buffer.concat([i32(5), SALT])));
            else if (user === 'clear') send(msg('R', i32(3)));
            else if (user === 'scram') send(msg('R', Buffer.concat([i32(10), cstr('SCRAM-SHA-256'), Buffer.from([0])])));
            else { send(error('FATAL', '28000', `role "${user}" does not exist`)); sock.end(); return; }
            continue;
          }
          if (buf.length < 5) return;
          const t = String.fromCharCode(buf[0]), n = buf.readInt32BE(1);
          if (buf.length < n + 1) return;
          const body = buf.subarray(5, n + 1); buf = buf.subarray(n + 1);
          if (t === 'p') {
            const pw = body.subarray(0, body.length - 1).toString('latin1');
            const want = user === 'md5u' ? 'md5' + md5(Buffer.concat([Buffer.from(md5('secret' + user)), SALT])) : 'pw';
            if (pw === want) welcome();
            else { send(error('FATAL', '28P01', `password authentication failed for user "${user}"`)); sock.end(); return; }
          } else if (!authed) { sock.destroy(); return; }
          else if (t === 'Q') query(body.subarray(0, body.length - 1).toString('latin1'));
          else if (t === 'd' && copying) copying.push(Buffer.from(body));
          else if (t === 'c' && copying) {
            lastCopy = Buffer.concat(copying);
            const lines = lastCopy.toString('latin1').split('\n').filter(Boolean).length;
            copying = null;
            send(done(`COPY ${lines}`), ready());
          } else if (t === 'f' && copying) {
            copying = null;
            send(error('ERROR', '57014', `COPY from stdin failed: ${body.subarray(0, body.length - 1).toString('latin1')}`), ready());
          } else if (t === 'X') { sock.end(); return; }
        }
      });
    });
    srv.listen(0, '127.0.0.1', () => res({ port: srv.address().port, close: () => { for (const s of conns) s.destroy(); srv.close(); } }));
  });
}
