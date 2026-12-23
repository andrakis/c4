// ce-lib.js - the code engine page's rendering (docs/codeengine.md, "The
// page"): HTML from the API's answers, and nothing else, so that
// tools/ce/ce-page.mjs can check it in Node. ce.js fetches and wires it up.

export const esc = s => String(s).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' })[c]);
export const hex = n => '0x' + n.toString(16);
export const bandColour = line => `hsl(${(line * 47) % 360} 70% 60%)`;

// a reference's kind (cedb's REFS and FUNC: docs/codeengine.md "refs")
export const K = { CALL: 1, TAKEN: 2, GLOBAL: 3, STRING: 4, EXTERN: 5, DATA: 6, CODE: 7, DFUNC: 8, DDATA: 9, DEXTERN: 10 };
export const KIND_NAME = ['', 'call', 'address taken', 'global', 'string', 'extern', 'data', 'into code', 'pointer in data',
  'data pointer in data', 'extern in data'];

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
export function sourceHtml(lines, first, o) {
  const html = highlight(lines.join('\n')).split('\n');
  return html.map((l, k) => {
    const n = first + k, has = o.mine.has(n), cnt = o.counts && o.counts.get(n);
    return `<div class="ln${has ? ' in' : ''}${o.cur === n ? ' cur' : ''}" id="L${n}"${has ? ` style="box-shadow:3px 0 0 ${bandColour(n)} inset"` : ''}>` +
      `<span class="no has" data-srcline="${o.file}:${n}" title="the code from this line">${n}</span>` +
      `<span class="cnt">${cnt ? cnt : ''}</span><span>${l || ' '}</span></div>`;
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

// the page's place: #b=BUILD&i=IMAGE&f=FUNC&at=OFF, or &g=GLOBAL
export function parseHash(h) {
  const p = new URLSearchParams(h.replace(/^#/, '')), n = k => (p.has(k) && /^\d+$/.test(p.get(k)) ? +p.get(k) : undefined);
  return { b: n('b'), i: n('i'), f: n('f'), at: n('at'), g: n('g') };
}
export function makeHash(o) {
  return '#' + ['b', 'i', 'f', 'at', 'g'].filter(k => o[k] !== undefined && o[k] !== null).map(k => `${k}=${o[k]}`).join('&');
}
