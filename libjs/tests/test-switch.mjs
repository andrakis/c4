// test-switch.mjs -- the hypervisor's switch in libjs (net.js SwitchTable,
// SwitchPort; hvnet.js; docs/c4pc-network.md "libjs's switch"), under
// node, no images: the table (learning, a network's MACs apart from
// another's, ageing, a slot being written), then ports on BroadcastChannels
// as the page's threads have them -- a frame for a machine goes to it alone
// and the others hear nothing of it; broadcasts and frames for a MAC not
// learnt go to every port of the network and no other's; a port with a
// MAC of its own (Linux's) is learnt from its first frame out; a port that
// moved or stopped is no longer sent to; a frame back to its own port is
// dropped; every frame on a network counted once. A table shared with a
// worker thread. Then hvnet.js: the cards of cardFor on the switch, the
// router answering ARP and ping to one card alone, NETINFO's counts, a
// stopped machine's MACs forgotten; and with no table, the hub as before.
// Last, a stream of 1000 frames between two of five ports: how many frames
// each bystander handled, on the switch and on a hub.
//
//   node libjs/tests/test-switch.mjs
import { Worker } from 'node:worker_threads';
import { SwitchTable, SwitchPort, ChannelPort, hvCard, hvMac, SW_AGE } from '../net.js';
import { HvNet } from '../hvnet.js';
import { RIP, ROUTER_MAC } from '../nat.js';

const ok = (c, m) => { console.log(`${c ? 'ok  ' : 'FAIL'}  ${m}`); if (!c) process.exitCode = 1; return c; };
const sleep = ms => new Promise(res => setTimeout(res, ms));
const g16 = (p, k) => p[k] << 8 | p[k + 1];
const p16 = (p, k, v) => { p[k] = (v >> 8) & 255; p[k + 1] = v & 255; };
const p32 = (p, k, v) => { p[k] = v >>> 24; p[k + 1] = (v >>> 16) & 255; p[k + 2] = (v >>> 8) & 255; p[k + 3] = v & 255; };
const same = (a, b) => a && b && a.length === b.length && a.every((v, k) => v === b[k]);
const BCAST = new Uint8Array(6).fill(255);
const LINUX = Uint8Array.from([0x02, 0x11, 0x22, 0x33, 0x44, 0x55]);
const NOONE = Uint8Array.from([0x52, 0x54, 0x00, 0xc4, 0x00, 0x0e]);
// a frame from SRC to DST, its byte 14 TAG (to tell them apart)
const frame = (dst, src, tag = 0, n = 60) => { const f = new Uint8Array(n); f.set(dst, 0); f.set(src, 6); p16(f, 12, 0x0800); f[14] = tag; return f; };
const ch = `test-switch-${process.pid}`;

// ---- the table ----
{
  const t = new SwitchTable();
  let now = 1000;
  t.now = () => now;
  ok(SwitchTable.ok(t.sab) && !SwitchTable.ok(new SharedArrayBuffer(8)), 'a table, and something that is not one');
  t.claim(1, 0); t.learn(1, hvMac(1), 0);
  t.claim(2, 0);
  t.claim(5, 2); t.learn(5, LINUX, 0);
  ok(t.lookup(0, hvMac(1)) === 1 && t.lookup(0, hvMac(2)) === -1, "port 1's MAC learnt on nat; port 2's not yet");
  ok(t.lookup(2, LINUX) === 5 && t.lookup(0, LINUX) === -1, "a MAC learnt on network 2 is not found on nat");
  t.learn(2, frame(BCAST, hvMac(2)), 6);
  ok(t.lookup(0, hvMac(2)) === 2, "... port 2's, from the source of its first frame");
  t.learn(2, frame(hvMac(1), BCAST), 6);
  ok(t.macs(2).length === 1, 'a broadcast source is never learnt');
  for (let k = 0; k < 6; k++) { now++; t.learn(2, Uint8Array.from([2, 0, 0, 0, 0, k]), 0); }
  ok(t.macs(2).length === 4 && t.lookup(0, hvMac(2)) === -1 && t.lookup(0, Uint8Array.from([2, 0, 0, 0, 0, 5])) === 2,
    'four MACs a port at most: the one longest unseen goes');
  now += SW_AGE + 1;
  ok(t.lookup(0, hvMac(1)) === -1, `a MAC unseen for ${SW_AGE} s is forgotten`);
  t.learn(1, hvMac(1), 0);
  ok(t.lookup(0, hvMac(1)) === 1, '... and learnt again when seen');
  t.claim(1, 2);
  ok(t.lookup(0, hvMac(1)) === -1 && t.lookup(2, hvMac(1)) === -1 && t.seg(1) === 2, 'a port moved: what it had learnt forgotten');
  t.learn(5, LINUX, 0);
  Atomics.add(t.w, t.slot(5), 1);           // its owner writing it
  ok(t.lookup(2, LINUX) === -1, 'a slot being written is not looked at (the frame floods)');
  Atomics.add(t.w, t.slot(5), 1);
  ok(t.lookup(2, LINUX) === 5, '... and is again once written');
  t.clear(5);
  ok(t.lookup(2, LINUX) === -1 && t.seg(5) === 255, 'a port cleared (its machine stopped)');
  t.count(0, 100); t.count(0, 60); t.count(2, 1);
  ok(same(t.counts(0), [2, 160]) && same(t.counts(2), [1, 1]), "the networks' frames and bytes");
  ok(t.slot(16) < 0 && (t.claim(16, 0), t.learn(16, LINUX, 0), t.lookup(0, LINUX) === -1), 'no port 16: its frames all flood');
}

// ---- the table across threads: learnt in a worker, found here ----
{
  const t = new SwitchTable();
  const w = new Worker(`
    const { workerData, parentPort } = require('node:worker_threads');
    import(workerData.url).then(({ SwitchTable }) => {
      const t = new SwitchTable(workerData.sab);
      t.claim(6, 0); t.learn(6, Uint8Array.from([2, 9, 9, 9, 9, 9]), 0);
      parentPort.postMessage('learnt');
    });`, { eval: true, workerData: { sab: t.sab, url: new URL('../net.js', import.meta.url).href } });
  await new Promise(res => w.once('message', res));
  ok(t.lookup(0, Uint8Array.from([2, 9, 9, 9, 9, 9])) === 6, "a MAC learnt on another thread is found on this one (one table)");
  await w.terminate();
}

// ---- ports on the channels ----
{
  const t = new SwitchTable();
  const P = {};
  const got = {};
  for (const [name, id, seg, mac] of [['a', 1, 0, hvMac(1)], ['b', 2, 0, hvMac(2)], ['c', 3, 0, hvMac(3)], ['d', 4, 0, null], ['e', 5, 2, hvMac(5)]]) {
    P[name] = new SwitchPort(ch, id, seg, t, mac);
    got[name] = [];
    P[name].onframe = f => got[name].push(f[14]);
  }
  const reset = () => { for (const k in got) got[k].length = 0; };
  const nat0 = t.counts(0)[0];
  P.a.send(frame(hvMac(2), hvMac(1), 1));
  await sleep(50);
  ok(same(got.b, [1]) && !got.c.length && !got.d.length && !got.e.length && P.a.sent[0] === 1, 'a to b: b alone has it');
  reset();
  P.a.send(frame(BCAST, hvMac(1), 2));
  await sleep(50);
  ok(same(got.b, [2]) && same(got.c, [2]) && same(got.d, [2]) && !got.e.length && !got.a.length, "a broadcast: every other port of nat, none of network 2's");
  reset();
  P.a.send(frame(NOONE, hvMac(1), 3));
  await sleep(50);
  ok(same(got.b, [3]) && same(got.c, [3]) && same(got.d, [3]) && !got.e.length, 'a MAC no port has: to every other port of nat (flood)');
  reset();
  P.a.send(frame(LINUX, hvMac(1), 4));
  await sleep(50);
  ok(got.d.length === 1 && got.b.length === 1, "d's MAC (Linux's own) not learnt yet: flooded, so d has it");
  reset();
  P.d.send(frame(hvMac(1), LINUX, 5));
  await sleep(50);
  ok(same(got.a, [5]) && !got.b.length && !got.c.length, "d's first frame out: to a alone");
  P.a.send(frame(LINUX, hvMac(1), 6));
  await sleep(50);
  ok(same(got.d, [6]) && !got.b.length && !got.c.length, '... and now d is learnt: a to d reaches d alone');
  reset();
  P.a.send(frame(hvMac(5), hvMac(1), 7));
  await sleep(50);
  ok(!got.e.length && got.b.length === 1, "e is on network 2: a's frame for it stays on nat (flooded there), e never has it");
  reset();
  P.a.send(frame(hvMac(1), hvMac(1), 8));
  await sleep(50);
  ok(Object.values(got).every(g => !g.length), "a frame for its own port: dropped");
  // d moves to network 2 (vm net): a new port there, the old one closed
  const d2 = new SwitchPort(ch, 4, 2, t, null);
  P.d.close(); P.d = d2; got.d = []; d2.onframe = f => got.d.push(f[14]);
  reset();
  P.a.send(frame(LINUX, hvMac(1), 9));
  await sleep(50);
  ok(!got.d.length && got.b.length === 1, "d moved to network 2: what it had learnt forgotten, a's frame for it stays on nat");
  // b stops: hvnet.js clears its slot
  t.clear(2);
  reset();
  P.a.send(frame(hvMac(2), hvMac(1), 10));
  await sleep(50);
  ok(got.c.length === 1, 'b stopped (its slot cleared): frames for it flood, as for any MAC not known');
  ok(t.counts(0)[0] - nat0 === 10, `every frame on nat counted once, by its sender, the one dropped too (${t.counts(0)[0] - nat0} of 10)`);
  for (const p of Object.values(P)) p.close();
}

// ---- hvnet.js: the cards, the router, NETINFO ----
{
  const hn = new HvNet(`${ch}-hv`);
  ok(hn.table && SwitchTable.ok(hn.table), 'hvnet.js makes a table, and cardFor gives it');
  const A = hvCard(hn.cardFor(1, 'a')), B = hvCard(hn.cardFor(2, 'b'));
  await sleep(50);
  ok(A.port instanceof SwitchPort && B.port instanceof SwitchPort, "cardFor's cards are the switch's ports");
  const b0 = B.port.heard;
  // a asks for its gateway (a broadcast), then pings it
  const arp = new Uint8Array(42);
  arp.fill(0xff, 0, 6); arp.set(A.mac, 6); p16(arp, 12, 0x0806); p16(arp, 14, 1); p16(arp, 16, 0x0800); arp[18] = 6; arp[19] = 4; p16(arp, 20, 1);
  arp.set(A.mac, 22); p32(arp, 28, A.ip); p32(arp, 38, RIP);
  A.port.send(arp);
  await sleep(50);
  ok(A.q.some(f => g16(f, 12) === 0x0806 && g16(f, 20) === 2 && same(f.subarray(6, 12), ROUTER_MAC)), "a's ARP for 10.4.0.254 answered, to a");
  ok(B.port.heard - b0 === 1 && !B.q.some(f => g16(f, 12) === 0x0806 && g16(f, 20) === 2), "... b heard a's ARP (a broadcast) and not the answer");
  const echo = new Uint8Array(42);
  echo.set(ROUTER_MAC, 0); echo.set(A.mac, 6); p16(echo, 12, 0x0800);
  echo[14] = 0x45; p16(echo, 16, 28); echo[22] = 64; echo[23] = 1; p32(echo, 26, A.ip); p32(echo, 30, RIP);
  { let s = 0; for (let i = 14; i < 34; i += 2) s += g16(echo, i); while (s > 0xffff) s = (s & 0xffff) + (s >>> 16); p16(echo, 24, ~s & 0xffff); }
  echo[34] = 8; p16(echo, 38, 7); p16(echo, 40, 1);
  { let s = 0; for (let i = 34; i < 42; i += 2) s += g16(echo, i); while (s > 0xffff) s = (s & 0xffff) + (s >>> 16); p16(echo, 36, ~s & 0xffff); }
  A.q.length = 0;
  A.port.send(echo);
  await sleep(50);
  ok(A.q.some(f => g16(f, 12) === 0x0800 && f[34] === 0), "a's ping to 10.4.0.254 answered, to a");
  ok(B.port.heard - b0 === 1 && A.port.sent[2] === 1, "... b heard none of it; a's ping went to the router's own channel");
  ok(hn.nets[0].port.sent[0] === 2, "... and the router's two answers to a's port alone");
  const nl = hn.infoAll(() => ({ up: true, c: [0, 0, 0, 0, 0], ip: 0 }));
  ok(/^network 0 nat nat 10\.4\.0\.0\/24 gw 10\.4\.0\.254 outside frames 4 bytes 1/m.test(nl), "NETINFO: nat's 4 frames, every one once");
  ok(/\nnetmac 52:54:00:c4:00:01$/.test(hn.portInfo(1)), "INFO: a's MAC, the one it was given");
  hn.down(2);
  ok(new SwitchTable(hn.table).lookup(0, B.mac) === -1, "b stopped (hv.js halted): its MACs forgotten");
  A.close(); B.close(); hn.close();
}

// ---- no table: a hub, as before ----
{
  const C = hvCard({ channel: `${ch}-hub`, id: 1, name: 'c', hv: true, seg: 0 });
  ok(C.port instanceof ChannelPort, 'a card with no table is a station of a hub (ChannelPort)');
  C.close();
}

// ---- 1000 frames between two of five ports: what the other three handle ----
{
  const run = async hub => {
    const t = new SwitchTable(), c = `${ch}-${hub ? 'hub' : 'sw'}`;
    const P = [1, 2, 3, 4, 5].map(id => hub ? new ChannelPort(c) : new SwitchPort(c, id, 0, t, hvMac(id)));
    const n = P.map(() => 0);
    P.forEach((p, k) => { p.onframe = () => n[k]++; });
    for (let i = 0; i < 1000; i++) P[0].send(frame(hvMac(2), hvMac(1), i & 255, 1000));
    for (let i = 0; i < 200 && n[1] < 1000; i++) await sleep(10);
    P.forEach(p => p.close());
    return n;
  };
  const sw = await run(false), hub = await run(true);
  console.log(`      frames handled, 1000 from port 1 to 2: switch ${sw.slice(1).join(' ')}, hub ${hub.slice(1).join(' ')}`);
  ok(sw[1] === 1000 && sw[2] + sw[3] + sw[4] === 0, 'the switch: 2 has all 1000, the three bystanders none');
  ok(hub[1] === 1000 && hub[2] === 1000, '(a hub: every bystander handles all 1000)');
}
console.log(process.exitCode ? 'test-switch: FAILURES' : 'test-switch: all passed');
