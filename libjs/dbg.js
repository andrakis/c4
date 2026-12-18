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
// physical addresses: these are `k` breakpoints. User mode's virtual
// ones come with the MMU's loops (D3).

import { STOP } from './c4m.js';
import { runPlainDbg } from './dbg-loops.js';

const PAGES = 1 << 20;          // a byte for each 4 KB page of 32-bit addresses

export class Debug {
  constructor() {
    this.bpageK = new Uint8Array(PAGES);   // 1 on a page with a k breakpoint
    this.bps = new Map();                  // id -> breakpoint
    this.byAddrK = new Map();              // address -> [breakpoint]
    this.nextId = 1;
    this.skip = new Map();                 // machine -> the pc it runs once without a look
    this.stopped = null;                   // why the last stop: { reason, cpu, pc, bp, cycle }
    this.machines = [];
    this.loops = runPlainDbg !== null;     // false: the page forbids making code
  }

  // ---- attaching -------------------------------------------------
  attach(m) {
    this.m0 = m;
    this.machines = m.smp ? m.smp.machines : [m];
    for (const x of this.machines) x.dbg = this;
    return this;
  }
  detach() {
    for (const x of this.machines) x.dbg = null;
    this.machines = [];
  }
  get active() { return this.bps.size > 0; }

  // ---- breakpoints -----------------------------------------------
  // b: { addr, cond: { cpu, mode, bpMin, test(m, regs) }, ignore, temp, log(info) }
  // A log breakpoint (a tracepoint) calls log and goes on; ignore skips
  // that many hits first; temp is removed at its first stop.
  addBreak(b) {
    const addr = b.addr | 0;
    const bp = { id: this.nextId++, addr, cond: b.cond || {}, ignore: b.ignore | 0, temp: !!b.temp,
                 log: b.log || null, hits: 0 };
    this.bps.set(bp.id, bp);
    const list = this.byAddrK.get(addr);
    if (list) list.push(bp); else this.byAddrK.set(addr, [bp]);
    this.bpageK[addr >>> 12] = 1;
    return bp.id;
  }
  removeBreak(id) {
    const bp = this.bps.get(id);
    if (!bp) return false;
    this.bps.delete(id);
    const list = this.byAddrK.get(bp.addr).filter(x => x !== bp);
    if (list.length) this.byAddrK.set(bp.addr, list); else this.byAddrK.delete(bp.addr);
    const page = bp.addr >>> 12;
    let any = 0;
    for (const a of this.byAddrK.keys()) if (a >>> 12 === page) { any = 1; break; }
    this.bpageK[page] = any;
    return true;
  }
  breakpoints() { return [...this.bps.values()]; }

  // The loops' look, on a page with a breakpoint: true to stop before pc.
  // The loop's registers come as arguments: the machine's own fields are
  // as of the last time the loop wrote them back.
  atK(m, pc, sp, bp, a, cycle) {
    if (this.skip.size !== 0 && this.skip.get(m) === pc) { this.skip.delete(m); return false; }
    const list = this.byAddrK.get(pc);
    if (list === undefined) return false;
    for (const b of list) {
      if (!this.matches(b, m, sp, bp, a)) continue;
      b.hits++;
      if (b.ignore > 0) { b.ignore--; continue; }
      const info = { reason: 'bp', cpu: m.cpuId | 0, pc, sp, bp, a, cycle, mode: m.mode, id: b.id };
      if (b.log) { b.log(info, m); continue; }
      this.stopped = info;
      this.skip.set(m, pc);
      if (b.temp) this.removeBreak(b.id);
      return true;
    }
    return false;
  }
  matches(b, m, sp, bp, a) {
    const c = b.cond;
    if (c.cpu !== undefined && (m.cpuId | 0) !== c.cpu) return false;
    if (c.mode !== undefined && m.mode !== c.mode) return false;
    if (c.bpMin !== undefined && (bp >>> 0) < (c.bpMin >>> 0)) return false;
    if (c.test && !c.test(m, { sp, bp, a })) return false;
    return true;
  }

  // ---- running ---------------------------------------------------
  // Machine.run's, attached: the loops with looks while a breakpoint is
  // set, the machine's own otherwise
  run(m, max) {
    if (!this.active) return m.mmu !== null && m.mmu.on ? m.mmu.run(max) : m.runPlain(max);
    // the MMU's loops' copies are D3's; until then it runs as it would
    if (m.mmu !== null && m.mmu.on) return m.mmu.run(max);
    return this.loops ? runPlainDbg.call(m, max) : this.slowRun(m, max);
  }

  // Without the loops' copies: an instruction at a time, the look here
  slowRun(m, max) {
    const end = m.cycle + max;
    while (m.cycle < end) {
      const pc = m.pc;
      if (this.bpageK[pc >>> 12] !== 0 && this.atK(m, pc, m.sp, m.bp, m.a, m.cycle)) return STOP.DEBUG;
      const s = m.runPlain(1);
      if (s !== STOP.BUDGET) return s;
    }
    return STOP.BUDGET;
  }

  // Before the machine runs again after a stop: every CPU runs its first
  // instruction without a look, so none stops again where it stands
  resume() {
    this.skip.clear();
    for (const m of this.machines) this.skip.set(m, m.pc);
    this.stopped = null;
  }

  // One instruction on CPU m, the others still. Returns the STOP code
  // (BUDGET when it ran; a trap or IRQ due at this boundary runs its
  // handler's first instruction instead, as a CPU would).
  step(m) {
    this.skip.set(m, m.pc);
    this.stopped = null;
    const s = this.run(m, 1);
    this.skip.delete(m);
    return s;
  }

  // ---- registers and memory --------------------------------------
  regs(m) {
    const r = { pc: m.pc, sp: m.sp, bp: m.bp, a: m.a, cycle: m.cycle, mode: m.mode | 0,
                cpu: m.cpuId | 0, trapHandler: m.trapHandler | 0, cycleInterval: m.cycleInterval | 0 };
    return r;
  }
  setReg(m, name, v) {
    if (!['pc', 'sp', 'bp', 'a', 'mode'].includes(name)) throw new Error(`dbg: no register ${name} to set`);
    m[name] = v | 0;
    if (name === 'pc') this.skip.delete(m);
  }
  // physical memory, as a copy; past the arena's end reads 0
  read(addr, len) {
    const u8 = this.m0.u8, out = new Uint8Array(len);
    const a = addr >>> 0, end = Math.min(u8.length, a + len);
    if (a < end) out.set(u8.subarray(a, end));
    return out;
  }
  write(addr, bytes) {
    const u8 = this.m0.u8, a = addr >>> 0;
    if (a + bytes.length > u8.length) throw new Error('dbg: write past the end of memory');
    u8.set(bytes, a);
  }
}
