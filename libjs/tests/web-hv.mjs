// web-hv.mjs - the C4PC hypervisor on the page (docs/c4pc-hypervisor.md,
// "In the browser"): ?system=hv boots C4IX as VM 0 on two CPUs with the PC
// disk (OPFS, erased first); on its console's shell vm makes and starts a
// text guest and a desktop guest, each on threads of its own; one is typed
// at and pings VM 0, and is moved onto a network of its own (lab) and
// back; the desktop guest is attached (its screen on the
// page, Full Screen's bar over it) and Ctrl+Alt+Home comes back; Machines'
// view of g (vm view g: VM 0's display draws g's screen, keys typed on
// the page reach g through it, vm keys too); an image over the cap is refused;
// and after a reload /vm and its machines are still there. Over CDP, in a
// tab of its own in one of the user's Chromes (cdp.mjs), against a page
// served from this tree, cross-origin isolated:
//
//   node libjs/serve.mjs PORT --isolate &
//   node libjs/tests/web-hv.mjs http://127.0.0.1:9224 https://PORT.code.home.stargazer.onl [SHOTS]
//
// SHOTS: a directory for screenshots (VM 0's desktop with Machines, the
// attached guest's). VM 0's own files are ?persist=0; the PC disk is left
// as the run left it (?pcdisk=erase on the next).

import { Browser } from './cdp.mjs';
import { writeFileSync, mkdirSync } from 'node:fs';

const [cdp = 'http://127.0.0.1:9224', base = 'http://127.0.0.1:8512', shots = ''] = process.argv.slice(2);
let fail = 0;
const ok = (what, cond, extra = '') => {
  console.log(`web-hv: ${what} ${cond ? 'OK' : 'FAILED'}${!cond && extra ? '\n  ' + String(extra).slice(-1200) : ''}`);
  if (!cond) fail = 1;
  return cond;
};
const sleep = ms => new Promise(r => setTimeout(r, ms));
if (shots) mkdirSync(shots, { recursive: true });

const b = await Browser.connect(cdp);
console.log(`web-hv: ${b.version}`);
let tab = null;
const t0 = Date.now();
const at = () => `${((Date.now() - t0) / 1000).toFixed(0)} s`;
try {
  tab = await b.newTab(false);
  const load = async q => {
    await tab.goto(`${base}/libjs/web/?system=hv&persist=0${q}`);
    if (!ok('the page loaded', await tab.waitFor('!!window.c4m && !!window.c4hv', 60000), await tab.eval('location.href + " " + document.getElementById("status").textContent'))) throw new Error('no page');
    await tab.eval(`window.__out = ''; const td = new TextDecoder();
      window.c4m.on('out', b => { window.__out += td.decode(new Uint8Array(b), { stream: true }); })`);
    const pc = await tab.eval('JSON.stringify(window.c4pcdisk || null)');
    ok(`the PC disk is in OPFS (${pc})`, /"kind":"opfs"/.test(pc || ''));
  };
  const out = () => tab.eval('window.__out');
  const until = async (re, n = 240) => {
    let t = '';
    for (let i = 0; i < n && !re.test(t); i++) { await sleep(250); t = await out(); }
    return t;
  };
  const run = async (line, re, n) => {
    await tab.eval(`window.__out = ''; window.c4m.write(${JSON.stringify(line + '\n')})`);
    return until(re, n);
  };
  const shot = async name => { if (shots) { writeFileSync(`${shots}/${name}.png`, await tab.screenshot()); console.log(`web-hv: ${shots}/${name}.png`); } };

  await load('&pcdisk=erase');
  let t = await until(/desktop: running on the display/, 2400);
  ok(`VM 0's desktop is up (${at()})`, /desktop: running on the display/.test(t), t);
  ok('the hypervisor: C4I_HV (its scheme, Machines)', await tab.waitFor('window.c4hv.sab !== null', 5000));
  t = await until(/vm: \/vm is the PC's disk/, 400);
  ok("vm pcdisk: /vm on the PC disk (made the first time)", /mkfs hd0/.test(t) && /vm: \/vm is the PC's disk \(hd0\)/.test(t), t);
  await tab.eval('window.c4m.signal(2)');
  await sleep(1000);

  t = await run('vm create g 64 32 c4ix-text', /made:|at most|cannot/, 400);
  ok('vm create g: a text guest, a 32 MB disk', /made: C4IX, its text console/.test(t), t);
  t = await run('vm up g', /vm 1: g up|did not|not made/, 400);
  ok('vm up g', /vm 1: g up, 64 MB, hd0 \/vm\/g\/disk0\.img/.test(t), t);
  ok("its console on the page (it booted)", await tab.waitFor(`(window.c4hv.guests.get(1)?.term.innerText || '').includes('C4IX')`, 120000));
  t = await run('vm send g echo hi-from-g', /\$|#/, 8);
  await sleep(4000);
  t = await run('vm log', /hi-from-g|\$ $/, 40);
  ok("vm send: its answer in c4pc's log", /vm1 g: hi-from-g/.test(t), t);
  await run('vm send g ping -c 2 10.4.0.1', /\$|#/, 8);
  await sleep(6000);
  t = await run('vm log', /bytes from 10\.4\.0\.1|\$ $/, 40);
  ok('the network: g pings VM 0', /vm1 g: .*bytes from 10\.4\.0\.1/.test(t), t);
  t = await run('ping -c 2 10.4.0.254', /packet loss/, 80);
  ok('VM 0 pings the router', /2 received/.test(t), t);
  // the way out: the router's own address, leased from the relay (net.js
  // RelayPort, Dhcp), then a guest's ping to the relay's gateway through
  // NAT, and its DNS through 10.4.0.254
  let nic = null;
  for (let i = 0; i < 30 && !nic; i++) {
    t = await run('vm forward', /nat flows/, 40);
    nic = /nic (\d+\.\d+\.\d+\.\d+)\/\d+ gw (\d+\.\d+\.\d+\.\d+)/.exec(t);
    if (!nic) await sleep(1000);
  }
  if (ok(`the router leased its address from the relay${nic ? ` (${nic[1]}, gateway ${nic[2]})` : ''}`, !!nic, t)) {
    await run(`vm send g ping -c 2 ${nic[2]}`, /\$|#/, 8);
    await sleep(6000);
    t = await run('vm log', /\$ $/, 40);
    ok("the way out: g pings the relay's gateway through the router (NAT)", t.includes(`bytes from ${nic[2]}`) && /vm1 g: .*bytes from/.test(t), t);
    await run('vm send g nslookup github.com', /\$|#/, 8);
    await sleep(8000);
    t = await run('vm log', /\$ $/, 40);
    ok("... and looks up github.com through 10.4.0.254's DNS", /vm1 g: .*Address: \d+\.\d+\.\d+\.\d+/.test(t), t);
  }

  // the networks (docs/c4pc-network.md, "Networks"; hvnet.js): g moved onto
  // lab while it runs, where lab's gateway answers; then back on nat
  t = await run('vm network add lab 10.3.0.0/24', /vm: network lab|overlaps|\$ $/, 40);
  ok('vm network add lab 10.3.0.0/24', /vm: network lab: 10\.3\.0\.0\/24/.test(t), t);
  t = await run('vm net g lab', /vm: g |\$ $/, 40);
  ok('vm net g lab: moved while it runs', /vm: g on network lab/.test(t), t);
  await sleep(2000);
  await run('vm send g ping -c 2 10.3.0.254', /\$|#/, 8);
  await sleep(6000);
  t = await run('vm log', /\$ $/, 40);
  ok("... g (10.3.0.2 there) pings lab's gateway", /vm1 g: .*bytes from 10\.3\.0\.254/.test(t), t);
  await run('vm net g nat', /vm: g |\$ $/, 40);
  t = await run('vm network del lab', /vm: network lab|machines are|\$ $/, 40);
  ok('... g back on nat, lab deleted', /vm: network lab deleted/.test(t), t);

  t = await run('vm create d 192 0 c4ix', /made:|at most|cannot/, 400);
  t = await run('vm up d', /vm 2: d up|did not/, 400);
  ok('vm up d: a desktop guest', /vm 2: d up, 192 MB/.test(t), t);
  ok("its desktop drawn on its own canvas", await tab.waitFor('window.c4hv.screenOf(2) === 2', 240000), at());
  await sleep(8000);
  await shot('vm0-machines');
  t = await run('vm attach d', /\$|#/, 8);
  ok('vm attach d: its screen on the page', await tab.waitFor('window.c4hv.shown === 2', 5000));
  ok("Full Screen's bar across it: Ctrl+Alt+Home, Back to Machines", await tab.waitFor(`(() => { const b = document.querySelector('.hv-fsbar'); return !!b && b.style.display === 'flex' && b.textContent.includes('Ctrl+Alt+Home returns to Machines'); })()`, 3000));
  await sleep(3000);
  await shot('guest-d-attached');
  await tab.send('Input.dispatchKeyEvent', { type: 'rawKeyDown', modifiers: 3, key: 'Home', code: 'Home', windowsVirtualKeyCode: 36 });
  await tab.send('Input.dispatchKeyEvent', { type: 'keyUp', modifiers: 3, key: 'Home', code: 'Home', windowsVirtualKeyCode: 36 });
  ok('Ctrl+Alt+Home: VM 0 again', await tab.waitFor('window.c4hv.shown === 0', 5000));
  t = await run('vm info d', /attached/, 40);
  ok("vm info d: running, its screen a display, its thumbnail's", /state running/.test(t) && /screen display/.test(t) && /attached no/.test(t), t);
  const thumb = await tab.eval('(() => { const s = window.c4hv; return s.sab ? new Int32Array(s.sab, 4096 + 2 * 1310720, 64)[7] : 0; })()');
  ok('its thumbnail in its slot (THUMB)', thumb > 0, thumb);

  // Machines' view of g (docs/c4pc-hypervisor.md, "Machines' view")
  t = await run('vm view g', /Machines shows g|no/, 40);
  ok('vm view g', /vm: Machines shows g/.test(t), t);
  ok("VM 0's display draws g's screen in Machines (GUEST)", await tab.waitFor('(window.c4hv.viewDrawn | 0) > 0', 10000), await tab.eval('window.c4hv.viewDrawn | 0'));
  await sleep(2000);
  await shot('machines-view-g');
  await tab.eval('window.c4hv.opts.canvas && window.c4hv.opts.canvas.focus()');
  for (const c of 'echo pk') {
    const key = c === ' ' ? ' ' : c, vk = c === ' ' ? 32 : c.toUpperCase().charCodeAt(0);
    await tab.send('Input.dispatchKeyEvent', { type: 'keyDown', key, text: key, windowsVirtualKeyCode: vk });
    await tab.send('Input.dispatchKeyEvent', { type: 'keyUp', key, windowsVirtualKeyCode: vk });
  }
  await tab.send('Input.dispatchKeyEvent', { type: 'keyDown', key: 'Enter', code: 'Enter', text: '\r', windowsVirtualKeyCode: 13 });
  await tab.send('Input.dispatchKeyEvent', { type: 'keyUp', key: 'Enter', code: 'Enter', windowsVirtualKeyCode: 13 });
  await sleep(3000);
  t = await run('vm log', /vm1 g: pk|\$ $/, 40);
  ok('keys typed on the page reach g through the view (INPUT)', /vm1 g: pk/.test(t), t);
  await run('vm keys g echo vk', /\$|#/, 8);
  await sleep(3000);
  t = await run('vm log', /vm1 g: vk|\$ $/, 40);
  ok('vm keys g: typed at its screen', /vm1 g: vk/.test(t), t);

  t = await run('vm create big 64 600 c4ix-text', /at most|made/, 200);
  ok('an image over the cap is refused', /an image is 512 MB at most here/.test(t), t);
  const est = await tab.eval('navigator.storage.estimate().then(e => e.usage)');
  console.log(`web-hv: the origin's storage in use: ${(est / 1048576).toFixed(1)} MB`);

  // again: the PC disk kept /vm and its machines
  await load('');
  t = await until(/vm: \/vm is the PC's disk/, 2400);
  ok('reloaded: /vm mounted from the PC disk, not made again', /vm: \/vm is the PC's disk \(hd0\)/.test(t) && !/mkfs hd0/.test(t), t);
  await until(/desktop: running on the display/, 2400);
  await tab.eval('window.c4m.signal(2)');
  await sleep(1000);
  t = await run('ls /vm', /\$ $|# $/, 40);
  ok('... g and d still there', /\bg\b/.test(t) && /\bd\b/.test(t), t);
  await shot('vm0-after-reload');
  if (tab.errors.length) ok('no exceptions in the page', false, tab.errors.join('\n'));
} finally {
  if (tab) await tab.close();
  b.disconnect();
}
console.log(fail ? `web-hv: FAILED (${at()})` : `web-hv: passed (${at()})`);
process.exit(fail);
