// test-nat.mjs -- the hypervisor's router in libjs (nat.js, nat.c's port):
// ARP and pings for 10.4.0.254 answered on the switch; a machine's UDP
// datagram goes out as the router's (its address, a port of 40000-59999,
// the checksums right), after ARP for the gateway; the answer comes back
// to the machine; DNS to 10.4.0.254 goes to the outside's server; a
// forward lets a SYN in; nothing else gets in.
//
// Then the networks (docs/c4pc-network.md, "Networks"): a NAT network lab
// (10.3.0.0/24) whose gateway 10.3.0.254 answers ARP and ping with MAC
// 52:54:00:c4:02:fe, its machines' datagrams NATed out and back; nat not
// reached from it; a host-only iso whose gateway answers and nothing goes
// past (no NAT, no DNS, no forward); a machine with a MAC of its own
// (Linux's) answered at that MAC, learnt from what it sent; and hvnet.js's
// commands (C_NETDEF,
// C_NETDEL, C_NETMODE, C_NETINFO): networks made and refused, a card moved
// onto lab over the control channel (its address, route and the gateway's
// ARP answer on lab's channel), unplugged, NETINFO's and INFO's lines.
import { Router, RIP, ROUTER_MAC } from '../nat.js';
import { HvNet } from '../hvnet.js';
import { hvCard } from '../net.js';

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
const inside = [], outside = [], segs = [];
const port = { send: f => outside.push(Uint8Array.from(f)), onframe: null };
const omac = Uint8Array.from([0x02, 0xc4, 1, 2, 3, 4]);
const r = new Router((f, seg) => { inside.push(Uint8Array.from(f)); segs.push(seg); }, port, omac);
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

// ---- the networks: lab (2) 10.3.0.0/24 with its way out, iso (3) host-only ----
const LAB = 0x0a030000, LGW = 0x0a0300fe, L1 = 0x0a030002, ISO = 0x0a060000, IGW = 0x0a0600fe, I1 = 0x0a060003;
const lmac = Uint8Array.from([0x52, 0x54, 0x00, 0xc4, 0x02, 0xfe]), imac = Uint8Array.from([0x52, 0x54, 0x00, 0xc4, 0x03, 0xfe]);
r.net(2, true, LAB, 24, LGW, true);
r.net(3, true, ISO, 24, IGW, false);
const same = (a, b) => a && b && a.length === b.length && a.every((v, k) => v === b[k]);
function arpFor(smac, sip, tip) {
  const f = new Uint8Array(42);
  f.fill(0xff, 0, 6); f.set(smac, 6); p16(f, 12, 0x0806); p16(f, 14, 1); p16(f, 16, 0x0800); f[18] = 6; f[19] = 4; p16(f, 20, 1);
  f.set(smac, 22); p32(f, 28, sip); p32(f, 38, tip);
  return f;
}
inside.length = 0; segs.length = 0;
r.fromInside(arpFor(mmac(1), L1, LGW), 2);
ok(inside[0] && segs[0] === 2 && same(inside[0].subarray(22, 28), lmac) && g32(inside[0], 28) === LGW,
  "lab: ARP for its gateway 10.3.0.254 -- 52:54:00:c4:02:fe, onto lab");
r.fromInside(arpFor(mmac(1), L1, RIP), 2);
ok(inside.length === 1, "lab: nat's gateway (10.4.0.254) not answered there");
r.fromInside(ipFrame(lmac, mmac(1), L1, LGW, 1, echo), 2);
ok(inside[1] && segs[1] === 2 && inside[1][34] === 0 && g32(inside[1], 26) === LGW && same(inside[1].subarray(6, 12), lmac), 'lab: a ping to its gateway answered');
ok(JSON.stringify(r.route(2)) === JSON.stringify({ gw: LGW, dns: LGW, bits: 24, mtu: 1500 }), "lab's route: gateway and DNS 10.3.0.254");
outside.length = 0; inside.length = 0; segs.length = 0;
r.fromInside(udp(L1, FAR, 6000, 7, Uint8Array.from([4, 5]), u => ipFrame(lmac, mmac(1), L1, FAR, 17, u)), 2);
const lo = outside[0];
ok(lo && g32(lo, 26) === OIP && g32(lo, 30) === FAR && ipOk(lo) && l4Ok(lo), "lab: a machine's datagram goes out as the router's");
const lport = lo ? g16(lo, 34) : 0;
r.outside(udp(FAR, OIP, 7, lport, Uint8Array.from([6]), u => ipFrame(omac, gwmac, FAR, OIP, 17, u)));
ok(inside[0] && segs[0] === 2 && g32(inside[0], 30) === L1 && same(inside[0].subarray(0, 6), mmac(1)) && same(inside[0].subarray(6, 12), lmac) && l4Ok(inside[0]),
  '... its answer back onto lab, to 10.3.0.2 (52:54:00:c4:00:01)');
outside.length = 0; inside.length = 0;
r.fromInside(udp(L1, 0x0a040003, 6001, 7, Uint8Array.from([1]), u => ipFrame(lmac, mmac(1), L1, 0x0a040003, 17, u)), 2);
ok(outside.length === 0 && inside.length === 0 && r.netCounts(2)[3] === 1, 'lab does not reach nat (10.4.0.3): dropped, counted "other"');
// iso, host-only
inside.length = 0; segs.length = 0;
r.fromInside(arpFor(mmac(3), I1, IGW), 3);
ok(inside[0] && segs[0] === 3 && same(inside[0].subarray(22, 28), imac), "iso (host-only): its gateway answers ARP");
r.fromInside(ipFrame(imac, mmac(3), I1, IGW, 1, echo), 3);
ok(inside[1] && inside[1][34] === 0 && g32(inside[1], 26) === IGW, '... and ping');
ok(r.route(3).dns === 0 && r.route(3).gw === IGW, "... its route has no DNS server");
outside.length = 0;
r.fromInside(udp(I1, FAR, 6002, 7, Uint8Array.from([1]), u => ipFrame(imac, mmac(3), I1, FAR, 17, u)), 3);
r.fromInside(udp(I1, IGW, 6003, 53, Uint8Array.from([0, 1]), u => ipFrame(imac, mmac(3), I1, IGW, 17, u)), 3);
ok(outside.length === 0 && r.netCounts(3)[2] === 2, 'iso: nothing out, DNS neither (2 counted host-only)');
ok(r.forward(6, 8081, L1, 80, false, 2) === 0 && r.forward(6, 8082, I1, 80, false, 3) === -1 && r.forward(6, 8083, 0x0a040005, 80, false, 2) === -1,
  'a forward to lab; none into iso, nor to an address off the network');
r.net(3, true, ISO, 24, IGW, true);
ok(r.route(3).dns === IGW, "iso given its way out: DNS in its route");
r.net(2, false, 0, 0, 0, 0);
ok(r.route(2) === null && !/8081/.test(r.info()), "lab gone: no route, its forward gone");
// a machine with a MAC of its own (Linux's, not 52:54:00:c4:00:ID): what
// comes back for it goes to the MAC it sent from
{
  const M9 = 0x0a04000a, own = Uint8Array.from([0x02, 0x11, 0x22, 0x33, 0x44, 0x55]);
  outside.length = 0; inside.length = 0;
  r.fromInside(udp(M9, FAR, 5002, 7, Uint8Array.from([7]), u => ipFrame(ROUTER_MAC, own, M9, FAR, 17, u)));
  const o9 = outside[0], p9 = o9 ? g16(o9, 34) : 0;
  r.outside(udp(FAR, OIP, 7, p9, Uint8Array.from([8]), u => ipFrame(omac, gwmac, FAR, OIP, 17, u)));
  ok(inside[0] && g32(inside[0], 30) === M9 && same(inside[0].subarray(0, 6), own) && l4Ok(inside[0]),
    "a machine with a MAC of its own (Linux's): its answer comes back to that MAC");
  r.net(0, true, 0x0a040000, 24, RIP, true);
  inside.length = 0;
  r.fromInside(udp(M9, FAR, 5003, 7, Uint8Array.from([9]), u => ipFrame(ROUTER_MAC, own, M9, FAR, 17, u)));
  r.outside(udp(FAR, OIP, 7, g16(outside[outside.length - 1], 34), Uint8Array.from([1]), u => ipFrame(omac, gwmac, FAR, OIP, 17, u)));
  ok(inside[0] && same(inside[0].subarray(0, 6), own), "... and still known after nat is set again with the same subnet");
}
r.close();

// ---- hvnet.js: the commands, the cards, NETINFO ----
const sleep = ms => new Promise(res => setTimeout(res, ms));
const hn = new HvNet(`test-nat-${process.pid}`);
const said = [];
let memText = '';
const hv = {
  out: t => said.push(t),
  vms: [{ state: 2 }, { state: 2, name: 'a' }, { state: 1, name: 'b' }, { state: 0 }],
  rdStr: a => ({ 1: 'lab', 2: 'iso', 3: 'nat' })[a] || '',
  wrText: (a, t, max) => { memText = t.slice(0, max - 1); return memText.length; },
  portStat: id => ({ up: id < 2, c: [10 + id, 20, 300, 400, 0], ip: 0 }),
};
const def = (idx, bits, outside, base, name) => hn.command(26, [idx | bits << 8 | outside << 16, base, name, 0], hv);
ok(def(255, 24, 1, LAB, 1) === 2 && /network 2 lab 10\.3\.0\.0\/24, its way out on/.test(said.join('')), 'NETDEF: lab made, network 2');
ok(def(255, 24, 0, ISO, 2) === 3, '... iso, host-only, network 3');
ok(hn.netdef(255, 'bad', 0x0a030080, 25, 1) === -3, '... one overlapping lab refused (-3)');
ok(hn.netdef(255, 'none', 0x0a070000, 24, 1) === -1 && hn.netdef(255, 'x', 0x0a070000, 30, 1) === -1 && hn.netdef(255, 'x', 0x0a070001, 24, 1) === -1,
  '... a bad name, prefix or subnet refused (-1)');
ok(def(255, 24, 1, 0x0a040000, 3) === 0 && hn.netdef(255, 'lab', LAB, 24, 1) === 2, "... nat and lab by their names: changed in place (0, 2)");
const a = hvCard(hn.cardFor(1, 'a'));
await sleep(50);
ok(a.ip === 0x0a040002 && (a.read32(0x580) & 1), 'a card starts on nat, 10.4.0.2, its link up');
ok(hn.command(24, [1 | 2 << 8, 0, 0, 0], hv) === 0 && /vm1 on network 2/.test(said.join('')), 'NETMODE: a onto lab');
await sleep(100);
ok(a.ip === 0x0a030002 && a.route && a.route.gw === LGW && a.route.dns === LGW && (a.read32(0x580) & 4), '... the card moved at once: 10.3.0.2, gateway and DNS 10.3.0.254, STATUS 4');
a.port.send(arpFor(a.mac, a.ip, LGW));
await sleep(100);
ok(a.q.some(f => g16(f, 12) === 0x0806 && g16(f, 20) === 2 && same(f.subarray(22, 28), lmac)), "... lab's gateway answers it there, on lab's channel");
ok(hn.nets[2].port.sent[0] === 1, "... to a's own port (the switch's), not to all of lab");
ok(a.resolve('control') === 0x0a040001 && a.resolve('vm1') === 0x0a030002, '... names: control 10.4.0.1, vm1 (itself) 10.3.0.2');
ok(hn.portInfo(1) === 'netmode nat 10.3.0.2 net lab\nnetmac 52:54:00:c4:00:01' && hn.portInfo(0).startsWith('netmode nat 10.4.0.1\n'),
  "INFO's netmode: lab's name, none for nat");
ok(hn.command(27, [2, 0, 0, 0], hv) === -2, 'NETDEL: lab not deleted while a is on it (-2)');
const n = hn.command(28, [0x1000, 4096, 0, 0], hv);
ok(n === memText.length && /^network 0 nat nat 10\.4\.0\.0\/24 gw 10\.4\.0\.254 outside frames \d+ bytes \d+ rout 0 rin 0 hostonly 0 other 0$/m.test(memText),
  "NETINFO: nat's line");
ok(/^network 1 lan bridge card no frames 0 bytes 0$/m.test(memText), '... lan, no card (no relay)');
ok(/^network 2 lab nat 10\.3\.0\.0\/24 gw 10\.3\.0\.254 outside frames [1-9]\d* bytes [1-9]\d* rout 0 rin 0 hostonly 0 other 0$/m.test(memText), "... lab's, its frames counted");
ok(/^network 3 iso nat 10\.6\.0\.0\/24 gw 10\.6\.0\.254 hostonly frames 0 bytes 0 /m.test(memText), "... iso's, host-only");
ok(/^port 0 control net 0 ip 10\.4\.0\.1 up rx 10 tx 20 rxbytes 300 txbytes 400 drops 0$/m.test(memText) &&
  /^port 1 a net 2 ip 10\.3\.0\.2 up rx 11 /m.test(memText), "... the ports: control on nat, a on lab");
ok(hn.command(28, [0x1000, 20, 0, 0], hv) === 19, '... cut to the room given');
ok(hn.command(24, [1 | 255 << 8, 0, 0, 0], hv) === 0 && /vm1 unplugged/.test(said.join('')), 'NETMODE 255: a unplugged');
await sleep(100);
ok(a.ip === 0 && !(a.read32(0x580) & 1), '... no link, no address');
ok(hn.portInfo(1).startsWith('netmode none\n') && /^port 1 a net none ip 0\.0\.0\.0 /m.test(hn.infoAll(hv.portStat)), "... INFO and NETINFO say none");
ok(hn.command(24, [3 | 2 << 8, 0, 0, 0], hv) === -1 && hn.command(24, [1 | 5 << 8, 0, 0, 0], hv) === -1 && hn.command(24, [1 | 1 << 8, 0, 0, 0], hv) === -1,
  'NETMODE refused: a machine not made, a network not made, lan with no relay');
ok(hn.command(27, [2, 0, 0, 0], hv) === 0 && hn.command(27, [2, 0, 0, 0], hv) === -1 && hn.command(27, [0, 0, 0, 0], hv) === -1, 'NETDEL: lab deleted once empty; not twice; nat never');
ok(hn.command(24, [1 | 0 << 8, 0, 0, 0], hv) === 0, 'a back on nat');
await sleep(100);
ok(a.ip === 0x0a040002 && (a.read32(0x580) & 1) && a.route.gw === RIP, '... 10.4.0.2 again, its link up');
hn.forget(1);
ok(!/^port 1 /m.test(hn.infoAll(hv.portStat)), "a deleted: its port forgotten");
a.close(); hn.close();
