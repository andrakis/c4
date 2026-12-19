#!/usr/bin/env node
// dbg-lockstep.mjs - libjs and c4pc, an instruction at a time, side by
// side, through their debuggers (~/gate/plans/plan-debugger.md D2): every
// register after every instruction must be the same on both, or it says
// where they parted. src/c4bb/tools/lockstep.js does this for c4bb's two
// engines; this is the same idea for libjs's and c4pc's.
//
//   node tools/dbg-lockstep.mjs [-n STEPS] [--host-runner PATH] -- MACHINE-ARGS...
//
// MACHINE-ARGS are what both take (cli.js's flags, which c4pc-host shares):
//   node tools/dbg-lockstep.mjs -n 200000 -- -m 64 -hz 100 -d src/c4bb/images/disk src/c4bb/images/c4ix32.c4r
// Exit 0 when the two agree for all STEPS (or both end alike), 1 when not.

import { spawn } from 'node:child_process';
import { createConnection } from 'node:net';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { Wire, Target } from '../libjs/dbg-client.mjs';

const TREE = fileURLToPath(new URL('..', import.meta.url));
let steps = 100000, host = join(TREE, 'c4pc-host');
const argv = process.argv.slice(2);
const dd = argv.indexOf('--');
if (dd < 0) { console.error('usage: dbg-lockstep.mjs [-n STEPS] [--host-runner PATH] -- MACHINE-ARGS...'); process.exit(2); }
for (let i = 0; i < dd; i++) {
  if (argv[i] === '-n') steps = Number(argv[++i]);
  else if (argv[i] === '--host-runner') host = argv[++i];
}
const margs = argv.slice(dd + 1);
const env = { ...process.env, C4_SLOT_HELD: process.env.C4_SLOT_HELD || String(process.pid) };

function start(cmd, args) {
  return new Promise((res, rej) => {
    const child = spawn(cmd, [...args, '--debug', '0', '--debug-wait', ...margs], { cwd: TREE, env, stdio: ['ignore', 'ignore', 'pipe'] });
    let err = '';
    child.stderr.on('data', async d => {
      err += d;
      const p = /debugger on 127\.0\.0\.1:(\d+)/.exec(err);
      if (!p || child.port) return;
      child.port = +p[1];
      const sock = createConnection({ host: '127.0.0.1', port: child.port });
      await new Promise(r => sock.once('connect', r));
      sock.setNoDelay(true);
      const wire = new Wire(s => sock.write(Buffer.from(s, 'latin1')));
      sock.on('data', x => wire.feed(x.toString('latin1')));
      const t = await new Target(wire).init();
      res({ child, sock, t });
    });
    child.on('error', rej);
    setTimeout(() => { if (!child.port) rej(new Error(`${cmd}: no debugger port\n${err}`)); }, 30000);
  });
}

const A = await start(process.execPath, [join(TREE, 'libjs/cli.js')]);
const B = await start(host, []);
const NAMES = ['pc', 'sp', 'bp', 'a', 'mode', 'cycle'];
const show = r => NAMES.map(n => `${n} ${n === 'cycle' ? r[n] : '0x' + (r[n] >>> 0).toString(16)}`).join(', ');
let n = 0, bad = null, ended = null;
const t0 = Date.now();
let prev = null;
for (; n < steps; n++) {
  const [ra, rb] = await Promise.all([A.t.regs(), B.t.regs()]);
  if (NAMES.some(k => ra[k] !== rb[k])) { bad = { ra, rb }; break; }
  prev = ra;
  const [sa, sb] = await Promise.all([A.t.stepi(), B.t.stepi()]);
  if (sa.exited || sb.exited) { ended = { sa, sb }; break; }
}
const ms = Date.now() - t0;
let rc = 0;
if (bad) {
  console.log(`dbg-lockstep: the engines part after ${n} instructions:\n  libjs  ${show(bad.ra)}\n  c4pc   ${show(bad.rb)}` +
    (prev ? `\n  both were at ${show(prev)}` : ''));
  rc = 1;
} else if (ended && !(ended.sa.exited && ended.sb.exited && ended.sa.status === ended.sb.status)) {
  console.log(`dbg-lockstep: after ${n} instructions one ended and the other did not: ${JSON.stringify(ended)}`);
  rc = 1;
} else console.log(`dbg-lockstep: libjs and c4pc agree on every register for ${n} instructions${ended ? ', to the end' : ''} (${(ms / 1000).toFixed(1)} s)`);
for (const x of [A, B]) { x.sock.destroy(); x.child.kill('SIGKILL'); }
process.exit(rc);
