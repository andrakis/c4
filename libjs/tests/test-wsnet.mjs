// test-wsnet.mjs -- the network on a relay (net.js RelayPort, Dhcp,
// relayCard; docs/c4pc-network.md "libjs, the browser machine"): jor1k's
// network, a WebSocket whose messages are Ethernet frames, with no
// internet needed. A relay of its own here, as websockproxy is: a
// switch that learns its clients' MACs (a frame to one goes to it alone,
// a broadcast to the others), a DHCP server leasing 10.5.0.0/16 and a
// gateway 10.5.0.1 that answers ARP and ping, in place of websockproxy's
// TAP and dnsmasq.
//
//   - two cards lease two addresses; STATUS's 4 says so until command 5,
//     and command 4 gives the route: gateway, DNS, prefix 16, MTU;
//   - a unicast reaches its card alone, a broadcast both; another
//     client's DHCP is taken by neither (no kernel sees DHCP);
//   - the relay drops a card's socket: it opens again and keeps its
//     address (INIT-REBOOT);
//   - with --c4ix (test-libjs.sh's units run it): C4IX under cli.js
//     --net relay:ws://... boots, leases, and pings the gateway;
//   - with --c4dos DIR (test-c4dos-net.sh runs it, DIR its C4DOS disk with
//     NET.SYS): C4DOS 1.1 takes the lease through NET.SYS, DHCP shows it
//     (and keeps it as its own with /OFF, the card's again with /ON), and
//     PING reaches the gateway (plan-c4dos-net.md N2).
import { createServer } from 'node:http';
import { createHash } from 'node:crypto';
import { spawn } from 'node:child_process';
import { relayCard, ipStr } from '../net.js';

const ok = (c, m, extra = '') => { console.log(`${c ? 'ok  ' : 'FAIL'}  ${m}${!c && extra ? '\n      ' + String(extra).slice(-1500).replace(/\n/g, '\n      ') : ''}`); if (!c) process.exitCode = 1; return c; };
const sleep = ms => new Promise(r => setTimeout(r, ms));
const until = async (f, ms = 8000) => { for (const t = Date.now() + ms; Date.now() < t; await sleep(20)) if (f()) return true; return !!f(); };

// ---- the relay ---------------------------------------------------------------
const GW = 0x0a050001, GWMAC = Uint8Array.from([0x02, 0, 0, 0, 0, 1]);
const put4 = (b, o, v) => { b[o] = v >>> 24; b[o + 1] = (v >>> 16) & 255; b[o + 2] = (v >>> 8) & 255; b[o + 3] = v & 255; };
const ip4 = (b, o) => ((b[o] << 24) | (b[o + 1] << 16) | (b[o + 2] << 8) | b[o + 3]) >>> 0;
const macKey = (f, o) => Array.from(f.subarray(o, o + 6)).join(':');
function csum(b, o, n) { let s = 0; for (let i = 0; i < n; i += 2) s += (b[o + i] << 8) | (i + 1 < n ? b[o + i + 1] : 0); while (s > 0xffff) s = (s & 0xffff) + (s >>> 16); return ~s & 0xffff; }

const clients = new Set(), macs = new Map();       // MAC -> its client
const leases = new Map();                          // MAC -> address
let nextIp = 0x0a05000a, dhcpSeen = 0;
function wsFrame(op, data) {
  const n = data.length, h = n < 126 ? 2 : 4, f = Buffer.alloc(h + n);
  f[0] = 0x80 | op;
  if (n < 126) f[1] = n; else { f[1] = 126; f.writeUInt16BE(n, 2); }
  Buffer.from(data.buffer, data.byteOffset, n).copy(f, h);
  return f;
}
function toClient(c, frame) { if (!c.sock.destroyed) c.sock.write(wsFrame(2, frame)); }
// a frame from a client (null: the gateway's own), switched as websockproxy does
function sw(from, f) {
  if (f.length < 14) return;
  if (from) { const k = macKey(f, 6); if (!macs.has(k) || macs.get(k) === from) { macs.set(k, from); from.mac = k; } else return; }
  const dst = macKey(f, 0);
  if (f[0] & 1) {
    for (const c of clients) if (c !== from) toClient(c, f);
    if (from) gateway(f);
  } else if (macs.has(dst)) toClient(macs.get(dst), f);
  else if (from && dst === macKey(GWMAC, 0)) gateway(f);
}
function eth(dst, type, n) { const f = new Uint8Array(14 + n); f.set(dst, 0); f.set(GWMAC, 6); f[12] = type >> 8; f[13] = type & 255; return f; }
function ipHdr(f, proto, src, dst, len) {
  const o = 14; f[o] = 0x45; f[o + 2] = len >> 8; f[o + 3] = len & 255; f[o + 8] = 64; f[o + 9] = proto;
  put4(f, o + 12, src); put4(f, o + 16, dst);
  const c = csum(f, o, 20); f[o + 10] = c >> 8; f[o + 11] = c & 255;
}
// the gateway: ARP for 10.5.0.1, ping to it, DHCP
function gateway(f) {
  const type = (f[12] << 8) | f[13];
  if (type === 0x806 && f[21] === 1 && ip4(f, 38) === GW) {
    const r = eth(f.subarray(6, 12), 0x806, 28);
    r.set([0, 1, 8, 0, 6, 4, 0, 2], 14); r.set(GWMAC, 22); put4(r, 28, GW); r.set(f.subarray(22, 32), 32);
    sw(null, r);
    return;
  }
  if (type !== 0x800) return;
  const ihl = (f[14] & 15) * 4, p = 14 + ihl, len = (f[16] << 8) | f[17];
  if (f[23] === 1 && f[p] === 8 && ip4(f, 30) === GW) {                // an echo request to the gateway
    const n = len - ihl, r = eth(f.subarray(6, 12), 0x800, 20 + n);
    r.set(f.subarray(p, p + n), 34); r[34] = 0; r[36] = 0; r[37] = 0;
    const c = csum(r, 34, n); r[36] = c >> 8; r[37] = c & 255;
    ipHdr(r, 1, GW, ip4(f, 26), 20 + n);
    sw(null, r);
    return;
  }
  if (f[23] === 17 && ((f[p + 2] << 8) | f[p + 3]) === 67) dhcp(f, p + 8);
}
function dhcpReply(type, xid, chaddr, yi) {
  const opt = [53, 1, type, 54, 4, 10, 5, 0, 1, 1, 4, 255, 255, 0, 0, 3, 4, 10, 5, 0, 1, 6, 8, 10, 5, 0, 1, 8, 8, 8, 8,
    51, 4, 0, 0, 3, 132, 255];
  const bl = 240 + opt.length, r = eth([255, 255, 255, 255, 255, 255], 0x800, 28 + bl);
  ipHdr(r, 17, GW, 0xffffffff, 28 + bl);
  r[35] = 67; r[37] = 68; r[38] = (8 + bl) >> 8; r[39] = (8 + bl) & 255;
  const b = 42;
  r[b] = 2; r[b + 1] = 1; r[b + 2] = 6; put4(r, b + 4, xid); put4(r, b + 16, yi); put4(r, b + 20, GW);
  r.set(chaddr, b + 28); r.set([99, 130, 83, 99], b + 236); r.set(opt, b + 240);
  return r;
}
function dhcp(f, b) {
  if (f[b] !== 1) return;
  dhcpSeen++;
  const xid = ip4(f, b + 4), ch = f.slice(b + 28, b + 34), k = macKey(ch, 0);
  let type = 0;
  for (let i = b + 240; i < f.length && f[i] !== 255;) { if (!f[i]) { i++; continue; } if (f[i] === 53) type = f[i + 2]; i += 2 + f[i + 1]; }
  if (!leases.has(k)) leases.set(k, nextIp++);
  if (type === 1) sw(null, dhcpReply(2, xid, ch, leases.get(k)));
  else if (type === 3) sw(null, dhcpReply(5, xid, ch, leases.get(k)));
}

const server = createServer((q, r) => { r.writeHead(426); r.end(); });
server.on('upgrade', (req, sock) => {
  const key = req.headers['sec-websocket-key'];
  const acc = createHash('sha1').update(key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').digest('base64');
  sock.write(`HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ${acc}\r\n\r\n`);
  const c = { sock, mac: null };
  clients.add(c);
  let buf = Buffer.alloc(0);
  sock.on('data', d => {
    buf = Buffer.concat([buf, d]);
    for (;;) {
      if (buf.length < 2) return;
      const op = buf[0] & 15, masked = buf[1] & 128;
      let n = buf[1] & 127, h = 2;
      if (n === 126) { if (buf.length < 4) return; n = buf.readUInt16BE(2); h = 4; }
      else if (n === 127) { if (buf.length < 10) return; n = Number(buf.readBigUInt64BE(2)); h = 10; }
      const m = masked ? buf.subarray(h, h + 4) : null; if (masked) h += 4;
      if (buf.length < h + n) return;
      const p = Uint8Array.from(buf.subarray(h, h + n));
      if (m) for (let i = 0; i < n; i++) p[i] ^= m[i & 3];
      buf = buf.subarray(h + n);
      if (op === 2) sw(c, p);
      else if (op === 8) { sock.end(); return; }
      else if (op === 9) sock.write(wsFrame(10, p));
    }
  });
  const gone = () => { clients.delete(c); if (c.mac && macs.get(c.mac) === c) macs.delete(c.mac); };
  sock.on('close', gone); sock.on('error', gone);
});
await new Promise(r => server.listen(0, '127.0.0.1', r));
const URL = `ws://127.0.0.1:${server.address().port}/`;
console.log(`test-wsnet: a relay at ${URL}`);

// ---- two cards on it -----------------------------------------------------------
const logs = [];
const a = relayCard(URL, { log: m => logs.push(`a ${m}`) }), b = relayCard(URL, { log: m => logs.push(`b ${m}`) });
for (const c of [a, b]) c.arena = { u8: new Uint8Array(8192) };
const R = (c, r) => c.read32(r), W = (c, r, v) => c.write32(r, v);
const route = (c, k) => { W(c, 0x594, k); W(c, 0x598, 4); return R(c, 0x598) >>> 0; };
const send = (c, f) => { c.arena.u8.set(f, 100); W(c, 0x590, 100); W(c, 0x594, f.length); W(c, 0x598, 1); return R(c, 0x598); };
const recv = c => { W(c, 0x590, 4000); W(c, 0x594, 1536); W(c, 0x598, 2); return R(c, 0x598); };
const drain = c => { while (R(c, 0x59c)) recv(c); };

ok(R(a, 0x58c) === 0 && (R(a, 0x584) & 0xffff) === 0xc402, 'a relay card starts with no address, and a MAC of its own (02:c4:...)');
ok(await until(() => a.ip && b.ip), 'both cards lease an address', logs.join('\n'));
ok(a.ip !== b.ip && (a.ip >>> 16) === 0x0a05 && (b.ip >>> 16) === 0x0a05, `their addresses differ, in 10.5/16: ${ipStr(a.ip)}, ${ipStr(b.ip)}`);
ok((R(a, 0x580) & 4) && R(a, 0x58c) >>> 0 === a.ip, 'STATUS says it changed; IP is the lease');
ok(route(a, 0) === GW && route(a, 1) === GW && route(a, 2) === 16 && route(a, 3) === 1500 && route(a, 4) === 0,
  'the route: gateway and DNS 10.5.0.1, prefix 16, MTU 1500');
W(a, 0x598, 5);
ok(!(R(a, 0x580) & 4) && R(a, 0x598) === 0, 'command 5 clears STATUS\'s 4');
await sleep(200);
// the other's DISCOVER and REQUEST (to port 67) are broadcasts like any; no reply (to 68) is
const to68 = c => c.q.filter(f => f[12] === 8 && f[13] === 0 && f[23] === 17 && ((f[36] << 8) | f[37]) === 68).length;
ok(to68(a) === 0 && to68(b) === 0, 'no DHCP reply reached a kernel (the cards took their own and each other\'s)');
drain(a); drain(b);

// a unicast to b's MAC, and a broadcast
const fr = (dst, n, src) => { const f = new Uint8Array(n); f.set(dst, 0); f.set(src.mac, 6); f[12] = 0x88; f[13] = 0xb5; for (let k = 14; k < n; k++) f[k] = k & 255; return f; };
ok(send(a, fr(b.mac, 98, a)) === 98, 'a sends to b\'s MAC');
ok(await until(() => R(b, 0x59c) === 1) && recv(b) === 98 && b.arena.u8[4000 + 50] === 50, 'b has it, its bytes in memory');
send(a, fr([255, 255, 255, 255, 255, 255], 60, a));
ok(await until(() => R(b, 0x59c) === 1) && R(a, 0x59c) === 0, 'a broadcast reaches b and not a');
drain(b);
// another client's DHCP, broadcast: taken by neither
const leasesB = b.dhcp.leases, bip = b.ip;
sw(null, dhcpReply(5, 0x12345678, [0x02, 0xc4, 1, 2, 3, 4], 0x0a050063));
await sleep(200);
ok(R(a, 0x59c) === 0 && R(b, 0x59c) === 0 && b.ip === bip && b.dhcp.leases === leasesB, 'another client\'s DHCP ACK is taken by neither card');
// ping the gateway from a's card, by hand: ARP first
const arp = new Uint8Array(42); arp.fill(255, 0, 6); arp.set(a.mac, 6); arp[12] = 8; arp[13] = 6;
arp.set([0, 1, 8, 0, 6, 4, 0, 1], 14); arp.set(a.mac, 22); put4(arp, 28, a.ip); put4(arp, 38, GW);
send(a, arp);
ok(await until(() => R(a, 0x59c) >= 1) && (recv(a), a.arena.u8[4000 + 12] === 8 && a.arena.u8[4000 + 13] === 6 && a.arena.u8[4000 + 21] === 2),
  'the gateway answers a\'s ARP');
drain(b);

// the relay drops a's socket: it opens again and keeps its address
const aip = a.ip, aLeases = a.dhcp.leases;
for (const c of clients) if (c.mac === macKey(a.mac, 0)) c.sock.destroy();
ok(await until(() => a.port.opens === 2 && a.dhcp.leases > aLeases && a.dhcp.state === 'bound', 6000), 'a\'s relay opens again and asks for its address again', logs.join('\n'));
ok(a.ip === aip, `a keeps ${ipStr(aip)}`);
a.close(); b.close();
ok(await until(() => clients.size === 0), 'closing the cards closes their sockets');

// ---- C4IX on it --------------------------------------------------------------------
if (process.argv.includes('--c4ix')) {
  const { requireSlot } = await import('../hostlock.mjs');
  requireSlot('test-wsnet.mjs');                     // and C4_SLOT_HELD for cli.js
  const I = process.env.IMAGES || 'src/c4bb/images';
  const input = 'ifconfig\nping -c 2 10.5.0.1\ndmesg\nexit\n';
  const out = await new Promise(res => {
    const p = spawn(process.execPath, ['libjs/cli.js', '--mmu', '--net', `relay:${URL}`, '-d', `${I}/disk`, `${I}/c4ix32.c4r`], { stdio: ['pipe', 'pipe', 'pipe'] });
    let t = '';
    p.stdout.on('data', d => { t += d; }); p.stderr.on('data', d => { t += d; });
    const kill = setTimeout(() => p.kill('SIGKILL'), 240000);
    p.on('exit', () => { clearTimeout(kill); res(t); });
    p.stdin.end(input);
  });
  ok(/libjs: net: leased 10\.5\.0\.\d+\/16, gateway 10\.5\.0\.1, DNS 10\.5\.0\.1/.test(out), 'cli.js --net relay: the card leases its address', out);
  ok(/net0: c4net, MAC 02:c4:[0-9a-f:]+, 10\.5\.0\.\d+\/16/.test(out) && /net0: gateway 10\.5\.0\.1, DNS 10\.5\.0\.1/.test(out),
    'C4IX takes the lease (at boot, or when it comes): its address /16, the gateway and DNS', out);
  ok(/bytes from 10\.5\.0\.1: icmp_seq=1/.test(out) && /2 packets transmitted, 2 received/.test(out), 'C4IX pings the gateway through the relay', out);
}
// ---- C4DOS on it (NET.SYS, plan-c4dos-net.md N2) ------------------------------------
if (process.argv.includes('--c4dos')) {
  const dir = process.argv[process.argv.indexOf('--c4dos') + 1];
  const input = 'DHCP /RENEW /W 10\nPING -c 2 10.5.0.1\nDHCP /OFF\nIFCONFIG\nDHCP /ON\nDHCP\nEXIT\n';
  const out = await new Promise(res => {
    const p = spawn(process.execPath, ['libjs/cli.js', '--net', `relay:${URL}`, '-d', dir, `${dir}/c4dos32.c4r`], { stdio: ['pipe', 'pipe', 'pipe'] });
    let t = '';
    p.stdout.on('data', d => { t += d; }); p.stderr.on('data', d => { t += d; });
    const kill = setTimeout(() => p.kill('SIGKILL'), 120000);
    p.on('exit', () => { clearTimeout(kill); res(t); });
    p.stdin.end(input);
  });
  ok(/libjs: net: leased 10\.5\.0\.\d+\/16, gateway 10\.5\.0\.1, DNS 10\.5\.0\.1/.test(out), 'C4DOS: the card leases its address', out);
  ok(/net0: 10\.5\.0\.\d+\/16, the card's/.test(out) && /gateway 10\.5\.0\.1, DNS 10\.5\.0\.1/.test(out), 'C4DOS: DHCP shows the lease, its gateway and DNS', out);
  ok(/bytes from 10\.5\.0\.1: icmp_seq=2/.test(out) && /2 packets transmitted, 2 received/.test(out), 'C4DOS: PING reaches the gateway through the relay', out);
  ok(/an address of its own \(IFCONFIG, IP=, DHCP \/OFF\)/.test(out) && /inet 10\.5\.0\.\d+\/16 \(mask 255\.255\.0\.0\), fixed/.test(out), 'C4DOS: DHCP /OFF keeps it as its own', out);
  ok((out.match(/net0: 10\.5\.0\.\d+\/16, the card's/g) || []).length >= 3, 'C4DOS: DHCP /ON, the card\'s again', out);
}
server.close();
process.exit(process.exitCode || 0);
