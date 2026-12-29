#!/usr/bin/env node
// c4dbg-dap.mjs - the debugger for VS Code: a Debug Adapter Protocol
// server on stdin and stdout (plan-debugger.md D9,
// docs/debugger.md). VS Code starts it through tools/vscode-c4dbg, the
// extension that names the "c4" debug type; it is the client of an
// engine's debugger, on libjs/dbg-client.mjs as tools/c4dbg.mjs is.
//
// launch.json's "c4" configurations:
//   launch: { program: IMAGE, engine: "libjs" | "c4pc-host", args: [...],
//             mmu, mem, cpus, hz, disk: DIR, input: TEXT, stopOnEntry }
//     the engine started with --debug 0 --debug-wait; its output is the
//     Debug Console's, INPUT its stdin
//   attach: { port, host }
//     a machine already listening: cli.js or c4pc-host --debug PORT, or
//     c4pc.elf's COM2 as QEMU's TCP port (docs/debugger.md, the bare PC)
//   both: root, the tree the images' maps name their sources from (the
//   workspace folder); image, the program's image if not the one booted;
//   sysroot, C4IX's programs (the image's folder's disk/)
//
// Threads are CPUs. A frame's scopes are its arguments and locals, by
// name and type where the image has them (SVAR: c4lc -g; else the
// arguments its caller pushed, unnamed), and for the innermost the CPU's
// registers. The Debug Console takes c4dbg's commands (bt, info tasks,
// x/8x $sp, watch ...); a watch or a hover, an expression ($sp, a symbol,
// a number, +/- one). Disassembly and memory: the disassembly view and the
// memory view. A running machine's continue is answered only by its stop,
// so anything VS Code asks meanwhile but pause waits for it; breakpoints
// changed while it runs pause it, are set, and it goes on.

import { spawn } from 'node:child_process';
import { createConnection } from 'node:net';
import { readFileSync, existsSync } from 'node:fs';
import { join, isAbsolute, dirname, basename, relative, resolve, sep } from 'node:path';
import { fileURLToPath } from 'node:url';
import { Wire, Target, Program, Session } from '../libjs/dbg-client.mjs';
import { C4ix, sysrootImages } from '../libjs/dbg-c4ix.mjs';
import { opName } from '../libjs/c4r.js';
import { OP, hasOperand } from '../libjs/c4m.js';

const TREE = fileURLToPath(new URL('..', import.meta.url));
const hx = v => '0x' + (v >>> 0).toString(16).padStart(8, '0');
const JUMPS = new Set([OP.JMP, OP.BZ, OP.BNZ, OP.JSR]);
const SCOPE_ARGS = 1, SCOPE_REGS = 2, SCOPE_LOCALS = 3;   // variablesReference: frame * 4 + scope

// ---- the protocol: Content-Length framed JSON on stdio ------------------
let seq = 1;
function send(m) {
  const body = Buffer.from(JSON.stringify({ seq: seq++, ...m }), 'utf8');
  process.stdout.write(`Content-Length: ${body.length}\r\n\r\n`);
  process.stdout.write(body);
}
const event = (ev, body = {}) => send({ type: 'event', event: ev, body });
const output = (text, category = 'console') => event('output', { category, output: text.endsWith('\n') ? text : text + '\n' });

let inbuf = Buffer.alloc(0);
process.stdin.on('data', d => {
  inbuf = Buffer.concat([inbuf, d]);
  for (;;) {
    const h = inbuf.indexOf('\r\n\r\n');
    if (h < 0) return;
    const m = /Content-Length:\s*(\d+)/i.exec(inbuf.slice(0, h).toString());
    if (!m) { inbuf = inbuf.slice(h + 4); continue; }
    const n = +m[1];
    if (inbuf.length < h + 4 + n) return;
    const msg = JSON.parse(inbuf.slice(h + 4, h + 4 + n).toString('utf8'));
    inbuf = inbuf.slice(h + 4 + n);
    queue(msg);
  }
});
process.stdin.on('end', () => quit());

// One request at a time, in order, but pause, which a run waits for
const pending = [];
let working = false;
function queue(msg) {
  if (msg.type !== 'request') return;
  if (msg.command === 'pause') { answer(msg); return; }
  pending.push(msg);
  if (!working) next();
}
async function next() {
  working = true;
  while (pending.length) await answer(pending.shift());
  working = false;
}
// what only a stopped machine can answer: refused while it runs (its
// continue holds the wire until the stop)
const NEEDS_STOP = new Set(['stackTrace', 'scopes', 'variables', 'evaluate', 'disassemble', 'readMemory', 'next', 'stepIn', 'stepOut', 'continue']);
async function answer(req) {
  const f = H[req.command];
  if (S.running && NEEDS_STOP.has(req.command)) {
    send({ type: 'response', request_seq: req.seq, command: req.command, success: false, message: 'the machine is running' });
    return;
  }
  try {
    const body = f ? await f(req.arguments || {}, req) : undefined;
    if (body !== null) send({ type: 'response', request_seq: req.seq, command: req.command, success: !!f, ...(f ? { body: body || {} } : { message: `${req.command}: not supported` }) });
  } catch (e) {
    send({ type: 'response', request_seq: req.seq, command: req.command, success: false, message: String(e.message || e) });
  }
}

// ---- the session ---------------------------------------------------------
const S = {
  conf: null, root: TREE, engine: null, sock: null, wire: null, t: null, p: null, s: null, os: null,
  running: false, run: null, ended: false, bps: new Map(), fnBps: [], frames: [], fvars: [], cpuNo: 0,
};
// a host path, as the image's map has it (relative to the root)
const mapPath = p => { const r = relative(S.root, resolve(p)); return r.split(sep).join('/'); };
const hostPath = p => (isAbsolute(p) ? p : join(S.root, p));

function quit() {
  if (S.engine) { try { S.engine.kill('SIGKILL'); } catch { /* gone */ } }
  process.exit(0);
}

async function connect(port, host) {
  const sock = S.sock = createConnection({ host, port });
  sock.setNoDelay(true);
  await new Promise((res, rej) => { sock.once('connect', res); sock.once('error', rej); });
  const wire = S.wire = new Wire(s => sock.write(Buffer.from(s, 'latin1')));
  sock.on('data', d => wire.feed(d.toString('latin1')));
  sock.on('close', () => { wire.close(); if (!S.ended) ended(S.t && S.t.lastStop && S.t.lastStop.exited ? S.t.lastStop.status : 0); });
  sock.on('error', () => {});
  const t = S.t = await new Target(wire).init();
  const img = S.conf.image || (t.image && t.image.path);
  const imgPath = img && (isAbsolute(img) ? img : [join(S.root, img), resolve(img)].find(existsSync));
  if (!imgPath || !existsSync(imgPath)) throw new Error(`no image to read symbols from (${img || 'none given'}): give "image"`);
  S.p = new Program(new Uint8Array(readFileSync(imgPath)), t.image ? t.image.code : 0, t.image ? t.image.data : 0, imgPath);
  const source = path => { try { return readFileSync(hostPath(path), 'latin1'); } catch { return null; } };
  S.s = new Session(t, S.p, { print: l => output(l), source });
  const sysroot = S.conf.sysroot || join(dirname(imgPath), 'disk');
  S.os = await C4ix.detect(t, S.p, sysrootImages(sysroot, { existsSync, readFileSync, join, basename }));
  if (S.os) await S.s.setOs(S.os);
  output(`c4dbg: ${t.info.engine}, ${t.info.cpus} CPU${t.info.cpus > 1 ? 's' : ''}, ${basename(imgPath)} (${S.p.img.model})` +
    (S.p.map ? `: ${S.p.map.rows.length} rows over ${S.p.files.length} files` : ': no source map (compile it -g)') +
    (S.os ? `; C4IX, ${(await S.os.tasks()).length} tasks` : ''));
}

// the engine, started waiting for its debugger: the port it says on stderr
function launchEngine(c) {
  const engine = c.engine || 'libjs';
  const runner = engine === 'c4pc-host' ? [join(TREE, 'c4pc-host')] : [process.execPath, join(TREE, 'libjs/cli.js')];
  const args = ['--debug', '0', '--debug-wait'];
  if (c.mmu) args.push('--mmu');
  if (c.mem) args.push('-m', String(c.mem));
  if (c.cpus) args.push('--cpus', String(c.cpus));
  if (c.hz) args.push('-hz', String(c.hz));
  if (c.disk) args.push('-d', c.disk);
  args.push(c.program, ...(c.args || []));
  return new Promise((res, rej) => {
    const m = S.engine = spawn(runner[0], [...runner.slice(1), ...args], { cwd: S.root, stdio: ['pipe', 'pipe', 'pipe'] });
    m.stdin.end(c.input || '');
    let err = '', port = 0;
    m.stdout.on('data', d => output(d.toString('latin1'), 'stdout'));
    m.stderr.on('data', d => {
      err += d;
      const p = /debugger on 127\.0\.0\.1:(\d+)/.exec(err);
      if (p && !port) { port = +p[1]; res(port); }
      else if (port) output(d.toString('latin1'), 'stderr');
    });
    m.on('error', rej);
    m.on('exit', code => { if (!port) rej(new Error(`${engine} ended (${code}): ${err.slice(-400)}`)); });
    setTimeout(() => { if (!port) rej(new Error(`${engine}: no debugger port\n${err.slice(-400)}`)); }, 60000);
  });
}

function ended(status) {
  if (S.ended) return;
  S.ended = true;
  event('exited', { exitCode: status | 0 });
  event('terminated');
}

// ---- running and stopping --------------------------------------------------
// a run (continue, the steps): answered at once, the stop an event
function go(line, reason) {
  S.running = true;
  S.frames = []; S.fvars = [];
  event('continued', { threadId: S.cpuNo + 1, allThreadsContinued: true });
  S.run = (async () => {
    try { await S.s.exec(line); } catch (e) { output(`Error: ${e.message}`); }
    S.running = false;
    S.run = null;
    if (S.resuming) return;
    stopped(reason);
  })();
}
function stopped(reason) {
  const st = S.t.lastStop;
  if (st && st.exited) { ended(st.status); return; }
  S.cpuNo = st && st.cpu !== undefined ? st.cpu : S.t.cpu;
  const why = !st ? reason : st.reason === 'bp' ? (reason === 'step' ? 'step' : 'breakpoint') : st.reason === 'watch' ? 'data breakpoint'
    : st.reason === 'catch' ? 'exception' : st.reason === 'pause' ? 'pause' : reason;
  event('stopped', { reason: why, threadId: S.cpuNo + 1, allThreadsStopped: true });
  breakpointsMoved();
}
// asked while it runs (breakpoints changed): paused for it, unseen, then on
async function whileStopped(fn) {
  if (!S.running) return fn();
  S.resuming = true;
  const quiet = S.s.print;
  S.s.print = () => {};
  S.wire.interrupt();
  await S.run;
  S.s.print = quiet;
  try { return await fn(); } finally {
    S.resuming = false;
    if (!S.ended) go('continue', 'breakpoint');
  }
}

// ---- breakpoints -----------------------------------------------------------
// what c4dbg's session made of `break SPEC`: its number, and whether it is
// set (its line) or waits for its program
async function breakAt(spec) {
  const before = S.s.nextNo;
  const quiet = S.s.print;
  let said = '';
  S.s.print = l => { said += l + '\n'; };
  try { await S.s.exec(`break ${spec}`); } catch (e) { said += e.message; } finally { S.s.print = quiet; }
  if (S.s.nextNo === before) return { no: 0, said };
  return { no: before, said };
}
function bpBody(no, line, said) {
  const b = S.s.names.get(no);
  if (!no || !b) return { verified: false, line, message: said.trim() || 'no code there' };
  // (a waiting one keeps its spec once set, for the program's next run)
  if (!b.locs.length) return { id: no, verified: false, line, message: 'waits for its program to start' };
  const l = b.locs[0], w = l.prog.where(l.addr);
  return { id: no, verified: true, line: w.line || line, instructionReference: hx(l.addr) };
}
// a pending breakpoint whose program started: set now
function breakpointsMoved() {
  for (const [, list] of S.bps) for (const x of list) {
    const b = S.s.names.get(x.no);
    if (x.pending && b && b.locs.length) {
      x.pending = false;
      event('breakpoint', { reason: 'changed', breakpoint: { ...bpBody(x.no, x.line, ''), source: { path: x.path } } });
    }
  }
}

// a frame's variables (SVAR), read once a stop
async function frameVars(k) {
  if (S.fvars[k] !== undefined) return S.fvars[k];
  const f = S.frames[k];
  S.fvars[k] = f ? await S.s.frameVars(f, k === 0, await S.t.regs()) : null;
  return S.fvars[k];
}

// ---- the requests ------------------------------------------------------------
const H = {
  async initialize() {
    return {
      supportsConfigurationDoneRequest: true, supportsFunctionBreakpoints: true, supportsDisassembleRequest: true,
      supportsReadMemoryRequest: true, supportsSteppingGranularity: true, supportsInstructionBreakpoints: false,
      supportsEvaluateForHovers: true, supportsTerminateRequest: true, supportTerminateDebuggee: true,
    };
  },
  async launch(a) {
    S.conf = a; S.root = a.root || a.cwd || process.cwd();
    if (!a.program) throw new Error('launch: give "program", the image');
    await connect(await launchEngine(a), '127.0.0.1');
    event('initialized');
  },
  async attach(a) {
    S.conf = a; S.root = a.root || a.cwd || process.cwd(); S.attached = true;
    if (!a.port) throw new Error('attach: give "port", where the machine\'s debugger listens');
    await connect(a.port, a.host || '127.0.0.1');
    event('initialized');
  },
  async setBreakpoints(a) {
    const path = a.source.path, spec = mapPath(path);
    return whileStopped(async () => {
      for (const x of S.bps.get(path) || []) if (x.no) await S.s.exec(`delete ${x.no}`);
      const out = [], list = [];
      for (const bp of a.breakpoints || []) {
        const { no, said } = await breakAt(`${spec}:${bp.line}`);
        const body = bpBody(no, bp.line, said);
        list.push({ no, line: bp.line, path, pending: !!no && !body.verified });
        out.push({ ...body, source: { path } });
      }
      S.bps.set(path, list);
      return { breakpoints: out };
    });
  },
  async setFunctionBreakpoints(a) {
    return whileStopped(async () => {
      for (const no of S.fnBps) await S.s.exec(`delete ${no}`);
      S.fnBps = [];
      const out = [];
      for (const fb of a.breakpoints || []) {
        const { no, said } = await breakAt(fb.name);
        if (no) S.fnBps.push(no);
        const b = bpBody(no, 0, said);
        const l = no && S.s.names.get(no) && S.s.names.get(no).locs[0];
        const w = l ? l.prog.where(l.addr) : null;
        out.push({ ...b, ...(w && w.file ? { source: { path: hostPath(w.file) }, line: w.line } : {}) });
      }
      return { breakpoints: out };
    });
  },
  async setExceptionBreakpoints() { return { breakpoints: [] }; },
  async configurationDone() {
    if (S.conf.stopOnEntry || S.attached) {
      // attaching stopped it (gdb's attach), and --debug-wait has it before
      // its first instruction: said so
      event('stopped', { reason: S.attached ? 'pause' : 'entry', threadId: S.t.cpu + 1, allThreadsStopped: true });
    } else go('continue', 'breakpoint');
  },
  async threads() {
    if (S.running || S.ended) return { threads: [{ id: S.cpuNo + 1, name: `CPU ${S.cpuNo}` }] };
    const cpus = await S.t.threads();
    return { threads: cpus.map(c => ({ id: c + 1, name: `CPU ${c}` })) };
  },
  async stackTrace(a) {
    const cpu = (a.threadId || 1) - 1;
    await S.t.select(cpu);
    const fr = S.frames = await S.s.backtrace(64);
    S.fvars = [];
    const out = [];
    fr.forEach((f, k) => {
      if (f.trap) { out.push({ id: k, name: `<trap from ${f.mode ? 'user' : 'kernel'} mode>`, line: 0, column: 0, presentationHint: 'label', instructionPointerReference: hx(f.pc) }); return; }
      const name = f.func ? `${f.func.name}(${f.args.map(v => hx(v).replace(/^0x0+(?=.)/, '0x')).join(', ')})` : `${hx(f.pc)} ??`;
      out.push({ id: k, name, line: f.line || 0, column: f.file ? 1 : 0, instructionPointerReference: hx(f.pc),
                 ...(f.file ? { source: { name: basename(f.file), path: hostPath(f.file) } } : { presentationHint: 'subtle' }) });
    });
    const start = a.startFrame || 0, n = a.levels || out.length;
    return { stackFrames: out.slice(start, start + n), totalFrames: out.length };
  },
  async scopes(a) {
    const k = a.frameId | 0, f = S.frames[k];
    const vs = await frameVars(k);
    const scopes = [];
    if (f && (vs || f.args)) scopes.push({ name: 'Arguments', variablesReference: k * 4 + SCOPE_ARGS, presentationHint: 'arguments', expensive: false });
    if (vs && vs.some(v => v.kind !== 0)) scopes.push({ name: 'Locals', variablesReference: k * 4 + SCOPE_LOCALS, presentationHint: 'locals', expensive: false });
    if (k === 0) scopes.push({ name: 'Registers', variablesReference: k * 4 + SCOPE_REGS, presentationHint: 'registers', expensive: false });
    return { scopes };
  },
  async variables(a) {
    const k = a.variablesReference >> 2, which = a.variablesReference & 3;
    if (which === SCOPE_ARGS || which === SCOPE_LOCALS) {
      const vs = await frameVars(k);
      if (vs) return { variables: vs.filter(v => (v.kind === 0) === (which === SCOPE_ARGS)).map(v => ({
        name: v.name, value: v.text, type: v.type, variablesReference: 0, memoryReference: hx(v.addr), ...(k === 0 ? { evaluateName: v.name } : {}) })) };
      const f = S.frames[k];
      return { variables: which === SCOPE_LOCALS ? [] : (f ? f.args : []).map((v, i) => ({ name: `arg${i}`, value: `${hx(v)} (${v | 0})`, variablesReference: 0, memoryReference: hx(v) })) };
    }
    const r = await S.t.regs();
    return { variables: S.t.regNames.map(n => ({ name: n, value: n === 'cycle' ? String(r[n]) : `${hx(r[n])} (${r[n] | 0})`, variablesReference: 0,
                                                 ...(n === 'cycle' ? {} : { memoryReference: hx(r[n]) }) })) };
  },
  async continue() { go('continue', 'breakpoint'); return { allThreadsContinued: true }; },
  async next(a) { go(a.granularity === 'instruction' ? 'nexti' : 'next', 'step'); },
  async stepIn(a) { go(a.granularity === 'instruction' ? 'stepi' : 'step', 'step'); },
  async stepOut() { go('finish', 'step'); },
  async pause() { if (S.running && S.wire) S.wire.interrupt(); },
  async evaluate(a) {
    if (a.context === 'repl') {
      let text = '';
      const quiet = S.s.print;
      S.s.print = l => { text += l + '\n'; };
      const line = a.expression.trim();
      const runs = /^(c|continue|s|step|n|next|si|stepi|ni|nexti|finish|fin)\b/.test(line);
      if (runs) { S.s.print = quiet; go(line, 'step'); return { result: '', variablesReference: 0 }; }
      try { await S.s.exec(line); } catch (e) { text += `Error: ${e.message}\n`; } finally { S.s.print = quiet; }
      return { result: text.replace(/\n$/, ''), variablesReference: 0 };
    }
    const v = await S.s.value(a.expression);
    return { result: `${hx(v)} (${v | 0})`, variablesReference: 0, memoryReference: hx(v) };
  },
  // the instructions about an address: the program's, as disassemble shows them
  async disassemble(a) {
    const at = (parseInt(a.memoryReference, 16) + (a.offset | 0)) | 0;
    const h = await S.s.here();
    const prog = h.prog && h.prog.contains(at) ? h.prog : S.p.contains(at) ? S.p : h.prog;
    const out = [];
    if (prog) {
      const insns = prog.an.insns;
      let i = insns.findIndex(x => x.off >= prog.off(at));
      if (i < 0) i = insns.length;
      i += a.instructionOffset | 0;
      let lastFile = null;
      for (let n = 0; n < a.instructionCount; n++, i++) {
        if (i < 0 || i >= insns.length) { out.push({ address: hx(at + (n - (a.instructionOffset | 0)) * prog.W * 2), instruction: '??', presentationHint: 'invalid' }); continue; }
        const ins = insns[i], addr = prog.addr(ins.off), w = prog.where(addr);
        let arg = hasOperand(ins.op) ? ` ${ins.arg}` : '';
        if (JUMPS.has(ins.op)) { const g = prog.funcAt(ins.arg); arg = ` ${hx(prog.addr(ins.arg))}${g ? ` <${g.name}+${(ins.arg - g.start) * prog.W}>` : ''}`; }
        const d = { address: hx(addr), instruction: `${opName(ins.op)}${arg}` };
        if (w.func && w.off === w.func.start) d.symbol = w.func.name;
        if (w.file && w.rowStart) { d.line = w.line; if (w.file !== lastFile) { d.location = { path: hostPath(w.file) }; lastFile = w.file; } }
        out.push(d);
      }
    }
    return { instructions: out };
  },
  async readMemory(a) {
    const addr = (parseInt(a.memoryReference, 16) + (a.offset | 0)) | 0;
    const h = await S.s.here();
    const n = Math.min(a.count | 0, 65536);
    let bytes;
    try { bytes = await S.s.read(addr, n, h.dir); } catch { bytes = new Uint8Array(0); }
    return { address: hx(addr), data: Buffer.from(bytes).toString('base64'), ...(bytes.length < n ? { unreadableBytes: n - bytes.length } : {}) };
  },
  async terminate() { if (S.engine) S.engine.kill('SIGTERM'); else if (S.wire && !S.ended) await S.wire.request('k'); },
  async disconnect(a) {
    // launched: the engine goes (unless asked to stay); attached: detach,
    // the machine running on with nothing set
    const kill = a.terminateDebuggee ?? !!S.engine;
    if (S.wire && !S.ended && !kill) {
      if (S.running) { S.wire.interrupt(); await S.run; }
      await Promise.race([S.wire.request('D'), new Promise(r => setTimeout(r, 2000))]);
    }
    send({ type: 'response', request_seq: arguments[1].seq, command: 'disconnect', success: true });
    setTimeout(quit, 50);
    return null;
  },
};
