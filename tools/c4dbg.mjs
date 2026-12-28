#!/usr/bin/env node
// c4dbg.mjs - the debugger's command line (plan-debugger.md
// D1): gdb's commands, for a machine that libjs (cli.js --debug) or c4pc
// (c4pc-host --debug PORT, c4pc.elf --debug com2) runs.
//
//   node tools/c4dbg.mjs [--port N] [--host H] [--image FILE] [--dir DIR]... [-x FILE] [--batch]
//
//   --port N, --host H   where the machine's debugger listens (127.0.0.1)
//   --image FILE  the program's image, with its source map (-g); without
//                 it, the one the machine booted, by the path it was given
//   --dir DIR     where to look for sources besides the current folder
//                 (more than one may be given)
//   --sysroot DIR where C4IX's programs are on the host (the folder its
//                 disk is made from: c4ix-NAME.c4r is /bin/NAME); the
//                 default, the image's folder's disk/
//   -x FILE       run FILE's commands first, each echoed after the prompt
//   --batch       then quit, rather than read more from stdin
//
// Commands (gdb's names): break/b, tbreak, delete, continue/c, step/s,
// next/n, stepi/si, nexti/ni, finish, backtrace/bt, info registers|
// breakpoints|threads|tasks|line, x/Nx|d|b|s, print/p [/x], set $reg = v,
// list, disassemble, thread N, quit. Ctrl-C stops a running machine.
// Under C4IX (the kernel has c4ix_dbg): break LOC [task N], a breakpoint
// in a program not yet running waits for it, and bt goes through traps.

import { createConnection } from 'node:net';
import { readFileSync, existsSync } from 'node:fs';
import { join, isAbsolute, dirname, basename } from 'node:path';
import { createInterface } from 'node:readline';
import { Wire, Target, Program, Session } from '../libjs/dbg-client.mjs';
import { C4ix, sysrootImages } from '../libjs/dbg-c4ix.mjs';

const o = { host: '127.0.0.1', port: 0, dirs: [], script: null, batch: false, image: null, sysroot: null };
const argv = process.argv.slice(2);
for (let i = 0; i < argv.length; i++) {
  const a = argv[i];
  if (a === '--port') o.port = Number(argv[++i]);
  else if (a === '--host') o.host = argv[++i];
  else if (a === '--image') o.image = argv[++i];
  else if (a === '--dir') o.dirs.push(argv[++i]);
  else if (a === '--sysroot') o.sysroot = argv[++i];
  else if (a === '-x') o.script = argv[++i];
  else if (a === '--batch') o.batch = true;
  else { console.error(`c4dbg: unknown option ${a}`); process.exit(2); }
}
if (!o.port) { console.error('c4dbg: --port N: where the machine\'s debugger listens'); process.exit(2); }

const sock = createConnection({ host: o.host, port: o.port });
sock.setNoDelay(true);
await new Promise((res, rej) => { sock.once('connect', res); sock.once('error', rej); });
const wire = new Wire(s => sock.write(Buffer.from(s, 'latin1')));
sock.on('data', d => wire.feed(d.toString('latin1')));
let closed = false;
sock.on('close', () => { closed = true; wire.close(); });

const target = await new Target(wire).init();
const imgPath = o.image || (target.image && target.image.path);
if (!imgPath || !existsSync(imgPath)) { console.error(`c4dbg: no image to read symbols from (${imgPath || 'none given'}): --image FILE`); process.exit(2); }
const prog = new Program(new Uint8Array(readFileSync(imgPath)), target.image ? target.image.code : 0, target.image ? target.image.data : 0, imgPath);
const source = path => {
  for (const d of ['', ...o.dirs]) {
    const p = d && !isAbsolute(path) ? join(d, path) : path;
    if (existsSync(p)) return readFileSync(p, 'latin1');
  }
  return null;
};
const session = new Session(target, prog, { print: s => console.log(s), source });
console.log(`c4dbg: ${target.info.engine}, ${target.info.cpus} CPU${target.info.cpus > 1 ? 's' : ''}, ${imgPath} (${prog.img.model})` +
  (prog.map ? `: ${prog.map.rows.length} rows over ${prog.files.length} files` : ': no source map (compile it -g)'));
const os = await C4ix.detect(target, prog, sysrootImages(o.sysroot || join(dirname(imgPath), 'disk'), { existsSync, readFileSync, join, basename }));
if (os) {
  await session.setOs(os);
  console.log(`c4dbg: C4IX, ${(await os.tasks()).length} tasks; programs from ${o.sysroot || join(dirname(imgPath), 'disk')}`);
}

// leaving: the breakpoints off and the machine going on (D, gdb's detach),
// unless it ended. On a socket the server sees the client go and does the
// same; on a serial line (c4pc.elf's COM2) nothing would tell it
async function leave() {
  if (!closed && !(target.lastStop && target.lastStop.exited))
    await Promise.race([wire.request('D'), new Promise(r => setTimeout(r, 2000))]);
  sock.end();
  process.exit(0);
}

let busy = false;
process.on('SIGINT', () => { if (busy && !closed) wire.interrupt(); else process.exit(130); });

async function run(line) {
  busy = true;
  try { return await session.exec(line); }
  catch (e) { console.log(`Error: ${e.message}`); return true; }
  finally { busy = false; }
}

if (o.script) {
  for (const line of readFileSync(o.script, 'utf8').split('\n')) {
    if (!line.trim() || line.trim().startsWith('#')) continue;
    console.log(`(c4dbg) ${line.trim()}`);
    if (!await run(line)) await leave();
  }
  if (o.batch) await leave();
}
const rl = createInterface({ input: process.stdin, output: process.stdout, prompt: '(c4dbg) ', terminal: !!process.stdin.isTTY });
rl.prompt();
for await (const line of rl) {
  if (!process.stdin.isTTY) console.log(`(c4dbg) ${line}`);
  if (!await run(line)) break;
  rl.prompt();
}
await leave();
