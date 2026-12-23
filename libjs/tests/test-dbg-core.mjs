// test-dbg-core.mjs - the debugger's core in libjs (dbg.js, dbg-loops.js;
// ~/gate/plans/plan-debugger.md D0): breakpoints, their conditions,
// stepping, and that a run under the debugger is the same run.
//
//   node libjs/tests/test-dbg-core.mjs FACT.c4r
//
// FACT.c4r is src/tests/factorial.c compiled for 32 bits (make test-dbg-core
// compiles it -g). C4IX is src/c4bb/images/c4ix32.c4r on its disk, without
// the MMU (the MMU's loops are D3's).
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { createMachine, boot } from '../boot.js';
import { STOP } from '../c4m.js';
import { Debug } from '../dbg.js';
import { loopCopy, runPlainDbg } from '../dbg-loops.js';

const ROOT = fileURLToPath(new URL('../../src/c4bb/images/', import.meta.url));
const FACT = process.argv[2];
if (!FACT) { console.error('usage: test-dbg-core.mjs FACT.c4r'); process.exit(2); }
const factBytes = new Uint8Array(readFileSync(FACT));

let fail = 0;
const check = (ok, what, extra = '') => {
  console.log(`test-dbg-core: ${what} ${ok ? 'OK' : 'FAILED'}${!ok && extra ? '\n  ' + extra : ''}`);
  if (!ok) fail = 1;
};
const text = out => Buffer.from(out).toString('latin1');
const sym = (vm, name) => { const s = vm.symbols.find(x => x.name === name); if (!s) throw new Error(`no symbol ${name}`); return s.addr; };
const regsOf = vm => ({ pc: vm.pc, sp: vm.sp, bp: vm.bp, a: vm.a, cycle: vm.cycle });
const same = (x, y) => JSON.stringify(x) === JSON.stringify(y);

function fact() {
  const out = [];
  const vm = createMachine({ arenaMb: 16, onByte: b => out.push(b), accel: false, mmu: false });
  boot(vm, factBytes, ['factorial']);
  return { vm, out };
}
// to the end, or a debugger's stop: the STOP code
function runOn(vm, slice = 100000, cap = 1e9) {
  for (let n = 0; n < cap; n += slice) {
    const s = vm.run(slice);
    if (s === STOP.DEBUG || s === STOP.HALT || vm.dev.halted) return s;
  }
  return STOP.BUDGET;
}

// ---- the loops' copies ----
check(runPlainDbg !== null, 'runPlain has its debug copy');
{
  let msg = '';
  try { loopCopy(function f(x) { return x + nowhere; }, 'f2', []); } catch (e) { msg = e.message; }
  check(/nowhere/.test(msg), 'a copy that names something not supplied is refused', msg);
  msg = '';
  try { loopCopy(function f(x) { return x; }, 'f3', [['no such text', '']]); } catch (e) { msg = e.message; }
  check(/needs updating/.test(msg), 'a copy whose anchor is gone is refused', msg);
}

// ---- factorial: the plain run, the reference ----
const ref = fact();
runOn(ref.vm);
const refOut = text(ref.out), refCycle = ref.vm.cycle;
check(/Factorial: 3628800\nFactorial: 3628800/.test(refOut), 'factorial runs', refOut);

// ---- a breakpoint at factorial_recursive_impl: ten calls, ten stops ----
function stopsAt(name, opts = {}, slow = false) {
  const f = fact(), d = new Debug().attach(f.vm);
  if (slow) d.loops = false;
  const id = d.addBreak({ addr: sym(f.vm, name), ...opts });
  const stops = [];
  for (;;) {
    const s = runOn(f.vm);
    if (s !== STOP.DEBUG) break;
    stops.push({ ...d.stopped, n: f.vm.i32[(f.vm.sp >> 2) + 2] });   // n: the first argument, pushed first, under acc and the return address
    d.resume();
  }
  return { f, d, id, stops };
}
{
  const { f, d, id, stops } = stopsAt('factorial_recursive_impl');
  check(stops.length === 10 && stops.every(s => s.reason === 'bp' && s.id === id && s.pc === sym(f.vm, 'factorial_recursive_impl')),
    'a breakpoint stops at each of the ten calls', JSON.stringify(stops.map(s => s.pc)));
  check(d.bps.get(id).hits === 10, 'it counts ten hits');
  check(text(f.out) === refOut && f.vm.cycle === refCycle, 'stopped ten times, the run is the plain run to the cycle',
    `${f.vm.cycle} against ${refCycle}`);
  const ns = stops.map(s => s.n).join(',');
  check(ns === '1,2,3,4,5,6,7,8,9,10' || ns === '10,9,8,7,6,5,4,3,2,1', 'each stop sees its argument on the stack', ns);
}
{
  const { stops } = stopsAt('factorial_recursive_impl', {}, true);
  check(stops.length === 10, 'without the loops\' copies (a page that forbids them) the same ten stops');
}
{
  const { stops } = stopsAt('factorial_recursive_impl', { ignore: 3 });
  check(stops.length === 7, 'ignore 3: seven stops', `${stops.length}`);
}
{
  const { d, stops } = stopsAt('factorial_recursive_impl', { temp: true });
  check(stops.length === 1 && d.bps.size === 0, 'a temporary breakpoint stops once and is gone');
}
{
  const { stops } = stopsAt('factorial_recursive_impl', { cond: { cpu: 1 } });
  check(stops.length === 0, 'a breakpoint for CPU 1 does not stop CPU 0');
}
{
  const logged = [];
  const { f, stops } = stopsAt('factorial_recursive_impl', { log: info => logged.push(info.cycle) });
  check(stops.length === 0 && logged.length === 10 && f.vm.cycle === refCycle, 'a tracepoint logs ten times, never stops, same cycles');
}
{
  // finish: from factorial_recursive's entry, a temporary breakpoint at the
  // return address, for this frame (the caller's bp or above)
  const f = fact(), d = new Debug().attach(f.vm);
  d.addBreak({ addr: sym(f.vm, 'factorial_recursive'), temp: true });
  check(runOn(f.vm) === STOP.DEBUG, 'stops at factorial_recursive');
  const ret = f.vm.i32[f.vm.sp >> 2], callerBp = f.vm.bp;
  d.addBreak({ addr: ret, temp: true, cond: { bpMin: callerBp } });
  d.resume();
  const s = runOn(f.vm);
  check(s === STOP.DEBUG && f.vm.pc === ret && f.vm.a === 3628800, 'finish: back in main with 10! in a',
    `stop ${s}, pc ${f.vm.pc} (want ${ret}), a ${f.vm.a}`);
  d.resume();
  runOn(f.vm);
  check(text(f.out) === refOut && f.vm.cycle === refCycle, 'and runs on to the same end');
}
{
  // every instruction a step: the same end, a cycle a step
  const f = fact(), d = new Debug().attach(f.vm);
  d.addBreak({ addr: 0x7ffff000 });        // set, never met: the loops' copies run
  let steps = 0, s = STOP.BUDGET;
  const t0 = f.vm.cycle;
  while (!f.vm.dev.halted && steps < 1e7) { s = d.step(f.vm); steps++; if (s === STOP.HALT) break; }
  check(text(f.out) === refOut && f.vm.cycle === refCycle, 'single-stepped to the end: the plain run, to the cycle',
    `${f.vm.cycle} against ${refCycle}, ${steps} steps`);
  check(steps >= f.vm.cycle - t0 - 2 && steps <= f.vm.cycle - t0 + 2, 'a step is an instruction', `${steps} steps, ${f.vm.cycle - t0} cycles`);
}
{
  // a step stands on a breakpoint: it runs the instruction there, once
  const f = fact(), d = new Debug().attach(f.vm);
  const at = sym(f.vm, 'factorial_recursive_impl');
  d.addBreak({ addr: at });
  runOn(f.vm);
  const before = f.vm.pc, c0 = f.vm.cycle;
  const s = d.step(f.vm);
  check(before === at && s === STOP.BUDGET && f.vm.pc !== at && f.vm.cycle === c0 + 1, 'a step from a breakpoint runs its instruction once',
    `pc ${before} -> ${f.vm.pc}, stop ${s}, cycles ${f.vm.cycle - c0}`);
}

// ---- C4IX, no MMU: the debugger does not change the run ----
class LazyDisk extends Map {
  constructor(idx) { super(); this.sizes = new Map(idx); }
  has(n) { return super.has(n) || this.sizes.has(n); }
  get(n) {
    if (super.has(n)) return super.get(n);
    if (!this.sizes.has(n)) return undefined;
    const b = new Uint8Array(readFileSync(join(ROOT, 'disk', n))); super.set(n, b); return b;
  }
}
const index = JSON.parse(readFileSync(join(ROOT, 'disk/index.json'), 'utf8'));
const kernel = new Uint8Array(readFileSync(join(ROOT, 'c4ix32.c4r')));
const CYCLES = Number(process.env.DBG_CYCLES || 40e6);
function c4ix(attach, mmu = false) {
  const out = [];
  const vm = createMachine({ arenaMb: 64, mhz: 100, mmu, wallNow: () => 1767225600000, wallRandom: () => 0.5,
    drives: [{ files: new LazyDisk(index), writable: false, sink: null }], onByte: b => out.push(b) });
  boot(vm, kernel, ['c4ix32.c4r']);
  const d = attach ? attach(vm) : null;
  const t0 = Date.now();
  while (vm.cycle < CYCLES && !vm.dev.halted) {
    const s = vm.run(Math.min(1e6, CYCLES - vm.cycle));
    if (s === STOP.DEBUG) { d.resume(); continue; }
    if (s === STOP.SLEEP) continue;
  }
  return { vm, out, ms: Date.now() - t0, d };
}
const plain = c4ix(null);
const pr = regsOf(plain.vm), pt = text(plain.out);
check(pt.length > 0, `C4IX ran ${CYCLES / 1e6}M cycles plainly (${plain.ms} ms), ${pt.length} bytes out`);
{
  const r = c4ix(vm => { const d = new Debug().attach(vm); d.addBreak({ addr: 0x7ffff000 }); return d; });
  check(same(regsOf(r.vm), pr) && text(r.out) === pt, `with a breakpoint never met: the same run (${r.ms} ms)`,
    `${JSON.stringify(regsOf(r.vm))} against ${JSON.stringify(pr)}`);
}
{
  // a hot kernel function, traced: logged often, the run the same
  let n = 0, name = '';
  const r = c4ix(vm => {
    const d = new Debug().attach(vm);
    const hot = ['klog_put', 'sched_trap'].map(x => vm.symbols.find(s => s.name === x)).find(Boolean);
    name = hot ? hot.name : '?';
    if (hot) d.addBreak({ addr: hot.addr, log: () => n++ });
    return d;
  });
  check(n > 0 && same(regsOf(r.vm), pr) && text(r.out) === pt, `${name} traced ${n} times: the same run (${r.ms} ms)`);
}
{
  // stopping at it, and going on, a hundred times: still the same run
  let stops = 0;
  const r = c4ix(vm => {
    const d = new Debug().attach(vm);
    const hot = ['klog_put', 'sched_trap'].map(x => vm.symbols.find(s => s.name === x)).find(Boolean);
    if (hot) d.addBreak({ addr: hot.addr, ignore: 0, cond: { test: () => ++stops <= 100 } });
    return d;
  });
  check(stops > 100 && same(regsOf(r.vm), pr) && text(r.out) === pt, 'stopped a hundred times on the way: the same run');
}

// ---- C4IX with the MMU: kernel mode's loop and user mode's, both copies ----
{
  const mp = c4ix(null, true);
  const mr = regsOf(mp.vm), mt = text(mp.out);
  check(mp.vm.mmu.on && mt.length > 0, `C4IX with the MMU ran ${CYCLES / 1e6}M cycles plainly (${mp.ms} ms)`);
  let k = 0, u = 0, upc = 0;
  const r = c4ix(vm => {
    const d = new Debug().attach(vm);
    const hot = vm.symbols.find(s => s.name === 'sys_dispatch');
    d.addBreak({ addr: hot.addr, log: () => k++ });                 // kernel mode, under the MMU
    d.addBreak({ addr: 0x7ffff000, space: 'u' });                   // user mode: its loops' copies run
    // every user-mode instruction's address looked at: a tracepoint on the
    // first one met, wherever it is
    d.addBreak({ addr: 0x12345678, space: 'u' });
    return d;
  }, true);
  check(k > 0 && same(regsOf(r.vm), mr) && text(r.out) === mt, `with breakpoints in both spaces, sys_dispatch traced ${k} times: the same run (${r.ms} ms)`,
    `${JSON.stringify(regsOf(r.vm))} against ${JSON.stringify(mr)}`);
}

// ---- D5: a watchpoint never hit, the catches and the ring: the same run ----
{
  const mp = c4ix(null, true);
  const mr = regsOf(mp.vm), mt = text(mp.out);
  let ring = 0, hits = -1;
  const r = c4ix(vm => {
    const d = new Debug().attach(vm);
    // a word at 48 MB, which the boot does not reach: watched for writes
    // and reads, its page kept out of the MMU's arrays, the slow paths looking
    d.addWatch({ addr: 0x3000000, len: 4, kind: 'a' });
    d.setCatches(['wild', 'guard', 'tlev', 'rom']);
    return d;
  }, true);
  ring = r.vm.ring ? r.vm.ring[129] : 0;
  hits = r.d.watches()[0].hits;
  check(ring === 64 && hits === 0 && same(regsOf(r.vm), mr) && text(r.out) === mt,
    `with the MMU, a watchpoint never hit (${hits}), the catches on and the ring kept (${ring}): the same run (${r.ms} ms)`,
    `${JSON.stringify(regsOf(r.vm))} against ${JSON.stringify(mr)}`);
}

console.log(fail ? 'test-dbg-core: FAILED' : 'test-dbg-core: all OK');
process.exit(fail);
