// test-dbg-time.mjs - time while the debugger has the machine stopped
// (~/gate/plans/plan-debugger.md D6), on libjs (cli.js) and on c4pc-host.
//
//   node libjs/tests/test-dbg-time.mjs .dbg/time32.c4r [RUNNER...]   (default: both)
//
// Stopped for 5 s at a breakpoint, a machine's clocks stand still:
// - a bare program (src/tests/dbgtime.c) with the PIT ticking every 10
//   ms reads the real-time clock (RTC_MS) on each side of the stop: it
//   moved on less than 100 ms, and the PIT then ticks at its rate;
// - C4IX with its network card, on the real clock (c4pc-host's wall-clock
//   mode; libjs paces its own clock to the real one): `cat` of
//   /proc/uptime twice, stopped between the two for 5 s, sees them less
//   than 100 ms apart; and the 4 s wait after (top's, 2 s after each of
//   its two screens: the base system has no sleep) takes 4 real seconds,
//   not the moment a clock catching up the pause would make of it. Less
//   only by what the machine was behind the real clock before the stop
//   (a start slowed by a busy host, which libjs's pacing makes up after
//   at full speed): that is no catching up of the stop. A wait before the
//   stop (top's again) lets it make up most of that first, so that even a
//   busy host leaves the check something to tell.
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
const prog = process.argv[2] || '.dbg/time32.c4r';
const PAUSE = 5000;
let fail = 0;
const check = (name, ok, what, extra = '') => {
  console.log(`test-dbg-time (${name}): ${what} ${ok ? 'OK' : 'FAILED'}${!ok && extra ? '\n' + extra : ''}`);
  if (!ok) fail = 1;
};
const sleep = ms => new Promise(r => setTimeout(r, ms));

mkdirSync(join(TREE, '.dbg'), { recursive: true });

// a machine waiting for its debugger, and a session on it: { cmd(line), lines, end() };
// its output as it came, each piece with the real time it came at (chunks)
function attach(runner, args, input) {
  return new Promise((res, rej) => {
    const m = spawn(runner[0], [...runner.slice(1), '--debug', '0', '--debug-wait', ...args], { cwd: TREE, env, stdio: ['pipe', 'pipe', 'pipe'] });
    if (input !== undefined) m.stdin.end(input);
    let out = '', err = '', port = 0;
    const chunks = [];
    m.stdout.on('data', d => { out += d; chunks.push([Date.now(), out.length]); });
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
          const status = await Promise.race([done, new Promise(r => setTimeout(() => { m.kill('SIGKILL'); r('killed'); }, 60000))]);
          return { status, out, err };
        };
        // the real time the output's first N bytes had come by, or 0
        const when = n => { for (const [at, k] of chunks) if (k >= n) return at; return 0; };
        res({ cmd, lines, end, when, text: () => lines.join('\n') });
      } catch (e) { m.kill('SIGKILL'); rej(e); }
    });
  });
}

const runs = process.argv.length > 3 ? [[process.argv[3].split('/').pop(), process.argv.slice(3)]]
  : [['libjs', [process.execPath, join(TREE, 'libjs/cli.js')]], ['c4pc-host', [join(TREE, 'c4pc-host')]]];
const keep = (name, part, text) => writeFileSync(join(TREE, `.dbg/time-${part}-${name}.txt`), text + '\n');
// UDP ports for the network card, not another run's (its peer need not be there)
let port = 20000 + Math.floor(Math.random() * 20000);

for (const [name, runner] of runs) {
  // ---- the bare program: RTC_MS and the PIT ----
  {
    const d = await attach(runner, [prog]);
    for (const c of ['break mark', 'continue']) await d.cmd(c);
    await sleep(PAUSE);
    await d.cmd('continue');
    const t = d.text(), { status, out } = await d.end();
    keep(name, 'pit', t);
    if (process.env.SHOW) console.log(t);
    check(name, /Breakpoint 1, mark \(\) at src\/tests\/dbgtime\.c:\d+/.test(t), 'stopped at mark, the PIT ticking', t);
    const r = /dbgtime: rtc (-?\d+) time (-?\d+) ticks (-?\d+), then (\d+) in 300 ms/.exec(out);
    check(name, r && status === 0, 'the program ran to its end', `${out}\nstatus ${status}`);
    if (r) {
      check(name, +r[1] >= 0 && +r[1] < 100, `RTC_MS across the ${PAUSE / 1000} s stop: ${r[1]} ms, under 100`);
      check(name, +r[2] >= 0 && +r[2] < 100, `TIME across it: ${r[2]} ms, under 100`);
      check(name, +r[3] <= 1, `the PIT's ticks across it: ${r[3]}, none held back to come at once`);
      check(name, +r[4] >= 20 && +r[4] <= 40, `then the PIT at its rate: ${r[4]} ticks in 300 ms of RTC_MS`);
    }
  }
  // ---- C4IX on the real clock: /proc/uptime, and a wait ----
  {
    const net = `udp:${port}:${port + 1}`;
    port += 2;
    const d = await attach(runner, ['--mmu', '-m', '64', '-hz', '100', '--net', net, '-d', IMG + 'disk', IMG + 'c4ix32.c4r'],
      'top -b -n 2 -d 2\ncat /proc/uptime /proc/uptime\ntop -b -n 2 -d 2\ncat /proc/uptime\n');
    await d.cmd('break cat.c:34');
    const go = Date.now();   // the machine's clock starts: it waited for us till now
    await d.cmd('continue');
    await sleep(PAUSE);
    for (const c of ['delete', 'continue']) await d.cmd(c);
    const t = d.text(), { status, out } = await d.end();
    keep(name, 'c4ix', t);
    if (process.env.SHOW) console.log(t);
    check(name, /Breakpoint 1, main \(\) at src\/c4ix\/user\/cat\.c:34 \[task \d+ cat\]/.test(t), "stopped in cat, between its two files", t);
    const ups = [...out.matchAll(/^(\d+\.\d\d) \d+\.\d\d$/gm)];
    check(name, ups.length === 3 && status === 0, 'three uptimes, and the machine shut down', `${out.slice(-800)}\nstatus ${status}`);
    if (ups.length === 3) {
      const [u1, u2, u3] = ups.map(x => +x[1]);
      check(name, u2 - u1 >= 0 && u2 - u1 < 0.1, `/proc/uptime across the ${PAUSE / 1000} s stop: ${(u2 - u1).toFixed(2)} s, under 0.1`);
      check(name, u3 - u2 >= 3.9 && u3 - u2 < 5, `then top's 4 s wait: ${(u3 - u2).toFixed(2)} s of uptime`);
      const at = i => d.when(ups[i].index + ups[i][0].length);
      const real = (at(2) - at(1)) / 1000;
      // what the machine was behind the real clock when it printed the
      // first: it may make that up in the wait, the stop it may not (0.5 s
      // for the stamps and uptime's hundredths). Caught up, the stop would
      // leave the wait next to no real time.
      const behind = Math.max(0, (at(0) - go) / 1000 - u1);
      const hurried = (u3 - u2) - real;
      const tells = behind + 1 < u3 - u2;
      check(name, hurried <= behind + 0.5, `... in ${real.toFixed(2)} real s: hurried ${hurried.toFixed(2)} s, `
        + `no more than the ${behind.toFixed(2)} s it was behind before the stop, not to catch up the stop`
        + (tells ? '' : " (this run can't tell: it was behind by most of the wait)"));
    }
  }
}
console.log(fail ? 'test-dbg-time: FAILED' : 'test-dbg-time: all OK');
process.exit(fail);
