// test-dbg-c4ix.mjs - the debugger on C4IX with its MMU (~/gate/plans/
// plan-debugger.md D3): a breakpoint waiting for a program, the task it
// stops in, the tasks, a kernel breakpoint for one task with its
// backtrace through the trap into the task's library and program, a
// breakpoint in a shared library that only one task's calls stop at,
// and next over a read() in another program. On libjs (cli.js) and on
// c4pc-host, whose transcripts must read the same.
//
//   node libjs/tests/test-dbg-c4ix.mjs [RUNNER...]     (default: both)
//
// The shell is given "ls /", then "cat" with a line for it to read.
import { spawn } from 'node:child_process';
import { writeFileSync, mkdirSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';

const TREE = fileURLToPath(new URL('../..', import.meta.url));
const IMG = 'src/c4bb/images/';
const env = { ...process.env, C4_SLOT_HELD: process.env.C4_SLOT_HELD || String(process.pid) };
let fail = 0;
const check = (name, ok, what, extra = '') => {
  console.log(`test-dbg-c4ix (${name}): ${what} ${ok ? 'OK' : 'FAILED'}${!ok && extra ? '\n' + extra : ''}`);
  if (!ok) fail = 1;
};

const SCRIPT = `
info tasks
break ls.c:main
continue
bt
info tasks
info threads
break sys_dispatch task $task
continue
bt
info sharedlibrary
delete
break __c4ix_syscall task $task
continue
continue
continue
delete
break cat.c:14
continue
next
info threads
delete
continue
`;
mkdirSync(join(TREE, '.dbg'), { recursive: true });
const scriptPath = join(TREE, '.dbg/c4ix-session.gdb');
writeFileSync(scriptPath, SCRIPT);

function session(name, runner) {
  return new Promise((res, rej) => {
    const m = spawn(runner[0], [...runner.slice(1), '--mmu', '--debug', '0', '--debug-wait', '-m', '64', '-hz', '100',
      '-d', IMG + 'disk', IMG + 'c4ix32.c4r'], { cwd: TREE, env, stdio: ['pipe', 'pipe', 'pipe'] });
    m.stdin.end('ls /\ncat\nhello\n');
    let out = '', err = '', port = 0;
    m.stdout.on('data', d => { out += d; });
    const done = new Promise(r => m.on('exit', code => r(code)));
    m.stderr.on('data', d => {
      err += d;
      const p = /debugger on 127\.0\.0\.1:(\d+)/.exec(err);
      if (!p || port) return;
      port = +p[1];
      const c = spawn(process.execPath, [join(TREE, 'tools/c4dbg.mjs'), '--port', String(port), '-x', scriptPath, '--batch'],
        { cwd: TREE, env, stdio: ['ignore', 'pipe', 'pipe'] });
      let t = '';
      c.stdout.on('data', d => { t += d; });
      c.stderr.on('data', d => { t += d; });
      c.on('exit', async code => {
        const status = await Promise.race([done, new Promise(r => setTimeout(() => { m.kill('SIGKILL'); r('killed'); }, 30000))]);
        res({ t, code, out, status });
      });
    });
    m.on('error', rej);
    setTimeout(() => { if (!port) { m.kill('SIGKILL'); rej(new Error(`${name}: no debugger port\n${err}`)); } }, 60000);
  });
}

const runs = process.argv.length > 2 ? [[process.argv[2].split('/').pop(), process.argv.slice(2)]]
  : [['libjs', [process.execPath, join(TREE, 'libjs/cli.js')]], ['c4pc-host', [join(TREE, 'c4pc-host')]]];
const texts = [];
for (const [name, runner] of runs) {
  const { t, code, out, status } = await session(name, runner);
  writeFileSync(join(TREE, `.dbg/c4ix-session-${name}.txt`), t);
  if (process.env.SHOW) console.log(t);
  const has = (re, what) => check(name, re.test(t), what, t);
  check(name, code === 0, 'c4dbg ran the script', t);
  has(/c4dbg: C4IX, 0 tasks/, 'C4IX known by its descriptor, before its first instruction');
  has(/Breakpoint 1 \(ls\.c:main\) pending/, 'break ls.c:main waits for ls');
  has(/Breakpoint 1 at 0x[0-9a-f]{8}: file src\/c4ix\/user\/ls\.c, line \d+\. \[task (\d+) ls\]\n\nBreakpoint 1, main \(\) at src\/c4ix\/user\/ls\.c:\d+ \[task \1 ls\]/,
    'set when ls starts, and stops in it, in its task');
  has(/\(c4dbg\) bt\n#0  main \(0x2, 0x[0-9a-f]+\) at src\/c4ix\/user\/ls\.c:\d+\n/, "bt: ls's main, its two arguments");
  has(/\*\s+\d+\s+\d+\s+running\s+ls\s+\/bin\/ls/, 'info tasks: ls running, marked');
  has(/^\s+2\s+1\s+\w+\s+init\s/m, 'info tasks: init');
  has(/\* CPU 0  user   main \(\) at src\/c4ix\/user\/ls\.c:\d+ \[task \d+ ls\]/, 'info threads: CPU 0 in user mode, in ls');
  has(/Breakpoint 2, sys_dispatch \(\) at src\/c4ix\/sys\.c:\d+ \[task \d+ ls\]/, "a kernel breakpoint for ls's task stops on ls's behalf");
  has(/#0  sys_dispatch \(0x[0-9a-f]+, 0x[0-9a-f]+\) at src\/c4ix\/sys\.c:\d+\n#1  0x[0-9a-f]{8} in sched_trap \(\) at src\/c4ix\/sched\.c:\d+\n    <trap from user mode at 0x[0-9a-f]{8}>\n#2  0x[0-9a-f]{8} in __c4ix_syscall \(.*\) at src\/c4ix\/lib\/libc4ix\.c:\d+\n(#\d .* at src\/c4ix\/lib\/libc4ix\.c:\d+\n)*#\d  0x[0-9a-f]{8} in main \(0x2, 0x[0-9a-f]+\) at src\/c4ix\/user\/ls\.c:\d+/,
    "bt: the kernel's frames, the trap, libc4ix's frames, ls's main");
  has(/\/lib\/libc4ix\.c4s\s+src\/c4bb\/images\/disk\/c4ix-libc4ix\.c4s/, 'info sharedlibrary: libc4ix, its host file');
  const lib = /break __c4ix_syscall task \$task\n[^]*?\(c4dbg\) delete/.exec(t);
  const libStops = lib ? (lib[0].match(/Breakpoint \d+, __c4ix_syscall \(\) at src\/c4ix\/lib\/libc4ix\.c:\d+ \[task (\d+) (\w+)\]/g) || []) : [];
  check(name, libStops.length === 3 && libStops.every(s => / ls\]$/.test(s)), "a breakpoint in libc4ix, for ls's task: three stops, all ls's", lib ? lib[0] : t);
  has(/Breakpoint \d+, cat_fd \(\) at src\/c4ix\/user\/cat\.c:14 \[task (\d+) cat\]\n14\t[^\n]*uread[^\n]*\n\(c4dbg\) next\n(?:\w+ \(\) at src\/c4ix\/user\/cat\.c:\d+ \[task \1 cat\]\n)?(1[5-9])\t/,
    "cat: next over its read() comes back in cat's task, past the line");
  has(/\[the machine ended, status 0\]/, 'continue runs to the end');
  check(name, /hello/.test(out) && status === 0, 'the shell ran ls and cat, and the machine shut down', `${out.slice(-600)}\nstatus ${status}`);
  texts.push([name, t.split('\n').slice(1).join('\n')]);
}
if (texts.length === 2) check('both', texts[0][1] === texts[1][1], 'the session reads the same on libjs and c4pc-host',
  'diff .dbg/c4ix-session-libjs.txt .dbg/c4ix-session-c4pc-host.txt');
console.log(fail ? 'test-dbg-c4ix: FAILED' : 'test-dbg-c4ix: all OK');
process.exit(fail);
