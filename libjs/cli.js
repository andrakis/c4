#!/usr/bin/env node
// cli.js - run a .c4r on the libjs c4m from the command line.
//
//   node libjs/cli.js [-m MB] [-c cycles] [-s] [-d dir] [-w dir] [-i]
//                     [-hz MHz] [--fast] [--mbox BYTES] [--wav FILE] [--midi FILE] [--sf2 FILE]
//                     program.c4r [args...]
//
//   -m MB        arena size in megabytes (default 32)
//   -c cycles    cycle budget (default unlimited); running out is status 9
//   -s           print machine stats to stderr on exit
//   -d dir       a read-only drive: every file under dir, by relative path
//   -w dir       a writable drive: files the guest writes land in dir
//   -i           interactive: stdin streams to the keyboard as it arrives
//   -hz MHz      how fast the machine claims to be (default 20)
//   --fast       interactive runs (and piped ones waiting on the writer)
//                go as fast as the host can instead of pacing to the
//                machine's own clock
//   --mbox N     fit a mailbox of N bytes (c4bb's MBOX_* registers)
//   --cpus N     N processors (smp.js, c4mp's instruction set), simulated:
//                each runs -q instructions in turn (default 1000)
//   -q N         instructions a CPU runs before the next one's turn
//   --parallel   ... each CPU on a thread of its own (par.js), for real
//   --mmu        fit an MMU (docs/c4ix-mmu.md): C4IX turns it on, and
//                then user tasks run in address spaces of their own, so a
//                wild write is caught where it happens; nothing else uses
//                it. Off by default, for its cost (docs/c4ix-mmu.md 12);
//                the tests fit one. (--no-mmu: the default)
//   --wav FILE   fit a sound card (snd-device.js) and write what it played,
//                on the machine's own clock, to FILE: 44.1 kHz 16-bit stereo.
//                The same session makes the same file. Without it there is
//                no sound card, and programs run silent
//   --midi FILE  the sound card has a General MIDI synth on its MIDI port
//                (CAPS bit 5), so a game plays its music there, and every
//                message is written to FILE as it is stamped, a line each:
//                microseconds, then the bytes in hex
//   --sf2 FILE   ... and --wav plays them with this SoundFont (snd-gm.js)
//   --disk FILE  a disk image as a block device (blk.js), read and written
//                in place: C4IX's own filesystem's (docs/c4ix-ext2.md)
//   --no-accel   no accelerators (accel.js): a game draws with its own
//                loops, as on any other machine
//   --debug PORT the debugger (dbg.js) listens on 127.0.0.1:PORT, 0 for
//                any free port; it says which on stderr. tools/c4dbg.mjs
//                attaches (~/gate/plans/plan-debugger.md)
//   --debug-wait ... and the machine waits, before its first instruction,
//                for the debugger to say go
//   --no-osaccel ... nor C4IX's own (src/c4ix/accel.mjs): its gunzip, tar and
//                boot unpack the root archive in its own C
//   --net udp:LPORT:[HOST:]PPORT
//                fit a network card (net.js) on a cable that is a UDP socket:
//                each frame a datagram from LPORT to HOST:PPORT (127.0.0.1 if
//                no HOST), what comes to LPORT a frame in -- c4pc-host's
//                --net, so the two (or two cli.js) are machines on one cable.
//                The machine is paced to the real clock then, as -i is
//   --net relay:URL
//                ... on a relay (ws:// or wss://), jor1k's network: a
//                WebSocket to a websockproxy, its frames a message each; the
//                card has a random MAC of its own and leases its address
//                by DHCP (net.js relayCard). Paced too
//   --net-id N   its id there: MAC 52:54:00:c4:00:N, address 10.4.0.N+1 (1)
//   --hv         the machine is the hypervisor's control, VM 0 (hv.js,
//                docs/c4pc-hypervisor.md): C4IX's vm makes and starts
//                guests, each on a thread of its own (hvguest.mjs), their
//                systems the host's (--hv-images); paced to the real clock
//   --hv-mem MB  the machines' memory at most, VM 0's too (3072)
//   --hv-disk DIR  the PC disk (pcdisk.js), its store in DIR: VM 0's hd0,
//                where /vm goes (vm pcdisk); --hv-disk-mb its size (2048),
//                --hv-cap the most a guest's image may be (512 MB)
//   --hv-images DIR  the systems' images: c4ix32.c4r, c4ke32.c4r and the
//                disk/ C4IX boots from (src/c4bb/images); C4DOS's are
//                libjs/images/dos
//
// The flags are c4bb's (src/c4bb/sim/cli.js), so a test can swap one
// runner for the other. Stdin that is no terminal, without -i, goes to the
// keyboard as it is: a file whole before the boot, a pipe's bytes as they
// come (what is there already before the boot), and its end is the
// keyboard's end-of-file. While the machine waits on a pipe's writer (it
// is still there, and nothing it sent is left) it is paced to the real
// clock, as -i's is (--fast not); else it runs as fast as it can. That is
// how scripted OS sessions run, as c4pc-host's do:
//   printf 'ps\nexit\n' | node libjs/cli.js -d src/c4bb/images/disk src/c4bb/images/c4ix32.c4r

import { readFileSync, readdirSync, statSync, writeFileSync, mkdirSync, existsSync, rmSync,
  openSync, readSync, writeSync, fstatSync, fsyncSync } from 'node:fs';
import { join, dirname } from 'node:path';
import { spawn } from 'node:child_process';
import { constants } from 'node:os';
import { createMachine, boot } from './boot.js';
import { loadAccel, accelManifest } from './accel.js';
import { Worker } from 'node:worker_threads';
import { STOP } from './c4m.js';
import { requireSlot } from './hostlock.mjs';
import { SoundDevice, EVT } from './snd-device.js';
import { renderWav } from './snd-mix.js';
import { NetCard, ChannelPort, relayCard, hvCard } from './net.js';
import { createSocket } from 'node:dgram';

function usage() {
  console.error('usage: cli.js [-m MB] [-c cycles] [-s] [-d dir] [-w dir] [-i] [-hz MHz] [--fast] [--mbox BYTES] [--wav FILE] [--midi FILE] [--sf2 FILE] program.c4r [args...]');
  process.exit(1);
}

function parseArgs(argv) {
  const o = { arenaMb: 32, maxCycles: Infinity, stats: false, drives: [], mmu: false,
              interactive: false, mhz: 20, unpaced: false, mbox: 0 };
  let i = 0;
  while (i < argv.length && argv[i].startsWith('-')) {
    const f = argv[i];
    if (f === '-m') o.arenaMb = parseInt(argv[++i], 10);
    else if (f === '-c') o.maxCycles = parseInt(argv[++i], 10);
    else if (f === '-s') o.stats = true;
    else if (f === '-d') o.drives.push({ dir: argv[++i], writable: false });
    else if (f === '-w') o.drives.push({ dir: argv[++i], writable: true });
    else if (f === '-i') o.interactive = true;
    else if (f === '-hz') o.mhz = parseFloat(argv[++i]);
    else if (f === '--fast') o.unpaced = true;
    else if (f === '--no-fpu') o.fpu = false;
    else if (f === '--no-accel') o.accel = false;
    else if (f === '--no-osaccel') o.osAccel = false;
    else if (f === '--mbox') o.mbox = parseInt(argv[++i], 10);
    else if (f === '--wav') o.wav = argv[++i];
    else if (f === '--disk') (o.disks = o.disks || []).push(argv[++i]);
    else if (f === '--net') o.net = argv[++i];
    else if (f === '--net-id') o.netId = parseInt(argv[++i], 10);
    else if (f === '--midi') o.midi = argv[++i];
    else if (f === '--sf2') o.sf2 = argv[++i];
    else if (f === '--cpus') o.cpus = parseInt(argv[++i], 10);
    else if (f === '-q') o.quantum = parseInt(argv[++i], 10);
    else if (f === '--parallel') o.parallel = true;
    else if (f === '--mmu') o.mmu = true;
    else if (f === '--hv') o.hv = true;
    else if (f === '--hv-mem') o.hvMem = parseInt(argv[++i], 10);
    else if (f === '--hv-images') o.hvImages = argv[++i];
    else if (f === '--hv-disk') o.hvDisk = argv[++i];
    else if (f === '--hv-disk-mb') o.hvDiskMb = parseInt(argv[++i], 10);
    else if (f === '--hv-cap') o.hvCap = parseInt(argv[++i], 10);
    else if (f === '--hv-relay') o.hvRelay = argv[++i];
    else if (f === '--no-mmu') o.mmu = false;
    else if (f === '--debug') o.debug = parseInt(argv[++i], 10);
    else if (f === '--debug-wait') o.debugWait = true;
    else if (f === '--') { i++; break; }
    else { console.error(`libjs: unknown option ${f}`); usage(); }
    i++;
  }
  if (i >= argv.length) usage();
  o.progPath = argv[i];
  o.progArgs = argv.slice(i);            // argv[0] = the image path, like c4l
  return o;
}

// Every file under dir, keyed by its '/'-joined relative path: some
// guests open nested paths verbatim (c4bb's cli.js does the same).
function loadDisk(dir, rel = '') {
  const files = new Map();
  if (!dir) return files;
  const base = rel ? join(dir, rel) : dir;
  if (!existsSync(base)) return files;
  for (const name of readdirSync(base)) {
    const p = join(base, name);
    const key = rel ? `${rel}/${name}` : name;
    if (statSync(p).isDirectory()) for (const [k, v] of loadDisk(dir, key)) files.set(k, v);
    else files.set(key, new Uint8Array(readFileSync(p)));
  }
  return files;
}


// --disk FILE: a disk image file, read and written in place (blk.js)
function fileDisk(path) {
  let fd, flags = 0;
  try { fd = openSync(path, 'r+'); } catch { fd = openSync(path, 'r'); flags = 1; }
  const sectors = Math.floor(fstatSync(fd).size / 512);
  return {
    sectors, flags, path,
    read(lba, n) {
      const b = new Uint8Array(n * 512);
      readSync(fd, b, 0, b.length, lba * 512);
      return b;
    },
    write(lba, bytes) { writeSync(fd, bytes, 0, bytes.length, lba * 512); },
    flush() { fsyncSync(fd); },
  };
}

// --hv: VM 0's window (hv.js), and the host it asks to make and end the
// guests: a worker_thread each (hvguest.mjs). The systems (HOSTSYS) are
// the build's images, as the page's are its own
async function hvControl(o) {
  const { HvControl, slotViews, W } = await import('./hv.js');
  const root = join(dirname(new URL(import.meta.url).pathname), '..');
  const img = o.hvImages || join(root, 'src/c4bb/images');
  const dos = join(root, 'libjs/images/dos');
  const systems = {
    c4ix: { image: join(img, 'c4ix32.c4r'), disk: join(img, 'disk') },
    c4ke: { image: join(img, 'c4ke32.c4r'), disk: join(img, 'disk') },
    c4dos: { image: join(dos, 'c4dos32.c4r'), disk: dos },
  };
  const guests = new Map();
  const { cpus } = await import('node:os');
  const host = {
    systems,
    hostInfo: () => [`processor ${cpus()[0] ? cpus()[0].model : 'node'}`, `processors ${Math.max(4, cpus().length)} (VM 0 on ${o.cpus || 1}, a thread each guest's CPU)`,
      'host node (libjs cli.js --hv)', 'images host', `memory ${o.hvMem || 3072} MB`],
    post(m) {
      const w = guests.get(m.id);
      switch (m.op) {
        case 'start': {
          if (w) w.terminate();
          const d = { ...m };
          if (m.ksys) d.image = new Uint8Array(readFileSync(systems[m.ksys].image));
          if (m.bsys) d.sysDisk = systems[m.bsys].disk;
          const g = new Worker(new URL('./hvguest.mjs', import.meta.url), { workerData: d });
          g.on('error', e => {
            process.stderr.write(`c4pc: hv: vm${m.id}: ${e.message}\n`);
            const s = slotViews(m.sab, m.id);
            if (Atomics.load(s.w, W.RUNID) === m.runId) { Atomics.store(s.w, W.STATUS, -1); Atomics.store(s.w, W.HALTED, 1); }
          });
          g.unref();
          guests.set(m.id, g);
          break;
        }
        case 'kill': if (w) { w.terminate(); guests.delete(m.id); } break;
        case 'attach': break;
        default: if (w) w.postMessage(m);
      }
    },
    end() { for (const g of guests.values()) g.terminate(); guests.clear(); if (diskThread) diskThread.terminate(); },
  };
  // --hv-disk DIR: the PC disk (pcdisk.js), its server a thread of its own;
  // VM 0's hd0 (hvc.pcdisk, for main's createMachine)
  let diskThread = null, disk = null;
  if (o.hvDisk) {
    const { makeDiskSab } = await import('./pcdisk.js');
    const { pcDisk } = await import('./hv.js');
    const sab = makeDiskSab();
    diskThread = new Worker(new URL('./diskworker.js', import.meta.url), { workerData: { sab, dir: o.hvDisk, mb: o.hvDiskMb || 2048 } });
    const r = await new Promise(res => { diskThread.once('message', res); diskThread.once('error', e => res({ type: 'error', message: e.message })); });
    if (r.type !== 'ready') { console.error(`cli.js: --hv-disk ${o.hvDisk}: ${r.message}`); process.exit(1); }
    diskThread.unref();
    disk = { sab, sectors: r.sectors, client: pcDisk({ sab, sectors: r.sectors }) };
  }
  const hvc = new HvControl(host, { mhz: o.mhz, mmu: o.mmu, memMb: o.hvMem || 3072, vm0Mb: o.arenaMb,
    capMb: o.hvCap || 512, disk, onLog: s => process.stderr.write(s) });
  hvc.pcdisk = disk ? disk.client : null;
  // the machines' switch and its router (hvnet.js): VM 0 at 10.4.0.1 on it,
  // the router's way out a relay (--hv-relay URL) or none
  const { HvNet, newChannel } = await import('./hvnet.js');
  const channel = newChannel();
  hvc.net = new HvNet(channel, o.hvRelay || '', s => process.stderr.write(s.endsWith('\n') ? s : s + '\n'));
  // VM 0's card on nat, moved where vm net says (net.js hvCard)
  hvc.vm0Card = hvCard({ channel, id: 0, name: 'control', hv: true, ...hvc.net.cardFor(0, 'control') });
  hvc.opts.onGuestLine = (id, name, line) => process.stderr.write(`vm${id} ${name}: ${line}\n`);
  setInterval(() => hvc.pump(), 250).unref();
  return hvc;
}

// --debug: the debugger's server on a TCP port, one client at a time.
// The host loop (main) asks it whether the machine may run.
async function debugServer(machine, o, booted) {
  const { Debug } = await import('./dbg.js');
  const { DbgServer } = await import('./dbg-server.js');
  const net = await import('node:net');
  const dbg = new Debug().attach(machine);
  let sock = null;
  const srv = new DbgServer(dbg, s => { if (sock) sock.write(Buffer.from(s, 'latin1')); },
    { wait: !!o.debugWait, image: { path: o.progPath, code: booted.img.codeBase, data: booted.img.dataBase } });
  const listener = net.createServer(c => {
    if (sock) { c.end(); return; }
    sock = c;
    c.setNoDelay(true);
    srv.framer.acks = true;
    c.on('data', d => srv.feed(d.toString('latin1')));
    c.on('error', () => {});
    c.on('close', () => {
      sock = null;
      // the client gone: its breakpoints, watchpoints and catches go, and
      // the machine runs on
      dbg.clearAll();
      if (!srv.running && !srv.ended) srv.resumeAll();
    });
  });
  await new Promise(res => listener.listen(o.debug, '127.0.0.1', res));
  console.error(`libjs: debugger on 127.0.0.1:${listener.address().port}`);
  srv.end = status => {
    srv.exited(status);
    listener.close();
    return sock ? new Promise(res => sock.end(res)) : Promise.resolve();
  };
  return srv;
}

async function main(argv) {
  const o = parseArgs(argv);
  const image = new Uint8Array(readFileSync(o.progPath));

  const out = [];
  const flush = () => { if (out.length) { process.stdout.write(Buffer.from(out)); out.length = 0; } };
  for (const d of o.drives) if (d.writable) mkdirSync(d.dir, { recursive: true });
  const drives = (o.drives.length ? o.drives : [{ dir: null, writable: false }]).map(d => ({
    files: loadDisk(d.dir),
    writable: d.writable,
    sink: d.writable ? (name, bytes) => {
      const full = join(d.dir, name);
      mkdirSync(dirname(full), { recursive: true });
      writeFileSync(full, bytes);
    } : null,
    remove: d.writable ? name => rmSync(join(d.dir, name), { force: true }) : null,
  }));

  const snd = o.wav || o.midi || o.sf2 ? new SoundDevice({ midi: !!(o.midi || o.sf2) }) : null;
  // --net udp:LPORT:[HOST:]PPORT: the card, its port a UDP socket; --net
  // relay:URL: a relay's (what it and the lease do said on stderr)
  let net = null, udp = null;
  if (o.net && o.net.startsWith('relay:')) {
    const url = o.net.slice(6);
    if (!/^wss?:\/\//.test(url)) { console.error(`cli.js: --net ${o.net}: not relay:ws://... or relay:wss://...`); process.exit(1); }
    net = relayCard(url, { log: m => console.error(`libjs: ${m}`) });
    // the lease before the machine starts, as a PC's DHCP at boot: a script
    // fed on stdin runs at once, long before a relay's DHCP would answer
    // (C4IX takes a lease that comes later too, as the page's does)
    for (const t = Date.now() + 10000; !net.ip && Date.now() < t;) await new Promise(r => setTimeout(r, 20));
    if (!net.ip) console.error('libjs: net: no lease in 10 s; starting without an address');
  } else if (o.net) {
    const m = /^udp:(\d+):(?:(.+):)?(\d+)$/.exec(o.net);
    const id = o.netId === undefined ? 1 : o.netId;
    if (!m || !(id >= 1 && id <= 253)) { console.error(`cli.js: --net ${o.net}: not udp:LPORT:[HOST:]PPORT (--net-id 1 to 253)`); process.exit(1); }
    const host = m[2] || '127.0.0.1', pport = +m[3];
    udp = createSocket('udp4');
    const port = { onframe: null, send: f => udp.send(f, pport, host) };
    udp.on('message', b => { if (port.onframe) port.onframe(new Uint8Array(b)); });
    await new Promise((res, rej) => { udp.once('error', rej); udp.bind(+m[1], () => { udp.off('error', rej); res(); }); })
      .catch(e => { console.error(`cli.js: --net: UDP port ${m[1]}: ${e.message}`); process.exit(1); });
    udp.unref();
    net = new NetCard(port, id);
  }
  // --hv: VM 0 of the hypervisor (hv.js), its guests on threads (hvguest.mjs)
  const hvc = o.hv ? await hvControl(o) : null;
  if (hvc && hvc.vm0Card && !net) net = hvc.vm0Card;
  // paced to the real clock: at a terminal, on a network, the hypervisor's,
  // and while it waits on a pipe's writer (piped, below): not while what
  // the writer sent is still to be taken, or a big file through a pipe
  // went at the speed C4IX takes keys at 20 MHz (300 KB: 113 s, not 12)
  const pacedNow = () => (o.interactive || net || hvc || (piped && !machine.dev.rxFifo.length)) && !o.unpaced;
  const played = [];
  // the games' accelerators, the build's list (accel.js), before it starts
  if (o.accel !== false) await loadAccel(await accelManifest());
  const machine = createMachine({
    arenaMb: o.arenaMb, drives, mhz: o.mhz, fpu: o.fpu, accel: o.accel, osAccel: o.osAccel, snd, cpus: o.cpus, quantum: o.quantum,
    parallel: o.parallel, spawn: url => new Worker(url), mmu: o.mmu,
    disks: [...(hvc && hvc.pcdisk ? [hvc.pcdisk] : []), ...(o.disks || []).map(fileDisk)], net, hv: hvc,
    onByte: b => { out.push(b); if (hvc) hvc.conByte(b); if (out.length >= 4096 || b === 10) flush(); },
    tty: o.interactive,   // -i: a terminal someone types at, echoed below (INFO's C4I_TTY)
  });
  const dev = machine.dev;

  // Input. -i streams it, a terminal's way; otherwise stdin's bytes go to
  // the keyboard as they are, a file's up front and a pipe's as they come
  // (piped below), then end-of-file.
  let wake = null;                       // resolves a parked run loop
  let piped = false;                     // stdin a pipe, not at its end yet
  const stdinStreams = () => { try { const s = fstatSync(0); return s.isFIFO() || s.isSocket(); } catch { return false; } };
  const poke = () => { if (wake) { const w = wake; wake = null; w(); } };
  // a frame in ends a nap, as a key does
  if (net) net.onwake = poke;
  // SIGTERM: the machine's power button, SIGTERM to the program (C4IX
  // shuts down, src/c4ix/sched.c); a second, or a program that takes
  // none, ends it here
  // (a second a second later: the one a signal to the process group
  // also sends, as timeout(1)'s does, is the same)
  let termAt = 0;
  process.on('SIGTERM', () => {
    if (!machine.signalHandlers.get(15) || (termAt && Date.now() - termAt >= 1000)) { flush(); process.exit(143); }
    if (termAt) return;
    termAt = Date.now();
    machine.pendingSignal = 15;
    poke();
  });
  if (o.interactive) {
    if (process.stdin.isTTY) process.stdin.setRawMode(true);
    process.stdin.resume();
    process.stdin.on('end', () => { dev.rxEof = true; poke(); });
    process.stdin.on('data', buf => {
      for (const b of buf) {
        if (b === 3) {                                   // Ctrl-C
          if (machine.signalHandlers.get(2)) machine.pendingSignal = 2;
          else { flush(); process.exit(130); }
        } else if (b === 4) dev.rxEof = true;          // Ctrl-D
        else if (dev.rawKbd > 0) dev.rxFifo.push(b);    // a program owns the tty
        else if (b === 127 || b === 8) {                 // cooked: erase
          const n = dev.rxFifo.length;
          if (n && dev.rxFifo[n - 1] !== 10) { dev.rxFifo.pop(); process.stdout.write('\b \b'); }
        } else {
          const c = b === 13 ? 10 : b;
          dev.rxFifo.push(c);
          process.stdout.write(String.fromCharCode(c));  // local echo, as a tty does
        }
      }
      poke();
    });
  } else if (!process.stdin.isTTY && stdinStreams()) {
    // a pipe (or a socket): its bytes as the writer sends them, not all of
    // it before the boot, which a session paced by a script (sleep between
    // commands) or a writer that never ends would wait on forever.
    // Until 2026-12-19 it was read whole first; c4pc-host's way since
    // 2026-12-18 (host.c piped_in). Paused while the keyboard holds 16 MB:
    // all a writer that has finished sent is the keyboard's before the
    // boot, as it was when stdin was read whole, so a session fed by one
    // is the same each time (paused at 64 KB, a test's input past that
    // came in on the real clock's timing, between runs of 50M cycles)
    piped = true;
    process.stdin.on('data', buf => {
      for (const b of buf) dev.rxFifo.push(b);
      if (dev.rxFifo.length >= 1 << 24) process.stdin.pause();
      poke();
    });
    process.stdin.on('end', () => { piped = false; dev.rxEof = true; poke(); });
    process.stdin.on('error', () => { piped = false; dev.rxEof = true; poke(); });
    process.stdin.resume();
    // what the writer has sent already is the keyboard's at the boot, as a
    // file's would be: turns of the event loop until one brings nothing,
    // 25 ms at least (the stream's first read may come a turn or two late;
    // with 1 ms, `printf ... |` lost the race and the session differed)
    for (let n = -1, t = Date.now(); piped && dev.rxFifo.length < 1 << 24 && (n !== dev.rxFifo.length || Date.now() - t < 25);) {
      n = dev.rxFifo.length;
      await new Promise(res => setTimeout(res, 2));
    }
  } else if (!process.stdin.isTTY) {
    try { for (const b of readFileSync(0)) dev.rxFifo.push(b); } catch { /* no stdin */ }
    dev.rxEof = true;
  } else {
    dev.rxEof = true;
  }
  // a piped stdin's next bytes: the stream resumed once the guest has taken
  // most of what it held. While it waits on the writer the machine is paced
  // (pacedNow): on its own clock, waiting on a slow writer, its time went
  // by as fast as it ran (with 8 s between two lines its uptime went 11 s
  // on one CPU, 2750 s on four on threads)
  const pipedIn = () => {
    if (piped && process.stdin.isPaused() && dev.rxFifo.length < 1 << 22) process.stdin.resume();
  };

  const booted = boot(machine, image, o.progArgs, { mbox: o.mbox });
  const dsrv = o.debug !== undefined ? await debugServer(machine, o, booted) : null;

  const t0 = Date.now();
  const limit = o.maxCycles;
  let status, parkedMs = 0, wasPaced = false;
  // the machine's time: with several CPUs, the round robin's, not CPU 0's
  const clock = () => (machine.smp ? machine.smp.cycle : machine.cycle);
  // the parallel engine (par.js): CPU 0 answers the others between runs,
  // and waits for them, without blocking, when it is parked or halted
  const par = machine.smp && machine.smp.parallel ? machine.smp : null;
  let stuck = 0;
  for (;;) {
    const left = limit - clock();
    if (left <= 0) {
      flush();
      console.error(`libjs: stopped at cycle budget (${clock()} cycles)`);
      status = 9;
      break;
    }
    // the debugger's: stopped, the machine waits for it to say go, and
    // the time it waits is parked time, which the pacing does not catch up
    if (dsrv && !dsrv.running) {
      const t = Date.now();
      await dsrv.whenRunning();
      parkedMs += Date.now() - t;
      if (dev.halted) { status = dev.status; break; }
      continue;
    }
    // Interactive and paced: slices of 16 simulated milliseconds, so the
    // pacing below never lets the machine get far ahead of the clock.
    // (--net: 4, as the page's worker runs, for a frame's sake: the socket's
    // datagrams are taken between slices)
    const paced = pacedNow();
    // paced again after a run at full speed: from the machine's time as it
    // is, not back to the real clock's (the machine waited for that)
    if (paced && !wasPaced) parkedMs = Date.now() - t0 - dev.simMs();
    wasPaced = paced;
    const slice = paced ? dev.cyclesPerMs * (net ? 4 : 16) : dsrv ? 2e6 : 50e6;
    const r = machine.run(Math.min(left, slice));
    flush();
    if (dsrv && r === STOP.DEBUG) { dsrv.stopped('bp'); continue; }
    if (dsrv && dsrv.pauseReq && r !== STOP.HALT && !dev.halted) { dsrv.stopped('pause'); continue; }
    if (par && !dev.halted) {
      par.service();
      // CPU 0 naps while the others work: for real, until an IPI. The
      // machine's clock gets only what it slept. An IPI may have come
      // already, from a CPU that has parked since (a task it put to sleep
      // sooner than the nap's end): then the nap is over at once, rather
      // than a nap the clock took whole with nobody running.
      if (r === STOP.SLEEP && (par.othersRunning() || par.ipiFor0())) {
        const nap = dev.napMs;
        let slept = 0;
        // (a CPU that stopped for the debugger ends it: CPU 0 stops too)
        while (slept < nap && !par.ipiFor0() && !dev.halted && !par.dbgStopping()) {
          slept += par.sleepSync(nap - slept);
          flush();
          await new Promise(res => setImmediate(res));   // stdin, timers
        }
        if (slept < nap) dev.sleepMs -= nap - slept;
        continue;
      }
      if (r === STOP.PARK || r === STOP.CPUHALT || machine.cpuState !== 'run') {
        if (machine.cpuState === 'halt' && par.othersDone()) { status = machine.cpuStatus; break; }
        // parked with every other CPU parked or halted, three seconds running: nothing can wake them
        const now = Date.now();
        stuck = par.allParked() ? stuck || now : 0;
        if (stuck && now - stuck >= 3000) { par.deadlock(); flush(); status = dev.status; break; }
        par.parkSync(10);
        if (machine.cpuState === 'run') stuck = 0;      // woken: it goes on, and its 3 s start again
        flush();
        await new Promise(res => setImmediate(res));   // stdin, timers
        continue;
      }
      stuck = 0;
    }
    if (snd) { const e = snd.drain(); if (e) for (const x of e) played.push(x); }
    if (r === STOP.HALT) { status = dev.status; if (dsrv) await dsrv.end(status); break; }
    pipedIn();
    if (r === STOP.INPUT) {
      if (!o.interactive && !piped) {
        // Batch: stdin is at its end, so a read cannot block. If one
        // does, nothing will ever arrive.
        console.error('libjs: blocked on input with nothing left to read');
        status = 8;
        break;
      }
      // Parked until a key, or until the PIT is next due.
      const t = Date.now();
      await new Promise(res => {
        wake = res;
        if (dev.pitMs) setTimeout(poke, Math.max(1, dev.pitNext - dev.hostNow()));
      });
      parkedMs += Date.now() - t;
      continue;
    }
    if (o.interactive || net || hvc || paced) {
      if (paced) {
        // Pace to the machine's own clock (cli.js in c4bb does the same):
        // a simulated second should take a real one, or `top` redraws
        // twenty times a second.
        const ahead = dev.simMs() - (Date.now() - t0 - parkedMs);
        if (ahead > 2) {
          const t = Date.now();
          // a nap with a frame already waiting for the card is none
          if (!(net && r === STOP.SLEEP && net.q.length))
            await new Promise(res => { wake = res; setTimeout(poke, Math.min(ahead, 100)); });
          // a nap a frame ended: the clock given back what it did not sleep
          // (worker.js wake), so the machine's time is the real one
          const cut = Math.min(Math.floor(ahead - (Date.now() - t)), dev.napMs);
          if (net && r === STOP.SLEEP && cut > 0) { dev.sleepMs -= cut; dev.napMs -= cut; }
          continue;
        }
      }
      await new Promise(res => setImmediate(res));
    } else if (termAt === 0) await new Promise(res => setImmediate(res));   // SIGTERM's turn (above)
  }
  flush();
  if (par) par.shutdown();
  if (hvc) hvc.host.end();
  if (process.stdin.isTTY && o.interactive) process.stdin.setRawMode(false);
  const sndStats = {};
  if (snd) {
    const e = snd.drain();
    if (e) for (const x of e) played.push(x);
    let synth = null;
    if (o.sf2 && o.wav) {
      const { GmSynth } = await import('./snd-gm.js');
      synth = new GmSynth(44100);
      await synth.load(readFileSync(o.sf2), o.sf2);
    }
    if (o.wav) writeFileSync(o.wav, renderWav(played, 44100, Math.max(snd.now(), snd.cursor), { synth, stats: sndStats }));
    if (o.midi) writeFileSync(o.midi, played.filter(x => x[0] === EVT.MIDI)
      .map(x => `${Math.round(x[1])} ${x[2].map(b => b.toString(16).padStart(2, '0')).join(' ')}\n`).join(''));
  }
  if (o.stats) {
    const dt = (Date.now() - t0) / 1000;
    const ran = machine.cycle - machine.skipped;
    console.error(`libjs: ${ran} cycles in ${dt.toFixed(2)}s (${Math.round(ran / dt / 1000)}k inst/s), ` +
      `${machine.missedTraps} missed traps, status ${status}`);
    // the heap MALC hands out: what was still held at the end, and the most ever held
    if (machine.heap) console.error(`libjs: heap ${Math.round(machine.heap.used / 1024)} KB in use at exit, ` +
      `${Math.round(machine.heap.peak / 1024)} KB at most, of ${Math.round((machine.heap.end - machine.heap.base) / 1024)} KB`);
    if (snd) { const st = snd.stats(); console.error(`libjs: sound: ${st.writes} OPL writes, ${st.plays} samples played, ${st.midis} MIDI messages`); }
    // the OPL as --wav played it: a level of 0 for thousands of writes is
    // music playing silence (snd-mix.js oplState)
    const op = sndStats.opl;
    if (op) console.error(`libjs: sound: the OPL's level ${op.rms} RMS, peak ${op.peak}, over ${op.seconds} s; ` +
      `at the end its OPL3 mode ${op.opl3 ? 'on' : 'off'}`);
  }
  return status & 0xff;
}

// Node 26 can hang in process exit: about one run in twenty (more under
// load) the main thread waits forever on a concurrent TurboFan job, after
// the program has finished and its output is out. So the machine runs in
// a child, which tells this process its status just before it exits; if
// it has not gone a few seconds later, it is stuck there and is killed.
// (--no-concurrent-recompilation avoids the hang too, at a third of the
// speed.)
if (process.send && process.env.LIBJS_CHILD) {
  const done = s => process.send({ status: s }, () => process.exit(s));
  main(process.argv.slice(2)).then(done, e => { console.error(e); done(70); });
} else {
  // here, not in the child: it has no lock fd to show (its stdio is three and ipc)
  requireSlot("libjs/cli.js");
  const child = spawn(process.execPath, [...process.execArgv, ...process.argv.slice(1)],
    { stdio: ['inherit', 'inherit', 'inherit', 'ipc'], env: { ...process.env, LIBJS_CHILD: '1' } });
  let status = null;
  child.on('message', m => {
    status = m.status;
    setTimeout(() => child.kill('SIGKILL'), 3000).unref();
  });
  child.on('exit', (code, sig) => process.exit(status !== null ? status : code !== null ? code : 128 + (constants.signals[sig] || 9)));
  // the child has the terminal's Ctrl-C to itself
  process.on('SIGINT', () => {});
  // and SIGTERM is the machine's power button (main): the child's to take
  process.on('SIGTERM', () => child.kill('SIGTERM'));
}
