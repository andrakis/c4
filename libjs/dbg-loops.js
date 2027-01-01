// dbg-loops.js - the debugger's copies of the interpreter's loops
// (plan-debugger.md 2.2).
//
// A breakpoint is never written into the code: code is shared between
// tasks, moves with swap, and is read by programs that check it. Instead,
// while a breakpoint is set, the debugger (dbg.js) runs a copy of each
// loop with a look before every instruction: one byte, the breakpoint
// page table's entry for pc's page, and a call only on a page that has a
// breakpoint. The copies are made here from the loops' own text, as
// mmu.js's identityLoop makes runUserId, so they cannot drift apart from
// the loops they copy, and the loops themselves are untouched: with no
// breakpoint set nothing runs but them.
//
// A copy counts cycles exactly as its loop does, so a run with a
// breakpoint that never stops it is the same run, to the cycle.
//
// The copies also (plan D5): look when an access to a watched word or a
// catch is due (dbg.js wst), whatever the page; keep the branch ring, a
// (from, to) for each control transfer, at each fetch; and send a load or
// store to a watched page the slow way (c4m.js ld32, st32, ...), which
// tells the debugger, instead of doing it inline.
//
// Each edit names the text it expects. If a loop's text changes so that
// one no longer matches, or the copy uses a name this file does not
// supply, making it throws here, at load, rather than debugging wrongly.
// A page whose policy forbids making code (CSP without unsafe-eval) gets
// null, and dbg.js steps an instruction at a time instead.

import { Machine, OP, STOP, TRAP, hasOperand, isPlainOp } from './c4m.js';
import { Mmu, LIMIT, runUserId } from './mmu.js';
import { OPNAMES } from '../src/c4bb/sim/devices.js';
import { fpuFloat } from '../src/c4bb/sim/fpu.js';

// What the loops name besides their own locals and this
const SCOPE = { OP, STOP, TRAP, OPNAMES, hasOperand, isPlainOp, fpuFloat, LIMIT };
const GLOBALS = new Set(['Math', 'Number', 'Atomics', 'Infinity', 'NaN', 'undefined', 'Error']);
const KEYWORDS = new Set(('break case catch class const continue debugger default delete do else ' +
  'export extends finally for function if import in instanceof let new return super switch this ' +
  'throw try typeof var void while with yield await null true false of arguments').split(' '));

// The source without comments, strings and a template's literal text
// (its ${} expressions are kept): what is left is code to look for names in
export function codeOnly(src) {
  let out = '', i = 0;
  const n = src.length, tmpl = [];        // open templates: the brace depth inside each ${
  const text = () => {                    // a template's text from i, up to ` or ${
    for (;;) {
      if (i >= n) throw new Error('dbg-loops: an unterminated template');
      const c = src[i];
      if (c === '\\') { i += 2; continue; }
      if (c === '`') { i++; out += ' 0 '; return; }
      if (c === '$' && src[i + 1] === '{') { i += 2; tmpl.push(0); out += ' ( '; return; }
      i++;
    }
  };
  while (i < n) {
    const c = src[i], d = src[i + 1];
    if (c === '/' && d === '/') { while (i < n && src[i] !== '\n') i++; continue; }
    if (c === '/' && d === '*') { const e = src.indexOf('*/', i + 2); i = e < 0 ? n : e + 2; continue; }
    if (c === '\'' || c === '"') {
      i++;
      while (i < n && src[i] !== c) i += src[i] === '\\' ? 2 : 1;
      i++; out += ' 0 '; continue;
    }
    if (c === '`') { i++; text(); continue; }
    if (tmpl.length) {
      if (c === '{') tmpl[tmpl.length - 1]++;
      else if (c === '}') {
        if (tmpl[tmpl.length - 1] === 0) { tmpl.pop(); i++; out += ' ) '; text(); continue; }
        tmpl[tmpl.length - 1]--;
      }
    }
    out += c; i++;
  }
  return out;
}

// The names a function's text uses that it does not declare: they must
// come from SCOPE or be the global object's
export function freeNames(src) {
  const code = codeOnly(src);
  const declared = new Set();
  const head = /^(?:function\s+)?([\w$]*)\s*\(([^)]*)\)/.exec(code.trim());
  if (head) {
    if (head[1]) declared.add(head[1]);
    for (const p of head[2].split(',')) { const m = /[\w$]+/.exec(p); if (m) declared.add(m[0]); }
  }
  for (const m of code.matchAll(/\b(?:let|const|var)\s+([^;]*)/g)) {
    let depth = 0, part = '';
    const parts = [];
    for (const ch of m[1]) {
      if ('([{'.includes(ch)) depth++;
      else if (')]}'.includes(ch)) depth--;
      if (ch === ',' && depth === 0) { parts.push(part); part = ''; } else part += ch;
    }
    parts.push(part);
    for (const p of parts) { const v = /^\s*([\w$]+)/.exec(p); if (v) declared.add(v[1]); }
  }
  for (const m of code.matchAll(/\b([\w$]+)\s*=>/g)) declared.add(m[1]);
  for (const m of code.matchAll(/\(([\w$,\s]*)\)\s*=>/g)) for (const p of m[1].split(',')) if (p.trim()) declared.add(p.trim());
  for (const m of code.matchAll(/\bcatch\s*\(\s*([\w$]+)/g)) declared.add(m[1]);
  for (const m of code.matchAll(/\b([\w$]+)\s*:\s*(?:for|while|do)\b/g)) declared.add(m[1]);   // labels
  const free = new Set();
  for (const m of code.matchAll(/(\.\s*)?(?<![\w$])([A-Za-z_$][\w$]*)/g)) {
    const id = m[2];
    if (m[1] || KEYWORDS.has(id) || GLOBALS.has(id) || declared.has(id) || id in SCOPE) continue;
    if (/^\d/.test(id)) continue;
    free.add(id);
  }
  // hex literals' tails (0x1000 -> x1000) are not names
  for (const id of [...free]) if (/^x[0-9a-fA-F]+$/.test(id)) free.delete(id);
  return [...free];
}

// A copy of method fn of the class, renamed, with each [from, to, n] edit
// made where its text is, which must be n times (once if n is not given)
export function loopCopy(fn, name, edits, extra = {}) {
  const scope = { ...SCOPE, ...extra };
  let src = fn.toString();
  const at = src.indexOf('(');
  if (at < 0) throw new Error(`dbg-loops: ${name}: not a method's text`);
  src = 'function ' + name + src.slice(at);
  for (const [from, to, want = 1] of edits) {
    const n = src.split(from).length - 1;
    if (n !== want) throw new Error(`dbg-loops: ${name}: the loop has ${n} copies of "${from.trim()}", not ${want}; dbg-loops.js needs updating`);
    src = src.split(from).join(to);
  }
  const free = freeNames(src).filter(n => !(n in extra));
  if (free.length) throw new Error(`dbg-loops: ${name} uses ${free.join(', ')}, which dbg-loops.js does not supply`);
  try {
    return new Function(...Object.keys(scope), `return ${src}`)(...Object.values(scope));
  } catch (e) {
    if (e instanceof EvalError) return null;    // the page's policy: dbg.js steps instead
    throw e;
  }
}

// The look before each instruction: a byte of the page table, or the byte
// that says an access or a catch is due (dbg.js wst), then the debugger's
// own check (dbg.js atK), handed the loop's registers and where the last
// instruction began. Before the cycle is counted and before boundary(), so
// a stop leaves the machine exactly as a run that ended there on its
// budget.
const LOOK_K = '\n      if ((bpk[pc >>> 12] | wst[0]) !== 0 && dbg.atK(this, pc, sp, bp, a, cycle, ipc)) { stop = STOP.DEBUG; break loop; }';

// The ring (plan D5), at each fetch: a pc that is not the last
// instruction's next, nor where it was (a loop that ended on its budget
// and goes on), is a control transfer -- a jump, a call, a return, a
// taken branch, a trap -- and its (from, to) goes in. After boundary(), so
// an interrupt's entry is from the instruction before it to the handler.
// The ring's word 130 keeps the last instruction's pc between runs.
const RING_AT = (fetch, pc = 'pc') => [fetch,
  `      rx = ${pc} - ipc;\n` +
  `      if (rx !== 4 && rx !== 8 && rx !== 0) { rx = rg[128]; rg[rx] = ipc; rg[rx + 1] = ${pc}; rg[128] = (rx + 2) & 127; if (rg[129] < 64) rg[129]++; }\n` +
  `      ipc = ${pc};\n` + fetch];
const LOCALS = 'const wst = dbg.wst, wpw = dbg.wpageW, wpr = dbg.wpageR, rg = RG; let ipc = rg[130], rx = 0;';

// Machine.runPlain: every guest's loop, and C4IX's kernel mode. A load or
// store to a watched page takes the slow way (c4m.js ld32, st32, ...),
// which looks at the watchpoints.
const notW = v => ` && wpw[${v} >>> 12] === 0`, notR = v => ` && wpr[${v} >>> 12] === 0`;
export const runPlainDbg = loopCopy(Machine.prototype.runPlain, 'runPlainDbg', [
  ['    let glo = this.guardLo();', '    let glo = this.guardLo();\n    const dbg = this.dbg, bpk = dbg.bpageK; ' + LOCALS.replace('RG', 'this.ring')],
  ['    loop: for (;;) {', '    loop: for (;;) {' + LOOK_K],
  RING_AT('      op = i32[pc >> 2];\n      pc += 4;\n'),
  ['    this.pc = pc; this.sp = sp; this.bp = bp; this.a = a; this.cycle = cycle;\n    if (dev.halted) stop = STOP.HALT;',
   '    rg[130] = ipc;\n    this.pc = pc; this.sp = sp; this.bp = bp; this.a = a; this.cycle = cycle;\n    if (dev.halted) stop = STOP.HALT;'],
  // stores
  ['if ((x & 3) === 0 && x >= 0x1000 && x < glo) i32[x >> 2] = a;', `if ((x & 3) === 0 && x >= 0x1000 && x < glo${notW('x')}) i32[x >> 2] = a;`],
  ['if (x >= 0x1000 && x < glo) u8[x] = a;', `if (x >= 0x1000 && x < glo${notW('x')}) u8[x] = a;`],
  ['if (x >= 0x1000 && x < glo - 1) { u8[x] = a; u8[x + 1] = a >> 8; }',
   `if (x >= 0x1000 && x < glo - 1${notW('x')}${notW('(x + 1)')}) { u8[x] = a; u8[x + 1] = a >> 8; }`],
  // loads: LI and LIP (and LW, LWU: LI's case), LC, LH, LHU, LCU, ADDL, LDG and PSHG
  ['if ((a & 3) === 0 && a >= 0x1000 && a < glo) a = i32[a >> 2] | 0;', `if ((a & 3) === 0 && a >= 0x1000 && a < glo${notR('a')}) a = i32[a >> 2] | 0;`, 2],
  ['if (a >= 0x1000 && a < glo) a = (u8[a] << 24) >> 24;', `if (a >= 0x1000 && a < glo${notR('a')}) a = (u8[a] << 24) >> 24;`],
  ['if (a >= 0x1000 && a < glo - 1) a = ((u8[a] | (u8[a + 1] << 8)) << 16) >> 16;',
   `if (a >= 0x1000 && a < glo - 1${notR('a')}${notR('(a + 1)')}) a = ((u8[a] | (u8[a + 1] << 8)) << 16) >> 16;`],
  ['if (a >= 0x1000 && a < glo - 1) a = u8[a] | (u8[a + 1] << 8);',
   `if (a >= 0x1000 && a < glo - 1${notR('a')}${notR('(a + 1)')}) a = u8[a] | (u8[a + 1] << 8);`],
  ['if (a >= 0x1000 && a < glo) a = u8[a];', `if (a >= 0x1000 && a < glo${notR('a')}) a = u8[a];`],
  ['if ((x & 3) === 0 && x >= 0x1000 && x < glo) a = i32[x >> 2] | 0;', `if ((x & 3) === 0 && x >= 0x1000 && x < glo${notR('x')}) a = i32[x >> 2] | 0;`],
  ['a = ((x & 3) === 0 && x >= 0x1000) ? i32[x >> 2] | 0 : (this.cycle = cycle, this.ld32(x));',
   `a = ((x & 3) === 0 && x >= 0x1000${notR('x')}) ? i32[x >> 2] | 0 : (this.cycle = cycle, this.ld32(x));`, 2],
]);

// User mode under the MMU (mmu.js): runUser, and runUserId, its copy for
// an identity map, each with the look and the ring; their addresses are
// the task's virtual ones, and their breakpoints the user page table's
// (dbg.js atU). A watched frame is never in the MMU's arrays (mmu.js
// xlate), so its loads and stores take the slow way here already. The
// loops keep pc, sp and bp relative to the user window's base (W): the look
// and the ring are given them real.
const LOOK_U = '\n      if ((bpu[((pc + W) | 0) >>> 12] | wst[0]) !== 0 && dbg.atU(m, (pc + W) | 0, (sp + W) | 0, (bp + W) | 0, a, cycle, ipc)) { stop = STOP.DEBUG; break loop; }';
const userEdits = fetch => [
  ['    m.vm = true;\n\n    loop: for (;;) {',
   '    m.vm = true;\n    const dbg = m.dbg, bpu = dbg.bpageU; ' + LOCALS.replace('RG', 'm.ring') + '\n\n    loop: for (;;) {' + LOOK_U],
  RING_AT(fetch, '((pc + W) | 0)'),
  ['    m.cycle = cycle;\n    this.sLo = (sLo + W) | 0;', '    rg[130] = ipc;\n    m.cycle = cycle;\n    this.sLo = (sLo + W) | 0;'],
];
export const runUserDbg = runPlainDbg && loopCopy(Mmu.prototype.runUser, 'runUserDbg', userEdits('      op = i32[(pc >> 2) + cOff];\n      pc = (pc + 4) | 0;\n'));
export const runUserIdDbg = runPlainDbg && runUserId ? loopCopy(runUserId, 'runUserIdDbg', userEdits('      op = i32[(pc >> 2)];\n      pc = (pc + 4) | 0;\n')) : null;

// Mmu.run, the dispatcher between the loops, calling the copies: made from
// its text too, so that it hands over between them exactly as it does
export const mmuRunDbg = runPlainDbg && loopCopy(Mmu.prototype.run, 'mmuRunDbg', [
  ['m.runPlain(left)', 'runPlainDbg.call(m, left)'],
  ['this.general || !runUserId ? this.runUser(left) : runUserId.call(this, left)',
   'this.general || !runUserIdDbg ? runUserDbg.call(this, left) : runUserIdDbg.call(this, left)'],
], { runPlainDbg, runUserDbg, runUserIdDbg });
