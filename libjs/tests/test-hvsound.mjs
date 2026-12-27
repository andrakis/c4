// test-hvsound.mjs - a guest's sound on the hypervisor's page (hvhub.js,
// docs/c4pc-hypervisor.md, "In the browser"), under node: is it heard
// where VM 0's is, the page's audio?
//
// The page's side as hvhub.js runs it, with what node has not stubbed:
// the DOM (elements and canvases that draw nothing), the Web Audio API
// (an AudioContext and an AudioWorkletNode whose port keeps what the
// mixer was sent) and a Worker. VM 0's Worker is a stand-in, its sound
// card's batches put to its C4M by hand; the guest's is worker.js itself,
// on a worker_thread, running snd-demo.c4r (libjs/guest/snd-demo.c: an
// AdLib scale and a sample, once Enter is typed) as the guest VM 0 started.
//
//   - the guest is booted with a sound card (snd), as VM 0 has one, and
//     the demo finds it (not "no sound card");
//   - one machine is heard, as hv.c's hv_snd_fill: VM 0 while no guest is
//     attached, the demo not (no AudioContext made for it, VM 0's still
//     sent its batches); the attached demo's OPL writes and sample reach
//     its own AudioWorklet, and VM 0's are held (its context suspended);
//     detached, VM 0 is heard again; a guest whose view in Machines holds
//     the keys (INPUT 6) is heard as an attached one is, and lets go;
//   - the guest's context is closed when it is killed.
//
//   node libjs/tests/test-hvsound.mjs     (IMAGES: the images' directory)

import { Worker as NodeWorker } from 'node:worker_threads';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';

const here = new URL('.', import.meta.url);
const ROOT = process.env.IMAGES || fileURLToPath(new URL('../../src/c4bb/images/', import.meta.url));
let fail = 0;
const ok = (what, cond, extra = '') => {
  console.log(`test-hvsound: ${what} ${cond ? 'OK' : 'FAILED'}${!cond && extra ? '\n  ' + String(extra).slice(0, 1500) : ''}`);
  if (!cond) fail = 1;
  return cond;
};
const sleep = ms => new Promise(r => setTimeout(r, ms));
const until = async (f, ms) => { for (const t = Date.now() + ms; Date.now() < t; await sleep(20)) if (f()) return true; return !!f(); };

// ---- the page, as far as hvhub.js and page.js reach ----
const noop = () => {};
function ctx2d(canvas) {
  const img = (w, h) => ({ width: w, height: h, data: new Uint8ClampedArray(Math.max(1, w * h) * 4) });
  const t = { canvas, getImageData: (x, y, w, h) => img(w, h), createImageData: (w, h) => img(w, h), measureText: s => ({ width: 8 * String(s).length }) };
  return new Proxy(t, { get: (o, p) => p in o ? o[p] : typeof p === 'symbol' ? undefined : noop, set: (o, p, v) => { o[p] = v; return true; } });
}
function el(tag = 'div') {
  const t = {
    tagName: tag.toUpperCase(), hidden: false, style: {}, dataset: {}, children: [], width: 640, height: 480, tabIndex: 0, className: '',
    innerText: '', textContent: '', innerHTML: '', value: '', isConnected: true,
    clientWidth: 640, clientHeight: 480, offsetWidth: 640, offsetHeight: 480, scrollTop: 0, scrollHeight: 480, firstChild: null, lastChild: null,
    classList: { add: noop, remove: noop, toggle: noop, contains: () => false },
    append(...k) { t.children.push(...k); }, appendChild(k) { t.children.push(k); return k; }, insertBefore: k => k, removeChild: k => k,
    remove: noop, focus: noop, blur: noop, addEventListener: noop, removeEventListener: noop, setAttribute: noop, getAttribute: () => null,
    contains: () => false, querySelector: () => null, querySelectorAll: () => [], cloneNode: () => el(tag),
    getBoundingClientRect: () => ({ left: 0, top: 0, width: 640, height: 480, right: 640, bottom: 480 }),
  };
  let c2 = null;
  t.getContext = () => c2 || (c2 = ctx2d(t));
  return new Proxy(t, { get: (o, p) => p in o ? o[p] : typeof p === 'symbol' || p === 'then' ? undefined : String(p).startsWith('on') ? null : noop,
    set: (o, p, v) => { o[p] = v; return true; } });
}
globalThis.document = { createElement: el, body: el('body'), head: el('head'), documentElement: el('html'),
  addEventListener: noop, removeEventListener: noop, getElementById: () => null, querySelector: () => null, hidden: false, execCommand: noop };
globalThis.addEventListener = noop;
globalThis.removeEventListener = noop;
globalThis.requestAnimationFrame = noop;
globalThis.location = { href: new URL('../', here).href };

// Web Audio: each context's worklet port keeps the batches the mixer got
const contexts = [];
globalThis.AudioContext = class {
  constructor() {
    this.state = 'running';                  // (the page has been used)
    this.sampleRate = 48000; this.baseLatency = 0.01; this.outputLatency = 0;
    this.destination = {}; this.got = [];
    this.audioWorklet = { addModule: async () => {} };
    contexts.push(this);
  }
  resume() { if (this.state !== 'closed') this.state = 'running'; return Promise.resolve(); }
  suspend() { if (this.state !== 'closed') this.state = 'suspended'; return Promise.resolve(); }
  close() { this.state = 'closed'; return Promise.resolve(); }
};
globalThis.AudioWorkletNode = class {
  constructor(ctx) { this.port = { onmessage: null, postMessage: m => { if (m.events) ctx.got.push(m.events); } }; }
  connect() {}
};
const evCount = (ctx, type) => ctx ? ctx.got.reduce((n, b) => n + b.filter(e => e[0] === type).length, 0) : 0;
const allEvents = ctx => ctx ? ctx.got.reduce((n, b) => n + b.length, 0) : 0;

// Workers: VM 0's a stand-in; a guest's worker.js on a worker_thread, its
// self.onmessage and postMessage the page's Worker's
let fakeNext = false;
const boots = [];
const BOOT = `import { parentPort } from 'node:worker_threads';
globalThis.self = globalThis;
globalThis.postMessage = (m, t) => parentPort.postMessage(m, t);
globalThis.location = { href: ${JSON.stringify(new URL('../', here).href)} };
const q = [];
parentPort.on('message', data => { if (self.onmessage) self.onmessage({ data }); else q.push(data); });
await import(${JSON.stringify(new URL('../worker.js', here).href)});
for (const data of q.splice(0)) self.onmessage({ data });`;
globalThis.Worker = class {
  constructor() {
    this.fake = fakeNext; fakeNext = false;
    if (this.fake) return;
    this.w = new NodeWorker(new URL('data:text/javascript,' + encodeURIComponent(BOOT)));
    this.w.on('message', data => { if (this.onmessage) this.onmessage({ data }); });
    this.w.on('error', e => { console.error('test-hvsound: guest worker:', e); if (this.onerror) this.onerror(e); });
  }
  postMessage(m, t) {
    if (m && m.type === 'boot') boots.push(m);
    if (!this.fake) this.w.postMessage(m, t);
  }
  terminate() { if (this.w) this.w.terminate(); }
};

const { C4M } = await import('../page.js');
const { HvHub } = await import('../hvhub.js');
const { BLOCK_BYTES, slotViews, W } = await import('../hv.js');
const { EVT } = await import('../snd-device.js');

// VM 0: a C4M with a sound card, its worker the stand-in
fakeNext = true;
const vm0 = new C4M({ snd: true });
const vm0Plays = (k = 0) => vm0.receive({ type: 'snd', now: performance.now() * 1000,
  events: [[EVT.OPL, performance.now() * 1000, 0xa0, 0x40 + (k & 15)], [EVT.OPL, performance.now() * 1000, 0xb0, 0x31]] });
const hub = new HvHub(vm0, { stage: el(), canvas: el('canvas'), terminal: el() });
const sab = new SharedArrayBuffer(BLOCK_BYTES);
vm0.emit('hv-init', { sab });

const image = new Uint8Array(readFileSync(join(ROOT, 'snd-demo.c4r')));
let runId = 0, out = '', sndMsgs = 0, sndEvents = 0;
// guest 1, snd-demo, as VM 0's START asks (hv.js: its slot's RUNID first)
async function startGuest() {
  runId++;
  Atomics.store(slotViews(sab, 1).w, W.RUNID, runId);
  out = ''; sndMsgs = 0; sndEvents = 0;
  // (hub.op's start, its promise kept: what it throws is said)
  let err = null;
  hub.start({ op: 'start', id: 1, name: 'tone', image, argv: ['snd-demo.c4r'], mb: 16, mhz: 200, sab, runId, cpus: 1 }).catch(e => { err = e; });
  const g = hub.guests.get(1);
  if (!g) await sleep(10);
  if (!g) throw new Error(`the hub made no guest: ${err ? err.stack : 'no error yet'}`);
  g.vm.on('out', b => { out += String.fromCharCode(...b); });
  const recv = g.vm.receive.bind(g.vm);
  g.vm.receive = m => { if (m.type === 'snd') { sndMsgs++; sndEvents += m.events.length; } recv(m); };
  return g;
}
const enter = () => hub.op({ op: 'send', id: 1, bytes: [13] });
// what the demo plays at once, Enter typed: its OPL writes and its sample
const played = async () => { await until(() => sndEvents > 20 && /snd-demo/.test(out), 30000); await sleep(1500); };

try {
  vm0Plays(0); await sleep(50); vm0Plays(1); await sleep(50);
  const c0 = contexts[0];
  ok(`VM 0 is heard: its batches reach its AudioWorklet (${allEvents(c0)} events)`, c0 && evCount(c0, EVT.OPL) >= 2);

  // the demo, not attached
  let g = await startGuest();
  await until(() => boots.length >= 1, 10000);
  ok('the guest is booted with a sound card, as VM 0 has one', boots.length >= 1 && boots[boots.length - 1].snd === true, JSON.stringify(boots.map(b => b.snd)));
  await until(() => out.length > 0, 30000);
  await sleep(500);
  enter();
  await played();
  ok('the demo finds its sound card', !/no sound card/.test(out) && sndEvents > 20, `console: ${out}\nsnd batches ${sndMsgs}, events ${sndEvents}`);
  ok(`not attached, the demo is not heard: no AudioContext made for it (${sndEvents} events kept as a card that cannot play)`,
    contexts.length === 1 && !g.vm.sound?.ctx, `contexts ${contexts.length}`);
  let n0 = allEvents(c0);
  vm0Plays(2); await sleep(50);
  ok('... and VM 0 is still heard', allEvents(c0) > n0 && c0.state === 'running');

  // the demo again, attached before Enter
  g = await startGuest();
  await until(() => out.length > 0, 30000);
  hub.op({ op: 'attach', id: 1 });
  await sleep(300);
  ok('attached: VM 0\'s context suspended', c0.state === 'suspended', c0.state);
  n0 = allEvents(c0);
  vm0Plays(3); await sleep(50);
  ok('... and its batches held (not sent to its mixer)', allEvents(c0) === n0, `${n0} -> ${allEvents(c0)}`);
  enter();
  await played();
  const c1 = g.vm.sound && g.vm.sound.ctx;
  ok(`the attached demo is heard: ${evCount(c1, EVT.OPL)} OPL writes and ${evCount(c1, EVT.PCM)} sample at its AudioWorklet`,
    c1 && c1 !== c0 && c1.state === 'running' && evCount(c1, EVT.OPL) >= 20 && evCount(c1, EVT.PCM) >= 1,
    `console: ${out}\ncontexts ${contexts.length}, events ${allEvents(c1)}, state ${c1 && c1.state}`);

  // detached: VM 0 again
  hub.detach();
  await sleep(100);
  ok('detached: the demo\'s context suspended, VM 0\'s running', c1 && c1.state === 'suspended' && c0.state === 'running', `${c1 && c1.state} ${c0.state}`);
  n0 = allEvents(c0);
  vm0Plays(4); await sleep(50); vm0Plays(5); await sleep(50);
  ok('... VM 0\'s batches reach its mixer again (its OPL registers first)', allEvents(c0) > n0, `${n0} -> ${allEvents(c0)}`);

  // Machines' view holds the keys (INPUT 6), then lets go
  hub.op({ op: 'input', id: 1, kind: 6, a: 1 });
  await sleep(100);
  ok('the view holds the keys: the demo heard, VM 0 not', c1.state === 'running' && c0.state === 'suspended', `${c1.state} ${c0.state}`);
  hub.op({ op: 'input', id: 1, kind: 6, a: 0 });
  await sleep(100);
  ok('... and lets go: VM 0 heard again', c1.state === 'suspended' && c0.state === 'running', `${c1.state} ${c0.state}`);

  hub.op({ op: 'kill', id: 1 });
  await sleep(100);
  ok('killed, the guest\'s context is closed', c1.state === 'closed' && c0.state === 'running', `${c1.state} ${c0.state}`);
} catch (e) {
  ok(`the test ran (${e.stack || e.message})`, false, out);
} finally {
  hub.killAll();
}
console.log(fail ? 'test-hvsound: FAILED' : 'test-hvsound: all passed');
process.exit(fail);
