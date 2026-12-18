#!/usr/bin/env node
// c4dbg.mjs - the debugger's command line (~/gate/plans/plan-debugger.md
// D1): gdb's commands, for a machine that libjs (cli.js --debug) or c4pc
// (c4pc-host --debug, c4pc.elf debug=com2) runs.
//
//   node tools/c4dbg.mjs [--port N] [--host H] [--image FILE] [--dir DIR]... [-x FILE] [--batch]
//
//   --port N, --host H   where the machine's debugger listens (127.0.0.1)
//   --image FILE  the program's image, with its source map (-g); without
//                 it, the one the machine booted, by the path it was given
//   --dir DIR     where to look for sources besides the current folder
//                 (more than one may be given)
//   -x FILE       run FILE's commands first, each echoed after the prompt
//   --batch       then quit, rather than read more from stdin
//
// Commands (gdb's names): break/b, tbreak, delete, continue/c, step/s,
// next/n, stepi/si, nexti/ni, finish, backtrace/bt, info registers|
// breakpoints|threads|line, x/Nx|d|b|s, print/p [/x], set $reg = v,
// list, disassemble, thread N, quit. Ctrl-C stops a running machine.

import { createConnection } from 'node:net';
import { readFileSync, existsSync } from 'node:fs';
import { join, isAbsolute } from 'node:path';
import { createInterface } from 'node:readline';
import { Wire, Target, Program, Session } from '../libjs/dbg-client.mjs';

const o = { host: '127.0.0.1', port: 0, dirs: [], script: null, batch: false, image: null };
const argv = process.argv.slice(2);
for (let i = 0; i < argv.length; i++) {
  const a = argv[i];
  if (a === '--port') o.port = Number(argv[++i]);
  else if (a === '--host') o.host = argv[++i];
  else if (a === '--image') o.image = argv[++i];
  else if (a === '--dir') o.dirs.push(argv[++i]);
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
sock.on('close', () => { closed = true; for (const w of wire.waiting.splice(0)) w('W00'); });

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
console.log(`c4dbg: ${target.info.engine}, ${target.info.cpus} CPU${target.info.cpus > 1 ? 's' : ''}, ${imgPath}` +
  (prog.map ? `: ${prog.map.rows.length} rows over ${prog.files.length} files` : ': no source map (compile it -g)'));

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
    if (!await run(line)) { sock.end(); process.exit(0); }
  }
  if (o.batch) { sock.end(); process.exit(0); }
}
const rl = createInterface({ input: process.stdin, output: process.stdout, prompt: '(c4dbg) ', terminal: !!process.stdin.isTTY });
rl.prompt();
for await (const line of rl) {
  if (!process.stdin.isTTY) console.log(`(c4dbg) ${line}`);
  if (!await run(line)) break;
  rl.prompt();
}
sock.end();
process.exit(0);
