// test-hvweb-scale.js -- the view's Scale menu (view.js, docs/c4pc-hvweb.md "The view")
// under node, no browser: HV.scaleFor, HV.textStep, HV.toGuest and HV.again on
// their own, then the page itself (view.js's part for view.html) in a small DOM
// of its own: the screen at Fit and at a chosen scale, the choice kept, the mouse
// through the scale, pointer lock, full screen at the largest whole step, a text
// screen's font, and the view connecting again by itself after its connection goes.
// Prints "  ok    ..." and "  FAIL  ..." lines; exit 1 on a failure.
'use strict';
const path = require('path');
const VIEW = path.join(__dirname, '../c4ix/user/hvweb/view.js');
let fail = 0;
const ok = (c, m) => { console.log((c ? '  ok    ' : '  FAIL  ') + m); if (!c) fail = 1; };
const HV = require(VIEW);

// ---- the functions ----
let s = HV.scaleFor('fit', 640, 480, 1896, 980, 1);
ok(s.k === 2 && s.cw === 1280 && s.ch === 960, `Fit: 640x480 in 1896x980 is 2x, 1280x960 (${s.k}, ${s.cw}x${s.ch})`);
s = HV.scaleFor('fit', 640, 400, 1920, 1200, 1);
ok(s.k === 3, `Fit: 640x400 in 1920x1200 is 3x, the edges included (${s.k})`);
s = HV.scaleFor('fit', 1024, 768, 1000, 700, 1);
ok(s.k === 1 && s.cw === 1024, `Fit: 1024x768 in 1000x700 stays 1x, never shrunk by a fraction (${s.k}, ${s.cw})`);
s = HV.scaleFor('fit', 640, 400, 1280, 700, 2);
ok(s.k === 3 && s.cw === 960, `Fit at a DPR of 2: whole device pixels, 3 to a pixel, 960 CSS wide (${s.k}, ${s.cw})`);
s = HV.scaleFor('1', 640, 400, 100, 100, 1.5);
ok(s.k === 2, `1x at a DPR of 1.5: 2 device pixels to a pixel, not 1.5 (${s.k})`);
s = HV.scaleFor('2', 640, 400, 100, 100, 1.5);
ok(s.k === 3 && s.cw === 1280, `2x at a DPR of 1.5: 3 device pixels, 1280 CSS wide (${s.k}, ${s.cw})`);
let whole = true, best = true;
for (const dpr of [1, 1.25, 1.5, 2, 3])
  for (const c of HV.SCALES)
    for (const [w, h] of [[640, 400], [640, 480], [720, 400], [800, 600], [1024, 768], [1280, 1024]])
      for (const [aw, ah] of [[800, 500], [1366, 640], [1896, 980], [2536, 1300], [3816, 2000]]) {
        const r = HV.scaleFor(c, w, h, aw, ah, dpr);
        if (!Number.isInteger(r.k) || r.k < 1) whole = false;
        if (c === 'fit' && r.k > 1 && (r.cw > aw || r.ch > ah)) best = false;
        if (c === 'fit' && r.k < Math.round(HV.FIT_MAX * dpr) && w * (r.k + 1) / dpr <= aw && h * (r.k + 1) / dpr <= ah) best = false;
      }
ok(whole, 'every choice at DPRs 1 to 3 gives whole device pixels to a pixel');
ok(best, 'Fit is always the largest whole step that fits (or 1)');
ok(HV.textStep('fit', 650, 470, 1896, 980) === 2 && HV.textStep('3', 650, 470, 10, 10) === 3 && HV.textStep('fit', 650, 470, 600, 400) === 1,
   'a text screen\'s font: Fit 2 steps in 1896x980, 3x 3, 1 when nothing bigger fits');
const r = { left: 10, top: 20, width: 1280, height: 800 };
const g = [HV.toGuest(10, 20, r, 640, 400), HV.toGuest(1289, 819, r, 640, 400), HV.toGuest(651, 421, r, 640, 400), HV.toGuest(-50, 5000, r, 640, 400)];
ok(JSON.stringify(g) === '[[0,0],[639,399],[320,200],[0,399]]', `the mouse through 2x: ${JSON.stringify(g)}`);
const a = [0, 1, 2, 3, 4, 9].map(HV.again);
ok(JSON.stringify(a) === '[1000,2000,4000,8000,10000,10000]', `connecting again: ${a.join(', ')} ms`);

// ---- the page, in a DOM of its own ----
const listeners = new Map();
function on(o, t, f) { if (!listeners.has(o)) listeners.set(o, {}); (listeners.get(o)[t] = listeners.get(o)[t] || []).push(f); }
function fire(o, t, e) { ((listeners.get(o) || {})[t] || []).forEach((f) => f(Object.assign({ preventDefault() {} }, e || {}))); }
function el(id, tag) {
  const x = {
    id, tag: tag || 'div', style: {}, hidden: false, className: '', children: [], own: '', value: '',
    addEventListener(t, f) { on(x, t, f); }, focus() { doc.activeElement = x; },
    get firstChild() { return x.children[0] || null; },
    appendChild(c) { x.children.push(c); return c; }, removeChild(c) { x.children.splice(x.children.indexOf(c), 1); return c; },
    get textContent() { return x.children.length ? x.children.map((c) => c.textContent).join('') : x.own; },
    set textContent(t) { x.children = []; x.own = t; },
  };
  return x;
}
const W = { innerWidth: 1920, innerHeight: 1080, devicePixelRatio: 1 };
let cv, tx, stage, sel, hint, doc, sockets, timers, frame, fetched, store = {}, loc;
function load() {
  cv = el('screen', 'canvas'); cv.width = 640; cv.height = 400;
  cv.getContext = () => ({ createImageData: (w, h) => ({ width: w, height: h, data: new Uint8ClampedArray(w * h * 4) }), putImageData() {} });
  cv.getBoundingClientRect = () => ({ left: 12, top: 52, width: parseFloat(cv.style.width) || cv.width, height: parseFloat(cv.style.height) || cv.height });
  cv.requestPointerLock = () => { doc.pointerLockElement = cv; fire(doc, 'pointerlockchange'); };
  tx = el('text'); tx.hidden = true;
  // the text's box: its font's size times 80x25 cells (at 16 px, 650 x 470)
  Object.defineProperty(tx, 'offsetWidth', { get: () => 650 * parseFloat(tx.style.fontSize || '16') / 16 });
  Object.defineProperty(tx, 'offsetHeight', { get: () => 470 * parseFloat(tx.style.fontSize || '16') / 16 });
  stage = el('stage', 'main'); stage.clientWidth = W.innerWidth;
  stage.getBoundingClientRect = () => ({ top: 40 });
  stage.requestFullscreen = () => { doc.fullscreenElement = stage; fire(doc, 'fullscreenchange'); return Promise.resolve(); };
  sel = el('scale', 'select'); hint = el('hint'); hint.offsetHeight = 20;
  const els = { screen: cv, text: tx, stage, scale: sel };
  for (const id of ['status', 'name', 'again', 'cad', 'alttab', 'ctrlw', 'esc', 'lock', 'full']) els[id] = el(id, 'button');
  doc = { activeElement: null, fullscreenElement: null, pointerLockElement: null,
          getElementById: (id) => els[id] || null, querySelector: (q) => (q === '.hint' ? hint : null),
          createElement: (t) => el('', t), addEventListener(t, f) { on(doc, t, f); } };
  sockets = []; timers = []; fetched = [];
  loc = { search: '?id=0', protocol: 'http:', host: 'h:8080', href: 'http://h:8080/view?id=0' };
  const put = (k, v) => Object.defineProperty(global, k, { value: v, configurable: true, writable: true });
  put('document', doc);
  put('window', Object.assign(W, { addEventListener(t, f) { on(W, t, f); }, getSelection: () => '' }));
  put('location', loc);
  put('localStorage', { getItem: (k) => (k in store ? store[k] : null), setItem: (k, v) => { store[k] = String(v); } });
  put('navigator', {});
  const WS = function (url) { this.url = url; this.sent = []; this.readyState = 1; sockets.push(this); };
  WS.prototype.send = function (b) { this.sent.push(Array.from(b)); };
  put('WebSocket', WS);
  put('fetch', (u) => {
    fetched.push(u);
    const st = u === '/api/session' ? sessionStatus : 200;
    return Promise.resolve({ status: st, json: () => Promise.resolve([]) });
  });
  put('setInterval', () => 0);
  put('setTimeout', (f, ms) => { timers.push({ f, ms }); return timers.length; });
  put('clearTimeout', () => {});
  put('requestAnimationFrame', (f) => { frame = f; });
  delete require.cache[require.resolve(VIEW)];
  require(VIEW);
}
let sessionStatus = 200;
const tick = () => new Promise((res) => setImmediate(res));
const screenMsg = (w, h, anew) => new Uint8Array([0x48, 0x56, 0x53, 0x31, w & 255, w >> 8, h & 255, h >> 8, 1, 0, 0, 0, 0, 0, anew ? 4 : 0, 0]);
const textMsg = (cols, rows) => new Uint8Array([0x48, 0x56, 0x54, 0x31, cols, 0, rows, 0, 1, 0, 0, 0, 0, 0, 4, 0, 0, 0, 0, 0]);

(async () => {
  load();
  let ws = sockets[0];
  ok(sockets.length === 1 && ws.url === 'ws://h:8080/ws?id=0&text=1', `the page opens its view: ${ws && ws.url}`);
  ok(sel.value === 'fit', `no choice kept yet: the menu says Fit (${sel.value})`);
  ws.onopen();
  ws.onmessage({ data: screenMsg(640, 400, 1).buffer });
  ok(cv.width === 640 && cv.style.width === '1280px' && cv.style.height === '800px',
     `a 640x400 screen in a 1920x1080 window at Fit: 2x, ${cv.style.width} x ${cv.style.height}`);
  ok(ws.sent.some((b) => b.length === 1 && b[0] === 7), 'the frame taken (TAKEN sent)');
  sel.value = '1'; fire(sel, 'change');
  ok(cv.style.width === '640px' && store['hvweb.scale'] === '1', `Scale 1x: ${cv.style.width}, kept as ${store['hvweb.scale']}`);
  sel.value = '3'; fire(sel, 'change');
  ok(cv.style.width === '1920px', `Scale 3x: ${cv.style.width} (wider than the window: the page scrolls)`);
  sel.value = 'bogus'; fire(sel, 'change');
  ok(cv.style.width === '1280px' && store['hvweb.scale'] === 'fit', `a choice not in the menu is Fit (${cv.style.width}, ${store['hvweb.scale']})`);
  sel.value = '2'; fire(sel, 'change');
  // the mouse through 2x: CSS (12 + 2*100 + 1, 52 + 2*50) is pixel (100, 50)
  fire(cv, 'mousemove', { clientX: 12 + 201, clientY: 52 + 100, buttons: 0 });
  frame();
  ok(JSON.stringify(ws.sent[ws.sent.length - 1]) === JSON.stringify(Array.from(HV.mouse(100, 50, 0))),
     `the mouse at 2x: CSS (213, 152) sent as pixel (100, 50): ${ws.sent[ws.sent.length - 1]}`);
  fire(cv, 'mousedown', { clientX: 12 + 1279, clientY: 52 + 799, buttons: 1 });
  ok(JSON.stringify(ws.sent[ws.sent.length - 1]) === JSON.stringify(Array.from(HV.mouse(639, 399, 1))), 'a press at the corner: pixel (639, 399), button 1');
  fire(doc, 'pointerlockchange');
  doc.pointerLockElement = cv; fire(doc, 'pointerlockchange');
  fire(cv, 'mousemove', { movementX: 5, movementY: -3, buttons: 0 });
  ok(JSON.stringify(ws.sent[ws.sent.length - 1]) === JSON.stringify(Array.from(HV.motion(5, -3, 0))), 'pointer lock: the motion sent as it comes');
  doc.pointerLockElement = null; fire(doc, 'pointerlockchange');

  // a new load keeps the choice
  load();
  ok(sel.value === '2', `the page loaded again: the choice kept (${sel.value})`);
  ws = sockets[0]; ws.onopen(); ws.onmessage({ data: screenMsg(640, 400, 1).buffer });
  ok(cv.style.width === '1280px', `... and used: ${cv.style.width}`);
  // full screen: the largest whole step for the screen, whatever the menu says
  sel.value = '1'; fire(sel, 'change');
  W.innerWidth = 2560; W.innerHeight = 1440;
  doc.getElementById('full').onclick();
  ok(doc.fullscreenElement === stage && cv.style.width === '1920px' && cv.style.height === '1200px',
     `full screen on a 2560x1440 display: the stage, the screen at 3x, ${cv.style.width} x ${cv.style.height}`);
  doc.fullscreenElement = null; W.innerWidth = 1920; W.innerHeight = 1080; fire(doc, 'fullscreenchange');
  ok(cv.style.width === '640px', `out of full screen: the menu's 1x again (${cv.style.width})`);
  // a text screen: its font in whole steps
  sel.value = 'fit'; fire(sel, 'change');
  ws.onmessage({ data: textMsg(80, 25).buffer });
  ok(!tx.hidden && cv.hidden && tx.style.fontSize === '32px', `a text screen at Fit: the text shown, its font 2 steps, ${tx.style.fontSize}`);
  sel.value = '1'; fire(sel, 'change');
  ok(tx.style.fontSize === '16px', `... at 1x: ${tx.style.fontSize}`);
  ws.onmessage({ data: screenMsg(640, 400, 1).buffer });
  ok(tx.hidden && !cv.hidden && cv.style.width === '640px', `pixels again: the canvas, ${cv.style.width}`);

  // the connection goes (the machine restarted): tried again by itself
  ws.onclose();
  const st = doc.getElementById('status');
  ok(timers.length === 1 && timers[0].ms === 1000 && /again in 1 s/.test(st.textContent), `gone: "${st.textContent}", a try in ${timers[0] && timers[0].ms} ms`);
  timers.shift().f(); await tick(); await tick();
  ok(sockets.length === 2 && fetched.includes('/api/session'), `after 1 s: the session checked, the view opened again (${sockets.length} sockets)`);
  sockets[1].onclose();
  ok(timers.length === 1 && timers[0].ms === 2000, `that one failed too: the next try in ${timers[0] && timers[0].ms} ms`);
  timers.shift().f(); await tick(); await tick();
  const w3 = sockets[2];
  w3.onopen(); w3.onmessage({ data: screenMsg(640, 400, 0).buffer });
  ok(w3 && w3.sent.some((b) => b.length === 1 && b[0] === 8), 'connected again: the whole screen asked for (ANEW), the old one not trusted');
  ok(/connected/.test(st.textContent), `... and the status says so ("${st.textContent}")`);
  w3.onclose();
  ok(timers.length === 1 && timers[0].ms === 1000, `a connection that opened starts the waits again at 1 s (${timers[0] && timers[0].ms})`);
  sessionStatus = 401;
  timers.shift().f(); await tick(); await tick();
  ok(loc.href === '/login' && sockets.length === 3, `a session that ended (hvweb restarted): to the login page (${loc.href}), no new view`);
  process.exit(fail);
})();
