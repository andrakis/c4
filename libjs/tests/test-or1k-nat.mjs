// test-or1k-nat.mjs - Linux on OpenRISC 1000 on the hypervisor's nat, under
// node (docs/c4pc-network.md, "libjs's switch"): or1k.js's Or1kMachine as
// the page runs it (its Worker jor1k's under worker_threads, as
// test-or1k.mjs's), its card a port on hvnet.js's switch, behind its router,
// and a way out of the router's here in the process (a gateway at 10.5.0.1
// that answers ARP, ping and DNS, in place of a relay). On the switch too:
// a peer, a C4IX-like card at 10.4.0.3 (it answers ARP and ping), and a
// bystander at 10.4.0.4 that only listens.
//
//   - or1k.js writes Linux's /etc: its address 10.4.0.2, gateway and DNS
//     10.4.0.254, and /etc/hosts the network's machines (hostsFor);
//   - Linux pings the router, the peer by name, the outside's gateway
//     through the router's NAT, and looks a name up through it;
//   - the peer pings Linux at the MAC the switch learnt from Linux's
//     frames, and Linux pings it back;
//   - the bystander hears none of their unicast, only broadcasts.
//
//   node libjs/tests/test-or1k-nat.mjs
//
// The sysroot (not in git) is $OR1K_SYSROOT, libjs/or1k/sysroot or
// a clone of andrakis/c4-or1k-sysroot; with none the test says so and is skipped.

import { Worker as NodeWorker } from 'node:worker_threads';
import { existsSync } from 'node:fs';
import { homedir } from 'node:os';
import { pathToFileURL } from 'node:url';
import { SwitchPort, hvMac } from '../net.js';
import { HvNet } from '../hvnet.js';
import { Or1kMachine, hostsFor } from '../or1k.js';

const here = new URL('.', import.meta.url);
const dirs = [process.env.OR1K_SYSROOT, new URL('../or1k/sysroot', here).pathname, `${homedir()}/git/c4-or1k-sysroot`].filter(Boolean);
const dir = dirs.find(d => existsSync(`${d}/or1k/vmlinux.bin.bz2`));
if (!dir) {
  console.log(`test-or1k-nat: no sysroot at ${dirs.join(', ')} (OR1K_SYSROOT): skipped`);
  process.exit(0);
}
const root = pathToFileURL(dir).href.replace(/\/?$/, '/');
let fail = 0;
const ok = (what, cond, more = '') => {
  console.log(`test-or1k-nat: ${what} ${cond ? 'OK' : 'FAILED'}${!cond && more ? '\n  ' + String(more).slice(-1200).replace(/\n/g, '\n  ') : ''}`);
  if (!cond) fail = 1;
  return cond;
};
const sleep = ms => new Promise(r => setTimeout(r, ms));
const until = async (f, ms) => { for (const t = Date.now(); Date.now() - t < ms; await sleep(100)) if (f()) return true; return !!f(); };
const ipstr = a => `${a >>> 24}.${(a >>> 16) & 255}.${(a >>> 8) & 255}.${a & 255}`;
const macstr = m => Array.from(m, x => x.toString(16).padStart(2, '0')).join(':');

// ---- the frames ------------------------------------------------------------
const g16 = (b, o) => (b[o] << 8) | b[o + 1];
const g32 = (b, o) => ((b[o] << 24) | (b[o + 1] << 16) | (b[o + 2] << 8) | b[o + 3]) >>> 0;
const p16 = (b, o, v) => { b[o] = (v >> 8) & 255; b[o + 1] = v & 255; };
const p32 = (b, o, v) => { b[o] = v >>> 24; b[o + 1] = (v >>> 16) & 255; b[o + 2] = (v >>> 8) & 255; b[o + 3] = v & 255; };
function sum(b, o, n, s = 0) { for (let i = 0; i < n; i += 2) s += (b[o + i] << 8) | (i + 1 < n ? b[o + i + 1] : 0); return s; }
const fin = s => { while (s > 0xffff) s = (s & 0xffff) + (s >>> 16); return ~s & 0xffff; };
const BCAST = [255, 255, 255, 255, 255, 255];
function eth(dst, src, type, n) { const f = new Uint8Array(Math.max(60, 14 + n)); f.set(dst, 0); f.set(src, 6); p16(f, 12, type); return f; }
function arp(op, smac, sip, tmac, tip) {
  const f = eth(op === 1 ? BCAST : tmac, smac, 0x806, 28);
  f.set([0, 1, 8, 0, 6, 4, 0, op], 14); f.set(smac, 22); p32(f, 28, sip); f.set(op === 1 ? [0, 0, 0, 0, 0, 0] : tmac, 32); p32(f, 38, tip);
  return f;
}
// an IPv4 packet of PROTO, PAYLOAD (its checksum filled in by DONE) from SRC to DST
function ip4(dmac, smac, proto, src, dst, payload) {
  const f = eth(dmac, smac, 0x800, 20 + payload.length);
  f[14] = 0x45; p16(f, 16, 20 + payload.length); f[22] = 64; f[23] = proto; p32(f, 26, src); p32(f, 30, dst);
  p16(f, 24, fin(sum(f, 14, 20)));
  f.set(payload, 34);
  return f;
}
function icmp(type, id, seq, data) {
  const p = new Uint8Array(8 + data.length);
  p[0] = type; p16(p, 4, id); p16(p, 6, seq); p.set(data, 8);
  p16(p, 2, fin(sum(p, 0, p.length)));
  return p;
}
function udp(src, dst, sport, dport, data) {
  const p = new Uint8Array(8 + data.length);
  p16(p, 0, sport); p16(p, 2, dport); p16(p, 4, p.length); p.set(data, 8);
  const ph = new Uint8Array(12); p32(ph, 0, src); p32(ph, 4, dst); ph[9] = 17; p16(ph, 10, p.length);
  p16(p, 6, fin(sum(p, 0, p.length, sum(ph, 0, 12))) || 0xffff);
  return p;
}
const isArp = (f, op) => f.length >= 42 && g16(f, 12) === 0x806 && f[21] === op;
const isIp = (f, proto) => f.length >= 34 && g16(f, 12) === 0x800 && f[23] === proto;

// ---- the network: hvnet.js's switch and router, and a way out ---------------
const ch = `c4or1knat-${process.pid}`;
const hn = new HvNet(ch);
const GW = 0x0a050001, OUTIP = 0x0a05000a, GWMAC = Uint8Array.from([2, 0, 0, 0, 0, 1]), NAMEIP = 0x0a050063;
const outside = {
  onframe: null, pings: 0, dns: 0,
  send(f) { gateway(f); },
};
hn.router.port = outside;
outside.onframe = f => hn.router.outside(f);
hn.router.setLease(OUTIP, 16, GW, GW, 1500);
const toRouter = f => setTimeout(() => outside.onframe(f), 0);
// the outside's gateway: ARP for 10.5.0.1, ping to it, DNS (every name 10.5.0.99)
function gateway(f) {
  const rmac = f.subarray(6, 12);
  if (isArp(f, 1) && g32(f, 38) === GW) { toRouter(arp(2, GWMAC, GW, rmac, g32(f, 28))); return; }
  if (isIp(f, 1) && g32(f, 30) === GW && f[34] === 8) {
    outside.pings++;
    const n = g16(f, 16) - 20;
    toRouter(ip4(rmac, GWMAC, 1, GW, g32(f, 26), icmp(0, g16(f, 38), g16(f, 40), f.slice(42, 34 + n))));
    return;
  }
  if (isIp(f, 17) && g32(f, 30) === GW && g16(f, 36) === 53) {
    outside.dns++;
    const q = f.slice(42, 34 + g16(f, 38));
    const a = new Uint8Array(q.length + 16);
    a.set(q, 0); p16(a, 2, 0x8180); p16(a, 6, 1); p16(a, 8, 0); p16(a, 10, 0);
    a.set([0xc0, 12, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4], q.length); p32(a, q.length + 12, NAMEIP);
    // (AAAA and the rest: no answer)
    let o = 12; while (o < q.length && q[o]) o += q[o] + 1;
    const qtype = g16(q, o + 1);
    const body = qtype === 1 ? a : (() => { const r = q.slice(); p16(r, 2, 0x8180); return r; })();
    toRouter(ip4(rmac, GWMAC, 17, GW, g32(f, 26), udp(GW, g32(f, 26), 53, g16(f, 34), body)));
  }
}

// the peer (port 2) and the bystander (port 3): cards for them first, so
// Linux's /etc/hosts has them
const ps = hn.cardFor(2, 'peer'), bs = hn.cardFor(3, 'by');
const PEERIP = ps.ip >>> 0, PMAC = hvMac(2);
const peer = new SwitchPort(ch, 2, ps.seg, hn.table, PMAC);
const pr = { echoes: 0, replies: 0, linuxMac: null };
peer.onframe = f => {
  if (isArp(f, 1) && g32(f, 38) === PEERIP) { peer.send(arp(2, PMAC, PEERIP, f.subarray(22, 28), g32(f, 28))); return; }
  if (isArp(f, 2) && g32(f, 28) === LINUXIP) { pr.linuxMac = f.slice(22, 28); return; }
  if (isIp(f, 1) && g32(f, 30) === PEERIP) {
    if (f[34] === 8) {
      pr.echoes++;
      const n = g16(f, 16) - 20;
      peer.send(ip4(f.subarray(6, 12), PMAC, 1, PEERIP, g32(f, 26), icmp(0, g16(f, 38), g16(f, 40), f.slice(42, 34 + n))));
    } else if (f[34] === 0 && g16(f, 38) === 0x4334) pr.replies++;
  }
};
const by = new SwitchPort(ch, 3, bs.seg, hn.table, hvMac(3));
const bys = { uni: 0, bcast: 0, what: [] };
by.onframe = f => {
  if (f[0] & 1) { bys.bcast++; return; }
  bys.uni++;
  if (bys.what.length < 8) bys.what.push(`${macstr(f.subarray(6, 12))} > ${macstr(f.subarray(0, 6))} type ${g16(f, 12).toString(16)}`);
};

// ---- Linux, as the page starts it (hvhub.js startOr1k) ----------------------
// what the page has and node has not: a Worker (jor1k's, node-worker.cjs) and location
let werr = '';
globalThis.location = { href: root };
globalThis.Worker = class {
  constructor() {
    this.w = new NodeWorker(new URL('../or1k/node-worker.cjs', here), { stderr: true });
    this.w.stderr.on('data', d => { werr += d; });
    this.w.on('message', data => { if (this.onmessage) this.onmessage({ data }); });
    this.w.on('error', e => { if (this.onerror) this.onerror(e); });
  }
  postMessage(m, t) { this.w.postMessage(m, t); }
  terminate() { this.w.terminate(); }
};
const spec = hn.cardFor(1, 'linux');
const LINUXIP = spec.ip >>> 0;
const vm = new Or1kMachine({});
let out = '';
vm.on('out', b => { out += String.fromCharCode(...b); });
vm.on('error', e => { out += `\n[error ${e.message}]\n`; });
const run = async (line, re, ms = 30000) => { out = ''; vm.write(line + '\n'); await until(() => re.test(out), ms); return out.replace(/\r/g, ''); };

try {
  ok(`hostsFor: the network's machines by name and vmID (${ipstr(LINUXIP)}, peer ${ipstr(PEERIP)})`,
    hostsFor([[0, 'control', 0x0a040001], [2, 'peer', 0x0a040003], [5, 'far', 0x0a050003], [6, 'off', 0]], 0x0a040002, 24, ipstr) ===
    '127.0.0.1\tlocalhost\n10.4.0.1\tcontrol vm0\n10.4.0.3\tpeer vm2\n');
  const t0 = Date.now();
  await vm.start({ sysroot: root, arenaMb: 64, net: spec });
  ok("Linux's card is a port on the switch (net.js SwitchPort)", vm.net instanceof SwitchPort && vm.net.id === 1);
  await until(() => /Linux version[\s\S]*\$ $/.test(out), 180000);
  const boot = out.replace(/\r/g, '');
  ok(`it boots to a shell (${((Date.now() - t0) / 1000).toFixed(1)} s)`, /\$ $/.test(boot), boot);
  let t = await run('cat /etc/hosts /etc/resolv.conf; (/sbin/ifconfig eth0 || ip addr show eth0) 2>&1; echo etc-done', /etc-done\r?\n[\s\S]*\$ $/);
  ok('its /etc/hosts: the network\'s machines (peer vm2, by vm3, control vm0)',
    /10\.4\.0\.3\s+peer vm2/.test(t) && /10\.4\.0\.4\s+by vm3/.test(t) && /10\.4\.0\.1\s+control vm0/.test(t) && !/linux vm1[\s\S]*linux vm1/.test(t), t);
  ok("its address 10.4.0.2 and the router's DNS (or1k.js's /etc)", /inet (addr:)?10\.4\.0\.2\b/.test(t) && /nameserver 10\.4\.0\.254/.test(t), t);
  // from here, the bystander counts
  bys.uni = 0; bys.bcast = 0; bys.what = [];
  t = await run('ping -c 2 10.4.0.254', /packet loss/, 30000);
  ok('Linux pings the router (10.4.0.254)', /2 packets transmitted, 2 (packets )?received/.test(t), t);
  const macs = hn.sw.macs(1).map(macstr);
  ok(`the switch learnt Linux's MAC from its frames (${macs.join(' ')})`, macs.length >= 1 && macs.includes(macstr(hvMac(1))), macs);
  t = await run('ping -c 2 peer', /packet loss|bad address|unknown host/, 30000);
  ok(`Linux pings the peer by name (/etc/hosts), and the peer answers (${pr.echoes} echoes)`, /PING peer \(10\.4\.0\.3\)/.test(t) && /2 packets transmitted, 2 (packets )?received/.test(t) && pr.echoes >= 2, t);
  t = await run('ping -c 2 10.5.0.1', /packet loss/, 30000);
  ok(`Linux pings the outside's gateway through the router's NAT (${outside.pings} there)`, /2 packets transmitted, 2 (packets )?received/.test(t) && outside.pings >= 2, t);
  t = await run('nslookup example.test; echo ns-done', /ns-done\r?\n[\s\S]*\$ $/, 30000);
  ok(`Linux looks a name up through the router's DNS (${outside.dns} queries outside)`, /10\.5\.0\.99/.test(t) && outside.dns >= 1, t);
  // the peer pings Linux: ARP first, then echoes to the MAC it answered from
  peer.send(arp(1, PMAC, PEERIP, null, LINUXIP));
  await until(() => pr.linuxMac, 10000);
  ok(`the peer finds Linux by ARP (${pr.linuxMac ? macstr(pr.linuxMac) : 'no answer'})`, pr.linuxMac && macstr(pr.linuxMac) === macstr(hvMac(1)));
  if (pr.linuxMac) for (let k = 1; k <= 3; k++) peer.send(ip4(pr.linuxMac, PMAC, 1, PEERIP, LINUXIP, icmp(8, 0x4334, k, new Uint8Array(32).fill(k))));
  await until(() => pr.replies >= 3, 10000);
  ok(`the peer pings Linux and it answers (${pr.replies} of 3)`, pr.replies === 3);
  const sent = vm.net.sent;
  ok(`Linux's frames went to their ports alone (to a port ${sent[0]}, flooded ${sent[1]}, to the router ${sent[2]})`, sent[0] >= 5 && sent[2] >= 5, sent);
  ok(`the bystander heard none of their unicast, only broadcasts (${bys.bcast})`, bys.uni === 0, bys.what.join('\n'));
  ok('the NAT network counted its frames (NETINFO)', hn.netCounts(0)[0] > 20, hn.netCounts(0));
  ok('V8 took the asm.js core (no "Invalid asm.js")', !/Invalid asm\.js/.test(werr), werr);
} catch (e) {
  ok(`the test ran (${e.stack || e.message})`, false, out);
} finally {
  vm.terminate();
  peer.close(); by.close();
  hn.close && hn.close();
}
console.log(fail ? 'test-or1k-nat: FAILED' : 'test-or1k-nat: all passed');
process.exit(fail);
