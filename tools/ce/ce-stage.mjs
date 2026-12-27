#!/usr/bin/env node
// ce-stage.mjs - a build's images laid out by where their sources are, for
// the importer (docs/codeengine.md, "Importing a build"): each image's path
// in the store is then GROUP/NAME, and the page's image picker shows the
// groups as a tree (games/duke3d, ports/vim, src/c4ix, lib, ...).
//
//   node tools/ce/ce-stage.mjs OUT DIR...
//
// Each .c4r, .c4s and .c4l below each DIR goes to OUT/GROUP/NAME (NAME its
// file name), hard-linked, or copied where it cannot be. GROUP comes from
// the image's source map, as libjs/c4r.js reads it: games/X if any of its
// files is under games/X/ (a game, as the importer tells one); else from
// its first file that is not the compiler's own ("<...>"), "./" left off:
//   ports/X/..., third_party/X/...                that folder (ports/X)
//   src/X/...                                     src/X
//   anything else                                 its first folder
// A library (.c4s, .c4l) goes to lib; an image with no map, or one naming
// no file, to other (the importer skips those, saying so). Two images of
// one name in one group are refused. Prints a line per group; exit 1 on an
// error, 2 for a bad call.

import { readFileSync, readdirSync, statSync, mkdirSync, linkSync, copyFileSync, existsSync } from 'node:fs';
import { join, dirname, basename } from 'node:path';
import { fileURLToPath } from 'node:url';

const TOP = join(dirname(fileURLToPath(import.meta.url)), '..', '..');
const { readC4r } = await import(join(TOP, 'libjs', 'c4r.js'));

// the group of an image, from its file name and its map's paths
export function group(name, paths) {
  if (/\.c4[sl]$/.test(name)) return 'lib';
  const gm = (paths || []).map(x => /^games\/([^/]+)\//.exec(x)).find(Boolean);
  if (gm) return `games/${gm[1]}`;
  const p = (paths || []).find(x => x && x[0] !== '<');
  if (!p) return 'other';
  const parts = p.replace(/^(\.\/)+/, '').split('/');
  if (parts.length < 2) return 'other';
  if (['games', 'ports', 'third_party', 'src'].includes(parts[0]) && parts.length > 2) return `${parts[0]}/${parts[1]}`;
  return parts[0];
}

const main = process.argv[1] && fileURLToPath(import.meta.url) === process.argv[1];
if (main) {
  const [out, ...dirs] = process.argv.slice(2);
  if (!out || !dirs.length) { console.error('usage: ce-stage.mjs OUT DIR...'); process.exit(2); }
  const walk = (d, acc) => {
    for (const n of readdirSync(d).sort()) {
      const p = join(d, n);
      if (statSync(p).isDirectory()) walk(p, acc);
      else if (/\.c4[rsl]$/.test(n)) acc.push(p);
    }
    return acc;
  };
  const counts = new Map();
  let err = 0;
  for (const dir of dirs) {
    if (!existsSync(dir)) { console.error(`ce-stage: no ${dir}`); process.exit(2); }
    for (const p of walk(dir, [])) {
      const name = basename(p);
      let paths = [];
      if (!/\.c4[sl]$/.test(name)) {
        try {
          const b = readFileSync(p);
          const img = readC4r(new Uint8Array(b.buffer, b.byteOffset, b.length));
          paths = img.smap && img.smap.files ? img.smap.files.map(f => f.path) : [];
        } catch { paths = []; }
      }
      const g = group(name, paths);
      const to = join(out, g, name);
      if (existsSync(to)) { console.error(`ce-stage: ${p}: ${g}/${name} is there already (two images of one name)`); err = 1; continue; }
      mkdirSync(join(out, g), { recursive: true });
      try { linkSync(p, to); } catch { copyFileSync(p, to); }
      counts.set(g, (counts.get(g) || 0) + 1);
    }
  }
  for (const [g, n] of [...counts].sort((x, y) => (x[0] < y[0] ? -1 : 1))) console.log(`ce-stage: ${g}: ${n}`);
  console.log(`ce-stage: ${[...counts.values()].reduce((a, b) => a + b, 0)} images in ${counts.size} groups, in ${out}`);
  process.exit(err);
}
