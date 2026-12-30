// ce-lib.js - the code engine page's rendering (docs/codeengine.md, "The
// page"): HTML from the API's answers, so that tools/ce/ce-page.mjs can
// check it in Node, and the image picker, which works on the elements it is
// given (a stand-in's in that test). ce.js fetches and wires it up.

export const esc = s => String(s).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' })[c]);
export const hex = n => '0x' + n.toString(16);
export const bandColour = line => `hsl(${(line * 47) % 360} 70% 60%)`;

// a reference's kind (cedb's REFS and FUNC: docs/codeengine.md "refs")
export const K = { CALL: 1, TAKEN: 2, GLOBAL: 3, STRING: 4, EXTERN: 5, DATA: 6, CODE: 7, DFUNC: 8, DDATA: 9, DEXTERN: 10, STUB: 11 };
export const KIND_NAME = ['', 'call', 'address taken', 'global', 'string', 'extern', 'data', 'into code', 'pointer in data',
  'data pointer in data', 'extern in data', 'call left out by c4rlink'];

// what a call c4rlink left out (K.STUB, docs/c4-explorer.md 2.7) says at
// the ADJ 0 or IMM k it became: the function did nothing, so its JSR went
export const stubNote = (ins, name) => {
  const who = name ? `empty ${name}` : 'an empty function';
  return ins.op === 'IMM' ? `call to ${who} removed by c4rlink: this is its result` : `call to ${who} removed by c4rlink`;
};

// an instruction's operand, as cedb wrote it: its text after the mnemonic
// (insnText pads the mnemonic to 5)
export const operandText = ins => ins.text.slice(Math.max(ins.op.length, 5)).replace(/^ +/, '');

// a branch's target is named in its operand (L1, L2...): offset -> name
export function labelsOf(insns, into = new Map()) {
  for (const ins of insns) if (ins.label !== undefined) into.set(ins.label, operandText(ins));
  return into;
}

// the row (cedb's rows, by offset) an offset's code came from, or null
export function rowAt(rows, off) {
  let lo = 0, hi = rows.length;
  while (lo < hi) { const m = (lo + hi) >> 1; if (rows[m].off <= off) lo = m + 1; else hi = m; }
  return lo ? rows[lo - 1] : null;
}

// the name a global's operand gives it: &name, &name+4, *name
export const globalOf = t => t.replace(/^[&*]/, '').replace(/[+-]\d+$/, '');

// one instruction's operand as HTML: what it names a link
//   ctx.start(id)   a function's start (code words), or undefined
//   ctx.labels      offset -> label name, this function's
export function operandHtml(ins, ctx) {
  const t = operandText(ins);
  if (!t) return '';
  const c = s => ` <span class="c">; ${s}</span>`;
  if (ins.op === '.word') return `<span class="c">${esc(t)} (not code)</span>`;
  if (ins.label !== undefined) return `<a class="ref" data-at="${ins.label}">${esc(t)}</a>`;
  switch (ins.kind) {
    case K.CALL: case K.TAKEN:
      return ins.target === null ? esc(t) : `<a class="ref fn" data-fn="${ins.target}">${esc(t)}</a>` + (ins.kind === K.TAKEN ? c('function pointer') : '');
    case K.CODE: {
      const s = ins.target === null ? undefined : ctx.start(ins.target);
      return s === undefined ? esc(t) : `<a class="ref fn" data-fn="${ins.target}" data-at="${s + ins.delta}">${esc(t)}</a>`;
    }
    case K.GLOBAL: return `<a class="ref gl" data-gl="${ins.target}" data-name="${esc(globalOf(t))}">${esc(t)}</a>`;
    case K.STRING: return `<span class="str">${esc(t)}</span>`;
    case K.EXTERN: return esc(t) + c('unresolved: linked or loaded later');
    case K.DATA: return esc(t);
    case K.STUB: return `${esc(t)} <span class="c stub">; ${esc(stubNote(ins, ins.name))}</span>`;
  }
  const n = Number(t);
  if (ins.op === 'ENT' && Number.isFinite(n)) return `${esc(t)}${c(`${n} local word${n === 1 ? '' : 's'}`)}`;
  if (ins.op === 'ADJ' && Number.isFinite(n)) return `${esc(t)}${c(`drop ${n} argument word${n === 1 ? '' : 's'}`)}`;
  const bp = /^\[bp([+-]\d+)\]$/.exec(t);
  if (bp) {
    const k = +bp[1];
    return esc(t) + c(k >= 2 ? `argument ${k - 1} from the last` : k < 0 ? `local ${-k}` : k === 1 ? 'return address' : 'saved bp');
  }
  if (/^-?\d+$/.test(t) && t.replace('-', '').length > 1) {
    const b = BigInt(t);
    return esc(t) + c((b < 0n ? '-0x' + (-b).toString(16) : '0x' + b.toString(16)));
  }
  return esc(t);
}

// a page of the listing as HTML. state carries the row last headed from
// one page to the next ({ prev }), so a page goes on where the last ended.
//   ctx.rows        the function's rows so far, by offset
//   ctx.path(file)  a file id's path, or undefined
//   ctx.line(file, n)  that line's text, if fetched
export function listingHtml(insns, ctx, state = { prev: null }) {
  let h = '';
  for (const ins of insns) {
    const row = rowAt(ctx.rows, ins.off);
    if (row && row !== state.prev && row.line && row.file !== null) {
      const p = ctx.path(row.file), base = p ? p.slice(p.lastIndexOf('/') + 1) : `file ${row.file}`;
      const l = ctx.line ? ctx.line(row.file, row.line) : undefined;
      h += `<div class="fnhead" data-key="${row.file}:${row.line}" title="${esc(p || '?')}:${row.line}">` +
        (l === undefined ? `<span class="dim">${esc(base)}:${row.line}</span>` : `<span class="dim">${row.line}</span>  ${esc(l.trim())}`) + '</div>';
    }
    state.prev = row;
    const band = row && row.line ? ` style="border-left-color:${bandColour(row.line)}" data-line="${row.file}:${row.line}"` : '';
    const lb = ctx.labels.get(ins.off);
    h += `<div class="ins band${ins.op === '.word' ? ' word' : ''}" data-off="${ins.off}"${band}>` +
      `<span class="o">${hex(ins.off)}</span><span class="lb">${lb ? esc(lb) + ':' : ''}</span>` +
      `<span class="op">${esc(ins.op)}</span><span class="a">${operandHtml(ins, ctx)}</span></div>`;
  }
  return h;
}

// C, coloured: keywords, comments, strings, the preprocessor; names <a class="id">
const KW = new Set(('auto break case char const continue default do double else enum extern float for goto if inline int long ' +
  'register restrict return short signed sizeof static struct switch typedef union unsigned void volatile while').split(' '));
export function highlight(t) {
  let o = '', i = 0, bol = true;
  while (i < t.length) {
    const ch = t[i];
    if (ch === '\n') { o += '\n'; i++; bol = true; continue; }
    if (bol && ch === '#') { let j = t.indexOf('\n', i); if (j < 0) j = t.length; o += `<span class="pp">${esc(t.slice(i, j))}</span>`; i = j; continue; }
    if (ch !== ' ' && ch !== '\t') bol = false;
    if (ch === '/' && t[i + 1] === '*') {
      let j = t.indexOf('*/', i + 2); j = j < 0 ? t.length : j + 2;
      o += t.slice(i, j).split('\n').map(x => `<span class="cm">${esc(x)}</span>`).join('\n'); i = j; continue;
    }
    if (ch === '/' && t[i + 1] === '/') { let j = t.indexOf('\n', i); if (j < 0) j = t.length; o += `<span class="cm">${esc(t.slice(i, j))}</span>`; i = j; continue; }
    if (ch === '"' || ch === "'") {
      let j = i + 1;
      while (j < t.length && t[j] !== ch && t[j] !== '\n') j += t[j] === '\\' ? 2 : 1;
      j = Math.min(j + 1, t.length);
      o += `<span class="st">${esc(t.slice(i, j))}</span>`; i = j; continue;
    }
    if (/[A-Za-z_]/.test(ch)) {
      let j = i + 1; while (j < t.length && /\w/.test(t[j])) j++;
      const w = t.slice(i, j);
      o += KW.has(w) ? `<span class="kw">${w}</span>` : `<a class="id">${w}</a>`;
      i = j; continue;
    }
    o += esc(ch); i++;
  }
  return o;
}

// source lines FIRST.. as HTML (lines without their newlines)
//   o.file      the file's id; o.mine: lines this function's code came from
//   o.counts    line -> instructions (STATS func=); o.cur: the line marked
//   o.countsB   (comparing, plan-cegcc) line -> B's function's instructions:
//               a second count, and the bigger of the two marked
export function sourceHtml(lines, first, o) {
  const html = highlight(lines.join('\n')).split('\n');
  return html.map((l, k) => {
    const n = first + k, cnt = o.counts && o.counts.get(n), cb = o.countsB && o.countsB.get(n);
    const has = o.mine.has(n) || cb !== undefined;
    const two = o.countsB ? `<span class="cnt${cnt > (cb || 0) ? ' big' : ''}">${cnt ? cnt : ''}</span><span class="cnt cb${(cb || 0) > (cnt || 0) ? ' big' : ''}">${cb ? cb : ''}</span>`
      : `<span class="cnt">${cnt ? cnt : ''}</span>`;
    return `<div class="ln${has ? ' in' : ''}${o.cur === n ? ' cur' : ''}" id="L${n}"${has ? ` style="box-shadow:3px 0 0 ${bandColour(n)} inset"` : ''}>` +
      `<span class="no has" data-srcline="${o.file}:${n}" title="the code from this line">${n}</span>` +
      two + `<span>${l || ' '}</span></div>`;
  }).join('');
}

// a function's references (REFS) as HTML
//   ctx.name(id)    a function's name, or undefined; ctx.gname(id) a global's
//   ctx.text(off)   the operand at an offset of this function, if fetched
export function refsHtml(r, ctx) {
  const fl = (id, at) => {
    const n = ctx.name(id);
    return `<a class="ref fn" data-fn="${id}"${at !== undefined ? ` data-at="${at}"` : ''}>${esc(n === undefined ? 'function ' + id : n)}</a>`;
  };
  const gl = id => { const n = ctx.gname(id); return `<a class="ref gl" data-gl="${id}"${n ? ` data-name="${esc(n)}"` : ''}>${esc(n || 'global ' + id)}</a>`; };
  const list = (title, items) => `<h3>${title} (${items.length})</h3>` +
    (items.length ? `<ul>${items.map(x => `<li>${x}</li>`).join('')}</ul>` : '<p class="note">none</p>');
  const group = (refs, key) => {
    const m = new Map();
    for (const x of refs) { const k = key(x); if (!m.has(k)) m.set(k, []); m.get(k).push(x); }
    return m;
  };
  // who calls it, and from where; who takes its address; who jumps into it; pointers to it in data
  const into = r.in.filter(x => x.from !== null);
  const callers = [...group(into, x => x.from)].map(([from, xs]) =>
    `${fl(from)} <span class="dim">${xs.map(x => `<a class="ref" data-fn="${from}" data-at="${x.at}">${x.kind === K.CALL ? 'call' : x.kind === K.TAKEN ? 'address' : 'jump'} at ${hex(x.at)}</a>`).join(', ')}</span>`);
  let h = list('called or taken by', callers);
  const held = r.in.filter(x => x.kind === K.DFUNC);
  if (held.length) h += list('stored in data', held.map(x => x.fromsym !== null ? gl(x.fromsym) : `data+${x.at}`));
  const out = (kind) => r.out.filter(x => x.kind === kind);
  const uniq = (xs, key) => { const s = new Set(); return xs.filter(x => { const k = key(x); if (s.has(k)) return false; s.add(k); return true; }); };
  h += list('calls', uniq(out(K.CALL), x => x.target).map(x => fl(x.target)));
  const taken = uniq(out(K.TAKEN), x => x.target);
  if (taken.length) h += list('takes the address of', taken.map(x => fl(x.target)));
  h += list('globals', uniq(out(K.GLOBAL), x => x.target).map(x => gl(x.target)));
  const strs = out(K.STRING);
  if (strs.length) h += list('strings', strs.map(x => { const t = ctx.text(x.at); return t !== undefined ? `<span class="str">${esc(t)}</span>` : `data+${x.target}`; }));
  const ext = uniq(out(K.EXTERN), x => x.target);
  if (ext.length) h += list('unresolved', ext.map(x => { const t = ctx.text(x.at); return esc(t !== undefined ? t : 'extern ' + x.target); }));
  // calls to empty functions c4rlink left out: each where it was
  const cut = out(K.STUB);
  if (cut.length) h += list('calls left out by c4rlink (empty functions)', cut.map(x => {
    const n = ctx.stub ? ctx.stub(x.at) : undefined;
    return `<a class="ref" data-fn="${x.from}" data-at="${x.at}">${esc(n || 'a call')}</a> <span class="dim">at ${hex(x.at)}</span>`;
  }));
  return h;
}

// who refers to a global (XREF kind=3)
export function usersHtml(name, x, ctx) {
  const m = new Map();
  for (const r of x.items) if (r.from !== null) { if (!m.has(r.from)) m.set(r.from, []); m.get(r.from).push(r.at); }
  const items = [...m].map(([id, ats]) => {
    const n = ctx.name(id);
    return `<a class="ref fn" data-fn="${id}">${esc(n === undefined ? 'function ' + id : n)}</a> <span class="dim">` +
      ats.map(a => `<a class="ref" data-fn="${id}" data-at="${a}">${hex(a)}</a>`).join(', ') + '</span>';
  });
  return `<h3>${esc(name)}</h3><p class="kv dim">symbol ${x.target}; ${x.total} reference${x.total === 1 ? '' : 's'}</p>` +
    `<h3>used by (${items.length})</h3>` + (items.length ? `<ul>${items.map(i => `<li>${i}</li>`).join('')}</ul>` : '<p class="note">none in the code</p>');
}

// the page's place: #b=BUILD&i=IMAGE&f=FUNC&at=OFF, or &g=GLOBAL; &c=BUILD
// the build compared with (plan-cegcc)
export function parseHash(h) {
  const p = new URLSearchParams(h.replace(/^#/, '')), n = k => (p.has(k) && /^\d+$/.test(p.get(k)) ? +p.get(k) : undefined);
  return { b: n('b'), i: n('i'), f: n('f'), at: n('at'), g: n('g'), c: n('c') };
}
export function makeHash(o) {
  return '#' + ['b', 'i', 'f', 'at', 'g', 'c'].filter(k => o[k] !== undefined && o[k] !== null).map(k => `${k}=${o[k]}`).join('&');
}

// ---- two builds compared (plan-cegcc C3; cedb's MATCH, CMP and OPS) ----

// a build in a picker: what compiled it (build.txt's compiler and cflags),
// else its label and commit; its word, games, and its set
export function buildLabel(b) {
  const w = b.bits ? ` ${esc(b.bits)}-bit` : '';
  if (b.compiler) return `${b.id}: ${esc(b.compiler.split(' ')[0])}${b.cflags ? ' ' + esc(b.cflags) : ''},${w}${b.set ? ` (${esc(b.set)})` : ''}`;
  return `${b.id}: ${b.label ? esc(b.label) + ', ' : ''}${esc((b.rev || '').slice(0, 10))}${w}${b.games === 'yes' ? ', games' : ''}`;
}
// the builds to compare build A with, best first: A's set's, then the rest
// newest first; A itself never
export function compareOrder(builds, a) {
  const me = builds.find(b => b.id === a), set = me && me.set;
  const others = builds.filter(b => b.id !== a);
  const same = others.filter(b => set && b.set === set), rest = others.filter(b => !(set && b.set === set)).reverse();
  return [...same, ...rest];
}
// a function's name as builds are matched by it: up to the first dot (gcc's
// clones f.constprop.0, f.isra.0, f.part.0, f.cold are f's)
export const baseName = n => String(n).split('.')[0];
// library code, hidden from the table by default: no source file (the
// compiler's helpers), a pseudo-file (<c4lc softfp>), libc's or the
// headers' trees, and libgcc's
const LIB = [/^</, /^src\/c4ix\/(libc|lib|include)\//, /^include\//, /(^|\/)libgcc\//];
export const isLibrary = path => path === null || path === undefined || LIB.some(r => r.test(path));

// CMP's items as the table's rows: words and instructions of each side
// (several functions of a key, clones, summed), the difference B - A, its
// share of A in percent (null if A has none), only ('a', 'b' or ''),
// clones (a key with more than one function on a side), lib
export function cmpRows(items) {
  return items.map(it => {
    const s = (fs, k) => fs.reduce((t, f) => t + f[k], 0);
    const a = s(it.a, 'words'), b = s(it.b, 'words');
    return {
      name: it.name, file: it.file, a, b, ai: s(it.a, 'insns'), bi: s(it.b, 'insns'), d: b - a,
      pct: it.a.length && a ? Math.round(((b - a) * 1000) / a) / 10 : null,
      only: !it.b.length ? 'a' : !it.a.length ? 'b' : '', clones: it.a.length > 1 || it.b.length > 1,
      lib: isLibrary(it.file), aId: it.a.length ? it.a[0].id : null, bId: it.b.length ? it.b[0].id : null,
      names: [...it.a.map(f => f.name), ...it.b.map(f => f.name)],
    };
  });
}
// the rows a filter keeps: f.show 'all', 'both', 'a' (only in A), 'b'
// (only in B), 'clones'; f.lib true to keep library code; f.q a name's part
export function filterRows(rows, f = {}) {
  const q = (f.q || '').toLowerCase();
  return rows.filter(r => (f.lib || !r.lib) && (!q || r.name.toLowerCase().includes(q)) &&
    (!f.show || f.show === 'all' || (f.show === 'both' ? !r.only : f.show === 'clones' ? r.clones : r.only === f.show)));
}
// in order: 'delta' (B's smallest against A's first), '-delta', 'pct', '-pct',
// 'name', 'a' or 'b' (biggest first); ties by name, then file
export function sortRows(rows, by = 'delta') {
  const tie = (x, y) => (x.name < y.name ? -1 : x.name > y.name ? 1 : (x.file || '') < (y.file || '') ? -1 : (x.file || '') > (y.file || '') ? 1 : 0);
  const pct = r => (r.pct === null ? Infinity : r.pct);
  const f = { delta: (x, y) => x.d - y.d, '-delta': (x, y) => y.d - x.d, pct: (x, y) => pct(x) - pct(y), '-pct': (x, y) => pct(y) - pct(x),
              name: () => 0, a: (x, y) => y.a - x.a, b: (x, y) => y.b - x.b }[by] || (() => 0);
  return [...rows].sort((x, y) => f(x, y) || tie(x, y));
}
// the rows' totals: words and instructions each side, B - A, and its percent
export function totals(rows) {
  const t = { a: 0, b: 0, ai: 0, bi: 0, n: rows.length };
  for (const r of rows) { t.a += r.a; t.b += r.b; t.ai += r.ai; t.bi += r.bi; }
  t.d = t.b - t.a; t.pct = t.a ? Math.round((t.d * 1000) / t.a) / 10 : null;
  return t;
}
export const signed = n => (n > 0 ? '+' + n : String(n));
const pctText = p => (p === null ? '' : `${p > 0 ? '+' : ''}${p}%`);
const dCls = d => (d < 0 ? ' less' : d > 0 ? ' more' : '');
// the image's comparison: its totals (CMP's a and b) and the table of rows,
// each a link to its function (data-cf A's, data-cbf B's if only there);
// o.sort the order, o.sel A's function shown
export function cmpTableHtml(rows, sum, o = {}) {
  const t = totals(rows);
  const line = (k, what) => `<tr><td>${what}</td><td>${sum.a[k]}</td><td>${sum.b[k]}</td><td class="d${dCls(sum.b[k] - sum.a[k])}">${signed(sum.b[k] - sum.a[k])}` +
    ` ${pctText(sum.a[k] ? Math.round(((sum.b[k] - sum.a[k]) * 1000) / sum.a[k]) / 10 : null)}</td></tr>`;
  const head = (k, what) => `<th data-csort="${o.sort === k ? '-' + k : k}"${o.sort === k || o.sort === '-' + k ? ' class="on"' : ''}>${what}</th>`;
  let h = `<table class="ctab sum"><tr><th></th><th>A</th><th>B</th><th>B - A</th></tr>` +
    line('code', 'code words') + line('insns', 'instructions') + line('data', 'data bytes') + line('memsz', 'memory bytes') + line('funcs', 'functions') + '</table>';
  h += `<p class="kv dim">${t.n} shown: ${t.a} words in A, ${t.b} in B, ${signed(t.d)} ${pctText(t.pct)}</p>`;
  h += `<table class="ctab"><tr>${head('name', 'function')}${head('a', 'A')}${head('b', 'B')}${head('delta', 'B - A')}${head('pct', '%')}</tr>`;
  for (const r of rows) {
    const link = r.aId !== null ? `data-cf="${r.aId}"` : `data-cbf="${r.bId}"`;
    const tip = `${r.file || 'no source file'}${r.clones ? '; ' + r.names.join(', ') : ''}`;
    h += `<tr class="crow${r.aId !== null && r.aId === o.sel ? ' sel' : ''}${r.only ? ' only' + r.only : ''}" ${link} title="${esc(tip)}">` +
      `<td class="n">${esc(r.name)}${r.clones ? ' <span class="m">clones</span>' : ''}</td>` +
      `<td>${r.only === 'b' ? '-' : r.a}</td><td>${r.only === 'a' ? '-' : r.b}</td>` +
      `<td class="d${dCls(r.d)}">${r.only === 'a' ? 'only A' : r.only === 'b' ? 'only B' : signed(r.d)}</td><td class="d${dCls(r.d)}">${r.only ? '' : pctText(r.pct)}</td></tr>`;
  }
  return h + '</table>' + (rows.length ? '' : '<p class="note">none</p>');
}
// OPS of A's function and B's: each opcode's count in both, the most used
// (in either) first, ties by name
export function opsHtml(a, b) {
  const m = new Map();
  for (const x of a) m.set(x.op, { op: x.op, a: x.n, b: 0 });
  for (const x of b) { const e = m.get(x.op) || { op: x.op, a: 0, b: 0 }; e.b = x.n; m.set(x.op, e); }
  const rows = [...m.values()].sort((x, y) => Math.max(y.a, y.b) - Math.max(x.a, x.b) || (x.op < y.op ? -1 : x.op > y.op ? 1 : 0));
  const sa = a.reduce((t, x) => t + x.n, 0), sb = b.reduce((t, x) => t + x.n, 0);
  return `<table class="ctab"><tr><th>opcode</th><th>A</th><th>B</th><th>B - A</th></tr>` +
    rows.map(r => `<tr><td class="n">${esc(r.op)}</td><td>${r.a || ''}</td><td>${r.b || ''}</td><td class="d${dCls(r.b - r.a)}">${r.b - r.a ? signed(r.b - r.a) : ''}</td></tr>`).join('') +
    `<tr class="tot"><td>all</td><td>${sa}</td><td>${sb}</td><td class="d${dCls(sb - sa)}">${signed(sb - sa)}</td></tr></table>`;
}
// a listing as the diff's lines: its labels (L1, L2, ... as cedb numbers a
// function's, by offset) before their instructions, then op and operand;
// offsets left out, so two compilers' code lines up where it is the same
export function diffLines(insns, labels) {
  const out = [];
  for (const ins of insns) {
    const lb = labels.get(ins.off);
    if (lb) out.push(`${lb}:`);
    const t = operandText(ins);
    out.push(t ? `${ins.op} ${t}` : ins.op);
  }
  return out;
}
// the longest common subsequence's edit of A's lines into B's: [{t: '=' |
// '-' | '+', a, b}] (a, b the lines); null if A and B are too long
// (their lengths' product over MAX)
export function diffOps(A, B, MAX = 4e6) {
  const n = A.length, m = B.length;
  if (n * m > MAX) return null;
  const L = new Uint32Array((n + 1) * (m + 1)), w = m + 1;
  for (let i = n - 1; i >= 0; i--) for (let j = m - 1; j >= 0; j--)
    L[i * w + j] = A[i] === B[j] ? L[(i + 1) * w + j + 1] + 1 : Math.max(L[(i + 1) * w + j], L[i * w + j + 1]);
  const ops = [];
  let i = 0, j = 0;
  while (i < n && j < m) {
    if (A[i] === B[j]) { ops.push({ t: '=', a: A[i], b: B[j] }); i++; j++; }
    else if (L[(i + 1) * w + j] >= L[i * w + j + 1]) ops.push({ t: '-', a: A[i++] });
    else ops.push({ t: '+', b: B[j++] });
  }
  while (i < n) ops.push({ t: '-', a: A[i++] });
  while (j < m) ops.push({ t: '+', b: B[j++] });
  return ops;
}
// the diff as two columns, A's lines and B's, the same ones beside each other
export function diffHtml(ops) {
  if (ops === null) return '<p class="note">too long to compare line by line</p>';
  const same = ops.filter(o => o.t === '=').length, del = ops.filter(o => o.t === '-').length, add = ops.filter(o => o.t === '+').length;
  return `<p class="kv dim">${same} the same, ${del} only in A, ${add} only in B</p><div class="diff">` + ops.map(o =>
    `<div class="dl ${o.t === '=' ? 'eq' : o.t === '-' ? 'del' : 'add'}"><span>${o.a !== undefined ? esc(o.a) : ''}</span><span>${o.b !== undefined ? esc(o.b) : ''}</span></div>`).join('') + '</div>';
}
// B's rows with their files as A's (the same path; a file A's image does not
// have, -1 - its id in B), so that a source line's key is the same in both
//   pathB(id)  B's file's path; idA(path)  A's file of that path, or undefined
export function remapRows(rows, pathB, idA) {
  return rows.map(r => {
    if (r.file === null) return r;
    const a = idA(pathB(r.file));
    return { ...r, file: a !== undefined ? a : -1 - r.file };
  });
}
// B's listing made from listingHtml's: its links say data-bfn, data-bgl and
// data-bat, so that clicks in it are B's (ce.js), not A's
export const asB = h => h.replace(/ data-(fn|gl|at)="/g, ' data-b$1="');

// ---- the image picker: a build's images as a tree of their paths' folders
// (tools/ce/ce-stage.mjs lays a build out so: games/duke3d/..., ports/vim/...,
// src/c4ix/..., lib/...; a build without folders is one list)

// IMAGES' items as folders: { name, path, dirs: Map, files: [{ name, im }], n }
export function imageTree(images) {
  const mk = (name, path) => ({ name, path, dirs: new Map(), files: [], n: 0 });
  const root = mk('', '');
  for (const im of images) {
    const parts = im.path.split('/');
    let d = root;
    d.n++;
    for (let k = 0; k < parts.length - 1; k++) {
      if (!d.dirs.has(parts[k])) d.dirs.set(parts[k], mk(parts[k], parts.slice(0, k + 1).join('/')));
      d = d.dirs.get(parts[k]);
      d.n++;
    }
    d.files.push({ name: parts[parts.length - 1], im });
  }
  return root;
}
// the images a filter keeps: each of its words somewhere in the path, any case
export function imageMatch(q) {
  const w = String(q || '').toLowerCase().split(/\s+/).filter(Boolean);
  return im => w.every(x => im.path.toLowerCase().includes(x));
}
// the folders an image's path is in, outermost first
export const dirsOf = path => { const p = path.split('/'); return p.slice(0, -1).map((_, k) => p.slice(0, k + 1).join('/')); };
// the tree's HTML: folders first, then images, each by name. A folder shows
// what it holds when open (o.open, a Set of paths), or when there is a
// filter (o.q: every folder with a match, opened, but for those in
// o.closed, a Set of paths shut by hand); o.sel the image chosen, o.hi the
// row the keys are on (an image's id, a number, or a folder's path, a
// string). { html, shown: the images' ids in order, rows: every row's key
// (the ids and paths) in order }
export function treeHtml(tree, o = {}) {
  const keep = o.q ? imageMatch(o.q) : null, open = o.open || new Set(), closed = o.closed || new Set(), shown = [], rows = [];
  const cmp = (x, y) => (x.name < y.name ? -1 : x.name > y.name ? 1 : 0);
  const count = d => (keep ? [...d.dirs.values()].reduce((s, x) => s + count(x), 0) + d.files.filter(f => keep(f.im)).length : d.n);
  const walk = (d, depth) => {
    let h = '';
    for (const x of [...d.dirs.values()].sort(cmp)) {
      const n = count(x);
      if (!n) continue;
      const op = keep ? !closed.has(x.path) : open.has(x.path);
      rows.push(x.path);
      h += `<div class="tdir${op ? ' open' : ''}${x.path === o.hi ? ' hi' : ''}" data-dir="${esc(x.path)}" style="padding-left:${depth + 0.2}em" title="${esc(x.path)}/: ${n} image${n === 1 ? '' : 's'}">` +
           `<span class="tw">${op ? '&#9662;' : '&#9656;'}</span>${esc(x.name)}/ <span class="m">${n}</span></div>`;
      if (op) h += walk(x, depth + 1);
    }
    for (const f of [...d.files].sort(cmp)) {
      if (keep && !keep(f.im)) continue;
      shown.push(f.im.id);
      rows.push(f.im.id);
      const im = f.im;
      h += `<div class="timg${im.id === o.sel ? ' sel' : ''}${im.id === o.hi ? ' hi' : ''}" data-img="${im.id}" style="padding-left:${depth + 1.2}em" ` +
           `title="${esc(im.path)}: ${im.bits}-bit, ${im.funcs} functions">${esc(f.name)}</div>`;
    }
    return h;
  };
  const html = walk(tree, 0);
  return { html: html || '<p class="note">none</p>', shown, rows };
}
// The picker on its elements (el: root, the whole picker; button, panel,
// q the filter, tree, count; doc, the document): the button shows the
// image chosen and opens the panel; a folder clicked opens or shuts, and
// the panel stays open; an image clicked is picked (onPick(id), not for
// the one already chosen) and the panel shut; a click anywhere outside
// root shuts it. The filter shows the matches. Its keys: Up and Down move
// along the rows, folders and images; Enter on a folder, or Space, opens
// or shuts it, Right opens it and Left shuts it; Enter on an image picks
// it (the first image, if the keys are on no row); Escape shuts. Its
// elements need textContent, title, innerHTML, hidden, value and
// addEventListener, and a click's target closest(selector).
export function imagePicker(el, onPick) {
  const P = { images: [], tree: imageTree([]), sel: null, hi: null, open: new Set(), closed: new Set(), shown: [], rows: [] };
  const render = () => {
    const r = treeHtml(P.tree, { sel: P.sel, hi: P.hi, q: el.q.value.trim(), open: P.open, closed: P.closed });
    P.shown = r.shown; P.rows = r.rows;
    el.tree.innerHTML = r.html;
    el.count.textContent = `${r.shown.length} shown of ${P.images.length} images`;
  };
  const label = () => {
    const im = P.images.find(x => x.id === P.sel);
    el.button.textContent = im ? im.path : 'no image';
    el.button.title = im ? `${im.path}: choose another (a tree of its build's folders)` : '';
  };
  const shut = () => { el.panel.hidden = true; };
  const show = () => { el.panel.hidden = false; P.hi = P.sel; render(); if (el.q.focus) el.q.focus(); };
  const pick = id => { shut(); if (id !== P.sel) onPick(id); };
  // a folder's state: open (shown with what it holds) or not; under a
  // filter every folder with a match is open but those shut by hand
  const isOpen = p => (el.q.value.trim() ? !P.closed.has(p) : P.open.has(p));
  const setOpen = (p, on) => {
    const s = el.q.value.trim() ? P.closed : P.open, add = el.q.value.trim() ? !on : on;
    if (add) s.add(p); else s.delete(p);
  };
  el.button.addEventListener('click', () => (el.panel.hidden ? show() : shut()));
  el.q.addEventListener('input', () => { P.hi = null; P.closed = new Set(); render(); });
  el.q.addEventListener('keydown', e => {
    const stop = () => { if (e.preventDefault) e.preventDefault(); };
    const on = P.rows.includes(P.hi) ? P.hi : null, dir = typeof on === 'string';
    if (e.key === 'Escape') { shut(); stop(); return; }
    if (e.key === 'ArrowDown' || e.key === 'ArrowUp') {
      const n = P.rows.length, k = P.rows.indexOf(P.hi);
      if (n) P.hi = P.rows[e.key === 'ArrowDown' ? (k + 1) % n : (k <= 0 ? n - 1 : k - 1)];
      render(); stop(); return;
    }
    // Space types a space in the filter unless the keys are on a folder;
    // Right and Left move in it unless they are on a folder to open or shut
    if (dir && (e.key === 'Enter' || e.key === ' ')) { setOpen(on, !isOpen(on)); render(); stop(); return; }
    if (dir && (e.key === 'ArrowRight' || e.key === 'ArrowLeft') && isOpen(on) !== (e.key === 'ArrowRight')) {
      setOpen(on, e.key === 'ArrowRight'); render(); stop(); return;
    }
    if (e.key === 'Enter') {
      const id = on !== null ? on : P.shown[0];
      if (id !== undefined) pick(id);
      stop();
    }
  });
  el.tree.addEventListener('click', e => {
    const i = e.target.closest('[data-img]');
    if (i) { pick(+i.dataset.img); return; }
    const d = e.target.closest('[data-dir]');
    if (d) {
      const p = d.dataset.dir;
      setOpen(p, !isOpen(p)); P.hi = p; render();
      if (el.q.focus) el.q.focus();               // the keys go on from the folder
    }
  });
  // a click outside the picker shuts it. Inside is told by a listener on
  // root as the click comes down (capture), before the tree's own above
  // makes its rows again: a folder's row clicked is no longer in the page
  // by the time the click comes up to the document, so root.contains()
  // of its target, asked there, says no and would shut the panel
  let inside = null;
  if (el.root) el.root.addEventListener('click', e => { inside = e; }, true);
  if (el.doc) el.doc.addEventListener('click', e => { if (e !== inside) shut(); inside = null; });
  return {
    // a build's images: the tree made again, the folders shut
    set(images) { P.images = images; P.tree = imageTree(images); P.open = new Set(); P.closed = new Set(); P.sel = null; P.hi = null; label(); render(); },
    // the image chosen (loadImage's, or the address's): its folders opened
    select(id) {
      P.sel = id;
      const im = P.images.find(x => x.id === id);
      if (im) for (const d of dirsOf(im.path)) P.open.add(d);
      label();
      if (!el.panel.hidden) render();
    },
    shut, show, state: P,
  };
}
