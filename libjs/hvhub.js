// hvhub.js - the page's side of the hypervisor (hv.js): VM 0, the control
// C4IX, asks; this makes and ends its guests, each a machine (page.js C4M)
// in a Worker of its own, with CPUs on threads of their own, and puts the
// one attached on the screen.
//
//   const hub = new HvHub(vm0, { stage, systems, mhz, parallel });
//
// vm0      VM 0's C4M, booted with hv: { control: true, ... }
// stage    the element VM 0's canvas and terminal are in: a guest's are
//          put beside them, hidden until it is attached
// systems  the host's systems (HOSTSYS): { NAME: { image, disk, mhz } }
//
// What VM 0 asks comes as its worker's 'hv' messages: start, stop, pause,
// resume, send, attach, kill, killall. The block they share (hv.js) is
// VM 0's ('hv-init'): here the screen's owner (H_ATTACHED) is set by
// Ctrl+Alt+Home and a guest's detach, and once a second each running
// machine's screen goes into its slot as a thumbnail, for THUMB.

import { C4M } from './page.js';
import { slotViews, headerView, H_ATTACHED, W, SCREEN, HV_MAX } from './hv.js';

// The PC disk (pcdisk.js): its server in a Worker of its own, the store
// in this origin's private file system (OPFS), MB of it at most; where
// there is none, in memory for this visit. { sab, sectors, kind, usage,
// worker } once it is open. The browser is asked once to keep the storage
// (navigator.storage.persist), so it is not cleared under pressure.
export async function openPcDisk(mb = 2048, dir = 'c4pc-hv') {
  const { makeDiskSab } = await import('./pcdisk.js');
  const sab = makeDiskSab();
  const worker = new Worker(new URL('./diskworker.js', import.meta.url), { type: 'module' });
  const r = await new Promise((res, rej) => {
    worker.onmessage = e => res(e.data);
    worker.onerror = e => rej(new Error(e.message || 'the disk worker did not start'));
    worker.postMessage({ sab, dir, mb });
  });
  if (r.type !== 'ready') throw new Error(r.message);
  try { if (navigator.storage && navigator.storage.persist) await navigator.storage.persist(); } catch { /* asked */ }
  return { sab, sectors: r.sectors, kind: r.kind, usage: r.usage, worker };
}
// ... and gone: the server ended, its files removed (Erase the PC disk)
export async function erasePcDisk(disk, dir = 'c4pc-hv') {
  if (disk && disk.worker) disk.worker.terminate();
  const root = await navigator.storage.getDirectory();
  await root.removeEntry(dir, { recursive: true }).catch(() => {});
}

export class HvHub {
  constructor(vm0, opts = {}) {
    this.vm0 = vm0;
    this.opts = opts;
    this.guests = new Map();
    this.sab = null; this.hdr = null;
    this.shown = 0;
    this.scratch = null;
    vm0.on('hv-init', m => { this.sab = m.sab; this.hdr = headerView(m.sab); this.killAll(); this.show(0); });
    vm0.on('hv', m => this.op(m));
    // Ctrl+Alt+Home: VM 0's screen again (hv.c's key)
    addEventListener('keydown', e => {
      if (this.shown && e.ctrlKey && e.altKey && e.key === 'Home') {
        e.preventDefault(); e.stopPropagation();
        this.detach();
      }
    }, true);
    this.timer = setInterval(() => this.thumbs(), 1000);
    addEventListener('pagehide', () => this.killAll());
    // the browser's storage refused a write: the machine saw a disk error
    if (opts.pcdisk && opts.pcdisk.worker) opts.pcdisk.worker.onmessage = async e => {
      if (e.data.type !== 'full') return;
      let q = '';
      try { const est = await navigator.storage.estimate(); q = ` (this site may keep ${Math.round(est.quota / 1048576)} MB and keeps ${Math.round(est.usage / 1048576)})`; } catch { /* none */ }
      if (opts.onNotice) opts.onNotice(`The PC disk is full: this browser's storage refused a write${q}. Delete a machine (its images go), or ?pcdisk=erase starts the disk afresh.`);
    };
  }

  op(m) {
    const g = this.guests.get(m.id);
    switch (m.op) {
      case 'start': this.start(m); break;
      // (Linux on OpenRISC is shut down by or1k.js itself: poweroff on its root console)
      case 'stop': if (g) { if (g.vm.hvStop) g.vm.hvStop(!!m.now); else g.vm.worker.postMessage({ type: 'hv-stop', now: !!m.now }); } break;
      case 'pause': if (g) g.vm.pause(); break;
      case 'resume': if (g) g.vm.resume(); break;
      case 'send': if (g) g.vm.write(m.bytes); break;
      case 'attach': this.show(m.id | 0); break;
      case 'kill': this.kill(m.id); break;
      case 'killall': this.killAll(); break;
    }
  }

  // a guest's screen and terminal, beside VM 0's, hidden
  async start(m) {
    this.kill(m.id);
    const stage = this.opts.stage || document.body;
    const base = this.opts.canvas;
    const canvas = document.createElement('canvas');
    canvas.width = base ? base.width : 1024; canvas.height = base ? base.height : 768;
    canvas.className = 'hv-display';
    canvas.tabIndex = 0;
    canvas.hidden = true;
    canvas.dataset.hv = m.id;
    const term = document.createElement('div');
    term.className = 'hv-term';
    term.tabIndex = 0;
    term.hidden = true;
    term.dataset.hv = m.id;
    stage.append(canvas);
    (this.opts.termStage || stage).append(term);
    const sys = this.opts.systems || {};
    const ks = m.ksys ? sys[m.ksys] : null, bs = m.bsys ? sys[m.bsys] : null;
    // a system of another machine's: Linux on OpenRISC 1000 is jor1k's
    // (or1k.js), its kernel and files the host's sysroot, its CPU jor1k's
    if (ks && ks.arch === 'or1k') return this.startOr1k(m, ks, canvas, term);
    const vm = new C4M({ display: canvas, terminal: term });
    const g = { vm, canvas, term, name: m.name, id: m.id, runId: m.runId, lines: [] };
    this.guests.set(m.id, g);
    vm.on('hv-detach', () => this.detach());
    vm.on('error', e => console.error(`hv: vm${m.id} ${m.name}:`, e.message));
    // its drive 0: the host's disk, or the boot archive VM 0 gave it, as files
    let disk = bs ? bs.disk : null;
    if (!disk && m.tar) {
      const { untar } = await import('./kept.js');
      disk = new Map(untar(m.tar).files);
    }
    if (this.guests.get(m.id) !== g) return;      // killed meanwhile
    try {
      await vm.start({
        image: ks ? ks.image : m.image, disk: disk || new Map(), argv: m.argv,
        arenaMb: m.mb, mhz: (ks && ks.mhz) || m.mhz || 200, realtime: true,
        mmu: !!m.mmu, cpus: m.cpus > 1 ? m.cpus : 0, parallel: m.cpus > 1 && !!this.opts.parallel,
        accel: true, osAccel: true, net: m.net || null,
        hv: { guest: true, sab: m.sab, id: m.id, runId: m.runId, disk: m.disk, diskSab: m.diskSab, diskSectors: m.diskSectors },
      });
    } catch (e) {
      console.error(`hv: vm${m.id} ${m.name} did not start:`, e);
      const s = slotViews(m.sab, m.id);
      if (Atomics.load(s.w, W.RUNID) === m.runId) { Atomics.store(s.w, W.STATUS, -1); Atomics.store(s.w, W.HALTED, 1); }
    }
  }

  // Linux on OpenRISC 1000 (or1k.js): one CPU, jor1k's asm.js core; its
  // RAM the machine's MB (a power of two); no disk of its own (its files are
  // the sysroot's, in memory); its card on the relay (bridged, vm.c's
  // default for it) or on the switch (NAT, its address written into its
  // /etc); it writes its slot as worker.js's guests do (hv.js HvGuest)
  async startOr1k(m, ks, canvas, term) {
    const { Or1kMachine } = await import('./or1k.js');
    const vm = new Or1kMachine({ display: canvas, terminal: term });
    const g = { vm, canvas, term, name: m.name, id: m.id, runId: m.runId, lines: [] };
    this.guests.set(m.id, g);
    vm.on('error', e => console.error(`hv: vm${m.id} ${m.name}:`, e.message));
    try {
      await vm.start({
        sysroot: ks.sysroot, arenaMb: m.mb, net: m.net || null,
        hv: { sab: m.sab, id: m.id, runId: m.runId, post: () => {} },
      });
    } catch (e) {
      console.error(`hv: vm${m.id} ${m.name} did not start:`, e);
      const s = slotViews(m.sab, m.id);
      if (Atomics.load(s.w, W.RUNID) === m.runId) { Atomics.store(s.w, W.STATUS, -1); Atomics.store(s.w, W.HALTED, 1); }
    }
  }

  kill(id) {
    const g = this.guests.get(id);
    if (!g) return;
    this.guests.delete(id);
    g.vm.terminate();
    g.canvas.remove(); g.term.remove();
    if (this.shown === id) this.show(0);
  }
  killAll() { for (const id of [...this.guests.keys()]) this.kill(id); }

  // machine ID on the screen: its canvas, or its terminal while it has no
  // display (C4IX's text console, C4KE, C4DOS before grin); 0 is VM 0's
  show(id) {
    const g = id ? this.guests.get(id) : null;
    if (id && !g) id = 0;
    this.shown = id;
    const c0 = this.opts.canvas, t0 = this.opts.terminal;
    for (const x of this.guests.values()) { x.canvas.hidden = true; x.term.hidden = true; }
    if (c0) c0.hidden = !!id;
    if (t0) t0.hidden = !!id;
    if (g) {
      // its console beside its screen, where VM 0's terminal was; its
      // screen the size VM 0's is shown at (app.js fitDisplay)
      const text = this.screenOf(id) !== SCREEN.DISPLAY;
      g.canvas.hidden = text; g.term.hidden = false;
      if (c0) { g.canvas.style.width = c0.style.width; g.canvas.style.height = c0.style.height; g.canvas.classList.toggle('crisp', c0.classList.contains('crisp')); }
      (text ? g.term : g.canvas).focus();
    } else if (c0) c0.focus();
    if (this.opts.onShow) this.opts.onShow(id, g ? g.name : 'control');
  }
  detach() {
    if (this.hdr) Atomics.store(this.hdr, H_ATTACHED, 0);
    this.show(0);
  }
  screenOf(id) { return this.sab ? slotViews(this.sab, id).w[W.SCREEN] : SCREEN.NONE; }

  // each running machine's screen, scaled to the size VM 0 last asked
  // (320 x 240 until it asks), into its slot (hv.js THUMB)
  thumbs() {
    if (!this.sab) return;
    if (this.shown) {
      // an attached guest whose screen changed kind (C4IX's desktop coming up)
      const g = this.guests.get(this.shown);
      if (g) {
        const text = this.screenOf(this.shown) !== SCREEN.DISPLAY;
        if (g.canvas.hidden !== text || g.canvas.style.width !== (this.opts.canvas || {}).style?.width) this.show(this.shown);
      }
    }
    this.thumb(0, this.opts.canvas, null);
    for (const g of this.guests.values()) {
      const text = this.screenOf(g.id) !== SCREEN.DISPLAY;
      this.thumb(g.id, text ? null : g.canvas, text ? g.term : null);
    }
  }
  thumb(id, canvas, term) {
    const s = slotViews(this.sab, id);
    const w = Math.min(640, s.w[W.REQW] || 320), h = Math.min(480, s.w[W.REQH] || 240);
    if (!this.scratch) this.scratch = document.createElement('canvas');
    const c = this.scratch;
    if (c.width !== w || c.height !== h) { c.width = w; c.height = h; }
    const ctx = c.getContext('2d', { willReadFrequently: true });
    ctx.fillStyle = '#000'; ctx.fillRect(0, 0, w, h);
    if (canvas) ctx.drawImage(canvas, 0, 0, w, h);
    else if (term && term.querySelector('canvas')) ctx.drawImage(term.querySelector('canvas'), 0, 0, w, h);   // (or1k.js's console)
    else if (term) {
      // its text, as a text screen draws it: 80 x 25, light grey on black
      const lines = (term.innerText || '').split('\n').slice(-25);
      ctx.fillStyle = '#c0c0c0';
      ctx.font = `${Math.max(4, Math.floor(h / 25))}px monospace`;
      ctx.textBaseline = 'top';
      lines.forEach((l, k) => ctx.fillText(l.slice(0, 80), 0, Math.floor(k * h / 25)));
    } else return;
    const d = ctx.getImageData(0, 0, w, h).data;
    const t = s.thumb;
    for (let k = 0, p = 0; k < w * h; k++, p += 4) t[k] = (d[p] << 16) | (d[p + 1] << 8) | d[p + 2];
    Atomics.store(s.w, W.THW, w); Atomics.store(s.w, W.THH, h);
    Atomics.add(s.w, W.THSEQ, 1);
  }
}
export { HV_MAX };
