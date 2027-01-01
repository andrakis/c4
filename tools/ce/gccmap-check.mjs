// gccmap-check.mjs - test-gcc-maps' checks (plan-cegcc C0): gcc's C4 target's
// source maps in the objects and images test-gcc-maps.sh made of
// tools/ce/gccmap-probe.c, read with libjs/c4r.js (the explorer's reader).
//
//   node tools/ce/gccmap-check.mjs DIR
// DIR holds, for each LEVEL of O0 O2 Os: LEVEL.g.c4o and LEVEL.c4o (-g and
// -g0 objects) and LEVEL.g.c4r and LEVEL.c4r (linked images).

import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { isDeepStrictEqual } from 'node:util';
import { readC4r, analyse } from '../../libjs/c4r.js';
import { crc32 } from './ces1.mjs';

const dir = process.argv[2];
const PROBE = 'tools/ce/gccmap-probe.c';
const src = readFileSync(PROBE), lines = src.toString('latin1').split('\n');
const marked = lines.map((l, i) => (/\/\* r \*\//.test(l) ? i + 1 : 0)).filter(Boolean);
let fail = 0, n = 0;
const check = (cond, what) => { n++; if (!cond) { fail = 1; console.log(`  FAIL  ${what}`); } else console.log(`  ok    ${what}`); };
const read = f => { const b = readFileSync(join(dir, f)); return readC4r(new Uint8Array(b.buffer, b.byteOffset, b.length)); };
// everything but the extension trailer (whose SMAP -g adds)
const body = img => ({ code: [...img.code], data: Buffer.from(img.data).toString('hex'), patches: img.patches, symbols: img.symbols,
                       entry: img.entry, memsz: img.memsz, cons: img.cons, des: img.des });

for (const lv of ['O0', 'O2', 'Os']) {
  const og = read(`${lv}.g.c4o`), o0 = read(`${lv}.c4o`), ig = read(`${lv}.g.c4r`), i0 = read(`${lv}.c4r`);
  check(isDeepStrictEqual(body(og), body(o0)) && isDeepStrictEqual(body(ig), body(i0)),
    `-${lv}: -g changes no code, data, patch or symbol, in the object and in the image (only the trailer)`);
  check(!o0.smap && !i0.smap && og.smap && ig.smap, `-${lv}: a map with -g, none without`);
  if (!og.smap) continue;
  const m = og.smap, f = m.files.findIndex(x => x.path === PROBE);
  check(f >= 0 && m.files[f].size === src.length && m.files[f].crc === crc32(src),
    `-${lv}: the probe in the map's files as compiled (${PROBE}), its size and CRC-32 the file's`);
  const names = m.funcs.map(x => x.name), mine = m.rows.filter(r => r.file === f);
  check(['sum', 'pick', 'main', 'kept'].every(x => names.some(y => y === x || y.startsWith(x + '.'))),
    `-${lv}: the functions sum, pick, main and kept (or kept's clone) each with a map entry (${names.join(' ')})`);
  check(mine.every(r => r.line === 0 || (r.line >= 1 && r.line <= lines.length)), `-${lv}: every row's line in the probe (or 0, code of no line): ${mine.length} rows`);
  const offs = m.rows.map(r => r.off);
  check(offs.every((o, i) => o >= 0 && o < og.code.length && (!i || o > offs[i - 1])), `-${lv}: rows in order, each inside the code`);
  if (lv === 'O0') {
    const have = new Set(mine.map(r => r.line));
    const lost = marked.filter(l => !have.has(l));
    check(!lost.length, `-O0: every line marked r has a row (${marked.length}); none lost${lost.length ? ': ' + lost.join(' ') : ''}`);
    check(names.includes('small') && names.includes('scale'), '-O0: the static gcc inlines at -O2 has its own body (small), and scale');
  } else {
    check(!names.includes('small'), `-${lv}: small inlined (no body of its own), its line's rows inside its callers`);
    // small inlined into pick's case 8: its code at small's own line or at the call's (gcc
    // keeps the caller's location where the body folds into the return; in sum's loop its
    // induction variables rewrite small's arithmetic, so the loop's lines have it)
    const own = marked.find(l => /v \* 3/.test(lines[l - 1])), call = marked.find(l => /small\(k\)/.test(lines[l - 1]));
    const at = [own, call].filter(l => mine.some(r => r.line === l));
    check(at.length > 0, `-${lv}: small's inlined code has rows, at ${at.map(l => (l === own ? `its own line ${l}` : `the call's line ${l}`)).join(' and ') || 'neither line'}`);
  }
  // through the link: the image's map is the object's code where the probe's code is
  const a = analyse(ig);
  check(ig.smap.files.some(x => x.path === PROBE) && a.funcs.some(x => x.name === 'main'), `-${lv}: the map comes through c4-elf-ld (c4rlink32) into the image, main found by analyse`);
}
// a clone at -O2: kept's or scale's .constprop/.isra/.part (gcc may or may not make one; said if it did)
const o2 = read('O2.g.c4o').smap;
const clones = o2 ? o2.funcs.map(x => x.name).filter(x => /\./.test(x)) : [];
console.log(`        -O2's clones: ${clones.length ? clones.join(' ') : 'none'}`);
if (!fail) console.log(`  ok    gcc's maps: ${n} checks`);
process.exit(fail);
