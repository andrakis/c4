// p6-probe.mjs - plan-cepg P6's follow-up: what sets the page's speed in one CDP Chrome. For each
// setting, a tab of its own (in front, closed after) boots p6-disk.sh's disk, starts a workload at
// the shell, and samples the page's own status (instructions a second, how busy) every 2 s for a
// while; then chrome://version's text, in one more tab. Nothing else of the browser's is touched.
//
//   node tools/ce/p6-probe.mjs http://127.0.0.1:9224 https://PORT.code.home.stargazer.onl [SECONDS]
//   P6_LOG=FILE (default /tmp/p6-probe.log)
import { writeFileSync, appendFileSync } from 'node:fs';
import { Browser } from '../../libjs/tests/cdp.mjs';

const [cdp, base, secs = '50'] = process.argv.slice(2);
if (!base) { console.error('usage: p6-probe.mjs CDP BASE [SECONDS]'); process.exit(2); }
const LOG = process.env.P6_LOG || '/tmp/p6-probe.log';
const sleep = ms => new Promise(r => setTimeout(r, ms));
const log = s => { console.log(s); appendFileSync(LOG, s + '\n'); };
writeFileSync(LOG, '');
// ash arithmetic: user-mode work, no system calls
const LOOP = 'i=0; while [ $i -lt 100000000 ]; do i=$((i+1)); done';
// (mhz=400 throughout, as the user's own comparison on Icarus; mem= in each)
const SWEEP = [128, 256, 512, 1024, 1536].flatMap(m => [1, 0].map(u => [`loop, ${u ? 'MMU' : 'no MMU'}, ${m} MB`, `mem=${m}&mmu=${u}&cpus=1`, LOOP]));
// P6_SET: the settings as JSON instead, [[NAME, QUERY, COMMAND], ...]
const SETTINGS = process.env.P6_SET ? JSON.parse(process.env.P6_SET) : [
  ['idle, MMU, 128 MB', 'mem=128&mmu=1&cpus=1', ''],
  ['idle, MMU, 1536 MB', 'mem=1536&mmu=1&cpus=1', ''],
  ...SWEEP,
  ['loop, MMU, 1536 MB, unpaced', 'mem=1536&mmu=1&cpus=1&fast', LOOP],
  ['c4ix-bench, MMU, 256 MB', 'mem=256&mmu=1&cpus=1', 'while :; do /c4ix-bench.c4r > /dev/null; done'],
  ['2 loops, MMU, 256 MB, 2 CPUs', 'mem=256&mmu=1&cpus=2', `(${LOOP}) & (${LOOP}) &`],
  ['2 loops, MMU, 256 MB, 2 parallel', 'mem=256&mmu=1&cpus=2&parallel', `(${LOOP}) & (${LOOP}) &`],
];
const b = await Browser.connect(cdp);
log(`p6-probe: ${b.version}; ${secs} s a setting`);
const rows = [];
for (const [name, q, cmd] of SETTINGS) {
  const url = `${base}/libjs/web/?image=${encodeURIComponent(`${base}/.c4pc/p6-c4ix32.c4r`)}&disk=${encodeURIComponent(`${base}/.c4pc/p6disk`)}&mhz=400&net=0&${q}`;
  const tab = await b.newTab(false);
  try {
    await tab.goto(url);
    for (let i = 0; i < 120 && !(await tab.eval('!!window.c4m')); i++) await sleep(250);
    await tab.eval(`window.__out = ''; const td = new TextDecoder();
      window.c4m.on('out', b => { window.__out += td.decode(new Uint8Array(b), { stream: true }); });
      window.c4m.on('status', s => { window.__last = { ips: s.ips, busy: s.busy }; })`);
    let out = '';
    for (let i = 0; i < 400 && !/[#$] $/m.test(out); i++) { await sleep(250); out = await tab.eval('window.__out'); }
    await sleep(3000);
    if (cmd) await tab.eval(`window.c4m.write(${JSON.stringify(cmd + '\n')})`);
    await sleep(4000);
    const s = [];
    for (let t = 0; t < +secs; t += 2) { await sleep(2000); const v = await tab.eval('window.__last || null'); if (v) s.push(v); }
    const ips = s.map(v => v.ips).sort((a, b) => a - b);
    const med = ips.length ? ips[ips.length >> 1] : 0;
    const busy = s.length ? s.reduce((a, v) => a + (v.busy || 0), 0) / s.length : 0;
    const vis = await tab.eval('document.visibilityState');
    if (process.env.P6_SHOW) log(`  console: ${JSON.stringify((await tab.eval('window.__out')).slice(-300))}`);
    rows.push([name, q, med, ips[0] || 0, ips[ips.length - 1] || 0, busy]);
    log(`p6-probe: ${name.padEnd(34)} ${q.padEnd(34)} median ${(med / 1e6).toFixed(1).padStart(6)} M/s  (${((ips[0] || 0) / 1e6).toFixed(1)}-${((ips[ips.length - 1] || 0) / 1e6).toFixed(1)}), busy ${Math.round(100 * busy)}%, ${s.length} samples, ${vis}`);
  } catch (e) {
    log(`p6-probe: ${name}: ${e.message}`);
  } finally {
    await tab.close();
  }
}
// Chrome itself: its version page (command line, flags), read only
const tab = await b.newTab(false);
try {
  await tab.goto('chrome://version');
  await sleep(1000);
  const t = await tab.eval('document.body.innerText');
  log('p6-probe: chrome://version:');
  for (const l of String(t).split('\n')) if (/Google Chrome|Chromium|Revision|OS|JavaScript|Command Line|Variations|Executable|Profile/i.test(l) && l.trim()) log('  ' + l.trim().slice(0, 400));
} catch (e) { log(`p6-probe: chrome://version: ${e.message}`); }
finally { await tab.close(); b.disconnect(); }
log('p6-probe: done');
