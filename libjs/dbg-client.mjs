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

const hx = v => '0x' + (v >>> 0).toString(16).padStart(8, '0');
const hxs = v => '0x' + (v >>> 0).toString(16);
const CALLS = new Set([OP.JSR, OP.JSRI, OP.JSRS, OP.JMPA]);
const JUMPS = new Set([OP.JMP, OP.BZ, OP.BNZ, OP.JSR]);     // their operand is a code offset in the image

// ---- the wire -------------------------------------------------------
export class Wire {
  constructor(sendRaw) {
    this.sendRaw = sendRaw;
    this.waiting = [];
    this.framer = new Framer(p => this.onPacket(p), () => {}, sendRaw);
    this.onAsync = null;
  }
  feed(s) { this.framer.feed(s); }
  onPacket(p) {
    const w = this.waiting.shift();
    if (w) w(p); else if (this.onAsync) this.onAsync(p);
  }
  request(p) { return new Promise(res => { this.waiting.push(res); this.sendRaw(frame(p)); }); }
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

export function parseStop(p) {
  if (p[0] === 'W') return { exited: true, status: parseInt(p.slice(1), 16) };
  if (p[0] === 'S') return { signal: parseInt(p.slice(1, 3), 16), reason: 'stopped' };
  if (p[0] === 'T') {
    const f = kv(p.slice(3));
    return { signal: parseInt(p.slice(1, 3), 16), cpu: parseInt(f.thread || '1', 16) - 1, reason: f.reason || 'stopped',
             id: f.id ? parseInt(f.id, 16) : 0, cycle: f.cycle ? parseInt(f.cycle, 16) : 0 };
  }
  throw new Error(`debugger: the target answered "${p}"`);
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
  async breaks() {
    const r = await this.req('qC4.Breaks');
    if (r === 'l') return [];
    return r.split(';').map(x => { const [id, addr, hits] = x.split(',').map(y => parseInt(y, 16)); return { id, addr: addr | 0, hits }; });
  }
  async cont() { this.lastStop = parseStop(await this.w.request('c')); this.cpu = this.lastStop.cpu ?? this.cpu; return this.lastStop; }
  async stepi() { this.lastStop = parseStop(await this.req('s')); return this.lastStop; }
  async threads() { return (await this.req('qfThreadInfo')).slice(1).split(',').map(t => parseInt(t, 16) - 1); }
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
  }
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
  // print(line); source(path) -> text or null (may be async)
  constructor(target, prog, { print, source }) {
    this.t = target; this.p = prog; this.print = print; this.source = source || (() => null);
    this.srcCache = new Map();
    this.names = new Map();          // our breakpoint numbers -> server ids
    this.nextNo = 1;
    this.lastFunc = null;
    this.listAt = null;
    this.frameNo = 0;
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
      const f = this.p.funcNamed(s);
      if (f.length) return this.p.addr(f[0].start);
      const g = this.p.global(s);
      if (g !== null) return g;
      throw new Error(`no symbol "${s}"`);
    };
    let v = await one(m[1]);
    if (m[2]) v = m[2] === '+' ? v + await one(m[3]) : v - await one(m[3]);
    return v | 0;
  }

  // a location for break: FILE:LINE, LINE (in the current file), FUNC, *ADDR
  async locate(spec) {
    if (spec[0] === '*') return [await this.value(spec.slice(1))];
    const fl = /^(.+):(\d+)$/.exec(spec);
    if (fl) return this.p.lineAddrs(fl[1], +fl[2]);
    if (/^\d+$/.test(spec)) {
      const r = await this.t.regs(), w = this.p.where(r.pc);
      if (!w.file) throw new Error('no current file: give FILE:LINE');
      return this.p.lineAddrs(w.file, +spec);
    }
    const f = this.p.funcNamed(spec);
    if (!f.length) throw new Error(`no function "${spec}"`);
    return f.map(x => this.p.bodyAddr(x));
  }

  describe(addr) {
    const w = this.p.where(addr);
    if (!w.func) return `${hx(addr)} in ??`;
    return `${w.func.name} () at ${w.file || '??'}:${w.line}`;
  }

  async showStop(st, why = '') {
    if (st.exited) { this.print(`[the machine ended, status ${st.status}]`); return; }
    const r = await this.t.regs(), w = this.p.where(r.pc);
    let head = '';
    if (st.reason === 'bp' && st.id) {
      const no = [...this.names].find(([, ids]) => ids.includes(st.id));
      head = `\n${no ? 'Breakpoint ' + no[0] : 'Stopped'}, `;
    } else if (st.reason === 'pause') head = '\nPaused, ';
    else if (why === 'step' && w.func === this.lastFunc) head = null;
    if (!w.func) this.print(`${head || ''}${hx(r.pc)} in ?? (outside ${this.p.path})`);
    else {
      if (head !== null) this.print(`${head}${w.func.name} () at ${w.file || '??'}:${w.line}`);
      if (w.file && w.line) this.print(await this.srcLine(w.file, w.line));
      else this.print(`${hx(r.pc)} in ${w.func.name}`);
    }
    this.lastFunc = w.func;
    this.frameNo = 0;
  }

  // the frames, innermost first: { pc, bp, func, file, line, args }
  async backtrace(max = 64) {
    const r = await this.t.regs();
    let pc = r.pc, bp = r.bp;
    const out = [];
    for (let k = 0; k < max; k++) {
      const w = this.p.where(k === 0 ? pc : pc - 4);
      const fr = { pc, bp, ...w, args: [] };
      out.push(fr);
      if (!w.func) break;
      let ret, nbp, argBase;
      const W = this.t.W;
      if (k === 0 && w.off === w.func.start) { ret = await this.t.word(r.sp); nbp = bp; argBase = r.sp + W; }
      else { nbp = await this.t.word(bp); ret = await this.t.word(bp + W); argBase = bp + 2 * W; }
      // the caller's ADJ after its call says how many arguments there were
      // (from memory: main's caller is the boot's trampoline, outside the image)
      if (ret >= 0x1000) {
        if (await this.t.word(ret) === OP.ADJ) {
          const n = Math.max(0, Math.min(await this.t.word(ret + W), 16));
          for (let i = n - 1; i >= 0; i--) fr.args.push(await this.t.word(argBase + W * i));
        }
      }
      if (w.func.name === 'main') break;
      pc = ret; bp = nbp;
    }
    return out;
  }

  // run until the frame whose bp the caller has returns to ret
  async runTo(ret, bpMin) {
    const id = await this.t.breakAt(ret, { temp: 1, bpmin: bpMin, cpu: this.t.cpu });
    const st = await this.t.cont();
    if (!(st.reason === 'bp' && st.id === id)) await this.t.del(id);
    return { st, ours: st.reason === 'bp' && st.id === id };
  }

  // step and next: an instruction at a time until a new line starts
  async lineStep(over) {
    const r0 = await this.t.regs(), w0 = this.p.where(r0.pc);
    let lastPc = r0.pc;
    for (let n = 0; n < 1e6; n++) {
      const pc = (await this.t.regs()).pc;
      const op = this.p.contains(pc) ? this.p.code[this.p.off(pc)] : -1;
      let st = await this.t.stepi();
      if (st.exited || st.reason === 'bp') return st;
      let r = await this.t.regs();
      if (CALLS.has(op) && (this.p.starts.has(this.p.off(r.pc)) || !this.p.contains(r.pc))) {
        const into = this.p.where(r.pc);
        if (over || !into.func || !this.p.map) {
          const { st: s2, ours } = await this.runTo(await this.t.word(r.sp), r.bp);
          if (!ours) return s2;
          r = await this.t.regs();
        } else {
          if (this.p.code[this.p.off(r.pc)] === OP.ENT) st = await this.t.stepi();
          return st;
        }
      }
      const w = this.p.where(r.pc);
      if (!w.func) return st;                       // out of the program: its boot code
      if (w.line && w.rowStart && (w.line !== w0.line || w.func !== w0.func || r.pc <= lastPc)) return st;
      lastPc = r.pc;
    }
    return this.t.lastStop;
  }

  async finish() {
    const r = await this.t.regs(), w = this.p.where(r.pc);
    if (!w.func) throw new Error('not in a function of the program');
    let ret, bpMin;
    if (w.off === w.func.start) { ret = await this.t.word(r.sp); bpMin = r.bp; }
    else { ret = await this.t.word(r.bp + this.t.W); bpMin = await this.t.word(r.bp); }
    this.print(`Run till exit from ${w.func.name} ()`);
    const { st, ours } = await this.runTo(ret, bpMin);
    if (ours) {
      const a = (await this.t.regs()).a;
      await this.showStop({ reason: 'finish' });
      this.print(`Value returned in a = ${a} (${hxs(a)})`);
    } else await this.showStop(st);
    return st;
  }

  async disas(spec) {
    const r = await this.t.regs();
    const addr = spec ? (await this.locate(spec))[0] : r.pc;
    const f = this.p.funcAt(this.p.off(addr));
    if (!f) throw new Error(`no function at ${hx(addr)}`);
    this.print(`Dump of ${f.name}:`);
    for (const ins of this.p.an.insns) {
      if (ins.off < f.start || ins.off >= f.end) continue;
      const a = this.p.addr(ins.off);
      let arg = hasOperand(ins.op) ? ` ${ins.arg}` : '';
      if (JUMPS.has(ins.op)) {
        const to = this.p.addr(ins.arg), g = this.p.funcAt(ins.arg);
        arg = ` ${hx(to)}${g ? ` <${g.name}+${(ins.arg - g.start) * this.p.W}>` : ''}`;
      }
      this.print(`${a === r.pc ? '=> ' : '   '}${hx(a)} <+${(ins.off - f.start) * this.p.W}>:\t${opName(ins.op)}${arg}`);
    }
  }

  async exec(line) {
    // x/4x and p/x: the format is the argument's
    const [cmd0, ...rest] = line.trim().replace(/^(\w+)\//, '$1 /').split(/\s+/);
    const cmd = cmd0;
    const arg = rest.join(' ');
    if (!cmd) return true;
    switch (cmd) {
      case 'b': case 'break': case 'tb': case 'tbreak': {
        if (!arg) throw new Error('break where?');
        const addrs = await this.locate(arg);
        if (!addrs.length) throw new Error(`no code at ${arg}`);
        const temp = cmd[0] === 't' ? { temp: 1 } : {};
        const ids = [];
        for (const a of addrs) ids.push(await this.t.breakAt(a, temp));
        const no = this.nextNo++;
        this.names.set(no, ids);
        for (const a of addrs) {
          const w = this.p.where(a);
          this.print(`${temp.temp ? 'Temporary breakpoint' : 'Breakpoint'} ${no} at ${hx(a)}` + (w.file ? `: file ${w.file}, line ${w.line}.` : '.'));
        }
        return true;
      }
      case 'd': case 'delete': {
        const nos = arg ? arg.split(/\s+/).map(Number) : [...this.names.keys()];
        for (const no of nos) { for (const id of this.names.get(no) || []) await this.t.del(id); this.names.delete(no); }
        return true;
      }
      case 'c': case 'continue': case 'r': case 'run': await this.showStop(await this.t.cont()); return true;
      case 'si': case 'stepi': case 'ni': case 'nexti': {
        const n = Math.max(1, Number(arg) || 1);
        let st;
        for (let i = 0; i < n; i++) {
          const pc = (await this.t.regs()).pc;
          const op = this.p.contains(pc) ? this.p.code[this.p.off(pc)] : -1;
          st = await this.t.stepi();
          if (st.exited) break;
          if (cmd[0] === 'n' && CALLS.has(op)) {
            const r = await this.t.regs();
            ({ st } = await this.runTo(await this.t.word(r.sp), r.bp));
          }
        }
        const r = await this.t.regs(), w = this.p.where(r.pc);
        if (st.exited) await this.showStop(st);
        else this.print(`${hx(r.pc)}\t${w.func ? `${w.func.name}+${(w.off - w.func.start) * this.p.W}` : '??'}${w.line ? ` (${w.file}:${w.line})` : ''}`);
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
        fr.forEach((f, i) => {
          const args = f.args.length ? f.args.map(hxs).join(', ') : '';
          this.print(f.func ? `#${i}  ${i ? hx(f.pc) + ' in ' : ''}${f.func.name} (${args}) at ${f.file || '??'}:${f.line}`
                            : `#${i}  ${hx(f.pc)} in ??`);
        });
        return true;
      }
      case 'i': case 'info': {
        const what = rest[0] || '';
        if (/^r(eg(isters)?)?$/.test(what)) {
          const r = await this.t.regs();
          for (const n of this.t.regNames) this.print(`${n.padEnd(10)}${n === 'cycle' ? r[n] : `${hx(r[n])}  ${r[n]}`}`);
        } else if (/^b(reak(points)?)?$/.test(what)) {
          const live = new Map((await this.t.breaks()).map(b => [b.id, b]));
          this.print('Num  Address     Hits  What');
          for (const [no, ids] of this.names) for (const id of ids) {
            const b = live.get(id);
            if (!b) continue;
            this.print(`${String(no).padEnd(5)}${hx(b.addr)}  ${String(b.hits).padEnd(5)} ${this.describe(b.addr)}`);
          }
        } else if (/^th(reads)?$/.test(what)) {
          const cur = this.t.cpu;
          for (const c of await this.t.threads()) {
            await this.t.select(c);
            const r = await this.t.regs();
            this.print(`${c === cur ? '*' : ' '} CPU ${c}  ${this.describe(r.pc)}`);
          }
          await this.t.select(cur);
        } else if (what === 'line') {
          const r = await this.t.regs();
          this.print(this.describe(arg.replace(/^line\s*/, '') ? (await this.locate(rest.slice(1).join(' ')))[0] : r.pc));
        } else throw new Error(`info ${what}: not known`);
        return true;
      }
      case 'thread': { const c = Number(arg); await this.t.select(c); this.print(`[CPU ${c}] ${this.describe((await this.t.regs()).pc)}`); return true; }
      case 'p': case 'print': {
        const m = /^(?:\/x\s*)?(.*)$/.exec(arg);
        const v = await this.value(m[1].replace(/^\*/, ''));
        const val = arg.replace(/^\/x\s*/, '')[0] === '*' || (!m[1].startsWith('$') && this.p.global(m[1]) !== null) ? await this.t.word(v) : v;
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
        if (f === 's') {
          const b = await this.t.read(at, 256);
          const e = b.indexOf(0);
          this.print(`${hx(at)}:\t"${new TextDecoder('latin1').decode(b.subarray(0, e < 0 ? 256 : e))}"`);
        } else if (f === 'b') {
          const b = await this.t.read(at, n);
          for (let i = 0; i < n; i += 8) this.print(`${hx(at + i)}:\t${[...b.subarray(i, i + 8)].map(x => '0x' + x.toString(16).padStart(2, '0')).join('\t')}`);
        } else {
          const b = await this.t.read(at, 4 * n);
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
        if (arg) {
          const fl = /^(.+):(\d+)$/.exec(arg);
          if (fl) { file = this.p.files.find(f => this.p.fileMatches(f.path, fl[1]))?.path; line = +fl[2]; }
          else { const a = (await this.locate(arg))[0]; const w = this.p.where(a); file = w.file; line = w.line; }
        } else if (this.listAt) ({ file, line } = this.listAt);
        else { const w = this.p.where((await this.t.regs()).pc); file = w.file; line = w.line; }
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
      default: throw new Error(`"${cmd}": not a command (break tbreak delete continue step next stepi nexti finish bt info x print set list disas thread quit)`);
    }
  }
}
