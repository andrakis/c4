// test-dbg-page.mjs - the debugger's panel in the page (~/gate/plans/
// plan-debugger.md D8, docs/debugger.md): C4IX booted with ?debug, to its
// shell on the terminal. In the panel, ls's source opened from the
// program list and the line of its main clicked: a breakpoint that waits
// for ls. Then `ls /` typed at the shell: the machine stops there, in ls's
// task, and the panel shows the stop, the backtrace, the registers (user
// mode, ls's task) and the line marked. Next goes on a line; Continue lets
// ls finish, its listing on the terminal; a click on the line takes the
// breakpoint away. A screenshot at the stop and at the end. Then two CPUs,
// each on a worker of its own (?cpus=2&parallel): ls stopped in its task,
// the CPU named; a click on the other CPU shows where that one is, a
// click back the stop again; the breakpoint deleted, and ls finishes.
// Then ?debug=ws: no panel, the bar giving the port the page's server
// opened for it, and c4dbg attached there: a breakpoint waiting for ls, ls run in the page,
// the stop and its backtrace in c4dbg; c4dbg leaves, and ls finishes.
//
// Over CDP, in a tab of its own in one of the user's Chromes (cdp.mjs),
// against a page served from this tree through the https proxy (a plain
// http address is no secure context, and the page's worker never runs):
//
//   node libjs/serve.mjs PORT &
//   node libjs/tests/test-dbg-page.mjs http://127.0.0.1:9224 https://PORT.DOMAIN [OUTDIR]
//   node libjs/tests/test-dbg-page.mjs --serve PORT http://127.0.0.1:9224 [OUTDIR]
//
// --serve PORT: the page served here, on PORT, by serve.mjs's server, and
// reached at https://PORT.<the proxy's domain> (src/c4bb/tools/
// proxy-domain.mjs: C4_PROXY_DOMAIN, or .proxy-domain). The browser must
// be signed in to the proxy on PORT already: the test signs in nowhere,
// and says so if it finds the login page. ?persist=0 and ?uploads=0: it
// leaves nothing in the page's store.

import { mkdirSync, writeFileSync } from 'node:fs';
import { spawn } from 'node:child_process';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { Browser } from './cdp.mjs';
import { makeServer } from '../serve.mjs';
import { proxyUrl } from '../../src/c4bb/tools/proxy-domain.mjs';

const argv = process.argv.slice(2);
let server = null, port = 0;
if (argv[0] === '--serve') { port = Number(argv[1]); argv.splice(0, 2); }
const cdp = argv[0] || 'http://127.0.0.1:9224';
const base = port ? proxyUrl(port) : argv[1];
const outdir = (port ? argv[1] : argv[2]) || '.dbg/page';
if (!base || !/^https:/.test(base)) {
  console.error(port ? 'test-dbg-page: no proxy domain (C4_PROXY_DOMAIN, or .proxy-domain): the page needs https'
    : 'test-dbg-page: give the page as https://PORT.DOMAIN (the proxy), after the CDP address');
  process.exit(2);
}
if (port) {
  server = makeServer(undefined, true);
  await new Promise((res, rej) => { server.once('error', rej); server.listen(port, '0.0.0.0', res); });
}
let fail = 0;
const ok = (what, cond, extra = '') => {
  console.log(`test-dbg-page: ${what} ${cond ? 'OK' : 'FAILED'}${!cond && extra ? '\n  ' + String(extra).slice(-1200) : ''}`);
  if (!cond) fail = 1;
  return cond;
};
const sleep = ms => new Promise(r => setTimeout(r, ms));
mkdirSync(outdir, { recursive: true });

const b = await Browser.connect(cdp);
console.log(`test-dbg-page: ${b.version}`);
const tab = await b.newTab(false);
try {
  const shot = async name => { writeFileSync(`${outdir}/${name}.png`, await tab.screenshot()); console.log(`test-dbg-page: screenshot ${outdir}/${name}.png`); };
  const text = id => tab.eval(`(document.getElementById(${JSON.stringify(id)}) || {}).textContent || ''`);
  // a click where a person would make it: the element's middle
  const click = async sel => {
    const r = await tab.eval(`(() => { const e = document.querySelector(${JSON.stringify(sel)}); if (!e) return null;
      e.scrollIntoView({ block: 'center' }); const b = e.getBoundingClientRect(); return [b.left + Math.min(b.width / 2, 20), b.top + b.height / 2]; })()`);
    if (!r) throw new Error(`nothing to click at ${sel}`);
    await tab.mouse('mouseMoved', r[0], r[1]);
    await tab.mouse('mousePressed', r[0], r[1], 'left', 1);
    await tab.mouse('mouseReleased', r[0], r[1], 'left', 0);
  };
  const until = async (expr, ms) => tab.waitFor(expr, ms, 250);

  await tab.goto(`${base}/libjs/web/?image=../../src/c4bb/images/c4ix32.c4r&disk=../../src/c4bb/images/disk&mmu=1&persist=0&uploads=0&debug`);
  const page = await until('!!window.c4m', 30000);
  if (!ok('the page loads (the browser signed in to the proxy on this port)', page, await tab.eval('location.href + " " + document.title'))) throw new Error('no page');
  ok('the panel attaches: C4IX known by its descriptor',
    await until(`/C4IX, \\d+ tasks/.test(document.getElementById('dbg-out').textContent)`, 60000), await text('dbg-out'));
  ok('C4IX boots to its shell, the machine going on after the attach',
    await until(`/c4ix@c4ix:\\/\\$ $/.test(document.getElementById('terminal').textContent)`, 120000), (await text('terminal')).slice(-600));

  // ls's source, from the program list; the line of its main clicked
  await tab.eval(`(() => { const s = document.getElementById('dbg-prog'); s.value = 'c4ix-ls.c4r'; s.dispatchEvent(new Event('change')); })()`);
  ok('the program list opens ls: its source shown',
    await until(`document.getElementById('dbg-file').value.endsWith('/ls.c') && document.querySelectorAll('#dbg-code .ln').length > 50`, 20000),
    await tab.eval(`document.getElementById('dbg-file').value`));
  const line = await tab.eval(`(() => { const l = [...document.querySelectorAll('#dbg-code .ln')].find(l => /^\\d+int main\\(/.test(l.textContent)); return l ? +l.dataset.line : 0; })()`);
  ok(`main is on a line with code (${line})`, line > 0 && await tab.eval(`document.querySelector('#dbg-code .ln[data-line="${line}"]').classList.contains('code')`));
  await click(`#dbg-code .ln[data-line="${line}"] .no`);
  ok('a click on it: a breakpoint that waits for ls, the machine running again',
    await until(`/ls\\.c:${line} \\(waits for its program\\)/.test(document.getElementById('dbg-bps').textContent) && document.getElementById('dbg-state').textContent === 'running'`, 20000),
    `${await text('dbg-bps')}\n${await text('dbg-out')}`);
  ok('... marked in the source', await tab.eval(`document.querySelector('#dbg-code .ln[data-line="${line}"]').classList.contains('bp')`));

  // ls run from the terminal: the stop
  await tab.eval(`window.c4m.write('ls /\\n')`);
  const stopped = await until(`document.getElementById('dbg-state').textContent === 'stopped'`, 30000);
  const out = await text('dbg-out');
  ok('ls /: the machine stops', stopped, out);
  ok('... at the breakpoint, in ls\'s main, in its task',
    new RegExp(`Breakpoint 1, main \\(\\) at src/c4ix/user/ls\\.c:${line} \\[task (\\d+) ls\\]`).test(out), out);
  ok('... the panel says where', new RegExp(`main \\(\\) at src/c4ix/user/ls\\.c:${line} \\[task \\d+ ls\\]`).test(await text('dbg-where')), await text('dbg-where'));
  const bt = await tab.eval(`[...document.querySelectorAll('#dbg-bt li')].map(l => l.textContent)`);
  ok('the backtrace: ls\'s main, its two arguments', /^main \(0x2, 0x[0-9a-f]+\) at src\/c4ix\/user\/ls\.c:\d+$/.test(bt[0] || ''), bt.join('\n'));
  const regs = await tab.eval(`Object.fromEntries([...document.querySelectorAll('#dbg-regs tr')].map(r => [r.cells[0].textContent, r.cells[1] ? r.cells[1].textContent : '']))`);
  const task = +(/\[task (\d+) ls\]/.exec(out) || [])[1];
  ok('the registers: user mode, ls\'s task, its pc', regs.mode === '0x00000001' && parseInt(regs.task, 16) === task && /^0x[0-9a-f]{8}$/.test(regs.pc || ''), JSON.stringify(regs));
  ok('the line marked as the stop\'s, in ls.c',
    await tab.eval(`document.getElementById('dbg-file').value.endsWith('/ls.c') && (document.querySelector('#dbg-code .ln.cur') || {}).dataset?.line === '${line}'`));
  ok('the tasks: ls running, marked', /ls/.test(await tab.eval(`(document.querySelector('#dbg-tasks tr.on') || {}).textContent || ''`)),
    await text('dbg-tasks'));
  await shot('stopped-in-ls');

  // Next: a line on, in ls; Continue: ls finishes
  await click('.dbg-bar button[data-do="next"]');
  await until(`document.getElementById('dbg-state').textContent === 'stopped' && !/:${line} \\[/.test(document.getElementById('dbg-where').textContent)`, 20000);
  const w2 = await text('dbg-where');
  ok('Next: a line further on in ls\'s main', new RegExp(`^main \\(\\) at src/c4ix/user/ls\\.c:(\\d+) \\[task ${task} ls\\]`).test(w2) && +/ls\.c:(\d+)/.exec(w2)[1] > line, w2);
  // the breakpoint taken away by its line, then on
  await click(`#dbg-code .ln[data-line="${line}"] .no`);
  ok('a click on the line again: the breakpoint gone',
    await until(`/none/.test(document.getElementById('dbg-bps').textContent)`, 20000), await text('dbg-bps'));
  await click('.dbg-bar button[data-do="continue"]');
  ok('Continue: ls lists / on the terminal, back at the prompt',
    await until(`/ls \\/\\n(?:[^\\n]*\\n)*bin\\/\\n(?:[^\\n]*\\n)*c4ix@c4ix:\\/\\$ $/.test(document.getElementById('terminal').textContent)`, 30000),
    (await text('terminal')).slice(-600));
  ok('... the machine running', (await text('dbg-state')) === 'running');
  // Pause: stopped wherever it is (the idle task, most likely), then on again
  await click('.dbg-bar button[data-do="pause"]');
  ok('Pause: the machine stops where it is', await until(`document.getElementById('dbg-state').textContent === 'stopped'`, 20000)
    && /Paused, /.test(await text('dbg-out')), (await text('dbg-out')).slice(-400));
  await click('.dbg-bar button[data-do="continue"]');
  ok('... and goes on', await until(`document.getElementById('dbg-state').textContent === 'running'`, 10000));
  await shot('end');

  // ---- two CPUs, each on a worker of its own ----
  await tab.goto(`${base}/libjs/web/?image=../../src/c4bb/images/c4ix32.c4r&disk=../../src/c4bb/images/disk&mmu=1&persist=0&uploads=0&cpus=2&parallel&debug`);
  await until('!!window.c4m', 30000);
  ok('?parallel: the page is cross-origin isolated (threads)', await tab.eval('crossOriginIsolated'));
  ok('two CPUs: the panel attaches', await until(`/libjs, 2 CPUs/.test(document.getElementById('dbg-out').textContent)`, 60000), await text('dbg-out'));
  ok('... C4IX boots to its shell', await until(`/c4ix@c4ix:\\/\\$ \\s*$/.test(document.getElementById('terminal').textContent)`, 120000),
    (await text('terminal')).slice(-400));
  await tab.eval(`(() => { const s = document.getElementById('dbg-prog'); s.value = 'c4ix-ls.c4r'; s.dispatchEvent(new Event('change')); })()`);
  await until(`document.getElementById('dbg-file').value.endsWith('/ls.c') && !!document.querySelector('#dbg-code .ln[data-line="${line}"]')`, 20000);
  await click(`#dbg-code .ln[data-line="${line}"] .no`);
  await until(`/waits for its program/.test(document.getElementById('dbg-bps').textContent) && document.getElementById('dbg-state').textContent === 'running'`, 20000);
  await tab.eval(`window.c4m.write('ls /\\n')`);
  const stop2 = await until(`document.getElementById('dbg-state').textContent === 'stopped'`, 30000);
  const w0 = await text('dbg-where');
  const m0 = new RegExp(`^CPU (\\d): main \\(\\) at src/c4ix/user/ls\\.c:${line} \\[task \\d+ ls\\]`).exec(w0);
  ok("two CPUs: ls / stops in ls's main, the CPU that ran it named", stop2 && !!m0, w0);
  await shot('two-cpus-stopped');
  if (m0) {
    const c0 = +m0[1], other = 1 - c0;
    await click(`#dbg-cpus [data-cpu="${other}"]`);
    ok(`a click on CPU ${other}: where it is, not ls's stop`,
      await until(`/^CPU ${other}: /.test(document.getElementById('dbg-where').textContent)`, 15000) && !/ls\.c:/.test(await text('dbg-where')), await text('dbg-where'));
    await click(`#dbg-cpus [data-cpu="${c0}"]`);
    ok(`... and on CPU ${c0} again: the stop`, await until(`/^CPU ${c0}: main \\(\\) at src\\/c4ix\\/user\\/ls\\.c:/.test(document.getElementById('dbg-where').textContent)`, 15000),
      await text('dbg-where'));
  }
  await click('#dbg-bps button[data-no]');
  await until(`/none/.test(document.getElementById('dbg-bps').textContent)`, 15000);
  await click('.dbg-bar button[data-do="continue"]');
  ok('two CPUs: the breakpoint deleted, Continue: ls lists /',
    await until(`/ls \\/\\n(?:[^\\n]*\\n)*bin\\/\\n(?:[^\\n]*\\n)*c4ix@c4ix:\\/\\$ $/.test(document.getElementById('terminal').textContent)`, 30000),
    (await text('terminal')).slice(-400));

  // ---- ?debug=ws: c4dbg attached through the page's server ----
  const TREE = fileURLToPath(new URL('../..', import.meta.url));
  const wsPort = 20000 + Math.floor(Math.random() * 20000);
  await tab.goto(`${base}/libjs/web/?image=../../src/c4bb/images/c4ix32.c4r&disk=../../src/c4bb/images/disk&mmu=1&persist=0&uploads=0&debug=ws&dbgport=${wsPort}`);
  await until('!!window.c4m', 30000);
  ok(`?debug=ws: no panel, the bar gives the port (${wsPort})`,
    await until(`!!window.c4dbgWs && window.c4dbgWs.port === ${wsPort} && document.getElementById('debug-pane').hidden`, 20000),
    await tab.eval(`(document.getElementById('dbg-ws') || {}).textContent`));
  ok('... C4IX boots to its shell', await until(`/c4ix@c4ix:\\/\\$ \\s*$/.test(document.getElementById('terminal').textContent)`, 120000),
    (await text('terminal')).slice(-400));
  const script = join(TREE, outdir, 'ws.gdb');
  writeFileSync(script, 'info tasks\nbreak ls.c:main\ncontinue\nbt\ninfo threads\ndelete\n');
  const c = spawn(process.execPath, [join(TREE, 'tools/c4dbg.mjs'), '--port', String(wsPort), '--image', 'src/c4bb/images/c4ix32.c4r', '-x', script, '--batch'],
    { cwd: TREE, stdio: ['ignore', 'pipe', 'pipe'] });
  let cout = '';
  c.stdout.on('data', d => { cout += d; });
  c.stderr.on('data', d => { cout += d; });
  const cdone = new Promise(r => c.on('exit', code => r(code)));
  for (let i = 0; i < 120 && !/Breakpoint 1 \(ls\.c:main\) pending/.test(cout); i++) await sleep(250);
  ok('c4dbg attaches through the page\'s server: C4IX known, a breakpoint waiting for ls', /c4dbg: C4IX, \d+ tasks/.test(cout) && /Breakpoint 1 \(ls\.c:main\) pending/.test(cout), cout);
  ok('... the bar says a client is attached', await until(`!!window.c4dbgWs && window.c4dbgWs.client`, 10000));
  await tab.eval(`window.c4m.write('ls /\\n')`);
  const code = await Promise.race([cdone, sleep(60000).then(() => { c.kill(); return 'killed'; })]);
  ok("ls run in the page: c4dbg stops in ls's main, in its task, its backtrace",
    code === 0 && /Breakpoint 1, main \(\) at src\/c4ix\/user\/ls\.c:\d+ \[task \d+ ls\]/.test(cout) && /\(c4dbg\) bt\n#0  main \(0x2, /.test(cout), cout);
  ok('c4dbg gone (detached): ls finishes in the page, the machine running',
    await until(`/ls \\/\\n(?:[^\\n]*\\n)*bin\\/\\n(?:[^\\n]*\\n)*c4ix@c4ix:\\/\\$ $/.test(document.getElementById('terminal').textContent) && !window.c4dbgWs.client`, 30000),
    (await text('terminal')).slice(-400));
} catch (e) {
  ok(`the run (${e.message})`, false);
} finally {
  await tab.close();
  b.disconnect();
  if (server) server.close();
}
console.log(fail ? 'test-dbg-page: FAILED' : 'test-dbg-page: all OK');
process.exit(fail);
