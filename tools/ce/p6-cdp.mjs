// p6-cdp.mjs - plan-cepg P6: the code engine's PostgreSQL comparison in the browser. p6-disk.sh's
// disk booted in the page (libjs, 32-bit C4IX), served from this tree, in a tab of its own in one
// of the user's Chromes (cdp.mjs); its shell runs /p6-run.sh (tools/ce/p6-run.sh), and every
// "P6 ..." line it prints is kept, with the page's speed (its status: instructions a second, how
// busy, its clock) sampled every 5 s, and Chrome's memory for the tab. The tab is closed at the
// end, and nothing else of the browser's is touched.
//
//   node libjs/serve.mjs PORT &
//   node tools/ce/p6-cdp.mjs http://127.0.0.1:9222 https://PORT.code.home.stargazer.onl LABEL [QUERY]
//     LABEL "check": only whether the page loads through the proxy (signed in on PORT), and the
//     browser's own account of its machine; nothing is booted, and nothing is signed in to
//     QUERY: the page's own options after the disk's (default "mem=1536&mmu=1&net=0&cpus=1"; with ?image= the page fits no MMU unless told),
//     e.g. "mem=1536&mmu=1&net=0&cpus=2&parallel"
//   P6_LOG=FILE (default /tmp/p6-LABEL.log): every line kept, and the summary
//
// The disk and kernel are .c4pc/p6disk and .c4pc/p6-c4ix32.c4r under the served tree.
import { writeFileSync, appendFileSync } from 'node:fs';
import { Browser } from '../../libjs/tests/cdp.mjs';

const [cdp = 'http://127.0.0.1:9222', base, label = 'p6', query = 'mem=1536&mmu=1&net=0&cpus=1'] = process.argv.slice(2);
if (!base) { console.error('usage: p6-cdp.mjs CDP BASE LABEL [QUERY]'); process.exit(2); }
const LOG = process.env.P6_LOG || `/tmp/p6-${label}.log`;
const sleep = ms => new Promise(r => setTimeout(r, ms));
const log = s => { console.log(s); appendFileSync(LOG, s + '\n'); };
writeFileSync(LOG, '');
const url = `${base}/libjs/web/?image=${encodeURIComponent(`${base}/.c4pc/p6-c4ix32.c4r`)}&disk=${encodeURIComponent(`${base}/.c4pc/p6disk`)}&${query}`;
const b = await Browser.connect(cdp);
log(`p6-cdp: ${label}: ${b.version}; ${url}`);
const tab = await b.newTab(false);
let fail = 0;
try {
  const t0 = Date.now();
  await tab.goto(label === 'check' ? `${base}/libjs/web/` : url);
  const loc = await tab.eval('location.href');
  log(`p6-cdp: the browser: ${await tab.eval(`JSON.stringify({ ua: navigator.userAgent, cores: navigator.hardwareConcurrency, memGB: navigator.deviceMemory })`)}`);
  if (!loc.includes('/libjs/web/')) { log(`p6-cdp: the page did not load (${loc.split('?')[0]}): not signed in on this port?`); fail = 1; throw new Error('no page'); }
  if (label === 'check') { log(`p6-cdp: the page loads: ${loc.split('?')[0]}, title ${JSON.stringify(await tab.eval('document.title'))}`); throw new Error('checked'); }
  for (let i = 0; i < 120 && !(await tab.eval('!!window.c4m')); i++) await sleep(250);
  await tab.eval(`window.__out = ''; window.__st = []; const td = new TextDecoder();
    window.c4m.on('out', b => { window.__out += td.decode(new Uint8Array(b), { stream: true }); });
    window.c4m.on('status', s => { window.__last = { t: Date.now(), ips: s.ips, busy: s.busy, simMs: s.simMs, state: s.state }; })`);
  // the shell's prompt
  let out = '';
  for (let i = 0; i < 2400 && !/[#$] $/m.test(out); i++) { await sleep(250); out = await tab.eval('window.__out'); }
  log(`p6-cdp: booted in ${((Date.now() - t0) / 1000).toFixed(1)} s`);
  await tab.eval(`window.__out = ''; window.c4m.write('wait 4\\nash /p6-run.sh 2>&1 | grep "^P6 "\\n')`);
  const tr = Date.now(), seen = new Set(), speeds = [];
  let done = false, lastSample = 0;
  while (!done && Date.now() - tr < 6 * 3600 * 1000) {
    await sleep(1000);
    let o;
    try { o = await tab.eval('window.__out'); } catch (e) { continue; }
    for (const l of o.split(/\r?\n/)) {
      if (/^P6 /.test(l) && !seen.has(l) && o.includes(l + '\n')) { seen.add(l); log(`${((Date.now() - tr) / 1000).toFixed(0).padStart(6)} s  ${l}`); if (/^P6 end /.test(l)) done = true; }
    }
    if (Date.now() - lastSample > 5000) {
      lastSample = Date.now();
      try {
        const s = await tab.eval('window.__last || null');
        if (s && s.ips) speeds.push(s);
      } catch (e) { }
    }
  }
  if (!done) { log('p6-cdp: the run did not end in 6 hours'); fail = 1; }
  const ips = speeds.map(s => s.ips).sort((a, b) => a - b);
  const med = ips.length ? ips[ips.length >> 1] : 0;
  log(`p6-cdp: the run took ${((Date.now() - tr) / 1000).toFixed(0)} s of wall time; the page ran a median ${(med / 1e6).toFixed(1)} M instructions a second ` +
    `(${speeds.length} samples, ${ips.length ? (ips[0] / 1e6).toFixed(1) : 0}-${ips.length ? (ips[ips.length - 1] / 1e6).toFixed(1) : 0} M), busy ${speeds.length ? Math.round(100 * speeds.reduce((a, s) => a + (s.busy || 0), 0) / speeds.length) : 0}%`);
  try {
    // (Chrome gives metrics only once the domain is on)
    await tab.send('Performance.enable').catch(() => null);
    const m = await tab.send('Performance.getMetrics').catch(() => null);
    if (m && m.metrics) log(`p6-cdp: the tab's JS heap ${(m.metrics.find(x => x.name === 'JSHeapUsedSize')?.value / 1048576 || 0).toFixed(0)} MB`);
  } catch (e) { }
  for (const l of [...seen]) if (/DIFFER|rc=[1-9]/.test(l)) fail = 1;
} catch (e) {
  if (e.message !== 'checked') { log(`p6-cdp: ${e.message}`); fail = 1; }
} finally {
  await tab.close();
  b.disconnect();
}
log(`p6-cdp: ${label}: ${fail ? 'FAILED' : 'OK'} (${LOG})`);
process.exit(fail);
