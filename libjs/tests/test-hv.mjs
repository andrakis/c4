// test-hv.mjs -- the hypervisor in libjs (hv.js, docs/c4pc-hypervisor.md
// "In the browser"), under node: cli.js --hv runs C4IX as VM 0 with the PC
// disk (pcdisk.js) in a scratch directory, and this types at it, a line at
// a time, waiting for what each should say: vm pcdisk makes /vm on hd0;
// vm create writes the host's systems (its vm.cfg's comment a text
// system's); vm up starts a guest on a thread of its own; vm send types at
// it and its console comes back in the log, and vm log NAME prints that
// console alone (vm log nosuch: no machine); vm info t has its sparse
// disk's helper, in a session of its own, and once it is killed none, and
// vm helper t starts another, and vm resume t with none alive starts one
// (with one alive, none); a
// file written on its disk is there after a restart; a second guest, and
// pings between them, to VM 0 and to the router; vm list (VM 0 first,
// both guests' state, word, MB, disk, network and autostart), and later vm
// ls with one made but never up and the two stopped, and vm help; a name in use refused
// (a machine's, and two vm creates of one name at once: one is made, with
// net=lan in its vm.cfg); the networks (vm
// network, vm net: docs/c4pc-network.md "Networks"): lab made, an
// overlapping one refused, t moved onto lab while it runs (10.3.0.2, lab's
// gateway answers, u on nat does not), u onto the host-only iso (its
// gateway answers, ifconfig says host-only, nothing past it), the list, lab
// kept while used, t unplugged (no link) and both back on nat, lab deleted,
// iso given its way out, /vm/networks.cfg; an image over the cap is
// refused; vm create with no DISK_MB makes 2047 MB, sparse (t's disk is
// sparse too: VM 0 makes its pieces as it writes); vm delete gives the
// storage back.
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
  ok(await step('hostname', /^control\r?$/m, 20000), "VM 0's hostname is control");
  ok(await step('vm pcdisk', /vm: \/vm is the PC's disk \(hd0\)/, 120000), "vm pcdisk: /vm on hd0, the PC disk (made the first time)");
  ok(await step('vm create t 64 32 c4ix-text', /made: C4IX, its text console/, 120000) && /\/vm\/t\/disk0\.img: 32 MB, sparse/.test(text),
    'vm create t: a text guest, a 32 MB disk, sparse (C_SPARSE: VM 0 makes its pieces as it writes)');
  ok(await step('cat /vm/t/vm.cfg', /kernel host:c4ix\s+boot host:c4ix/, 20000), "vm.cfg names the host's systems");
  {
    const c = text.slice(text.lastIndexOf('cat /vm/t/vm.cfg'));
    ok(/# c4si, in it, puts C4IX on hd0; then boot -, args --root hd0p1\r?\n/.test(c) && /^args \r?$/m.test(c),
      "... a text system's: no args, and its comment after c4si args --root hd0p1 (no --desktop --no-top)");
  }
  ok(await step('vm up t', /vm 1: t up, 64 MB, hd0 \/vm\/t\/disk0\.img/, 120000), 'vm up t: made and started');
  ok(await step(null, /vm1 t: .*c4ix-sh/, 180000), `t booted: its console in c4pc's log (${at()})`);
  await settle(1, 't');
  ok(await step('vm send t hostname', /vm1 t: t\r?\n[^]*vm1 t: c4ix@t:\/\$/, 30000), "... its hostname is its machine's name, in its prompt: c4ix@t:/$");
  await settle(1, 't');
  ok(await step('vm send t hostname other', /vm1 t: c4ix@other:\/\$/, 30000), 'hostname other, typed there: the prompt says it');
  ok(await step('vm send t hostname', /vm1 t: other\r?$/m, 30000), '... and hostname prints it');
  await settle(1, 't');
  await step('vm send t mkfs hd0', /vm1 t: /, 30000); await settle(1, 't');
  await step('vm send t mount hd0 /mnt/d', /vm1 t: /, 30000); await settle(1, 't');
  await step('vm send t mkdir /mnt/d/kept-on-its-disk', /vm1 t: /, 20000); await settle(1, 't');
  await step('vm send t sync', /vm1 t: /, 20000); await settle(1, 't');
  // its filesystem made on the sparse disk: a few MB of it on VM 0's, no write refused
  {
    const m = await step('vm info t', /disk \/vm\/t\/disk0\.img 32 MB, (\d+) MB of it on VM 0's disk \(sparse\)/, 20000);
    ok(m && +m[1] < 16 && !/a write past the image's blocks|blocks for a sparse piece were not/.test(text),
      `... mkfs and a directory on it: ${m ? m[1] : '?'} MB of its 32 on VM 0's disk, the rest holes`);
  }
  ok(await step('vm send t echo hello-from-t', /vm1 t: .*hello-from-t/, 30000), 'vm send: typed at it, its answer in the log');
  // vm log NAME: t's console alone, as the hypervisor keeps it -- its lines
  // without c4pc's "vm1 t: " before them
  await settle(1, 't');
  ok(await step('vm log t', /^(?!vm\d+ )[^\n]*hello-from-t/m, 20000), "vm log t: t's console alone, hello-from-t in it with no \"vm1 t: \"");
  ok(await step('vm log nosuch', /vm: no machine nosuch/, 20000), 'vm log nosuch: no machine');
  // t's sparse disk's helper (vm up's): vm info says it runs, in a session
  // of its own (setsid: no starter's hang-up reaches it); killed, vm info
  // says none and vm helper t starts another
  {
    const m = await step('vm info t', /^helper task (\d+) \(vm sparse\), its own session\r?$/m, 20000);
    ok(m, `vm info t: its sparse disk's helper running, in a session of its own${m ? ` (task ${m[1]})` : ''}`);
    if (m) await step(`kill ${m[1]} ; echo killed`, /^killed\r?$/m, 20000);
    ok(m && await step('vm info t', /^helper none: its writes into the disk's holes wait \(vm helper t starts one\)\r?$/m, 20000),
      '... killed: vm info t says it has none');
    const h = await step('vm helper t', /vm: t's helper started \(task (\d+)\)/, 20000);
    ok(h && await step('vm info t', new RegExp(`^helper task ${h[1]} \\(vm sparse\\), its own session\\r?$`, 'm'), 20000),
      `vm helper t: another started${h ? ` (task ${h[1]})` : ''}, in its own session`);
    ok(await step('vm helper t', /vm: t's helper is running \(task \d+\)/, 20000) && await step('vm helper nosuch', /vm: no machine nosuch/, 20000),
      '... vm helper t again: it is running; vm helper nosuch: no machine');
    // vm resume t with its helper gone: one started; with one alive,
    // nothing said; t answers after each
    const m2 = await step('vm info t', /^helper task (\d+) \(vm sparse\), its own session\r?$/m, 20000);
    if (m2) await step(`kill ${m2[1]} ; echo killed`, /^killed\r?$/m, 20000);
    ok(m2 && await step('vm pause t', /vm1 t paused/, 20000), 'vm pause t, its helper killed');
    const r = await step('vm resume t', /vm: t's sparse disk had no helper: one started \(task (\d+)\)/, 20000);
    ok(r && await step('vm info t', new RegExp(`^helper task ${r[1]} \\(vm sparse\\), its own session\\r?$`, 'm'), 20000),
      `vm resume t: its sparse disk's helper started${r ? ` (task ${r[1]})` : ''}, in its own session`);
    ok(await step('vm send t echo after-resume', /vm1 t: .*after-resume/, 30000), '... t runs again and answers');
    await settle(1, 't');
    const q = await step('vm pause t ; vm resume t ; echo resumed-again', /([\s\S]*)^resumed-again\r?$/m, 20000);
    ok(q && !/had no helper/.test(q[1]) && await step('vm send t echo after-resume-2', /vm1 t: .*after-resume-2/, 30000),
      '... paused and resumed with its helper alive: nothing started, t answers');
    await settle(1, 't');
  }
  // keys typed at its screen as Machines' view types them (INPUT): at a text guest, its console's
  ok(await step('vm keys t echo keys-from-view', /vm1 t: .*keys-from-view/, 30000), 'vm keys: INPUT keys at its text screen, its answer in the log');
  ok(await step('vm stop t', /vm1 t halted, status 0/, 120000), 'vm stop: it shut down (SIGTERM)');
  ok(await step('vm up t', /vm \d: t up/, 120000), 'vm up t again: made again from its files');
  ok(await step(null, /vm\d t: .*c4ix-sh/, 180000), 't booted again');
  await step('vm send t mount hd0 /mnt/d', /vm\d t: /, 30000); await settle(1, 't');
  ok(await step('vm send t ls /mnt/d', /vm\d t: .*kept-on-its-disk/, 30000), 'its disk kept what was made on it across the restart');
  // the network: a second guest; each pings the other, VM 0 and the router
  ok(await step('vm create u 64 0 c4ix-text', /made: C4IX, its text console/, 60000), 'vm create u: no disk');
  ok(await step('vm up u', /vm 2: u up/, 120000), 'vm up u');
  ok(await step(null, /vm2 u: .*c4ix-sh/, 180000), `u booted (${at()})`);
  // a name in use: a machine's (u running, t), and one two vm creates make at once
  ok(await step('vm create u 64 0 c4ix', /vm: there is a machine u already/, 60000), 'vm create u again: refused (u is running)');
  ok(await step('vm create t 64 0', /vm: there is a machine t already/, 60000), '... and t');
  {
    const at0 = text.length;
    p.stdin.write('vm create dup 64 0 c4ix-text net=lan &\nvm create dup 64 0 c4ix-text net=lan\n');
    const both = () => {
      const s = text.slice(at0);
      return [(s.match(/vm: \/vm\/dup\/vm\.cfg made/g) || []).length, (s.match(/vm: there is a machine dup already/g) || []).length];
    };
    for (const end = Date.now() + 120000; Date.now() < end && both()[0] + both()[1] < 2; ) await sleep(200);
    const [made, refused] = both();
    ok(made === 1 && refused === 1, `two vm create dup at once: one made, one refused (${made} made, ${refused} refused)`);
    await step('wait', /done/, 30000);
  }
  ok(await step('cat /vm/dup/vm.cfg', /^net lan\r?$/m, 20000), '... net=lan in its vm.cfg');
  ok(await step('vm create x 64 0 c4ix-text net=nosuch', /vm: no network nosuch/, 60000), 'vm create net=nosuch: refused');
  ok(await step('vm delete dup -y', /vm: dup deleted/, 60000), 'vm delete dup');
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
  // vm list: VM 0 first, then each machine's id, state, word, MB, disk, network and autostart
  {
    const m = await step('vm list', /^2 +u +.*\r?$/m, 20000);
    const l = text.slice(text.lastIndexOf('vm list'));
    ok(m && /^ID +NAME +STATE +WORD +MB +DISK +NET +AUTOSTART\r?$/m.test(l) && /^0 +control +running +32 +128 /m.test(l)
      && /^1 +t +running +32 +64 +32 MB sparse +nat 10\.4\.0\.2 +no\r?$/m.test(l) && /^2 +u +running +32 +64 +- +nat 10\.4\.0\.3 +no\r?$/m.test(l)
      && l.indexOf('control') < l.indexOf(' t '),
      `vm list: control first, t (32 MB sparse disk, nat 10.4.0.2) and u (no disk, 10.4.0.3) running: ${JSON.stringify(l.split('\n').slice(1, 5))}`);
  }
  // renamed while it runs: its prompt, the others' name for it, its folder
  ok(await step('vm rename u web', /vm: u is now web \(running/, 30000), 'vm rename u web, while it runs');
  await sleep(2500);                               // its card says so within a second
  ok(await step('vm send web hostname', /vm2 web: web\r?\n[^]*vm2 web: c4ix@web:\/\$/, 30000), "... its hostname and prompt are web's");
  await settle(2, 'web');
  ok(await step('vm send t ping -c 2 web', /vm1 t: .*bytes from 10\.4\.0\.3/, 40000), '... t pings it by the new name');
  await settle(1, 't');
  ok(await step('cat /vm/web/vm.cfg', /kernel host:c4ix/, 20000), '... its vm.cfg is in /vm/web');
  ok(await step('vm rename web t', /vm: there is a t already/, 20000), '... a name taken is refused');
  ok(await step('vm rename web 2fast', /not starting with a digit/, 20000), '... and one that is a number to vm');
  ok(await step('vm rename control x', /the control machine renames itself/, 20000), '... and the control, which uses hostname');
  ok(await step('vm rename web u', /vm: web is now u/, 30000), 'and back to u');
  await sleep(2500);
  // the networks
  ok(await step('vm network add lab 10.3.0.0/24', /vm: network lab: 10\.3\.0\.0\/24/, 20000), 'vm network add lab 10.3.0.0/24');
  ok(await step('vm network add iso 10.6.0.0/24 hostonly', /vm: network iso: 10\.6\.0\.0\/24/, 20000), '... iso 10.6.0.0/24, host-only');
  ok(await step('vm network add bad 10.3.0.128/25', /overlaps another/, 20000), '... one overlapping lab refused');
  ok(await step('vm net t lab', /vm: t on network lab/, 20000), 'vm net t lab: moved while it runs');
  await sleep(1000);
  ok(await step('vm send t ifconfig', /vm1 t: +inet 10\.3\.0\.2\b/, 30000), '... t is 10.3.0.2 there (its base + 2)');
  await settle(1, 't');
  ok(/vm1 t: +gateway 10\.3\.0\.254 +dns 10\.3\.0\.254/.test(text), "... lab's gateway and DNS, the router");
  ok(await step('vm send t ping -c 2 10.3.0.254', /vm1 t: .*bytes from 10\.3\.0\.254/, 40000), "... t pings lab's gateway");
  await settle(1, 't');
  ok(await step('vm send t ping -c 2 -W 500 10.4.0.3', /vm1 t: 2 packets transmitted, 0 received/, 40000), '... lab does not reach nat (u, 10.4.0.3)');
  await settle(1, 't');
  await step('vm info t', /attached (yes|no)/, 20000);
  ok(/netmode nat 10\.3\.0\.2 net lab/.test(text.slice(text.lastIndexOf('id 1\n'))), "vm info t: netmode nat 10.3.0.2 net lab");
  ok(await step('vm net u iso', /vm: u on network iso/, 20000), 'vm net u iso: onto the host-only network');
  await sleep(1000);
  ok(await step('vm send u ifconfig', /vm2 u: .*host-only/, 30000), "... u's ifconfig says host-only");
  await settle(2, 'u');
  ok(await step('vm send u ping -c 2 10.6.0.254', /vm2 u: .*bytes from 10\.6\.0\.254/, 40000), "... u pings iso's gateway");
  await settle(2, 'u');
  ok(await step('vm send u ping -c 2 -W 500 10.4.0.1', /vm2 u: 2 packets transmitted, 0 received/, 40000), '... nothing past it (VM 0 on nat not reached)');
  await settle(2, 'u');
  ok(await step('vm network', /MACHINES[^]*iso +nat +10\.6\.0\.0\/24 +10\.6\.0\.254 +host-only +u/, 20000) &&
    /lab +nat +10\.3\.0\.0\/24 +10\.3\.0\.254 +outside +t/.test(text), 'vm network lists lab (t) and iso (host-only, u)');
  ok(await step('vm network del lab', /machines are on lab/, 20000), 'lab not deleted with t on it');
  ok(await step('vm net t none', /vm: t unplugged/, 20000), 'vm net t none: unplugged');
  await sleep(1000);
  ok(await step('vm send t ifconfig', /vm1 t: .*no link/, 30000), '... no link');
  await settle(1, 't');
  ok(await step('vm net t nat', /vm: t inside/, 20000) && await step('vm net u nat', /vm: u inside/, 20000), 'both back on nat');
  await sleep(1000);
  ok(await step('vm send u ping -c 2 t', /vm2 u: .*bytes from 10\.4\.0\.2\b/, 40000), '... u reaches t by its name, 10.4.0.2 again');
  await settle(2, 'u');
  ok(await step('vm network del lab', /vm: network lab deleted/, 20000), 'lab deleted once empty');
  ok(await step('vm network set iso outside', /vm: network iso: 10\.6\.0\.0\/24, its way out on/, 20000), 'iso given its way out');
  ok(await step('cat /vm/networks.cfg', /iso nat 10\.6\.0\.0\/24 outside/, 20000), 'kept in /vm/networks.cfg');
  ok(await step('vm stop u -f', /vm2 u halted/, 60000), 'vm stop -f: at once');
  ok(await step('vm stop t -f', /vm1 t halted/, 60000), '... and t');
  ok(await step('vm create big 64 2100 c4ix-text', /an image is 2047 MB at most here/, 60000), 'an image over the cap (2100 MB) is refused');
  // DISK_MB left out: C4IX's default, the cap here (2047 MB, its kernel's files under 2 GB), sparse: made at once
  ok(await step('vm create d 64 c4ix-text', /made: C4IX, its text console/, 60000) && /\/vm\/d\/disk0\.img: 2047 MB, sparse/.test(text),
    'vm create d with no DISK_MB: a 2047 MB disk, sparse');
  ok(await step('ls -l /vm/d', /2146435072 .*disk0\.img/, 20000), '... 2146435072 bytes long');
  // vm ls: d made but never up (id -), t and u stopped
  {
    const m = await step('vm ls', /^- +d +.*\r?$/m, 20000);
    const l = text.slice(text.lastIndexOf('vm ls'));
    ok(m && /^- +d +stopped +32 +64 +2047 MB sparse +nat +no\r?$/m.test(l) && /^1 +t +stopped +32 +64 +32 MB sparse +nat( 10\.4\.0\.2)? +no\r?$/m.test(l)
      && /^2 +u +stopped +32 +64 +- /m.test(l),
      `vm ls: d not up (id -, its 2047 MB sparse disk), t and u stopped: ${JSON.stringify(l.split('\n').slice(1, 6))}`);
  }
  ok(await step('vm help', /usage: vm \[list \| ls \| help \|/, 20000), 'vm help: the usage, with list');
  ok(await step('vm delete d -y', /vm: d deleted/, 60000), '... and deleted at once (none of its blocks to zero)');
  // a word that only starts with a digit is no DISK_MB: SYSTEM|ISO's (an ISO's name), not the usage
  ok(await step('vm create iso9 64 9front.iso', /vm: 9front\.iso is not a system \(c4ix/, 30000) && !/usage: vm \[new/.test(text.slice(text.lastIndexOf('9front.iso') - 200)),
    'vm create iso9 64 9front.iso: taken as its ISO (none here, said so), not as DISK_MB');
  ok(await step('vm rename t tee', /vm: t is now tee\r?$/m, 30000), 'vm rename t tee, stopped');
  ok(await step('cat /vm/tee/vm.cfg', /# tee: [^\n]*vm up tee starts it[^]*disk \/vm\/tee\/disk0\.img/, 20000), "... its disk's path with it, and vm create's comment");
  ok(await step('vm up tee', /vm \d: tee up, 64 MB, hd0 \/vm\/tee\/disk0\.img/, 120000), '... vm up tee');
  ok(await step(null, /vm\d tee: c4ix@tee:\/\$/, 180000), '... it boots as tee');
  await settle(1, 'tee');
  await step('vm send tee mount hd0 /mnt/d', /vm\d tee: /, 30000); await settle(1, 'tee');
  ok(await step('vm send tee ls /mnt/d', /vm\d tee: .*kept-on-its-disk/, 30000), '... its disk what it was');
  ok(await step('vm stop tee -f', /vm\d tee halted/, 60000), '... stopped');
  ok(await step('vm delete tee -y', /vm: tee deleted/, 300000), 'vm delete tee: its image zeroed, then removed');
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
const s = await nodeStore(dir, 8192);
const kept = s.usage().bytes;
ok(kept < 8 * 1024 * 1024, `the PC disk keeps ${(kept / 1048576).toFixed(1)} MB after the deletes (its ext2 and /vm)`);
if (process.exitCode) console.log(text.split('\n').slice(-150).join('\n'));
rmSync(dir, { recursive: true, force: true });
