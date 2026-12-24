// or1k.js - an OpenRISC 1000 machine running Linux, from the page: jor1k
// (Sebastian Macke's emulator, BSD; libjs/or1k/jor1k) in a Worker of its
// own, its sysroot (kernel and files) served beside the page. What jor1k's
// own page does (its js/master), done with libjs's pieces: the console, the
// framebuffer, the keyboard and mouse, the network (on the relay, or on the
// hypervisor's switch: hvnet.js), uploads.
//
//   import { Or1kMachine } from '/libjs/or1k.js';
//   const vm = new Or1kMachine({ terminal: el, display: canvas });
//   await vm.start({ sysroot: URL, arenaMb: 64, net: { relay: 'wss://...' } });
//
// The same events and calls as page.js's C4M, as far as they mean anything
// here, so the page (web/app.js) drives either: on('out' | 'status' |
// 'exit' | 'error' | 'download'), write, signal, pause, resume, reset,
// pasteClipboard, terminate. And its own: upload(name, bytes),
// downloadHome().
//
// jor1k's protocol is postMessage({ command, data }) both ways:
//   Init {memorysize, cpu, ncores, arch}, Reset, LoadFilesystem {...},
//   LoadAndStart URL; then `execute` back and forth (the worker runs a
//   slice and asks for the next: not answering is a pause); tty0/tty1
//   bytes both ways; GetFB (the framebuffer's pixels); GetIPS; keydown/
//   keyup {keyCode}; tsmousedown/up/move {x, y}; ethmac (a frame); MergeFile
//   {name, data}; tar PATH (the files under PATH as a tar).
// c4's own addition (or1k/jor1k/README.md): fsjson URL, a filesystem JSON
// is in -- the kernel is started once the sysroot's fs.json is, so the
// files the page writes (/etc/emulator_info) are there before init reads them.

import { loadCjs } from './or1k/cjs.js';

const FB_W = 640, FB_H = 400;
const TERM_ROWS = 24, TERM_COLS = 80;

// Keys as the Linux console sends them (TERM=linux)
const KEYSEQ = {
  ArrowUp: '\x1b[A', ArrowDown: '\x1b[B', ArrowRight: '\x1b[C', ArrowLeft: '\x1b[D',
  Home: '\x1b[1~', Insert: '\x1b[2~', Delete: '\x1b[3~', End: '\x1b[4~', PageUp: '\x1b[5~', PageDown: '\x1b[6~',
  F1: '\x1b[[A', F2: '\x1b[[B', F3: '\x1b[[C', F4: '\x1b[[D', F5: '\x1b[[E',
  F6: '\x1b[17~', F7: '\x1b[18~', F8: '\x1b[19~', F9: '\x1b[20~', F10: '\x1b[21~', F11: '\x1b[23~', F12: '\x1b[24~',
  Tab: '\t', Escape: '\x1b', Enter: '\r', Backspace: '\x7f',
};
const enc = new TextEncoder();
// what Linux says as it powers off (busybox poweroff, then the kernel)
const POWEROFF = /Requesting system (poweroff|halt)|reboot: (Power down|System halted)/;

// /etc/hosts for the machine at IP on a network of BITS: localhost, and the
// hypervisor's machines on the same network (PEERS, hvnet.js peers(): [id,
// name, ip] each) by name and as vmID, as C4IX's ping NAME finds them
// (net.js NetCard); Q an address as text
export function hostsFor(peers, ip, bits, q) {
  const mask = bits ? (0xffffffff << (32 - bits)) >>> 0 : 0;
  const L = ['127.0.0.1\tlocalhost'];
  for (const [pid, name, pip] of peers || []) {
    if (!pip || ((pip ^ ip) & mask) !== 0) continue;
    const names = [name, `vm${pid}`].filter((s, k, a) => s && /^[A-Za-z0-9_-]+$/.test(s) && a.indexOf(s) === k);
    if (names.length) L.push(`${q(pip >>> 0)}\t${names.join(' ')}`);
  }
  return L.join('\n') + '\n';
}

// a keydown in the terminal: the bytes it sends, or null
export function keyBytes(e) {
  if (e.metaKey) return null;
  const k = e.key;
  if (e.ctrlKey && !e.altKey && k.length === 1) {
    const c = k.toLowerCase().charCodeAt(0);
    if (c >= 97 && c <= 122) return [c - 96];
    if (k === '[') return [27];
    if (k === ' ' || k === '@') return [0];
    if (k === '\\') return [28];
    if (k === ']') return [29];
    return null;
  }
  if (KEYSEQ[k] !== undefined) return [...(e.altKey ? '\x1b' : ''), ...KEYSEQ[k]].map(c => c.charCodeAt(0));
  if (k.length === 1 || [...k].length === 1) return [...(e.altKey ? [27] : []), ...enc.encode(k)];
  return null;
}

export class Or1kMachine {
  constructor(opts = {}) {
    this.listeners = new Map();
    this.raw = false;
    this.persistName = null;
    this.status = null;
    this.paused = false;
    this.worker = null;
    this.timers = [];
    this.fbUsed = false;
    this.ips = 0;
    this.t0 = 0;
    if (opts.terminal) this.termEl = opts.terminal;
    if (opts.display) this.attachDisplay(opts.display);
  }

  on(ev, fn) {
    if (!this.listeners.has(ev)) this.listeners.set(ev, new Set());
    this.listeners.get(ev).add(fn);
    return () => this.listeners.get(ev).delete(fn);
  }
  emit(ev, arg) { for (const fn of this.listeners.get(ev) || []) fn(arg); }
  send(command, data, transfer) { if (this.worker) this.worker.postMessage({ command, data }, transfer || []); }

  // opts: sysroot (URL of the sysroot: or1k/vmlinux.bin.bz2, or1k/basefs.json,
  // fs.json, fs/...), arenaMb (RAM, a power of two, 16..512), net ({ relay }
  // or none), uploads (the IndexedDB medium of the person's files: put in
  // /home/user at boot), fps (the framebuffer's, 20)
  async start(opts = {}) {
    this.opts = opts;
    if (this.termEl && !this.term) await this.attachTerminal(this.termEl);
    const root = new URL(opts.sysroot || './or1k/sysroot/', location.href).href.replace(/\/?$/, '/');
    let mb = 16;
    while (mb < (opts.arenaMb || 64) && mb < 512) mb *= 2;
    this.mb = mb;
    this.boot = {
      system: { memorysize: mb, arch: 'or1k', cpu: 'asm', ncores: 1 },
      kernel: root + 'or1k/vmlinux.bin.bz2',
      fs: { sysroot: root, basefsURL: root + 'or1k/basefs.json', extendedfsURL: root + 'fs.json', earlyload: [], lazyloadimages: [] },
    };
    this.emit('status', this.status = { state: 'loading', or1k: true, ips: 0 });
    await this.startWorker();
  }

  async startWorker() {
    const w = new Worker(new URL('./or1k/worker.js', import.meta.url), { type: 'module' });
    this.worker = w;
    this.fsReady = false;
    this.halted = false;
    this.stopping = false; this.haltText = '';
    this.t0 = Date.now();
    this.instTotal = 0;
    this.nc = [0, 0, 0, 0, 0];      // the card's frames and bytes in and out, drops (net.js counts())
    this.netIp = 0;
    w.onmessage = e => this.receive(e.data);
    w.onerror = e => this.emit('error', { message: `or1k: ${e.message || 'the worker failed'}` });
    if (this.opts.hv) await this.hvSlot(this.opts.hv);
    // (unplugged, vm net NAME none: no card)
    if (this.opts.net && (this.opts.net.relay || (this.opts.net.channel && this.opts.net.link !== false))) await this.openNet(this.opts.net);
    this.timers.push(setInterval(() => this.send('GetIPS', 0), 1000));
    const fps = this.opts.fps || 20;
    this.timers.push(setInterval(() => {
      if (this.canvas && !this.paused && !(typeof document !== 'undefined' && document.hidden)) this.send('GetFB', 0);
    }, 1000 / fps));
  }

  receive(m) {
    const d = m.data;
    switch (m.command) {
      case 'WorkerReady':
        this.send('Init', this.boot.system);
        this.send('Reset');
        this.send('LoadFilesystem', this.boot.fs);
        break;
      case 'fsjson':
        if (d === this.boot.fs.extendedfsURL) this.fsLoaded();
        break;
      case 'execute':
        if (this.paused) this.pending = true;
        else this.send('execute', 0);
        break;
      case 'tty0': {
        const b = Uint8Array.from(d);
        if (this.term) for (const c of b) this.term.PutChar(c);
        if (this.hv) for (const c of b) this.hv.conByte(c);
        this.emit('out', b);
        if (this.stopping) this.watchHalt(b);
        break;
      }
      case 'tty1': this.emit('out1', Uint8Array.from(d)); break;
      case 'GetIPS': {
        this.ips = d;
        this.instTotal += d;
        this.status = { state: this.paused ? 'paused' : 'running', or1k: true, ips: d, cpuIps: [d], simMs: Date.now() - this.t0, mb: this.mb };
        this.emit('status', this.status);
        if (this.hv) this.hvPublish();
        break;
      }
      case 'GetFB': this.drawFB(d); break;
      case 'ethmac': {
        const f = new Uint8Array(d);
        if (this.net) { this.net.send(f); this.nc[1]++; this.nc[3] += f.length; }
        break;
      }
      case 'tar': this.emit('download', { name: this.tarName || 'home.tar', bytes: new Uint8Array(d) }); break;
      // jor1k's own log: in the console's verbose level (an error's last lines say why it stopped)
      case 'Debug': this.lastDebug = String(d); (this.opts.debug ? console.log : console.debug)('or1k:', d); break;
      // (Linux's power-off ends in an Abort too: jor1k's CPU stops on it --
      // a halt asked for, status 0)
      case 'Abort':
        if (!this.halted) {
          const off = this.stopping && POWEROFF.test(this.haltText);
          if (!off) console.error('or1k: the machine stopped:', this.lastDebug || '');
          this.haltNow(off ? 0 : -1);
        }
        break;
    }
  }

  // the sysroot's files are all named: the page's own files laid over
  // them, then the kernel booted
  async fsLoaded() {
    if (this.fsReady) return;
    this.fsReady = true;
    const n = this.opts.net || {};
    const on = !!(n.relay || (n.channel && n.link !== false));
    this.mergeText('etc/emulator_info', `network:${on ? 1 : 0}\ncolumns:${TERM_COLS}\nrows:${TERM_ROWS}\n`);
    // on one of the hypervisor's NAT networks: the address hvnet.js gives
    // machine ID there (10.4.0.ID+1 on nat), its MAC 52:54:00:c4:00:ID, the
    // network's router (10.4.0.254 on nat) its gateway and DNS server (none
    // when host-only; no DHCP there: c4pc's guests are told theirs), and
    // /etc/hosts the network's machines by name and as vmID (hostsFor:
    // ping NAME, as C4IX's). Its network, and those names, are the ones it
    // starts with: vm net moves it at its next start.
    // On the relay the sysroot's own stands: eth0 by DHCP, from the relay
    if (n.channel && on) {
      const id = n.id | 0, hex = id.toString(16).padStart(2, '0');
      const r = n.route || { gw: 0x0a0400fe, dns: 0x0a0400fe, bits: 24 };
      const ip = n.ip === undefined ? (0x0a040001 + id) >>> 0 : n.ip >>> 0;
      const q = a => `${a >>> 24}.${(a >>> 16) & 255}.${(a >>> 8) & 255}.${a & 255}`;
      this.mergeText('etc/network/interfaces', 'auto lo\niface lo inet loopback\n\nauto eth0\niface eth0 inet static\n' +
        `  address ${q(ip)}\n  netmask ${q((0xffffffff << (32 - r.bits)) >>> 0)}\n  gateway ${q(r.gw)}\n  hwaddress ether 52:54:00:c4:00:${hex}\n`);
      if (r.dns) this.mergeText('etc/resolv.conf', `nameserver ${q(r.dns)}\n`);
      this.mergeText('etc/hosts', hostsFor(n.peers, ip, r.bits, q));
      this.netIp = ip | 0;
    }
    if (this.opts.uploads) await this.mergeUploads(this.opts.uploads).catch(e => console.warn('or1k: uploads:', e));
    this.send('LoadAndStart', this.boot.kernel);
  }
  mergeText(name, text) { this.send('MergeFile', { name, data: enc.encode(text) }); }
  // a file of the person's, into /home/user (made a directory at a time)
  upload(name, bytes) {
    const parts = String(name).split('/').filter(Boolean);
    let dir = 'home/user';
    for (const p of parts.slice(0, -1)) { dir += '/' + p; this.send('CreateDirectory', dir); }
    this.send('MergeFile', { name: `${dir}/${parts[parts.length - 1]}`, data: new Uint8Array(bytes) });
  }
  // the Uploads (app.js's dialog, kept in IndexedDB): /home/user/FOLDER/FILE
  async mergeUploads(medium) {
    const { MediaStore, indexedDbBackend } = await import('../src/c4bb/web/store.js');
    this.store = this.store || new MediaStore(indexedDbBackend());
    for (const [name, data] of await this.store.load(medium)) this.upload(name, data);
  }
  // /home/user as a tar, saved by the page (its 'download')
  downloadHome(path = 'home/user') {
    this.tarName = path.split('/').pop() + '.tar';
    this.send('tar', path);
  }

  // ---- the network: the ethoc card's frames on the relay, as jor1k's,
  // or on the hypervisor's switch (hvnet.js: NAT behind its router), its
  // port ID's there (net.js SwitchPort; the MAC Linux sends from learnt
  // from its first frame); a hub's channel where there is no table ----
  async openNet(n) {
    const net = await import('./net.js');
    const seg = n.seg | 0;
    const port = n.relay ? new net.RelayPort(n.relay, { log: s => console.log(s) })
      : net.SwitchTable.ok(n.table) ? new net.SwitchPort(n.channel, n.id | 0, seg, n.table)
      : new net.ChannelPort(net.segChannel(n.channel, seg));
    port.onframe = f => {
      this.nc[0]++; this.nc[2] += f.length;
      if (n.relay) this.sniffLease(f);
      const b = f.slice().buffer;
      this.send('ethmac', b, [b]);
    };
    if (port.open) port.open();
    this.net = port;
  }
  // the address the relay leased the guest (a DHCP ACK on its way in), for
  // the hypervisor's INFO (netip): the guest's own udhcpc asked for it
  sniffLease(f) {
    if (f.length < 282 || f[12] !== 8 || f[13] !== 0 || f[23] !== 17) return;
    const ip = 14 + ((f[14] & 15) << 2);
    if (((f[ip] << 8) | f[ip + 1]) !== 67 || ((f[ip + 2] << 8) | f[ip + 3]) !== 68) return;
    const d = ip + 8;
    if (f[d] !== 2 || f[d + 236] !== 99 || f[d + 237] !== 130) return;   // a reply, with the magic cookie
    for (let o = d + 240; o < f.length && f[o] !== 255;) {
      if (f[o] === 0) { o++; continue; }
      if (f[o] === 53 && f[o + 2] === 5) { this.netIp = ((f[d + 16] << 24) | (f[d + 17] << 16) | (f[d + 18] << 8) | f[d + 19]) | 0; return; }
      o += 2 + f[o + 1];
    }
  }

  // ---- a guest of the hypervisor (hvhub.js): its slot in hv.js's block ----
  // what VM 0 reads at once (INFO, vm log, Machines): alive, its console,
  // its counters, its screen, its card, and halted with its status
  async hvSlot(h) {
    const { HvGuest, slotViews, W, F, SCREEN } = await import('./hv.js');
    this.hv = new HvGuest(h.sab, h.id, h.runId, h.post);
    this.hvV = { s: slotViews(h.sab, h.id), W, F, SCREEN };
  }
  hvPublish() {
    if (!this.hv.mine()) return;
    const { s, W, F, SCREEN } = this.hvV, w = s.w, f = s.f;
    w[W.NCPU] = 1;
    f[F.CYC] = this.instTotal; f[F.CYCLES] = this.instTotal;
    f[F.HEAP] = this.mb * 1024;
    f[F.UP] = Date.now() - this.t0;
    w[W.SCREEN] = this.fbUsed ? SCREEN.DISPLAY : SCREEN.TEXT;
    w[W.HASNET] = this.net ? 1 : 0;
    if (this.net) { for (let k = 0; k < 5; k++) f[F.NET + k] = this.nc[k]; w[W.NETIP] = this.netIp | 0; }
  }
  // halted: its status for VM 0, and the machine gone
  haltNow(status) {
    if (this.halted) return;
    this.halted = true;
    clearTimeout(this.stopTimer);
    if (this.hv) { this.hvPublish(); this.hv.halted(status); }
    this.stopWorker();
    this.emit('exit', { status, cycles: this.instTotal, or1k: true, why: status < 0 ? this.lastDebug || '' : '' });
  }
  // the hypervisor's STOP: at once (NOW), or Linux shut down first --
  // poweroff on its root console (ttyS1), and halted when the kernel says
  // it powered down (or 30 s on, whatever it says)
  hvStop(now) {
    if (now || !this.worker) { this.haltNow(0); return; }
    if (this.paused) this.resume();
    this.stopping = true;
    this.send('tty1', [...enc.encode('\npoweroff\n')]);
    this.stopTimer = setTimeout(() => this.haltNow(0), 30000);
  }
  watchHalt(b) {
    this.haltText = (this.haltText || '') + String.fromCharCode(...b);
    if (POWEROFF.test(this.haltText)) setTimeout(() => this.haltNow(0), 1000);
    if (this.haltText.length > 4096) this.haltText = this.haltText.slice(-1024);
  }

  // ---- the console: jor1k's terminal (the Linux console's sequences) ----
  async attachTerminal(el) {
    const Terminal = await loadCjs(new URL('./or1k/jor1k/js/master/dev/terminal.js', import.meta.url).href);
    const c = document.createElement('canvas');
    c.width = TERM_COLS * 8; c.height = TERM_ROWS * 16;
    c.id = `or1k-tty-${Math.random().toString(36).slice(2)}`;
    c.className = 'or1k-tty';
    el.replaceChildren(c);
    this.term = new Terminal(TERM_ROWS, TERM_COLS, c.id);
    this.termCanvas = c;
    el.addEventListener('keydown', e => {
      const k = e.key.length === 1 ? e.key.toLowerCase() : e.key;
      if ((e.ctrlKey && e.shiftKey && k === 'v') || (e.shiftKey && !e.ctrlKey && k === 'Insert')) {
        e.preventDefault(); this.pasteClipboard(); return;
      }
      const b = keyBytes(e);
      if (!b) return;
      e.preventDefault();
      this.send('tty0', b);
    });
    el.addEventListener('paste', e => {
      const text = e.clipboardData && e.clipboardData.getData('text');
      e.preventDefault();
      if (text) this.paste(text);
    });
    return this.term;
  }

  // ---- the framebuffer: 640x400, 16 bits, two pixels a word ----
  attachDisplay(canvas) {
    this.canvas = canvas;
    canvas.width = FB_W; canvas.height = FB_H;
    canvas.tabIndex = 0;
    this.fbctx = canvas.getContext('2d');
    this.fbctx.fillStyle = '#000'; this.fbctx.fillRect(0, 0, FB_W, FB_H);
    this.fbimg = this.fbctx.createImageData(FB_W, FB_H);
    const at = e => {
      const r = canvas.getBoundingClientRect();
      return { x: (e.clientX - r.left) * FB_W / r.width, y: (e.clientY - r.top) * FB_H / r.height };
    };
    canvas.addEventListener('mousedown', e => { canvas.focus(); this.send('tsmousedown', at(e)); });
    canvas.addEventListener('mouseup', e => this.send('tsmouseup', at(e)));
    canvas.addEventListener('mousemove', e => this.send('tsmousemove', at(e)));
    // the keyboard device (Linux's input layer: what a program on the
    // framebuffer reads), while the screen has the focus
    canvas.addEventListener('keydown', e => { if (!e.metaKey) { e.preventDefault(); this.send('keydown', { keyCode: e.keyCode, charCode: e.charCode }); } });
    canvas.addEventListener('keyup', e => { if (!e.metaKey) { e.preventDefault(); this.send('keyup', { keyCode: e.keyCode, charCode: e.charCode }); } });
  }
  drawFB(buf) {
    if (!this.fbimg) return;
    const data = this.fbimg.data;
    let o = 0, any = 0;
    for (let i = 0; i < buf.length; i++) {
      const x = buf[i];
      any |= x;
      data[o++] = (x >> 24) & 0xF8; data[o++] = (x >> 19) & 0xFC; data[o++] = (x >> 13) & 0xF8; data[o++] = 255;
      data[o++] = (x >> 8) & 0xF8; data[o++] = (x >> 3) & 0xFC; data[o++] = (x << 3) & 0xF8; data[o++] = 255;
    }
    this.fbctx.putImageData(this.fbimg, 0, 0);
    if (any && !this.fbUsed) { this.fbUsed = true; this.emit('screen', 'display'); }
  }

  // ---- input and control, as C4M's ----
  write(s) {
    const b = typeof s === 'string' ? enc.encode(s) : new Uint8Array(s);
    this.send('tty0', [...b]);
  }
  paste(text) { this.write(String(text).replace(/\r?\n/g, '\r')); }
  async pasteClipboard() {
    try { this.paste(await navigator.clipboard.readText()); } catch { /* the browser would not */ }
    if (this.termEl) this.termEl.focus();
  }
  signal(sig = 2) { if (sig === 2) this.send('tty0', [3]); }
  // the CPU held (the worker's Pause: jor1k/README.md), and `execute` not answered
  pause() {
    this.paused = true;
    this.send('Pause');
    if (this.term) this.term.PauseBlink(true);
  }
  resume() {
    this.paused = false;
    if (this.term) this.term.PauseBlink(false);
    this.send('Resume');
    if (this.pending) { this.pending = false; this.send('execute', 0); }
  }
  // boot again from the sysroot: the machine's files as they were (jor1k's
  // are in memory: what was written is gone)
  async reset() {
    this.stopWorker();
    if (this.term) { this.term.PutChar(27); this.term.PutChar(99); }   // ESC c: the console cleared
    if (this.fbctx) { this.fbctx.fillStyle = '#000'; this.fbctx.fillRect(0, 0, FB_W, FB_H); }
    this.fbUsed = false; this.paused = false; this.pending = false;
    await this.startWorker();
  }
  stopWorker() {
    for (const t of this.timers) clearInterval(t);
    this.timers = [];
    if (this.net) { this.net.close(); this.net = null; }
    if (this.worker) { this.worker.terminate(); this.worker = null; }
  }
  terminate() { this.stopWorker(); }
  resetFiles() { return this.reset(); }
}
