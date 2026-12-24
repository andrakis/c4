// test-dbg-cli.mjs - the debugger's wire, client and command line
// (~/gate/plans/plan-debugger.md D1): cli.js --debug, tools/c4dbg.mjs.
//
//   node libjs/tests/test-dbg-cli.mjs FACT.c4r [HOST-RUNNER...]
//
// FACT.c4r is src/tests/factorial.c compiled -g for 32 bits. A scripted
// session stops in main, steps into the recursion, walks the frames,
// finishes, nexts through factorial_while and runs to the end; the map is
// checked against the functions; and a running C4IX is paused with ^C.
// The machine is libjs's cli.js unless a runner is given (c4pc-host: D2),
// which is started as RUNNER... --debug 0 --debug-wait IMAGE.
import { spawn } from 'node:child_process';
import { readFileSync, writeFileSync, mkdirSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { createConnection } from 'node:net';
import { Wire, Target, Program } from '../dbg-client.mjs';

const TREE = fileURLToPath(new URL('../..', import.meta.url));
const FACT = process.argv[2];
const RUNNER = process.argv.length > 3 ? process.argv.slice(3) : [process.execPath, join(TREE, 'libjs/cli.js')];
const NAME = process.argv.length > 3 ? 'test-dbg-cli (' + process.argv[3].split('/').pop() + ')' : 'test-dbg-cli';
let fail = 0;
const check = (ok, what, extra = '') => {
  console.log(`${NAME}: ${what} ${ok ? 'OK' : 'FAILED'}${!ok && extra ? '\n' + extra : ''}`);
  if (!ok) fail = 1;
};
const env = { ...process.env, C4_SLOT_HELD: String(process.pid) };

// the machine, with its debugger listening: { child, port, out }
// stdin a pipe, never written: with -i (below, C4IX's) its shell waits
// for a line, where at end-of-file it leaves and the machine shuts down --
// since the minimal root archive, before the ^C below came
function machine(args) {
  return new Promise((res, rej) => {
    const child = spawn(RUNNER[0], [...RUNNER.slice(1), '--debug', '0', ...args], { cwd: TREE, env, stdio: ['pipe', 'pipe', 'pipe'] });
    const m = { child, port: 0, out: '', err: '' };
    child.stdout.on('data', d => { m.out += d; });
    child.stderr.on('data', d => {
      m.err += d;
      const p = /debugger on 127\.0\.0\.1:(\d+)/.exec(m.err);
      if (p && !m.port) { m.port = +p[1]; res(m); }
    });
    m.done = new Promise(r => child.on('exit', code => r(code)));
    child.on('error', rej);
    setTimeout(() => { if (!m.port) rej(new Error(`no debugger port:\n${m.err}`)); }, 30000);
  });
}

// ---- a scripted session ----
const SCRIPT = `
break main
info breakpoints
continue
next
step
step
bt
break factorial_recursive_impl
continue
continue
continue
bt
info args
delete 2
finish
delete
break factorial_while
continue
next
next
next
info locals
print n
info args
print $a
info registers
x/4x $sp
disassemble
continue
`;
mkdirSync(join(TREE, '.dbg'), { recursive: true });
const scriptPath = join(TREE, '.dbg/cli-session.gdb');
writeFileSync(scriptPath, SCRIPT);
{
  const m = await machine(['--debug-wait', FACT]);
  const c = spawn(process.execPath, [join(TREE, 'tools/c4dbg.mjs'), '--port', String(m.port), '--image', FACT, '-x', scriptPath, '--batch'],
    { cwd: TREE, env, stdio: ['ignore', 'pipe', 'pipe'] });
  let t = '';
  c.stdout.on('data', d => { t += d; });
  c.stderr.on('data', d => { t += d; });
  const code = await new Promise(r => c.on('exit', r));
  const status = await Promise.race([m.done, new Promise(r => setTimeout(() => r('still running'), 20000))]);
  if (process.env.SHOW) console.log(t);
  writeFileSync(join(TREE, `.dbg/cli-session${process.argv.length > 3 ? '-' + process.argv[3].split('/').pop() : ''}.txt`), t);
  const has = (re, what) => check(re.test(t), what, t);
  check(code === 0, 'c4dbg ran the script', t);
  has(/Breakpoint 1 at 0x[0-9a-f]+: file src\/tests\/factorial\.c, line 2[3-6]\./, 'break main says where');
  has(/Breakpoint 1, main \(\) at src\/tests\/factorial\.c:26\n26\t\tn = 10;/, 'continue stops in main, at its first line');
  has(/\(c4dbg\) next\n28\t\tprintf\("Factorial: %lld\\n", factorial_recursive\(n\)\);/, 'next goes to line 28');
  has(/\(c4dbg\) step\nfactorial_recursive \(\) at src\/tests\/factorial\.c:13\n/, 'step goes into factorial_recursive');
  has(/\(c4dbg\) step\nfactorial_recursive_impl \(\) at src\/tests\/factorial\.c:10\n/, 'and into factorial_recursive_impl');
  has(/#0  factorial_recursive_impl \(0xa, 0x1\) at src\/tests\/factorial\.c:10\n#1  0x[0-9a-f]{8} in factorial_recursive \(0xa\) at src\/tests\/factorial\.c:13\n#2  0x[0-9a-f]{8} in main \(0x1, 0x[0-9a-f]+\) at src\/tests\/factorial\.c:28\n/,
    'bt: three frames, their arguments, the lines of their calls');
  has(/#0  factorial_recursive_impl \(0x7, 0x2d0\) at src\/tests\/factorial\.c:10\n#1  0x[0-9a-f]{8} in factorial_recursive_impl \(0x8, 0x5a\) at src\/tests\/factorial\.c:11\n#2 .*\(0x9, 0xa\).*\n#3 .*\(0xa, 0x1\).*\n#4 .*factorial_recursive \(0xa\).*\n#5 .*main/,
    'three hits deeper: six frames, 7 and 720 on top');
  has(/\(c4dbg\) info args\nn = 7\nacc = 720\n/, 'info args: n and acc by name, their values (SVAR)');
  has(/\(c4dbg\) info locals\nacc = 10\n\(c4dbg\) print n\n9\n\(c4dbg\) info args\nn = 9\n/, 'info locals, a parameter printed by its name, info args (SVAR)');
  has(/Run till exit from factorial_recursive_impl \(\)\n(?:factorial_recursive_impl \(\) at src\/tests\/factorial\.c:11\n)?11\t.*\nValue returned in a = 3628800/, 'finish: back in the caller at line 11, 10! returned');
  has(/Breakpoint 3, factorial_while \(\) at src\/tests\/factorial\.c:17\n17\t\tacc = 1;/, 'a breakpoint in factorial_while');
  has(/\(c4dbg\) next\n18\t\twhile\(n > 1\)\n\(c4dbg\) next\n19\t\t\tacc = acc \* n--;\n\(c4dbg\) next\n18\t/, 'next, next, next: 18, 19 and round to 18');
  has(/^pc\s+0x[0-9a-f]{8}/m, 'info registers');
  has(/\(c4dbg\) x\/4x \$sp\n0x[0-9a-f]{8}:\t0x[0-9a-f]{8}\t0x[0-9a-f]{8}\t0x[0-9a-f]{8}\t0x[0-9a-f]{8}/, 'x/4x $sp');
  has(/Dump of factorial_while:\n(?:.*\n)*=> 0x[0-9a-f]{8} <\+\d+>:\t/, 'disassemble marks pc');
  has(/\[the machine ended, status 0\]/, 'continue runs to the end');
  check(/Factorial: 3628800\nFactorial: 3628800/.test(m.out) && status === 0, 'the program printed its results and exited 0', `${m.out}\n${m.err}\nstatus ${status}`);
}

// ---- the map, read where the machine put the image ----
{
  const bytes = new Uint8Array(readFileSync(FACT));
  const p = new Program(bytes, 0x10000, 0x20000, FACT);
  const bad = p.map.funcs.filter(f => { const w = p.where(p.addr(f.start)); return !w.func || w.func.start !== f.start || w.line !== f.line; });
  check(p.map && p.map.funcs.length >= 4 && !bad.length, `every mapped function starts at its own line (${p.map.funcs.length})`, JSON.stringify(bad));
  const ten = p.lineAddrs('factorial.c', 10);
  check(ten.length === 1 && p.where(ten[0]).line === 10 && p.where(ten[0]).func.name === 'factorial_recursive_impl', 'line 10 is one address, in factorial_recursive_impl');
}

// ---- C4IX running: ^C pauses it, continue goes on, detach lets it go ----
{
  const IMG = 'src/c4bb/images/';
  const m = await machine(['-i', '-m', '64', '-hz', '100', '-d', IMG + 'disk', IMG + 'c4ix32.c4r']);
  const sock = createConnection({ host: '127.0.0.1', port: m.port });
  await new Promise(r => sock.once('connect', r));
  const wire = new Wire(s => sock.write(Buffer.from(s, 'latin1')));
  sock.on('data', d => wire.feed(d.toString('latin1')));
  sock.on('close', () => wire.close());          // the machine gone: what waits is answered, not left hanging
  const t = await new Target(wire).init();
  check(t.info.engine && t.image && /c4ix32\.c4r$/.test(t.image.path), `attached to a running C4IX (${t.info.engine})`);
  check(t.lastStop.reason === 'pause', 'attaching stopped it', JSON.stringify(t.lastStop));
  const r1 = await t.regs();
  await new Promise(r => setTimeout(r, 300));
  const r2 = await t.regs();
  check(r1.cycle > 0 && r1.cycle === r2.cycle, `stopped, its cycle stays at ${r1.cycle}`);
  setTimeout(() => wire.interrupt(), 500);
  const st = await t.cont();
  const r3 = await t.regs();
  check(st.reason === 'pause' && r3.cycle > r2.cycle, `continue, then ^C: paused again at cycle ${r3.cycle}`, JSON.stringify(st));
  await wire.request('D');
  sock.end();
  await new Promise(r => setTimeout(r, 300));
  check(m.child.exitCode === null, 'detached, it runs on');
  m.child.kill('SIGKILL');
}

console.log(fail ? `${NAME}: FAILED` : `${NAME}: all OK`);
process.exit(fail);
