// web-or1k.mjs - the page's Linux on OpenRISC 1000 (?system=linux-openrisc1000,
// libjs/or1k.js: jor1k's machine in a Worker, its sysroot beside the page).
// It boots to a shell on its console, runs a command or two, draws on its
// framebuffer, takes an upload into /home/user and hands /home/user back as
// a tar, and pauses; Doom (prboom) plays its demo on the framebuffer and
// opens its menu on Escape, typed on its screen. Then, with its card on the relay (the page's default, as jor1k's):
// a DHCP lease from the relay, a ping of the relay, and (unless
// WSNET_OFFLINE=1) a page fetched from the internet. Over CDP, in a tab of
// its own in one of the user's Chromes (cdp.mjs):
//
//   ln -s ~/git/jorconsole/jor1k-sysroot libjs/or1k/sysroot   (the tree's sysroot: ignored by git)
//   node libjs/serve.mjs PORT --isolate &
//   node libjs/tests/web-or1k.mjs http://127.0.0.1:9224 https://PORT.code.home.stargazer.onl [QUERY]
//
// QUERY is added to the page's: &relay=/relay for the page's own server's
// websockproxy (serve.mjs: 127.0.0.1:8086, docker c4relay).

import { Browser } from './cdp.mjs';

const [cdp = 'http://127.0.0.1:9224', base = 'http://127.0.0.1:8512', extra = ''] = process.argv.slice(2);
const online = !process.env.WSNET_OFFLINE;
let fail = 0;
const ok = (what, cond, more = '') => {
  console.log(`web-or1k: ${what} ${cond ? 'OK' : 'FAILED'}${!cond && more ? '\n  ' + String(more).slice(-1200) : ''}`);
  if (!cond) fail = 1;
  return cond;
};
const sleep = ms => new Promise(r => setTimeout(r, ms));
const PROMPT = /\$ $/;

const b = await Browser.connect(cdp);
console.log(`web-or1k: ${b.version}`);
const tabs = [];
try {
  const boot = async q => {
    const tab = await b.newTab(false);
    tabs.push(tab);
    await tab.goto(`${base}/libjs/web/?system=linux-openrisc1000&persist=0${q}${extra}`);
    if (!ok(`the page (${q || 'its defaults'}) loaded`, await tab.waitFor('!!window.c4m', 30000), await tab.eval('location.href'))) throw new Error('no page');
    await tab.eval(`window.__out = ''; window.__dl = null; const td = new TextDecoder();
      window.c4m.on('out', b => { window.__out += td.decode(new Uint8Array(b), { stream: true }); });
      window.c4m.on('download', d => { window.__dl = { name: d.name, n: d.bytes.length, text: td.decode(d.bytes.slice(0, 65536)) }; })`);
    await tab.send('Page.bringToFront');
    return tab;
  };
  const out = tab => tab.eval('window.__out.replace(/\\r/g, "")');
  const until = async (tab, re, n = 240) => {
    let t = '';
    for (let i = 0; i < n && !re.test(t); i++) { await sleep(250); t = await out(tab); }
    return t;
  };
  const run = async (tab, line, re = PROMPT, n = 240) => {
    await tab.eval(`window.__out = ''; window.c4m.write(${JSON.stringify(line + '\n')})`);
    return until(tab, re, n);
  };

  // ---- M1: the machine on its own (no card) ----
  const t0 = Date.now();
  const a = await boot('&net=0');
  let t = await until(a, /Linux version[\s\S]*\$ $/, 480);
  ok(`it boots to a shell (${((Date.now() - t0) / 1000).toFixed(1)} s)`, /Linux version 4\.1\.0/.test(t) && PROMPT.test(t), t);
  ok('init read the page\'s /etc/emulator_info: 80x24, no network', /Setting terminal to 80 x 24/.test(t) && /Skipping network/.test(t), t);
  t = await run(a, 'uname -m; echo sum-$((6*7))');
  ok('uname -m says openrisc; the shell does sums', /openrisc/.test(t) && /sum-42/.test(t), t);
  t = await run(a, 'cat /proc/cpuinfo | head -3');
  ok('/proc/cpuinfo: OpenRISC', /cpu\s*: OpenRISC/.test(t), t);
  const st = await a.eval('JSON.stringify(window.c4m.status)');
  ok('the status says running, with its speed', /"state":"running"/.test(st) && /"ips":\d+/.test(st), st);
  // the console is jor1k's terminal on a canvas in the terminal's pane
  ok('the console is a canvas in the terminal pane', await a.eval(`!!document.querySelector('#terminal > canvas.or1k-tty')`));
  // the framebuffer: random bytes on /dev/fb0 reach the page's canvas
  t = await run(a, 'head -c 200000 /dev/urandom > /dev/fb0; echo fb-done', /fb-done\n[\s\S]*\$ $/);
  await sleep(1500);
  const lit = await a.eval(`(() => { const c = document.getElementById('display'); const d = c.getContext('2d').getImageData(0, 0, c.width, 64).data;
    let n = 0; for (let i = 0; i < d.length; i += 4) if (d[i] | d[i + 1] | d[i + 2]) n++; return [c.width, c.height, n, !!window.c4m.fbUsed]; })()`);
  ok(`the framebuffer reaches the display: 640x400, lit pixels (${lit[2]})`, lit[0] === 640 && lit[1] === 400 && lit[2] > 1000 && lit[3], JSON.stringify(lit));
  // an upload into /home/user, and /home/user back as a tar
  await a.eval(`window.c4m.upload('c4/hello.txt', new TextEncoder().encode('hello from the page\\n'))`);
  await sleep(500);
  t = await run(a, 'cat ~/c4/hello.txt');
  ok('an upload lands in /home/user (~/c4/hello.txt)', /hello from the page/.test(t), t);
  await run(a, 'echo made-here > ~/made.txt');
  await a.eval('window.c4m.downloadHome()');
  await a.waitFor('!!window.__dl', 20000);
  const dl = await a.eval('window.__dl');
  ok('Download home hands over /home/user as a tar, with both files', !!dl && /\.tar$/.test(dl.name) && /made\.txt/.test(dl.text) && /hello\.txt/.test(dl.text) && /made-here/.test(dl.text), JSON.stringify(dl && { name: dl.name, n: dl.n }));
  // Pause holds the machine; Resume runs it again
  await a.eval('window.c4m.pause()');
  await a.eval(`window.__out = ''; window.c4m.write('echo after-pause\\n')`);
  await sleep(2000);
  ok('paused, it runs nothing', !/after-pause\n/.test(await out(a)), await out(a));
  await a.eval('window.c4m.resume()');
  t = await until(a, /after-pause\n[\s\S]*\$ $/, 80);
  ok('resumed, it runs again', /after-pause\n/.test(t), t);

  // ---- Doom on its framebuffer, and keys to it (the keyboard device, while
  // the screen has the focus): Escape brings up its menu, the red of
  // NEW GAME ... QUIT GAME where the demo had little ----
  t = await run(a, 'prboom -height 400', /G_DoPlayDemo/, 480);
  ok('prboom starts on the framebuffer and plays its demo', /I_SetRes: Using resolution 640x400/.test(t) && /G_DoPlayDemo/.test(t), t);
  await sleep(4000);
  const red = () => a.eval(`(() => { const d = document.getElementById('display').getContext('2d').getImageData(190, 120, 240, 190).data;
    let n = 0; for (let i = 0; i < d.length; i += 4) if (d[i] > 150 && d[i + 1] < 70 && d[i + 2] < 70) n++; return n; })()`);
  const before = await red();
  const at = await a.eval(`(() => { const r = document.getElementById('display').getBoundingClientRect(); return [r.left + r.width / 2, r.top + r.height / 2]; })()`);
  await a.send('Input.dispatchMouseEvent', { type: 'mousePressed', x: at[0], y: at[1], button: 'left', clickCount: 1 });
  await a.send('Input.dispatchMouseEvent', { type: 'mouseReleased', x: at[0], y: at[1], button: 'left', clickCount: 1 });
  ok('a click gives the screen the focus', await a.eval(`document.activeElement && document.activeElement.id === 'display'`));
  await a.send('Input.dispatchKeyEvent', { type: 'rawKeyDown', key: 'Escape', code: 'Escape', windowsVirtualKeyCode: 27 });
  await sleep(150);
  await a.send('Input.dispatchKeyEvent', { type: 'keyUp', key: 'Escape', code: 'Escape', windowsVirtualKeyCode: 27 });
  await sleep(2500);
  const after = await red();
  ok(`Escape on its screen brings up Doom's menu (red pixels where it draws: ${before} -> ${after})`, after > 4000 && after > 3 * before);

  // ---- M2: the card on the relay, jor1k's way: the guest's own DHCP lease ----
  const r = await boot('');
  t = await until(r, /Linux version[\s\S]*\$ $/, 480);
  ok('with its card on the relay, it boots to a shell', PROMPT.test(t), t);
  t = await run(r, '/sbin/ifconfig eth0', PROMPT);
  ok('udhcpc leased eth0 an address from the relay (10.5/16)', /inet addr:10\.5\.\d+\.\d+/.test(t), t);
  t = await run(r, 'ping -c 2 10.5.0.1', /packet loss[\s\S]*\$ $/, 120);
  ok('it pings the relay (10.5.0.1)', /2 packets transmitted, 2 (packets )?received/.test(t), t);
  if (online) {
    // (curl -4: the kernel has no IPv6, and busybox wget gives up on example.com's AAAA)
    t = await run(r, 'curl -4 -s -m 60 http://example.com/ | head -5; echo curl-done', /curl-done\n[\s\S]*\$ $/, 600);
    ok('curl fetches http://example.com/ through the relay (DNS, TCP, NAT)', /<title>[^<]+<\/title>/i.test(t) || /<!doctype html>/i.test(t), t);
  }
} catch (e) {
  ok(`the test ran (${e.message})`, false);
} finally {
  for (const tab of tabs) await tab.close().catch(() => {});
  b.disconnect();
}
console.log(fail ? 'web-or1k: FAILED' : 'web-or1k: all passed');
process.exit(fail);
