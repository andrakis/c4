// dosnet-peer.mjs -- the other end of a C4DOS machine's cable for
// test-c4dos-net (plan-c4dos-net.md N1). cli.js --net udp:LPORT:HOST:PPORT
// sends each Ethernet frame as one UDP datagram to PPORT; this binds PPORT,
// answers to LPORT, and is a machine at 10.4.0.254:
//   - ARP for 10.4.0.254 answered;
//   - ICMP echo requests answered;
//   - DNS on UDP 53: example.test is 192.0.2.7, anything else NXDOMAIN;
//   - UDP echo on port 7;
//   - from --ping-after MS on, it pings --target (10.4.0.6) once a second,
//     --pings times, and logs each reply: "peer: reply from A seq N in T ms".
// Everything it does goes to stdout, a line each.
//
//   node dosnet-peer.mjs --port PPORT --to LPORT [--ping-after MS] [--pings N] [--target A.B.C.D]

import dgram from 'node:dgram';

const arg = (k, d) => { const i = process.argv.indexOf(k); return i > 0 ? process.argv[i + 1] : d; };
const PORT = +arg('--port'), TO = +arg('--to');
const PING_AFTER = +arg('--ping-after', '0'), PINGS = +arg('--pings', '0');
const ipn = s => s.split('.').reduce((a, b) => (a * 256 + +b) >>> 0, 0);
const ips = n => [24, 16, 8, 0].map(k => (n >>> k) & 255).join('.');
const ME = ipn('10.4.0.254'), TARGET = ipn(arg('--target', '10.4.0.6'));
const MAC = Buffer.from([0x52, 0x54, 0x00, 0xc4, 0x00, 0xfe]);
const BC = Buffer.alloc(6, 0xff);
const macs = new Map();          // ip -> mac
const sentAt = new Map();        // our echo request's seq -> when it went
const log = s => console.log('peer: ' + s);

const sock = dgram.createSocket('udp4');
const send = f => sock.send(f, TO, '127.0.0.1');

function csum(b, s = 0) {
  for (let i = 0; i + 1 < b.length; i += 2) s += b.readUInt16BE(i);
  if (b.length & 1) s += b[b.length - 1] << 8;
  while (s >> 16) s = (s & 0xffff) + (s >>> 16);
  return s;
}
function eth(dst, type, payload) {
  const f = Buffer.alloc(14 + payload.length);
  dst.copy(f, 0); MAC.copy(f, 6); f.writeUInt16BE(type, 12); payload.copy(f, 14);
  return f;
}
let ipid = 1;
function ipv4(dst, proto, payload) {
  const h = Buffer.alloc(20);
  h[0] = 0x45; h.writeUInt16BE(20 + payload.length, 2); h.writeUInt16BE(ipid++ & 0xffff, 4);
  h.writeUInt16BE(0x4000, 6); h[8] = 64; h[9] = proto;
  h.writeUInt32BE(ME, 12); h.writeUInt32BE(dst, 16);
  h.writeUInt16BE(~csum(h) & 0xffff, 10);
  return Buffer.concat([h, payload]);
}
function ipOut(dst, proto, payload) {
  const m = macs.get(dst);
  if (!m) return false;
  send(eth(m, 0x0800, ipv4(dst, proto, payload)));
  return true;
}
function arp(op, tip, tmac) {
  const a = Buffer.alloc(28);
  a.writeUInt16BE(1, 0); a.writeUInt16BE(0x0800, 2); a[4] = 6; a[5] = 4; a.writeUInt16BE(op, 6);
  MAC.copy(a, 8); a.writeUInt32BE(ME, 14);
  (op === 1 ? Buffer.alloc(6) : tmac).copy(a, 18); a.writeUInt32BE(tip, 24);
  send(eth(op === 1 ? BC : tmac, 0x0806, a));
}
function udp(dst, sport, dport, data) {
  const u = Buffer.alloc(8 + data.length);
  u.writeUInt16BE(sport, 0); u.writeUInt16BE(dport, 2); u.writeUInt16BE(u.length, 4); data.copy(u, 8);
  const ph = Buffer.alloc(12);
  ph.writeUInt32BE(ME, 0); ph.writeUInt32BE(dst, 4); ph[9] = 17; ph.writeUInt16BE(u.length, 10);
  let s = ~csum(u, csum(ph)) & 0xffff;
  u.writeUInt16BE(s || 0xffff, 6);
  return u;
}
function dnsAnswer(q) {
  // the question's name
  let i = 12, labels = [];
  while (i < q.length && q[i]) { labels.push(q.subarray(i + 1, i + 1 + q[i]).toString('latin1')); i += 1 + q[i]; }
  const qend = i + 5, name = labels.join('.').toLowerCase();
  const head = Buffer.from(q.subarray(0, qend));
  head[2] = 0x81; head[3] = 0x80;                                   // a response, recursion available
  head.writeUInt16BE(0, 8); head.writeUInt16BE(0, 10);
  if (name !== 'example.test') { head[3] = 0x83; head.writeUInt16BE(0, 6); return head; }   // NXDOMAIN
  head.writeUInt16BE(1, 6);
  const an = Buffer.from([0xc0, 0x0c, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 192, 0, 2, 7]);
  return Buffer.concat([head, an]);
}

sock.on('message', f => {
  if (f.length < 14) return;
  const type = f.readUInt16BE(12), p = f.subarray(14);
  if (type === 0x0806 && p.length >= 28) {
    const op = p.readUInt16BE(6), sip = p.readUInt32BE(14), tip = p.readUInt32BE(24);
    macs.set(sip, Buffer.from(p.subarray(8, 14)));
    if (op === 1 && tip === ME) { log(`arp request from ${ips(sip)}`); arp(2, sip, p.subarray(8, 14)); }
    return;
  }
  if (type !== 0x0800 || p.length < 20) return;
  const hl = (p[0] & 15) * 4, tl = p.readUInt16BE(2), proto = p[9], src = p.readUInt32BE(12), dst = p.readUInt32BE(16);
  if (csum(p.subarray(0, hl)) !== 0xffff) { log('bad ip sum'); return; }
  macs.set(src, Buffer.from(f.subarray(6, 12)));
  const m = p.subarray(hl, tl);
  if (proto === 1) {
    if (csum(m) !== 0xffff) { log('bad icmp sum'); return; }
    if (m[0] === 8 && dst === ME) {
      const r = Buffer.from(m); r[0] = 0; r.writeUInt16BE(0, 2); r.writeUInt16BE(~csum(r) & 0xffff, 2);
      log(`echo request from ${ips(src)} seq ${m.readUInt16BE(6)}`);
      ipOut(src, 1, r);
    } else if (m[0] === 0) {
      const seq = m.readUInt16BE(6), at = sentAt.get(seq);
      log(`reply from ${ips(src)} seq ${seq}${at ? ` in ${Date.now() - at} ms` : ''}`);
    }
    return;
  }
  if (proto === 17 && m.length >= 8) {
    const sport = m.readUInt16BE(0), dport = m.readUInt16BE(2), data = m.subarray(8, m.readUInt16BE(4));
    if (dport === 53) { log(`dns query from ${ips(src)}:${sport}`); ipOut(src, 17, udp(src, 53, sport, dnsAnswer(data))); }
    else if (dport === 7) { log(`udp echo ${data.length} bytes from ${ips(src)}:${sport}`); ipOut(src, 17, udp(src, 7, sport, data)); }
  }
});

sock.bind(PORT, '127.0.0.1', () => log(`on ${PORT}, frames to ${TO}`));
if (PINGS > 0) setTimeout(() => {
  let seq = 0;
  const t = setInterval(() => {
    if (++seq > PINGS) { clearInterval(t); return; }
    if (!macs.get(TARGET)) { arp(1, TARGET); log(`arp for ${ips(TARGET)}`); }
    const e = Buffer.alloc(16); e[0] = 8; e.writeUInt16BE(0x77, 4); e.writeUInt16BE(seq, 6);
    e.writeUInt16BE(~csum(e) & 0xffff, 2);
    if (ipOut(TARGET, 1, e)) { sentAt.set(seq, Date.now()); log(`echo request to ${ips(TARGET)} seq ${seq}`); }
  }, 1000);
}, PING_AFTER);
process.on('SIGTERM', () => process.exit(0));
