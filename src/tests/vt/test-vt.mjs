// test-vt.mjs -- make test-vt: one script of escape sequences (script.mjs)
// fed to each of C4IX's three terminal emulators, and each final screen
// held to expect.txt (README.md here):
//   page      the page's terminal pane: src/c4bb/web/panels.js's Terminal, in node
//   desktop   the desktop Terminal's grid: src/winkit/textgrid.c, built by
//             c4lc into .vt/vtgrid.c4r and run on libjs (libjs/cli.js)
//   c4pc      the c4pc console: src/c4pc/pc/vterm.h, c4pc-host --vt, the
//             script written to its console by vtgrid.c4r --cat
// Then C4IX on c4pc-host's console, when the images are built: TERM=c4ix
// and stty size's 25 80; and the page's keys, with ESC O on and off.
//
//   node src/tests/vt/test-vt.mjs        (from c4's root, after make .vt/vtgrid.c4r c4pc-host)

import { readFileSync, writeFileSync, mkdirSync, existsSync } from 'node:fs';
import { execFileSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { Terminal } from '../../c4bb/web/panels.js';
import { requireSlot } from '../../../libjs/hostlock.mjs';
import { keyDown } from '../../../libjs/keys.js';
import { script } from './script.mjs';
import { script as utf8 } from './utf8.mjs';

requireSlot('test-vt');                        // and C4_SLOT_HELD for cli.js
const ROOT = fileURLToPath(new URL('../../../', import.meta.url));
const HERE = fileURLToPath(new URL('.', import.meta.url));
mkdirSync(ROOT + '.vt', { recursive: true });
writeFileSync(ROOT + '.vt/script.txt', Buffer.from(script, 'latin1'));
writeFileSync(ROOT + '.vt/utf8.txt', Buffer.from(utf8, 'latin1'));
const want = readFileSync(HERE + 'expect.txt', 'utf8');
// UTF-8 (utf8.mjs): the page and the desktop keep every character, the
// c4pc console shows CP437's
const wantU8 = readFileSync(HERE + 'expect-utf8.txt', 'utf8');
const wantU8c = readFileSync(HERE + 'expect-utf8-c4pc.txt', 'utf8');
const said = s => `-- said ${s.replace(/\x1b/g, '\\e')}\n`;

// three bytes a flush: sequences cut between writes, as a pipe cuts them
function page(script) {
  const t = new Terminal(null, 25, 80);
  let back = '';
  t.onReply = s => { back += s; };
  for (let i = 0; i < script.length; i += 3) {
    for (const c of script.slice(i, i + 3)) t.write(c.charCodeAt(0));
    t.flush();
  }
  // blanks underlined, as the other two print them
  let ul = '';
  const COL = { '#cd0000': 1, '#cdcd00': 3 }, h = t.home();
  for (let r = 0; r < 25; r++) {
    const row = t.lines[h + r] || [];
    for (let c = 0; c < row.length; c++) {
      const st = row[c].ch === ' ' && /underline/.test(row[c].style || '') ? row[c].style : null;
      if (!st) continue;
      let e = c;
      while (row[e + 1] && row[e + 1].ch === ' ' && row[e + 1].style === st) e++;
      ul += `-- underlined ${r + 1},${c + 1}-${e + 1} 3${COL[(/color:(#\w+)/.exec(st) || [])[1]]}\n`;
      c = e;
    }
  }
  return t.screenText() + '\n' + ul + said(back);
}

const run = (cmd, args) => {
  try { return execFileSync(cmd, args, { cwd: ROOT, stdio: ['ignore', 'pipe', 'pipe'], timeout: 120000 }).toString('utf8'); }
  catch (e) { return `(${cmd} failed: ${e.message.split('\n')[0]})\n${e.stdout || ''}${e.stderr || ''}`; }
};
function desktop(script, file) { return run('node', ['libjs/cli.js', '-d', '.vt', '.vt/vtgrid.c4r', file]); }
function c4pc(script, file) {
  const out = run('./c4pc-host', ['--vt', '.vt/c4pc.txt', '-d', '.vt', '.vt/vtgrid.c4r', '--cat', file]);
  try { return readFileSync(ROOT + '.vt/c4pc.txt', 'utf8'); } catch { return out; }
}

let fails = 0;
for (const [kind, sc, file] of [['', script, 'script.txt'], ['utf8-', utf8, 'utf8.txt']])
for (const [name, f] of [['page', page], ['desktop', desktop], ['c4pc', c4pc]]) {
  const got = f(sc, file);
  const want_ = !kind ? want : name === 'c4pc' ? wantU8c : wantU8;
  writeFileSync(ROOT + `.vt/${kind}${name}.out`, got);
  if (got === want_) { console.log(`test-vt: ${kind}${name} OK`); continue; }
  fails++;
  console.log(`test-vt: ${kind}${name} FAILED (its screen is in .vt/${kind}${name}.out)`);
  const g = got.split('\n'), w = want_.split('\n');
  for (let i = 0; i < Math.max(g.length, w.length); i++) {
    if (g[i] !== w[i]) console.log(`  line ${i + 1}\n    want ${JSON.stringify(w[i])}\n    got  ${JSON.stringify(g[i])}`);
  }
}
// the desktop grid's mouse reports (B6 of plan-btop.md): a press, a drag
// (1002: moves with a button held), a release and the wheel, in the
// ESC [ < form (1006, as btop asks) and xterm's plain one (1000: no moves)
for (const [modes, want_] of [
  ['\x1b[?1002h\x1b[?1006h', '-- mouse \\e[<0;3;2M\\e[<32;5;2M\\e[<0;5;2m\\e[<65;5;2M\\e[<80;5;2M'],
  ['\x1b[?1000h', '-- mouse \\e[M #"\\e[M#%"\\e[Ma%"\\e[Mp%"'],
  ['\x1b[?1002h\x1b[?1002l', '-- mouse']]) {
  writeFileSync(ROOT + '.vt/mouse.txt', modes);
  const got = run('node', ['libjs/cli.js', '-d', '.vt', '.vt/vtgrid.c4r', '--mouse', 'mouse.txt']).trimEnd();
  if (got === want_) console.log(`test-vt: desktop mouse ${JSON.stringify(modes)} OK`);
  else { fails++; console.log(`test-vt: desktop mouse ${JSON.stringify(modes)} FAILED\n  want ${JSON.stringify(want_)}\n  got  ${JSON.stringify(got)}`); }
}

// the desktop grid's kitty keyboard protocol, DECRQM and synchronized output
// (plan-termgame T5): flags pushed, asked, popped; modes asked before and
// after; and keys as the protocol has them with the flags each run leaves
for (const [script, want_] of [
  ['\x1b[?u\x1b[>11u\x1b[?u\x1b[?1016$p\x1b[?1016h\x1b[?1016$p\x1b[?2026$p\x1b[?2026h\x1b[?2026$pAB\x1b[?2026l\x1b[?9999$p',
   '-- said \\e[?0u\\e[?11u\\e[?1016;2$y\\e[?1016;1$y\\e[?2026;2$y\\e[?2026;1$y\\e[?9999;0$y\n' +
   '-- keys \\e[119u \\e[119;1:2u \\e[119;1:3u \\e[A \\e[1;1:3A \\e[57441;2u \\e[99;5u \\e[27u \\e[15~ \\e[13u'],
  ['\x1b[>11u\x1b[>1u\x1b[?u',
   '-- said \\e[?1u\n-- keys xterm xterm none xterm none none \\e[99;5u \\e[27u xterm xterm'],
  ['\x1b[>11u\x1b[<u\x1b[?u',
   '-- said \\e[?0u\n-- keys xterm xterm xterm xterm xterm xterm xterm xterm xterm xterm'],
  ['\x1b[>3u\x1b[?u',
   '-- said \\e[?3u\n-- keys xterm xterm none xterm \\e[1;1:3A none \\e[99;5u \\e[27u xterm xterm']]) {
  writeFileSync(ROOT + '.vt/kitty.txt', script);
  const got = run('node', ['libjs/cli.js', '-d', '.vt', '.vt/vtgrid.c4r', '--kitty', 'kitty.txt']).trimEnd();
  if (got === want_) console.log(`test-vt: desktop kitty ${JSON.stringify(script)} OK`);
  else { fails++; console.log(`test-vt: desktop kitty ${JSON.stringify(script)} FAILED\n  want ${JSON.stringify(want_)}\n  got  ${JSON.stringify(got)}`); }
}
// ... and the mouse in pixels (1016, with 1006)
{
  writeFileSync(ROOT + '.vt/mouse.txt', '\x1b[?1002h\x1b[?1006h\x1b[?1016h');
  const got = run('node', ['libjs/cli.js', '-d', '.vt', '.vt/vtgrid.c4r', '--mouse', 'mouse.txt']).trimEnd();
  const want_ = '-- mouse \\e[<0;18;18M\\e[<32;20;18M\\e[<32;33;21M\\e[<0;33;21m\\e[<65;33;21M\\e[<80;33;21M';
  if (got === want_) console.log('test-vt: desktop mouse in pixels OK');
  else { fails++; console.log(`test-vt: desktop mouse in pixels FAILED\n  want ${JSON.stringify(want_)}\n  got  ${JSON.stringify(got)}`); }
}

// C4IX on the console (c4pc-host, this tree's images when they are built):
// its programs have TERM=c4ix, and stty size (TIOCGWINSZ) says 25 80
if (!existsSync(ROOT + 'src/c4bb/images/c4ix32.c4r')) console.log('test-vt: console skipped (no src/c4bb/images/c4ix32.c4r: make c4bb-images)');
else {
  let out;
  try {
    out = execFileSync('./c4pc-host', ['-m', '64', '-d', 'src/c4bb/images/disk', 'src/c4bb/images/c4ix32.c4r'],
      { cwd: ROOT, input: 'echo $TERM\nstty size\nexit\n', stdio: ['pipe', 'pipe', 'pipe'], timeout: 600000 }).toString('latin1');
  } catch (e) { out = `(c4pc-host failed: ${e.message.split('\n')[0]})\n${e.stdout || ''}${e.stderr || ''}`; }
  writeFileSync(ROOT + '.vt/console.out', out);
  if (/(^|\s)c4ix\r?$/m.test(out) && /(^|\s)25 80\r?$/m.test(out)) console.log('test-vt: console TERM and size OK');
  else { fails++; console.log(`test-vt: console FAILED: TERM=c4ix and "25 80" not both said (.vt/console.out):\n${out.slice(-600)}`); }
}

// and the page's keys (libjs/keys.js): the cursor keys as ESC O A once the
// terminal has been asked for that, as ESC [ A before
{
  const m = { dev: { rawKbd: 1, rxFifo: [] } };
  keyDown(m, { key: 'ArrowUp' });
  keyDown(m, { key: 'Home', appCursor: true });
  keyDown(m, { key: 'F5', appCursor: true });
  const got = String.fromCharCode(...m.dev.rxFifo).replace(/\x1b/g, '\\e');
  if (got === '\\e[A\\eOH\\e[15~') console.log('test-vt: page keys OK');
  else { fails++; console.log(`test-vt: page keys FAILED: ${got}`); }
}
console.log(fails ? `test-vt: ${fails} FAILED` : 'test-vt: OK');
process.exit(fails ? 1 : 0);
