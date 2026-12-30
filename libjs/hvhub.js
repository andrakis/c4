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
//
// Machines' view (docs/c4pc-hypervisor.md, "Machines"): VM 0's display
// draws a guest's canvas into its own (GUEST, viewSource); while VM 0
// looks at a guest, its frames drawn, size and pointer lock go into its
// slot every 33 ms (views); keys and the mouse typed in the view come as
// 'input' and go to the guest's display, or its terminal (input). An
// attached guest gets a bar across its top: for 4 s, and again while the
// pointer rests at the top edge, with Back to Machines (fsBar).
//
// Sound: when VM 0 has a sound card (page.js snd) each guest has one of
// its own, and one machine is heard, as hv.c's: the attached guest, else
// one whose view holds the keys, else VM 0 (hear).

import { C4M } from './page.js';
import { slotViews, headerView, H_ATTACHED, W, SCREEN, HV_MAX } from './hv.js';

// a key typed in the view of a guest at its text screen: its name, as the page's keydown says it
const KEYNAMES = { 8: 'Backspace', 9: 'Tab', 13: 'Enter', 27: 'Escape', 33: 'PageUp', 34: 'PageDown', 35: 'End', 36: 'Home',
                   37: 'ArrowLeft', 38: 'ArrowUp', 39: 'ArrowRight', 40: 'ArrowDown', 45: 'Insert', 46: 'Delete' };
const keyName = (code, ch) => KEYNAMES[code] || (ch >= 32 && ch < 127 ? String.fromCharCode(ch) : '');
// the display's buttons (bit 0 left, 1 middle, 2 right) as the page's (1 left, 2 right, 4 middle)
const domButtons = b => (b & 1) | (b & 2 ? 4 : 0) | (b & 4 ? 2 : 0);

// The PC disk (pcdisk.js): its server in a Worker of its own, the store
// in this origin's private file system (OPFS), MB of it at most; where
// there is none, in memory for this visit. { sab, sectors, kind, usage,
// worker } once it is open. The browser is asked once to keep the storage
// (navigator.storage.persist), so it is not cleared under pressure.
export async function openPcDisk(mb = 8192, dir = 'c4pc-hv') {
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
    vm0.on('hv-init', m => {
      this.sab = m.sab; this.hdr = headerView(m.sab); this.killAll(); this.show(0);
      if (vm0.display) vm0.display.guestSource = id => this.viewSource(id);
    });
    vm0.on('hv', m => this.op(m));
    // Ctrl+Alt+Home: VM 0's screen again (hv.c's key)
    addEventListener('keydown', e => {
      if (this.shown && e.ctrlKey && e.altKey && e.key === 'Home') {
        e.preventDefault(); e.stopPropagation();
        this.detach();
      }
    }, true);
    this.timer = setInterval(() => this.thumbs(), 1000);
    this.viewTimer = setInterval(() => this.views(), 33);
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
      // VM 0 asked a guest's tasks (hv.js tasks): its nap cut short
      case 'wake': if (g && g.vm.worker) g.vm.worker.postMessage({ type: 'hv-wake' }); break;
      case 'attach': this.show(m.id | 0); break;
      case 'input': this.input(m); break;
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
    // a sound card when VM 0 has one (hv.c snd_new), heard as hear() says
    const vm = new C4M({ display: canvas, terminal: term, snd: !!this.vm0.sound });
    const g = { vm, canvas, term, name: m.name, id: m.id, runId: m.runId, lines: [] };
    this.guests.set(m.id, g);
    this.hear();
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
  // the sysroot's, in memory); its card on the switch (nat, vm.c's default
  // for it as for the others: its port there, its address and names written
  // into its /etc) or on the relay (bridged, vm net NAME lan); it writes its
  // slot as worker.js's guests do (hv.js HvGuest)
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
    else this.hear();
  }

  // The machine heard (hv.c hv_snd_fill): the attached guest, else one
  // whose view in Machines holds the keys (INPUT 6), else VM 0. Each has a
  // card of its own (start); the others' are kept quiet (page.js SoundOut).
  heardId() {
    if (this.shown && this.guests.has(this.shown)) return this.shown;
    for (const g of this.guests.values()) if (g.keys) return g.id;
    return 0;
  }
  hear() {
    const id = this.heardId();
    this.heard = id;
    if (this.vm0.sound) this.vm0.sound.hear(id === 0);
    for (const g of this.guests.values()) if (g.vm.sound) g.vm.sound.hear(g.id === id);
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
      this.shownEl = text ? g.term : g.canvas;
    } else if (c0) c0.focus();
    this.hear();
    this.fsBar(id, g);
    if (this.opts.onShow) this.opts.onShow(id, g ? g.name : 'control');
  }

  // ---- Full Screen's bar: the guest's name, how to come back, and Back
  // to Machines; 4 s from the attach, and while the pointer rests at the
  // screen's top edge (half a second), until it leaves the bar ----
  fsBar(id, g) {
    if (typeof document === 'undefined') return;
    if (!this.bar) {
      const b = this.bar = document.createElement('div');
      b.className = 'hv-fsbar';
      b.style.cssText = 'position:fixed;z-index:50;display:none;align-items:center;gap:12px;padding:4px 12px;box-sizing:border-box;' +
        'background:#262626;color:#f0f0f0;font:14px system-ui,sans-serif;border-bottom:2px solid #d89a2b';
      const t = this.barText = document.createElement('span');
      t.style.flex = '1';
      const btn = this.barButton = document.createElement('button');
      btn.textContent = 'Back to Machines';
      btn.style.cssText = 'background:#444;color:#fff;border:1px solid #d89a2b;padding:3px 10px;cursor:pointer';
      btn.addEventListener('click', e => { e.preventDefault(); this.detach(); });
      b.append(t, btn);
      const z = this.hot = document.createElement('div');
      z.style.cssText = 'position:fixed;z-index:49;height:4px;display:none';
      let wait = 0;
      z.addEventListener('pointerenter', () => { wait = setTimeout(() => this.barShow(true), 500); });
      z.addEventListener('pointerleave', () => clearTimeout(wait));
      b.addEventListener('pointerleave', () => { if (!this.barBanner) this.barShow(false); });
      document.body.append(b, z);
      addEventListener('resize', () => this.barPlace());
    }
    clearTimeout(this.barTimer);
    if (!id || !g) { this.barBanner = false; this.barShow(false); this.hot.style.display = 'none'; return; }
    this.barText.textContent = `${g.name} (vm${id}): Ctrl+Alt+Home returns to Machines`;
    this.hot.style.display = 'block';
    this.barBanner = true;
    this.barShow(true);
    this.barTimer = setTimeout(() => { this.barBanner = false; this.barShow(false); }, 4000);
  }
  barPlace() {
    const el = this.shownEl;
    if (!el || !this.bar) return;
    const r = el.getBoundingClientRect();
    for (const x of [this.bar, this.hot]) { x.style.left = `${r.left}px`; x.style.top = `${r.top}px`; x.style.width = `${r.width}px`; }
  }
  barShow(on) {
    if (!this.bar) return;
    if (on) this.barPlace();
    this.bar.style.display = on ? 'flex' : 'none';
  }

  // ---- Machines' view ----
  // guest ID's screen for VM 0's display to draw (display.js GUEST): its
  // canvas, or its text screen drawn on one, 640 x 400
  viewSource(id) {
    const g = this.guests.get(id);
    if (!g || !this.sab) return null;
    this.viewDrawn = (this.viewDrawn | 0) + 1;            // (web-hv.mjs counts them)
    if (this.screenOf(id) === SCREEN.DISPLAY) return g.canvas;
    const tc = g.term.querySelector('canvas');            // (or1k.js's console)
    if (tc) return tc;
    if (!g.textCanvas) { g.textCanvas = document.createElement('canvas'); g.textCanvas.width = 640; g.textCanvas.height = 400; g.textDrawn = -1; }
    if (g.textDrawn !== (g.textSeq | 0)) {
      g.textDrawn = g.textSeq | 0;
      const ctx = g.textCanvas.getContext('2d');
      ctx.fillStyle = '#000'; ctx.fillRect(0, 0, 640, 400);
      ctx.fillStyle = '#c0c0c0'; ctx.font = '14px monospace'; ctx.textBaseline = 'top';
      const lines = (g.term.innerText || '').split('\n').slice(-25);
      lines.forEach((l, k) => ctx.fillText(l.slice(0, 80), 0, k * 16));
    }
    return g.textCanvas;
  }
  // every 33 ms: each guest VM 0 is looking at (VIEW, the last second):
  // its frames drawn (and its text's changes), its size, its pointer lock
  views() {
    if (!this.sab) return;
    const now = (Date.now() / 100) | 0;
    for (const g of this.guests.values()) {
      const s = slotViews(this.sab, g.id);
      if (now - s.w[W.VIEWING] > 10) continue;
      const d = g.vm.display;
      let n = d ? d.framesDrawn | 0 : 0;
      if (s.w[W.SCREEN] !== SCREEN.DISPLAY) {
        const t = g.term.innerText || '';
        if (t !== g.lastText) { g.lastText = t; g.textSeq = (g.textSeq | 0) + 1; }
        n += g.textSeq | 0;
      }
      Atomics.store(s.w, W.FRAMES, n);
      Atomics.store(s.w, W.GW, g.canvas.width); Atomics.store(s.w, W.GH, g.canvas.height);
      Atomics.store(s.w, W.LOCKED, d && d.lockWanted ? 1 : 0);
    }
  }
  // keys and the mouse typed in VM 0's view of a guest (hv.c's INPUT):
  // 1 a key down, 2 up (a: code | mods << 16, b: its character), 3 the
  // mouse at a's x | y << 16 with b's buttons, 4 the wheel, 5 the locked
  // mouse's motion, 6 the view has the keys (a) or lets go
  input(m) {
    const g = this.guests.get(m.id);
    if (!g || !g.vm) return;
    const ev = e => { if (g.vm.guiEvent) g.vm.guiEvent(e); };
    const text = this.screenOf(m.id) !== SCREEN.DISPLAY;
    if (!g.keysDown) g.keysDown = new Set();
    const cw = g.canvas.width || 1, ch = g.canvas.height || 1;
    switch (m.kind) {
      case 1: case 2: {
        const code = m.a & 0xffff, mods = (m.a >>> 16) & 0xff, c = m.b | 0;
        if (text) {
          const k = keyName(code, c);
          if (m.kind === 1 && k && g.vm.key) g.vm.key({ key: k, ctrlKey: !!(mods & 2), altKey: !!(mods & 4), metaKey: false });
          return;
        }
        if (m.kind === 1) g.keysDown.add(code); else g.keysDown.delete(code);
        ev({ kind: m.kind === 1 ? 'keydown' : 'keyup', code, char: c, mods });
        return;
      }
      case 3:
        g.mx = m.a & 0xffff; g.my = (m.a >>> 16) & 0xffff;
        ev({ kind: 'move', x: g.mx, y: g.my, buttons: domButtons(m.b) });
        this.buttonsTo(g, m.b & 7, ev);
        return;
      case 4: ev({ kind: 'wheel', x: g.mx | 0, y: g.my | 0, dy: m.a > 0 ? 1 : -1 }); return;
      case 5: {
        const dx = (m.a << 16) >> 16, dy = m.a >> 16;
        g.mx = Math.min(cw - 1, Math.max(0, (g.mx | 0) + dx)); g.my = Math.min(ch - 1, Math.max(0, (g.my | 0) + dy));
        if (dx || dy) ev({ kind: 'move', locked: 1, dx, dy, x: g.mx, y: g.my, buttons: domButtons(m.b) });
        this.buttonsTo(g, m.b & 7, ev);
        return;
      }
      case 6:
        if (!m.a) {
          for (const code of g.keysDown) ev({ kind: 'keyup', code, char: 0, mods: 0 });
          g.keysDown.clear();
          this.buttonsTo(g, 0, ev);
        }
        ev({ kind: 'focus', focus: m.a ? 1 : 0 });
        g.keys = !!m.a;
        this.hear();
        return;
    }
  }
  buttonsTo(g, b, ev) {
    const was = g.vbtn | 0;
    for (let k = 0; k < 3; k++) if (((was >> k) & 1) !== ((b >> k) & 1)) ev({ kind: (b >> k) & 1 ? 'down' : 'up', x: g.mx | 0, y: g.my | 0, button: k });
    g.vbtn = b;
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
    if (id && s.w[W.THSEQ] > 0) {
      let k = 4;
      while (k < w * h * 4 && d[k] === d[0] && d[k + 1] === d[1] && d[k + 2] === d[2]) k += 4;
      if (k >= w * h * 4) return;
    }
    const t = s.thumb;
    for (let k = 0, p = 0; k < w * h; k++, p += 4) t[k] = (d[p] << 16) | (d[p + 1] << 8) | d[p + 2];
    Atomics.store(s.w, W.THW, w); Atomics.store(s.w, W.THH, h);
    Atomics.add(s.w, W.THSEQ, 1);
  }
}
export { HV_MAX };
