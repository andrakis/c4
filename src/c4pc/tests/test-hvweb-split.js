// test-hvweb-split.js -- hvweb's home page as the desktop's Machines window
// (index.html with view.js and admin.js; docs/c4pc-hvweb.md "The page") under
// node, no browser, in a DOM of its own: the machines down the left, the one
// chosen highlighted; a click on another switches the screen beside them
// (the stream shown closed, one opened for the new id, keys and mouse to it
// from then on, one stream open at a time); /view?id=N opens the page with N
// chosen; the control machine has no Start/Stop buttons.
// Prints "  ok    ..." and "  FAIL  ..." lines; exit 1 on a failure.
'use strict';
const path = require('path');
const DIR = path.join(__dirname, '../../c4ix/user/hvweb');
let fail = 0;
const ok = (c, m) => { console.log((c ? '  ok    ' : '  FAIL  ') + m); if (!c) fail = 1; };

const MACHINES = [{ id: 0, name: 'control', state: 'running' }, { id: 1, name: 'web', state: 'running' }, { id: 2, name: 'db', state: 'running' }];
const listeners = new Map();
function on(o, t, f) { if (!listeners.has(o)) listeners.set(o, {}); (listeners.get(o)[t] = listeners.get(o)[t] || []).push(f); }
function fire(o, t, e) { ((listeners.get(o) || {})[t] || []).forEach((f) => f(Object.assign({ preventDefault() {} }, e || {}))); }
let doc;
function el(id, tag) {
  const x = {
    id, tag: tag || 'div', style: {}, hidden: false, className: '', children: [], own: '', value: '', dataset: {},
    classList: { toggle(c, v) { x.className = v ? c : ''; } },
    addEventListener(t, f) { on(x, t, f); }, focus() { doc.activeElement = x; },
    get firstChild() { return x.children[0] || null; },
    appendChild(c) { x.children.push(c); return c; }, removeChild(c) { x.children.splice(x.children.indexOf(c), 1); return c; },
    get textContent() { return x.children.length ? x.children.map((c) => c.textContent).join('') : x.own; },
    set textContent(t) { x.children = []; x.own = t; x.rows = []; },
    querySelector() { return null; },
    rows: [],
    insertRow() { const r = el('', 'tr'); r.cells = []; r.insertCell = () => { const c = el('', 'td'); r.cells.push(c); return c; }; x.rows.push(r); return r; },
  };
  return x;
}
let sockets, store, loc, els;
function load(search) {
  els = {};
  const g = (id, tag) => (els[id] = els[id] || el(id, tag));
  const cv = g('screen', 'canvas'); cv.width = 640; cv.height = 400;
  cv.getContext = () => ({ createImageData: (w, h) => ({ width: w, height: h, data: new Uint8ClampedArray(w * h * 4) }), putImageData() {} });
  cv.getBoundingClientRect = () => ({ left: 360, top: 120, width: 640, height: 400 });
  const tx = g('text'); tx.hidden = true;
  Object.defineProperty(tx, 'offsetWidth', { get: () => 650 }); Object.defineProperty(tx, 'offsetHeight', { get: () => 470 });
  const stage = g('stage'); stage.clientWidth = 1500; stage.getBoundingClientRect = () => ({ top: 120 });
  g('scale', 'select');
  const hint = el('hint'); hint.offsetHeight = 20;
  // the tabs and buttons admin.js finds by selector
  const mtabs = ['display', 'summary', 'settings', 'mlogs'].map((t) => { const b = el('', 'button'); b.dataset.mtab = t; return b; });
  const mbv = ['up', 'stop', 'stop -f', 'pause', 'resume'].map((v) => { const b = el('', 'button'); b.dataset.v = v; return b; });
  const nav = ['machines', 'networks', 'logs', 'host'].map((t) => { const b = el('', 'button'); b.dataset.tab = t; return b; });
  const sections = ['machines', 'networks', 'logs', 'host'].map((t) => g(t, 'section'));
  const all = { 'nav button[data-tab]': nav, 'main section': sections, '#mtabs button': mtabs, '#mbtns button[data-v]': mbv };
  doc = {
    activeElement: null, fullscreenElement: null, pointerLockElement: null,
    getElementById: (id) => g(id),
    querySelector: (q) => (q === '.hint' ? hint : q === '#mlist tbody' ? g('tbody', 'tbody') : g(q.replace(/^#/, ''))),
    querySelectorAll: (q) => all[q] || [],
    createElement: (t) => el('', t), addEventListener(t, f) { on(doc, t, f); },
  };
  sockets = []; store = {};
  loc = { search, protocol: 'http:', host: 'h:8080', href: 'http://h:8080/' + search };
  const put = (k, v) => Object.defineProperty(global, k, { value: v, configurable: true, writable: true });
  const W = { innerWidth: 1920, innerHeight: 1080, devicePixelRatio: 1, addEventListener(t, f) { on(W, t, f); }, getSelection: () => '' };
  put('document', doc); put('window', W); put('location', loc);
  put('localStorage', { getItem: (k) => (k in store ? store[k] : null), setItem: (k, v) => { store[k] = String(v); } });
  put('navigator', {});
  const WS = function (url) { this.url = url; this.sent = []; this.readyState = 1; this.closed = false; sockets.push(this); };
  WS.prototype.send = function (b) { this.sent.push(Array.from(b)); };
  WS.prototype.close = function () { this.closed = true; this.readyState = 3; };
  put('WebSocket', WS);
  put('fetch', (u) => {
    const body = u === '/api/machines' ? MACHINES : /^\/api\/info/.test(u) ? { status: 0, output: 'mb 256\ncpus 1\n' } : { status: 0, output: '' };
    return Promise.resolve({ status: 200, json: () => Promise.resolve(body) });
  });
  put('setInterval', () => 0); put('setTimeout', () => 0); put('clearTimeout', () => {});
  put('requestAnimationFrame', () => {}); put('confirm', () => false); put('prompt', () => null);
  for (const f of ['view.js', 'admin.js']) { delete require.cache[require.resolve(path.join(DIR, f))]; }
  // view.js's HV is a global of the page in a browser (a top-level var); here, as one
  put('HV', require(path.join(DIR, 'view.js'))); require(path.join(DIR, 'admin.js'));
  return { cv, tx };
}
const tick = () => new Promise((res) => setImmediate(res));
const settle = async () => { for (let k = 0; k < 6; k++) await tick(); };
const rows = () => els.tbody.rows;
const keyOf = (s) => s.filter((m) => m[0] === 1);   // HV.key's messages

(async () => {
  let { cv } = load('');
  await settle();
  ok(sockets.length === 1 && sockets[0].url === 'ws://h:8080/ws?id=0&text=1', `the page opens the control machine's screen first: ${sockets.map((s) => s.url)}`);
  ok(rows().length === 3 && rows().map((r) => r.cells[0].textContent).join(',') === 'control,web,db', `the machines down the left: ${rows().map((r) => r.cells[0].textContent)}`);
  ok(rows()[0].className === 'sel' && rows()[1].className === '', 'the control machine chosen, highlighted');
  ok(rows()[1].cells[2].textContent === '256' && rows()[1].cells[3].textContent === '1', `each one's MB and CPUs from its INFO (${rows()[1].cells[2].textContent}, ${rows()[1].cells[3].textContent})`);
  ok(els.mbtns.hidden === true, "the control machine: no Start/Stop buttons (its are its GRUB entry's)");

  // a click on web: the screen switches, no page load
  const first = sockets[0];
  rows()[1].onclick();
  await settle();
  ok(first.closed, 'a click on web: the control machine\'s stream closed');
  ok(sockets.length === 2 && sockets[1].url === 'ws://h:8080/ws?id=1&text=1', `... a stream opened for web's id: ${sockets[1] && sockets[1].url}`);
  ok(sockets.filter((s) => !s.closed).length === 1, 'one stream open at a time');
  ok(els.dname.textContent === 'web' && els.mbtns.hidden === false, `web's name and its buttons on the right (${els.dname.textContent})`);
  ok(rows()[1].className === 'sel' && rows()[0].className === '', 'web highlighted in the list now');
  ok(doc.activeElement === cv, 'the keyboard\'s focus on its screen');
  const before = first.sent.length;
  fire(cv, 'keydown', { keyCode: 65, key: 'a', shiftKey: false, ctrlKey: false, altKey: false });
  ok(keyOf(sockets[1].sent).length === 1 && first.sent.length === before, 'a key typed: to web, not to the control machine');
  sockets[1].onopen && sockets[1].onopen();
  // the same one again: nothing new
  rows()[1].onclick();
  await settle();
  ok(sockets.length === 2 && !sockets[1].closed, 'a click on the one shown: its stream kept, none new');
  // and on to db
  rows()[2].onclick();
  await settle();
  ok(sockets[1].closed && sockets.length === 3 && sockets[2].url === 'ws://h:8080/ws?id=2&text=1', `then db: web's closed, db's opened (${sockets[2] && sockets[2].url})`);
  ok(sockets.filter((s) => !s.closed).length === 1, '... still one open');

  // /view?id=2: the page with db chosen
  ({ cv } = load('?id=2'));
  await settle();
  ok(sockets.length === 1 && sockets[0].url === 'ws://h:8080/ws?id=2&text=1', `/view?id=2: db's screen at once (${sockets.map((s) => s.url)})`);
  ok(rows()[2].className === 'sel' && els.dname.textContent === 'db', `... db chosen in the list (${els.dname.textContent})`);
  // the page's layout (index.html as text, 2026-12-30): the machine chosen and its
  // tabs in the page's tab row, its power and the screen's keys in one bar, the
  // console's line in Summary rather than under the screen; hidden stays hidden
  const fs = require('fs');
  const html = fs.readFileSync(path.join(DIR, 'index.html'), 'utf8'), css = fs.readFileSync(path.join(DIR, 'hvweb.css'), 'utf8');
  const nav = (html.match(/<nav>[\s\S]*?<\/nav>/) || [''])[0];
  ok(/id="mtabs"/.test(nav) && /id="name"/.test(nav) && /id="status"/.test(nav), "the machine's name, its tabs and the view's rates in the page's tab row");
  const bar = (html.match(/<div class="viewbar" id="bar">[\s\S]*?\n    <\/div>/) || [''])[0];
  ok(/id="mbtns"/.test(bar) && /id="cad"/.test(bar) && /id="scale"/.test(bar) && /id="full"/.test(bar) && (html.match(/class="viewbar"/g) || []).length === 1,
     'the power buttons and the screen\'s keys in one bar, the only one');
  const disp = (html.match(/<div id="display"[\s\S]*?<div id="summary"/) || [''])[0], summ = (html.match(/<div id="summary"[\s\S]*?<div id="settings"/) || [''])[0];
  ok(!/id="line"/.test(disp) && /id="line"/.test(summ), "the console's line in Summary, not under the screen");
  ok(/\[hidden\]\s*\{\s*display:\s*none\s*!important/.test(css), 'hidden stays hidden (the Machines section under Networks)');
  ok(/button \{ padding: 1px 6px; font-size: 11px/.test(css), 'the buttons small: 11 px, 1 px by 6 px padding');
  console.log(fail ? 'test-hvweb-split: FAILED' : 'test-hvweb-split: passed');
  process.exit(fail);
})();
