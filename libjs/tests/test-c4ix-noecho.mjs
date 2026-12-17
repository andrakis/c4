// test-c4ix-noecho.mjs -- a password is typed unseen. Busybox's passwd
// asks with bb_ask_noecho, which turns ECHO off (termios) and back on.
// libc's tcsetattr asks the console for lines not echoed (ESC _ T n ESC \,
// posix.c); the kernel has the host's keys raw, so the host echoes
// nothing, and makes them into lines itself (console.c, con_ld). (cryptpw
// does not ask: it reads its password as a plain line, as Busybox's does;
// mkpasswd, which would, is not in the build.)
//
// Here the keys are typed as a terminal would (typeBytes: what it echoes
// goes into the transcript, as the host's echo would), each line at its
// prompt, and the password must not be in what was shown -- while the
// commands typed around it are. Backspace takes a key back unseen, CR LF
// is one Enter, keys typed ahead are kept, and the echo comes back when
// the program that turned it off ends without turning it on.
//
// Ctrl-C reaches the job waiting for a line (sched.c, sched_interrupt):
// passwd, whose handler has no SA_RESTART, ends (its read gives EINTR,
// posix.c's sig_tramp); cat, with none, is cancelled; a shell run from the
// shell, at its own prompt, keeps going (sh.c ignores it). libc's getpass
// (getpasstest) reads unseen, and gives 0 when Ctrl-C cuts it short.
//
// Then c4pc-host -i, its keys down a pipe (src/c4pc/host.c takes them
// between runs, the machine never stopping for input): passwd, getpass
// and Ctrl-C there. c4pc's own echo (pc/pc.c, the screen and COM1) is
// checked by test-c4pc-net.sh, at VM 0's prompt over COM1.
import { readFileSync, existsSync } from 'node:fs';
import { join } from 'node:path';
import { spawn } from 'node:child_process';
import { createMachine, boot } from '../boot.js';
import { typeBytes } from '../keys.js';
import { fileURLToPath } from 'node:url';

const TOP = fileURLToPath(new URL('../../', import.meta.url));
const ROOT = join(TOP, 'src/c4bb/images/');
const index = JSON.parse(readFileSync(join(ROOT, 'disk/index.json'), 'utf8'));
class LazyDisk extends Map {
  constructor(idx) { super(); this.sizes = new Map(idx); }
  has(n) { return super.has(n) || this.sizes.has(n); }
  get(n) { if (super.has(n)) return super.get(n); if (!this.sizes.has(n)) return undefined;
    const b = new Uint8Array(readFileSync(join(ROOT, 'disk', n))); super.set(n, b); return b; }
}
const PW = 'Pw-n0t-shown', PW2 = 'Other-n0t-shown';
let fail = 0;
const check = (ok, what, detail) => {
  console.log(`test-c4ix-noecho: ${what} ${ok ? 'OK' : 'FAILED'}`);
  if (!ok) { fail = 1; if (detail) console.log(detail.slice(-1500)); }
};
// the shell's prompt, last: on the console it ends the line (sh.c's sh_prompt)
const PROMPT = /(^|\n)c4ix@c4ix:[^\n]*\$( |\r?\n)$/;

// ---- libjs ----
{
  const files = new LazyDisk(index);
  // turns the echo off and ends, leaving it off (ESC _ T n ESC \)
  files.set('test-offexit.c', new TextEncoder().encode(`#include "c4ix_user.h"
int main() {
    char b[8];
    b[0] = 27; b[1] = 95; b[2] = 84; b[3] = 110; b[4] = 27; b[5] = 92; b[6] = 0;
    uprintf("%s", b);
    uprintf("offexit: the echo is off\\n");
    return 0;
}
`));
  const out = [];
  const vm = createMachine({ arenaMb: 64, mhz: 100, drives: [{ files, writable: false, sink: null }], onByte: b => out.push(b) });
  boot(vm, new Uint8Array(readFileSync(join(ROOT, 'c4ix32.c4r'))), ['c4ix32.c4r']);
  const text = (from = 0) => Buffer.from(out.slice(from)).toString('latin1');
  const until = (cond, budget) => { for (let i = 0; i < budget && !cond(); i++) vm.run(2e6); return cond(); };
  const prompt = from => PROMPT.test(text(from));
  // typed: what the terminal echoes is shown, as the keys go in
  const type = s => { for (const b of typeBytes(vm, new TextEncoder().encode(s + '\n'))) out.push(b); };
  // keys as they are, unechoed by this side: CR LF, Backspace
  const keys = s => { for (let i = 0; i < s.length; i++) vm.dev.rxFifo.push(s.charCodeAt(i) & 255); };

  check(until(() => text().includes('c4ix@c4ix:/$'), 4000), 'C4IX booted to its prompt', text());
  until(() => prompt(0), 400);
  let n0 = out.length;
  type('busybox passwd');
  until(() => text(n0).includes('New password:'), 20000);
  type(PW);
  until(() => text(n0).includes('Retype password:'), 20000);
  type(PW);
  until(() => prompt(n0) && text(n0).includes('changed'), 40000);
  const pw = text(n0);
  check(pw.includes('busybox passwd') && pw.includes('changed'), 'passwd: the command shown, the password changed', pw);
  check(!pw.includes(PW), 'passwd: the password typed twice, never shown', pw);

  // keys taken back, and Enter as CR LF, all unseen: the password set is
  // the one meant (cryptpw, with the salt passwd chose, says the same hash)
  n0 = out.length;
  type('busybox passwd -a sha512');
  until(() => text(n0).includes('New password:'), 20000);
  keys('xy\x7f\x7f' + PW + 'z\x7f\r\n');
  until(() => text(n0).includes('Retype password:'), 20000);
  keys(PW + '\r\n');
  until(() => prompt(n0) && text(n0).includes('changed'), 40000);
  const c2 = text(n0);
  check(c2.includes('changed') && !c2.includes('xy') && !c2.includes(PW), 'passwd: Backspace and CR LF, unseen', c2);
  n0 = out.length;
  type('cat /etc/shadow');
  until(() => prompt(n0), 4000);
  const m = text(n0).match(/root:(\$6\$([^$:]+)\$[^:\s]+)/);
  n0 = out.length;
  if (m) { type('busybox cryptpw -m sha512 -S ' + m[2] + ' ' + PW); until(() => prompt(n0), 40000); }
  check(m && text(n0).includes(m[1]), 'passwd: ... the password set is the one meant', (m ? m[1] + '\n' : '') + text(n0));

  // the echo is back: a command typed now is shown, and runs once
  n0 = out.length;
  type('echo vis-ible');
  until(() => prompt(n0), 4000);
  const e = text(n0);
  check(e.includes('echo vis-ible') && /\nvis-ible\r?\n/.test(e), 'the echo is back after passwd', e);

  // both passwords typed ahead, at the first prompt: kept, unseen
  n0 = out.length;
  type('busybox passwd');
  until(() => text(n0).includes('New password:'), 20000);
  keys(PW2 + '\n' + PW2 + '\n');
  until(() => prompt(n0) && text(n0).includes('changed'), 40000);
  const ta = text(n0);
  check(ta.includes('changed') && !ta.includes(PW2), 'passwd: both lines typed ahead, kept, unseen', ta);

  // a program that ends with the echo off: the console has it back
  for (const c of ['cc -l c4ix -o /tmp/offexit.c4r test-offexit.c', '/tmp/offexit.c4r']) {
    n0 = out.length; type(c); until(() => prompt(n0), 20000);
  }
  check(text(n0).includes('offexit: the echo is off'), 'a program turns the echo off and ends', text(n0));
  n0 = out.length;
  type('echo after-off');
  until(() => prompt(n0), 4000);
  const ao = text(n0);
  check(ao.includes('echo after-off') && /\nafter-off\r?\n/.test(ao), 'it ended with the echo off: the echo is back', ao);

  // Ctrl-C at passwd's prompt: it ends, the password unchanged, the echo back
  n0 = out.length;
  type('busybox passwd');
  until(() => text(n0).includes('New password:'), 20000);
  vm.pendingSignal = 2;
  until(() => prompt(n0), 20000);
  const ci = text(n0);
  check(prompt(n0) && ci.includes('unchanged'), 'Ctrl-C at passwd\'s prompt: it ends, the password unchanged', ci);
  n0 = out.length;
  type('echo after-c');
  until(() => prompt(n0), 4000);
  const ac = text(n0);
  check(ac.includes('echo after-c') && /\nafter-c\r?\n/.test(ac), 'Ctrl-C at passwd\'s prompt: the echo is back', ac);

  // Ctrl-C at cat, waiting for a line: cancelled
  n0 = out.length;
  type('cat');
  until(() => false, 200);
  vm.pendingSignal = 2;
  until(() => prompt(n0), 20000);
  check(prompt(n0) && /\^C\r?\n/.test(text(n0)) && !text(n0).includes('interrupt:'),
    'Ctrl-C at cat waiting for a line: cancelled, and ^C is all it shows', text(n0));

  // a shell run from the shell, at its own prompt: Ctrl-C leaves it be
  n0 = out.length;
  type('sh');
  until(() => /c4ix-sh --[^\n]*\n[^]*c4ix@c4ix:[^\n]*\$ $/.test(text(n0)), 20000);
  vm.pendingSignal = 2;
  until(() => false, 200);
  n0 = out.length;
  type('echo still-here');
  until(() => prompt(n0), 4000);
  const sh = text(n0);
  check(/\nstill-here\r?\n/.test(sh), 'Ctrl-C at a shell run from the shell, at its prompt: it keeps going', sh);
  n0 = out.length;
  type('exit');
  until(() => prompt(n0), 4000);

  // libc's getpass: unseen, said back backwards; then cut short by Ctrl-C
  n0 = out.length;
  type('getpasstest');
  until(() => text(n0).includes('Secret:'), 20000);
  type(PW);
  until(() => text(n0).includes('Again:'), 20000);
  vm.pendingSignal = 2;
  until(() => prompt(n0), 20000);
  const gp = text(n0);
  const back = PW.split('').reverse().join('');
  check(gp.includes(`getpass: ${PW.length} characters, backwards ${back}`) && !gp.includes(PW),
        'getpass: the password read, never shown', gp);
  check(gp.includes('getpass: none, SIGINT caught, errno EINTR'), 'getpass: Ctrl-C cuts it short (0, EINTR)', gp);
}

// ---- c4pc-host -i: keys down a pipe ----
const HOST = join(TOP, 'c4pc-host');
if (!existsSync(HOST)) console.log('test-c4ix-noecho: c4pc-host: skip (not built)');
else {
  const p = spawn(HOST, ['-i', '-hz', '200', '-m', '128', '-d', join(ROOT, 'disk'), join(ROOT, 'c4ix32.c4r')], { cwd: TOP, stdio: ['pipe', 'pipe', 'pipe'] });
  let all = '';
  p.stdout.on('data', d => { all += d.toString('latin1'); });
  p.stderr.on('data', d => { all += d.toString('latin1'); });
  const wait = (cond, ms) => new Promise(res => {
    const t0 = Date.now();
    const tick = () => { if (cond()) res(true); else if (Date.now() - t0 > ms) res(false); else setTimeout(tick, 50); };
    tick();
  });
  const from = n => all.slice(n);
  const promptAt = n => PROMPT.test(from(n));
  check(await wait(() => all.includes('c4ix@c4ix:/$'), 120000), 'c4pc-host: C4IX booted to its prompt', all);
  await wait(() => promptAt(0), 20000);
  let n0 = all.length;
  p.stdin.write('busybox passwd\n');
  await wait(() => from(n0).includes('New password:'), 60000);
  p.stdin.write(PW + '\n');
  await wait(() => from(n0).includes('Retype password:'), 60000);
  p.stdin.write(PW + '\n');
  await wait(() => promptAt(n0) && from(n0).includes('changed'), 120000);
  const hp = from(n0);
  check(hp.includes('busybox passwd') && hp.includes('changed') && !hp.includes(PW), 'c4pc-host: keys from a pipe, passwd, the password never shown', hp);
  n0 = all.length;
  p.stdin.write('getpasstest\n');
  await wait(() => from(n0).includes('Secret:'), 60000);
  p.stdin.write(PW2 + '\n');
  await wait(() => from(n0).includes('Again:'), 60000);
  p.stdin.write('\x03');
  await wait(() => promptAt(n0), 60000);
  const hg = from(n0);
  check(hg.includes(`getpass: ${PW2.length} characters`) && !hg.includes(PW2) && hg.includes('getpass: none, SIGINT caught, errno EINTR'),
        'c4pc-host: getpass unseen, and Ctrl-C (a byte down the pipe) cuts it short', hg);
  n0 = all.length;
  p.stdin.write('echo vis-ible\n');
  await wait(() => promptAt(n0), 30000);
  const he = from(n0);
  check(he.includes('echo vis-ible') && /\nvis-ible\r?\n/.test(he), 'c4pc-host: the echo is back', he);
  p.stdin.end();
  p.kill('SIGKILL');
}

console.log(fail ? 'test-c4ix-noecho: FAILED' : 'test-c4ix-noecho: OK');
process.exit(fail);
