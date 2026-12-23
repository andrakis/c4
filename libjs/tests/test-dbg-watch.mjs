// test-dbg-watch.mjs - the debugger's watchpoints, catches, tracepoints
// and branch ring (~/gate/plans/plan-debugger.md D5), on libjs (cli.js)
// and on c4pc-host, whose transcripts must read the same.
//
//   node libjs/tests/test-dbg-watch.mjs .dbg/watch32.c4r [RUNNER...]   (default: both)
//
// A bare program (src/tests/dbgwatch.c, compiled -g) writes one global a
// store's way, memcpy's and read()'s (the disk's DMA), and the writer of
// each is told; then a store to the ROM and a DBG are caught, and a
// tracepoint and a logging watchpoint log five hits each without
// stopping. Three more runs end in a wild jump, a TLEV that restores
// itself and the boot stack's guard: each is caught instead of halting,
// and the ring shows how it got there. Then C4IX with its MMU: a kernel
// word's known writer (boot_lastid, boot_done), and crc32's buffer, read
// by C4IX's CRC accelerator and written by the kernel through the user
// window. The session is driven from here, a command at a time, so that
// an address found at a stop can be watched.
import { spawn } from 'node:child_process';
import { writeFileSync, mkdirSync, readFileSync, existsSync } from 'node:fs';
import { join, isAbsolute, dirname, basename } from 'node:path';
import { createConnection } from 'node:net';
import { fileURLToPath } from 'node:url';
import { Wire, Target, Program, Session } from '../dbg-client.mjs';
import { C4ix, sysrootImages } from '../dbg-c4ix.mjs';

const TREE = fileURLToPath(new URL('../..', import.meta.url));
const IMG = 'src/c4bb/images/';
const env = { ...process.env, C4_SLOT_HELD: process.env.C4_SLOT_HELD || String(process.pid) };
const prog = process.argv[2] || '.dbg/watch32.c4r';
let fail = 0;
const check = (name, ok, what, extra = '') => {
  console.log(`test-dbg-watch (${name}): ${what} ${ok ? 'OK' : 'FAILED'}${!ok && extra ? '\n' + extra : ''}`);
  if (!ok) fail = 1;
};
const hx = v => '0x' + (v >>> 0).toString(16).padStart(8, '0');

mkdirSync(join(TREE, '.dbg'), { recursive: true });
writeFileSync(join(TREE, '.dbg/watch-data.txt'), 'D5ok and the rest of the file\n');

// a machine waiting for its debugger, and a session on it: { cmd(line), word(a, dir), regs(), lines, end() }
function attach(runner, args, input) {
  return new Promise((res, rej) => {
    const m = spawn(runner[0], [...runner.slice(1), '--debug', '0', '--debug-wait', ...args], { cwd: TREE, env, stdio: ['pipe', 'pipe', 'pipe'] });
    if (input !== undefined) m.stdin.end(input);
    let out = '', err = '', port = 0;
    m.stdout.on('data', d => { out += d; });
    const done = new Promise(r => m.on('exit', code => r(code)));
    m.on('error', rej);
    const timer = setTimeout(() => { if (!port) { m.kill('SIGKILL'); rej(new Error(`no debugger port\n${err}`)); } }, 60000);
    m.stderr.on('data', async d => {
      err += d;
      const p = /debugger on 127\.0\.0\.1:(\d+)/.exec(err);
      if (!p || port) return;
      port = +p[1];
      clearTimeout(timer);
      try {
        const sock = createConnection({ host: '127.0.0.1', port });
        sock.setNoDelay(true);
        await new Promise((ok, no) => { sock.once('connect', ok); sock.once('error', no); });
        const wire = new Wire(s => sock.write(Buffer.from(s, 'latin1')));
        sock.on('data', x => wire.feed(x.toString('latin1')));
        sock.on('close', () => wire.close());
        const t = await new Target(wire).init();
        const img = t.image.path;
        const p0 = new Program(new Uint8Array(readFileSync(join(TREE, img))), t.image.code, t.image.data, img);
        const lines = [];
        const source = path => { const f = isAbsolute(path) ? path : join(TREE, path); return existsSync(f) ? readFileSync(f, 'latin1') : null; };
        const s = new Session(t, p0, { print: x => lines.push(...String(x).split('\n')), source });
        const os = await C4ix.detect(t, p0, sysrootImages(join(TREE, dirname(img), 'disk'), { existsSync, readFileSync, join, basename }));
        if (os) await s.setOs(os);
        const cmd = async line => {
          lines.push(`(c4dbg) ${line}`);
          try { await s.exec(line); } catch (e) { lines.push(`Error: ${e.message}`); }
        };
        const end = async () => {
          sock.end();
          const status = await Promise.race([done, new Promise(r => setTimeout(() => { m.kill('SIGKILL'); r('killed'); }, 30000))]);
          return { status, out };
        };
        res({ cmd, s, t, lines, end, text: () => lines.join('\n') });
      } catch (e) { m.kill('SIGKILL'); rej(e); }
    });
  });
}

const runs = process.argv.length > 3 ? [[process.argv[3].split('/').pop(), process.argv.slice(3)]]
  : [['libjs', [process.execPath, join(TREE, 'libjs/cli.js')]], ['c4pc-host', [join(TREE, 'c4pc-host')]]];
const texts = new Map();
const keep = (name, part, text) => {
  writeFileSync(join(TREE, `.dbg/watch-${part}-${name}.txt`), text + '\n');
  if (!texts.has(part)) texts.set(part, []);
  texts.get(part).push([name, text]);
};

for (const [name, runner] of runs) {
  // ---- the bare program's writes, catches and tracepoints ----
  {
    const d = await attach(runner, ['-d', '.dbg', prog, 'w']);
    for (const c of ['break main', 'continue', 'watch target', 'continue', 'continue', 'continue', 'info breakpoints', 'delete 2',
                     'catch', 'continue', 'catch dbg wild guard tlev rom', 'continue', 'trace bump', 'watch counter log', 'continue'])
      await d.cmd(c);
    const t = d.text(), { status, out } = await d.end();
    keep(name, 'writes', t);
    if (process.env.SHOW) console.log(t);
    const has = (re, what) => check(name, re.test(t), what, t);
    has(/Watchpoint 2: 0x[0-9a-f]{8}, 4 bytes/, 'watch target: on its word');
    has(/Watchpoint 2: 0x[0-9a-f]{8} \(4 bytes\) written by SI at 0x[0-9a-f]{8} in main \(\) at src\/tests\/dbgwatch\.c:33\nOld value = 0x00000000\nNew value = 0x0000002a/,
        'a store: SI, in main, line 33, 0 -> 42');
    has(/written by MCPY at 0x[0-9a-f]{8} in main \(\) at src\/tests\/dbgwatch\.c:35\nOld value = 0x0000002a\nNew value = 0x00000007/,
        'memcpy: MCPY, line 35, 42 -> 7');
    has(/written by READ \(disk DMA\) at 0x[0-9a-f]{8} in main \(\) at src\/tests\/dbgwatch\.c:38\nOld value = 0x00000007\nNew value = 0x6b6f3544/,
        "read(): the disk's DMA, line 38, 7 -> \"D5ok\"");
    has(/\n2\s+0x[0-9a-f]{8}  3\s+watch, 4 bytes \(physical\)/, 'info breakpoints: the watchpoint, three hits');
    has(/Catching: wild guard tlev rom\n/, 'a client has the halts caught (not DBG) from the start');
    has(/Caught a store to ROM 0x00000010 by SI at 0x[0-9a-f]{8} in main \(\) at src\/tests\/dbgwatch\.c:40\./, 'a store to the ROM: caught, its SI named');
    has(/Caught DBG at 0x[0-9a-f]{8}\.\n/, 'catch dbg: the DBG opcode stops in the host debugger');
    const traces = (t.match(/\[trace 3\] cpu 0 cycle \d+: at 0x[0-9a-f]{8}  \(main\)/g) || []).length;
    const wlogs = (t.match(/\[trace 4\] cpu 0 cycle \d+: wrote 0x[0-9a-f]{8}: 0x[0-9a-f]{8} -> 0x[0-9a-f]{8}  \(main\)/g) || []).length;
    check(name, traces === 5 && wlogs === 5, `a tracepoint and a logging watchpoint: five hits each logged (${traces}, ${wlogs})`, t);
    has(/\[trace 4\][^\n]*: 0x00000000 -> 0x00000001[^]*\[trace 4\][^\n]*: 0x0000000a -> 0x0000000f/, 'the logged values: 0 -> 1 up to 10 -> 15');
    has(/\(c4dbg\) continue\n(\[trace [34]\][^\n]*\n){10}\[the machine ended, status 0\]/, '... and nothing stopped it: the machine ran to its end');
    check(name, /dbgwatch: target 6b6f3544 counter 15/.test(out) && status === 0, 'the program ran as it would have', `${out}\nstatus ${status}`);
  }
  // ---- the catches that end the machine: caught, the ring, then the halt ----
  for (const [mode, part, re, what, end] of [
    ['j', 'wild', /Caught a jump to 0x00000000, the null guard, from \w+ at 0x[0-9a-f]{8} in main \(\) at src\/tests\/dbgwatch\.c:46\./, 'a wild jump: caught, the bad call in main named', 154],
    ['t', 'tlev', /Caught a TLEV at 0x00000010 that restores its own address\./, 'a TLEV that restores itself: caught', 155],
    ['g', 'guard', /Caught the boot stack's guard: 0x[0-9a-f]{8}, by SI at 0x[0-9a-f]{8} in main \(\) at src\/tests\/dbgwatch\.c:54\./, "the boot stack's guard: caught, the SI at line 54", 153],
  ]) {
    const d = await attach(runner, [prog, mode]);
    for (const c of ['continue', 'info ring 4', 'bt', 'continue']) await d.cmd(c);
    const t = d.text(), { status } = await d.end();
    keep(name, part, t);
    if (process.env.SHOW) console.log(t);
    check(name, re.test(t), what, t);
    if (mode === 'j') check(name, /#0  0x[0-9a-f]{8} \w+\s+-> 0x00000000   main -> \?\?/.test(t), 'info ring: the newest transfer is the call from main to 0', t);
    if (mode === 't') check(name, /#0  0x[0-9a-f]{8} LEV\s+-> 0x00000010   wedge -> \?\?/.test(t), "info ring: the newest is wedge's LEV to the TLEV", t);
    if (mode === 'g') check(name, /#0  0x[0-9a-f]{8} BZ\s+-> 0x[0-9a-f]{8}   main -> main \(src\/tests\/dbgwatch\.c:52\)/.test(t), "info ring: the newest is main's branch to the guard's lines", t);
    check(name, new RegExp(`\\[the machine ended, status ${end}\\]`).test(t), `continue: the halt it held back (status ${end})`, `${t}\nstatus ${status}`);
  }
  // ---- C4IX with its MMU: a kernel word, the accelerator, the user window ----
  {
    const d = await attach(runner, ['--mmu', '-m', '64', '-hz', '100', '-d', IMG + 'disk', IMG + 'c4ix32.c4r'], 'crc32 /lib/libc4ix.c4s\n');
    for (const c of ['watch boot_lastid', 'continue', 'delete', 'break crc32.c:48', 'continue', 'break arc_crc32 task $task', 'continue', 'bt 1'])
      await d.cmd(c);
    const r = await d.t.regs();
    const buf = await d.s.word(r.bp + 3 * d.t.W, r.ptbr);    // arc_crc32(crc, buf, len): buf, the middle argument
    for (const c of ['delete', `rwatch ${hx(buf)}`, 'continue', 'delete', `watch ${hx(buf)}`, 'continue', 'delete', 'continue'])
      await d.cmd(c);
    const t = d.text(), { status, out } = await d.end();
    keep(name, 'c4ix', t.replaceAll(hx(buf), 'BUF'));
    if (process.env.SHOW) console.log(t);
    const has = (re, what) => check(name, re.test(t), what, t);
    has(/Watchpoint 1: 0x[0-9a-f]{8} \(4 bytes\) written by SI at 0x[0-9a-f]{8} in boot_done \(\) at src\/c4ix\/boot\.c:137\n/,
        "a kernel word: boot_lastid, written by its one writer, boot_done");
    has(/Breakpoint 3, arc_crc32 \(\) at src\/c4ix\/lib\/archive\.c:\d+ \[task (\d+) crc32\]/, "crc32's arc_crc32, in its task");
    has(new RegExp(`Read watchpoint 4: 0x[0-9a-f]{8}, 4 bytes \\(task \\d+'s ${hx(buf)}\\)`), "rwatch crc32's buffer: its task's address, made physical");
    has(/Watchpoint 4: 0x[0-9a-f]{8} \(4 bytes\) read by accelerator os\/c4ix op 0 at 0x[0-9a-f]{8} in arc_crc32 \(\) at src\/c4ix\/lib\/archive\.c:\d+\n/,
        "read by C4IX's CRC accelerator, in arc_crc32");
    has(/Watchpoint 5: 0x[0-9a-f]{8} \(4 bytes\) written by (MCPY|SI|SC|READ \(disk DMA\)|disk DMA \(block device\)) at 0x[0-9a-f]{8} in \w+ \(\) at src\/c4ix\/(?!user\/)[\w/]+\.c:\d+\nOld value = 0x[0-9a-f]{8}\nNew value = 0x[0-9a-f]{8}\n/,
        "written again by the kernel, through the user window: its next read()");
    has(/\[the machine ended, status 0\]/, 'continue runs to the end');
    check(name, /^[0-9a-f]{8} \d+ \/lib\/libc4ix\.c4s$/m.test(out) && status === 0, 'crc32 printed its line, and the machine shut down', `${out.slice(-600)}\nstatus ${status}`);
  }
}
if (runs.length === 2) for (const [part, both] of texts)
  check('both', both.length === 2 && both[0][1] === both[1][1], `the ${part} session reads the same on libjs and c4pc-host`,
        `diff .dbg/watch-${part}-libjs.txt .dbg/watch-${part}-c4pc-host.txt`);
console.log(fail ? 'test-dbg-watch: FAILED' : 'test-dbg-watch: all OK');
process.exit(fail);
