// ce-page.mjs - the code engine's page (src/c4ix/ce/www) checked in Node,
// for test-ce-lisp (docs/codeengine.md, M1.6): its HTML from answers shaped
// as cedb's, with every kind of operand, a listing in pages, source, and
// references; and that ce.js uses only what ce-lib.js exports and the
// elements index.html has. A look in a browser is by hand.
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
        { image: 0, from: 5, fromsym: null, at: 114, kind: 5, target: 300, delta: 0 }],
};
const at = new Map(insns.map(i => [i.off, i]));
const rh = L.refsHtml(refs, { name: id => ({ 7: 'printf<', 44: 'qsort' })[id], gname: id => (id === 12 ? 'counter' : undefined),
  text: off => (at.has(off) ? L.operandText(at.get(off)) : undefined) });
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

// ce.js against ce-lib.js and index.html
const js = readFileSync(join(WWW, 'ce.js'), 'utf8'), html = readFileSync(join(WWW, 'index.html'), 'utf8');
const used = new Set([...js.matchAll(/\bL\.(\w+)/g)].map(m => m[1]));
const missing = [...used].filter(x => !(x in L));
check(!missing.length, `ce.js uses what ce-lib.js has not: ${missing.join(' ')}`);
const ids = new Set([...js.matchAll(/\$\('([\w-]+)'\)/g)].map(m => m[1]));
const noel = [...ids].filter(id => !html.includes(`id="${id}"`) && !js.includes(`id="${id}"`));
check(!noel.length, `ce.js wants elements index.html has not: ${noel.join(' ')}`);
check(/<script type="module" src="ce.js">/.test(html) && /href="ce.css"/.test(html), 'index.html loads ce.js and ce.css');

if (!fail) console.log(`  ok    ${label}the page (src/c4ix/ce/www): ${n} checks of its HTML from cedb's answers, and ce.js against ce-lib.js and index.html`);
process.exit(fail);
