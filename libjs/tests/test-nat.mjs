// test-nat.mjs -- the hypervisor's router in libjs (nat.js, nat.c's port):
// ARP and pings for 10.4.0.254 answered on the switch; a machine's UDP
// datagram goes out as the router's (its address, a port of 40000-59999,
// the checksums right), after ARP for the gateway; the answer comes back
// to the machine; DNS to 10.4.0.254 goes to the outside's server; a
// forward lets a SYN in; nothing else gets in.
import { Router, RIP, ROUTER_MAC } from '../nat.js';

const ok = (c, m) => { console.log(`${c ? 'ok  ' : 'FAIL'}  ${m}`); if (!c) process.exitCode = 1; };
const g16 = (p, k) => p[k] << 8 | p[k + 1];
const g32 = (p, k) => ((p[k] << 24) | (p[k + 1] << 16) | (p[k + 2] << 8) | p[k + 3]) >>> 0;
const p16 = (p, k, v) => { p[k] = (v >> 8) & 255; p[k + 1] = v & 255; };
const p32 = (p, k, v) => { p[k] = v >>> 24; p[k + 1] = (v >>> 16) & 255; p[k + 2] = (v >>> 8) & 255; p[k + 3] = v & 255; };
function sum(b, o, n, s = 0) { for (let i = 0; i < n; i += 2) s += (b[o + i] << 8) | (i + 1 < n ? b[o + i + 1] : 0); while (s > 0xffff) s = (s & 0xffff) + (s >>> 16); return s; }
const ipOk = f => sum(f, 14, 20) === 0xffff;
// the UDP or TCP checksum, with its pseudo-header
function l4Ok(f) {
  const tot = g16(f, 16), n = tot - 20, proto = f[23];
  let s = sum(f, 26, 8) + proto + n;
  s = sum(f, 34, n, s);
  return s === 0xffff;
}
function ipFrame(dmac, smac, src, dst, proto, payload) {
  const f = new Uint8Array(34 + payload.length);
  f.set(dmac, 0); f.set(smac, 6); p16(f, 12, 0x0800);
  f[14] = 0x45; p16(f, 16, 20 + payload.length); f[22] = 64; f[23] = proto;
  p32(f, 26, src); p32(f, 30, dst);
  p16(f, 24, ~sum(f, 14, 20) & 0xffff);
  f.set(payload, 34);
  return f;
}
function udp(src, dst, sp, dp, data, f) {
  const u = new Uint8Array(8 + data.length);
  p16(u, 0, sp); p16(u, 2, dp); p16(u, 4, u.length); u.set(data, 8);
  // its checksum, filled in once it is in a frame (pseudo-header)
  const fr = f(u);
  let s = sum(fr, 26, 8) + 17 + u.length; s = sum(fr, 34, u.length, s);
  p16(fr, 40, ~s & 0xffff || 0xffff);
  return fr;
}
const mmac = id => Uint8Array.from([0x52, 0x54, 0x00, 0xc4, 0x00, id]);
const M1 = 0x0a040002, OIP = 0x0a050007, GW = 0x0a050001, DNS = 0x0a050001, FAR = 0x5db8d822;  // 93.184.216.34
const inside = [], outside = [];
const port = { send: f => outside.push(Uint8Array.from(f)), onframe: null };
const omac = Uint8Array.from([0x02, 0xc4, 1, 2, 3, 4]);
const r = new Router(f => inside.push(Uint8Array.from(f)), port, omac);
r.timer && clearInterval(r.timer);

// ARP for 10.4.0.254, inside
const arp = new Uint8Array(42);
arp.fill(0xff, 0, 6); arp.set(mmac(1), 6); p16(arp, 12, 0x0806); p16(arp, 14, 1); p16(arp, 16, 0x0800); arp[18] = 6; arp[19] = 4; p16(arp, 20, 1);
arp.set(mmac(1), 22); p32(arp, 28, M1); p32(arp, 38, RIP);
r.fromInside(arp);
ok(inside.length === 1 && g16(inside[0], 20) === 2 && inside[0].subarray(22, 28).every((v, k) => v === ROUTER_MAC[k]) && g32(inside[0], 28) === RIP,
  "ARP: who has 10.4.0.254 -- the router's MAC");
// a ping to it
const echo = new Uint8Array(16); echo[0] = 8; p16(echo, 4, 77); p16(echo, 6, 1);
p16(echo, 2, ~sum(echo, 0, 16) & 0xffff);
r.fromInside(ipFrame(ROUTER_MAC, mmac(1), M1, RIP, 1, echo));
const er = inside[1];
ok(er && er[34] === 0 && g32(er, 26) === RIP && g32(er, 30) === M1 && sum(er, 34, 16) === 0xffff && ipOk(er), 'a ping to 10.4.0.254 answered, its checksums right');

// out: none without a lease
r.fromInside(udp(M1, FAR, 5000, 7, Uint8Array.from([1, 2, 3]), u => ipFrame(ROUTER_MAC, mmac(1), M1, FAR, 17, u)));
ok(outside.length === 0 && r.c.lease === 1, 'no lease yet: nothing goes out (counted)');
r.setLease(OIP, 24, GW, DNS, 1500);
ok(outside.length === 1 && g16(outside[0], 20) === 1, 'the lease: a gratuitous ARP');
outside.length = 0;
r.fromInside(udp(M1, FAR, 5000, 7, Uint8Array.from([1, 2, 3]), u => ipFrame(ROUTER_MAC, mmac(1), M1, FAR, 17, u)));
ok(outside.length === 1 && g16(outside[0], 12) === 0x0806 && g32(outside[0], 38) === GW, 'out: the gateway asked for (ARP), the datagram held');
const gwmac = Uint8Array.from([0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f]);
const ans = new Uint8Array(42); ans.set(omac, 0); ans.set(gwmac, 6); p16(ans, 12, 0x0806); p16(ans, 14, 1); p16(ans, 16, 0x0800); ans[18] = 6; ans[19] = 4; p16(ans, 20, 2);
ans.set(gwmac, 22); p32(ans, 28, GW); ans.set(omac, 32); p32(ans, 38, OIP);
r.outside(ans);
const o = outside[1];
ok(o && o.subarray(0, 6).every((v, k) => v === gwmac[k]) && g32(o, 26) === OIP && g32(o, 30) === FAR, '... then sent to the gateway, from our address');
const sport = o ? g16(o, 34) : 0;
ok(sport >= 40000 && sport < 60000 && o[22] === 63, `... from a port of the router's (${sport}), its TTL one less`);
ok(o && ipOk(o) && l4Ok(o), '... its IP and UDP checksums right');
// the answer
outside.length = 0; inside.length = 0;
const back = udp(FAR, OIP, 7, sport, Uint8Array.from([9, 9]), u => ipFrame(omac, gwmac, FAR, OIP, 17, u));
r.outside(back);
const b = inside[0];
ok(b && g32(b, 30) === M1 && g16(b, 36) === 5000 && b.subarray(0, 6).every((v, k) => v === mmac(1)[k]), 'the answer back to the machine, its port');
ok(b && ipOk(b) && l4Ok(b), '... its checksums right');
// DNS to 10.4.0.254 goes to the outside's server
outside.length = 0;
r.fromInside(udp(M1, RIP, 5001, 53, Uint8Array.from([0, 1]), u => ipFrame(ROUTER_MAC, mmac(1), M1, RIP, 17, u)));
ok(outside[0] && g32(outside[0], 30) === DNS && l4Ok(outside[0]), 'DNS to 10.4.0.254 goes to the outside DNS server');
// nothing gets in uninvited; a forward lets a SYN in
inside.length = 0;
const syn = new Uint8Array(20); p16(syn, 0, 1234); p16(syn, 2, 8080); syn[12] = 0x50; syn[13] = 2;
const synf = ipFrame(omac, gwmac, FAR, OIP, 6, syn);
{ let s = sum(synf, 26, 8) + 6 + 20; s = sum(synf, 34, 20, s); p16(synf, 50, ~s & 0xffff); }
r.outside(Uint8Array.from(synf));
ok(inside.length === 0, 'a SYN to a port with no forward: dropped');
ok(r.forward(6, 8080, 0x0a040003, 80, false) === 0 && r.forward(6, 45000, 0x0a040003, 80, false) === -1, "a forward (not one of the router's own ports)");
r.outside(Uint8Array.from(synf));
ok(inside[0] && g32(inside[0], 30) === 0x0a040003 && g16(inside[0], 36) === 80 && l4Ok(inside[0]), '... the SYN goes in to 10.4.0.3:80');
ok(/nic 10\.5\.0\.7\/24 gw 10\.5\.0\.1/.test(r.info()) && /forward tcp 8080 10\.4\.0\.3:80/.test(r.info()), "INFO's lines");
