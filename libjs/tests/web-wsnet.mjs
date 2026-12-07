// web-wsnet.mjs - the page's network on a relay (net.js RelayPort,
// docs/c4pc-network.md "libjs on a relay"): C4IX's page with no ?net has a
// card on the relay, wss://relay.jaithe.dev/ by default. It boots to its
// desktop, leases an address by DHCP, and on the console's shell (top runs
// there: Ctrl-C it) pings its gateway and the internet, looks a name up and
// fetches a page over HTTP. Then ?net=0: no card, loopback alone. Over CDP,
// in a tab of its own in one of the user's Chromes (cdp.mjs), against a
// page served from this tree:
//
//   node libjs/serve.mjs PORT &
//   node libjs/tests/web-wsnet.mjs http://127.0.0.1:9224 https://PORT.code.home.stargazer.onl [QUERY]
//
// QUERY is added to the page's: &relay=/relay for the page's own server's
// (serve.mjs, to the websockproxy on 127.0.0.1:8086:
//   docker run -d --restart unless-stopped --privileged -p 127.0.0.1:8086:80 \
//     --name c4relay benjamincburns/jor1k-relay:latest
// ), &parallel, ... Every boot is ?persist=0, so it leaves nothing in the
// page's store. The internet's checks need the relay to reach it
// (WSNET_OFFLINE=1 leaves them out).

import { Browser } from './cdp.mjs';

const [cdp = 'http://127.0.0.1:9224', base = 'http://127.0.0.1:8512', extra = ''] = process.argv.slice(2);
const online = !process.env.WSNET_OFFLINE;
let fail = 0;
const ok = (what, cond, more = '') => {
  console.log(`web-wsnet: ${what} ${cond ? 'OK' : 'FAILED'}${!cond && more ? '\n  ' + String(more).slice(-1200) : ''}`);
  if (!cond) fail = 1;
  return cond;
};
const sleep = ms => new Promise(r => setTimeout(r, ms));
// the shell's prompt again after what a line wrote (C4IX's sh has no ';')
const DONE = /c4ix@c4ix:[^\n]*\$ $/;

const b = await Browser.connect(cdp);
console.log(`web-wsnet: ${b.version}`);
const tabs = [];
try {
  const boot = async q => {
    const tab = await b.newTab(false);
    tabs.push(tab);
    await tab.goto(`${base}/libjs/web/?system=c4ix&persist=0${q}${extra}`);
    if (!ok(`the page (${q || 'no ?net'}) loaded`, await tab.waitFor('!!window.c4m', 30000), await tab.eval('location.href'))) throw new Error('no page');
    await tab.eval(`window.__out = ''; const td = new TextDecoder();
      window.c4m.on('out', b => { window.__out += td.decode(new Uint8Array(b), { stream: true }); })`);
    await tab.send('Page.bringToFront');
    return tab;
  };
  const out = tab => tab.eval('window.__out');
  const until = async (tab, re, n = 240) => {
    let t = '';
    for (let i = 0; i < n && !re.test(t); i++) { await sleep(250); t = await out(tab); }
    return t;
  };
  // a line typed on the console; RE what ends its output
  const run = async (tab, line, re, n) => {
    await tab.eval(`window.__out = ''; window.c4m.write(${JSON.stringify(line + '\n')})`);
    return until(tab, re, n);
  };

  const a = await boot('');
  let t = await until(a, /desktop: running on the display/, 1200);
  ok('the desktop is up', /desktop: running on the display/.test(t), t);
  ok('the kernel found the card: a MAC of its own', /net0: c4net, MAC 02:c4:/.test(t), t);
  await a.eval('window.c4m.signal(2)');
  await sleep(1000);
  t = await run(a, 'dmesg', DONE, 120);
  ok('it leased an address: 10.5/16, gateway and DNS 10.5.0.1', /net0: c4net, MAC 02:c4:[0-9a-f:]+, 10\.5\.\d+\.\d+\/16/.test(t) && /gateway 10\.5\.0\.1, DNS 10\.5\.0\.1/.test(t), t);
  t = await run(a, 'ifconfig', /RX packets/);
  ok('ifconfig says the address', /inet 10\.5\.\d+\.\d+/.test(t), t);
  t = await run(a, 'ping -c 2 10.5.0.1', /packet loss/, 120);
  ok('it pings the relay (10.5.0.1)', /2 packets transmitted, 2 received/.test(t), t);
  if (online) {
    t = await run(a, 'ping -c 2 8.8.8.8', /packet loss/, 120);
    ok('it pings the internet (8.8.8.8) through the relay\'s NAT', /2 received/.test(t), t);
    t = await run(a, 'nslookup example.com', DONE, 120);
    ok('nslookup example.com answers, from the relay\'s DNS', /Server: +10\.5\.0\.1/.test(t) && /Address: \d+\.\d+\.\d+\.\d+/.test(t), t);
    t = await run(a, 'busybox wget -O - http://example.com/', DONE, 240);
    ok('Busybox\'s wget fetches http://example.com/ (DNS, TCP, NAT)', /<title>[^<]+<\/title>/i.test(t) && /written to stdout/.test(t), t);
  }
  for (const tab of tabs) if (tab.errors.length) ok('no exceptions in the page', false, tab.errors.join('\n'));
  await a.close(); tabs.length = 0;

  const c = await boot('&net=0');
  t = await until(c, /desktop: running on the display/, 1200);
  ok('?net=0: the desktop is up with no card', /desktop: running on the display/.test(t) && !/net0: c4net/.test(t), t);
  await c.eval('window.c4m.signal(2)');
  await sleep(1000);
  t = await run(c, 'ping -c 1 127.0.0.1', /packet loss/, 120);
  ok('?net=0: loopback still answers', /1 received/.test(t), t);
} finally {
  for (const tab of tabs) await tab.close();
  b.disconnect();
}
console.log(fail ? 'web-wsnet: FAILED' : 'web-wsnet: passed');
process.exit(fail);
