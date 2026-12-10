// hvguest.mjs - a guest of the hypervisor (hv.js) under node: cli.js --hv
// runs each machine VM 0 starts on a worker_thread of its own, here, as
// the page runs each in a Worker of its own (worker.js). workerData is
// hv.js's start message, its system resolved by cli.js to files:
//   { id, runId, name, mb, cpus, mmu, argv, mhz, sab,
//     image (bytes), tar (bytes, the boot archive) | sysDisk (a directory),
//     disk, diskSab, diskSectors (its hd0's extents in the PC disk) }
// Messages from cli.js: { op: 'stop', now }, 'pause', 'resume',
// { op: 'send', bytes }, 'kill'. Paced to the real clock, as the page's
// guests are; its console is its slot's (HvGuest) and, a line at a time,
// VM 0's log.

import { parentPort, workerData, Worker } from 'node:worker_threads';
import { readFileSync, readdirSync, statSync, existsSync } from 'node:fs';
import { join } from 'node:path';
import { createMachine, boot } from './boot.js';
import { STOP } from './c4m.js';
import { HvGuest, guestDisks } from './hv.js';
import { untar } from './kept.js';
import { LazyFiles } from './lazy.js';
import { loadAccel, accelManifest } from './accel.js';
import * as netmod from './net.js';

const g = workerData;

// its drive 0: the boot archive's files, or the host's disk read on demand
function drive0() {
  if (g.tar) {
    const files = new Map();
    for (const [n, b] of untar(g.tar).files) files.set(n, b);
    return files;
  }
  if (!g.sysDisk) return new Map();
  const dir = g.sysDisk;
  const ix = join(dir, 'index.json');
  let index;
  if (existsSync(ix)) index = JSON.parse(readFileSync(ix, 'utf8'));
  else {
    index = [];
    const walk = rel => {
      for (const n of readdirSync(rel ? join(dir, rel) : dir)) {
        const r = rel ? `${rel}/${n}` : n, st = statSync(join(dir, r));
        if (st.isDirectory()) walk(r); else index.push([r, st.size]);
      }
    };
    walk('');
  }
  return new LazyFiles(index, name => { try { return new Uint8Array(readFileSync(join(dir, name))); } catch { return null; } });
}

const hv = new HvGuest(g.sab, g.id, g.runId, m => parentPort.postMessage(m));
let halted = false, paused = false, wake = null;
const poke = () => { if (wake) { const w = wake; wake = null; w(); } };

await loadAccel(await accelManifest()).catch(() => {});
// its card: on the machines' switch (hvnet.js), or bridged onto the relay
let card = null;
if (g.net && g.net.channel) card = netmod.hvCard({ hv: true, name: g.name, ...g.net, id: g.id });
else if (g.net && g.net.relay && netmod.relayCard) card = netmod.relayCard(g.net.relay, { name: g.name });
if (card) card.onwake = () => poke();
const machine = createMachine({
  net: card,
  arenaMb: g.mb, drives: [{ files: drive0(), writable: false, sink: null }], mhz: g.mhz || 200,
  cpus: g.cpus > 1 ? g.cpus : 0, mmu: !!g.mmu, hv,
  disks: guestDisks(g),
  onByte: b => hv.conByte(b),
});
const dev = machine.dev;
dev.rxEof = false;

parentPort.on('message', m => {
  switch (m.op) {
    case 'stop':
      if (m.now || !machine.signalHandlers.get(15)) finish(0);
      else machine.pendingSignal = 15;
      break;
    case 'pause': paused = true; break;
    case 'resume': paused = false; break;
    case 'send': for (const b of m.bytes) dev.rxFifo.push(b === 13 ? 10 : b); break;
    // a key typed in VM 0's view of it (hv.c's INPUT 1), at its console as a terminal gives it
    case 'input': if (m.kind === 1) for (const b of termKey(m.a & 0xffff, m.b | 0, (m.a >>> 16) & 0xff)) dev.rxFifo.push(b); break;
  }
  poke();
});

function termKey(code, ch, mods) {
  const seq = { 38: '\x1b[A', 40: '\x1b[B', 39: '\x1b[C', 37: '\x1b[D', 36: '\x1b[H', 35: '\x1b[F', 46: '\x1b[3~' }[code];
  if (seq) return [...seq].map(c => c.charCodeAt(0));
  let c = code === 13 ? 10 : code === 8 ? 8 : code === 9 ? 9 : code === 27 ? 27 : ch;
  if (c <= 0 || c > 255) return [];
  if ((mods & 2) && /[a-z]/i.test(String.fromCharCode(c))) c &= 0x1f;
  return [c];
}

function finish(status) {
  if (halted) return;
  halted = true;
  hv.halted(status);
  parentPort.postMessage({ type: 'hv-exit', id: g.id, status });
}

boot(machine, new Uint8Array(g.image), g.argv);

const t0 = Date.now();
let lostMs = 0, busyMs = 0, lastPub = 0;
const nap = ms => new Promise(res => { wake = res; setTimeout(poke, Math.max(1, ms)); });
while (!halted) {
  const now = Date.now();
  if (now - lastPub >= 500) { hv.publish(now - t0 - busyMs); lastPub = now; }
  if (paused) { const t = Date.now(); await nap(100); lostMs += Date.now() - t; continue; }
  const t = Date.now();
  const r = machine.run(dev.cyclesPerMs * 4);
  busyMs += Date.now() - t;
  if (halted) break;
  if (r === STOP.HALT || dev.halted) { finish(dev.status); break; }
  if (r === STOP.INPUT) {
    const p = Date.now();
    await nap(dev.pitMs ? Math.max(1, dev.pitNext - dev.hostNow()) : 50);
    lostMs += Date.now() - p;
    continue;
  }
  // paced to the real clock, as the page's worker is: the machine's time
  // is the wall's, a host too slow giving it fewer instructions a second
  const ahead = dev.simMs() - (Date.now() - t0 - lostMs);
  if (ahead > 2) await nap(Math.min(ahead, 100));
  else {
    if (ahead < -20) dev.sleepMs += -ahead;
    await new Promise(res => setImmediate(res));
  }
}
hv.publish(Date.now() - t0 - busyMs);
