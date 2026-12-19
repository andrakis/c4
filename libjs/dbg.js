// dbg.js - the debugger's server side in libjs: breakpoints, stepping,
// registers and memory, for a machine and its CPUs
// (~/gate/plans/plan-debugger.md; src/c4pc/dbg.c is its copy in C).
//
// It knows no source: which file and line an address is, frames by name,
// C4IX's tasks, are the client's (dbg-client.mjs), which asks through the
// wire (section 5). Here is what the machine has to do itself.
//
// Attached, it takes over Machine.run (c4m.js). With no breakpoint set it
// runs the machine's own loops, untouched; with one, their copies from
// dbg-loops.js, which look at each instruction's address first. A stop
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
import { DH, DC, DE, F, MAXBP, bpWord, cpuWord } from './dbg-share.js';

const PAGES = 1 << 20;          // a byte for each 4 KB page of 32-bit addresses

export class Debug {
  constructor() {
    this.bpageK = null;                    // 1 on a page with a k breakpoint (made with the first)
    this.bpageU = null;                    // ... with a u one
    this.bps = new Map();                  // id -> breakpoint
    this.byAddrK = new Map();              // address -> [breakpoint]
    this.byAddrU = new Map();
    this.taskAt = null;                    // { cur, off }: where the running task's id is (qC4.TaskAt)
    this.nextId = 1;
    this.skip = new Map();                 // machine -> the pc it runs once without a look
    this.stopped = null;                   // why the last stop: { reason, cpu, pc, bp, cycle }
    this.machines = [];
    this.loops = runPlainDbg !== null;     // false: the page forbids making code
    this.sh = null;                        // dbg-share.js's words, on par.js's threads
    this.par = null;                       // ... and CPU 0's ParHost there
    this.worker = false;                   // a worker's Debug, its table CPU 0's (sync)
    this.seenGen = 0;
  }

  // ---- attaching -------------------------------------------------
  attach(m) {
    this.m0 = m;
    const s = m.smp;
    if (s && s.machines) this.machines = s.machines;                      // smp.js
    else if (s && s.dbgCpus) { this.par = s; this.sh = s.dsh; this.machines = s.dbgCpus(); }   // par.js, CPU 0
    else this.machines = [m];
    for (const x of this.machines) if (!x.remote) x.dbg = this;
    return this;
  }
  // a worker's (ap.js): its one CPU, the breakpoints from sh
  attachWorker(m, sh) {
    this.m0 = m; this.machines = [m]; this.sh = sh; this.worker = true;
    m.dbg = this;
    this.sync();
    return this;
  }
  detach() {
    for (const x of this.machines) if (!x.remote) x.dbg = null;
    this.machines = [];
  }
  get active() { return this.bps.size > 0; }
  pages() {
    if (this.bpageK === null) { this.bpageK = new Uint8Array(PAGES); this.bpageU = new Uint8Array(PAGES); }
  }

  // ---- breakpoints -----------------------------------------------
  // b: { addr, space: 'k' | 'u', cond: { cpu, mode, bpMin, task, test(m, regs) }, ignore, temp, log(info) }
  // A log breakpoint (a tracepoint) calls log and goes on; ignore skips
  // that many hits first; temp is removed at its first stop. On threads,
  // a breakpoint with a test or a log is CPU 0's alone: neither crosses
  // to another thread.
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

  // CPU 0's breakpoints into the shared table, each keeping its slot's
  // counts if it had one
  publish() {
    const sh = this.sh;
    const keep = new Map();
    for (const b of this.bps.values()) if (b.slot >= 0) {
      keep.set(b.id, [Atomics.load(sh, bpWord(b.slot, DE.HITS)), Atomics.load(sh, bpWord(b.slot, DE.IGNORE))]);
    }
    Atomics.add(sh, DH.GEN, 1);                      // odd: being written
    let n = 0;
    for (const b of this.bps.values()) {
      if (b.log || b.cond.test || n >= MAXBP) { b.slot = -1; continue; }
      const c = b.cond, k = keep.get(b.id), w = f => bpWord(n, f);
      sh[w(DE.ID)] = b.id; sh[w(DE.ADDR)] = b.addr;
      sh[w(DE.FLAGS)] = (b.space === 'u' ? F.USER : 0) | (c.cpu !== undefined ? F.CPU : 0) | (c.mode !== undefined ? F.MODE : 0) |
                        (c.bpMin !== undefined ? F.BPMIN : 0) | (c.task !== undefined ? F.TASK : 0) | (b.temp ? F.TEMP : 0);
      sh[w(DE.CPU)] = c.cpu | 0; sh[w(DE.MODE)] = c.mode | 0; sh[w(DE.BPMIN)] = c.bpMin | 0; sh[w(DE.TASK)] = c.task | 0;
      sh[w(DE.HITS)] = k ? k[0] : b.hits; sh[w(DE.IGNORE)] = k ? k[1] : b.ignore;
      b.slot = n++;
    }
    sh[DH.NBP] = n;
    if (this.taskAt) { sh[DH.TCUR] = this.taskAt.cur; sh[DH.TOFF] = this.taskAt.off; sh[DH.HAST] = 1; }
    Atomics.add(sh, DH.GEN, 1);                      // even: done
  }
  setTaskAt(cur, off) {
    this.taskAt = { cur, off };
    if (this.sh && !this.worker) this.publish();
  }

  // A worker's: its breakpoints rebuilt from the shared table, if CPU 0
  // has changed it since. False if it was being written: again later.
  sync() {
    const sh = this.sh, g = Atomics.load(sh, DH.GEN);
    if (g === this.seenGen) return true;
    if (g & 1) return false;
    const bps = [];
    for (let i = 0, n = sh[DH.NBP]; i < n; i++) {
      const w = f => sh[bpWord(i, f)], fl = w(DE.FLAGS), cond = {};
      if (fl & F.CPU) cond.cpu = w(DE.CPU);
      if (fl & F.MODE) cond.mode = w(DE.MODE);
      if (fl & F.BPMIN) cond.bpMin = w(DE.BPMIN);
      if (fl & F.TASK) cond.task = w(DE.TASK);
      bps.push({ id: w(DE.ID), addr: w(DE.ADDR), space: fl & F.USER ? 'u' : 'k', cond, temp: !!(fl & F.TEMP), slot: i });
    }
    const taskAt = sh[DH.HAST] ? { cur: sh[DH.TCUR], off: sh[DH.TOFF] } : null;
    if (Atomics.load(sh, DH.GEN) !== g) return false;
    for (const id of [...this.bps.keys()]) this.removeBreak(id);
    for (const b of bps) { const slot = b.slot; this.addBreak(b); this.bps.get(b.id).slot = slot; }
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

  // The loops' look, on a page with a breakpoint: true to stop before pc.
  // The loop's registers come as arguments: the machine's own fields are
  // as of the last time the loop wrote them back.
  atK(m, pc, sp, bp, a, cycle) { return this.at(this.byAddrK, m, pc, sp, bp, a, cycle); }
  atU(m, pc, sp, bp, a, cycle) { return this.at(this.byAddrU, m, pc, sp, bp, a, cycle); }
  at(map, m, pc, sp, bp, a, cycle) {
    if (this.skip.size !== 0 && this.skip.get(m) === pc) { this.skip.delete(m); return false; }
    const list = map.get(pc);
    if (list === undefined) return false;
    for (const b of list) {
      if (!this.matches(b, m, sp, bp, a)) continue;
      if (!this.take(b)) continue;
      const info = { reason: 'bp', cpu: m.cpuId | 0, pc, sp, bp, a, cycle, mode: m.mode, id: b.id };
      if (b.log) { b.log(info, m); continue; }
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

  // ---- running ---------------------------------------------------
  // Machine.run's, attached: the loops with looks while a breakpoint is
  // set, the machine's own otherwise
  run(m, max) {
    const mmu = m.mmu !== null && m.mmu.on;
    if (!this.active) return mmu ? m.mmu.run(max) : m.runPlain(max);
    if (!this.loops) return this.slowRun(m, max);
    return mmu ? mmuRunDbg.call(m.mmu, max) : runPlainDbg.call(m, max);
  }

  // Without the loops' copies: an instruction at a time, the look here
  slowRun(m, max) {
    const end = m.cycle + max, mmu = () => m.mmu !== null && m.mmu.on;
    while (m.cycle < end) {
      const pc = m.pc, user = mmu() && m.mode;
      if ((user ? this.bpageU : this.bpageK)[pc >>> 12] !== 0 &&
          (user ? this.atU : this.atK).call(this, m, pc, m.sp, m.bp, m.a, m.cycle)) return STOP.DEBUG;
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
    if (!this.taskAt) return -1;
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
    if (!this.stopped && k > 0) {
      const c = f => sh[cpuWord(k, f)];
      this.stopped = { reason: 'bp', cpu: k, pc: c(DC.SPC), sp: c(DC.SSP), bp: c(DC.SBP), a: c(DC.SA), mode: c(DC.SMODE),
                       cycle: (c(DC.SCYLO) >>> 0) + c(DC.SCYHI) * 4294967296, id: c(DC.BPID) };
    }
    const b = this.stopped && this.bps.get(this.stopped.id);
    if (b && b.temp) this.removeBreak(b.id);
    return late;
  }

  // One instruction on CPU m, the others still. Returns the STOP code
  // (BUDGET when it ran; a trap or IRQ due at this boundary runs its
  // handler's first instruction instead, as a CPU would). A CPU that
  // parks (CWAI) or sleeps (USLP) in it is woken at once: CWAI's caller
  // looks again, and a sleep ends early, as an IPI ends one.
  step(m) {
    this.stopped = null;
    if (m.remote) return this.par.dbgStep(m.cpuId);
    if (m.cpuState !== undefined && m.cpuState !== 'run') throw new Error('that CPU is not running (halted, off or parked)');
    const dev = m.dev, keep = dev.machine;
    this.skip.set(m, m.pc);
    dev.machine = m;
    let s;
    try { s = this.run(m, 1); } finally { dev.machine = keep; }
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
  write(addr, bytes) {
    const u8 = this.m0.u8, a = addr >>> 0;
    if (a + bytes.length > u8.length) throw new Error('dbg: write past the end of memory');
    u8.set(bytes, a);
  }
}
