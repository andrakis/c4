// dbg-client.mjs - the debugger's client: what the engines' servers
// (dbg-server.js, src/c4pc/dbg.c) do not know, written once for every
// front end -- the CLI (tools/c4dbg.mjs), VS Code's adapter and the page.
// (~/gate/plans/plan-debugger.md section 2.1.)
//
// - Wire: requests and replies in gdb's framing, one at a time; a 'c'
//   waits for the stop that ends it, and interrupt() sends ^C meanwhile.
// - Target: the server's commands as calls.
// - Program: an image's symbols and source map (c4r.js), placed at the
//   address it was loaded at: address <-> function, file and line.
// - Session: gdb's commands on these, writing lines through print().
//
// It runs in node and in a page alike: no node module here. A host gives
// it a way to send bytes, and source(path) to read a source file.

import { readC4r, analyse, opName } from './c4r.js';
import { OP, hasOperand } from './c4m.js';
import { frame, Framer, hexBytes } from './dbg-server.js';
import { TLEV_ADDR } from '../src/c4bb/sim/arena.js';

const hx = v => '0x' + (v >>> 0).toString(16).padStart(8, '0');
const hxs = v => '0x' + (v >>> 0).toString(16);
const CALLS = new Set([OP.JSR, OP.JSRI, OP.JSRS, OP.JMPA]);
const JUMPS = new Set([OP.JMP, OP.BZ, OP.BNZ, OP.JSR]);     // their operand is a code offset in the image
const NOWHERE = { func: null, file: null, line: 0, off: -1, rowStart: false };

// ---- the wire -------------------------------------------------------
export class Wire {
  constructor(sendRaw) {
    this.sendRaw = sendRaw;
    this.waiting = [];
    this.framer = new Framer(p => this.onPacket(p), () => {}, sendRaw);
    this.onAsync = null;
    this.onLog = null;               // a tracepoint's hit (Oc4log;...), while the machine runs
  }
  feed(s) { this.framer.feed(s); }
  onPacket(p) {
    if (p.startsWith('Oc4log;')) { if (this.onLog) this.onLog(parseLog(p.slice(7))); return; }
    const w = this.waiting.shift();
    if (w) w(p); else if (this.onAsync) this.onAsync(p);
  }
  request(p) {
    if (this.closed) return Promise.resolve(p === 'c' || p === 's' ? 'W00' : 'E.the machine has gone');
    return new Promise(res => { this.waiting.push(res); this.sendRaw(frame(p)); });
  }
  // the connection ended (the machine with it): what waits is answered
  close() { this.closed = true; for (const w of this.waiting.splice(0)) w('W00'); }
  interrupt() { this.sendRaw('\x03'); }
}

const kv = s => Object.fromEntries(s.split(';').filter(Boolean).map(x => { const i = x.indexOf(':'); return [x.slice(0, i), x.slice(i + 1)]; }));
const le32 = (h, i) => { const b = hexBytes(h.substr(i, 8)); return b[0] | b[1] << 8 | b[2] << 16 | b[3] << 24; };
// a word of w bytes, low first, signed: a number (64-bit words past 2^53 lose their low bits)
const leWord = (b, i, w) => {
  const lo = b[i] | b[i + 1] << 8 | b[i + 2] << 16 | b[i + 3] << 24;
  if (w === 4) return lo;
  const hi = b[i + 4] | b[i + 5] << 8 | b[i + 6] << 16 | b[i + 7] << 24;
  return hi * 4294967296 + (lo >>> 0);
};

// a watchpoint's or a catch's fields (dbg-server.js whatText), into st
function what(st, f) {
  if (f.addr !== undefined) st.addr = parseInt(f.addr, 16) | 0;
  if (f.len !== undefined) st.len = parseInt(f.len, 16);
  if (f.acc !== undefined) st.acc = f.acc;
  if (f.wpc !== undefined) st.wpc = parseInt(f.wpc, 16) | 0;
  if (f.old !== undefined) st.old = hexBytes(f.old);
  if (f.new !== undefined) st.now = hexBytes(f.new);
  if (f.how !== undefined) st.how = new TextDecoder().decode(hexBytes(f.how));
  if (f.catch !== undefined) st.catch = f.catch;
  return st;
}
export function parseStop(p) {
  if (p[0] === 'W') return { exited: true, status: parseInt(p.slice(1), 16) };
  if (p[0] === 'S') return { signal: parseInt(p.slice(1, 3), 16), reason: 'stopped' };
  if (p[0] === 'T') {
    const f = kv(p.slice(3));
    return what({ signal: parseInt(p.slice(1, 3), 16), cpu: parseInt(f.thread || '1', 16) - 1, reason: f.reason || 'stopped',
                  id: f.id ? parseInt(f.id, 16) : 0, cycle: f.cycle ? parseInt(f.cycle, 16) : 0 }, f);
  }
  throw new Error(`debugger: the target answered "${p}"`);
}
// a tracepoint's hit: id, cpu, task, cycle, pc, a watchpoint's fields, bt
export function parseLog(s) {
  const f = kv(s);
  return what({ id: parseInt(f.id, 16), cpu: parseInt(f.cpu, 16), task: parseInt(f.task, 16) | 0, cycle: parseInt(f.cycle, 16),
                pc: parseInt(f.pc, 16) | 0, bt: f.bt ? f.bt.split(',').filter(Boolean).map(x => parseInt(x, 16) | 0) : [] }, f);
}
// up to 8 bytes, low first, as a number's hex: 0x0000002a
export function valueHex(b) {
  if (!b || !b.length) return '?';
  let s = '';
  for (let i = b.length - 1; i >= 0; i--) s += b[i].toString(16).padStart(2, '0');
  return '0x' + s;
}

// ---- the target -----------------------------------------------------
export class Target {
  constructor(wire) { this.w = wire; this.cpu = 0; }
  async req(p) {
    const r = await this.w.request(p);
    if (/^E/.test(r) && r.length >= 3) throw new Error(`debugger: "${p.slice(0, 24)}" refused (${r})`);
    return r;
  }
  async init() {
    // as gdb begins: what the server has, which also has it catch the
    // machine's halts for this client (dbg-server.js, D5)
    this.supported = await this.w.request('qSupported:qC4+');
    await this.w.request('QStartNoAckMode');
    this.w.framer.acks = false;
    this.info = kv(await this.req('qC4.Info'));
    this.info.cpus = parseInt(this.info.cpus || '1', 16);
    this.W = parseInt(this.info.word || '4', 16);      // bytes a word: 4, or 8 on c4pc's 64-bit machine
    this.regNames = (await this.req('qC4.Regs')).split(',');
    try {
      const im = kv(await this.req('qC4.Image'));
      this.image = { path: new TextDecoder().decode(hexBytes(im.path)), code: parseInt(im.code, 16), data: parseInt(im.data, 16) };
    } catch { this.image = null; }
    this.lastStop = parseStop(await this.req('?'));
    return this;
  }
  async select(cpu) { if (cpu !== this.cpu) { await this.req(`Hg${(cpu + 1).toString(16)}`); this.cpu = cpu; } }
  async regs() {
    const g = await this.req('g');
    const r = {};
    let i = 0;
    for (const n of this.regNames) {
      if (n === 'cycle') { r.cycle = (le32(g, i) >>> 0) + (le32(g, i + 8) >>> 0) * 4294967296; i += 16; }
      else { r[n] = leWord(hexBytes(g.substr(i, 2 * this.W)), 0, this.W); i += 2 * this.W; }
    }
    return r;
  }
  async setReg(name, v) {
    const n = this.regNames.indexOf(name);
    if (n < 0) throw new Error(`no register ${name}`);
    let b = '';
    for (let k = 0, x = v; k < this.W; k++, x = Math.floor(x / 256)) b += (((x % 256) + 256) % 256).toString(16).padStart(2, '0');
    await this.req(`P${n.toString(16)}=${b}`);
  }
  async read(addr, n) { return hexBytes(await this.req(`m${(addr >>> 0).toString(16)},${n.toString(16)}`)); }
  async word(addr) { return leWord(await this.read(addr, this.W), 0, this.W); }
  async write(addr, bytes) { await this.req(`M${(addr >>> 0).toString(16)},${bytes.length.toString(16)}:${[...bytes].map(x => x.toString(16).padStart(2, '0')).join('')}`); }
  async breakAt(addr, cond = {}) {
    let p = `qC4.Break:${(addr >>> 0).toString(16)}`;
    for (const [k, v] of Object.entries(cond)) p += `;${k}=${(v >>> 0).toString(16)}`;
    return parseInt(await this.req(p), 16);
  }
  async del(id) { try { await this.req(`qC4.Delete:${id.toString(16)}`); return true; } catch { return false; } }
  // a watchpoint on physical memory: kind w, r or a; cond { cpu, task, ignore, log }
  async watchAt(addr, len, kind, cond = {}) {
    let p = `qC4.Watch:${(addr >>> 0).toString(16)},${len.toString(16)},${kind}`;
    for (const [k, v] of Object.entries(cond)) p += `;${k}=${(v >>> 0).toString(16)}`;
    return parseInt(await this.req(p), 16);
  }
  async watches() {
    const r = await this.req('qC4.Watches');
    if (r === 'l') return [];
    return r.split(';').map(x => { const [id, addr, len, kind, hits] = x.split(','); return { id: parseInt(id, 16), addr: parseInt(addr, 16) | 0, len: parseInt(len, 16), kind, hits: parseInt(hits, 16) }; });
  }
  async setCatches(names) { await this.req(`qC4.Catch:${names.join(',')}`); }
  async catches() { const r = await this.req('qC4.Catches'); return r ? r.split(',') : []; }
  // the current CPU's ring, newest first: [{ from, to }]
  async ring() {
    const r = await this.req('qC4.Ring');
    if (r === 'l') return [];
    return r.split(';').map(x => { const [a, b] = x.split(',').map(y => parseInt(y, 16) | 0); return { from: a, to: b }; });
  }
  // a task's virtual address's physical one, through its directory; -1 if none
  async phys(dir, va) { try { return parseInt(await this.req(`qC4.Phys:${(dir >>> 0).toString(16)},${(va >>> 0).toString(16)}`), 16) | 0; } catch { return -1; } }
  async breaks() {
    const r = await this.req('qC4.Breaks');
    if (r === 'l') return [];
    return r.split(';').map(x => { const [id, addr, hits] = x.split(',').map(y => parseInt(y, 16)); return { id, addr: addr | 0, hits }; });
  }
  async cont() { this.lastStop = parseStop(await this.w.request('c')); this.cpu = this.lastStop.cpu ?? this.cpu; return this.lastStop; }
  async stepi() { this.lastStop = parseStop(await this.req('s')); return this.lastStop; }
  async threads() { return (await this.req('qfThreadInfo')).slice(1).split(',').map(t => parseInt(t, 16) - 1); }
  // each CPU's state (run, wait, sleep, halt, off; busy: it did not stop), or null from an engine without qC4.Cpus
  async cpuStates() { const r = await this.req('qC4.Cpus'); return r ? r.split(',') : null; }
}

// ---- a program: an image where it was loaded -------------------------
export class Program {
  constructor(bytes, codeBase, dataBase, path) {
    this.path = path;
    this.img = readC4r(bytes);
    this.W = this.img.wordBits / 8;                  // the image's word: 4 or 8 bytes
    this.an = analyse(this.img);
    this.base = codeBase;
    this.dataBase = dataBase;
    this.code = this.img.code;
    this.map = this.img.smap && !this.img.smap.unknown ? this.img.smap : null;
    this.rows = this.map ? this.map.rows : [];
    this.files = this.map ? this.map.files : [];
    this.funcs = this.an.funcs;
    this.starts = new Set(this.funcs.map(f => f.start));
    // the variables (SVAR, c4lc -g since D10): a function's start -> its
    // parameters and locals, { name, off (words from bp), kind (0 a
    // parameter, 1 a local, 2 a block's), type, bytes (0: a word) }
    const sv = this.img.svar && !this.img.svar.unknown ? this.img.svar.funcs : [];
    this.svars = new Map(sv.map(f => [f.start, f.vars]));
  }
  varsOf(func) { return func ? this.svars.get(func.start) || null : null; }
  off(addr) { return Math.floor((addr - this.base) / this.W); }
  addr(off) { const a = this.base + off * this.W; return this.W === 4 ? a | 0 : a; }
  contains(addr) { const o = this.off(addr); return addr >= this.base && o >= 0 && o < this.code.length; }
  funcAt(off) {
    let lo = 0, hi = this.funcs.length - 1, b = null;
    while (lo <= hi) { const m = (lo + hi) >> 1; if (this.funcs[m].start <= off) { b = this.funcs[m]; lo = m + 1; } else hi = m - 1; }
    return b && off < b.end ? b : null;
  }
  rowAt(off) {
    let lo = 0, hi = this.rows.length - 1, b = -1;
    while (lo <= hi) { const m = (lo + hi) >> 1; if (this.rows[m].off <= off) { b = m; lo = m + 1; } else hi = m - 1; }
    return b;
  }
  // what is at addr: its function, file and line, and whether a row starts there
  where(addr) {
    if (!this.contains(addr)) return { func: null, file: null, line: 0, off: -1 };
    const off = this.off(addr), func = this.funcAt(off), k = this.rowAt(off);
    const row = k >= 0 ? this.rows[k] : null;
    return { func, off, file: row && this.files[row.file] ? this.files[row.file].path : null,
             line: row ? row.line : 0, rowStart: !!row && row.off === off };
  }
  fileMatches(path, spec) { return path === spec || path.endsWith('/' + spec); }
  // a line's breakpoint addresses: in each function, its first row there
  lineAddrs(spec, line) {
    const per = new Map();
    for (const r of this.rows) {
      if (r.line !== line || !this.fileMatches(this.files[r.file].path, spec)) continue;
      const f = this.funcAt(r.off);
      const key = f ? f.start : -1;
      if (!per.has(key) || per.get(key) > r.off) per.set(key, r.off);
    }
    return [...per.values()].map(o => this.addr(o));
  }
  funcNamed(name) { return this.funcs.filter(f => f.name === name || f.aliases.includes(name)); }
  // past the function's ENT: where its frame is made, as gdb skips a prologue
  bodyAddr(f) { return this.addr(this.code[f.start] === OP.ENT ? f.start + 2 : f.start); }
  global(name) {
    const g = this.an.globals.find(x => x.name === name);
    return g ? this.dataBase + g.off : null;
  }
  insnAt(off) { return this.an.insns.find(i => i.off === off) || null; }
}

// ---- the session: gdb's commands ------------------------------------
export class Session {
  // print(line); source(path) -> text or null (may be async). An OS layer
  // (dbg-c4ix.mjs's C4ix) may be given as os: then user mode's addresses
  // are its tasks' programs, read through their page tables.
  constructor(target, prog, { print, source, os }) {
    this.t = target; this.p = prog; this.print = print; this.source = source || (() => null);
    this.os = os || null;
    this.srcCache = new Map();
    this.names = new Map();          // our breakpoint numbers -> [{ id, addr, prog, space }] or { pending }
    this.nextNo = 1;
    this.lastFunc = null;
    this.listAt = null;
    this.hooks = new Map();          // server id -> what a stop there means (C4IX's c4ix_dbg_loaded)
    this.watchNo = new Map();        // server id of a watchpoint -> our number
    this.logs = [];                  // tracepoints' hits, printed as they come
    target.w.onLog = x => { this.logs.push(x); this.printLog(x); };
  }

  // ---- C4IX: the hooks, set once the kernel is known -------------------
  async setOs(os) {
    this.os = os;
    if (!os) return;
    for (const f of this.p.funcNamed('c4ix_dbg_loaded'))
      this.hooks.set(await this.t.breakAt(this.p.addr(f.start)), 'loaded');
  }
  // a stop at a hook: a program is in place, for the breakpoints that wait
  async onHook(kind) {
    const r = await this.t.regs();
    if (kind !== 'loaded') return;
    const t = await this.os.task(await this.t.word(r.sp + this.t.W));    // its argument, before its ENT
    if (t.exe && this.os.need) await this.os.need(t.exe);
    const prog = t.exe && t.code ? this.os.program(t.exe, t.code) : null;
    if (!prog) return;
    for (const [no, b] of this.names) {
      if (!b.pending) continue;
      const found = this.inProg(prog, b.pending.spec);
      for (const a of found) {
        const id = await this.t.breakAt(a, { space: 1, ...(b.pending.task !== undefined ? { task: b.pending.task } : {}),
                                             ...(b.pending.cpu !== undefined ? { cpu: b.pending.cpu } : {}) });
        b.locs.push({ id, addr: a, prog, space: 'u' });
        const w = prog.where(a);
        this.print(`Breakpoint ${no} at ${hx(a)}` + (w.file ? `: file ${w.file}, line ${w.line}.` : '.') + ` [task ${t.id} ${t.name}]`);
      }
    }
  }
  // continue, through the hooks' stops
  async cont() {
    for (;;) {
      const st = await this.t.cont();
      if (this.os && !st.exited) await this.os.refresh();
      if (st.reason === 'bp' && this.hooks.has(st.id)) { await this.onHook(this.hooks.get(st.id)); continue; }
      if (!st.exited) await this.moved();
      return st;
    }
  }
  // a watchpoint set on a task's address: is its page still where it was?
  // Watchpoints stay on the physical word (plan 2.5); swap may have moved
  // the task's page meanwhile, and then this says so
  async moved() {
    for (const [no, b] of this.names) {
      const w = b.watch;
      if (!w || w.va === undefined) continue;
      const pa = await this.t.phys(w.dir, w.va);
      if (pa === w.pa || pa === w.moved) continue;
      w.moved = pa;
      this.print(pa < 0 ? `[watchpoint ${no}: task ${w.task}'s ${hx(w.va)} is out of memory now (swapped out); still watching ${hx(w.pa)}]`
                        : `[watchpoint ${no}: task ${w.task}'s ${hx(w.va)} has moved to ${hx(pa)}; still watching ${hx(w.pa)}]`);
    }
  }
  async stepi() {
    const st = await this.t.stepi();
    if (this.os && !st.exited) await this.os.refresh();
    return st;
  }

  // ---- where things are ------------------------------------------------
  // what is at pc for a CPU in mode with registers r: its program, the
  // line, the breakpoint space, and the page directory its memory needs
  async at(pc, mode, r) {
    if (this.os && mode && r.ptbr) {
      const prog = await this.os.programAt(pc, r.task, r.ptbr);
      return { prog, w: prog ? prog.where(pc) : NOWHERE, space: 'u', dir: r.ptbr };
    }
    return { prog: this.p, w: this.p.where(pc), space: 'k', dir: this.os ? r.udir : 0 };
  }
  async here() { const r = await this.t.regs(); return { r, ...(await this.at(r.pc, r.mode, r)) }; }
  async word(a, dir) { return this.os ? this.os.word(a, dir) : this.t.word(a); }
  async read(a, n, dir) { return this.os ? this.os.read(a, n, dir) : this.t.read(a, n); }
  opAt(prog, pc) { return prog && prog.contains(pc) ? prog.code[prog.off(pc)] : -1; }
  async taskName(r) {
    if (!this.os || r.task < 0) return '';
    const t = await this.os.taskById(r.task);
    return t ? ` [task ${t.id} ${t.name}]` : ` [task ${r.task}]`;
  }

  async lines(path) {
    if (!this.srcCache.has(path)) {
      const t = await this.source(path);
      this.srcCache.set(path, t == null ? null : t.split('\n'));
    }
    return this.srcCache.get(path);
  }
  async srcLine(path, n) {
    const l = path ? await this.lines(path) : null;
    return l && n >= 1 && n <= l.length ? `${n}\t${l[n - 1]}` : `${n}\tin ${path || '??'}`;
  }

  // An expression: $reg, a number, a function or a global, +/- a number
  async value(expr) {
    const m = /^\s*(\S+?)\s*(?:([+-])\s*(\S+))?\s*$/.exec(expr);
    if (!m) throw new Error(`cannot read "${expr}"`);
    const one = async s => {
      if (s[0] === '$') { const r = await this.t.regs(); if (!(s.slice(1) in r)) throw new Error(`no register ${s}`); return r[s.slice(1)]; }
      if (/^-?(0x[0-9a-f]+|\d+)$/i.test(s)) return Number(s) | 0;
      // a parameter or local of the innermost frame (SVAR): its value
      const lv = await this.localVar(s);
      if (lv && lv.value !== null) return lv.value;
      const { prog } = await this.here();
      for (const p of prog && prog !== this.p ? [prog, this.p] : [this.p]) {
        const f = p.funcNamed(s);
        if (f.length) return p.addr(f[0].start);
        const g = p.global(s);
        if (g !== null && p === this.p) return g;
      }
      throw new Error(`no symbol "${s}"`);
    };
    let v = await one(m[1]);
    if (m[2]) v = m[2] === '+' ? v + await one(m[3]) : v - await one(m[3]);
    return v | 0;
  }

  // a spec's addresses in one program: FILE:LINE, FILE:FUNC, FUNC
  inProg(prog, spec) {
    const fl = /^(.+):(\d+)$/.exec(spec);
    if (fl) return prog.lineAddrs(fl[1], +fl[2]);
    const ff = /^(.+):([A-Za-z_$][\w$]*)$/.exec(spec);
    if (ff) {
      if (!prog.map) return [];
      const starts = new Set(prog.map.funcs.filter(f => f.name === ff[2] && prog.files[f.file] && prog.fileMatches(prog.files[f.file].path, ff[1])).map(f => f.start));
      return prog.funcs.filter(f => starts.has(f.start)).map(x => prog.bodyAddr(x));
    }
    return prog.funcNamed(spec).map(x => prog.bodyAddr(x));
  }
  // a location for break: [{ addr, prog, space }]. FILE:LINE, LINE (in the
  // current file), FUNC, *ADDR; in the kernel (or the bare program) and,
  // under C4IX, in every task's program
  async locate(spec) {
    const h = await this.here();
    if (spec[0] === '*') return [{ addr: await this.value(spec.slice(1)), prog: h.prog, space: h.space }];
    if (/^\d+$/.test(spec)) {
      if (!h.w.file) throw new Error('no current file: give FILE:LINE');
      return h.prog.lineAddrs(h.w.file, +spec).map(addr => ({ addr, prog: h.prog, space: h.space }));
    }
    const out = this.inProg(this.p, spec).map(addr => ({ addr, prog: this.p, space: 'k' }));
    if (this.os) for (const { prog } of await this.os.programs())
      for (const addr of this.inProg(prog, spec)) if (!out.some(o => o.addr === addr && o.space === 'u')) out.push({ addr, prog, space: 'u' });
    return out;
  }

  describe(addr, prog = this.p) {
    const w = prog ? prog.where(addr) : NOWHERE;
    if (!w.func) return `${hx(addr)} in ??`;
    return `${w.func.name} () at ${w.file || '??'}:${w.line}`;
  }

  // what wrote (or read) at a watchpoint, or did what a catch caught: an
  // instruction, named, where it is; or what the server says it was
  async writer(st) {
    const r = await this.t.regs();
    const c = await this.at(st.wpc, r.mode, r);
    const op = this.opAt(c.prog, st.wpc);
    const name = st.how || (op >= 0 ? opName(op) : 'the instruction');
    return `${name} at ${hx(st.wpc)}${c.w.func ? ` in ${c.w.func.name} () at ${c.w.file || '??'}:${c.w.line}` : ''}`;
  }
  async printLog(x) {
    const no = this.watchNo.get(x.id) || [...this.names].find(([, b]) => b.locs && b.locs.some(l => l.id === x.id))?.[0] || '?';
    const where = x.addr !== undefined ? `${x.acc === 'r' ? 'read' : 'wrote'} ${hx(x.addr)}: ${valueHex(x.old)} -> ${valueHex(x.now)}` : `at ${hx(x.pc)}`;
    // the callers, as backtrace names them, to main
    const names = [];
    for (const a of x.bt) {
      const w = this.p.where(a - this.t.W);
      names.push(w.func ? w.func.name : hx(a));
      if (!w.func || w.func.name === 'main') break;
    }
    const bt = names.join(' < ');
    this.print(`[trace ${no}] cpu ${x.cpu}${x.task >= 0 ? ` task ${x.task}` : ''} cycle ${x.cycle}: ${where}${bt ? `  (${bt})` : ''}`);
  }
  async showStop(st, why = '') {
    if (st.exited) { this.print(`[the machine ended, status ${st.status}]`); return; }
    const { r, prog, w } = await this.here();
    let head = '';
    if (st.reason === 'watch') {
      const no = this.watchNo.get(st.id) || '?';
      const n = st.len <= 8 ? `${st.len} bytes` : `${st.len} bytes, the first 8 shown`;
      this.print(`\nWatchpoint ${no}: ${hx(st.addr)} (${n}) ${st.acc === 'r' ? 'read' : 'written'} by ${await this.writer(st)}`);
      this.print(st.acc === 'r' ? `Value = ${valueHex(st.now)}` : `Old value = ${valueHex(st.old)}\nNew value = ${valueHex(st.now)}`);
      head = '';
    } else if (st.reason === 'catch') {
      const ring = await this.t.ring();
      const from = ring.length ? ring[0].from : st.wpc;
      const text = {
        wild: async () => `a jump to ${hx(st.addr)}, the null guard, from ${await this.writer({ wpc: from })}`,
        guard: async () => `the boot stack's guard: ${hx(st.addr)}, by ${await this.writer(st)}`,
        tlev: async () => `a TLEV at ${hx(st.addr)} that restores its own address`,
        rom: async () => `a store to ROM ${hx(st.addr)} by ${await this.writer(st)}`,
        dbg: async () => `DBG at ${hx(st.addr)}`,
      }[st.catch];
      this.print(`\nCaught ${text ? await text() : st.catch}.`);
    } else if (st.reason === 'bp' && st.id) {
      const no = [...this.names].find(([, b]) => b.locs && b.locs.some(l => l.id === st.id));
      head = `\n${no ? 'Breakpoint ' + no[0] : 'Stopped'}, `;
    } else if (st.reason === 'pause') head = '\nPaused, ';
    else if (why === 'step' && w.func === this.lastFunc) head = null;
    const task = await this.taskName(r);
    if (!w.func) this.print(`${head || ''}${hx(r.pc)} in ??${prog ? '' : ` (${r.mode ? 'user' : 'kernel'} mode, no program known here)`}${task}`);
    else {
      if (head !== null) this.print(`${head}${w.func.name} () at ${w.file || '??'}:${w.line}${task}`);
      if (w.file && w.line) this.print(await this.srcLine(w.file, w.line));
      else this.print(`${hx(r.pc)} in ${w.func.name}`);
    }
    this.lastFunc = w.func;
  }

  // ---- variables (SVAR, D10) ----
  // A frame's parameters and locals as its image names them, with their
  // values: [{ name, kind, type, addr, text, value }], or null when the
  // image has none for it (not compiled -g by c4lc). FR is one of
  // backtrace's frames, FIRST whether it is the innermost, R the
  // registers. The innermost frame before its ENT has no frame yet: its
  // parameters are found from sp, and its locals are not there.
  async frameVars(fr, first, r) {
    if (!fr || fr.trap || !fr.func || !fr.prog) return null;
    const vs = fr.prog.varsOf(fr.func);
    if (!vs) return null;
    const W = this.t.W;
    const entry = first && fr.off === fr.func.start;
    const base = entry ? r.sp - W : fr.bp;
    const { dir } = await this.at(fr.pc, fr.mode, r);
    const out = [];
    for (const v of vs) {
      const addr = W === 4 ? (base + v.off * W) | 0 : base + v.off * W;
      if (entry && v.kind !== 0) { out.push({ ...v, addr, text: '<not made yet: the function has not entered>', value: null }); continue; }
      let got;
      try { got = await this.varValue(v, addr, dir); } catch (e) { got = { text: `<${e.message}>`, value: null }; }
      out.push({ ...v, addr, ...got });
    }
    return out;
  }
  // a variable's value, as its type has it: { text, value (a word, or null) }
  async varValue(v, addr, dir) {
    const W = this.t.W, ty = v.type;
    const arr = /\[(\d+)\]$/.exec(ty);
    const agg = !!arr || (/^struct\b/.test(ty) && !ty.endsWith('*')) || ty === 'array';
    if (agg) {
      const n = Math.min(v.bytes || W, 64);
      const b = await this.read(addr, n, dir);
      if (arr && /^(unsigned |signed )?char\[/.test(ty)) {
        const z = b.indexOf(0);
        const s = [...b.subarray(0, z < 0 ? b.length : z)].map(c => c >= 32 && c < 127 && c !== 34 && c !== 92 ? String.fromCharCode(c) : `\\x${c.toString(16).padStart(2, '0')}`).join('');
        return { text: `"${s}"${z < 0 && v.bytes > n ? '...' : ''}`, value: null };
      }
      return { text: `{${v.bytes || W} bytes: ${[...b].map(x => x.toString(16).padStart(2, '0')).join(' ')}${v.bytes > n ? ' ...' : ''}}`, value: null };
    }
    if (v.bytes === 8 && W === 4) {
      const b = await this.read(addr, 8, dir);
      const dv = new DataView(b.buffer, b.byteOffset, 8);
      if (ty === 'double') return { text: String(dv.getFloat64(0, true)), value: null };
      return { text: (/^unsigned/.test(ty) ? dv.getBigUint64(0, true) : dv.getBigInt64(0, true)).toString(), value: null };
    }
    const w = await this.word(addr, dir);
    if (ty.endsWith('*') || ty === 'function') return { text: hx(w), value: w };
    if (ty === 'char' || /^(unsigned |signed )char$/.test(ty)) {
      const c = ty === 'signed char' ? (w << 24) >> 24 : w & 255;
      return { text: `${c} '${c >= 32 && c < 127 ? String.fromCharCode(c) : `\\x${(c & 255).toString(16).padStart(2, '0')}`}'`, value: c };
    }
    if (ty === 'float' && W === 4) return { text: String(new Float32Array(new Int32Array([w]).buffer)[0]), value: w };
    if (ty === 'double') return { text: String(new Float64Array(new BigInt64Array([BigInt(w)]).buffer)[0]), value: w };
    if (/^unsigned (int|long)$/.test(ty) || ty === 'size_t') return { text: String(W === 4 ? w >>> 0 : w), value: w };
    if (/^(unsigned short)$/.test(ty)) return { text: String(w & 65535), value: w & 65535 };
    if (ty === 'short') return { text: String((w << 16) >> 16), value: (w << 16) >> 16 };
    if (ty === '_Bool') return { text: w ? 'true' : 'false', value: w };
    return { text: String(w), value: w };
  }
  // the innermost frame's variable NAME, or null
  async localVar(name) {
    if (!/^[A-Za-z_]\w*$/.test(name)) return null;
    const r = await this.t.regs();
    const c = await this.at(r.pc, r.mode, r);
    if (!c.w.func) return null;
    const vs = await this.frameVars({ pc: r.pc, bp: r.bp, mode: r.mode, prog: c.prog, ...c.w }, true, r);
    return vs ? vs.find(v => v.name === name) || null : null;
  }

  // the frames, innermost first: { pc, bp, mode, func, file, line, args },
  // and { trap } where a trap interrupted what is under it
  async backtrace(max = 64) {
    const r = await this.t.regs(), W = this.t.W;
    let pc = r.pc, bp = r.bp, sp = r.sp, mode = r.mode, fresh = true;
    const out = [];
    for (let k = 0; out.length < max && k < 4 * max; k++) {
      const c = await this.at(fresh ? pc : pc - W, mode, r);
      const fr = { pc, bp, mode, prog: c.prog, ...c.w, args: [] };
      out.push(fr);
      if (!c.w.func) break;
      let ret, nbp, argBase;
      if (fresh && c.w.off === c.w.func.start) { ret = await this.word(sp, c.dir); nbp = bp; argBase = sp + W; }
      else { nbp = await this.word(bp, c.dir); ret = await this.word(bp + W, c.dir); argBase = bp + 2 * W; }
      fresh = false;
      // a trap handler's frame (c4m.js trap): it returns to TLEV, and the
      // frame holds what was interrupted -- pc, sp, bp, a, the mode
      if (this.os && ret === TLEV_ADDR) {
        const ipc = await this.t.word(bp + 2 * W), isp = await this.t.word(bp + 3 * W);
        const ibp = await this.t.word(bp + 4 * W), imode = await this.t.word(bp + 6 * W);
        out.push({ trap: true, pc: ipc, mode: imode });
        pc = ipc; sp = isp; bp = ibp; mode = imode; fresh = true;
        continue;
      }
      // the caller's ADJ after its call says how many arguments there were
      if (ret >= 0x1000) {
        const rc = await this.at(ret, mode, r);
        if (await this.word(ret, rc.dir) === OP.ADJ) {
          const n = Math.max(0, Math.min(await this.word(ret + W, rc.dir), 16));
          for (let i = n - 1; i >= 0; i--) fr.args.push(await this.word(argBase + W * i, c.dir));
        }
      }
      if (c.w.func.name === 'main') break;
      pc = ret; bp = nbp;
    }
    return out;
  }

  // run until the frame whose bp the caller has returns to ret: in user
  // mode, the same task's
  async runTo(ret, bpMin, c, r) {
    const cond = { temp: 1, bpmin: bpMin, cpu: this.t.cpu };
    if (c && c.space === 'u') { cond.space = 1; if (r.task >= 0) cond.task = r.task; delete cond.cpu; }
    const id = await this.t.breakAt(ret, cond);
    const st = await this.cont();
    const ours = st.reason === 'bp' && st.id === id;
    if (!ours) await this.t.del(id);
    return { st, ours };
  }
  // a step from user mode that a trap took into the kernel (a syscall, an
  // interrupt): on to where it goes back, in the same task
  async backToUser(r0) {
    const r = await this.t.regs();
    if (!this.os || !r0.mode || r.mode) return null;
    const ipc = await this.t.word(r.bp + 2 * this.t.W);
    const id = await this.t.breakAt(ipc, { temp: 1, space: 1, ...(r0.task >= 0 ? { task: r0.task } : {}) });
    const st = await this.cont();
    if (!(st.reason === 'bp' && st.id === id)) { await this.t.del(id); return st; }
    return null;
  }

  // step and next: an instruction at a time until a new line starts
  async lineStep(over) {
    const h0 = await this.here();
    if (!h0.prog) throw new Error('no program known here: stepi steps instructions');
    let lastPc = h0.r.pc;
    for (let n = 0; n < 1e6; n++) {
      const r = await this.t.regs();
      const c = await this.at(r.pc, r.mode, r);
      const op = this.opAt(c.prog, r.pc);
      let st = await this.stepi();
      if (st.exited || st.reason === 'bp') return st;
      const away = await this.backToUser(r);
      if (away) return away;
      let r2 = await this.t.regs();
      let c2 = await this.at(r2.pc, r2.mode, r2);
      if (CALLS.has(op) && r2.mode === r.mode && (!c2.prog || c2.prog !== c.prog || c.prog.starts.has(c.prog.off(r2.pc)))) {
        if (over || !c2.w.func || !c2.prog.map) {
          const { st: s2, ours } = await this.runTo(await this.word(r2.sp, c2.dir), r2.bp, c2, r2);
          if (!ours) return s2;
          r2 = await this.t.regs();
          c2 = await this.at(r2.pc, r2.mode, r2);
        } else {
          if (this.opAt(c2.prog, r2.pc) === OP.ENT) st = await this.stepi();
          return st;
        }
      }
      if (!c2.w.func) return st;                    // out of the program: its boot code
      const w = c2.w;
      if (w.line && w.rowStart && (w.line !== h0.w.line || w.func !== h0.w.func || r2.pc <= lastPc)) return st;
      lastPc = r2.pc;
    }
    return this.t.lastStop;
  }

  async finish() {
    const { r, w, dir, space } = await this.here();
    if (!w.func) throw new Error('not in a function of a program');
    let ret, bpMin;
    if (w.off === w.func.start) { ret = await this.word(r.sp, dir); bpMin = r.bp; }
    else { ret = await this.word(r.bp + this.t.W, dir); bpMin = await this.word(r.bp, dir); }
    this.print(`Run till exit from ${w.func.name} ()`);
    const { st, ours } = await this.runTo(ret, bpMin, { space }, r);
    if (ours) {
      const a = (await this.t.regs()).a;
      await this.showStop({ reason: 'finish' });
      this.print(`Value returned in a = ${a} (${hxs(a)})`);
    } else await this.showStop(st);
    return st;
  }

  async disas(spec) {
    const h = await this.here();
    const loc = spec ? (await this.locate(spec))[0] : { addr: h.r.pc, prog: h.prog };
    const p = loc && loc.prog;
    const f = p && p.funcAt(p.off(loc.addr));
    if (!f) throw new Error(`no function at ${hx(loc ? loc.addr : h.r.pc)}`);
    this.print(`Dump of ${f.name}:`);
    for (const ins of p.an.insns) {
      if (ins.off < f.start || ins.off >= f.end) continue;
      const a = p.addr(ins.off);
      let arg = hasOperand(ins.op) ? ` ${ins.arg}` : '';
      if (JUMPS.has(ins.op)) {
        const to = p.addr(ins.arg), g = p.funcAt(ins.arg);
        arg = ` ${hx(to)}${g ? ` <${g.name}+${(ins.arg - g.start) * p.W}>` : ''}`;
      }
      this.print(`${a === h.r.pc ? '=> ' : '   '}${hx(a)} <+${(ins.off - f.start) * p.W}>:\t${opName(ins.op)}${arg}`);
    }
  }

  async exec(line) {
    // x/4x and p/x: the format is the argument's
    const [cmd, ...rest] = line.trim().replace(/^(\w+)\//, '$1 /').split(/\s+/);
    const arg = rest.join(' ');
    if (!cmd) return true;
    switch (cmd) {
      case 'b': case 'break': case 'tb': case 'tbreak': {
        // LOC [task EXPR] [cpu N]: stops only for that task, only on that CPU
        const m = /^(.*?)((?:\s+(?:task|cpu)\s+\S+)*)$/.exec(arg);
        const spec = m[1], conds = m[2].trim().split(/\s+/);
        let task, cpu;
        for (let i = 0; i + 1 < conds.length; i += 2) {
          if (conds[i] === 'task') task = await this.value(conds[i + 1]);
          else cpu = Number(conds[i + 1]);
        }
        if (!spec) throw new Error('break where?');
        const temp = cmd[0] === 't';
        const locs = await this.locate(spec);
        const no = this.nextNo++;
        const b = { locs: [] };
        this.names.set(no, b);
        if (!locs.length) {
          if (!this.os || spec[0] === '*') { this.names.delete(no); this.nextNo--; throw new Error(`no code at ${spec}`); }
          b.pending = { spec, task, cpu };
          this.print(`Breakpoint ${no} (${spec}) pending: set when a program that has it starts.`);
          return true;
        }
        for (const l of locs) {
          const cond = { ...(temp ? { temp: 1 } : {}), ...(l.space === 'u' ? { space: 1 } : {}), ...(task !== undefined ? { task } : {}),
                         ...(cpu !== undefined ? { cpu } : {}) };
          b.locs.push({ id: await this.t.breakAt(l.addr, cond), addr: l.addr, prog: l.prog, space: l.space });
          const w = l.prog.where(l.addr);
          this.print(`${temp ? 'Temporary breakpoint' : 'Breakpoint'} ${no} at ${hx(l.addr)}` + (w.file ? `: file ${w.file}, line ${w.line}.` : '.') +
            (l.space === 'u' ? ` (${l.prog.guest || l.prog.path})` : ''));
        }
        return true;
      }
      case 'd': case 'delete': {
        const nos = arg ? arg.split(/\s+/).map(Number) : [...this.names.keys()];
        for (const no of nos) {
          const b = this.names.get(no);
          if (b) for (const l of b.locs) await this.t.del(l.id);
          if (b && b.watch) this.watchNo.delete(b.watch.id);
          this.names.delete(no);
        }
        return true;
      }
      // watch EXPR [len N] [task N] [cpu N] [phys] [log]: a word (or N bytes)
      // of memory; in user mode the stopped task's address, else physical
      case 'watch': case 'rwatch': case 'awatch': {
        const words = arg.split(/\s+/).filter(Boolean);
        let len = this.t.W, phys = false, log = false;
        const cond = {}, expr = [];
        for (let i = 0; i < words.length; i++) {
          const k = words[i];
          if (k === 'len' && i + 1 < words.length) len = Number(words[++i]);
          else if (k === 'task' && i + 1 < words.length) cond.task = await this.value(words[++i]);
          else if (k === 'cpu' && i + 1 < words.length) cond.cpu = Number(words[++i]);
          else if (k === 'phys') phys = true;
          else if (k === 'log') log = true;
          else expr.push(k);
        }
        if (!expr.length) throw new Error(`${cmd} what?`);
        // a variable of the frame (SVAR) is watched where it is, not at its value
        const wv = expr.length === 1 ? await this.localVar(expr[0]) : null;
        let addr = wv ? wv.addr : await this.value(expr.join(' ').replace(/^\*/, ''));
        const r = await this.t.regs();
        let note = '', va;
        if (!phys && this.os && r.mode && r.ptbr) {
          const pa = await this.t.phys(r.ptbr, addr);
          if (pa < 0) throw new Error(`${hx(addr)} is not in memory in this task (swapped out, or not mapped)`);
          note = ` (task ${r.task}'s ${hx(addr)})`;
          va = addr;
          addr = pa;
        }
        if (log) cond.log = 1;
        const kind = cmd === 'rwatch' ? 'r' : cmd === 'awatch' ? 'a' : 'w';
        const id = await this.t.watchAt(addr, len, kind, cond);
        const no = this.nextNo++;
        this.names.set(no, { locs: [{ id, addr, prog: null, space: 'p' }],
                             watch: { id, kind, len, ...(va !== undefined ? { va, dir: r.ptbr, task: r.task, pa: addr } : {}) } });
        this.watchNo.set(id, no);
        this.print(`${log ? 'Tracepoint' : { w: 'Watchpoint', r: 'Read watchpoint', a: 'Access watchpoint' }[kind]} ${no}: ${hx(addr)}, ${len} bytes${note}`);
        return true;
      }
      // trace LOC: a breakpoint that logs each hit and never stops
      case 'trace': {
        if (!arg) throw new Error('trace where?');
        const locs = await this.locate(arg);
        if (!locs.length) throw new Error(`no code at ${arg}`);
        const no = this.nextNo++;
        const b = { locs: [] };
        this.names.set(no, b);
        for (const l of locs) {
          b.locs.push({ id: await this.t.breakAt(l.addr, { log: 1, ...(l.space === 'u' ? { space: 1 } : {}) }), addr: l.addr, prog: l.prog, space: l.space });
          this.print(`Tracepoint ${no} at ${hx(l.addr)}: ${this.describe(l.addr, l.prog)}`);
        }
        return true;
      }
      // catch [wild guard tlev rom dbg | all | none]: which of the machine's
      // halts (and DBG) stop instead
      case 'catch': {
        const all = ['wild', 'guard', 'tlev', 'rom', 'dbg'];
        if (rest.length) {
          const names = rest[0] === 'all' ? all : rest[0] === 'none' ? [] : rest;
          for (const n of names) if (!all.includes(n)) throw new Error(`no catch ${n} (${all.join(' ')})`);
          await this.t.setCatches(names);
        }
        const now = await this.t.catches();
        this.print(`Catching: ${now.length ? now.join(' ') : 'nothing'}`);
        return true;
      }
      case 'c': case 'continue': case 'r': case 'run': await this.showStop(await this.cont()); return true;
      case 'si': case 'stepi': case 'ni': case 'nexti': {
        const n = Math.max(1, Number(arg) || 1);
        let st;
        for (let i = 0; i < n; i++) {
          const r = await this.t.regs(), c = await this.at(r.pc, r.mode, r);
          const op = this.opAt(c.prog, r.pc);
          st = await this.stepi();
          if (st.exited) break;
          if (cmd[0] === 'n' && CALLS.has(op)) {
            const r2 = await this.t.regs(), c2 = await this.at(r2.pc, r2.mode, r2);
            ({ st } = await this.runTo(await this.word(r2.sp, c2.dir), r2.bp, c2, r2));
          }
        }
        const { r, w } = await this.here();
        if (st.exited) await this.showStop(st);
        else this.print(`${hx(r.pc)}\t${w.func ? `${w.func.name}+${(w.off - w.func.start) * this.t.W}` : '??'}${w.line ? ` (${w.file}:${w.line})` : ''}`);
        return true;
      }
      case 's': case 'step': case 'n': case 'next': {
        const n = Math.max(1, Number(arg) || 1);
        for (let i = 0; i < n; i++) {
          const st = await this.lineStep(cmd[0] === 'n');
          await this.showStop(st, 'step');
          if (st.exited || st.reason === 'bp') break;
        }
        return true;
      }
      case 'fin': case 'finish': await this.finish(); return true;
      case 'bt': case 'backtrace': case 'where': {
        const fr = await this.backtrace(Number(arg) || 64);
        let i = 0;
        for (const f of fr) {
          if (f.trap) { this.print(`    <trap from ${f.mode ? 'user' : 'kernel'} mode at ${hx(f.pc)}>`); continue; }
          const args = f.args.length ? f.args.map(hxs).join(', ') : '';
          this.print(f.func ? `#${i}  ${i ? hx(f.pc) + ' in ' : ''}${f.func.name} (${args}) at ${f.file || '??'}:${f.line}`
                            : `#${i}  ${hx(f.pc)} in ??`);
          i++;
        }
        return true;
      }
      case 'i': case 'info': {
        const what = rest[0] || '';
        if (/^r(eg(isters)?)?$/.test(what)) {
          const r = await this.t.regs();
          for (const n of this.t.regNames) this.print(`${n.padEnd(10)}${n === 'cycle' ? r[n] : `${hx(r[n])}  ${r[n]}`}`);
        } else if (/^(b(reak(points)?)?|w(atch(points)?)?)$/.test(what)) {
          const live = new Map((await this.t.breaks()).map(b => [b.id, b]));
          for (const w of await this.t.watches()) live.set(w.id, w);
          this.print('Num  Address     Hits  What');
          for (const [no, b] of this.names) {
            if (b.pending && !b.locs.length) this.print(`${String(no).padEnd(5)}<pending>         ${b.pending.spec}`);
            for (const l of b.locs) {
              const x = live.get(l.id);
              if (!x) continue;
              const desc = b.watch ? `${{ w: 'watch', r: 'read watch', a: 'access watch' }[b.watch.kind]}, ${b.watch.len} bytes (physical)` : this.describe(x.addr, l.prog);
              this.print(`${String(no).padEnd(5)}${hx(x.addr)}  ${String(x.hits).padEnd(5)} ${desc}`);
            }
          }
        } else if (/^(args|locals)$/.test(what)) {
          // the innermost frame's parameters, or its locals (SVAR: c4lc -g)
          const r = await this.t.regs(), c = await this.at(r.pc, r.mode, r);
          const vs = c.w.func ? await this.frameVars({ pc: r.pc, bp: r.bp, mode: r.mode, prog: c.prog, ...c.w }, true, r) : null;
          if (!vs) { this.print('No variables known here (compile it -g with c4lc).'); return true; }
          const sel = vs.filter(v => what === 'args' ? v.kind === 0 : v.kind !== 0);
          if (!sel.length) this.print(what === 'args' ? 'No arguments.' : 'No locals.');
          for (const v of sel) this.print(`${v.name} = ${v.text}`);
        } else if (/^ring$/.test(what)) {
          const n = Number(rest[1]) || 16, ring = (await this.t.ring()).slice(0, n);
          const r = await this.t.regs();
          this.print(`The last ${ring.length} control transfers on CPU ${this.t.cpu}, newest first:`);
          for (let i = 0; i < ring.length; i++) {
            const e = ring[i], c = await this.at(e.from, r.mode, r), op = this.opAt(c.prog, e.from);
            const to = await this.at(e.to, r.mode, r);
            this.print(`#${String(i).padEnd(3)}${hx(e.from)} ${(op >= 0 ? opName(op) : '?').padEnd(5)} -> ${hx(e.to)}   ` +
              `${c.w.func ? c.w.func.name : '??'} -> ${to.w.func ? `${to.w.func.name}${to.w.line ? ` (${to.w.file}:${to.w.line})` : ''}` : '??'}`);
          }
        } else if (/^th(reads)?$/.test(what)) {
          const cur = this.t.cpu, states = await this.t.cpuStates();
          for (const c of await this.t.threads()) {
            const st = states ? states[c] : 'run', mark = c === cur ? '*' : ' ';
            if (st === 'off' || st === 'halt') { this.print(`${mark} CPU ${c}  ${st === 'off' ? 'off (never started)' : 'halted'}`); continue; }
            await this.t.select(c);
            const r = await this.t.regs(), h = await this.at(r.pc, r.mode, r);
            const how = st === 'run' ? '' : st === 'wait' ? '  (parked in CWAI)' : st === 'sleep' ? '  (asleep)' : '  (did not stop: as last seen)';
            this.print(`${mark} CPU ${c}  ${r.mode ? 'user  ' : 'kernel'} ${this.describe(r.pc, h.prog)}${await this.taskName(r)}${how}`);
          }
          await this.t.select(cur);
        } else if (/^tasks?$/.test(what)) {
          if (!this.os) throw new Error('no operating system known: info tasks is C4IX\'s');
          const r = await this.t.regs();
          this.print('  ID  PARENT  STATE     NAME            PROGRAM');
          for (const t of await this.os.tasks())
            this.print(`${t.id === r.task ? '*' : ' '}${String(t.id).padStart(3)}  ${String(t.parent).padStart(6)}  ${this.os.stateName(t.state).padEnd(8)}  ${t.name.padEnd(14)}  ${t.exe || '(kernel)'}`);
        } else if (/^sh(ared(library)?)?$/.test(what)) {
          if (!this.os) throw new Error('no operating system known: info sharedlibrary is C4IX\'s');
          this.print('Code (physical)  Words   Path                          Host file');
          for (const s of await this.os.shlibs()) {
            const im = this.os.image(s.path);
            this.print(`${hx(s.code)}       ${String(s.words).padEnd(7)} ${s.path.padEnd(30)} ${im ? im.path : '(not found)'}`);
          }
        } else if (what === 'line') {
          const h = await this.here();
          const l = rest.length > 1 ? (await this.locate(rest.slice(1).join(' ')))[0] : { addr: h.r.pc, prog: h.prog };
          this.print(this.describe(l.addr, l.prog));
        } else throw new Error(`info ${what}: not known`);
        return true;
      }
      case 'thread': { const c = Number(arg); await this.t.select(c); const r = await this.t.regs(); const h = await this.at(r.pc, r.mode, r); this.print(`[CPU ${c}] ${this.describe(r.pc, h.prog)}${await this.taskName(r)}`); return true; }
      case 'p': case 'print': {
        const m = /^(?:\/x\s*)?(.*)$/.exec(arg);
        const { dir } = await this.here();
        // a variable of the frame (SVAR) as its type shows it
        const lv = await this.localVar(m[1].trim());
        if (lv) { this.print(arg.startsWith('/x') && lv.value !== null ? hxs(lv.value) : lv.text); return true; }
        const v = await this.value(m[1].replace(/^\*/, ''));
        const val = arg.replace(/^\/x\s*/, '')[0] === '*' || (!m[1].startsWith('$') && this.p.global(m[1]) !== null) ? await this.word(v, dir) : v;
        this.print(arg.startsWith('/x') ? hxs(val) : `${val}`);
        return true;
      }
      case 'set': {
        const m = /^(?:var\s+)?\$(\w+)\s*=\s*(.+)$/.exec(arg);
        if (!m) throw new Error('set $REG = VALUE');
        await this.t.setReg(m[1], await this.value(m[2]));
        return true;
      }
      case 'x': {
        const m = /^\/(\d*)([xdsb]?)\s+(.+)$/.exec(arg) || ['', '1', 'x', arg];
        const n = Math.max(1, Number(m[1]) || 1), f = m[2] || 'x', at = await this.value(m[3]);
        const { dir } = await this.here();
        if (f === 's') {
          const b = await this.read(at, 256, dir);
          const e = b.indexOf(0);
          this.print(`${hx(at)}:\t"${new TextDecoder('latin1').decode(b.subarray(0, e < 0 ? 256 : e))}"`);
        } else if (f === 'b') {
          const b = await this.read(at, n, dir);
          for (let i = 0; i < n; i += 8) this.print(`${hx(at + i)}:\t${[...b.subarray(i, i + 8)].map(x => '0x' + x.toString(16).padStart(2, '0')).join('\t')}`);
        } else {
          const b = await this.read(at, 4 * n, dir);
          const w = i => b[i] | b[i + 1] << 8 | b[i + 2] << 16 | b[i + 3] << 24;
          for (let i = 0; i < n; i += 4) {
            const cells = [];
            for (let k = i; k < Math.min(n, i + 4); k++) cells.push(f === 'd' ? String(w(4 * k)) : hx(w(4 * k)));
            this.print(`${hx(at + 4 * i)}:\t${cells.join('\t')}`);
          }
        }
        return true;
      }
      case 'l': case 'list': {
        let file, line;
        const h = await this.here();
        const prog = h.prog || this.p;
        if (arg) {
          const fl = /^(.+):(\d+)$/.exec(arg);
          if (fl) { file = prog.files.find(f => prog.fileMatches(f.path, fl[1]))?.path || this.p.files.find(f => this.p.fileMatches(f.path, fl[1]))?.path; line = +fl[2]; }
          else { const l = (await this.locate(arg))[0]; const w = l ? l.prog.where(l.addr) : NOWHERE; file = w.file; line = w.line; }
        } else if (this.listAt) ({ file, line } = this.listAt);
        else { file = h.w.file; line = h.w.line; }
        if (!file) throw new Error('no source here');
        const ls = await this.lines(file);
        if (!ls) throw new Error(`${file}: not found`);
        const from = Math.max(1, line - (this.listAt && !arg ? 0 : 5));
        for (let k = from; k < from + 10 && k <= ls.length; k++) this.print(`${k}\t${ls[k - 1]}`);
        this.listAt = { file, line: from + 10 };
        return true;
      }
      case 'disas': case 'disassemble': await this.disas(arg); return true;
      case 'q': case 'quit': return false;
      default: throw new Error(`"${cmd}": not a command (break tbreak trace watch rwatch awatch catch delete continue step next stepi nexti finish bt info x print set list disas thread quit)`);
    }
  }
}
