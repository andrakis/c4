// test-hvweb-scale.js -- the view's Scale menu (view.js, docs/c4pc-hvweb.md "The view")
// under node, no browser: HV.scaleFor, HV.textStep, HV.toGuest and HV.again on
// their own, then the page itself (view.js's part for view.html) in a small DOM
// of its own: the screen at Fit (filling the space, smoothed), 100 % and the sharp
// steps, the choice kept (an old one too), the mouse through whole and fractional
// scales, pointer lock, full screen, a text screen's font, and the view
// connecting again by itself after its connection goes.
// Prints "  ok    ..." and "  FAIL  ..." lines; exit 1 on a failure.
'use strict';
const path = require('path');
const VIEW = path.join(__dirname, '../../c4ix/user/hvweb/view.js');
let fail = 0;
const ok = (c, m) => { console.log((c ? '  ok    ' : '  FAIL  ') + m); if (!c) fail = 1; };
const HV = require(VIEW);

// ---- the functions ----
const near = (x, y) => Math.abs(x - y) < 0.01;
// Fit fills the space, smoothed, its shape kept
let s = HV.scaleFor('fit', 640, 400, 1896, 980, 1);
ok(s.smooth && near(s.cw, 1568) && near(s.ch, 980) && s.pct === 245, `Fit: 640x400 in 1896x980 fills its height, smoothed: ${s.cw}x${s.ch}, ${s.pct}%`);
s = HV.scaleFor('fit', 1024, 768, 2000, 1000, 1.25);
ok(s.smooth && near(s.cw, 1024 * 1000 / 768) && near(s.ch, 1000) && s.pct === 130,
   `Fit at a DPR of 1.25, 1024x768 in 2000x1000 (the user's window): ${s.cw.toFixed(1)}x${s.ch}, ${s.pct}%, not the sharp 80%`);
s = HV.scaleFor('fit', 1024, 768, 900, 600, 1);
ok(s.smooth && near(s.cw, 800) && near(s.ch, 600), `Fit in a space smaller than the screen: smaller, its shape kept (${s.cw}x${s.ch})`);
s = HV.scaleFor('css100', 1024, 768, 2000, 1000, 1.25);
ok(s.smooth && s.cw === 1024 && s.ch === 768 && s.pct === 100, `100%: a pixel to a CSS pixel at a DPR of 1.25, smoothed by the browser (${s.cw}x${s.ch})`);
// the sharp kind: whole device pixels, unsmoothed
s = HV.scaleFor('fitsharp', 1024, 768, 2000, 1000, 1.25);
ok(!s.smooth && s.k === 1 && s.pct === 80, `Fit, sharp at a DPR of 1.25 in 2000x1000: 160% does not fit, so 80% (${s.k}, ${s.pct}%)`);
s = HV.scaleFor('fitsharp', 640, 400, 1280, 700, 2);
ok(!s.smooth && s.k === 3 && s.cw === 960, `Fit, sharp at a DPR of 2: 3 device pixels to a pixel, 960 CSS wide (${s.k}, ${s.cw})`);
s = HV.scaleFor('s100', 640, 400, 100, 100, 1.5);
ok(!s.smooth && s.k === 1 && s.pct === 67, `100% (sharp) at a DPR of 1.5: 1.5 device pixels is no step; the nearer smaller one, 67% (${s.k}, ${s.pct}%)`);
s = HV.scaleFor('s200', 1024, 768, 100, 100, 1.25);
ok(s.k === 2 && s.pct === 160, `200% (sharp) at a DPR of 1.25: the smaller step, 160% (${s.k}, ${s.pct}%)`);
const kept = [['fit', 'fit'], ['fitsharp', 'fitsharp'], ['css100', 'css100'], ['s240', 's240'], ['160', 's160'], ['2', 's200'], ['100', 's100'], ['x', 'fit'], ['', 'fit'], ['s0', 'fit']];
ok(kept.every(([c, w]) => HV.choiceOf(c) === w), `a kept choice: ${kept.map(([c]) => (c || "''") + '->' + HV.choiceOf(c)).join(', ')} (an old "fit" is the new Fit; old percentages and 1x .. 8x are sharp steps)`);
let whole = true, best = true, fills = true;
for (const dpr of [1, 1.25, 1.5, 2, 3])
  for (const [w, h] of [[640, 400], [640, 480], [720, 400], [800, 600], [1024, 768], [1280, 1024]])
    for (const [aw, ah] of [[800, 500], [1366, 640], [1896, 980], [2000, 1000], [2536, 1300], [3816, 2000]]) {
      for (const c of ['fitsharp', 's67', 's80', 's100', 's133', 's160', 's200', 's240', 's300', 's400']) {
        const r = HV.scaleFor(c, w, h, aw, ah, dpr);
        if (r.smooth || !Number.isInteger(r.k) || r.k < 1 || !near(r.cw, w * r.k / dpr)) whole = false;
        if (c === 'fitsharp' && r.k > 1 && (r.cw > aw || r.ch > ah)) best = false;
        if (c === 'fitsharp' && r.k < Math.round(HV.FIT_MAX * dpr) && w * (r.k + 1) / dpr <= aw && h * (r.k + 1) / dpr <= ah) best = false;
      }
      const f = HV.scaleFor('fit', w, h, aw, ah, dpr);
      if (f.cw > aw + 0.01 || f.ch > ah + 0.01 || !(near(f.cw, aw) || near(f.ch, ah)) || !near(f.cw / f.ch, w / h)) fills = false;
    }
ok(whole, 'every sharp choice at DPRs 1 to 3 gives whole device pixels to a pixel, unsmoothed');
ok(best, 'Fit, sharp is always the largest whole step that fits (or 1)');
ok(fills, 'Fit always fills the space one way, never past it, its shape kept');
ok(HV.textStep('fit', 650, 470, 1896, 980) === 2 && HV.textStep('s300', 650, 470, 10, 10) === 3 && HV.textStep('fit', 650, 470, 600, 400) === 1 && HV.textStep('css100', 650, 470, 1896, 980) === 1,
   'a text screen\'s font: Fit 2 steps in 1896x980, 300% 3, 1 when nothing bigger fits, 100% 1');
// the menu: every entry's label is the size it draws at, at DPRs 1.25 (Windows at 125 %) and 1.5
for (const [dpr, want] of [[1.25, 'Fit (130%),100%,Fit, sharp (80%),80% (sharp),160% (sharp) (scrolls),240% (sharp) (scrolls),320% (sharp) (scrolls),400% (sharp) (scrolls)'],
                           [1.5, 'Fit (130%),100%,Fit, sharp (67%),67% (sharp),133% (sharp) (scrolls),200% (sharp) (scrolls),267% (sharp) (scrolls),333% (sharp) (scrolls),400% (sharp) (scrolls)']]) {
  // 1024x768 in the user's window: about 2000 x 1000 CSS pixels of room
  const m = HV.scaleMenu(1024, 768, 2000, 1000, dpr), got = m.map((o) => o.label).join(',');
  ok(got === want, `the menu at a DPR of ${dpr} for 1024x768 in 2000x1000: ${got}`);
  let match = true;
  for (const o of m) {
    const r2 = HV.scaleFor(o.value, 1024, 768, 2000, 1000, dpr), drawn = Math.round(100 * r2.cw / 1024);
    if (drawn !== parseInt(o.label.replace(/^Fit(, sharp)? \(/, ''), 10) || r2.smooth !== !HV.sharp(o.value)) match = false;
  }
  ok(match, `... each label is what that entry draws at (${m.map((o) => HV.scaleFor(o.value, 1024, 768, 2000, 1000, dpr).cw.toFixed(1)).join(', ')} CSS px wide)`);
}
const tm = HV.textMenu(650, 470, 1896, 980).map((o) => o.label).join(',');
ok(tm === 'Fit (200%),100%,200%,300% (scrolls),400% (scrolls)', `a text screen's menu: ${tm}`);
// the mouse at a fractional scale: 1024x768 at Fit's 1333.3 x 1000
const rf = { left: 0, top: 0, width: 1024 * 1000 / 768, height: 1000 };
const gf = [HV.toGuest(0, 0, rf, 1024, 768), HV.toGuest(667.3, 500.4, rf, 1024, 768), HV.toGuest(1333.32, 999.9, rf, 1024, 768), HV.toGuest(1.29, 1.29, rf, 1024, 768), HV.toGuest(1.31, 1.31, rf, 1024, 768)];
ok(JSON.stringify(gf) === '[[0,0],[512,384],[1023,767],[0,0],[1,1]]', `the mouse through 130.2%: ${JSON.stringify(gf)} (each CSS point to the pixel under it)`);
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
  ok(cv.width === 640 && cv.style.width === '1568px' && cv.style.height === '980px' && cv.style.imageRendering === 'auto',
     `a 640x400 screen in a 1920x1080 window at Fit: filling the height, smoothed, ${cv.style.width} x ${cv.style.height} (${cv.style.imageRendering})`);
  ok(ws.sent.some((b) => b.length === 1 && b[0] === 7), 'the frame taken (TAKEN sent)');
  const labels = () => sel.children.map((o) => o.textContent).join(',');
  ok(labels() === 'Fit (245%),100%,Fit, sharp (200%),100% (sharp),200% (sharp),300% (sharp) (scrolls),400% (sharp) (scrolls)' && sel.value === 'fit',
     `the page's menu at a DPR of 1: ${labels()}, Fit selected`);
  sel.value = 'css100'; fire(sel, 'change');
  ok(cv.style.width === '640px' && cv.style.imageRendering === 'auto' && store['hvweb.scale'] === 'css100' && sel.value === 'css100', `100%: ${cv.style.width}, smoothed, kept as ${store['hvweb.scale']}`);
  sel.value = 's100'; fire(sel, 'change');
  ok(cv.style.width === '640px' && cv.style.imageRendering === 'pixelated' && sel.value === 's100', `100% (sharp): ${cv.style.width}, ${cv.style.imageRendering}`);
  sel.value = 's300'; fire(sel, 'change');
  ok(cv.style.width === '1920px', `300% (sharp): ${cv.style.width} (wider than the window: the page scrolls)`);
  sel.value = 'bogus'; fire(sel, 'change');
  ok(cv.style.width === '1568px' && store['hvweb.scale'] === 'fit', `a choice not in the menu is Fit (${cv.style.width}, ${store['hvweb.scale']})`);
  sel.value = 's200'; fire(sel, 'change');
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
  ok(sel.value === 's200', `the page loaded again: the choice kept (${sel.value})`);
  ws = sockets[0]; ws.onopen(); ws.onmessage({ data: screenMsg(640, 400, 1).buffer });
  ok(cv.style.width === '1280px', `... and used: ${cv.style.width}`);
  // full screen: the display filled, sharp or smoothed as the choice is
  sel.value = 's100'; fire(sel, 'change');
  W.innerWidth = 2560; W.innerHeight = 1440;
  doc.getElementById('full').onclick();
  ok(doc.fullscreenElement === stage && cv.style.width === '1920px' && cv.style.height === '1200px' && cv.style.imageRendering === 'pixelated',
     `full screen on a 2560x1440 display, a sharp choice: the stage, the largest sharp step, 3x, ${cv.style.width} x ${cv.style.height}`);
  doc.fullscreenElement = null; W.innerWidth = 1920; W.innerHeight = 1080; fire(doc, 'fullscreenchange');
  ok(cv.style.width === '640px', `out of full screen: the menu's 100% (sharp) again (${cv.style.width})`);
  sel.value = 'css100'; fire(sel, 'change');
  W.innerWidth = 2560; W.innerHeight = 1440; doc.fullscreenElement = stage; fire(doc, 'fullscreenchange');
  ok(cv.style.width === '2304px' && cv.style.height === '1440px' && cv.style.imageRendering === 'auto',
     `full screen, a smoothed choice: the display filled, ${cv.style.width} x ${cv.style.height}`);
  doc.fullscreenElement = null; W.innerWidth = 1920; W.innerHeight = 1080; fire(doc, 'fullscreenchange');
  // a text screen: its font in whole steps
  sel.value = 'fit'; fire(sel, 'change');
  ws.onmessage({ data: textMsg(80, 25).buffer });
  ok(!tx.hidden && cv.hidden && tx.style.fontSize === '32px', `a text screen at Fit: the text shown, its font 2 steps, ${tx.style.fontSize}`);
  sel.value = 's100'; fire(sel, 'change');
  ok(tx.style.fontSize === '16px', `... at 100%: ${tx.style.fontSize}`);
  sel.value = 's100'; fire(sel, 'change');
  ws.onmessage({ data: screenMsg(640, 400, 1).buffer });
  ok(tx.hidden && !cv.hidden && cv.style.width === '640px', `pixels again: the canvas, ${cv.style.width}`);

  // the user's display: Windows at 125 % (DPR 1.25), a 1024x768 guest, "2x" kept from the old menu
  store['hvweb.scale'] = '2'; W.devicePixelRatio = 1.25; W.innerWidth = 2024; W.innerHeight = 1330;
  load();
  sockets[0].onopen(); sockets[0].onmessage({ data: screenMsg(1024, 768, 1).buffer });
  ok(cv.style.width === '1638.4px' && sel.value === 's160' && cv.style.imageRendering === 'pixelated', `DPR 1.25, the old "2x": 160% (sharp, 2 device pixels), ${cv.style.width}, the menu at ${sel.value}`);
  // the user's window now: about 2000 x 1070, the old choice Fit
  store['hvweb.scale'] = 'fit'; W.innerWidth = 2024; W.innerHeight = 1070;
  load();
  sockets[0].onopen(); sockets[0].onmessage({ data: screenMsg(1024, 768, 1).buffer });
  const fw = parseFloat(cv.style.width), fh = parseFloat(cv.style.height);
  ok(near(fh, 970) && near(fw, 1024 * 970 / 768) && cv.style.imageRendering === 'auto' && sel.value === 'fit',
     `DPR 1.25 in 2024x1070, the old "fit": the new Fit fills the height, ${fw.toFixed(1)} x ${fh}, smoothed, not 80%`);
  ok(labels() === 'Fit (126%),100%,Fit, sharp (80%),80% (sharp),160% (sharp) (scrolls),240% (sharp) (scrolls),320% (sharp) (scrolls),400% (sharp) (scrolls)', `... its menu: ${labels()}`);
  // the mouse at that fractional size: the middle of pixel (512, 384) is CSS (12 + 512.5 f, 52 + 384.5 f)
  const f = fw / 1024;
  fire(cv, 'mousemove', { clientX: 12 + 512.5 * f, clientY: 52 + 384.5 * f, buttons: 0 });
  frame();
  const last = sockets[0].sent[sockets[0].sent.length - 1];
  ok(JSON.stringify(last) === JSON.stringify(Array.from(HV.mouse(512, 384, 0))), `... the mouse at ${(100 * f).toFixed(1)}%: pixel (512, 384) (${last})`);
  sel.value = 'css100'; fire(sel, 'change');
  ok(cv.style.width === '1024px' && cv.style.height === '768px' && sel.value === 'css100', `... 100%: ${cv.style.width} x ${cv.style.height}, as a page shows a picture`);
  W.devicePixelRatio = 1; W.innerWidth = 1920; W.innerHeight = 1080;
  load(); ws = sockets[0]; ws.onopen(); ws.onmessage({ data: screenMsg(640, 400, 1).buffer });
  sel.value = 'css100'; fire(sel, 'change');
  ws.onmessage({ data: textMsg(80, 25).buffer });
  ws.onmessage({ data: screenMsg(640, 400, 1).buffer });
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
