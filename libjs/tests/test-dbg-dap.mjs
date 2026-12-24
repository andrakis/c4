// test-dbg-dap.mjs - the debugger for VS Code (~/gate/plans/plan-debugger.md
// D9): tools/c4dbg-dap.mjs spoken to in the Debug Adapter Protocol, as VS
// Code speaks it, against the D1 program (src/tests/factorial.c, -g), on
// libjs and on c4pc-host. initialize; launch; a line breakpoint and a
// function breakpoint; configurationDone and the stop; threads,
// stackTrace, scopes and variables; next, stepIn, stepOut; disassemble
// and readMemory about the stop; the Debug Console's commands and a
// watch's expression; continue to the function breakpoint; breakpoints
// cleared, and continue to the end: exited and terminated, the program's
// output on the way. Then C4IX under its MMU on c4pc-host: a breakpoint in
// ls's main before ls runs (not verified: it waits), set when the shell
// starts ls (a breakpoint event), and the stop in ls's task.
//
//   node libjs/tests/test-dbg-dap.mjs .dbg/fact32.c4r [ENGINE...]   (default: libjs c4pc-host)

import { spawn } from 'node:child_process';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';

const TREE = fileURLToPath(new URL('../..', import.meta.url));
const prog = process.argv[2] || '.dbg/fact32.c4r';
const engines = process.argv.length > 3 ? process.argv.slice(3) : ['libjs', 'c4pc-host'];
const SRC = join(TREE, 'src/tests/factorial.c');
let fail = 0;
const check = (name, ok, what, extra = '') => {
  console.log(`test-dbg-dap (${name}): ${what} ${ok ? 'OK' : 'FAILED'}${!ok && extra ? '\n' + String(extra).slice(-1500) : ''}`);
  if (!ok) fail = 1;
  return ok;
};

// a DAP client: requests answered by seq, events kept until waited for
class Dap {
  constructor() {
    this.p = spawn(process.execPath, [join(TREE, 'tools/c4dbg-dap.mjs')], { cwd: TREE, stdio: ['pipe', 'pipe', 'pipe'] });
    this.seq = 1; this.waits = new Map(); this.events = []; this.evWaits = []; this.buf = Buffer.alloc(0); this.err = '';
    this.p.stderr.on('data', d => { this.err += d; });
    this.p.stdout.on('data', d => {
      this.buf = Buffer.concat([this.buf, d]);
      for (;;) {
        const h = this.buf.indexOf('\r\n\r\n');
        if (h < 0) return;
        const n = +/Content-Length:\s*(\d+)/i.exec(this.buf.slice(0, h).toString())[1];
        if (this.buf.length < h + 4 + n) return;
        const m = JSON.parse(this.buf.slice(h + 4, h + 4 + n).toString());
        this.buf = this.buf.slice(h + 4 + n);
        if (m.type === 'response') { const w = this.waits.get(m.request_seq); if (w) { this.waits.delete(m.request_seq); w(m); } }
        else if (m.type === 'event') { this.events.push(m); this.wake(); }
      }
    });
  }
  req(command, args = {}) {
    const seq = this.seq++;
    const body = Buffer.from(JSON.stringify({ seq, type: 'request', command, arguments: args }));
    this.p.stdin.write(`Content-Length: ${body.length}\r\n\r\n`);
    this.p.stdin.write(body);
    return new Promise((res, rej) => {
      const t = setTimeout(() => rej(new Error(`${command}: no response\n${this.err}`)), 60000);
      this.waits.set(seq, m => { clearTimeout(t); res(m); });
    });
  }
  wake() { for (const w of this.evWaits.splice(0)) w(); }
  // the next event of that name (and test), the ones before it kept
  async event(name, test = () => true, ms = 60000) {
    const t0 = Date.now();
    for (;;) {
      const i = this.events.findIndex(e => e.event === name && test(e.body || {}));
      if (i >= 0) return this.events.splice(i, 1)[0].body || {};
      if (Date.now() - t0 > ms) throw new Error(`no ${name} event\n${this.events.map(e => e.event).join(' ')}\n${this.err}`);
      await new Promise(r => { this.evWaits.push(r); setTimeout(r, 500); });
    }
  }
  output() { return this.events.filter(e => e.event === 'output').map(e => e.body.output).join(''); }
}

for (const engine of engines) {
  const d = new Dap();
  const ok = (cond, what, extra) => check(engine, cond, what, extra);
  try {
    const init = await d.req('initialize', { adapterID: 'c4', linesStartAt1: true, columnsStartAt1: true, pathFormat: 'path', supportsMemoryReferences: true });
    ok(init.success && init.body.supportsDisassembleRequest && init.body.supportsReadMemoryRequest && init.body.supportsConfigurationDoneRequest,
      'initialize: configurationDone, disassemble and readMemory supported', JSON.stringify(init));
    const la = await d.req('launch', { type: 'c4', request: 'launch', program: prog, engine, root: TREE });
    ok(la.success, 'launch: the engine started, waiting', JSON.stringify(la));
    await d.event('initialized');
    const sb = await d.req('setBreakpoints', { source: { path: SRC }, breakpoints: [{ line: 26 }] });
    const b0 = sb.body && sb.body.breakpoints && sb.body.breakpoints[0];
    ok(sb.success && b0 && b0.verified && b0.line === 26, 'setBreakpoints: factorial.c:26, verified', JSON.stringify(sb));
    const fb = await d.req('setFunctionBreakpoints', { breakpoints: [{ name: 'factorial_while' }] });
    const f0 = fb.body && fb.body.breakpoints && fb.body.breakpoints[0];
    ok(fb.success && f0 && f0.verified && /factorial\.c$/.test(f0.source && f0.source.path || ''), 'setFunctionBreakpoints: factorial_while, verified, its file', JSON.stringify(fb));
    await d.req('configurationDone');
    let st = await d.event('stopped');
    ok(st.reason === 'breakpoint' && st.threadId === 1, 'configurationDone: it runs, and stops at the breakpoint', JSON.stringify(st));
    const th = await d.req('threads');
    ok(th.body.threads.length === 1 && th.body.threads[0].name === 'CPU 0', 'threads: CPU 0', JSON.stringify(th.body));
    const top = async () => (await d.req('stackTrace', { threadId: 1, startFrame: 0, levels: 20 })).body;
    let s = await top();
    ok(/^main\(/.test(s.stackFrames[0].name) && s.stackFrames[0].line === 26 && s.stackFrames[0].source.path === SRC,
      'stackTrace: main, line 26, the source by its path', JSON.stringify(s.stackFrames[0]));
    const sc = (await d.req('scopes', { frameId: 0 })).body.scopes;
    const regs = sc.find(x => x.name === 'Registers');
    ok(!!regs, 'scopes: the registers', JSON.stringify(sc));
    const vars = regs ? (await d.req('variables', { variablesReference: regs.variablesReference })).body.variables : [];
    const pcv = vars.find(v => v.name === 'pc'), spv = vars.find(v => v.name === 'sp');
    ok(pcv && spv && /^0x[0-9a-f]{8} /.test(pcv.value) && parseInt(pcv.value, 16) === parseInt(s.stackFrames[0].instructionPointerReference, 16),
      "variables: the registers, pc the frame's", JSON.stringify(vars.slice(0, 4)));

    await d.req('next', { threadId: 1 });
    st = await d.event('stopped');
    s = await top();
    ok(st.reason === 'step' && s.stackFrames[0].line === 28, 'next: line 28', JSON.stringify([st, s.stackFrames[0]]));
    await d.req('stepIn', { threadId: 1 });
    st = await d.event('stopped');
    s = await top();
    ok(/^factorial_recursive\(/.test(s.stackFrames[0].name) && s.stackFrames[0].line === 13 && /^main\(/.test(s.stackFrames[1].name),
      'stepIn: into factorial_recursive, line 13, main under it', JSON.stringify(s.stackFrames.slice(0, 2)));
    const args = (await d.req('scopes', { frameId: 0 })).body.scopes.find(x => x.name === 'Arguments');
    const av = args ? (await d.req('variables', { variablesReference: args.variablesReference })).body.variables : [];
    ok(av.length === 1 && av[0].name === 'n' && av[0].value === '10' && av[0].type === 'int', "the frame's argument by name and type (SVAR): n = 10", JSON.stringify(av));
    const ip = s.stackFrames[0].instructionPointerReference;
    const dis = (await d.req('disassemble', { memoryReference: ip, instructionOffset: -3, instructionCount: 8, resolveSymbols: true })).body.instructions;
    const here = dis.findIndex(x => x.address === ip);
    ok(dis.length === 8 && here === 3 && /^[A-Z][A-Z0-9]*/.test(dis[here].instruction), 'disassemble: 8 instructions about pc, pc the 4th', JSON.stringify(dis));
    const sp = vars.length ? (await d.req('variables', { variablesReference: regs.variablesReference })).body.variables.find(v => v.name === 'sp') : null;
    const mem = await d.req('readMemory', { memoryReference: sp ? sp.memoryReference : '0x0', count: 16 });
    ok(mem.success && Buffer.from(mem.body.data, 'base64').length === 16, 'readMemory: 16 bytes at sp', JSON.stringify(mem.body));
    const ev = await d.req('evaluate', { expression: 'bt', context: 'repl' });
    ok(/#0  factorial_recursive \(0xa\) at src\/tests\/factorial\.c:13\n#1  0x[0-9a-f]{8} in main \(0x1, 0x[0-9a-f]+\) at src\/tests\/factorial\.c:28/.test(ev.body.result), "the Debug Console: c4dbg's bt", ev.body.result);
    const w = await d.req('evaluate', { expression: '$sp', context: 'watch' });
    ok(w.success && parseInt(w.body.result, 16) === parseInt(sp.memoryReference, 16), 'a watch: $sp', JSON.stringify(w.body));
    await d.req('stepOut', { threadId: 1 });
    st = await d.event('stopped');
    s = await top();
    ok(/^main\(/.test(s.stackFrames[0].name), 'stepOut: back in main', JSON.stringify(s.stackFrames[0]));

    await d.req('continue', { threadId: 1 });
    st = await d.event('stopped');
    s = await top();
    ok(st.reason === 'breakpoint' && /^factorial_while\(/.test(s.stackFrames[0].name), 'continue: at the function breakpoint, factorial_while', JSON.stringify([st, s.stackFrames[0]]));
    const sc2 = (await d.req('scopes', { frameId: 0 })).body.scopes;
    const loc = sc2.find(x => x.name === 'Locals');
    const lv = loc ? (await d.req('variables', { variablesReference: loc.variablesReference })).body.variables : [];
    ok(lv.length === 1 && lv[0].name === 'acc' && lv[0].type === 'int' && lv[0].evaluateName === 'acc', 'the Locals scope: acc (SVAR)', JSON.stringify([sc2, lv]));
    const we = await d.req('evaluate', { expression: 'n', context: 'watch' });
    ok(we.success && /^0x0000000a \(10\)$/.test(we.body.result), 'a watch on a parameter by its name: n = 10', JSON.stringify(we.body));
    await d.req('setBreakpoints', { source: { path: SRC }, breakpoints: [] });
    await d.req('setFunctionBreakpoints', { breakpoints: [] });
    await d.req('continue', { threadId: 1 });
    const ex = await d.event('exited');
    await d.event('terminated');
    ok(ex.exitCode === 0, 'breakpoints cleared, continue: exited 0, terminated', JSON.stringify(ex));
    ok(/Factorial: 3628800/.test(d.output()), "the program's output in the Debug Console", d.output().slice(-600));
    await d.req('disconnect', {});
  } catch (e) {
    ok(false, `the session (${e.message})`, d.output().slice(-800));
  } finally {
    d.p.kill();
  }
}
// ---- C4IX: a breakpoint that waits for its program ----
if (process.argv.length <= 3) {
  const d = new Dap();
  const ok = (cond, what, extra) => check('c4ix', cond, what, extra);
  const LS = join(TREE, 'src/c4ix/user/ls.c');
  try {
    await d.req('initialize', { adapterID: 'c4', linesStartAt1: true, pathFormat: 'path' });
    const la = await d.req('launch', { type: 'c4', request: 'launch', program: 'src/c4bb/images/c4ix32.c4r', engine: 'c4pc-host',
      mmu: true, mem: 64, hz: 100, disk: 'src/c4bb/images/disk', input: 'ls /\n', root: TREE });
    ok(la.success, 'launch: C4IX on c4pc-host, its MMU', JSON.stringify(la));
    await d.event('initialized');
    const sb = await d.req('setBreakpoints', { source: { path: LS }, breakpoints: [{ line: 103 }] });
    const b0 = sb.body.breakpoints[0];
    ok(b0 && !b0.verified && /waits/.test(b0.message || ''), "ls.c:103 before ls runs: not verified, it waits", JSON.stringify(sb.body));
    await d.req('configurationDone');
    const ch = await d.event('breakpoint', b => b.breakpoint && b.breakpoint.verified);
    ok(ch.reason === 'changed' && ch.breakpoint.id === b0.id && ch.breakpoint.line === 103, 'the shell starts ls: the breakpoint set (a breakpoint event)', JSON.stringify(ch));
    const st = await d.event('stopped');
    const fr = (await d.req('stackTrace', { threadId: 1 })).body.stackFrames;
    ok(st.reason === 'breakpoint' && /^main\(0x2, /.test(fr[0].name) && fr[0].source.path === LS && fr[0].line === 103,
      "the stop: ls's main, its two arguments, ls.c:103", JSON.stringify([st, fr[0]]));
    const ar = (await d.req('scopes', { frameId: 0 })).body.scopes.find(x => x.name === 'Arguments');
    const av2 = ar ? (await d.req('variables', { variablesReference: ar.variablesReference })).body.variables : [];
    ok(av2.length === 2 && av2[0].name === 'argc' && av2[0].value === '2' && av2[1].name === 'argv' && av2[1].type === 'char**',
      "ls's arguments by name, in its task's memory (SVAR): argc = 2, argv", JSON.stringify(av2));
    const regs = (await d.req('scopes', { frameId: 0 })).body.scopes.find(x => x.name === 'Registers');
    const v = (await d.req('variables', { variablesReference: regs.variablesReference })).body.variables;
    ok(/^0x00000001/.test(v.find(x => x.name === 'mode').value), 'the registers: user mode', JSON.stringify(v.slice(0, 6)));
    const tasks = await d.req('evaluate', { expression: 'info tasks', context: 'repl' });
    ok(/\*\s+\d+\s+\d+\s+running\s+ls\s+\/bin\/ls/.test(tasks.body.result), 'the Debug Console: info tasks, ls running', tasks.body.result);
    await d.req('setBreakpoints', { source: { path: LS }, breakpoints: [] });
    await d.req('continue', { threadId: 1 });
    const ex = await d.event('exited', () => true, 120000);
    ok(ex.exitCode === 0 && /bin\//.test(d.output()), 'continue: ls lists /, C4IX shuts down, exited 0', d.output().slice(-600));
    await d.req('disconnect', {});
  } catch (e) {
    ok(false, `the session (${e.message})`, d.output().slice(-800));
  } finally {
    d.p.kill();
  }
}
console.log(fail ? 'test-dbg-dap: FAILED' : 'test-dbg-dap: all OK');
process.exit(fail);
