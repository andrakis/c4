// view.js -- hvweb's view of a machine (plan-hvweb W3, docs/c4pc-hvweb.md):
// its screen from /ws?id=N as SCREEN's tiles (src/c4pc/pc/tiles.h), drawn on
// a canvas; the keys and the mouse sent back as INPUT's. node loads it too
// (test-hvweb-view.js): HV.unpack is the part that needs no page.
'use strict';
var HV = {};

// a SCREEN message (a Uint8Array) applied to IMG (RGBA, W x H): its head and
// the box of what it changed, or null if it is not one
HV.unpack = function (m, img, iw) {
  if (m.length < 16 || m[0] !== 0x48 || m[1] !== 0x56 || m[2] !== 0x53 || m[3] !== 0x31) return null;
  var w = m[4] | m[5] << 8, h = m[6] | m[7] << 8;
  var head = { w: w, h: h, frame: (m[8] | m[9] << 8 | m[10] << 16) + m[11] * 16777216, tiles: m[12] | m[13] << 8,
               more: !!(m[14] & 1), text: !!(m[14] & 2), anew: !!(m[14] & 4), x0: 1e9, y0: 1e9, x1: 0, y1: 0 };
  if (!img) return head;
  var pos = 16, pal = new Array(16);
  for (var t = 0; t < head.tiles; t++) {
    if (pos + 7 > m.length) return null;
    var x = m[pos] | m[pos + 1] << 8, y = m[pos + 2] | m[pos + 3] << 8, tw = m[pos + 4], th = m[pos + 5], kind = m[pos + 6];
    pos += 7;
    if (tw < 1 || th < 1 || tw > 16 || th > 16 || x + tw > w || y + th > h || kind > 3) return null;
    if (x < head.x0) head.x0 = x;
    if (y < head.y0) head.y0 = y;
    if (x + tw > head.x1) head.x1 = x + tw;
    if (y + th > head.y1) head.y1 = y + th;
    var np = tw * th, k, o, i, j;
    if (kind === 0) {
      var r = m[pos], g = m[pos + 1], b = m[pos + 2];
      pos += 3;
      for (j = 0; j < th; j++) for (i = 0, o = ((y + j) * iw + x) * 4; i < tw; i++, o += 4) { img[o] = r; img[o + 1] = g; img[o + 2] = b; img[o + 3] = 255; }
    } else if (kind === 3) {
      for (k = 0; k < np; k++, pos += 3) {
        o = ((y + (k / tw | 0)) * iw + x + k % tw) * 4;
        img[o] = m[pos]; img[o + 1] = m[pos + 1]; img[o + 2] = m[pos + 2]; img[o + 3] = 255;
      }
    } else {
      var nc = m[pos++];
      if (nc < 2 || nc > 16) return null;
      for (k = 0; k < nc; k++, pos += 3) pal[k] = [m[pos], m[pos + 1], m[pos + 2]];
      var put = function (k, ix) {
        var c = pal[ix], o = ((y + (k / tw | 0)) * iw + x + k % tw) * 4;
        img[o] = c[0]; img[o + 1] = c[1]; img[o + 2] = c[2]; img[o + 3] = 255;
      };
      if (kind === 2) {
        for (k = 0; k < np; ) {
          var ix = m[pos] & 15, l = (m[pos] >> 4) + 1;
          pos++;
          if (ix >= nc || k + l > np) return null;
          while (l--) put(k++, ix);
        }
      } else {
        var bits = nc <= 2 ? 1 : nc <= 4 ? 2 : 4, rowb = (tw * bits + 7) >> 3, mask = (1 << bits) - 1;
        for (j = 0; j < th; j++, pos += rowb)
          for (i = 0; i < tw; i++) {
            var bi = i * bits, v = (m[pos + (bi >> 3)] >> (8 - bits - (bi & 7))) & mask;
            if (v >= nc) return null;
            put(j * tw + i, v);
          }
      }
    }
    if (pos > m.length) return null;
  }
  return pos === m.length ? head : null;
};

// the messages the view sends (hvweb.c ws_input): little-endian
HV.key = function (down, code, mods, ch) {
  var b = new Uint8Array(8);
  b[0] = down ? 1 : 2; b[1] = code & 255; b[2] = code >> 8 & 255; b[3] = mods;
  b[4] = ch & 255; b[5] = ch >> 8 & 255; b[6] = ch >> 16 & 255; b[7] = ch >> 24 & 255;
  return b;
};
HV.mouse = function (x, y, buttons) { return new Uint8Array([3, x & 255, x >> 8 & 255, y & 255, y >> 8 & 255, buttons & 7]); };
HV.wheel = function (dir, buttons) { return new Uint8Array([4, dir > 0 ? 1 : 255, buttons & 7]); };
HV.motion = function (dx, dy, buttons) { return new Uint8Array([5, dx & 255, dx >> 8 & 255, dy & 255, dy >> 8 & 255, buttons & 7]); };
HV.focus = function (on) { return new Uint8Array([6, on ? 1 : 0]); };
HV.TAKEN = new Uint8Array([7]);
HV.ANEW = new Uint8Array([8]);

// a character typed as keys: the DOM key code a keyboard would give it
HV.codeOf = function (c) {
  var u = c.toUpperCase().charCodeAt(0);
  if (u >= 65 && u <= 90) return u;
  if (c >= '0' && c <= '9') return c.charCodeAt(0);
  if (c === ' ') return 32;
  if (c === '\n' || c === '\r') return 13;
  if (c === '\t') return 9;
  var p = { '-': 189, '=': 187, '[': 219, ']': 221, '\\': 220, ';': 186, "'": 222, ',': 188, '.': 190, '/': 191, '`': 192 };
  return p[c] || 0;
};


// ---- a text screen as its cells (SCREEN's text form, W8: hv.c text_pack) ----
// CP437, as C4IX's text screen keeps its characters, as Unicode
HV.CP437 = ' ☺☻♥♦♣♠•◘○◙♂♀♪♫☼' +
  '►◄↕‼¶§▬↨↑↓→←∟↔▲▼' +
  ' !"#$%&\'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmnopqrstuvwxyz{|}~⌂' +
  'ÇüéâäàåçêëèïîìÄÅ' +
  'ÉæÆôöòûùÿÖÜ¢£¥₧ƒ' +
  'áíóúñÑªº¿⌐¬½¼¡«»' +
  '░▒▓│┤╡╢╖╕╣║╗╝╜╛┐' +
  '└┴┬├─┼╞╟╚╔╩╦╠═╬╧' +
  '╨╤╥╙╘╒╓╫╪┘┌█▄▌▐▀' +
  'αßΓπΣσµτΦΘΩδ∞φε∩' +
  '≡±≥≤⌠⌡÷≈°∙·√ⁿ²■ ';
// a text message (Uint8Array) applied to CELLS (an array of cols*rows: the
// character | its colours << 8): its head, with the rows it changed, or null
HV.textApply = function (m, cells) {
  if (m.length < 20 || m[0] !== 0x48 || m[1] !== 0x56 || m[2] !== 0x54 || m[3] !== 0x31) return null;
  var cols = m[4] | m[5] << 8, rows = m[6] | m[7] << 8, n = m[12] | m[13] << 8;
  var head = { cols: cols, rows: rows, frame: (m[8] | m[9] << 8 | m[10] << 16) + m[11] * 16777216, runs: n,
               anew: !!(m[14] & 4), moved: !!(m[14] & 8), cur: m[16] | m[17] << 8, cells: 0, changed: {} };
  if (cols < 1 || cols > 255 || rows < 1 || rows > 255) return null;
  var pos = 20;
  for (var t = 0; t < n; t++) {
    if (pos + 3 > m.length) return null;
    var r = m[pos], c = m[pos + 1], k = m[pos + 2];
    pos += 3;
    if (r >= rows || c + k > cols || k < 1 || pos + 2 * k > m.length) return null;
    for (var i = 0; i < k; i++, pos += 2) cells[r * cols + c + i] = m[pos] | m[pos + 1] << 8;
    head.changed[r] = 1; head.cells += k;
  }
  return pos === m.length ? head : null;
};
// row R of CELLS as runs of one colour: [[text, colours, the cursor's]], for spans
HV.textRow = function (cells, cols, r, cur) {
  var out = [], s = '', at = -1, prev = false;
  for (var i = 0; i < cols; i++) {
    var v = cells[r * cols + i] | 0, a = v >> 8 & 255, ch = v & 255, here = r * cols + i === cur;
    if (s && (a !== at || here || prev)) { out.push([s, at, prev]); s = ''; }
    at = a; prev = here;
    s += ch === 0xff ? ' ' : HV.CP437.charAt(ch);
  }
  if (s) out.push([s, at, prev]);
  return out;
};
// a text view in element EL: rows of spans, the cursor's cell marked;
// apply(m) takes a message (1 applied, 0 not a text one, -1 not well formed)
HV.TextView = function (el) {
  var v = { el: el, cols: 0, rows: 0, cells: null, cur: -1, rowEls: [] };
  function draw(r) {
    var d = v.rowEls[r];
    while (d.firstChild) d.removeChild(d.firstChild);
    HV.textRow(v.cells, v.cols, r, v.cur).forEach(function (p) {
      var s = document.createElement('span');
      s.className = 'f' + (p[1] & 15) + ' b' + (p[1] >> 4 & 15) + (p[2] ? ' cur' : '');
      s.textContent = p[0];
      d.appendChild(s);
    });
  }
  v.apply = function (m) {
    if (m.length < 4 || m[2] !== 0x54) return 0;
    var cols = m[4] | m[5] << 8, rows = m[6] | m[7] << 8;
    if (!v.cells || cols !== v.cols || rows !== v.rows) {
      v.cols = cols; v.rows = rows; v.cells = new Array(cols * rows).fill(0x0720);
      while (el.firstChild) el.removeChild(el.firstChild);
      v.rowEls = [];
      for (var r = 0; r < rows; r++) { var d = document.createElement('div'); d.className = 'tr'; el.appendChild(d); v.rowEls.push(d); }
    }
    var old = v.cur, h = HV.textApply(m, v.cells);
    if (!h) return -1;
    v.cur = h.cur;
    for (var r2 = 0; r2 < rows; r2++)
      if (h.anew || h.changed[r2] || (old >= 0 && (old / cols | 0) === r2) || (h.cur / cols | 0) === r2) draw(r2);
    return 1;
  };
  v.text = function (r) { return v.rowEls[r] ? v.rowEls[r].textContent : ''; };
  return v;
};

// ---- the scale (the Scale menu) ----
// Two kinds of size:
// - smoothed, drawn by the browser as a web page's pictures are: Fit (the
//   default), the screen as big as the space allows at any ratio, its shape
//   kept, and 100 %, a pixel of the screen to a CSS pixel;
// - sharp: a whole number K of the display's own (device) pixels to each of
//   the screen's, drawn without smoothing, so no pixel is wider than its
//   neighbour and GUI text never blurs or warps. On a display at a DPR of 1.25
//   (Windows at 125 %) those steps are 80 %, 160 %, 240 % ... of the screen's
//   CSS size, and the menu says those. Fit (sharp) is the largest that fits.
// A choice, as kept: 'fit', 'fitsharp', 'css100', or 'sP' (the sharp step
// nearest P %: on another display, the nearest one there).
HV.FIT_MAX = 8;          // the largest step Fit (sharp) takes, as a multiple of the CSS size
HV.MENU_MAX = 400;       // the menu lists the sharp steps up to 400 %
// the percentage sharp step K draws at on a display of DPR
HV.pct = function (k, dpr) { return Math.round(100 * k / (dpr > 0 ? dpr : 1)); };
// a choice as kept, from what was kept before too: 'fit' is Fit (it was the
// sharp one; now the smoothed); a bare percentage ('160', the sharp steps'
// values until 2026-12-26) or 1 .. 8 (1x .. 8x before that) is that sharp
// step; anything else Fit
HV.choiceOf = function (c) {
  c = String(c || '');
  if (c === 'fit' || c === 'fitsharp' || c === 'css100') return c;
  if (/^s[0-9]+$/.test(c) && +c.slice(1) >= 1) return 's' + +c.slice(1);
  if (/^[0-9]+$/.test(c) && +c >= 1) return 's' + (+c <= HV.FIT_MAX ? +c * 100 : +c);
  return 'fit';
};
// whether a choice is of the sharp kind
HV.sharp = function (c) { return c === 'fitsharp' || /^s[0-9]+$/.test(c); };
// the sharp step a percentage comes to on a display of DPR: the nearest (the
// smaller of two as near: 200 % at 1.25 is 160 %, not 240 %), 1 at least
HV.kOf = function (p, dpr) {
  dpr = dpr > 0 ? dpr : 1;
  return Math.max(1, Math.ceil(+p / 100 * dpr - 0.5));   // a tie goes to the smaller
};
// a screen of W x H pixels in a space of AW x AH CSS pixels on a display of DPR:
// {cw, ch, pct, smooth, k}: cw x ch its CSS size, pct that as a percentage of
// W x H, smooth whether the browser smooths it; K the device pixels a pixel
// gets for the sharp kind (0 for the smoothed). Fit (sharp) is the largest
// sharp step that fits, and the smallest when none does (the page scrolls)
HV.scaleFor = function (choice, w, h, aw, ah, dpr) {
  dpr = dpr > 0 ? dpr : 1;
  var k, f;
  if (choice === 'css100') return { cw: w, ch: h, pct: 100, smooth: true, k: 0 };
  if (!HV.sharp(choice)) {
    f = Math.min(aw / w, ah / h);
    if (!(f > 0)) return { cw: w, ch: h, pct: 100, smooth: true, k: 0 };
    // the side that fills is the space's own, exactly
    return aw / w <= ah / h ? { cw: aw, ch: h * aw / w, pct: Math.round(100 * f), smooth: true, k: 0 }
                            : { cw: w * ah / h, ch: ah, pct: Math.round(100 * f), smooth: true, k: 0 };
  }
  if (choice === 'fitsharp') {
    for (k = Math.round(HV.FIT_MAX * dpr); k > 1; k--) if (w * k / dpr <= aw && h * k / dpr <= ah) break;
  } else k = HV.kOf(choice.slice(1), dpr);
  return { cw: w * k / dpr, ch: h * k / dpr, pct: HV.pct(k, dpr), smooth: false, k: k };
};
// the menu for that screen: Fit and 100 % (smoothed), then Fit (sharp) and
// every sharp step up to MENU_MAX %, "(scrolls)" after those that do not fit.
// Each says the percentage it draws at
HV.scaleMenu = function (w, h, aw, ah, dpr) {
  dpr = dpr > 0 ? dpr : 1;
  var f = HV.scaleFor('fit', w, h, aw, ah, dpr), fs = HV.scaleFor('fitsharp', w, h, aw, ah, dpr);
  var m = [{ value: 'fit', label: 'Fit (' + f.pct + '%)' },
           { value: 'css100', label: '100%' + (w <= aw && h <= ah ? '' : ' (scrolls)') },
           { value: 'fitsharp', label: 'Fit, sharp (' + fs.pct + '%)' }];
  for (var k = 1; HV.pct(k, dpr) <= HV.MENU_MAX; k++) {
    var fits = w * k / dpr <= aw && h * k / dpr <= ah;
    m.push({ value: 's' + HV.pct(k, dpr), label: HV.pct(k, dpr) + '% (sharp)' + (fits ? '' : ' (scrolls)'), k: k });
  }
  return m;
};
// the entry of menu M a choice shows as: its own, or for a sharp step the
// entry of the step it comes to
HV.entryOf = function (choice, m, dpr) {
  if (!/^s[0-9]+$/.test(choice)) return choice;
  var k = HV.kOf(choice.slice(1), dpr), at = 'fit';
  m.forEach(function (o) { if (o.k === k) at = o.value; });
  return at;
};
// a text screen's font in whole steps of 16 px (text is drawn sharp at any
// size): a sharp step's percentage is the nearest step (s200 twice the font),
// 100 % the font, either Fit the largest step (1 .. FIT_MAX) at which the
// text, BW x BH at step 1, fits
HV.textStep = function (choice, bw, bh, aw, ah) {
  if (choice === 'css100') return 1;
  if (/^s[0-9]+$/.test(choice)) return Math.max(1, Math.min(HV.FIT_MAX, Math.round(+choice.slice(1) / 100) || 1));
  for (var k = HV.FIT_MAX; k > 1; k--) if (bw * k <= aw && bh * k <= ah) break;
  return k;
};
HV.textMenu = function (bw, bh, aw, ah) {
  var f = HV.textStep('fit', bw, bh, aw, ah), m = [{ value: 'fit', label: 'Fit (' + 100 * f + '%)', k: 0 }];
  for (var k = 1; k * 100 <= HV.MENU_MAX; k++)
    m.push({ value: 's' + k * 100, label: k * 100 + '%' + (bw * k <= aw && bh * k <= ah ? '' : ' (scrolls)'), k: k });
  return m;
};
// a pointer at CLIENT X, Y over a canvas at RECT (its CSS box) showing W x H
// pixels: the pixel under it, kept on the screen
HV.toGuest = function (x, y, rect, w, h) {
  return [Math.max(0, Math.min(w - 1, Math.floor((x - rect.left) * w / rect.width))),
          Math.max(0, Math.min(h - 1, Math.floor((y - rect.top) * h / rect.height)))];
};
// the wait before the Nth try to connect again (0 the first): 1 s, 2 s, 4 s, ... 10 s at most
HV.again = function (n) { return Math.min(10000, 1000 * Math.pow(2, Math.min(n, 4))); };

if (typeof module !== 'undefined') module.exports = HV;

// ---- the page (index.html's #screen: /, and /view?id=N with N chosen) ----
if (typeof document !== 'undefined' && document.getElementById('screen')) (function () {
  var id = +(new URLSearchParams(location.search).get('id') || 0);
  var cv = document.getElementById('screen'), cx = cv.getContext('2d');
  var tx = document.getElementById('text'), tv = HV.TextView(tx), textOn = false;
  // a text guest's screen comes as text (W8) when it shows one; pixels when not
  function show(text) {
    if (text === textOn) return;
    textOn = text; cv.hidden = text; tx.hidden = !text;
    if (typeof layout === 'function') layout();
    (text ? tx : cv).focus();
  }
  var st = document.getElementById('status'), img = null, ws = null, locked = false, buttons = 0;
  var frames = 0, bytes = 0, shown = 0, pendingMove = null;
  var stage = document.getElementById('stage'), hint = document.querySelector('.hint'), sel = document.getElementById('scale');
  var tries = 0, retry = null, scale = { k: 1 };
  // the Scale menu's choice, kept by this browser (Fit when none)
  var choice = 'fit';
  try { choice = HV.choiceOf(localStorage.getItem('hvweb.scale') || 'fit'); } catch (e) {}
  sel.addEventListener('change', function () {
    choice = HV.choiceOf(sel.value);
    try { localStorage.setItem('hvweb.scale', choice); } catch (e) {}
    layout();
    (textOn ? tx : cv).focus();
  });
  // the menu's entries for what is shown now, the one the choice comes to selected
  function menu(m, at) {
    while (sel.firstChild) sel.removeChild(sel.firstChild);
    m.forEach(function (o) {
      var e = document.createElement('option');
      e.value = o.value; e.textContent = o.label;
      sel.appendChild(e);
    });
    sel.value = at;
  }
  // the screen's size for the choice and the space there is: full screen
  // fills the display, sharp or smoothed as the choice is
  function layout() {
    var full = document.fullscreenElement === stage;
    var aw = full ? window.innerWidth : stage.clientWidth - 24;
    var ah = full ? window.innerHeight : window.innerHeight - stage.getBoundingClientRect().top - (hint ? hint.offsetHeight : 0) - 40;
    var c = full ? (HV.sharp(choice) ? 'fitsharp' : 'fit') : choice;
    if (textOn) {
      tx.style.fontSize = '16px';
      var bw = tx.offsetWidth, bh = tx.offsetHeight, k = HV.textStep(c, bw, bh, aw, ah);
      tx.style.fontSize = 16 * k + 'px';
      var tm = HV.textMenu(bw, bh, aw, ah), tat = 'fit';
      if (/^s[0-9]+$/.test(choice)) tm.forEach(function (o) { if (o.k === k) tat = o.value; });
      if (choice === 'css100') tat = 's100';
      menu(tm, tat);
      return;
    }
    var dpr = window.devicePixelRatio;
    scale = HV.scaleFor(c, cv.width, cv.height, aw, ah, dpr);
    cv.style.width = scale.cw + 'px';
    cv.style.height = scale.ch + 'px';
    // smoothed as a web page's pictures are, or each pixel kept square and sharp
    cv.style.imageRendering = scale.smooth ? 'auto' : 'pixelated';
    cx.imageSmoothingEnabled = scale.smooth;
    var m = HV.scaleMenu(cv.width, cv.height, aw, ah, dpr);
    menu(m, HV.entryOf(choice, m, dpr));
  }
  window.addEventListener('resize', layout);
  document.addEventListener('fullscreenchange', function () { layout(); (textOn ? tx : cv).focus(); });
  document.getElementById('name').textContent = id ? 'machine ' + id : 'the control machine';
  fetch('/api/machines').then(function (r) { return r.json(); }).then(function (l) {
    l.forEach(function (m) { if (m.id === id) document.getElementById('name').textContent = m.name + ' (' + m.state + ')'; });
  }).catch(function () {});

  function send(b) { if (ws && ws.readyState === 1) ws.send(b); }
  function open() {
    img = null;            // a new connection's screen comes whole (ANEW when it does not say so)
    ws = new WebSocket((location.protocol === 'https:' ? 'wss://' : 'ws://') + location.host + '/ws?id=' + id + '&text=1');
    ws.binaryType = 'arraybuffer';
    st.textContent = 'connecting';
    ws.onmessage = function (e) {
      if (typeof e.data === 'string') { st.textContent = 'no screen: the machine is not running'; return; }
      var m = new Uint8Array(e.data);
      if (m.length >= 20 && m[2] === 0x54) {
        show(true);
        var was = tv.cols * 1000 + tv.rows;
        if (tv.apply(m) < 0) send(HV.ANEW);
        if (tv.cols * 1000 + tv.rows !== was) layout();
        frames++; bytes += m.length;
        send(HV.TAKEN);
        return;
      }
      show(false);
      var h = HV.unpack(m, null, 0);
      if (!h) return;
      if (!img || img.width !== h.w || img.height !== h.h) {
        cv.width = h.w; cv.height = h.h;
        img = cx.createImageData(h.w, h.h);
        layout();
        if (!h.anew) send(HV.ANEW);
      }
      h = HV.unpack(m, img.data, h.w);
      if (h && h.tiles) cx.putImageData(img, 0, 0, h.x0, h.y0, h.x1 - h.x0, h.y1 - h.y0);
      frames++; bytes += m.length;
      send(HV.TAKEN);
    };
    // gone (the machine or hvweb restarted, the network): tried again by itself,
    // 1 s, 2 s, 4 s ... 10 s apart; a session that ended goes to the login page
    ws.onclose = function () {
      var me = ws;
      if (retry) return;
      document.getElementById('again').hidden = false;
      var wait = HV.again(tries++);
      st.textContent = 'disconnected: again in ' + Math.round(wait / 1000) + ' s';
      retry = setTimeout(function () {
        retry = null;
        if (ws !== me) return;
        fetch('/api/session').then(function (r) {
          if (r.status === 401) { location.href = '/login'; return; }
          open();
        }, function () { me.onclose(); });
      }, wait);
    };
    ws.onopen = function () { tries = 0; st.textContent = 'connected'; document.getElementById('again').hidden = true; };
  }
  open();
  // another machine's screen in its place (the page's list, admin.js): the
  // stream shown closed first, so that one is open at a time, and its keys
  // and mouse go to the new one from then on (send: the stream open now)
  HV.select = function (nid, label) {
    document.getElementById('name').textContent = label || (nid ? 'machine ' + nid : 'the control machine');
    if (nid === id && ws && ws.readyState <= 1) return;
    if (retry) { clearTimeout(retry); retry = null; }
    if (ws) { var old = ws; ws = null; old.onclose = null; old.onmessage = null; try { old.close(); } catch (e) {} }
    id = nid; tries = 0; textOn = null; pendingMove = null;
    open();
    cv.focus();
  };
  HV.shown = function () { return id; };
  document.getElementById('again').onclick = function () {
    if (retry) { clearTimeout(retry); retry = null; }
    tries = 0; open();
  };
  setInterval(function () {
    var now = Date.now();
    if (ws && ws.readyState === 1) st.textContent = frames + ' frames/s, ' + (bytes / 1024).toFixed(1) + ' KB/s' +
      (textOn ? ', text ' + tv.cols + 'x' + tv.rows : img ? ', ' + img.width + 'x' + img.height : '');
    frames = 0; bytes = 0; shown = now;
  }, 1000);

  function mods(e) { return (e.shiftKey ? 1 : 0) | (e.ctrlKey ? 2 : 0) | (e.altKey ? 4 : 0); }
  function chOf(e) { return e.key.length === 1 ? e.key.codePointAt(0) : e.key === 'Enter' ? 13 : e.key === 'Backspace' ? 8 : e.key === 'Tab' ? 9 : e.key === 'Escape' ? 27 : 0; }
  [cv, tx].forEach(function (el) {
    el.addEventListener('keydown', function (e) {
      // Ctrl+C with text selected copies it (the browser's own); else a key for the guest
      if (el === tx && e.ctrlKey && (e.key === 'c' || e.key === 'C') && String(window.getSelection())) return;
      e.preventDefault(); send(HV.key(1, e.keyCode, mods(e), chOf(e)));
    });
    el.addEventListener('keyup', function (e) {
      if (el === tx && e.ctrlKey && (e.key === 'c' || e.key === 'C')) return;
      e.preventDefault(); send(HV.key(0, e.keyCode, mods(e), chOf(e)));
    });
    el.addEventListener('focus', function () { send(HV.focus(1)); });
    el.addEventListener('blur', function () { send(HV.focus(0)); });
  });
  // the pixel under the pointer, through the scale
  function at(e) { return HV.toGuest(e.clientX, e.clientY, cv.getBoundingClientRect(), cv.width, cv.height); }
  function btn(e) { return (e.buttons & 1 ? 1 : 0) | (e.buttons & 2 ? 2 : 0) | (e.buttons & 4 ? 4 : 0); }
  function mouse(e) {
    buttons = btn(e);
    if (locked) { send(HV.motion(e.movementX, e.movementY, buttons)); return; }
    var p = at(e);
    pendingMove = HV.mouse(p[0], p[1], buttons);
  }
  // moves at most once a frame of the page; presses at once
  (function flush() { if (pendingMove) { send(pendingMove); pendingMove = null; } requestAnimationFrame(flush); })();
  cv.addEventListener('mousemove', mouse);
  cv.addEventListener('mousedown', function (e) { cv.focus(); mouse(e); send(pendingMove || HV.motion(0, 0, buttons)); pendingMove = null; e.preventDefault(); });
  cv.addEventListener('mouseup', function (e) { mouse(e); send(pendingMove || HV.motion(0, 0, buttons)); pendingMove = null; });
  cv.addEventListener('contextmenu', function (e) { e.preventDefault(); });
  cv.addEventListener('wheel', function (e) { e.preventDefault(); send(HV.wheel(e.deltaY > 0 ? 1 : -1, btn(e))); }, { passive: false });
  document.addEventListener('pointerlockchange', function () { locked = document.pointerLockElement === cv; });
  document.getElementById('lock').onclick = function () { cv.requestPointerLock(); };
  // the stage full screen, not the canvas (which the browser would stretch):
  // the screen in it at the largest whole step that fits, centred
  document.getElementById('full').onclick = function () {
    stage.requestFullscreen().then(function () { if (navigator.keyboard && navigator.keyboard.lock) navigator.keyboard.lock().catch(function () {}); }).catch(function () {});
  };
  // keys the browser keeps for itself
  function chord(codes) {
    codes.forEach(function (c) { send(HV.key(1, c, 0, 0)); });
    codes.slice().reverse().forEach(function (c) { send(HV.key(0, c, 0, 0)); });
    cv.focus();
  }
  document.getElementById('cad').onclick = function () { chord([17, 18, 46]); };
  document.getElementById('alttab').onclick = function () { chord([18, 9]); };
  document.getElementById('ctrlw').onclick = function () { chord([17, 87]); };
  document.getElementById('esc').onclick = function () { chord([27]); };
  // a paste typed as keys, 4 KB at most
  document.addEventListener('paste', function (e) {
    if (document.activeElement !== cv && document.activeElement !== tx) return;
    e.preventDefault();
    var t = (e.clipboardData || window.clipboardData).getData('text').slice(0, 4096);
    for (var i = 0; i < t.length; i++) {
      var c = t[i], code = HV.codeOf(c), ch = c === '\n' ? 13 : c.codePointAt(0), sh = c !== c.toLowerCase() || '~!@#$%^&*()_+{}|:"<>?'.indexOf(c) >= 0;
      send(HV.key(1, code, sh ? 1 : 0, ch)); send(HV.key(0, code, sh ? 1 : 0, ch));
    }
  });
  layout();
  cv.focus();
})();
