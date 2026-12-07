// test-or1k.mjs - Linux on OpenRISC 1000 (jor1k, libjs/or1k) under node,
// for the gate: jor1k's worker on a worker_threads thread (or1k/node-worker.cjs),
// driven as the page's or1k.js drives it. It boots to a shell with the
// page's /etc/emulator_info, runs commands, draws on its framebuffer, takes
// a file (MergeFile) and hands /home/user back as a tar, and holds still
// while paused. V8 must accept the asm.js core (c4's fix in or1k/jor1k).
//
//   node libjs/tests/test-or1k.mjs
//
// The sysroot (not in git) is libjs/or1k/sysroot, or $OR1K_SYSROOT; with
// neither the test says so and is skipped (libjs/or1k/README.md).

import { Worker } from 'node:worker_threads';
import { existsSync } from 'node:fs';
import { pathToFileURL } from 'node:url';

const here = new URL('.', import.meta.url);
const dir = process.env.OR1K_SYSROOT || new URL('../or1k/sysroot', here).pathname;
if (!existsSync(`${dir}/or1k/vmlinux.bin.bz2`)) {
  console.log(`test-or1k: no sysroot at ${dir} (ln -s ~/git/jorconsole/jor1k-sysroot libjs/or1k/sysroot, or OR1K_SYSROOT): skipped`);
  process.exit(0);
}
const root = pathToFileURL(dir).href.replace(/\/?$/, '/');
let fail = 0;
const ok = (what, cond, more = '') => {
  console.log(`test-or1k: ${what} ${cond ? 'OK' : 'FAILED'}${!cond && more ? '\n  ' + String(more).slice(-800) : ''}`);
  if (!cond) fail = 1;
};
const sleep = ms => new Promise(r => setTimeout(r, ms));
const enc = new TextEncoder();

const w = new Worker(new URL('../or1k/node-worker.cjs', here), { stderr: true });
let err = '';
w.stderr.on('data', d => { err += d; });
const send = (command, data) => w.postMessage({ command, data });
let out = '', paused = false, pending = false, fb = null, tar = null, ips = 0;
const ext = root + 'fs.json';
w.on('message', ({ command, data }) => {
  switch (command) {
    case 'WorkerReady':
      send('Init', { memorysize: 64, arch: 'or1k', cpu: 'asm', ncores: 1 });
      send('Reset');
      send('LoadFilesystem', { sysroot: root, basefsURL: root + 'or1k/basefs.json', extendedfsURL: ext, earlyload: [], lazyloadimages: [] });
      break;
    case 'fsjson':
      if (data === ext) {
        send('MergeFile', { name: 'etc/emulator_info', data: enc.encode('network:0\ncolumns:80\nrows:24\n') });
        send('LoadAndStart', root + 'or1k/vmlinux.bin.bz2');
      }
      break;
    case 'execute': if (paused) pending = true; else send('execute', 0); break;
    case 'tty0': out += String.fromCharCode(...data); break;
    case 'GetFB': fb = data; break;
    case 'GetIPS': ips += data; break;
    case 'tar': tar = new Uint8Array(data); break;
  }
});
const until = async (f, ms) => { for (const t = Date.now(); Date.now() - t < ms; await sleep(100)) if (f()) return true; return f(); };
const run = async (line, re, ms = 30000) => { out = ''; send('tty0', [...enc.encode(line + '\n')]); await until(() => re.test(out), ms); return out.replace(/\r/g, ''); };

try {
  const t0 = Date.now();
  await until(() => /Linux version[\s\S]*\$ $/.test(out), 120000);
  const boot = out.replace(/\r/g, '');
  ok(`it boots to a shell (${((Date.now() - t0) / 1000).toFixed(1)} s)`, /Linux version 4\.1\.0/.test(boot) && /\$ $/.test(boot), boot);
  ok("init read the page's /etc/emulator_info: 80x24, no network", /Setting terminal to 80 x 24/.test(boot) && /Skipping network/.test(boot), boot);
  let t = await run('uname -m; echo sum-$((6*7))', /sum-42\r?\n[\s\S]*\$ $/);
  ok('uname -m says openrisc; the shell does sums', /openrisc/.test(t) && /sum-42/.test(t), t);
  send('GetIPS', 0);
  await until(() => ips > 0, 3000);
  ok(`it counts its instructions (${ips})`, ips > 0);
  t = await run('head -c 200000 /dev/urandom > /dev/fb0; echo fb-done', /fb-done\r?\n[\s\S]*\$ $/);
  send('GetFB', 0);
  await until(() => fb, 5000);
  const lit = fb ? Array.prototype.filter.call(fb, x => x !== 0).length : 0;
  ok(`the framebuffer's pixels reach the page (${lit} words lit of ${fb ? fb.length : 0})`, fb && fb.length === 640 * 400 / 2 && lit > 1000, t);
  send('MergeFile', { name: 'home/user/hello.txt', data: enc.encode('hello from the host\n') });
  t = await run('cat ~/hello.txt', /\$ $/);
  ok('a file merged into /home/user (an upload)', /hello from the host/.test(t), t);
  send('tar', 'home/user');
  await until(() => tar, 10000);
  const tt = tar ? new TextDecoder('latin1').decode(tar) : '';
  ok('/home/user comes back as a tar (Download home)', /hello\.txt/.test(tt) && /hello from the host/.test(tt), tar ? tar.length : 'none');
  paused = true;
  send('Pause');
  out = '';
  send('tty0', [...enc.encode('echo after-pause\n')]);
  await sleep(2000);
  ok('paused, it runs nothing (not even the echo)', !/after-pause/.test(out), out);
  paused = false;
  send('Resume');
  if (pending) { pending = false; send('execute', 0); }
  await until(() => /^after-pause/m.test(out), 10000);
  ok('resumed, it runs again', /^after-pause/m.test(out), out);
  ok('V8 took the asm.js core (no "Invalid asm.js")', !/Invalid asm\.js/.test(err), err);
} catch (e) {
  ok(`the test ran (${e.message})`, false);
} finally {
  await w.terminate();
}
console.log(fail ? 'test-or1k: FAILED' : 'test-or1k: all passed');
process.exit(fail);
