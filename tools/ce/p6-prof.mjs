// p6-prof.mjs - where libjs's time goes in a CDP Chrome: for each memory size, a tab of its own
// (closed after) boots p6-disk.sh's disk without the MMU, starts an ash loop at the shell, and
// the page's workers (the machine runs in one) are profiled by CDP's Profiler for a while; the
// functions by self time, and the page's own instructions a second over the same time.
//
//   node tools/ce/p6-prof.mjs http://127.0.0.1:9224 https://PORT.code.home.stargazer.onl [MB...]
//   P6_Q: the page's options besides mem= (default "mmu=0&cpus=1&mhz=400&net=0")
import { Browser } from '../../libjs/tests/cdp.mjs';

const [cdp, base, ...sizes] = process.argv.slice(2);
if (!base) { console.error('usage: p6-prof.mjs CDP BASE [MB...]'); process.exit(2); }
const Q = process.env.P6_Q || 'mmu=0&cpus=1&mhz=400&net=0';
const SECS = +(process.env.P6_SECS || 25);
const sleep = ms => new Promise(r => setTimeout(r, ms));
const LOOP = 'i=0; while [ $i -lt 100000000 ]; do i=$((i+1)); done';
const b = await Browser.connect(cdp);
console.log(`p6-prof: ${b.version}; ${Q}; ${SECS} s a size`);
for (const mb of (sizes.length ? sizes : ['1024', '1536'])) {
  const url = `${base}/libjs/web/?image=${encodeURIComponent(`${base}/.c4pc/p6-c4ix32.c4r`)}&disk=${encodeURIComponent(`${base}/.c4pc/p6disk`)}&mem=${mb}&${Q}`;
  const tab = await b.newTab(false);
  const workers = new Map();    // sessionId -> url
  const h = m => { if (m.method === 'Target.attachedToTarget' && m.params.targetInfo.type === 'worker') workers.set(m.params.sessionId, m.params.targetInfo.url); };
  b.handlers.add(h);
  try {
    await tab.send('Target.setAutoAttach', { autoAttach: true, waitForDebuggerOnStart: false, flatten: true });
    await tab.goto(url);
    for (let i = 0; i < 120 && !(await tab.eval('!!window.c4m')); i++) await sleep(250);
    await tab.eval(`window.__out = ''; const td = new TextDecoder();
      window.c4m.on('out', b => { window.__out += td.decode(new Uint8Array(b), { stream: true }); });
      window.c4m.on('status', s => { (window.__ips = window.__ips || []).push(s.ips); })`);
    let out = '';
    for (let i = 0; i < 400 && !/[#$] $/m.test(out); i++) { await sleep(250); out = await tab.eval('window.__out'); }
    await sleep(2000);
    await tab.eval(`window.c4m.write(${JSON.stringify(LOOP + '\n')})`);
    await sleep(5000);
    const ws = [...workers.keys()];
    for (const s of ws) { await b.send('Profiler.enable', {}, s); await b.send('Profiler.setSamplingInterval', { interval: 500 }, s); }
    // a scratch libjs's counters (P6: __p6vm().p6n in the machine's worker), if it has them
    const cnt = async () => { const r = []; for (const s of ws) { try { r.push((await b.send('Runtime.evaluate', { expression: '(() => { try { const v = self.__p6vm && self.__p6vm(); return v && v.p6n ? Array.from(v.p6n) : null; } catch { return null; } })()', returnByValue: true }, s)).result.value); } catch { r.push(null); } } return r; };
    const NOPROF = !!process.env.P6_NOPROF;
    await tab.eval('window.__ips = []');
    const c0 = await cnt();
    if (!NOPROF) for (const s of ws) await b.send('Profiler.start', {}, s);
    await sleep(SECS * 1000);
    const c1 = await cnt();
    const profs = [];
    if (!NOPROF) for (const s of ws) profs.push([workers.get(s), (await b.send('Profiler.stop', {}, s)).profile]);
    const ips = (await tab.eval('window.__ips')).slice().sort((x, y) => x - y);
    console.log(`\n== ${mb} MB: median ${((ips[ips.length >> 1] || 0) / 1e6).toFixed(1)} M instructions a second; ${ws.length} workers`);
    for (const s of ws) { try { const h = (await b.send('Runtime.evaluate', { expression: '(() => { try { const v = self.__p6vm && self.__p6vm(); return v && v.p6h ? Object.entries(v.p6h).sort((x, y) => y[1] - x[1]).slice(0, 8).map(([k, n]) => "0x" + (+k >>> 0).toString(16) + " " + n).join(", ") : null; } catch { return null; } })()', returnByValue: true }, s)).result.value; if (h) console.log(`  ld32's slow path by address, since boot: ${h}`); } catch { } }
    c1.forEach((v, i) => { if (v && c0[i]) console.log(`  ld32's slow path a second: unaligned in the arena ${Math.round((v[0] - c0[i][0]) / SECS)}, below 0x1000 ${Math.round((v[1] - c0[i][1]) / SECS)}, else ${Math.round((v[2] - c0[i][2]) / SECS)}`); });
    for (const [wurl, p] of profs) {
      const nodes = new Map(p.nodes.map(n => [n.id, n]));
      const self = new Map(); let tot = 0;
      for (let i = 0; i < p.samples.length; i++) {
        const n = nodes.get(p.samples[i]), d = p.timeDeltas[i] || 0, f = n.callFrame;
        const k = `${f.functionName || '(anon)'} (${f.url.split('/').pop()}:${f.lineNumber + 1})`;
        self.set(k, (self.get(k) || 0) + d); tot += d;
      }
      const idle = [...self].filter(([k]) => /^\((idle|program)\)/.test(k)).reduce((a, [, d]) => a + d, 0);
      if (tot - idle < 0.2 * tot) continue;    // a worker that slept
      console.log(`  worker ${wurl.split('/').pop()}: ${(tot / 1e6).toFixed(1)} s sampled`);
      for (const [k, d] of [...self].sort((x, y) => y[1] - x[1]).slice(0, 14)) console.log(`    ${(100 * d / tot).toFixed(1).padStart(5)}%  ${k}`);
      // who calls the bus's read32, and with what share of its time (P6_CALLERS: a function's name)
      const want = process.env.P6_CALLERS || 'read32';
      const parent = new Map();
      for (const n of p.nodes) for (const c of n.children || []) parent.set(c, n);
      const by = new Map();
      for (let i = 0; i < p.samples.length; i++) {
        const n = nodes.get(p.samples[i]);
        if (n.callFrame.functionName !== want || !/bus\.js$/.test(n.callFrame.url)) continue;
        const q = parent.get(n.id), f = q ? q.callFrame : { functionName: '(top)', url: '', lineNumber: -1 };
        const k = `${f.functionName || '(anon)'} (${f.url.split('/').pop()}:${f.lineNumber + 1})`;
        by.set(k, (by.get(k) || 0) + (p.timeDeltas[i] || 0));
      }
      for (const [k, d] of [...by].sort((x, y) => y[1] - x[1]).slice(0, 6)) console.log(`      ${want} from ${k}: ${(100 * d / tot).toFixed(1)}%`);
    }
  } catch (e) {
    console.log(`p6-prof: ${mb} MB: ${e.message}`);
  } finally {
    b.handlers.delete(h);
    await tab.close();
  }
}
b.disconnect();
