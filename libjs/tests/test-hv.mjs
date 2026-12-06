// test-hv.mjs -- the hypervisor in libjs (hv.js, docs/c4pc-hypervisor.md
// "In the browser"), under node: cli.js --hv runs C4IX as VM 0 with the PC
// disk (pcdisk.js) in a scratch directory, and this types at it, a line at
// a time, waiting for what each should say: vm pcdisk makes /vm on hd0;
// vm create writes the host's systems; vm up starts a guest on a thread of
// its own; vm send types at it and its console comes back in the log; a
// file written on its disk is there after a restart; a second guest, and
// pings between them, to VM 0 and to the router; an image over the cap is
// refused; vm delete gives the storage back.
//
//   node libjs/tests/test-hv.mjs [IMAGES]    (under c4-lock: it runs cli.js)
import { spawn } from 'node:child_process';
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';
import { nodeStore } from '../pcdisk.js';

const root = join(dirname(fileURLToPath(import.meta.url)), '../..');
const images = process.argv[2] || join(root, 'src/c4bb/images');
const dir = mkdtempSync(join(tmpdir(), 'hv-'));
const ok = (c, m) => { console.log(`${c ? 'ok  ' : 'FAIL'}  ${m}`); if (!c) process.exitCode = 1; return c; };
const sleep = ms => new Promise(r => setTimeout(r, ms));

const args = [join(root, 'libjs/cli.js'), '-i', '-m', '128', '-hz', '200', '--mmu', '--hv', '--hv-disk', dir, '--hv-images', images,
  '-d', join(images, 'disk'), join(images, 'c4ix32.c4r')];
const t0 = Date.now();
const p = spawn(process.execPath, args, { env: { ...process.env, HOME: '/nonexistent' } });
let text = '', gone = false;
p.stdout.on('data', b => { text += b; });
p.stderr.on('data', b => { text += b; });
p.on('exit', () => { gone = true; });
const kill = setTimeout(() => p.kill('SIGKILL'), 20 * 60 * 1000);

// LINE typed at VM 0; then RE looked for in what came after it, MS at most
async function step(line, re, ms = 60000) {
  const at = text.length;
  if (line !== null) p.stdin.write(line + '\n');
  const end = Date.now() + ms;
  while (Date.now() < end && !gone) {
    const m = re.exec(text.slice(at));
    if (m) return m;
    await sleep(200);
  }
  return re.exec(text.slice(at));
}
// guest NAME (vmID) says nothing more for a second and a half (its command done)
async function settle(id, name, ms = 30000) {
  const tag = `vm${id} ${name}: `;
  let n = -1, still = 0;
  for (const end = Date.now() + ms; Date.now() < end && still < 1500; await sleep(250)) {
    const k = text.split(tag).length;
    still = k === n ? still + 250 : 0; n = k;
  }
}
const at = () => `${((Date.now() - t0) / 1000).toFixed(0)} s`;

try {
  ok(await step(null, /c4ix-sh/, 120000), `VM 0 booted (${at()})`);
  await step('wait 4', /\[4\] done/, 120000);       // the root archive, unpacked in the background
  ok(await step('vm pcdisk', /vm: \/vm is the PC's disk \(hd0\)/, 120000), "vm pcdisk: /vm on hd0, the PC disk (made the first time)");
  ok(await step('vm create t 64 32 c4ix-text', /made: C4IX, its text console/, 120000), 'vm create t: a text guest, a 32 MB disk');
  ok(await step('cat /vm/t/vm.cfg', /kernel host:c4ix\s+boot host:c4ix/, 20000), "vm.cfg names the host's systems");
  ok(await step('vm up t', /vm 1: t up, 64 MB, hd0 \/vm\/t\/disk0\.img/, 120000), 'vm up t: made and started');
  ok(await step(null, /vm1 t: .*c4ix-sh/, 180000), `t booted: its console in c4pc's log (${at()})`);
  await step('vm send t mkfs hd0', /vm1 t: /, 30000); await settle(1, 't');
  await step('vm send t mount hd0 /mnt/d', /vm1 t: /, 30000); await settle(1, 't');
  await step('vm send t mkdir /mnt/d/kept-on-its-disk', /vm1 t: /, 20000); await settle(1, 't');
  await step('vm send t sync', /vm1 t: /, 20000); await settle(1, 't');
  ok(await step('vm send t echo hello-from-t', /vm1 t: .*hello-from-t/, 30000), 'vm send: typed at it, its answer in the log');
  ok(await step('vm stop t', /vm1 t halted, status 0/, 120000), 'vm stop: it shut down (SIGTERM)');
  ok(await step('vm up t', /vm \d: t up/, 120000), 'vm up t again: made again from its files');
  ok(await step(null, /vm\d t: .*c4ix-sh/, 180000), 't booted again');
  await step('vm send t mount hd0 /mnt/d', /vm\d t: /, 30000); await settle(1, 't');
  ok(await step('vm send t ls /mnt/d', /vm\d t: .*kept-on-its-disk/, 30000), 'its disk kept what was made on it across the restart');
  // the network: a second guest; each pings the other, VM 0 and the router
  ok(await step('vm create u 64 0 c4ix-text', /made: C4IX, its text console/, 60000), 'vm create u: no disk');
  ok(await step('vm up u', /vm 2: u up/, 120000), 'vm up u');
  ok(await step(null, /vm2 u: .*c4ix-sh/, 180000), `u booted (${at()})`);
  ok(await step('vm send t ping -c 2 10.4.0.3', /vm1 t: .*bytes from 10\.4\.0\.3/, 40000), 'the network: t pings u (10.4.0.3)');
  await settle(1, 't');
  ok(await step('vm send u ping -c 2 vm1', /vm2 u: .*bytes from 10\.4\.0\.2/, 40000), '... u pings t by its name (vm1)');
  await settle(2, 'u');
  ok(await step('vm send u ping -c 2 10.4.0.1', /vm2 u: .*bytes from 10\.4\.0\.1\b/, 40000), '... u pings VM 0 (10.4.0.1)');
  await settle(2, 'u');
  ok(await step('ping -c 2 10.4.0.254', /bytes from 10\.4\.0\.254/, 40000), '... VM 0 pings the router (10.4.0.254)');
  await step('vm info t', /attached (yes|no)/, 20000);
  const it = text.slice(text.lastIndexOf('id 1\n'));
  ok(/state running/.test(it) && /cpu0 \d+/.test(it) && /netip 10\.4\.0\.2/.test(it) && /net \d+ \d+/.test(it), "vm info t: running, its CPU and card counted");
  ok(await step('vm stop u -f', /vm2 u halted/, 60000), 'vm stop -f: at once');
  ok(await step('vm stop t -f', /vm1 t halted/, 60000), '... and t');
  ok(await step('vm create big 64 600 c4ix-text', /an image is 512 MB at most here/, 60000), 'an image over the cap (600 MB) is refused');
  ok(await step('vm delete t -y', /vm: t deleted/, 300000), 'vm delete t: its image zeroed, then removed');
  await step('vm delete big -y', /deleted|no machine/, 60000);
  await step('vm delete u -y', /vm: u deleted/, 60000);
  ok(await step('ls /vm', /lost\+found/, 20000), "/vm is the PC disk's ext2 (lost+found)");
} finally {
  p.stdin.end();
  p.kill('SIGTERM');
  for (let i = 0; i < 50 && !gone; i++) await sleep(100);
  if (!gone) p.kill('SIGKILL');
  clearTimeout(kill);
}
console.log(`(VM 0's session: ${at()})`);
// the PC disk afterwards: opened again (packed), little kept -- the guest's
// image zeroed before it went
const s = await nodeStore(dir, 2048);
const kept = s.usage().bytes;
ok(kept < 8 * 1024 * 1024, `the PC disk keeps ${(kept / 1048576).toFixed(1)} MB after the deletes (its ext2 and /vm)`);
if (process.exitCode) console.log(text.split('\n').slice(-150).join('\n'));
rmSync(dir, { recursive: true, force: true });
