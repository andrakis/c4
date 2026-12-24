// dbg-server.js - the debugger's wire, the engine's end (plan-debugger.md
// section 5): gdb's packet framing, $payload#checksum, with commands that
// follow gdb's remote protocol where one fits and c4's own (qC4.*) where
// none does. src/c4pc/dbg.c speaks the same; docs/debugger.md lists it.
//
// It knows nothing of sockets: the host hands it what arrives (feed) and
// gives it a send. Nor does it run the machine: the host's loop does, and
// asks it between runs whether it may (running), tells it when a run
// stopped for the debugger (stopped) or the machine ended (exited). While
// the machine is stopped, everything a client asks -- registers, memory,
// a step -- is done here at once.
//
// Numbers are hex, as gdb's are. Threads are CPUs, numbered from 1 (gdb
// keeps 0 for "any").
//
// D5: a stop's reply says what stopped it -- reason:bp, watch (with the
// address, the access, the writer's pc, the old and new bytes and what
// wrote, hex), catch (which one, and where) -- and a tracepoint's hit is
// an O packet while the machine runs: Oc4log;FIELDS. A client that comes
// (qSupported) has the machine's halts caught until it says otherwise.

import { STOP } from './c4m.js';
import { howText } from './dbg.js';
import { CATCHES } from './dbg-share.js';

const hex = v => (v >>> 0).toString(16);
const hexBig = v => Math.max(0, Math.floor(v)).toString(16);
// ptbr: the MMU's page directory (0 with it off); udir: the kernel's map of
// user addresses; task: the running task's id by qC4.TaskAt, -1 unknown
const REGS = ['pc', 'sp', 'bp', 'a', 'mode', 'cpu', 'cycle', 'traph', 'interval', 'ptbr', 'udir', 'task'];

export function frame(payload) {
  let sum = 0;
  for (let i = 0; i < payload.length; i++) sum = (sum + payload.charCodeAt(i)) & 255;
  return `$${payload}#${sum.toString(16).padStart(2, '0')}`;
}

// $...#xx packets, ^C, and acks out of a byte stream: calls onPacket(text)
// and onBreak(); a packet whose checksum is wrong is answered '-'
export class Framer {
  constructor(onPacket, onBreak, sendRaw) {
    this.buf = ''; this.onPacket = onPacket; this.onBreak = onBreak; this.sendRaw = sendRaw; this.acks = true;
  }
  feed(s) {
    this.buf += s;
    for (;;) {
      if (!this.buf.length) return;
      const c = this.buf[0];
      if (c === '\x03') { this.buf = this.buf.slice(1); this.onBreak(); continue; }
      if (c !== '$') { this.buf = this.buf.slice(1); continue; }     // acks, noise
      const h = this.buf.indexOf('#');
      if (h < 0 || this.buf.length < h + 3) return;
      const body = this.buf.slice(1, h), sum = parseInt(this.buf.slice(h + 1, h + 3), 16);
      this.buf = this.buf.slice(h + 3);
      let s2 = 0;
      for (let i = 0; i < body.length; i++) s2 = (s2 + body.charCodeAt(i)) & 255;
      if (s2 !== sum) { if (this.acks) this.sendRaw('-'); continue; }
      if (this.acks) this.sendRaw('+');
      this.onPacket(body.replace(/}(.)/gs, (_, x) => String.fromCharCode(x.charCodeAt(0) ^ 0x20)));
    }
  }
}

export class DbgServer {
  // dbg: dbg.js's Debug, attached; send(text): bytes to the client;
  // opts: { wait: stopped until the client says go; image: { path, code, data } }
  constructor(dbg, send, opts = {}) {
    this.dbg = dbg;
    this.sendRaw = send;
    this.image = opts.image || null;
    this.framer = new Framer(p => this.packet(p), () => this.interrupt(), send);
    this.state = 'running';
    if (opts.wait) this.setState('stopped');
    this.last = opts.wait ? 'S05' : null;     // the stop reply '?' gives
    this.pendingStop = false;                 // a 'c' or 's' waits for the next stop
    this.pauseReq = false;
    this.cpu = 0;                             // Hg: whose registers, whose step
    this.waiters = [];
    this.ended = null;                        // the exit's reply, once the machine has ended
    dbg.onLog = info => this.sendRaw(frame('Oc4log;' + logText(info)));
  }
  feed(s) { this.framer.feed(s); }
  reply(p) { this.sendRaw(frame(p)); }
  get running() { return this.state === 'running'; }
  // the host's loop: resolves when it may run the machine again
  whenRunning() { return this.running ? Promise.resolve() : new Promise(r => this.waiters.push(r)); }
  go() { this.setState('running'); for (const r of this.waiters.splice(0)) r(); }
  // Stopped, the machine's real-time clocks stand still: the devices
  // leave the pause out of RTC_MS and the PIT (devices.js pause, D6)
  setState(state) {
    this.state = state;
    const dev = this.dbg.m0 && this.dbg.m0.dev;
    if (dev && dev.pause) dev.pause(state !== 'running');
  }

  machine(cpu = this.cpu) { return this.dbg.machines[cpu] || this.dbg.machines[0]; }

  // ---- what the host's loop tells it ----
  // a run ended with STOP.DEBUG, or the host saw pauseReq between runs
  // Every CPU is stopped with it first (dbg.js allStop): on threads a
  // pause may find another CPU's breakpoint met meanwhile, and says that.
  stopped(why) {
    this.late = this.dbg.allStop();
    const st = this.dbg.stopped;
    let p;
    if (!st) {
      p = `T02thread:${hex(this.cpu + 1)};reason:pause;cycle:${hexBig(this.machine().cycle)};`;
    } else {
      this.cpu = st.cpu;
      p = stopText(st);
    }
    this.pauseReq = false;
    this.setState('stopped');
    this.last = p;
    if (this.pendingStop) { this.pendingStop = false; this.reply(p); }
  }
  // the machine has ended: status is its exit status
  exited(status) {
    this.ended = `W${hex(status & 255).padStart(2, '0')}`;
    this.setState('stopped');
    this.last = this.ended;
    if (this.pendingStop) { this.pendingStop = false; this.reply(this.ended); }
  }

  interrupt() {
    if (this.running) this.pauseReq = true;
  }

  // ---- the client's packets ----
  packet(p) {
    let r;
    try { r = this.answer(p); } catch (e) { r = 'E.' + String(e.message || e).replace(/[$#}*]/g, ' '); }
    if (r !== null) this.reply(r);
  }
  answer(p) {
    const d = this.dbg;
    // '?' of a running machine stops it, as gdb's attach does: the reply
    // is the stop, when the host's loop has made it
    if (p === '?') {
      if (this.running) { this.pendingStop = true; this.pauseReq = true; return null; }
      return this.last || 'S05';
    }
    // a client beginning: what one before it set goes (dbg.c's, for a serial line)
    if (p.startsWith('qSupported')) { d.clearAll(); d.setCatches(DEFAULT_CATCHES); return 'PacketSize=4000;QStartNoAckMode+;qC4+'; }
    if (p === 'QStartNoAckMode') { this.reply('OK'); this.framer.acks = false; return null; }
    if (p === 'qfThreadInfo') return 'm' + d.machines.map((_, i) => hex(i + 1)).join(',');
    if (p === 'qsThreadInfo') return 'l';
    if (p === 'qC') return `QC${hex(this.cpu + 1)}`;
    if (p[0] === 'H') {
      const t = parseInt(p.slice(2), 16);
      if (t > 0 && t <= d.machines.length) this.cpu = t - 1;
      return 'OK';
    }
    if (p === 'qC4.Info') {
      const m = d.machines[0];
      return `engine:libjs;word:4;cpus:${hex(d.machines.length)};mmu:${m.mmu !== null && m.mmu.on ? 1 : 0};` +
             `loops:${d.loops ? 1 : 0};`;
    }
    if (p === 'qC4.Regs') return REGS.join(',');
    // each CPU's state: run, wait (parked in CWAI), sleep (USLP), halt, off
    if (p === 'qC4.Cpus') return d.cpuStates().join(',');
    if (p === 'qC4.Image') {
      const im = this.image;
      if (!im) return 'E01';
      return `path:${bytesHex(new TextEncoder().encode(im.path))};code:${hex(im.code)};data:${hex(im.data)};`;
    }
    if (p === 'qC4.Breaks') return d.breakpoints().map(b => `${hex(b.id)},${hex(b.addr)},${hex(b.hits)}`).join(';') || 'l';
    if (p.startsWith('qC4.Break:')) return hex(d.addBreak(parseBreak(p.slice(10))));
    if (p.startsWith('qC4.Delete:')) return d.removeBreak(parseInt(p.slice(11), 16)) ? 'OK' : 'E02';
    // watchpoints: qC4.Watch:ADDR,LEN,w|r|a[;cpu=N;task=N;ignore=N;log=1], on physical addresses
    if (p.startsWith('qC4.Watch:')) return hex(d.addWatch(parseWatch(p.slice(10))));
    if (p === 'qC4.Watches') return d.watches().map(w => `${hex(w.id)},${hex(w.addr)},${hex(w.len)},${'wra'[w.acc - 1]},${hex(w.hits)}`).join(';') || 'l';
    // the catches: qC4.Catch:NAME,NAME (none: empty); qC4.Catches lists them
    if (p.startsWith('qC4.Catch:')) {
      const names = p.slice(10).split(',').filter(Boolean);
      for (const n of names) if (!CATCHES.includes(n)) throw new Error(`no catch ${n}`);
      d.setCatches(names);
      return 'OK';
    }
    if (p === 'qC4.Catches') return [...d.catches].join(',');
    // the ring of the current CPU, newest first: FROM,TO;...; qC4.RingOn:1 keeps it with nothing set
    if (p === 'qC4.Ring') return d.ring(this.machine()).map(e => `${hex(e.from)},${hex(e.to)}`).join(';') || 'l';
    if (p.startsWith('qC4.RingOn:')) { d.setRing(p.slice(11) !== '0'); return 'OK'; }
    // a virtual address's physical one through a directory: qC4.Phys:DIR,ADDR, or E01
    if (p.startsWith('qC4.Phys:')) {
      const [dir, a] = p.slice(9).split(',').map(x => parseInt(x, 16));
      const pa = d.vphys(dir, a);
      return pa < 0 ? 'E01' : hex(pa);
    }
    // where the running task is: qC4.TaskAt:CUR,OFF (the word pointing at it, the id's offset in it)
    if (p.startsWith('qC4.TaskAt:')) {
      const [cur, off] = p.slice(11).split(',').map(x => parseInt(x, 16));
      d.setTaskAt(cur, off);
      return 'OK';
    }
    // memory through a page directory: qC4.Vm:DIR,ADDR,LEN; '--' a byte not there
    if (p.startsWith('qC4.Vm:')) {
      const [dir, a, n] = p.slice(7).split(',').map(x => parseInt(x, 16));
      return d.vread(dir, a, Math.min(n, 0x8000)).map(b => b === null ? '--' : b.toString(16).padStart(2, '0')).join('');
    }
    if (p[0] === 'Z' || p[0] === 'z') {
      const [kind, addr] = p.slice(1).split(',').map(x => parseInt(x, 16));
      if (kind > 4) return '';
      if (kind >= 2) {                                                  // gdb's watchpoints: write, read, access
        const len = parseInt(p.split(',')[2], 16) || 4, acc = kind === 2 ? 1 : kind === 3 ? 2 : 3;
        if (p[0] === 'Z') { d.addWatch({ addr, len, acc }); return 'OK'; }
        for (const w of d.watches()) if (w.addr === addr >>> 0 && w.acc === acc && !Object.keys(w.cond).length) d.removeWatch(w.id);
        return 'OK';
      }
      if (p[0] === 'Z') { d.addBreak({ addr }); return 'OK'; }
      for (const b of d.breakpoints()) if (b.addr === (addr | 0) && !b.temp && !Object.keys(b.cond).length) d.removeBreak(b.id);
      return 'OK';
    }
    if (p === 'D') { d.clearAll(); this.resumeAll(); return 'OK'; }
    if (p === 'k') { d.m0.dev.halted = true; d.m0.dev.status = 137; this.resumeAll(); return null; }
    if (this.ended && /^[cgsmMpP]/.test(p)) return 'E03';
    if (p === 'g') {
      const r = d.regs(this.machine());
      return REGS.map(n => regHex(r, n)).join('');
    }
    if (p[0] === 'p') { const n = parseInt(p.slice(1), 16); return regHex(d.regs(this.machine()), REGS[n]); }
    if (p[0] === 'P') {
      const [n, v] = p.slice(1).split('=');
      const name = REGS[parseInt(n, 16)];
      d.setReg(this.machine(), name, unle32(v));
      return 'OK';
    }
    if (p[0] === 'm') {
      const [a, n] = p.slice(1).split(',').map(x => parseInt(x, 16));
      return bytesHex(d.read(a, Math.min(n, 0x8000)));
    }
    if (p[0] === 'M') {
      const [head, data] = p.slice(1).split(':');
      const a = parseInt(head.split(',')[0], 16);
      d.write(a, hexBytes(data));
      return 'OK';
    }
    if (p === 'c' || p.startsWith('vCont;c')) {
      if (this.running) return 'E04';
      this.pendingStop = true;
      this.resumeAll();
      return null;
    }
    if (p === 's' || p.startsWith('vCont;s')) {
      if (this.running) return 'E04';
      const m = this.machine();
      const s = d.step(m);
      if (s === STOP.HALT || m.dev.halted) { this.exited(m.dev.status | 0); this.go(); return this.ended; }
      const st = d.stopped;
      this.last = st ? stopText(st) : `T05thread:${hex(this.cpu + 1)};reason:step;cycle:${hexBig(m.cycle)};`;
      return this.last;
    }
    if (p === 'vCont?') return 'vCont;c;s';
    return '';                                   // not known: gdb's empty reply
  }
  resumeAll() {
    this.dbg.resume();
    this.go();
  }
}

// the catches a client has when it comes: the machine's halts (not DBG,
// which is the guest's own debugger's unless asked for)
const DEFAULT_CATCHES = ['wild', 'guard', 'tlev', 'rom'];

const textHex = s => bytesHex(new TextEncoder().encode(s));
// a watchpoint's or a catch's fields, after the stop's own (dbg.c the same)
function whatText(st) {
  if (st.reason === 'watch')
    return `addr:${hex(st.addr)};len:${hex(st.len)};acc:${st.acc === 2 ? 'r' : 'w'};wpc:${hex(st.wpc)};` +
           `old:${bytesHex(st.old)};new:${bytesHex(st.now)};` + (st.how ? `how:${textHex(howText(st.how, st.howArg))};` : '');
  if (st.reason === 'catch') return `catch:${st.catch};addr:${hex(st.addr)};wpc:${hex(st.wpc)};`;
  return '';
}
function stopText(st) {
  return `T05thread:${hex(st.cpu + 1)};reason:${st.reason};` + (st.id ? `id:${hex(st.id)};` : '') + `cycle:${hexBig(st.cycle)};` + whatText(st);
}
// a tracepoint's hit: Oc4log; then these
function logText(x) {
  return `id:${hex(x.id)};cpu:${hex(x.cpu)};task:${hex(x.task === undefined ? -1 : x.task)};cycle:${hexBig(x.cycle)};pc:${hex(x.pc)};` +
         (x.reason === 'watch' ? whatText(x) : '') + `bt:${(x.bt || []).map(hex).join(',')};`;
}

// qC4.Watch:ADDR,LEN,KIND[;cpu=N;task=N;ignore=N;log=1]
function parseWatch(s) {
  const [head, ...kv] = s.split(';');
  const [a, n, k] = head.split(',');
  if (!/^[wra]$/.test(k || '')) throw new Error('a watchpoint is w, r or a');
  const w = { addr: parseInt(a, 16), len: parseInt(n, 16), kind: k, cond: {} };
  for (const x of kv) {
    if (!x) continue;
    const [key, v] = x.split('='), num = parseInt(v, 16);
    if (key === 'cpu') w.cond.cpu = num;
    else if (key === 'task') w.cond.task = num | 0;
    else if (key === 'ignore') w.ignore = num;
    else if (key === 'log') w.log = num !== 0 ? true : null;
    else throw new Error(`no condition ${key}`);
  }
  return w;
}

// qC4.Break:ADDR[;cpu=N;mode=N;bpmin=X;ignore=N;temp=1;log=1]
function parseBreak(s) {
  const [a, ...kv] = s.split(';');
  const b = { addr: parseInt(a, 16), cond: {} };
  for (const x of kv) {
    if (!x) continue;
    const [k, v] = x.split('=');
    const n = parseInt(v, 16);
    if (k === 'cpu') b.cond.cpu = n;
    else if (k === 'space') b.space = n ? 'u' : 'k';
    else if (k === 'task') b.cond.task = n | 0;
    else if (k === 'mode') b.cond.mode = n;
    else if (k === 'bpmin') b.cond.bpMin = n | 0;
    else if (k === 'ignore') b.ignore = n;
    else if (k === 'temp') b.temp = n !== 0;
    else if (k === 'log') b.log = n !== 0 ? true : null;
    else throw new Error(`no condition ${k}`);
  }
  return b;
}

function le32(v) {
  v >>>= 0;
  return [v & 255, (v >>> 8) & 255, (v >>> 16) & 255, v >>> 24].map(b => b.toString(16).padStart(2, '0')).join('');
}
function unle32(h) {
  const b = hexBytes(h.padEnd(8, '0'));
  return b[0] | b[1] << 8 | b[2] << 16 | b[3] << 24;
}
// bytes as hex, and back: the page has no Buffer
export function bytesHex(b) { let s = ''; for (const x of b) s += x.toString(16).padStart(2, '0'); return s; }
export function hexBytes(h) { const b = new Uint8Array(h.length >> 1); for (let i = 0; i < b.length; i++) b[i] = parseInt(h.substr(2 * i, 2), 16); return b; }
function word64(v) { const lo = v % 4294967296, hi = Math.floor(v / 4294967296); return le32(lo) + le32(hi); }
function regHex(r, name) {
  if (name === 'cycle') return word64(r.cycle);
  return le32(name === 'traph' ? r.trapHandler : name === 'interval' ? r.cycleInterval : r[name]);
}
