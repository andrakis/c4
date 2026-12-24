// test-svar.mjs - the variables (SVAR, ~/gate/plans/plan-debugger.md D10,
// docs/c4-explorer.md 2.6): each mapped function's parameters and locals,
// c4lc -g's, read by libjs/c4r.js. At 32 and 64 bits:
// - src/tests/factorial.c compiled -g: each function's parameters and
//   locals, by name, kind, bp offset and type; compiled -g0, no trailer,
//   and the -g image is the -g0 image with the trailer after it;
// - srcmap_probe.c and srcmap_link.c compiled -g -c, test_link_b.c -g0 -c
//   between them (srcmap-link.sh's objects), linked by c4rlink with
//   --no-gc: the image's SVAR is the objects' one after the other, each
//   function's start moved by its object's place (which the map's
//   functions say); linked as c4rlink links by default, dropping what
//   nothing reaches: each function it keeps has the variables its object
//   gave it, and it is at a function the map names;
// - linked -g0: no SVAR.
//
//   node libjs/tests/test-svar.mjs        (from the tree: ./c4sc-host, ./c4sc-host32, ./c4rlink, ./c4rlink32)

import { execFileSync } from 'node:child_process';
import { readFileSync, mkdirSync, existsSync, statSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { readC4r } from '../c4r.js';

const TREE = fileURLToPath(new URL('../..', import.meta.url));
const T = join(TREE, '.dbg/svar');
mkdirSync(T, { recursive: true });
let fail = 0;
const check = (name, ok, what, extra = '') => {
  console.log(`test-svar (${name}): ${what} ${ok ? 'OK' : 'FAILED'}${!ok && extra ? '\n' + String(extra).slice(-1500) : ''}`);
  if (!ok) fail = 1;
  return ok;
};
const run = (cmd, args) => execFileSync(cmd, args, { cwd: TREE, stdio: ['ignore', 'pipe', 'pipe'] }).toString();
const img = f => readC4r(new Uint8Array(readFileSync(f)));
const vars = f => f.vars.map(v => `${['param', 'local', 'block'][v.kind]} ${v.type} ${v.name} ${v.off} ${v.bytes}`).join('; ');
const byName = i => { const n = new Map((i.smap ? i.smap.funcs : []).map(f => [f.start, f.name])); return new Map((i.svar ? i.svar.funcs : []).map(f => [n.get(f.start), f])); };

for (const bits of [32, 64]) {
  const name = `${bits} bits`, lc = join(TREE, bits === 32 ? 'c4sc-host32' : 'c4sc-host');
  const cc = (flags, src, out) => run(lc, ['compile', ...flags, src, join(T, out)]);
  // ---- factorial.c, whole ----
  cc(['-g'], 'src/tests/factorial.c', `f${bits}.c4r`);
  cc(['-g0'], 'src/tests/factorial.c', `f${bits}-0.c4r`);
  const g = img(join(T, `f${bits}.c4r`)), g0 = img(join(T, `f${bits}-0.c4r`));
  const fv = byName(g);
  check(name, !!g.svar && g.svar.version === 1 && g.chunks.map(c => c.tag).join(' ') === 'SVAR SMAP', 'factorial.c -g: SVAR, then SMAP (the last, as before)', g.chunks.map(c => c.tag).join(' '));
  check(name, !g0.svar && g0.chunks.length === 0, '-g0: no trailer at all');
  const n0 = statSync(join(T, `f${bits}-0.c4r`)).size;
  check(name, readFileSync(join(T, `f${bits}.c4r`)).subarray(0, n0).equals(readFileSync(join(T, `f${bits}-0.c4r`))),
    'the -g image is the -g0 image, the trailer after it');
  const want = {
    factorial_recursive_impl: 'param int n 3 0; param int acc 2 0',
    factorial_recursive: 'param int n 2 0',
    factorial_while: 'param int n 2 0; local int acc -1 0',
    main: 'param int argc 3 0; param char** argv 2 0; local int n -1 0',
  };
  for (const [fn, w] of Object.entries(want))
    check(name, fv.has(fn) && vars(fv.get(fn)) === w, `${fn}: ${w}`, fv.has(fn) ? vars(fv.get(fn)) : 'not in SVAR');

  // ---- objects, linked ----
  cc(['-g', '-c', '-I', 'src/tests'], 'src/tests/srcmap_probe.c', `p${bits}.c4o`);
  cc(['-g0', '-c'], 'src/tests/test_link_b.c', `b${bits}.c4o`);
  cc(['-g', '-c', '-I', 'src/tests'], 'src/tests/srcmap_link.c', `l${bits}.c4o`);
  const objs = ['p', 'b', 'l'].map(o => img(join(T, `${o}${bits}.c4o`)));
  check(name, !!objs[0].svar && !objs[1].svar && !!objs[2].svar, 'the -g objects have SVAR, the -g0 one none');
  const link = (extra, out) => run(join(TREE, bits === 32 ? 'c4rlink32' : 'c4rlink'), [...extra, ...['p', 'b', 'l'].map(o => join(T, `${o}${bits}.c4o`)), '-o', join(T, out)]);
  link(['--no-gc'], `pbl${bits}.c4r`);
  const L = img(join(T, `pbl${bits}.c4r`));
  // each mapped object's place: its first function's start in the image,
  // the linked map's functions being the objects', one after the other
  const expect = [];
  let k = 0;
  for (const o of objs) {
    if (!o.smap) continue;
    const base = L.smap.funcs[k].start - o.smap.funcs[0].start;
    k += o.smap.funcs.length;
    for (const f of o.svar ? o.svar.funcs : []) expect.push({ start: f.start + base, vars: f.vars });
  }
  check(name, !!L.svar && JSON.stringify(L.svar.funcs) === JSON.stringify(expect),
    `c4rlink --no-gc: the objects' SVAR, one after the other, moved (${expect.length} functions)`,
    `got ${JSON.stringify(L.svar && L.svar.funcs.slice(0, 3))}\nwant ${JSON.stringify(expect.slice(0, 3))}`);
  link([], `pblg${bits}.c4r`);
  const G = img(join(T, `pblg${bits}.c4r`));
  const objVars = new Map();
  for (const o of objs) for (const [n, f] of byName(o)) if (n) objVars.set(n, vars(f));
  const gv = byName(G);
  const bad = [...gv].filter(([n, f]) => !n || objVars.get(n) !== vars(f));
  check(name, !!G.svar && G.svar.funcs.length > 0 && G.svar.funcs.length < L.svar.funcs.length + 1 && bad.length === 0,
    `c4rlink (gc): ${G.svar ? G.svar.funcs.length : 0} functions kept, each at a mapped function, its variables its object's`,
    JSON.stringify(bad.slice(0, 3)));
  link(['-g0'], `pbl0${bits}.c4r`);
  check(name, !img(join(T, `pbl0${bits}.c4r`)).svar, 'c4rlink -g0: no SVAR');
}
console.log(fail ? 'test-svar: FAILED' : 'test-svar: all OK');
process.exit(fail);
