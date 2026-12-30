// ce.js - the code engine's page (docs/codeengine.md, "The page"): what
// libjs's Code Explorer shows, from the code engine's API alone. A build
// and an image; its functions, files and the build's names; a function's
// code with its operands linked, its source lines beside it, who calls it
// and what it calls; who uses a global. ce-lib.js makes the HTML.
// Comparing (plan-cegcc C3): another build's code for the same function
// beside it (B), the source's lines counted for both, and a compare tab:
// the image's functions side by side, the function's opcodes, a diff.
//
// The API is /api/ on the page's own server, or ?api=URL.

import * as L from './ce-lib.js';

const $ = id => document.getElementById(id);
const BASE = new URL(new URLSearchParams(location.search).get('api') || '/api/', location.href);
const PAGE = 500;                       // a listing's page, in instructions

const S = {
  build: null, builds: [], images: [], image: null,
  funcs: [], byId: new Map(), byName: new Map(), files: new Map(),
  fn: null, insns: [], rows: [], labels: new Map(), loaded: 0, state: { prev: null },
  src: new Map(), shown: null, gnames: new Map(),
  listTab: 'funcs', sideTab: 'source', sel: null, hist: [], hpos: -1, tok: 0, asked: 0,
  // comparing: on, the build wanted (the address's or the picker's), the
  // builds that have this image ([{ b, image }]), and B's state (or null)
  cmpOn: false, cmpWant: undefined, cands: [], cmp: null,
};

// ---------------------------------------------------------------- the API

async function api(name, params = {}) {
  const u = new URL(name, BASE);
  for (const [k, v] of Object.entries(params)) if (v !== undefined && v !== null && v !== '') u.searchParams.set(k, v);
  const t0 = performance.now();
  const r = await fetch(u);
  let j;
  try { j = await r.json(); } catch { throw new Error(`/api/${name}: ${r.status}, and not JSON`); }
  S.asked++;
  status(`${S.asked} requests; /api/${name} ${Math.round(performance.now() - t0)} ms`);
  if (!r.ok) throw new Error(`/api/${name}: ${j.error || r.status}`);
  return j;
}
const B = p => ({ build: S.build, ...p });
function status(t, err) { const s = $('status'); s.textContent = t; s.classList.toggle('err', !!err); }
const fail = e => status(e.message || String(e), true);

// ---------------------------------------------------------------- builds and images

// the image picker in the bar (ce-lib.js imagePicker): a tree of the build's folders
const picker = L.imagePicker({ root: $('imgpick'), doc: document, button: $('images'), panel: $('imgpanel'), q: $('imgq'), tree: $('imgtree'), count: $('imgcount') },
  id => loadImage(id).then(() => go({ f: firstFunc().id })).catch(fail));

async function loadBuilds(want) {
  const a = await api('builds');
  S.builds = a.builds;
  if (!S.builds.length) { $('builds').innerHTML = '<option>no builds</option>'; status('the store has no builds: import one (docs/codeengine.md)', true); return false; }
  const newest = S.builds[S.builds.length - 1].id;
  S.build = S.builds.some(b => b.id === want) ? want : newest;
  $('builds').innerHTML = S.builds.map(b => `<option value="${b.id}"${b.id === S.build ? ' selected' : ''}>${L.buildLabel(b)}</option>`).join('');
  return true;
}
async function loadImages() {
  S.images = [];
  for (let start = 0; ; start += PAGE) {
    const a = await api('images', B({ start, count: PAGE }));
    S.images.push(...a.items);
    if (S.images.length >= a.total || !a.items.length) break;
  }
  picker.set(S.images);
}
async function loadImage(id) {
  if (S.image && S.image.id === id) return;
  const im = S.images.find(x => x.id === id);
  if (!im) throw new Error(`no image ${id} in build ${S.build}`);
  S.image = im;
  picker.select(id);
  S.funcs = []; S.byId = new Map(); S.byName = new Map();
  for (let start = 0; ; start += PAGE) {
    const a = await api('funcs', B({ image: id, start, count: PAGE }));
    for (const f of a.items) {
      S.funcs.push(f); S.byId.set(f.id, f);
      if (!S.byName.has(f.name)) S.byName.set(f.name, f);
    }
    if (S.funcs.length >= a.total || !a.items.length) break;
  }
  const fl = await api('files', B({ image: id }));
  S.files = new Map(fl.items.map(f => [f.id, f]));
  $('summary').innerHTML = `<b>${L.esc(im.path)}</b>: ${im.bits}-bit, ${im.code} code words, ${im.data} bytes of data, ` +
    `${im.funcs} functions, ${im.files} source files, ${im.rows} rows; build ${S.build}`;
  renderList();
  // comparing: the other builds' images of this path, and B's of it
  if (S.cmpOn) await setCompare(true);
}
const firstFunc = () => S.byName.get('main') || S.funcs[0];

// ---------------------------------------------------------------- lists

function renderList() {
  const tab = S.listTab;
  $('sort').hidden = tab !== 'funcs';
  $('skind').hidden = tab !== 'search';
  $('filter').placeholder = tab === 'search' ? 'search the build: a part, or ^a prefix (Enter)' : 'filter (regex)';
  if (tab === 'search') return;
  let re = null;
  try { re = $('filter').value ? new RegExp($('filter').value, 'i') : null; } catch { re = null; }
  if (tab === 'funcs') {
    let rows = S.funcs.filter(f => !re || re.test(f.name));
    const sort = $('sort').value;
    if (sort === 'name') rows = [...rows].sort((x, y) => (x.name < y.name ? -1 : x.name > y.name ? 1 : x.id - y.id));
    if (sort === 'size') rows = [...rows].sort((x, y) => y.words - x.words || x.id - y.id);
    const sel = S.fn ? S.fn.id : -1;
    $('list').innerHTML = rows.map(f =>
      `<div class="row${f.id === sel ? ' sel' : ''}" data-f="${f.id}" title="${L.esc(f.name)} at ${L.hex(f.start)}">` +
      `<span class="n${f.flags & 1 ? ' made' : ''}">${L.esc(f.name)}${f.nth ? ` <span class="m">#${f.nth}</span>` : ''}</span>` +
      `<span class="m">${f.words}</span></div>`).join('') || '<p class="note">none</p>';
    $('list-count').textContent = `${rows.length} of ${S.funcs.length} functions; sizes in words`;
  } else {
    const rows = [...S.files.values()].filter(f => !re || re.test(f.path)).sort((x, y) => (x.path < y.path ? -1 : 1));
    $('list').innerHTML = rows.map(f =>
      `<div class="row" data-file="${f.id}" title="${L.esc(f.path)}, ${f.size} bytes${f.flags & 1 ? '' : ', its text not stored'}">` +
      `<span class="n${f.flags & 1 ? '' : ' made'}">${L.esc(f.path)}</span><span class="m">${f.lines}</span></div>`).join('') || '<p class="note">none</p>';
    $('list-count').textContent = `${rows.length} of ${S.files.size} source files; sizes in lines`;
  }
  const row = $('list').querySelector('.row.sel');
  if (row) row.scrollIntoView({ block: 'nearest' });
}
async function search() {
  const q = $('filter').value.trim(), kind = $('skind').value;
  if (!q) { $('list').innerHTML = '<p class="note">a name, a part of one, or ^a prefix; Enter</p>'; return; }
  const a = await api('search', B({ q, kind, count: PAGE }));
  $('list').innerHTML = a.items.map(x => `<div class="row" data-s="${x.kind}:${x.id}" data-name="${L.esc(x.name)}"><span class="n">${L.esc(x.name)}</span><span class="m">${x.kind}</span></div>`).join('') ||
    '<p class="note">nothing</p>';
  $('list-count').textContent = `${a.items.length} of ${a.total} names in build ${S.build}`;
}

// ---------------------------------------------------------------- where the page is

function go(t, push = true) {
  S.sel = t;
  if (push) { S.hist = S.hist.slice(0, S.hpos + 1); S.hist.push(t); S.hpos = S.hist.length - 1; }
  $('back').disabled = S.hpos <= 0;
  $('fwd').disabled = S.hpos >= S.hist.length - 1;
  return (t.g !== undefined ? showGlobal(t) : openFunc(t.f, t.at, t.line)).catch(fail);
}
function setHash() {
  const t = S.sel || {};
  history.replaceState(null, '', L.makeHash({ b: S.build, i: S.image && S.image.id, f: S.fn && S.fn.id, at: t.at, g: t.g,
                                              c: S.cmpOn && S.cmp ? S.cmp.build : undefined }));
}

// ---------------------------------------------------------------- a function's code

const ctx = () => ({
  rows: S.rows, labels: S.labels,
  start: id => (S.byId.get(id) || {}).start,
  path: id => (S.files.get(id) || {}).path,
  line: (file, n) => { const m = S.src.get(file); return m ? m.get(n) : undefined; },
});

async function openFunc(id, at, line) {
  const tok = ++S.tok;
  if (!S.fn || S.fn.id !== id) {
    const a = await api('func', B({ id, start: 0, count: PAGE }));
    if (tok !== S.tok) return;
    if (!S.image || a.image !== S.image.id) await loadImage(a.image);
    if (tok !== S.tok) return;
    S.fn = a; S.insns = a.insns; S.rows = a.rows; S.loaded = a.insns.length;
    S.labels = L.labelsOf(a.insns); S.state = { prev: null };
    noteGlobals(a.insns);
    $('code-title').textContent = a.name + (a.nth ? ` #${a.nth}` : '');
    $('code-info').textContent = `${L.hex(a.start)}, ${a.words} words, ${a.total} instructions`;
    $('code').innerHTML = (L.listingHtml(a.insns, ctx(), S.state) || '<p class="note">no instructions</p>') + moreHtml();
    $('code').scrollTop = 0;
    renderList();
    if (S.cmpOn) { if (S.cmp) S.cmp.pick = null; await openCompareFunc(tok); }
    if (tok !== S.tok) return;
    await renderSide();
  }
  setHash();
  if (at !== undefined) { await reach(at, tok); if (tok === S.tok) flash(at); }
  if (line && tok === S.tok) markLine(line);
}
const moreHtml = () => (S.fn && S.loaded < S.fn.total ? `<p class="more" id="more">${S.loaded} of ${S.fn.total} instructions; more as you scroll</p>` : '');
let fetching = null;
function loadMore() {
  if (fetching || !S.fn || S.loaded >= S.fn.total) return fetching;
  const fn = S.fn;
  fetching = api('func', B({ id: fn.id, start: S.loaded, count: PAGE })).then(a => {
    if (S.fn !== fn) return;
    const known = new Set(S.labels.keys());
    S.insns.push(...a.insns); S.rows.push(...a.rows); S.loaded += a.insns.length;
    L.labelsOf(a.insns, S.labels);
    noteGlobals(a.insns);
    const m = $('more'); if (m) m.remove();
    $('code').insertAdjacentHTML('beforeend', L.listingHtml(a.insns, ctx(), S.state) + moreHtml());
    // a branch back to code shown already: its label there too
    for (const [off, name] of S.labels) if (!known.has(off)) {
      const el = $('code').querySelector(`.ins[data-off="${off}"] .lb`);
      if (el) el.textContent = name + ':';
    }
  }).catch(fail).finally(() => { fetching = null; });
  return fetching;
}
// load the listing's pages until offset AT is there
async function reach(at, tok) {
  while (tok === S.tok && S.fn && S.loaded < S.fn.total && !(S.insns.length && S.insns[S.insns.length - 1].off >= at)) {
    const was = S.loaded;
    await loadMore();
    if (S.loaded === was) break;
  }
}
function flash(off) {
  const els = [...$('code').querySelectorAll('.ins')];
  let el = null;
  for (const x of els) { if (+x.dataset.off <= off) el = x; else break; }
  if (!el) return;
  el.scrollIntoView({ block: 'center' });
  el.classList.remove('flash'); void el.offsetWidth; el.classList.add('flash');
}
function noteGlobals(insns) {
  for (const ins of insns) if (ins.kind === L.K.GLOBAL && ins.target !== null) S.gnames.set(ins.target, L.globalOf(L.operandText(ins)));
}

// ---------------------------------------------------------------- the side pane

function renderSide() {
  for (const b of $('side-tabs').querySelectorAll('button')) b.classList.toggle('active', b.dataset.tab === S.sideTab);
  const p = S.sideTab === 'refs' ? showRefs() : S.sideTab === 'global' ? showGlobal(S.sel && S.sel.g !== undefined ? S.sel : null) :
    S.sideTab === 'compare' ? showCompare() : showSource();
  return Promise.resolve(p).catch(fail);
}
const side = h => { $('side').innerHTML = h; };

async function fetchLines(file, first, count) {
  if (!S.src.has(file)) S.src.set(file, new Map());
  const m = S.src.get(file);
  for (let n = first; n < first + count;) {
    const k = Math.min(PAGE, first + count - n);
    const a = await api('source', B({ file, start: n, count: k }));
    a.text.forEach((t, i) => m.set(n + i, t));
    if (a.text.length < k) break;
    n += k;
  }
  return m;
}
async function showSource(fileArg, around) {
  const f = S.fn, tok = S.tok;
  if (fileArg === undefined && !f) { side('<p class="note">choose a function</p>'); return; }
  let file = fileArg, mine = new Set(), counts = null, countsB = null;
  if (fileArg === undefined) {
    const st = await api('stats', B({ func: f.id }));
    file = f.file;
    if (file === null || !st.lines.some(l => l.file === file)) {
      const c = new Map();
      for (const l of st.lines) if (l.file !== null && l.line) c.set(l.file, (c.get(l.file) || 0) + l.insns);
      file = c.size ? [...c].sort((x, y) => y[1] - x[1])[0][0] : null;
    }
    if (file === null) { side(`<p class="note">${L.esc(f.name)} has no source lines: the compiler made it.</p>`); return; }
    counts = new Map(st.lines.filter(l => l.file === file).map(l => [l.line, l.insns]));
    mine = new Set(counts.keys());
    // comparing: B's function's lines, its files as A's by path
    const C = S.cmp;
    if (S.cmpOn && C && C.fn) {
      const sb = await api('stats', { build: C.build, func: C.fn.id });
      countsB = new Map();
      for (const l of sb.lines) if (l.file !== null && idA(pathB(l.file)) === file) countsB.set(l.line, (countsB.get(l.line) || 0) + l.insns);
    }
  }
  const meta = S.files.get(file) || { path: `file ${file}`, lines: 0, flags: 1 };
  if (!(meta.flags & 1)) { side(`<p class="note"><b>${L.esc(meta.path)}</b>: its text is not in the store (a compiler's own, or not in the tree).</p>`); return; }
  // the window shown: the function's lines and a little either side, or a
  // file's first 200; kept while the same one is shown, for earlier and later
  const key = fileArg === undefined ? `f${f.id}` : `file${file}`;
  const lo0 = mine.size ? Math.min(...mine) : around || 1, hi0 = mine.size ? Math.max(...mine) : (around || 1) + 185;
  const win = S.shown && S.shown.key === key ? S.shown : { key, file, arg: fileArg, lo: Math.max(1, lo0 - 15), hi: Math.min(meta.lines || hi0 + 15, hi0 + 15) };
  S.shown = win;
  const m = await fetchLines(file, win.lo, win.hi - win.lo + 1);
  if (tok !== S.tok) return;
  const lines = [];
  for (let n = win.lo; n <= win.hi && m.has(n); n++) lines.push(m.get(n));
  side(`<div class="srchead"><b>${L.esc(meta.path)}</b>:${win.lo}-${win.lo + lines.length - 1} of ${meta.lines}` +
    (win.lo > 1 ? ' <button data-more="up">earlier</button>' : '') + (win.lo + lines.length - 1 < meta.lines ? ' <button data-more="down">later</button>' : '') +
    (meta.flags & 8 ? ' &middot; <span style="color:var(--pink)">changed since it was compiled</span>' : '') + '</div>' +
    `<div class="src${countsB ? ' two' : ''}">${L.sourceHtml(lines, win.lo, { file, mine, counts, countsB })}</div>`);
  linkNames();
  // the listing's row headings get their lines' text, as objdump -S
  for (const h of $('code').querySelectorAll(`.fnhead[data-key^="${file}:"]`)) {
    const n = +h.dataset.key.split(':')[1];
    if (m.has(n)) h.innerHTML = `<span class="dim">${n}</span>  ${L.esc(m.get(n).trim())}`;
  }
  const el = document.getElementById('L' + (around || (f && f.file === file ? f.line : win.lo)));
  if (el) el.scrollIntoView({ block: 'start' });
}
function linkNames() {
  for (const el of $('side').querySelectorAll('.src a.id')) {
    const f = S.byName.get(el.textContent);
    if (f) { el.classList.add('ref'); el.dataset.fn = f.id; }
  }
}

async function showRefs() {
  const f = S.fn;
  if (!f) { side('<p class="note">choose a function</p>'); return; }
  const r = await api('refs', B({ func: f.id }));
  if (S.fn !== f || S.sideTab !== 'refs') return;
  const at = new Map(S.insns.map(i => [i.off, i]));
  side(L.refsHtml(r, {
    name: id => (S.byId.get(id) || {}).name,
    gname: id => S.gnames.get(id),
    text: off => (at.has(off) ? L.operandText(at.get(off)) : undefined),
    stub: off => (at.has(off) ? at.get(off).name : undefined),
  }));
}

async function showGlobal(t) {
  S.sideTab = 'global';
  for (const b of $('side-tabs').querySelectorAll('button')) b.classList.toggle('active', b.dataset.tab === 'global');
  if (!t) { side('<p class="note">choose a global: a purple name in the code, or search for one</p>'); return; }
  const x = await api('xref', B({ kind: L.K.GLOBAL, target: t.g, count: PAGE }));
  if (x.items.length && (!S.image || x.items[0].image !== S.image.id)) await loadImage(x.items[0].image);
  side(L.usersHtml(t.name || S.gnames.get(t.g) || `global ${t.g}`, x, { name: id => (S.byId.get(id) || {}).name }));
  setHash();
}

// a source line clicked: the code it made, here or in the function it is in
async function gotoLine(key) {
  const [file, line] = key.split(':').map(Number);
  const here = $('code').querySelectorAll(`.ins[data-line="${key}"]`), hereB = $('code-b').querySelectorAll(`.ins[data-line="${key}"]`);
  if (here.length || (S.cmpOn && hereB.length)) { markLine(key); return; }
  const a = await api('line', B({ file, line, image: S.image && S.image.id }));
  const it = a.items.find(x => S.fn && x.func === S.fn.id) || a.items[0];
  if (!it) { status(`no code came from line ${line}`); return; }
  go({ f: it.func, at: it.from, line: key });
}
function markLine(key) {
  for (const col of [$('code'), $('code-b')]) {
    for (const x of col.querySelectorAll('.ins.hl')) x.classList.remove('hl');
    const els = col.querySelectorAll(`.ins[data-line="${key}"]`);
    for (const x of els) x.classList.add('hl');
    if (els.length) els[0].scrollIntoView({ block: 'center' });
  }
  for (const x of $('side').querySelectorAll('.ln.cur')) x.classList.remove('cur');
  const el = document.getElementById('L' + key.split(':')[1]);
  if (el && S.shown && S.shown.file === +key.split(':')[0]) { el.classList.add('cur'); el.scrollIntoView({ block: 'nearest' }); }
}

// ---------------------------------------------------------------- comparing (plan-cegcc C3)

// A's file of a path (this image's), and B's file's path
const idA = path => { if (!S.pathIds || S.pathIds.img !== S.image) S.pathIds = { img: S.image, m: new Map([...S.files.values()].map(f => [f.path, f.id])) }; return S.pathIds.m.get(path); };
const pathB = id => (S.cmp && S.cmp.files.get(id) || {}).path;

// the builds with an image of this one's path, best first (L.compareOrder)
async function cmpCandidates() {
  const out = [];
  if (!S.image) return out;
  for (const b of L.compareOrder(S.builds, S.build)) {
    const m = await api('match', B({ image: S.image.id, other: b.id }));
    if (m.match !== null) out.push({ b, image: m.match });
  }
  return out;
}
// comparing turned on (again, for a new image or build A) or off
async function setCompare(on) {
  S.cmpOn = on;
  $('cmpon').checked = on;
  $('code-b-col').hidden = !on;
  $('cmptab').hidden = !on;
  if (!on) {
    S.cmp = null; $('cbuilds').disabled = true;
    if (S.sideTab === 'compare') S.sideTab = 'source';
    setHash(); return renderSide();
  }
  S.cands = await cmpCandidates();
  const sel = $('cbuilds');
  sel.disabled = !S.cands.length;
  if (!S.cands.length) {
    sel.innerHTML = '<option value="">no other build has this image</option>';
    S.cmp = null;
    $('code-b-title').textContent = ''; $('code-b-info').textContent = '';
    $('code-b').innerHTML = `<p class="note">No other build has ${L.esc(S.image ? S.image.path : 'this image')}.</p>`;
    setHash(); return renderSide();
  }
  const pick = S.cands.find(c => c.b.id === S.cmpWant) || S.cands[0];
  sel.innerHTML = S.cands.map(c => `<option value="${c.b.id}"${c === pick ? ' selected' : ''}>${L.buildLabel(c.b)}</option>`).join('');
  await loadCompare(pick.b.id, pick.image);
}
async function loadCompare(build, image) {
  const was = S.cmp;
  const C = { build, image, files: new Map(), funcs: new Map(), fn: null, insns: [], rows: [], labels: new Map(), pick: null,
              table: null, view: was ? was.view : 'image', sort: was ? was.sort : 'delta', show: was ? was.show : 'all', lib: was ? was.lib : false, q: was ? was.q : '' };
  S.cmp = C;
  const fl = await api('files', { build, image });
  C.files = new Map(fl.items.map(f => [f.id, f]));
  for (let start = 0; ; start += PAGE) {
    const a = await api('funcs', { build, image, start, count: PAGE });
    for (const f of a.items) C.funcs.set(f.id, f);
    if (C.funcs.size >= a.total || !a.items.length) break;
  }
  if (S.cmp !== C) return;
  if (!(S.fn && S.image && S.fn.image === S.image.id)) return;     // A's function comes with its image
  await openCompareFunc(S.tok);
  setHash();
  await renderSide();
}
// B's function for A's (MATCH func=): its whole listing in B's column
async function openCompareFunc(tok) {
  const C = S.cmp, fn = S.fn;
  if (!C || !fn) return;
  const m = await api('match', B({ func: fn.id, other: C.build }));
  if (tok !== S.tok || S.cmp !== C) return;
  C.fn = null; C.items = m.items;
  if (!m.items.length) {
    $('code-b-title').textContent = `build ${C.build}: no ${L.baseName(fn.name)}`;
    $('code-b-info').textContent = '';
    $('code-b').innerHTML = `<p class="note">Build ${C.build} has no function of this name in this source file: inlined everywhere, dropped as unused, or named otherwise.</p>`;
    return;
  }
  const pick = m.items.find(x => x.id === C.pick) || m.items.find(x => x.name === fn.name) || m.items[0];
  let a = null, insns = [], rows = [];
  for (let start = 0; ; start += PAGE) {
    a = await api('func', { build: C.build, id: pick.id, start, count: PAGE });
    insns.push(...a.insns); rows.push(...a.rows);
    if (insns.length >= a.total || !a.insns.length) break;
  }
  if (tok !== S.tok || S.cmp !== C) return;
  C.fn = a; C.insns = insns; C.labels = L.labelsOf(insns);
  C.rows = L.remapRows(rows, pathB, idA);
  const ctxB = {
    rows: C.rows, labels: C.labels,
    start: id => (C.funcs.get(id) || {}).start,
    path: id => (id >= 0 ? (S.files.get(id) || {}).path : pathB(-1 - id)),
    line: (file, n) => { const t = file >= 0 && S.src.get(file); return t ? t.get(n) : undefined; },
  };
  const others = m.items.filter(x => x.id !== pick.id);
  $('code-b-title').innerHTML = `${L.esc(pick.name)}` + (others.length ? ` <span class="dim">also</span> ` +
    others.map(x => `<a class="ref" data-bpick="${x.id}">${L.esc(x.name)}</a>`).join(', ') : '');
  const dw = a.words - fn.words, di = insns.length - fn.total;
  const pct = fn.words ? `, ${dw > 0 ? '+' : ''}${Math.round((dw * 1000) / fn.words) / 10}%` : '';
  $('code-b-info').textContent = `build ${C.build}: ${a.words} words (${L.signed(dw)}${pct}), ${insns.length} instructions (${L.signed(di)})`;
  $('code-b-info').title = `B's function against A's (${fn.words} words, ${fn.total} instructions)`;
  $('code-b').innerHTML = L.asB(L.listingHtml(insns, ctxB, { prev: null })) || '<p class="note">no instructions</p>';
  $('code-b').scrollTop = 0;
}
function flashB(off) {
  let el = null;
  for (const x of $('code-b').querySelectorAll('.ins')) { if (+x.dataset.off <= off) el = x; else break; }
  if (!el) return;
  el.scrollIntoView({ block: 'center' });
  el.classList.remove('flash'); void el.offsetWidth; el.classList.add('flash');
}
// A's whole listing (the diff wants it)
async function loadAllA() { while (S.fn && S.loaded < S.fn.total) { const was = S.loaded; await loadMore(); if (S.loaded === was) break; } }

// the compare tab: the image's functions, this function's opcodes, or a diff
async function showCompare() {
  const C = S.cmp;
  if (!S.cmpOn || !C) { side('<p class="note">turn on "compare with" in the bar, and choose a build that has this image</p>'); return; }
  const v = C.view;
  const tools = `<div class="ctools">` + [['image', "the image's functions"], ['ops', 'opcodes'], ['diff', 'diff']].map(([k, t]) =>
    `<button data-cview="${k}"${v === k ? ' class="on"' : ''}>${t}</button>`).join('') + `<span>A build ${S.build}, B build ${C.build}</span></div>`;
  if (v === 'image') {
    side(tools + `<div class="ctools">show <select class="cshow">` +
      [['all', 'all'], ['both', 'in both'], ['a', 'only in A'], ['b', 'only in B'], ['clones', 'with clones']].map(([k, t]) =>
        `<option value="${k}"${C.show === k ? ' selected' : ''}>${t}</option>`).join('') +
      `</select><label><input type="checkbox" class="clib"${C.lib ? ' checked' : ''}> library code</label>` +
      `<input class="cq" type="text" spellcheck="false" placeholder="a name's part" value="${L.esc(C.q)}"></div><div class="cbody"><p class="note">asking&hellip;</p></div>`);
    if (!C.table) {
      const items = [];
      let a = null;
      for (let start = 0; ; start += PAGE) {
        a = await api('cmp', B({ image: S.image.id, other: C.build, start, count: PAGE }));
        items.push(...a.items);
        if (items.length >= a.total || !a.items.length) break;
      }
      if (S.cmp !== C) return;
      C.table = { rows: L.cmpRows(items), sum: { a: a.a, b: a.b } };
    }
    renderCmpTable();
    return;
  }
  side(tools + '<div class="cbody"><p class="note">asking&hellip;</p></div>');
  const body = () => $('side').querySelector('.cbody');
  if (!S.fn) { body().innerHTML = '<p class="note">choose a function</p>'; return; }
  if (v === 'ops') {
    const oa = await api('ops', B({ func: S.fn.id })), ob = C.fn ? await api('ops', { build: C.build, func: C.fn.id }) : { ops: [] };
    if (S.cmp !== C || C.view !== 'ops') return;
    body().innerHTML = `<p class="kv dim">${L.esc(S.fn.name)}: A's opcodes beside B's${C.fn ? ` (${L.esc(C.fn.name)})` : ', and B has none'}</p>` + L.opsHtml(oa.ops, ob.ops);
    return;
  }
  await loadAllA();
  if (S.cmp !== C || C.view !== 'diff') return;
  body().innerHTML = C.fn ? L.diffHtml(L.diffOps(L.diffLines(S.insns, S.labels), L.diffLines(C.insns, C.labels)))
    : '<p class="note">B has no function to compare with</p>';
}
function renderCmpTable() {
  const C = S.cmp, el = $('side').querySelector('.cbody');
  if (!C || !C.table || !el) return;
  const rows = L.sortRows(L.filterRows(C.table.rows, { show: C.show, lib: C.lib, q: C.q }), C.sort);
  el.innerHTML = L.cmpTableHtml(rows, C.table.sum, { sort: C.sort, sel: S.fn && S.fn.id });
}

// ---------------------------------------------------------------- go to

async function gotoText(t) {
  t = t.trim();
  if (!t || !S.image) return;
  if (/^(0x[0-9a-f]+|\d+)$/i.test(t)) {
    const a = await api('at', B({ image: S.image.id, off: parseInt(t) }));
    if (a.func === null) { status(`${t}: not in the code (${S.image.code} words)`, true); return; }
    return go({ f: a.func, at: parseInt(t) });
  }
  const f = S.byName.get(t) || S.funcs.find(x => x.name.toLowerCase().includes(t.toLowerCase()));
  if (f) return go({ f: f.id });
  const s = await api('search', B({ q: t, kind: 'func', count: 1 }));
  if (s.items.length) return go({ f: s.items[0].id });
  status(`nothing called ${t}`, true);
}

// ---------------------------------------------------------------- events

document.addEventListener('click', e => {
  // comparing: the tab's views and its table, and B's column's links
  const cv = e.target.closest('[data-cview]');
  if (cv && S.cmp) { S.cmp.view = cv.dataset.cview; renderSide(); return; }
  const cs = e.target.closest('[data-csort]');
  if (cs && S.cmp) { S.cmp.sort = cs.dataset.csort; renderCmpTable(); return; }
  const cr = e.target.closest('[data-cf],[data-cbf]');
  if (cr) {
    if (cr.dataset.cf) go({ f: +cr.dataset.cf });
    else status(`only in build ${S.cmp ? S.cmp.build : 'B'}: build ${S.build} has no function of this name and file`);
    return;
  }
  const bp = e.target.closest('[data-bpick]');
  if (bp && S.cmp) { S.cmp.pick = +bp.dataset.bpick; openCompareFunc(S.tok).then(renderSide).catch(fail); return; }
  const bl = e.target.closest('a[data-bfn],a[data-bgl],a[data-bat]');
  if (bl && S.cmp) {
    if (bl.dataset.bfn) {
      const n = (S.cmp.funcs.get(+bl.dataset.bfn) || {}).name, f = n && (S.byName.get(n) || S.byName.get(L.baseName(n)));
      if (f) go({ f: f.id }); else status(`build ${S.build} has no ${n ? L.baseName(n) : 'such function'}`);
    } else if (bl.dataset.bat) flashB(+bl.dataset.bat);
    else status(`a global of build ${S.cmp.build}: open that build to see who uses it`);
    return;
  }
  const more = e.target.closest('[data-more]');
  if (more && S.shown) {
    const w = S.shown;
    if (more.dataset.more === 'up') w.lo = Math.max(1, w.lo - 200); else w.hi = w.hi + 200;
    showSource(w.arg).catch(fail);
    return;
  }
  const sl = e.target.closest('[data-srcline]');
  if (sl) { gotoLine(sl.dataset.srcline).catch(fail); return; }
  const tab = e.target.closest('[data-tab]');
  if (tab) {
    const box = tab.parentElement.id;
    if (box === 'list-tabs') {
      S.listTab = tab.dataset.tab;
      for (const b of $(box).querySelectorAll('button')) b.classList.toggle('active', b === tab);
      if (S.listTab === 'search') search().catch(fail); else renderList();
    } else { S.sideTab = tab.dataset.tab; renderSide(); }
    return;
  }
  const row = e.target.closest('#list .row');
  if (row) {
    if (row.dataset.f) go({ f: +row.dataset.f });
    else if (row.dataset.file) { S.sideTab = 'source'; S.shown = null; renderTabsOnly(); showSource(+row.dataset.file).catch(fail); }
    else if (row.dataset.s) {
      const [kind, id] = row.dataset.s.split(':');
      if (kind === 'func') go({ f: +id });
      else if (kind === 'global') go({ g: +id, name: row.dataset.name });
      else if (kind === 'image') loadImage(+id).then(() => go({ f: firstFunc().id })).catch(fail);
      else { S.sideTab = 'source'; S.shown = null; renderTabsOnly(); showSource(+id).catch(fail); }
    }
    return;
  }
  const a = e.target.closest('a[data-fn],a[data-gl],a[data-at]');
  if (!a) return;
  if (a.dataset.gl) go({ g: +a.dataset.gl, name: a.dataset.name });
  else if (a.dataset.fn) go({ f: +a.dataset.fn, at: a.dataset.at !== undefined ? +a.dataset.at : undefined });
  else { const at = +a.dataset.at; if (S.fn) reach(at, S.tok).then(() => flash(at)); }
});
function renderTabsOnly() { for (const b of $('side-tabs').querySelectorAll('button')) b.classList.toggle('active', b.dataset.tab === S.sideTab); }
// an instruction clicked: it, and the others from its source line, marked
$('code').addEventListener('click', e => {
  const ins = e.target.closest('.ins');
  if (!ins || e.target.closest('a')) return;
  if (ins.dataset.line) { markLine(ins.dataset.line); return; }
  for (const x of $('code').querySelectorAll('.ins.hl')) x.classList.remove('hl');
  ins.classList.add('hl');
});
// B's column: an instruction clicked marks its line in both
$('code-b').addEventListener('click', e => {
  const ins = e.target.closest('.ins');
  if (!ins || e.target.closest('a')) return;
  if (ins.dataset.line) { markLine(ins.dataset.line); return; }
  for (const x of $('code-b').querySelectorAll('.ins.hl')) x.classList.remove('hl');
  ins.classList.add('hl');
});
$('cmpon').addEventListener('change', e => setCompare(e.target.checked).catch(fail));
$('cbuilds').addEventListener('change', e => {
  const c = S.cands.find(x => x.b.id === +e.target.value);
  if (!c) return;
  S.cmpWant = c.b.id;
  loadCompare(c.b.id, c.image).catch(fail);
});
// the compare tab's filters
$('side').addEventListener('change', e => {
  if (!S.cmp) return;
  if (e.target.matches('.cshow')) { S.cmp.show = e.target.value; renderCmpTable(); }
  if (e.target.matches('.clib')) { S.cmp.lib = e.target.checked; renderCmpTable(); }
});
$('side').addEventListener('input', e => { if (S.cmp && e.target.matches('.cq')) { S.cmp.q = e.target.value; renderCmpTable(); } });
$('code').addEventListener('scroll', () => {
  const c = $('code');
  if (c.scrollTop + c.clientHeight > c.scrollHeight - 400) loadMore();
});
$('builds').addEventListener('change', async e => {
  try {
    const path = S.image && S.image.path;
    S.build = +e.target.value; S.image = null; S.fn = null; S.src = new Map(); S.gnames = new Map(); S.cmp = null;
    await loadImages();
    const im = S.images.find(x => x.path === path) || S.images[0];
    await loadImage(im.id);
    go({ f: firstFunc().id });
  } catch (err) { fail(err); }
});
$('goto').addEventListener('keydown', e => { if (e.key === 'Enter') gotoText(e.target.value).catch(fail); });
$('filter').addEventListener('input', () => { if (S.listTab !== 'search') renderList(); });
$('filter').addEventListener('keydown', e => { if (e.key === 'Enter' && S.listTab === 'search') search().catch(fail); });
$('sort').addEventListener('change', renderList);
$('skind').addEventListener('change', () => search().catch(fail));
$('back').addEventListener('click', () => { if (S.hpos > 0) go(S.hist[--S.hpos], false); });
$('fwd').addEventListener('click', () => { if (S.hpos < S.hist.length - 1) go(S.hist[++S.hpos], false); });
document.addEventListener('keydown', e => {
  if (e.altKey && e.key === 'ArrowLeft') { $('back').click(); e.preventDefault(); }
  if (e.altKey && e.key === 'ArrowRight') { $('fwd').click(); e.preventDefault(); }
  if (e.key === '/' && !['INPUT', 'SELECT'].includes(document.activeElement.tagName)) { $('filter').focus(); e.preventDefault(); }
});

// ---------------------------------------------------------------- start

async function start() {
  const h = L.parseHash(location.hash);
  if (!(await loadBuilds(h.b))) return;
  await loadImages();
  if (!S.images.length) { status(`build ${S.build} has no images`, true); return; }
  // &c=BUILD: comparing with that build, once a function is open
  S.cmpWant = h.c;
  if (h.g !== undefined) await go({ g: h.g });
  else if (h.f !== undefined) await go({ f: h.f, at: h.at });
  else {
    const im = S.images.find(x => x.id === h.i) || S.images.find(x => /(^|\/)c4ix-hello\.c4r$/.test(x.path)) || S.images[0];
    await loadImage(im.id);
    await go({ f: firstFunc().id });
  }
  if (h.c !== undefined) await setCompare(true);
}
// an address typed or pasted, or the browser's own back and forward
window.addEventListener('hashchange', () => {
  const h = L.parseHash(location.hash);
  if (h.g !== undefined) go({ g: h.g });
  else if (h.f !== undefined) go({ f: h.f, at: h.at });
});
start().catch(fail);
