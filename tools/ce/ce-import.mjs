#!/usr/bin/env node
// ce-import.mjs - import a build's images into a code engine store
// (docs/codeengine.md), on the host.
//
//   node tools/ce/ce-import.mjs --images DIR --db DB --id N [--src TREE]
//        [--skip-games | --games] [--label TEXT] [--rev REV] [--made TIME]
//        [--img-g FLAG] [-q]
//
// --images  the images (.c4r .c4s .c4l, searched below DIR)
// --src     the tree the source maps' paths are relative to (default .)
// --skip-games  skip, each with a line, images whose maps name games/ or
//           that are a private game's; without it they are refused
// --games   import the games too (build.txt: games: yes); a private game's
//           image is still never stored: skipped, with a line
// --label   what the build is, for people (build.txt: label: TEXT; the
//           page's build picker shows it): "32-bit programs", ...
// --rev, --made, --img-g  what build.txt records; by default the tree's
//           git commit, that commit's time, and the tree's .img_g
// Prints the counts. Exit 1 on any refusal or error.

import { execFileSync } from 'node:child_process';
import { readFileSync, existsSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { buildTables } from './ce-tables.mjs';
import { writeCes1 } from './ce-write-ces1.mjs';

const args = process.argv.slice(2);
const opt = { src: '.', skipGames: false, quiet: false };
for (let i = 0; i < args.length; i++) {
  const a = args[i], v = () => { if (i + 1 >= args.length) die(`${a} needs a value`); return args[++i]; };
  if (a === '--images') opt.images = v();
  else if (a === '--db') opt.db = v();
  else if (a === '--id') opt.id = +v();
  else if (a === '--src') opt.src = v();
  else if (a === '--rev') opt.rev = v();
  else if (a === '--made') opt.made = v();
  else if (a === '--img-g') opt.imgG = v();
  else if (a === '--label') opt.label = v();
  else if (a === '--skip-games') opt.skipGames = true;
  else if (a === '--games') opt.games = true;
  else if (a === '-q') opt.quiet = true;
  else die(`unknown argument ${a}`);
}
function die(m) { console.error(`ce-import: ${m}`); process.exit(1); }
if (!opt.images || !opt.db || !Number.isInteger(opt.id) || opt.id < 1) die('usage: --images DIR --db DB --id N (N >= 1) [--src TREE] [--skip-games | --games]');
if (opt.games && opt.skipGames) die('--games or --skip-games, not both');
if (opt.label !== undefined && !/^[ -~]{1,80}$/.test(opt.label)) die('--label: 1 to 80 printable ASCII characters');

const git = (...a) => { try { return execFileSync('git', ['-C', opt.src, ...a], { encoding: 'utf8' }).trim(); } catch { return ''; } };
const rev = opt.rev ?? (git('rev-parse', 'HEAD') || 'unknown');
const made = opt.made ?? (git('log', '-1', '--format=%cI', rev) || 'unknown');
const imgG = opt.imgG ?? (existsSync(join(opt.src, '.img_g')) ? readFileSync(join(opt.src, '.img_g'), 'latin1').trim() : 'unknown');

try {
  const r = buildTables({ images: opt.images, src: resolve(opt.src), skipGames: opt.skipGames, games: !!opt.games,
                          say: m => { if (!opt.quiet) console.log(`ce-import: ${m}`); } });
  if (!r.counts.images) die(`no images to import in ${opt.images}`);
  const bits = [...new Set(r.tables.images.map(i => i.bits))].join(',');
  const dir = writeCes1(r, opt.db, opt.id, { rev, made, img_g: imgG, bits, source: opt.images, tool: 'ce-import 1',
                                              ...(opt.label !== undefined ? { label: opt.label } : {}), ...(opt.games ? { games: 'yes' } : {}) });
  const c = r.counts;
  console.log(`ce-import: build ${opt.id} in ${dir}: ${c.images} images, ${c.files} files (${c.text} bytes of text), ` +
              `${c.funcs} functions, ${c.syms} symbols, ${c.rows} rows, ${c.refs} references, ${c.patches} patches; ${r.skipped.length} skipped`);
} catch (e) {
  die(e.message);
}
