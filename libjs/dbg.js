// dbg.js - the debugger's server side in libjs: breakpoints, watchpoints,
// catches, stepping, registers and memory, for a machine and its CPUs
// (~/gate/plans/plan-debugger.md; src/c4pc/dbg.c is its copy in C).
//
// It knows no source: which file and line an address is, frames by name,
// C4IX's tasks, are the client's (dbg-client.mjs), which asks through the
// wire (section 5). Here is what the machine has to do itself.
//
// Attached, it takes over Machine.run (c4m.js). With nothing set it runs
// the machine's own loops, untouched; with a breakpoint, a watchpoint, a
// catch or the ring wanted, their copies from dbg-loops.js, which look at
// each instruction's address first and keep the branch ring. A stop
// leaves the CPU before the instruction at its pc, with STOP.DEBUG, and
// `stopped` says why. The next run on that CPU runs that instruction
// without looking again (skip), as gdb steps over the breakpoint it
// stopped at.
//
// Addresses: a breakpoint is at an address the loop that will meet it
// uses. The plain loop (no MMU, and C4IX's kernel mode under it) runs
// physical addresses: `k` breakpoints. User mode under the MMU runs the
// task's virtual ones: `u` breakpoints, met only by the user loops.
//
// A task: a condition task=N compares N with the running task's id, which
// the kernel keeps where taskAt says (qC4.TaskAt: the word that points at
// the running task, as the CPU sees it -- C4IX's per-CPU window -- and the
// id's offset in what it points at). The client learns both from C4IX's
// descriptor (c4ix_dbg).
//
// Watchpoints (plan 2.5, D5) are on physical addresses, a byte a 4 KB page
// in wpageW (written) and wpageR (read). Whatever reaches memory looks
// there before it does, on paths that are already slow: the machine's own
// slow loads and stores (c4m.js), the kernel's through the user window,
// the MMU's (mmu.js), the block opcodes, the devices' DMA (blk.js, net.js,
// the arena's dmaWrite), the accelerators' kit (accel.js), the atomics on
// threads (par.js). The debug loops send a watched page's loads and stores
// there instead of doing them inline, and the MMU keeps a watched frame
// out of its arrays, so the user loops do too. An access to a watched word
// is noted (wcheck), with the value before it, and the CPU stops at its
// next look, after the instruction: wst, a byte every look reads, says
// one is due. Not watched: pushes and the other stack words the loops
// keep to themselves (PSH, ENT, JSR, the fused STL, a trap's frame) and a
// double's operands.
//
// A catch (D5) is one of the machine's own halts -- a jump into the null
// guard, the boot stack's guard, a TLEV that restores itself, a store
// into the ROM -- or the DBG opcode, stopped at instead: noted the same
// way, and the stop is at the next look. What the machine would have done
// (a halt, and its message) is held back and done at that CPU's next run.
//
// The ring: the debug loops note every control transfer, (from, to), the
// last 64 a CPU, in m.ring (dbg-share.js RING). `info ring` reads it.
//
// Several CPUs (section 3.4) stop together. On smp.js's round robin a stop
// ends the round, the others between their quanta, and smp.js keeps the
// round to go on with. On par.js's threads, CPU 0's Debug has a stand-in
// for each other CPU (par.js RemoteCpu), whose worker has a Debug of its
// own; the two share dbg-share.js's words: a stop there asks every CPU
// to park at its next slice (allStop), and a step or a register set on
// one is a command its own thread carries out while the others stay
// parked.

import { STOP, LOCAL_BASE, LOCAL_END } from './c4m.js';
import { runPlainDbg, mmuRunDbg } from './dbg-loops.js';
import { pteOf } from './mmu.js';
import { accelOpName } from './accel.js';
import { DH, DE, F, MAXBP, bpWord, CATCHES, RING, ringOf, DL, NBT, NLOG, logWord, lo32, hi32, bytesOf, getStop } from './dbg-share.js';

const PAGES = 1 << 20;          // a byte for each 4 KB page of 32-bit addresses

// What made a watched access, besides an instruction's own load or store
export const HOW = { INSN: 0, MSET: 1, MCPY: 2, MCMP: 3, READ: 4, DISK: 5, NET: 6, DEV: 7, SWAP: 8, ACCEL: 9, ATOMIC: 10 };
const HOW_NAMES = ['', 'MSET', 'MCPY', 'MCMP', 'READ (disk DMA)', 'disk DMA (block device)', 'network DMA', 'a device',
                   'swap in', 'accelerator', 'atomic'];
export function howText(how, arg) {
  if (how === HOW.ACCEL) return `accelerator ${accelOpName(arg)}`;
  return HOW_NAMES[how] || '';
}

export class Debug {
  constructor() {
    this.bpageK = null;                    // 1 on a page with a k breakpoint (made with the first)
    this.bpageU = null;                    // ... with a u one
    this.wpageW = null;                    // 1 on a physical page a watchpoint watches for writes
    this.wpageR = null;                    // ... for reads
    this.bps = new Map();                  // id -> breakpoint
    this.byAddrK = new Map();              // address -> [breakpoint]
    this.byAddrU = new Map();
    this.wps = new Map();                  // id -> watchpoint
    this.taskAt = null;                    // { cur, off }: where the running task's id is (qC4.TaskAt)
    this.nextId = 1;
    this.skip = new Map();                 // machine -> the pc it runs once without a look
    this.stopped = null;                   // why the last stop: { reason, cpu, pc, bp, cycle, ... }
    this.machines = [];
    this.loops = runPlainDbg !== null;     // false: the page forbids making code
    this.sh = null;                        // dbg-share.js's words, on par.js's threads
    this.par = null;                       // ... and CPU 0's ParHost there
    this.worker = false;                   // a worker's Debug, its table CPU 0's (sync)
    this.seenGen = 0;
    this.wst = new Uint8Array(1);          // 1: an access or a catch waits for the next look
    this.pend = [];                        // ... which
    this.after = [];                       // [{ m, fn }]: what a catch held back, done at m's next run
    this.catches = new Set();              // CATCHES that stop
    this.passing = false;                  // doing what a catch held back: it does not catch again
    this.ringOn = false;                   // the debug loops (and their ring) with nothing else set
    this.how = 0; this.howArg = 0;         // what is writing now, if not an instruction (accel.js)
    this.onLog = null;                     // a tracepoint's hit, as it happens (dbg-server.js) ...
    this.logs = [];                        // ... or kept here
    this.lost = 0;                         // hits the threads' log had no room for
  }

  // ---- attaching -------------------------------------------------
  attach(m) {
    this.m0 = m;
    const s = m.smp;
    if (s && s.machines) this.machines = s.machines;                      // smp.js
    else if (s && s.dbgCpus) { this.par = s; this.sh = s.dsh; this.machines = s.dbgCpus(); }   // par.js, CPU 0
    else this.machines = [m];
    this.machines.forEach((x, k) => {
      if (this.sh) x.ring = ringOf(this.sh, k);
      else if (!x.ring) x.ring = new Int32Array(RING);
      if (!x.remote) x.dbg = this;
    });
    return this;
  }
  // a worker's (ap.js): its one CPU, the breakpoints from sh
  attachWorker(m, sh) {
    this.m0 = m; this.machines = [m]; this.sh = sh; this.worker = true;
    m.dbg = this;
    m.ring = ringOf(sh, m.cpuId | 0);
    this.sync();
    return this;
  }
  detach() {
    for (const x of this.machines) if (!x.remote) { x.dbg = null; x.wpw = null; x.wpr = null; }
    if (this.m0 && this.m0.arena) this.m0.arena.watch = null;
    this.machines = [];
  }
  get active() { return this.bps.size > 0 || this.wps.size > 0 || this.catches.size > 0 || this.ringOn; }
  pages() {
    if (this.bpageK !== null) return;
    this.bpageK = new Uint8Array(PAGES); this.bpageU = new Uint8Array(PAGES);
    this.wpageW = new Uint8Array(PAGES); this.wpageR = new Uint8Array(PAGES);
  }

  // ---- breakpoints -----------------------------------------------
  // b: { addr, space: 'k' | 'u', cond: { cpu, mode, bpMin, task, test(m, regs) }, ignore, temp, log }
  // A log breakpoint (a tracepoint) logs and goes on: log is a function
  // (info, m), or true for the debugger's log (onLog, logs); ignore skips
  // that many hits first; temp is removed at its first stop. On threads,
  // a breakpoint with a test or a log function is CPU 0's alone: neither
  // crosses to another thread.
  addBreak(b) {
    const addr = b.addr | 0, user = b.space === 'u';
    const bp = { id: b.id || this.nextId++, addr, space: user ? 'u' : 'k', cond: b.cond || {}, ignore: b.ignore | 0, temp: !!b.temp,
                 log: b.log || null, hits: 0, slot: -1 };
    this.pages();
    this.bps.set(bp.id, bp);
    const map = user ? this.byAddrU : this.byAddrK;
    const list = map.get(addr);
    if (list) list.push(bp); else map.set(addr, [bp]);
    (user ? this.bpageU : this.bpageK)[addr >>> 12] = 1;
    if (this.sh && !this.worker) this.publish();
    return bp.id;
  }
  removeBreak(id) {
    if (this.wps.has(id)) return this.removeWatch(id);
    const bp = this.bps.get(id);
    if (!bp) return false;
    this.bps.delete(id);
    const user = bp.space === 'u', map = user ? this.byAddrU : this.byAddrK;
    const list = map.get(bp.addr).filter(x => x !== bp);
    if (list.length) map.set(bp.addr, list); else map.delete(bp.addr);
    const page = bp.addr >>> 12;
    let any = 0;
    for (const a of map.keys()) if (a >>> 12 === page) { any = 1; break; }
    (user ? this.bpageU : this.bpageK)[page] = any;
    if (this.sh && !this.worker) this.publish();
    return true;
  }
  breakpoints() {
    const sh = this.sh;
    if (sh) for (const b of this.bps.values()) if (b.slot >= 0) b.hits = Atomics.load(sh, bpWord(b.slot, DE.HITS));
    return [...this.bps.values()];
  }

  // ---- watchpoints -----------------------------------------------
  // w: { addr (physical), len (bytes), kind: 'w' | 'r' | 'a', cond: { cpu, task }, ignore, log }
  addWatch(w) {
    const acc = w.kind === 'r' ? 2 : w.kind === 'a' ? 3 : w.acc ? w.acc : 1;
    const len = Math.max(1, Math.min((w.len | 0) || 4, 1 << 20));
    const wp = { id: w.id || this.nextId++, addr: w.addr >>> 0, len, acc, cond: w.cond || {}, ignore: w.ignore | 0,
                 log: w.log || null, hits: 0, slot: -1 };
    this.pages();
    this.wps.set(wp.id, wp);
    this.wmark();
    if (this.sh && !this.worker) this.publish();
    return wp.id;
  }
  removeWatch(id) {
    if (!this.wps.delete(id)) return false;
    this.wmark();
    if (this.sh && !this.worker) this.publish();
    return true;
  }
  watches() {
    const sh = this.sh;
    if (sh) for (const w of this.wps.values()) if (w.slot >= 0) w.hits = Atomics.load(sh, bpWord(w.slot, DE.HITS));
    return [...this.wps.values()];
  }
  // The page tables from the watchpoints, and each CPU told: its slow
  // paths look while it has one of a kind (m.wpw, m.wpr), and its MMU
  // forgets what it had cached, so a watched frame takes the slow path
  wmark() {
    this.pages();
    const W = this.wpageW, R = this.wpageR;
    W.fill(0); R.fill(0);
    let anyW = false, anyR = false;
    for (const w of this.wps.values()) {
      for (let p = w.addr >>> 12, e = (w.addr + w.len - 1) >>> 12; p <= e && p < PAGES; p++) {
        if (w.acc & 1) W[p] = 1;
        if (w.acc & 2) R[p] = 1;
      }
      anyW = anyW || (w.acc & 1) !== 0; anyR = anyR || (w.acc & 2) !== 0;
    }
    for (const x of this.machines) {
      if (x.remote) continue;
      x.wpw = anyW ? W : null; x.wpr = anyR ? R : null;
      if (x.mmu) x.mmu.flush();
    }
    if (this.m0 && this.m0.arena) this.m0.arena.watch = anyW || anyR ? this : null;
  }
  // up to 8 bytes of w as memory holds them now
  wval(w) {
    const u8 = this.m0.u8, n = Math.min(8, w.len), out = new Uint8Array(n);
    for (let i = 0; i < n; i++) out[i] = w.addr + i < u8.length ? u8[w.addr + i] : 0;
    return out;
  }
  // CPU m is about to read (acc 2) or write (acc 1) n bytes at physical
  // pa: one of the watched pages? HOW says what does it, past the
  // instruction's own access. wacc is for a word or less, wrange for any
  // run; wdev for a device's write.
  wacc(m, pa, n, acc, how) {
    const t = acc === 1 ? this.wpageW : this.wpageR;
    pa = pa >>> 0;
    if (t === null || (t[pa >>> 12] === 0 && t[((pa + n - 1) >>> 0) >>> 12] === 0)) return;
    this.wcheck(m, pa, n, acc, how);
  }
  wrange(m, pa, n, acc, how) {
    const t = acc === 1 ? this.wpageW : this.wpageR;
    if (t === null || n <= 0) return;
    pa = pa >>> 0;
    for (let p = pa >>> 12, e = (pa + n - 1) >>> 12; p <= e && p < PAGES; p++) if (t[p] !== 0) { this.wcheck(m, pa, n, acc, how); return; }
  }
  wdev(pa, n, how) { this.wrange(this.m0.dev.machine || this.m0, pa, n, 1, how); }
  wcheck(m, pa, n, acc, how) {
    const end = pa + n;
    for (const w of this.wps.values()) {
      if ((w.acc & acc) === 0 || pa >= w.addr + w.len || end <= w.addr) continue;
      if (w.cond.cpu !== undefined && (m.cpuId | 0) !== w.cond.cpu) continue;
      if (w.cond.task !== undefined && this.taskId(m) !== w.cond.task) continue;
      if (this.pend.some(p => p.w === w && p.m === m)) continue;          // once an instruction
      if (!this.take(w)) continue;
      this.pend.push({ type: 'watch', w, m, acc, old: this.wval(w), how: this.how || how | 0, howArg: this.how ? this.howArg : 0 });
      this.wst[0] = 1;
    }
  }

  // ---- catches ---------------------------------------------------
  setCatches(names) {
    this.catches = new Set(CATCHES.filter(n => names.includes(n)));     // in CATCHES' order, as dbg.c lists them
    this.pages();
    if (this.sh && !this.worker) this.publish();
  }
  setRing(on) { this.ringOn = !!on; this.pages(); if (this.sh && !this.worker) this.publish(); }
  // the machine's: is this one of its halts to stop at instead?
  catching(m, what) { return !this.passing && this.catches.has(what); }
  // ... it is: the stop at m's next look, and what it held back (a
  // function that does it, returning a STOP code) at its next run
  caught(m, what, addr, after) {
    this.pend.push({ type: 'catch', what, m, addr: addr | 0, after: after || null });
    this.wst[0] = 1;
  }

  // The everything off: what a client set, when it goes
  clearAll() {
    for (const id of [...this.bps.keys()]) this.removeBreak(id);
    for (const id of [...this.wps.keys()]) this.removeWatch(id);
    this.catches = new Set(); this.ringOn = false;
    if (this.sh && !this.worker) this.publish();
  }

  // CPU 0's breakpoints and watchpoints into the shared table, each
  // keeping its slot's counts if it had one; and the catches and the ring
  publish() {
    const sh = this.sh;
    const keep = new Map();
    for (const b of [...this.bps.values(), ...this.wps.values()]) if (b.slot >= 0) {
      keep.set(b.id, [Atomics.load(sh, bpWord(b.slot, DE.HITS)), Atomics.load(sh, bpWord(b.slot, DE.IGNORE))]);
    }
    Atomics.add(sh, DH.GEN, 1);                      // odd: being written
    let n = 0;
    const put = (b, flags, mode, bpMin) => {
      const c = b.cond, k = keep.get(b.id), w = f => bpWord(n, f);
      sh[w(DE.ID)] = b.id; sh[w(DE.ADDR)] = b.addr;
      sh[w(DE.FLAGS)] = flags | (c.cpu !== undefined ? F.CPU : 0) | (c.task !== undefined ? F.TASK : 0) | (b.log === true ? F.LOG : 0);
      sh[w(DE.CPU)] = c.cpu | 0; sh[w(DE.MODE)] = mode | 0; sh[w(DE.BPMIN)] = bpMin | 0; sh[w(DE.TASK)] = c.task | 0;
      sh[w(DE.HITS)] = k ? k[0] : b.hits; sh[w(DE.IGNORE)] = k ? k[1] : b.ignore;
      b.slot = n++;
    };
    for (const b of this.bps.values()) {
      if (typeof b.log === 'function' || b.cond.test || n >= MAXBP) { b.slot = -1; continue; }
      const c = b.cond;
      put(b, (b.space === 'u' ? F.USER : 0) | (c.mode !== undefined ? F.MODE : 0) | (c.bpMin !== undefined ? F.BPMIN : 0) | (b.temp ? F.TEMP : 0),
          c.mode, c.bpMin);
    }
    for (const w of this.wps.values()) {
      if (typeof w.log === 'function' || n >= MAXBP) { w.slot = -1; continue; }
      put(w, F.WATCH, w.acc, w.len);
    }
    sh[DH.NBP] = n;
    if (this.taskAt) { sh[DH.TCUR] = this.taskAt.cur; sh[DH.TOFF] = this.taskAt.off; sh[DH.HAST] = 1; }
    let mask = 0;
    CATCHES.forEach((c, i) => { if (this.catches.has(c)) mask |= 1 << i; });
    sh[DH.CATCH] = mask; sh[DH.RING] = this.ringOn ? 1 : 0;
    Atomics.add(sh, DH.GEN, 1);                      // even: done
  }
  setTaskAt(cur, off) {
    this.taskAt = { cur, off };
    if (this.sh && !this.worker) this.publish();
  }

  // A worker's: its breakpoints and watchpoints rebuilt from the shared
  // table, if CPU 0 has changed it since. False if it was being written:
  // again later.
  sync() {
    const sh = this.sh, g = Atomics.load(sh, DH.GEN);
    if (g === this.seenGen) return true;
    if (g & 1) return false;
    const bps = [], wps = [];
    for (let i = 0, n = sh[DH.NBP]; i < n; i++) {
      const w = f => sh[bpWord(i, f)], fl = w(DE.FLAGS), cond = {};
      if (fl & F.CPU) cond.cpu = w(DE.CPU);
      if (fl & F.TASK) cond.task = w(DE.TASK);
      if (fl & F.WATCH) { wps.push({ id: w(DE.ID), addr: w(DE.ADDR), len: w(DE.BPMIN), acc: w(DE.MODE), cond, log: fl & F.LOG ? true : null, slot: i }); continue; }
      if (fl & F.MODE) cond.mode = w(DE.MODE);
      if (fl & F.BPMIN) cond.bpMin = w(DE.BPMIN);
      bps.push({ id: w(DE.ID), addr: w(DE.ADDR), space: fl & F.USER ? 'u' : 'k', cond, temp: !!(fl & F.TEMP), log: fl & F.LOG ? true : null, slot: i });
    }
    const taskAt = sh[DH.HAST] ? { cur: sh[DH.TCUR], off: sh[DH.TOFF] } : null;
    const mask = sh[DH.CATCH], ring = sh[DH.RING];
    if (Atomics.load(sh, DH.GEN) !== g) return false;
    for (const id of [...this.bps.keys()]) this.removeBreak(id);
    for (const b of bps) { const slot = b.slot; this.addBreak(b); this.bps.get(b.id).slot = slot; }
    this.wps.clear();
    for (const w of wps) { const slot = w.slot; this.wps.set(w.id, { ...w, ignore: 0, hits: 0 }); this.wps.get(w.id).slot = slot; }
    this.wmark();
    this.catches = new Set(CATCHES.filter((_, i) => (mask >> i) & 1));
    this.ringOn = ring !== 0;
    if (this.active) this.pages();
    this.taskAt = taskAt;
    this.seenGen = g;
    return true;
  }

  // a hit counted; false while the breakpoint's ignore count lasts
  take(b) {
    const sh = this.sh;
    if (b.slot < 0 || sh === null) {
      b.hits++;
      if (b.ignore > 0) { b.ignore--; return false; }
      return true;
    }
    Atomics.add(sh, bpWord(b.slot, DE.HITS), 1);
    const w = bpWord(b.slot, DE.IGNORE);
    for (;;) {
      const n = Atomics.load(sh, w);
      if (n <= 0) return true;
      if (Atomics.compareExchange(sh, w, n, n - 1) === n) return false;
    }
  }

  // The loops' look, on a page with a breakpoint or with an access or a
  // catch due (wst): true to stop before pc. The loop's registers come as
  // arguments: the machine's own fields are as of the last time the loop
  // wrote them back. ipc: where the last instruction began.
  atK(m, pc, sp, bp, a, cycle, ipc) { return this.at(this.byAddrK, m, pc, sp, bp, a, cycle, ipc); }
  atU(m, pc, sp, bp, a, cycle, ipc) { return this.at(this.byAddrU, m, pc, sp, bp, a, cycle, ipc); }
  at(map, m, pc, sp, bp, a, cycle, ipc) {
    if (this.wst[0] !== 0 && this.fire(m, pc, sp, bp, a, cycle, ipc)) return true;
    if (this.skip.size !== 0 && this.skip.get(m) === pc) { this.skip.delete(m); return false; }
    const list = map.get(pc);
    if (list === undefined) return false;
    for (const b of list) {
      if (!this.matches(b, m, sp, bp, a)) continue;
      if (!this.take(b)) continue;
      const info = { reason: 'bp', cpu: m.cpuId | 0, pc, sp, bp, a, cycle, mode: m.mode, id: b.id };
      if (b.log) { info.task = this.taskId(m); this.logHit(info, m, b.log, bp); continue; }
      this.stopped = info;
      this.skip.set(m, pc);
      // on threads, CPU 0 takes a temporary one out once all have parked
      // (allStop): the others may be meeting it meanwhile
      if (b.temp && (this.sh === null || this.worker)) this.removeBreak(b.id);
      return true;
    }
    return false;
  }
  matches(b, m, sp, bp, a) {
    const c = b.cond;
    if (c.cpu !== undefined && (m.cpuId | 0) !== c.cpu) return false;
    if (c.mode !== undefined && m.mode !== c.mode) return false;
    if (c.bpMin !== undefined && (bp >>> 0) < (c.bpMin >>> 0)) return false;
    if (c.task !== undefined && this.taskId(m) !== c.task) return false;
    if (c.test && !c.test(m, { sp, bp, a })) return false;
    return true;
  }
  // The accesses and catches noted since the last look: true to stop. A
  // tracepoint's are logged. The writer's pc is the instruction before
  // this look on its own CPU, or where that CPU's loop left off (a
  // device's write, or another CPU's on the round robin).
  fire(m, pc, sp, bp, a, cycle, ipc) {
    this.wst[0] = 0;
    const list = this.pend;
    this.pend = [];
    let stop = false;
    for (const p of list) {
      const x = p.m, here = x === m;
      const info = { reason: p.type, cpu: x.cpuId | 0, pc: here ? pc : x.pc, sp: here ? sp : x.sp, bp: here ? bp : x.bp,
                     a: here ? a : x.a, cycle: here ? cycle : x.cycle, mode: x.mode | 0, task: this.taskId(x),
                     wpc: here ? ipc : x.ring ? x.ring[130] : x.pc, id: 0 };
      if (p.type === 'watch') {
        Object.assign(info, { id: p.w.id, addr: p.w.addr, len: p.w.len, acc: p.acc, old: p.old, now: this.wval(p.w), how: p.how, howArg: p.howArg });
        if (p.w.log) { this.logHit(info, x, p.w.log, info.bp); continue; }
      } else info.catch = p.what, info.addr = p.addr;
      if (p.after) this.after.push({ m: x, fn: p.after });
      if (!stop) { this.stopped = info; stop = true; }
    }
    return stop;
  }

  // ---- tracepoints' log ------------------------------------------
  // a hit that logs: with a short backtrace (the return addresses of up
  // to NBT frames), to log(info, m) or the debugger's log; a worker's go
  // to CPU 0's through the shared log
  logHit(info, m, log, bp) {
    info.bt = this.bt(m, bp);
    if (typeof log === 'function') { log(info, m); return; }
    if (this.worker) { this.logShare(info); return; }
    if (this.onLog) this.onLog(info); else this.logs.push(info);
  }
  bt(m, bp) {
    const out = [];
    for (let k = 0; k < NBT && bp; k++) {
      const ret = this.vword(m, bp + 4), nbp = this.vword(m, bp);
      if (ret === null) break;
      out.push(ret);
      if (nbp === null || (nbp >>> 0) <= (bp >>> 0)) break;
      bp = nbp;
    }
    return out;
  }
  // a word at va as CPU m sees it now: through its page tables in user
  // mode; null where nothing is
  vword(m, va) {
    if (m.mode && m.mmu !== null && m.mmu.on) {
      const pte = pteOf(m.i32, m.u8.length, m.mmu.ptbr, va >>> 0);
      if (!(pte & 1)) return null;
      const pa = (pte & -4096) + (va & 4095);
      return pa + 4 <= m.u8.length && (pa & 3) === 0 ? m.i32[pa >> 2] | 0 : null;
    }
    return (va & 3) === 0 && va >= 0 && va + 4 <= m.u8.length ? this.kword(m, va) : null;
  }
  logShare(info) {
    const sh = this.sh;
    for (;;) {
      const w = Atomics.load(sh, DH.LOGW);
      if (w - Atomics.load(sh, DH.LOGR) >= NLOG) { Atomics.add(sh, DH.LOST, 1); return; }
      if (Atomics.compareExchange(sh, DH.LOGW, w, w + 1) !== w) continue;
      const put = (f, v) => { sh[logWord(w, f)] = v | 0; };
      put(DL.ID, info.id); put(DL.CPU, info.cpu); put(DL.TASK, info.task);
      put(DL.CYLO, info.cycle % 4294967296); put(DL.CYHI, Math.floor(info.cycle / 4294967296));
      put(DL.PC, info.pc); put(DL.WPC, info.wpc); put(DL.ADDR, info.addr); put(DL.LEN, info.len); put(DL.ACC, info.acc);
      put(DL.OLD0, info.old ? lo32(info.old) : 0); put(DL.OLD1, info.old ? hi32(info.old) : 0);
      put(DL.NEW0, info.now ? lo32(info.now) : 0); put(DL.NEW1, info.now ? hi32(info.now) : 0);
      put(DL.HOW, info.how); put(DL.HOWARG, info.howArg);
      for (let i = 0; i < NBT; i++) put(DL.BT + i, i < info.bt.length ? info.bt[i] : 0);
      Atomics.store(sh, logWord(w, DL.READY), w + 1);
      return;
    }
  }
  // CPU 0's, on threads: the workers' hits into its own log
  drain() {
    const sh = this.sh;
    let r = sh[DH.LOGR];
    const w = Atomics.load(sh, DH.LOGW);
    for (; r !== w; r++) {
      if (Atomics.load(sh, logWord(r, DL.READY)) !== r + 1) break;
      const g = f => sh[logWord(r, f)];
      const n = Math.min(8, g(DL.LEN));
      const info = { reason: g(DL.ADDR) || g(DL.LEN) ? 'watch' : 'bp', id: g(DL.ID), cpu: g(DL.CPU), task: g(DL.TASK),
                     cycle: (g(DL.CYLO) >>> 0) + g(DL.CYHI) * 4294967296, pc: g(DL.PC), wpc: g(DL.WPC), addr: g(DL.ADDR),
                     len: g(DL.LEN), acc: g(DL.ACC), old: bytesOf(g(DL.OLD0), g(DL.OLD1), n), now: bytesOf(g(DL.NEW0), g(DL.NEW1), n),
                     how: g(DL.HOW), howArg: g(DL.HOWARG), bt: [] };
      for (let i = 0; i < NBT; i++) if (g(DL.BT + i)) info.bt.push(g(DL.BT + i));
      if (this.onLog) this.onLog(info); else this.logs.push(info);
    }
    Atomics.store(sh, DH.LOGR, r);
    this.lost = sh[DH.LOST];
  }

  // ---- running ---------------------------------------------------
  // Machine.run's, attached: the loops with looks while anything is set,
  // the machine's own otherwise. What a catch held back first.
  run(m, max) {
    if (this.after.length !== 0) { const s = this.runAfter(m); if (s !== STOP.BUDGET) return s; }
    if (this.sh !== null && !this.worker && this.sh[DH.LOGW] !== this.sh[DH.LOGR]) this.drain();
    const mmu = m.mmu !== null && m.mmu.on;
    if (!this.active) return mmu ? m.mmu.run(max) : m.runPlain(max);
    if (!this.loops) return this.slowRun(m, max);
    return mmu ? mmuRunDbg.call(m.mmu, max) : runPlainDbg.call(m, max);
  }
  runAfter(m) {
    let s = STOP.BUDGET;
    this.after = this.after.filter(x => {
      if (x.m !== m) return true;
      this.passing = true;
      try { const r = x.fn(); if (r !== undefined && r !== STOP.BUDGET) s = r; } finally { this.passing = false; }
      return false;
    });
    if (m.dev.halted) s = STOP.HALT;
    return s;
  }

  // Without the loops' copies: an instruction at a time, the look here
  // (and no ring)
  slowRun(m, max) {
    const end = m.cycle + max, mmu = () => m.mmu !== null && m.mmu.on;
    let ipc = m.pc;
    while (m.cycle < end) {
      const pc = m.pc, user = mmu() && m.mode;
      if (((user ? this.bpageU : this.bpageK)[pc >>> 12] !== 0 || this.wst[0] !== 0) &&
          (user ? this.atU : this.atK).call(this, m, pc, m.sp, m.bp, m.a, m.cycle, ipc)) return STOP.DEBUG;
      ipc = pc;
      const s = mmu() ? m.mmu.run(1) : m.runPlain(1);
      if (s !== STOP.BUDGET) return s;
    }
    return STOP.BUDGET;
  }

  // ---- C4IX's tasks ----------------------------------------------
  // a word as CPU m sees it in kernel mode: its own CPU-local window, else memory
  kword(m, addr) {
    if (m.smp && addr >= LOCAL_BASE && addr < LOCAL_END) return m.local[(addr - LOCAL_BASE) >> 2] | 0;
    return addr >= 0 && addr + 4 <= m.u8.length ? m.i32[addr >> 2] | 0 : 0;
  }
  // the id of the task CPU m runs, -1 if none is known
  taskId(m) {
    if (!this.taskAt || m.remote) return -1;
    const t = this.kword(m, this.taskAt.cur);
    return t ? this.kword(m, t + this.taskAt.off) : -1;
  }

  // Before the machine runs again after a stop: every CPU runs its first
  // instruction without a look, so none stops again where it stands. On
  // threads the others' own Debugs do that for theirs as they go.
  resume() {
    this.skip.clear();
    for (const m of this.machines) if (!m.remote) this.skip.set(m, m.pc);
    this.stopped = null;
    if (this.par) this.par.dbgGo();
  }

  // A stop, before the debugger says so: every CPU stopped with it. On
  // threads, CPU 0 asks the others to park, and waits until they have; the
  // stop is CPU 0's own, or the first other CPU's to stop. The CPUs that
  // did not park in time, if any (the debugger cannot step them).
  allStop() {
    if (!this.par) return [];
    const late = this.par.dbgStopAll();
    const sh = this.sh, k = sh[DH.FIRST];
    if (!this.stopped && k > 0) this.stopped = getStop(sh, k);
    const b = this.stopped && this.stopped.reason === 'bp' && this.bps.get(this.stopped.id);
    if (b && b.temp) this.removeBreak(b.id);
    if (sh[DH.LOGW] !== sh[DH.LOGR]) this.drain();
    return late;
  }

  // One instruction on CPU m, the others still. Returns the STOP code
  // (BUDGET when it ran; a trap or IRQ due at this boundary runs its
  // handler's first instruction instead, as a CPU would). A CPU that
  // parks (CWAI) or sleeps (USLP) in it is woken at once: CWAI's caller
  // looks again, and a sleep ends early, as an IPI ends one. A watched
  // access or a catch in it is the stop it reports (stopped).
  step(m) {
    this.stopped = null;
    if (m.remote) {
      const s = this.par.dbgStep(m.cpuId);
      if (s === STOP.DEBUG) this.stopped = getStop(this.sh, m.cpuId);
      return s;
    }
    if (m.cpuState !== undefined && m.cpuState !== 'run') throw new Error('that CPU is not running (halted, off or parked)');
    const dev = m.dev, keep = dev.machine;
    this.skip.set(m, m.pc);
    dev.machine = m;
    let s;
    try {
      s = this.run(m, 1);
      // the access's look is the next instruction's: made here, where
      // the step ends
      if (s === STOP.BUDGET && this.wst[0] !== 0 && this.fire(m, m.pc, m.sp, m.bp, m.a, m.cycle, m.ring ? m.ring[130] : m.pc)) s = STOP.DEBUG;
    } finally { dev.machine = keep; }
    this.skip.delete(m);
    if (m.smp && m.smp.machines && s === STOP.SLEEP) { dev.sleepMs -= dev.napMs; dev.napMs = 0; }
    if (this.par && s === STOP.PARK) this.par.unpark0();
    return s;
  }

  // ---- registers and memory --------------------------------------
  regs(m) {
    if (m.remote) return m.regs();
    const r = { pc: m.pc, sp: m.sp, bp: m.bp, a: m.a, cycle: m.cycle, mode: m.mode | 0,
                cpu: m.cpuId | 0, trapHandler: m.trapHandler | 0, cycleInterval: m.cycleInterval | 0,
                ptbr: m.mmu !== null && m.mmu.on ? m.mmu.ptbr | 0 : 0, udir: m.udir | 0, task: this.taskId(m) };
    return r;
  }
  setReg(m, name, v) {
    if (!['pc', 'sp', 'bp', 'a', 'mode'].includes(name)) throw new Error(`dbg: no register ${name} to set`);
    if (m.remote) { this.par.dbgSetReg(m.cpuId, name, v | 0); return; }
    m[name] = v | 0;
    if (name === 'pc') this.skip.delete(m);
  }
  // each CPU's state, for qC4.Cpus: run, wait (CWAI), sleep (USLP), halt, off
  cpuStates() {
    return this.machines.map(m => m.remote ? m.state() : m.cpuState || 'run');
  }
  // CPU m's ring, newest first: [{ from, to }]
  ring(m) {
    const r = m.ring;
    if (!r) return [];
    const out = [];
    for (let k = 0, i = r[128], n = Math.min(64, r[129]); k < n; k++) { i = (i - 2) & 127; out.push({ from: r[i], to: r[i + 1] }); }
    return out;
  }
  // physical memory, as a copy; past the arena's end reads 0
  read(addr, len) {
    const u8 = this.m0.u8, out = new Uint8Array(len);
    const a = addr >>> 0, end = Math.min(u8.length, a + len);
    if (a < end) out.set(u8.subarray(a, end));
    return out;
  }
  // memory through the page directory at dir, as user mode would read it:
  // a page that is not there (or swapped out) reads as null bytes
  vread(dir, addr, len) {
    const u8 = this.m0.u8, i32 = this.m0.i32, out = new Array(len).fill(null);
    for (let k = 0; k < len;) {
      const va = (addr + k) >>> 0, n = Math.min(len - k, 4096 - (va & 4095));
      const pte = pteOf(i32, u8.length, dir, va);
      if (pte & 1) {
        const pa = (pte & -4096) + (va & 4095);
        for (let j = 0; j < n; j++) if (pa + j < u8.length) out[k + j] = u8[pa + j];
      }
      k += n;
    }
    return out;
  }
  // the physical address of va through dir, -1 if it is not there
  vphys(dir, va) {
    const pte = pteOf(this.m0.i32, this.m0.u8.length, dir, va >>> 0);
    return pte & 1 ? (pte & -4096) + (va & 4095) : -1;
  }
  write(addr, bytes) {
    const u8 = this.m0.u8, a = addr >>> 0;
    if (a + bytes.length > u8.length) throw new Error('dbg: write past the end of memory');
    u8.set(bytes, a);
  }
}
