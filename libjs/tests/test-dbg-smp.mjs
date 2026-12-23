// test-dbg-smp.mjs - the debugger on several CPUs (~/gate/plans/
// plan-debugger.md D4, section 3.4): every CPU stops when one does, and a
// step runs one CPU while the others stay where they are.
//
//   node libjs/tests/test-dbg-smp.mjs
//
// 1. In libjs's round robin (smp.js), in process, C4IX with its MMU on 4
//    CPUs: a breakpoint at sched_pick stops it 20 times, every 36th call
//    (with no shell input, no task traps into sched_trap); at each, every
//    CPU is there, a step of the CPU that stopped leaves the others'
//    registers as they were, and the run, gone on with each time, is the
//    run with no debugger, to the cycle, on every CPU. So is a run with a
//    breakpoint it never meets.
// 2. The same through the wire (tools/c4dbg.mjs), on cli.js and on
//    c4pc-host, round robin: 20 stops, info threads at each, a stepi that
//    moves one CPU alone; the two transcripts the same.
// 3. On threads (--parallel, par.js and par.c): the same script, which
//    must not hang, every CPU listed at each stop, the stepi moving one.
import { spawn } from 'node:child_process';
import { readFileSync, writeFileSync, mkdirSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { createMachine, boot } from '../boot.js';
import { STOP } from '../c4m.js';
import { Debug } from '../dbg.js';

const TREE = fileURLToPath(new URL('../..', import.meta.url));
const IMG = 'src/c4bb/images/';
const ROOT = join(TREE, IMG);
const env = { ...process.env, C4_SLOT_HELD: process.env.C4_SLOT_HELD || String(process.pid) };
const HITS = 20, CPUS = 4;
let fail = 0;
const check = (name, ok, what, extra = '') => {
  console.log(`test-dbg-smp (${name}): ${what} ${ok ? 'OK' : 'FAILED'}${!ok && extra ? '\n' + extra : ''}`);
  if (!ok) fail = 1;
};
const text = out => Buffer.from(out).toString('latin1');
const regsOf = m => ({ pc: m.pc, sp: m.sp, bp: m.bp, a: m.a, mode: m.mode | 0, cycle: m.cycle });
const same = (x, y) => JSON.stringify(x) === JSON.stringify(y);

// ---- 1. the round robin, in process ----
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
const CYCLES = Number(process.env.DBG_CYCLES || 60e6);
// C4IX on CPUS CPUs for CYCLES of the machine's time; onStop(d, vm) at each stop
function c4ix(attach, onStop) {
  const out = [];
  const vm = createMachine({ arenaMb: 64, mhz: 100, mmu: true, cpus: CPUS, wallNow: () => 1767225600000, wallRandom: () => 0.5,
    drives: [{ files: new LazyDisk(index), writable: false, sink: null }], onByte: b => out.push(b) });
  boot(vm, kernel, ['c4ix32.c4r']);
  const d = attach ? attach(vm) : null;
  const t0 = Date.now();
  while (vm.smp.cycle < CYCLES && !vm.dev.halted) {
    const s = vm.run(Math.min(1e6, CYCLES - vm.smp.cycle));
    if (s === STOP.DEBUG) { onStop(d, vm); d.resume(); continue; }
  }
  return { vm, out, ms: Date.now() - t0, d, all: vm.smp.machines.map(regsOf).concat([{ machine: vm.smp.cycle }]) };
}
const sym = (vm, name) => { const s = vm.symbols.find(x => x.name === name); if (!s) throw new Error(`no symbol ${name}`); return s.addr; };

const plain = c4ix(null);
const pt = text(plain.out);
const started = plain.vm.smp.machines.filter(m => m.cpuState !== 'off').length;
check('rr', pt.length > 0 && started === CPUS, `C4IX on ${CPUS} CPUs ran ${CYCLES / 1e6}M cycles plainly (${plain.ms} ms), every CPU started`,
  `${started} started\n${pt.slice(-400)}`);
{
  let n = 0;
  const cpus = new Set();
  const r = c4ix(vm => { const d = new Debug().attach(vm); d.addBreak({ addr: sym(vm, 'sched_pick'), log: i => { n++; cpus.add(i.cpu); } }); return d; });
  check('rr', n >= HITS * 36 && cpus.size > 1, `sched_pick met ${n} times, on CPUs ${[...cpus].sort().join(',')}`);
  check('rr', same(r.all, plain.all) && text(r.out) === pt, 'traced: the same run, every CPU to the cycle');
}
{
  const stops = [];
  let isolated = 0, listed = 0;
  const r = c4ix(vm => { const d = new Debug().attach(vm); d.addBreak({ addr: sym(vm, 'sched_pick'), ignore: 35 }); return d; },
    (d, vm) => {
      const st = d.stopped, ms = vm.smp.machines;
      d.bps.get(st.id).ignore = 35;
      stops.push(st.cpu);
      if (d.cpuStates().length === CPUS && ms.every(m => d.regs(m).cpu === m.cpuId && typeof d.regs(m).mode === 'number')) listed++;
      const others = ms.filter(m => m.cpuId !== st.cpu).map(regsOf);
      const before = regsOf(ms[st.cpu]);
      d.step(ms[st.cpu]);
      const moved = ms[st.cpu].cycle === before.cycle + 1;
      if (moved && same(ms.filter(m => m.cpuId !== st.cpu).map(regsOf), others)) isolated++;
      if (stops.length >= HITS) d.removeBreak(st.id);
    });
  check('rr', stops.length === HITS && new Set(stops).size > 1, `${HITS} stops, by CPUs ${[...new Set(stops)].sort().join(',')}`, `${stops.length}`);
  check('rr', listed === stops.length, 'at each, every CPU is there with its registers and mode');
  check('rr', isolated === stops.length, 'at each, a step of the CPU that stopped moves it alone', `${isolated} of ${stops.length}`);
  check('rr', same(r.all, plain.all) && text(r.out) === pt, 'stopped and stepped 20 times: the same run, every CPU to the cycle (determinism)',
    `${JSON.stringify(r.all)}\nagainst\n${JSON.stringify(plain.all)}`);
}
{
  const r = c4ix(vm => { const d = new Debug().attach(vm); d.addBreak({ addr: 0x7ffff000 }); return d; });
  check('rr', same(r.all, plain.all) && text(r.out) === pt, `with a breakpoint never met: the same run (${r.ms} ms)`);
}

// ---- 2 and 3. through the wire ----
const lines = ['break sched_trap'];
for (let k = 1; k <= HITS; k++) {
  lines.push('continue', 'info threads');
  if (k === 5) lines.push('stepi', 'info threads', 'thread 1', 'stepi', 'info threads');
}
// a breakpoint only CPU 2 meets: the stop is another CPU's, and CPU 0
// stops with it
lines.push('delete', 'break bkl_take cpu 2', 'continue', 'info threads', 'stepi', 'delete', 'continue');
mkdirSync(join(TREE, '.dbg'), { recursive: true });
const scriptPath = join(TREE, '.dbg/smp-session.gdb');
writeFileSync(scriptPath, lines.join('\n') + '\n');

function session(name, runner, extra) {
  return new Promise((res, rej) => {
    const m = spawn(runner[0], [...runner.slice(1), '--mmu', '--cpus', String(CPUS), ...extra, '--debug', '0', '--debug-wait',
      '-m', '64', '-hz', '100', '-d', IMG + 'disk', IMG + 'c4ix32.c4r'], { cwd: TREE, env, stdio: ['pipe', 'pipe', 'pipe'] });
    m.stdin.end('ls /\ncat\nhello\n');
    let out = '', err = '', port = 0, client = null;
    m.stdout.on('data', d => { out += d; });
    const done = new Promise(r => m.on('exit', code => r(code)));
    // a hang is a failure, not a test that never ends
    const cap = setTimeout(() => { if (client) client.kill('SIGKILL'); m.kill('SIGKILL'); }, 240000);
    m.stderr.on('data', d => {
      err += d;
      const p = /debugger on 127\.0\.0\.1:(\d+)/.exec(err);
      if (!p || port) return;
      port = +p[1];
      client = spawn(process.execPath, [join(TREE, 'tools/c4dbg.mjs'), '--port', String(port), '-x', scriptPath, '--batch'],
        { cwd: TREE, env, stdio: ['ignore', 'pipe', 'pipe'] });
      let t = '';
      client.stdout.on('data', d => { t += d; });
      client.stderr.on('data', d => { t += d; });
      client.on('exit', async code => {
        const status = await Promise.race([done, new Promise(r => setTimeout(() => { m.kill('SIGKILL'); r('killed'); }, 60000))]);
        clearTimeout(cap);
        res({ t, code, out, status, err });
      });
    });
    m.on('error', rej);
    setTimeout(() => { if (!port) { m.kill('SIGKILL'); rej(new Error(`${name}: no debugger port\n${err}`)); } }, 60000);
  });
}

// The info threads blocks: for each, a map CPU -> its line
function threadBlocks(t) {
  const out = [];
  const re = /\(c4dbg\) info threads\n((?:[ *] CPU \d+ .*\n)+)/g;
  let x;
  while ((x = re.exec(t))) {
    const b = new Map();
    for (const l of x[1].split('\n').filter(Boolean)) b.set(+/CPU (\d+)/.exec(l)[1], l.slice(1));
    out.push(b);
  }
  return out;
}
function wireChecks(name, r) {
  const { t, code, out, status } = r;
  const has = (re, what) => check(name, re.test(t), what, t.slice(-3000));
  check(name, code === 0, 'c4dbg ran the script', t.slice(-3000));
  const hits = t.match(/Breakpoint 1, sched_trap \(\) at src\/c4ix\/sched\.c:\d+/g) || [];
  check(name, hits.length === HITS, `${HITS} stops at sched_trap`, `${hits.length}\n${t.slice(-2000)}`);
  const blocks = threadBlocks(t);
  check(name, blocks.length === HITS + 3 && blocks.every(b => b.size === CPUS), `info threads lists all ${CPUS} CPUs at every stop`,
    blocks.map(b => b.size).join(','));
  // a stepi of the CPU that stopped, then of CPU 1 (running, not parked, on the round robin): each moves that one alone
  const show = (a, b) => `${[...a.values()].join('\n')}\n--\n${[...b.values()].join('\n')}`;
  const [b4, b5, b6] = [blocks[4], blocks[5], blocks[6]];
  if (b4 && b5 && b6) {
    const moved1 = [...b4.keys()].filter(k => b4.get(k).replace(/^\*/, ' ') !== b5.get(k).replace(/^\*/, ' '));
    check(name, moved1.length <= 1, 'a stepi moves at most the CPU that stopped, the others stay', show(b4, b5));
    const moved2 = [...b5.keys()].filter(k => b5.get(k).slice(1) !== b6.get(k).slice(1));
    check(name, moved2.every(k => k === 1) && !/\(c4dbg\) thread 1\n[^\n]*\n\(c4dbg\) stepi\n[^\n]*(refused|rror)/.test(t), 'thread 1, stepi: CPU 1 alone moves', show(b5, b6));
  } else check(name, false, 'the stepis\' info threads', t.slice(-2000));
  has(/\[task \d+ \w+\]/, 'info threads names the tasks');
  has(/break bkl_take cpu 2\n[^\n]*\n\(c4dbg\) continue\n\nBreakpoint 2, bkl_take \(\) at src\/c4ix\/sched\.c:\d+ \[task \d+ idle2\]\n[^]*?\(c4dbg\) info threads\n  CPU 0 [^\n]*\n  CPU 1 [^\n]*\n\* CPU 2  kernel bkl_take \(\)/,
    "a breakpoint for CPU 2: CPU 2's stop, told as its, every CPU stopped");
  has(/\[the machine ended, status 0\]/, 'continue runs to the end');
  check(name, /hello/.test(out) && status === 0, 'the shell ran ls and cat, and the machine shut down', `${out.slice(-600)}\nstatus ${status}`);
}

const cli = [process.execPath, join(TREE, 'libjs/cli.js')], host = [join(TREE, 'c4pc-host')];
const texts = [];
for (const [name, runner] of [['libjs', cli], ['c4pc-host', host]]) {
  const r = await session(name, runner, []);
  writeFileSync(join(TREE, `.dbg/smp-session-${name}.txt`), r.t);
  if (process.env.SHOW) console.log(r.t);
  wireChecks(`${name} rr`, r);
  texts.push(r.t.split('\n').slice(1).join('\n'));
}
check('both', texts[0] === texts[1], 'round robin: the session reads the same on libjs and c4pc-host',
  'diff .dbg/smp-session-libjs.txt .dbg/smp-session-c4pc-host.txt');
for (const [name, runner] of [['libjs', cli], ['c4pc-host', host]]) {
  const t0 = Date.now();
  const r = await session(name, runner, ['--parallel']);
  writeFileSync(join(TREE, `.dbg/smp-par-${name}.txt`), r.t);
  if (process.env.SHOW) console.log(r.t);
  wireChecks(`${name} threads`, r);
  check(`${name} threads`, true, `(${((Date.now() - t0) / 1000).toFixed(1)} s)`);
}
console.log(fail ? 'test-dbg-smp: FAILED' : 'test-dbg-smp: all OK');
process.exit(fail);
