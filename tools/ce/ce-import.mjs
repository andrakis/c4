#!/usr/bin/env node
// ce-import.mjs - import a build's images into a code engine store
// (docs/codeengine.md), on the host.
//
//   node tools/ce/ce-import.mjs --images DIR --db DB --id N [--src TREE]
//        [--skip-games | --games] [--label TEXT] [--rev REV] [--made TIME]
//        [--img-g FLAG] [--compiler TEXT] [--cflags TEXT] [--set NAME]
//        [--skipped TEXT]... [--skip PATH]... [-q]
//   node tools/ce/ce-import.mjs --drop N --db DB    build N out of the manifest
//   node tools/ce/ce-import.mjs --gc --db DB        directories no manifest line names, removed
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
// --compiler, --cflags  what compiled the images, and how (build.txt:
//           compiler: TEXT, cflags: TEXT; plan-cegcc): 1 to 80 printable
//           ASCII characters each
// --set     the comparison set the build belongs to (build.txt: set: NAME):
//           1 to 40 of A-Z a-z 0-9 . _ -
// --skipped what was left out of the build before it was imported, for
//           people (build.txt: skipped: A; B; ...): each 1 to 200 printable
//           ASCII characters, no ";"; the line at most 2,000
// --skip    an image's path below --images, left out, with a line
// Prints the counts. Exit 1 on any refusal or error.

import { execFileSync } from 'node:child_process';
import { readFileSync, existsSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { buildTables } from './ce-tables.mjs';
import { writeCes1, dropBuild, gcStore } from './ce-write-ces1.mjs';

const args = process.argv.slice(2);
const opt = { src: '.', skipGames: false, quiet: false, skipped: [], leave: [] };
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
  else if (a === '--compiler') opt.compiler = v();
  else if (a === '--cflags') opt.cflags = v();
  else if (a === '--set') opt.set = v();
  else if (a === '--skipped') opt.skipped.push(v());
  else if (a === '--skip') opt.leave.push(v());
  else if (a === '--drop') opt.drop = +v();
  else if (a === '--skip-games') opt.skipGames = true;
  else if (a === '--games') opt.games = true;
  else if (a === '--gc') opt.gc = true;
  else if (a === '-q') opt.quiet = true;
  else die(`unknown argument ${a}`);
}
function die(m) { console.error(`ce-import: ${m}`); process.exit(1); }
const say = m => { if (!opt.quiet) console.log(`ce-import: ${m}`); };

if (opt.drop !== undefined || opt.gc) {
  if (!opt.db || (opt.drop !== undefined && opt.gc)) die('usage: --drop N --db DB, or --gc --db DB');
  try {
    if (opt.gc) gcStore(opt.db, say);
    else {
      if (!Number.isInteger(opt.drop) || opt.drop < 1) die('--drop N: N >= 1');
      dropBuild(opt.db, opt.drop);
      say(`build ${opt.drop} out of ${opt.db}/MANIFEST (--gc removes its directory)`);
    }
  } catch (e) { die(e.message); }
  process.exit(0);
}

if (!opt.images || !opt.db || !Number.isInteger(opt.id) || opt.id < 1) die('usage: --images DIR --db DB --id N (N >= 1) [--src TREE] [--skip-games | --games]');
if (opt.games && opt.skipGames) die('--games or --skip-games, not both');
const printable = (s, n) => new RegExp(`^[ -~]{1,${n}}$`).test(s);
if (opt.label !== undefined && !printable(opt.label, 80)) die('--label: 1 to 80 printable ASCII characters');
if (opt.compiler !== undefined && !printable(opt.compiler, 80)) die('--compiler: 1 to 80 printable ASCII characters');
if (opt.cflags !== undefined && !printable(opt.cflags, 80)) die('--cflags: 1 to 80 printable ASCII characters');
if (opt.set !== undefined && !/^[A-Za-z0-9._-]{1,40}$/.test(opt.set)) die('--set: 1 to 40 of A-Z a-z 0-9 . _ -');
if (opt.skipped.some(s => !printable(s, 200) || s.includes(';'))) die('--skipped: 1 to 200 printable ASCII characters, no ";"');
const skippedLine = opt.skipped.join('; ');
if (skippedLine.length > 2000) die('--skipped: 2,000 characters at most in all');

const git = (...a) => { try { return execFileSync('git', ['-C', opt.src, ...a], { encoding: 'utf8' }).trim(); } catch { return ''; } };
const rev = opt.rev ?? (git('rev-parse', 'HEAD') || 'unknown');
const made = opt.made ?? (git('log', '-1', '--format=%cI', rev) || 'unknown');
const imgG = opt.imgG ?? (existsSync(join(opt.src, '.img_g')) ? readFileSync(join(opt.src, '.img_g'), 'latin1').trim() : 'unknown');

try {
  const r = buildTables({ images: opt.images, src: resolve(opt.src), skipGames: opt.skipGames, games: !!opt.games,
                          leave: opt.leave, say });
  if (!r.counts.images) die(`no images to import in ${opt.images}`);
  const bits = [...new Set(r.tables.images.map(i => i.bits))].join(',');
  // build.txt's lines, in this order (ceimport writes the same)
  const dir = writeCes1(r, opt.db, opt.id, { rev, made, img_g: imgG, bits, source: opt.images, tool: 'ce-import 1',
                                              ...(opt.label !== undefined ? { label: opt.label } : {}), ...(opt.games ? { games: 'yes' } : {}),
                                              ...(opt.compiler !== undefined ? { compiler: opt.compiler } : {}),
                                              ...(opt.cflags !== undefined ? { cflags: opt.cflags } : {}),
                                              ...(opt.set !== undefined ? { set: opt.set } : {}),
                                              ...(opt.skipped.length ? { skipped: skippedLine } : {}) });
  const c = r.counts;
  console.log(`ce-import: build ${opt.id} in ${dir}: ${c.images} images, ${c.files} files (${c.text} bytes of text), ` +
              `${c.funcs} functions, ${c.syms} symbols, ${c.rows} rows, ${c.refs} references, ${c.patches} patches; ${r.skipped.length} skipped`);
} catch (e) {
  die(e.message);
}
