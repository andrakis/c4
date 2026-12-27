// ce-stub-check.mjs - test-ce-stub's checks (tools/ce/test-ce-stub.sh): the
// calls c4rlink left out of stub-probe, from the image's STUB chunk
// (docs/c4-explorer.md 2.7) through libjs/c4r.js, a store, cedb's answer
// (ce-oracle.mjs, which test-ce-db holds cedb to) and the page.
//
//   node tools/ce/ce-stub-check.mjs DIR DB
//
// DIR holds the links test-ce-stub made: p.c4r (as c4rlink links by
// default), nogc.c4r (--no-gc), nostubs.c4r (--no-stubs), g0.c4r (-g0);
// DB the store ce-import.mjs made of p.c4r.

import { readFileSync } from 'node:fs';
import { join, dirname } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { readC4r, analyse, insnText } from '../../libjs/c4r.js';
import { Oracle } from './ce-oracle.mjs';
import { REF } from './ces1.mjs';

const [dir, db] = process.argv.slice(2);
const WWW = join(dirname(fileURLToPath(import.meta.url)), '..', '..', 'src', 'c4ix', 'ce', 'www');
const L = await import(pathToFileURL(join(WWW, 'ce-lib.js')).href);
let fail = 0;
const ok = (c, what, why = '') => { console.log(c ? `  ok    ${what}` : `  FAIL  ${what}${why ? ': ' + why : ''}`); if (!c) fail = 1; };
const load = f => { const img = readC4r(new Uint8Array(readFileSync(join(dir, f)))); return { img, a: analyse(img) }; };
const fn = (a, name) => a.funcs.find(f => f.name === name);
const inFn = (a, f) => a.insns.filter(i => i.off >= f.start && i.off < f.end);
const WANT = 'I_StartFrame always_one I_StartFrame';

// as c4rlink links by default: left out, noted, and the callees gone
{
  const { img, a } = load('p.c4r');
  ok(img.stub && img.stub.version === 1, 'p.c4r: a STUB chunk, version 1', img.stub ? `version ${img.stub.version}` : 'none');
  const calls = img.stub ? img.stub.calls : [];
  ok(calls.map(c => c.name).join(' ') === WANT, `p.c4r: the three calls main makes, by name (${WANT})`, calls.map(c => c.name).join(' '));
  ok(calls.every((c, k) => !k || c.at > calls[k - 1].at), 'p.c4r: by address');
  const main = fn(a, 'main');
  const at = main ? inFn(a, main).filter(i => i.stub !== undefined) : [];
  ok(at.length === 3 && at.map(i => i.stub).join(' ') === WANT, 'p.c4r: analyse puts each on an instruction of main (ins.stub)',
     at.map(i => `${i.off}:${i.name}`).join(' '));
  ok(at.map(i => insnText(a, i)).join('|') === 'ADJ  0|IMM  1|ADJ  0', 'p.c4r: what they became: ADJ 0, IMM 1 (always_one\'s result), ADJ 0',
     at.map(i => insnText(a, i)).join('|'));
  ok(!fn(a, 'I_StartFrame') && !fn(a, 'always_one') && !fn(a, 'unused'), 'p.c4r: the empty functions, and unused (nothing calls it), dropped');
  ok(main && !inFn(a, main).some(i => i.name === 'JSR' && /I_StartFrame|always_one/.test(insnText(a, i))), 'p.c4r: no JSR to them left');
  ok(img.chunks.map(c => c.tag).join(' ').endsWith('STUB SMAP'), 'p.c4r: STUB before SMAP, which stays the last', img.chunks.map(c => c.tag).join(' '));
}
// --no-gc: unused stays, and so does the call in it
{
  const { img, a } = load('nogc.c4r');
  const calls = img.stub ? img.stub.calls : [];
  ok(calls.length === 4, 'nogc.c4r: four calls left out, the one in unused too', `${calls.length}`);
  const u = fn(a, 'unused');
  ok(u && inFn(a, u).some(i => i.stub === 'I_StartFrame'), 'nogc.c4r: unused\'s at its ADJ 0');
}
// --no-stubs: every call kept, nothing noted
{
  const { img, a } = load('nostubs.c4r');
  ok(!img.stub, '--no-stubs: no STUB chunk');
  const main = fn(a, 'main');
  ok(main && inFn(a, main).filter(i => i.name === 'JSR' && /^JSR  (I_StartFrame|always_one)$/.test(insnText(a, i))).length === 3, '--no-stubs: the three JSRs');
}
// -g0: no map, so no STUB either, and the code as p.c4r's
{
  const g0 = load('g0.c4r'), p = load('p.c4r');
  ok(!g0.img.stub && !g0.img.smap, '-g0: no map and no STUB chunk');
  ok(g0.img.code.length === p.img.code.length && g0.img.code.every((w, i) => w === p.img.code[i]), '-g0: the same code as with the map');
}

// the store, and what cedb answers (the oracle): kind 11 and the name
const o = new Oracle(db);
const f = o.answer('FUNCS image=0 q=main').body;
const m = (f.items || []).find(x => x.name === 'main'), id = m ? m.id : null;
ok(id !== null, 'the store: main');
const F = id === null ? { insns: [] } : o.answer(`FUNC id=${id}`).body;
const st = F.insns.filter(i => i.kind === REF.stub);
ok(st.length === 3 && st.map(i => i.name).join(' ') === WANT, 'FUNC: the three, kind 11 with the name each called', JSON.stringify(st));
ok(st.every(i => i.target !== null && i.delta === 0), 'FUNC: kind 11\'s target the name\'s string');
const R = id === null ? { out: [] } : o.answer(`REFS func=${id}`).body;
ok(R.out.filter(r => r.kind === REF.stub).length === 3, 'REFS: the three in the function\'s own references');
const X = st.length ? o.answer(`XREF kind=11 target=${st[0].target}`).body : { total: 0 };
ok(X.total === 2, 'XREF kind=11: the two calls to I_StartFrame left out', `${X.total}`);

// the page: the note where the call was, not "drop 0 argument words"
const html = L.listingHtml(F.insns, { rows: F.rows || [], labels: L.labelsOf(F.insns), start: () => undefined, path: () => undefined });
const shown = html.replace(/<[^>]*>/g, '').replace(/&lt;/g, '<').replace(/&gt;/g, '>').replace(/&amp;/g, '&');
ok((shown.match(/call to empty I_StartFrame removed by c4rlink/g) || []).length === 2, 'the page: "call to empty I_StartFrame removed by c4rlink", twice');
ok(shown.includes('call to empty always_one removed by c4rlink: this is its result'), 'the page: always_one\'s IMM 1 its result');
ok(!/ADJ0 ; drop 0 argument words/.test(shown), 'the page: no "drop 0 argument words" there');

console.log(fail ? 'ce-stub-check: FAILED' : 'ce-stub-check: OK');
process.exit(fail);
