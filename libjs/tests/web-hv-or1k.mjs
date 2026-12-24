// web-hv-or1k.mjs - Linux on OpenRISC 1000 (jor1k, libjs/or1k.js) as a
// guest of the C4PC hypervisor on the page (?system=hv): on VM 0's shell,
// vm create ... linux-openrisc1000 net=lan makes one (no disk, bridged),
// vm up starts it, and its console reaches c4pc's log (vm log), its
// counters and card vm info. It leases an address from the relay as jor1k
// does and pings the relay; its framebuffer makes its screen a display,
// with a thumbnail; it is attached and Ctrl+Alt+Home comes back. A second
// one, made with no net= (nat, vm create's default for every system), is a
// port on the switch behind the router at 10.4.0.N+1: VM 0 pings it, and it
// pings VM 0 by name (its /etc/hosts) and the relay through the router.
// vm stop shuts Linux down (poweroff) and leaves it halted. Over CDP, in a
// tab of its own in one of the user's Chromes (cdp.mjs), against a page
// served from this tree, cross-origin isolated, with the sysroot linked at
// libjs/or1k/sysroot (libjs/or1k/README.md):
//
//   node libjs/serve.mjs PORT --isolate &
//   node libjs/tests/web-hv-or1k.mjs http://127.0.0.1:9224 https://PORT.code.home.stargazer.onl [QUERY [SHOTS]]
//
// QUERY is added to the page's (&relay=/relay: serve.mjs's websockproxy).
// SHOTS: a directory for screenshots. The PC disk is erased first.

import { Browser } from './cdp.mjs';
import { writeFileSync, mkdirSync } from 'node:fs';

const [cdp = 'http://127.0.0.1:9224', base = 'http://127.0.0.1:8512', extra = '', shots = ''] = process.argv.slice(2);
let fail = 0;
const ok = (what, cond, more = '') => {
  console.log(`web-hv-or1k: ${what} ${cond ? 'OK' : 'FAILED'}${!cond && more ? '\n  ' + String(more).slice(-1500) : ''}`);
  if (!cond) fail = 1;
  return cond;
};
const sleep = ms => new Promise(r => setTimeout(r, ms));
if (shots) mkdirSync(shots, { recursive: true });

const b = await Browser.connect(cdp);
console.log(`web-hv-or1k: ${b.version}`);
let tab = null;
const t0 = Date.now();
const at = () => `${((Date.now() - t0) / 1000).toFixed(0)} s`;
try {
  tab = await b.newTab(false);
  await tab.goto(`${base}/libjs/web/?system=hv&persist=0&pcdisk=erase${extra}`);
  if (!ok('the page loaded', await tab.waitFor('!!window.c4m && !!window.c4hv', 60000), await tab.eval('location.href'))) throw new Error('no page');
  await tab.eval(`window.__out = ''; const td = new TextDecoder();
    window.c4m.on('out', b => { window.__out += td.decode(new Uint8Array(b), { stream: true }); })`);
  await tab.send('Page.bringToFront');
  const out = () => tab.eval('window.__out');
  const until = async (re, n = 240) => {
    let t = '';
    for (let i = 0; i < n && !re.test(t); i++) { await sleep(250); t = await out(); }
    return t;
  };
  const run = async (line, re = /\$ $|# $/, n = 80) => {
    await tab.eval(`window.__out = ''; window.c4m.write(${JSON.stringify(line + '\n')})`);
    return until(re, n);
  };
  // c4pc's log until RE is in it (the guests' consoles are there, "vmN NAME: ...")
  const logUntil = async (re, secs) => {
    let t = '';
    for (let i = 0; i < secs / 2 && !re.test(t); i++) { await sleep(2000); t = await run('vm log', /\$ $|# $/, 40); }
    return t;
  };
  const shot = async name => { if (shots) { writeFileSync(`${shots}/${name}.png`, await tab.screenshot()); console.log(`web-hv-or1k: ${shots}/${name}.png`); } };

  let t = await until(/vm: \/vm is the PC's disk/, 2400);
  ok(`VM 0 is up, /vm on the PC disk (${at()})`, /vm: \/vm is the PC's disk/.test(t), t);
  await until(/desktop: running on the display/, 2400);
  await tab.eval('window.c4m.signal(2)');
  await sleep(1000);

  // ---- a Linux machine, bridged onto the relay (net=lan) ----
  t = await run('vm create lin 64 16 linux-openrisc1000 net=lan', /made:|not a system|only libjs/, 200);
  ok('vm create lin ... linux-openrisc1000 net=lan: made, with no disk', /made: Linux on OpenRISC 1000 \(jor1k\)/.test(t) && /no disk of its own/.test(t), t);
  t = await run('cat /vm/lin/vm.cfg');
  ok("its vm.cfg: the host's system, bridged", /kernel host:linux-openrisc1000/.test(t) && /^net lan\r?$/m.test(t) && !/^disk /m.test(t), t);
  t = await run('vm up lin', /vm 1: lin up|did not|not/, 200);
  ok('vm up lin', /vm 1: lin up, 64 MB/.test(t), t);
  // (c4pc's log takes a guest's console a line at a time: the prompt, with
  // no newline after it, is not there yet; the line before it, the profile's, is)
  const BOOTED = /can exit most programs/;
  t = await logUntil(new RegExp(`vm1 lin: .*${BOOTED.source}`), 120);
  ok(`its console in c4pc's log: Linux booted to its login shell (${at()})`, /vm1 lin: Linux version 4\.1\.0/.test(t) && BOOTED.test(t), t.slice(-1500));
  await run('vm send lin uname -m', /\$ $|# $/, 8);
  t = await logUntil(/vm1 lin: openrisc/, 20);
  ok('vm send: uname -m answers openrisc', /vm1 lin: openrisc/.test(t), t.slice(-800));
  let info = '';
  for (let i = 0; i < 30 && !/netip 10\.5\./.test(info); i++) { await sleep(2000); info = await run('vm info lin', /\$ $|# $/, 40); }
  ok('vm info lin: running, a text screen, its own CPU counted', /state running/.test(info) && /screen text/.test(info) && /cpu0 [1-9]/.test(info), info);
  ok('bridged: the guest leased its own address from the relay (netip 10.5.x.x)', /netip 10\.5\.\d+\.\d+/.test(info) && /net [1-9]\d* [1-9]/.test(info), info);
  await run('vm send lin ping -c 2 10.5.0.1', /\$ $|# $/, 8);
  t = await logUntil(/vm1 lin: .*packet loss/, 30);
  ok('it pings the relay (10.5.0.1)', /vm1 lin: 2 packets transmitted, 2 (packets )?received/.test(t), t.slice(-800));
  // its framebuffer: the screen a display, and a thumbnail of it
  // (typed at its console from the page: on VM 0's shell, vm send's '>' would be VM 0's)
  await tab.eval(`window.c4hv.guests.get(1).vm.write('head -c 200000 /dev/urandom > /dev/fb0\\n')`);
  ok('its framebuffer drawn: its screen a display', await tab.waitFor('window.c4hv.screenOf(1) === 2', 30000));
  await sleep(2500);
  const thumb = await tab.eval('(() => { const s = window.c4hv; return s.sab ? new Int32Array(s.sab, 4096 + 1 * 1310720, 64)[7] : 0; })()');
  ok('its thumbnail in its slot (THUMB)', thumb > 0, thumb);
  await shot('vm0-with-linux');
  await run('vm attach lin', /\$ $|# $/, 8);
  ok('vm attach lin: its screen on the page', await tab.waitFor('window.c4hv.shown === 1', 5000));
  await sleep(2000);
  await shot('linux-attached');
  await tab.send('Input.dispatchKeyEvent', { type: 'rawKeyDown', modifiers: 3, key: 'Home', code: 'Home', windowsVirtualKeyCode: 36 });
  await tab.send('Input.dispatchKeyEvent', { type: 'keyUp', modifiers: 3, key: 'Home', code: 'Home', windowsVirtualKeyCode: 36 });
  ok('Ctrl+Alt+Home: VM 0 again', await tab.waitFor('window.c4hv.shown === 0', 5000));
  const shown = await tab.eval(`[...document.querySelectorAll('.hv-term')].filter(e => e.getClientRects().length).length`);
  ok(`... and no guest's console on the page beside VM 0's (${shown} shown)`, shown === 0);

  // ---- a second, behind the router (nat: vm create's default) ----
  await run('vm create nat1 64 0 linux-openrisc1000', /made:|not/, 200);
  t = await run('cat /vm/nat1/vm.cfg');
  ok('vm create nat1 with no net=: on nat (no net line in its vm.cfg)', /kernel host:linux-openrisc1000/.test(t) && !/^net /m.test(t), t);
  t = await run('vm up nat1', /vm 2: nat1 up|did not|not/, 200);
  ok('vm up nat1 (two Linux machines at once)', /vm 2: nat1 up/.test(t), t);
  t = await logUntil(new RegExp(`vm2 nat1: .*${BOOTED.source}`), 120);
  ok('nat1 booted to its login shell', new RegExp(`vm2 nat1: .*${BOOTED.source}`).test(t), t.slice(-800));
  t = await run('ping -c 2 10.4.0.3', /packet loss/, 120);
  ok('VM 0 pings nat1 at 10.4.0.3 (its address written into its /etc)', /2 received/.test(t), t);
  await run('vm send nat1 ping -c 2 10.4.0.1', /\$ $|# $/, 8);
  t = await logUntil(/vm2 nat1: .*packet loss/, 30);
  ok('nat1 pings VM 0', /vm2 nat1: 2 packets transmitted, 2 (packets )?received/.test(t), t.slice(-800));
  await run('vm send nat1 ping -c 2 control', /\$ $|# $/, 8);
  t = await logUntil(/vm2 nat1: .*PING control[^]*packet loss/, 30);
  ok("... by its name, control (nat1's /etc/hosts: the switch's machines)", /vm2 nat1: PING control \(10\.4\.0\.1\)/.test(t) && /vm2 nat1: 2 packets transmitted, 2 (packets )?received/.test(t.slice(t.lastIndexOf('PING control'))), t.slice(-800));
  await run('vm send nat1 ping -c 2 10.5.0.1', /\$ $|# $/, 8);
  t = await logUntil(/vm2 nat1: .*PING 10\.5\.0\.1[^]*packet loss/, 30);
  ok("nat1 pings the relay (10.5.0.1) through the router's NAT", /vm2 nat1: 2 packets transmitted, 2 (packets )?received[^]*$/.test(t.slice(t.lastIndexOf('PING 10.5.0.1'))), t.slice(-800));

  // ---- vm stop: Linux shut down, the machine halted ----
  await run('vm stop lin', /\$ $|# $/, 40);
  for (let i = 0; i < 25 && !/state halted/.test(info); i++) { await sleep(2000); info = await run('vm info lin', /\$ $|# $/, 40); }
  ok('vm stop lin: Linux powered off, the machine halted', /state halted/.test(info), info);
  t = await run('vm log', /\$ $|# $/, 40);
  ok('... after poweroff on its root console: status 0', /vm1 lin: Requesting system poweroff/.test(t) && /vm1 lin halted, status 0/.test(t), t.slice(-800));
  if (tab.errors.length) ok('no exceptions in the page', false, tab.errors.join('\n'));
} finally {
  if (tab) await tab.close();
  b.disconnect();
}
console.log(fail ? `web-hv-or1k: FAILED (${at()})` : `web-hv-or1k: passed (${at()})`);
process.exit(fail);
