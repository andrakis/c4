// ce-page.mjs - the code engine's page (src/c4ix/ce/www) checked in Node,
// for test-ce-lisp (docs/codeengine.md, M1.6): its HTML from answers shaped
// as cedb's, with every kind of operand, a listing in pages, source, and
// references; the image picker's tree of a build's folders, and the picker
// itself on elements of a stand-in (clicks in and outside it, a filter
// typed, its keys on folders and images); and
// that ce.js uses only what ce-lib.js exports and the elements index.html
// has. A look in a browser is by hand.
//
//   node tools/ce/ce-page.mjs [--label L]

import { readFileSync } from 'node:fs';
import { join, dirname } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const WWW = join(dirname(fileURLToPath(import.meta.url)), '..', '..', 'src', 'c4ix', 'ce', 'www');
const L = await import(pathToFileURL(join(WWW, 'ce-lib.js')).href);
const label = process.argv.includes('--label') ? process.argv[process.argv.indexOf('--label') + 1] : '';
let fail = 0, n = 0;
const check = (cond, what) => { n++; if (!cond) { fail = 1; console.log(`  FAIL  ${label}the page: ${what}`); } };
// the text an HTML fragment shows
const text = h => h.replace(/<[^>]*>/g, '').replace(/&lt;/g, '<').replace(/&gt;/g, '>').replace(/&quot;/g, '"').replace(/&amp;/g, '&');

// a function as FUNC answers it: each kind of operand
const insns = [
  { off: 100, op: 'ENT', text: 'ENT  2' },
  { off: 102, op: 'LEA', text: 'LEA  [bp+2]' },
  { off: 104, op: 'IMM', text: 'IMM  "<b>hi</b>\\n"', kind: 4, target: 40, delta: 0 },
  { off: 106, op: 'JSR', text: 'JSR  printf', kind: 1, target: 7, delta: 0 },
  { off: 108, op: 'IMM', text: 'IMM  &counter+4', kind: 3, target: 12, delta: 4 },
  { off: 110, op: 'BZ', text: 'BZ   L1', label: 118 },
  { off: 112, op: 'IMM', text: 'IMM  &cmp', kind: 2, target: 9, delta: 0 },
  { off: 114, op: 'JSR', text: 'JSR  ext_fn', kind: 5, target: 300, delta: 0 },
  { off: 116, op: 'JMP', text: 'JMP  other+3', kind: 7, target: 9, delta: 3 },
  { off: 118, op: 'IMM', text: 'IMM  4294967296' },
  { off: 120, op: 'BNZ', text: 'BNZ  L1', label: 118 },
  { off: 122, op: 'LEV', text: 'LEV' },
  { off: 123, op: '.word', text: '.word 7' },
];
// calls c4rlink left out (kind 11): the ADJ 0 and the IMM k they became
const stubs = [
  { off: 200, op: 'ADJ', text: 'ADJ  0', kind: 11, target: 310, delta: 0, name: 'I_StartFrame' },
  { off: 202, op: 'IMM', text: 'IMM  1', kind: 11, target: 320, delta: 0, name: 'is_<on>' },
  { off: 204, op: 'ADJ', text: 'ADJ  0', kind: 11, target: 0, delta: 0, name: '' },
  { off: 206, op: 'ADJ', text: 'ADJ  0' },
];
const rows = [{ off: 100, file: 3, line: 10 }, { off: 106, file: 3, line: 11 }, { off: 118, file: 3, line: 12 }, { off: 122, file: null, line: 0 }];
const funcs = new Map([[7, { start: 500 }], [9, { start: 600 }]]);
const ctx = (labels, src) => ({
  rows, labels, start: id => (funcs.get(id) || {}).start,
  path: id => (id === 3 ? 'src/<x>/hello.c' : undefined), line: src ? (f, l) => (f === 3 ? `  line ${l} <&>` : undefined) : undefined,
});
const labels = L.labelsOf(insns);
const whole = L.listingHtml(insns, ctx(labels));
check(labels.size === 1 && labels.get(118) === 'L1', 'the branches\' label named at its target');
for (const ins of insns) check(whole.includes(`data-off="${ins.off}"`), `instruction ${ins.off} shown`);
check(/data-off="118"[^]*?<span class="lb">L1:<\/span>/.test(whole), 'L1: where the branches go');
check(whole.includes('data-fn="7">printf</a>'), 'a call a link to its function');
check(whole.includes('data-fn="9">&amp;cmp</a>') && whole.includes('function pointer'), 'an address taken a link, called a pointer');
check(whole.includes('data-gl="12" data-name="counter">&amp;counter+4</a>'), 'a global a link, by its name without the offset');
check(whole.includes('data-fn="9" data-at="603">other+3</a>'), 'a jump into a function a link to its offset');
check(whole.includes('<a class="ref" data-at="118">L1</a>'), 'a branch a link to its label');
check(whole.includes('&lt;b&gt;hi&lt;/b&gt;') && !whole.includes('<b>hi'), 'a string\'s text escaped');
check(whole.includes('unresolved'), 'an extern said to be unresolved');
check(whole.includes('0x100000000'), 'a 64-bit constant shown whole, in hex too');
check(whole.includes('argument 1 from the last') && whole.includes('2 local words'), 'ENT and [bp+N] explained');
check(whole.includes('class="ins band word"') && whole.includes('(not code)'), '.word not code');
check((whole.match(/class="fnhead"/g) || []).length === 3 && whole.includes('src/&lt;x&gt;/hello.c:10'), 'a heading for each source row, its path escaped');
check(!/data-line="null/.test(whole), 'compiler-made code no source line');
const sl = L.listingHtml(stubs, ctx(new Map()));
const sline = off => text(sl.slice(sl.indexOf(`data-off="${off}"`), sl.indexOf('</div>', sl.indexOf(`data-off="${off}"`))));
check(sline(200).includes('ADJ0 ; call to empty I_StartFrame removed by c4rlink') && !sline(200).includes('argument word'),
  'a call c4rlink left out said to be one, by name, not "drop 0 argument words"');
check(sline(202).includes('call to empty is_<on> removed by c4rlink: this is its result') && sl.includes('is_&lt;on&gt;'),
  'one that became IMM k said to be its result, the name escaped');
check(sline(204).includes('call to an empty function removed by c4rlink'), 'one with no name still said to be a call left out');
check(sline(206).includes('drop 0 argument words') && !sline(206).includes('c4rlink'), 'a plain ADJ 0 as before');
// in two pages, as the page fetches a large function: the same listing
const st = { prev: null }, lab2 = L.labelsOf(insns.slice(0, 6));
L.labelsOf(insns.slice(6), lab2);
const paged = L.listingHtml(insns.slice(0, 6), ctx(lab2), st) + L.listingHtml(insns.slice(6), ctx(lab2), st);
check(paged === whole, 'a listing fetched in two pages the same as whole');
const withSrc = L.listingHtml(insns, ctx(labels, true));
check(withSrc.includes('line 10 &lt;&amp;&gt;'), 'a heading the line\'s own text, when fetched (escaped)');
check(L.rowAt(rows, 99) === null && L.rowAt(rows, 107).line === 11 && L.rowAt(rows, 500).off === 122, 'the row an offset came from');

// source
const csrc = ['#include <stdio.h>', 'int main() { /* a <comment>', ' still */ printf("%d <x>\\n", 1); }', '// a & b', "char c = '\"';"];
const sh = L.sourceHtml(csrc, 20, { file: 3, mine: new Set([21, 22]), counts: new Map([[22, 5]]), cur: 22 });
const lines = [...sh.matchAll(/<div class="ln[^"]*" id="L(\d+)"/g)].map(m => +m[1]);
check(lines.join() === '20,21,22,23,24', 'source lines numbered from the first asked');
check(/id="L21"[^>]*box-shadow/.test(sh) && !/id="L20"[^>]*box-shadow/.test(sh), 'the function\'s lines marked');
check(sh.includes('class="ln in cur" id="L22"') && sh.includes('<span class="cnt">5</span>'), 'the line marked, and its instructions counted');
check(sh.includes('data-srcline="3:24"'), 'a line\'s number a link to its code');
const shown = text(sh.replace(/<span class="no[^>]*>\d+<\/span><span class="cnt">\d*<\/span>/g, '').replace(/<\/div>/g, '\n'));
check(shown === csrc.map(l => l + '\n').join(''), 'the source\'s text, coloured, as it is');
check(L.highlight('int x; /* y */ "s"').includes('<span class="kw">int</span>') && L.highlight('/* y */').includes('class="cm"'), 'keywords and comments coloured');
check(!L.highlight('a <b> & "<c>"').match(/<b>|<c>/), 'source escaped');

// references
const refs = {
  in: [{ image: 0, from: 7, fromsym: null, at: 510, kind: 1, target: 5, delta: 0 }, { image: 0, from: 7, fromsym: null, at: 520, kind: 1, target: 5, delta: 0 },
       { image: 0, from: 44, fromsym: null, at: 900, kind: 2, target: 5, delta: 0 }, { image: 0, from: null, fromsym: 12, at: 64, kind: 8, target: 5, delta: 0 }],
  out: [{ image: 0, from: 5, fromsym: null, at: 106, kind: 1, target: 7, delta: 0 }, { image: 0, from: 5, fromsym: null, at: 107, kind: 1, target: 7, delta: 0 },
        { image: 0, from: 5, fromsym: null, at: 108, kind: 3, target: 12, delta: 4 }, { image: 0, from: 5, fromsym: null, at: 104, kind: 4, target: 40, delta: 0 },
        { image: 0, from: 5, fromsym: null, at: 114, kind: 5, target: 300, delta: 0 },
        { image: 0, from: 5, fromsym: null, at: 200, kind: 11, target: 310, delta: 0 }],
};
const at = new Map([...insns, ...stubs].map(i => [i.off, i]));
const rh = L.refsHtml(refs, { name: id => ({ 7: 'printf<', 44: 'qsort' })[id], gname: id => (id === 12 ? 'counter' : undefined),
  text: off => (at.has(off) ? L.operandText(at.get(off)) : undefined), stub: off => (at.has(off) ? at.get(off).name : undefined) });
check(/calls left out by c4rlink \(empty functions\) \(1\)[^]*data-fn="5" data-at="200">I_StartFrame<\/a>/.test(rh),
  'the calls c4rlink left out listed, each a link to where it was');
check(/called or taken by \(2\)/.test(rh), 'callers, each once');
check(rh.includes('call at 0x1fe') && rh.includes('call at 0x208') && rh.includes('address at 0x384'), 'each call\'s place');
check(rh.includes('printf&lt;') && !rh.includes('printf<'), 'names escaped');
check(/stored in data \(1\)[^]*data-gl="12"/.test(rh), 'a pointer to it in data, by its global');
check(/calls \(1\)/.test(rh) && /globals \(1\)[^]*>counter</.test(rh), 'callees and globals, each once');
check(/strings \(1\)[^]*&lt;b&gt;hi/.test(rh) && /unresolved \(1\)[^]*ext_fn/.test(rh), 'strings and externs from the listing');
const uh = L.usersHtml('counter', { target: 12, total: 3, items: [{ from: 5, at: 108 }, { from: 5, at: 130 }, { from: 7, at: 9 }] }, { name: id => (id === 5 ? 'main' : undefined) });
check(/used by \(2\)/.test(uh) && uh.includes('function 7') && uh.includes('0x82'), 'a global\'s users, each once, with their places');

// the page's place
const h = L.makeHash({ b: 2, i: 3, f: 40, at: 7 });
check(h === '#b=2&i=3&f=40&at=7' && JSON.stringify(L.parseHash(h)) === JSON.stringify({ b: 2, i: 3, f: 40, at: 7, g: undefined }), 'the hash, both ways');
check(L.parseHash('#f=abc&g=5').f === undefined && L.parseHash('#f=abc&g=5').g === 5, 'a hash\'s number that is not one ignored');

// the image picker: the tree of a build's folders (ce-stage.mjs's layout), its HTML
const ims = [
  { id: 0, path: 'games/duke3d/c4ix-duke3d.c4r', bits: 32, funcs: 900 }, { id: 1, path: 'games/duke3d/duke3d.c4r', bits: 32, funcs: 880 },
  { id: 2, path: 'games/bsdgames/c4ix-bsdgames-pig.c4r', bits: 32, funcs: 20 }, { id: 3, path: 'src/c4ix/c4ix-sh.c4r', bits: 32, funcs: 300 },
  { id: 4, path: 'lib/c4ix-libc.c4s', bits: 32, funcs: 400 }, { id: 5, path: 'flat.c4r', bits: 64, funcs: 3 },
  { id: 6, path: 'games/<x>&/a"b.c4r', bits: 32, funcs: 1 },
];
const tree = L.imageTree(ims);
check(tree.n === 7 && tree.dirs.get('games').n === 4 && tree.dirs.get('games').dirs.get('duke3d').n === 2 && tree.files.length === 1, 'the tree: folders counted, a flat path at the top');
const dirs = h => [...h.matchAll(/data-dir="([^"]*)"/g)].map(m => m[1]);
const shut = L.treeHtml(tree, {}).html;
check(dirs(shut).join() === 'games,lib,src' && shut.includes('data-img="5"') && !/data-img="[0-4]"/.test(shut), 'shut: the top folders (sorted) and the flat image, nothing inside them');
check(/data-dir="games"[^>]*>.*?games\/ <span class="m">4<\/span>/.test(shut), "a folder's count of images");
const g = L.treeHtml(tree, { open: new Set(['games']) }).html;
check(dirs(g).join() === 'games,games/&lt;x&gt;&amp;,games/bsdgames,games/duke3d,lib,src' && !/data-img="[0-26]"/.test(g), 'games opened: its folders (a name escaped), their images still shut');
const d = L.treeHtml(tree, { open: new Set(['games', 'games/duke3d']), sel: 1, hi: 0 });
check(d.html.indexOf('data-img="0"') < d.html.indexOf('data-img="1"') && /class="timg sel" data-img="1"/.test(d.html) && /class="timg hi" data-img="0"/.test(d.html),
  'an open folder: its images by name, the chosen one and the one the keys are on marked');
check(d.shown.join() === '0,1,5', 'the images shown, in order');
const f = L.treeHtml(tree, { q: 'DUKE' });
check(f.shown.join() === '0,1' && dirs(f.html).join() === 'games,games/duke3d', 'a filter: its matches (any case), their folders opened, the rest left out');
check(L.imageMatch('sw.c4r')({ path: 'games/x/SW.C4R' }) && L.imageMatch('Doom C4R')({ path: 'games/doom/c4ix-doom.c4r' }), 'a filter matches a path of any case');
check(L.treeHtml(tree, { q: 'c4ix duke' }).shown.join() === '0' && L.treeHtml(tree, { q: 'zzz' }).html.includes('none'), "a filter's words each in the path; none: said");
check(L.treeHtml(tree, { q: 'a"b' }).html.includes('a&quot;b.c4r') && !L.treeHtml(tree, { q: 'x' }).html.includes('<x>'), 'names escaped');
check(L.dirsOf('games/duke3d/x.c4r').join() === 'games,games/duke3d' && !L.dirsOf('flat.c4r').length, 'the folders a path is in');

// the picker on elements of a stand-in (no browser): a click's target
// answers closest() as the tree's HTML would, and a click goes as a
// browser sends it: down through the picker's root (its capture
// listeners), to the element clicked, then up to the document. A folder's
// row clicked is made again by the tree's listener before the document
// hears of it, so the panel must stay open without asking the page where
// that row is (2026-12-26: it shut, as ce.js asked root.contains())
const elem = () => ({ textContent: '', title: '', innerHTML: '', hidden: true, value: '', on: {},
  addEventListener(t, fn, cap) { const k = cap ? 'cap:' + t : t; (this.on[k] = this.on[k] || []).push(fn); },
  fire(t, ev = {}) { for (const fn of this.on[t] || []) fn(ev); } });
const pe = { root: elem(), doc: elem(), button: elem(), panel: elem(), q: elem(), tree: elem(), count: elem() };
const picked = [];
const pk = L.imagePicker(pe, id => picked.push(id));
const hit = (attr, v) => ({ target: { closest: sel => (sel === `[data-${attr}]` ? { dataset: { [attr]: String(v) } } : null) } });
// a click on WHERE (tree, button, q; out: somewhere else in the page)
const click = (where, ev = {}) => { if (where !== 'out') { pe.root.fire('cap:click', ev); pe[where].fire('click', ev); } pe.doc.fire('click', ev); };
// a key at the filter: whether the picker took it (preventDefault)
const key = k => { let took = false; pe.q.fire('keydown', { key: k, preventDefault() { took = true; } }); return took; };
const rowHi = () => (pe.tree.innerHTML.match(/class="t(?:dir|img)[^"]* hi" data-(?:dir|img)="([^"]*)"/) || [])[1];
pk.set(ims);
check(pe.button.textContent === 'no image' && pe.panel.hidden, 'set: no image chosen yet, the panel shut');
pk.select(1);
check(pe.button.textContent === 'games/duke3d/duke3d.c4r' && pk.state.open.has('games') && pk.state.open.has('games/duke3d'), "select: the button says the image, its folders opened");
click('button');
check(!pe.panel.hidden && /class="timg sel hi" data-img="1"/.test(pe.tree.innerHTML) && pe.count.textContent === '3 shown of 7 images',
  'the button: the panel open (the document not shutting it), the chosen image shown and the keys on it');
click('tree', hit('dir', 'lib'));
check(!pe.panel.hidden && pe.tree.innerHTML.includes('data-img="4"') && pk.state.open.has('lib') && rowHi() === 'lib',
  'a folder clicked: opened, the panel still open, the keys on it');
click('tree', hit('dir', 'lib'));
check(!pe.panel.hidden && !pe.tree.innerHTML.includes('data-img="4"'), '... and clicked again: shut, the panel still open');
click('tree', hit('dir', 'games'));
check(!pe.panel.hidden && !pe.tree.innerHTML.includes('data-img="1"') && pk.state.open.has('games/duke3d'), '... a folder with an open one in it shut: the panel open');
click('tree', hit('dir', 'games'));
check(!pe.panel.hidden && pe.tree.innerHTML.includes('data-img="1"'), '... opened again, what was open in it still open');
click('tree', hit('img', 1));
check(!picked.length && pe.panel.hidden, 'the chosen image clicked again: nothing asked, the panel shut');
click('button');
click('out');
check(pe.panel.hidden && !picked.length, 'a click outside the picker: the panel shut, nothing picked');
click('button'); click('button');
check(pe.panel.hidden, 'the button again: shut');
click('button');
click('q');
check(!pe.panel.hidden, 'a click in the filter: the panel still open');
pe.q.value = 'pig'; pe.q.fire('input');
check(pe.tree.innerHTML.includes('data-img="2"') && pk.state.shown.join() === '2' && pe.count.textContent === '1 shown of 7 images', 'typed: the matches only');
key('Enter');
check(picked.join() === '2' && pe.panel.hidden, 'Enter on no row: the first match picked, the panel shut');
click('button');
pe.q.value = 'duke'; pe.q.fire('input');
check(pk.state.rows.join() === 'games,games/duke3d,0,1', "the rows the keys go along: a filter's folders and matches");
key('ArrowDown');
check(rowHi() === 'games' && /class="tdir open hi" data-dir="games"/.test(pe.tree.innerHTML), 'Down: on the first row, a folder');
check(key(' ') && !pe.panel.hidden && !pe.tree.innerHTML.includes('data-img="0"') && pk.state.rows.join() === 'games',
  'Space on a folder: shut (under a filter too), the panel still open');
check(key(' ') && pk.state.rows.join() === 'games,games/duke3d,0,1', '... Space again: open');
key('ArrowDown');
check(key('Enter') && !pe.panel.hidden && !picked.slice(1).length && pk.state.rows.join() === 'games,games/duke3d',
  'Enter on a folder: shut, nothing picked, the panel still open');
check(key('ArrowRight') && pk.state.rows.join() === 'games,games/duke3d,0,1', '... Right: opened');
check(!key('ArrowRight'), '... Right on an open folder: left to the filter (its caret)');
check(key('ArrowLeft') && pk.state.rows.join() === 'games,games/duke3d', '... Left: shut');
key('Enter');
key('ArrowDown');
check(rowHi() === '0' && !key(' ') && !key('ArrowLeft') && !pe.panel.hidden, 'Down onto an image: Space and Left left to the filter');
key('ArrowDown'); key('ArrowDown');
check(pk.state.hi === 'games', 'Down past the last: round to the first');
key('ArrowUp'); key('ArrowUp');
check(pk.state.hi === 0, 'Up: back along the rows');
pe.q.value = 'duke '; pe.q.fire('input');
check(!pk.state.closed.size && pk.state.hi === null, 'typed again: the folders shut by hand open again, the keys on no row');
key('ArrowDown'); key('ArrowDown'); key('ArrowDown');
check(key('Enter') && picked.join() === '2,0' && pe.panel.hidden, 'Enter on an image: that one picked, the panel shut');
click('button'); key('Escape');
check(pe.panel.hidden && picked.length === 2, 'Escape: shut, nothing picked');
pe.q.value = ''; pk.set(ims.slice(0, 2));
check(pe.button.textContent === 'no image' && !pk.state.open.size && pe.count.textContent === '0 shown of 2 images', "another build's images: the tree again, its folders shut");

// two builds compared (plan-cegcc C3)
const bl = [{ id: 1, label: '64-bit disk', rev: 'abcdef0123456', bits: '64' }, { id: 2, compiler: 'c4lc c4pc 1234abcd', cflags: '-O -mfuse -g', bits: '32', set: 'cmp-x' },
  { id: 3, compiler: 'gcc 16.2.0 c4-gcc e03151a1', cflags: '-O2 -g', bits: '32', set: 'cmp-x' }, { id: 4, compiler: 'c4lc c4pc 1234abcd', cflags: '-O -g', bits: '32', set: 'cmp-y' },
  { id: 5, compiler: 'x<y>', bits: '32' }];
check(L.buildLabel(bl[0]) === '1: 64-bit disk, abcdef0123 64-bit' && L.buildLabel(bl[1]) === '2: c4lc -O -mfuse -g, 32-bit (cmp-x)' &&
  L.buildLabel(bl[2]) === '3: gcc -O2 -g, 32-bit (cmp-x)' && L.buildLabel(bl[4]) === '5: x&lt;y&gt;, 32-bit', "a build's label: its compiler and flags, else as before; escaped");
check(L.compareOrder(bl, 2).map(b => b.id).join() === '3,5,4,1' && L.compareOrder(bl, 1).map(b => b.id).join() === '5,4,3,2', "the builds to compare with: A's set first, then the newest; never A");
check(L.baseName('sq.constprop.0') === 'sq' && L.baseName('f.cold') === 'f' && L.baseName('main') === 'main' && L.baseName('<udiv>') === '<udiv>', "a function's base name: up to the first dot");
check([null, '<c4lc softfp>', 'src/c4ix/libc/printf.c', 'src/c4ix/include/libc.h', 'include/stdio.h', '../../gcc/libgcc/libgcc2.c', 'libgcc/c4udiv.c'].every(L.isLibrary) &&
  !['games/doom/r_draw.c', 'src/c4ix/user/hello.c', 'ports/sqlite/sqlite3.c', 'src/c4ix/libcx.c'].some(L.isLibrary), 'library code: no file, a pseudo-file, libc, the headers, libgcc');
const citems = [
  { name: 'main', file: 'src/a.c', a: [{ id: 1, name: 'main', words: 20, insns: 12 }], b: [{ id: 11, name: 'main', words: 10, insns: 6 }] },
  { name: 'sq', file: 'src/"q".c', a: [{ id: 2, name: 'sq', words: 8, insns: 5 }], b: [{ id: 12, name: 'sq.constprop.0', words: 4, insns: 3 }, { id: 13, name: 'sq', words: 6, insns: 4 }] },
  { name: 'helper', file: 'src/a.c', a: [{ id: 3, name: 'helper', words: 5, insns: 4 }], b: [] },
  { name: 'newb', file: 'src/b.c', a: [], b: [{ id: 14, name: 'newb', words: 7, insns: 5 }] },
  { name: 'memcpy', file: 'src/c4ix/libc/string.c', a: [{ id: 4, name: 'memcpy', words: 30, insns: 20 }], b: [{ id: 15, name: 'memcpy', words: 30, insns: 20 }] },
  { name: '<udiv>', file: null, a: [{ id: 5, name: '<udiv>', words: 9, insns: 7 }], b: [{ id: 16, name: '<udiv>', words: 9, insns: 7 }] },
];
const crows = L.cmpRows(citems), byN = Object.fromEntries(crows.map(r => [r.name, r]));
check(byN.main.d === -10 && byN.main.pct === -50 && byN.main.ai === 12 && byN.main.bi === 6 && byN.main.aId === 1 && byN.main.bId === 11 && !byN.main.only,
  'a row: words and instructions of each side, B - A and its percent, its functions');
check(byN.sq.b === 10 && byN.sq.clones && byN.sq.d === 2 && byN.sq.pct === 25 && byN.sq.names.join() === 'sq,sq.constprop.0,sq', "clones: a side's functions summed, the row said to have clones");
check(byN.helper.only === 'a' && byN.helper.b === 0 && byN.newb.only === 'b' && byN.newb.pct === null && byN.newb.aId === null && byN.memcpy.lib && byN['<udiv>'].lib && !byN.main.lib,
  'only in A, only in B (no percent), library code');
const names = rs => rs.map(r => r.name).join();
check(names(L.filterRows(crows)) === 'main,sq,helper,newb' && names(L.filterRows(crows, { lib: true })).split(',').length === 6, 'library code hidden unless asked for');
check(names(L.filterRows(crows, { show: 'both' })) === 'main,sq' && names(L.filterRows(crows, { show: 'a' })) === 'helper' &&
  names(L.filterRows(crows, { show: 'b' })) === 'newb' && names(L.filterRows(crows, { show: 'clones' })) === 'sq' && names(L.filterRows(crows, { q: 'MA' })) === 'main',
  'the filters: in both, only in A, only in B, with clones, a name (any case)');
const fr = L.filterRows(crows);
check(names(L.sortRows(fr)) === 'main,helper,sq,newb' && names(L.sortRows(fr, '-delta')) === 'newb,sq,helper,main' && names(L.sortRows(fr, 'pct')) === 'helper,main,sq,newb' &&
  names(L.sortRows(fr, 'name')) === 'helper,main,newb,sq' && names(L.sortRows(fr, 'a')) === 'main,sq,helper,newb' && names(L.sortRows(fr, 'b')) === 'main,sq,newb,helper',
  'the orders: by B - A both ways, by percent (none last), by name, by either side biggest first');
check(names(L.sortRows([{ ...byN.main, name: 'b', file: 'y' }, { ...byN.main, name: 'b', file: 'x' }, { ...byN.main, name: 'a' }])) === 'a,b,b' &&
  L.sortRows([{ ...byN.main, name: 'b', file: 'y' }, { ...byN.main, name: 'b', file: 'x' }])[0].file === 'x', 'ties by name, then file');
const tt = L.totals(fr);
check(tt.a === 33 && tt.b === 27 && tt.d === -6 && tt.pct === -18.2 && tt.n === 4 && L.totals([]).pct === null, "the rows' totals, and their percent");
const csum = { a: { code: 100, data: 40, memsz: 60, funcs: 5, insns: 60 }, b: { code: 80, data: 44, memsz: 60, funcs: 6, insns: 50 } };
const ct = L.cmpTableHtml(L.sortRows(fr), csum, { sort: 'delta', sel: 1 });
check(/<tr class="crow sel" data-cf="1"/.test(ct) && ct.includes('data-cbf="14"') && !ct.includes('data-cf="14"'), 'the table: a row a link to A\'s function, B\'s if only in B; the one shown marked');
check(text(ct).includes('only A') && text(ct).includes('only B') && text(ct).includes('-50%') && text(ct).includes('+25%') && ct.includes('clones'), 'only in A or B said; percents signed; clones said');
check(ct.includes('title="src/&quot;q&quot;.c; sq, sq.constprop.0, sq"'), "a row's file and its clones' names in its title, escaped");
check(/code words<\/td><td>100<\/td><td>80<\/td><td class="d less">-20 -20%/.test(ct) && /data bytes<\/td><td>40<\/td><td>44<\/td><td class="d more">\+4 \+10%/.test(ct),
  "the image's totals: code, data, B - A smaller or bigger marked");
check(ct.includes('data-csort="-delta" class="on"') && ct.includes('data-csort="name"') && text(ct).includes('4 shown: 33 words in A, 27 in B, -6 -18.2%'),
  'the heads sort (the one in use the other way); the shown rows counted');
const oh = L.opsHtml([{ op: 'PSHL', n: 3 }, { op: 'IMM', n: 2 }], [{ op: 'IMM', n: 4 }, { op: 'LEV', n: 1 }]);
const oord = [...oh.matchAll(/<td class="n">([^<]*)</g)].map(m => m[1]).join();
check(oord === 'IMM,PSHL,LEV' && /PSHL<\/td><td>3<\/td><td><\/td><td class="d less">-3/.test(oh) && /all<\/td><td>5<\/td><td>5<\/td><td class="d">0/.test(oh),
  "opcodes: both sides' counts, the most used first, B - A, the totals");
const dl = L.diffLines(insns, labels);
check(dl.includes('JSR printf') && dl.includes('ENT 2') && dl.includes('LEV') && dl[dl.indexOf('L1:') + 1] === 'IMM 4294967296' && !dl.some(l => /0x[0-9a-f]/.test(l)),
  "the diff's lines: op and operand, each label before its instruction, no offsets");
const dops = L.diffOps(['a', 'b', 'c'], ['a', 'x', 'c']);
check(dops.map(o => o.t + (o.a || o.b)).join() === '=a,-b,+x,=c' && L.diffOps(['a'], ['b'], 0) === null && L.diffOps([], ['q']).map(o => o.t).join() === '+',
  'the diff: the common lines kept, the rest each side; none when too long');
const dh = L.diffHtml(L.diffOps(['JSR <f>', 'LEV'], ['JSR <f>', 'ADJ 1', 'LEV']));
check(text(dh).includes('2 the same, 0 only in A, 1 only in B') && dh.includes('JSR &lt;f&gt;') && /class="dl add"><span><\/span><span>ADJ 1/.test(dh) && L.diffHtml(null).includes('too long'),
  'the diff as two columns, counted, escaped');
const rr = L.remapRows([{ off: 0, file: 5, line: 3 }, { off: 4, file: 6, line: 9 }, { off: 8, file: null, line: 0 }], id => ({ 5: 'src/a.c', 6: 'src/z.c' })[id], p => ({ 'src/a.c': 2 })[p]);
check(rr.map(r => r.file).join() === '2,-7,' && rr[0].line === 3 && rr[0].off === 0, "B's rows: a file of A's path A's id, else -1 - B's, none none");
const bh = L.asB(L.listingHtml(insns, ctx(labels)));
check(bh.includes('data-bfn="7">printf') && bh.includes('data-bgl="12"') && bh.includes('data-bat="118"') && !/ data-(fn|gl|at)="/.test(bh) && bh.includes('data-off="100"') && bh.includes('data-line="3:10"'),
  "B's listing: its links B's (data-bfn, data-bgl, data-bat), its offsets and lines kept");
const s2 = L.sourceHtml(['a', 'b', 'c'], 1, { file: 2, mine: new Set([1]), counts: new Map([[1, 4]]), countsB: new Map([[1, 2], [3, 5]]) });
check(/id="L1"[^]*?<span class="cnt big">4<\/span><span class="cnt cb">2<\/span>/.test(s2) && /class="ln in" id="L3"[^>]*box-shadow[^]*?<span class="cnt"><\/span><span class="cnt cb big">5<\/span>/.test(s2) &&
  !/id="L2"[^>]*box-shadow/.test(s2), "comparing: each line's count in A and in B, the bigger marked; a line of B's alone marked");
check(L.makeHash({ b: 2, f: 4, c: 3 }) === '#b=2&f=4&c=3' && L.parseHash('#b=1&c=7').c === 7 && L.parseHash('#b=1').c === undefined, 'the place: &c= the build compared with');

// ce.js against ce-lib.js and index.html
const js = readFileSync(join(WWW, 'ce.js'), 'utf8'), html = readFileSync(join(WWW, 'index.html'), 'utf8');
const used = new Set([...js.matchAll(/\bL\.(\w+)/g)].map(m => m[1]));
const missing = [...used].filter(x => !(x in L));
check(!missing.length, `ce.js uses what ce-lib.js has not: ${missing.join(' ')}`);
const ids = new Set([...js.matchAll(/\$\('([\w-]+)'\)/g)].map(m => m[1]));
const noel = [...ids].filter(id => !html.includes(`id="${id}"`) && !js.includes(`id="${id}"`));
check(!noel.length, `ce.js wants elements index.html has not: ${noel.join(' ')}`);
check(/<script type="module" src="ce.js">/.test(html) && /href="ce.css"/.test(html), 'index.html loads ce.js and ce.css');
check(/root: \$\('imgpick'\), doc: document/.test(js) && !/\.contains\(e\.target\)/.test(js), "ce.js gives the picker its root and the document, and asks no contains() of a click's target");

if (!fail) console.log(`  ok    ${label}the page (src/c4ix/ce/www): ${n} checks of its HTML from cedb's answers, and ce.js against ce-lib.js and index.html`);
process.exit(fail);
