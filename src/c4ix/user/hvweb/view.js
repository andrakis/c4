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

if (typeof module !== 'undefined') module.exports = HV;

// ---- the page ----
if (typeof document !== 'undefined') (function () {
  var id = +(new URLSearchParams(location.search).get('id') || 0);
  var cv = document.getElementById('screen'), cx = cv.getContext('2d');
  var st = document.getElementById('status'), img = null, ws = null, locked = false, buttons = 0;
  var frames = 0, bytes = 0, shown = 0, pendingMove = null;
  document.getElementById('name').textContent = id ? 'machine ' + id : 'the control machine';
  fetch('/api/machines').then(function (r) { return r.json(); }).then(function (l) {
    l.forEach(function (m) { if (m.id === id) document.getElementById('name').textContent = m.name + ' (' + m.state + ')'; });
  }).catch(function () {});

  function send(b) { if (ws && ws.readyState === 1) ws.send(b); }
  function open() {
    ws = new WebSocket((location.protocol === 'https:' ? 'wss://' : 'ws://') + location.host + '/ws?id=' + id);
    ws.binaryType = 'arraybuffer';
    st.textContent = 'connecting';
    ws.onmessage = function (e) {
      if (typeof e.data === 'string') { st.textContent = 'no screen: the machine is not running'; return; }
      var m = new Uint8Array(e.data), h = HV.unpack(m, null, 0);
      if (!h) return;
      if (!img || img.width !== h.w || img.height !== h.h) {
        cv.width = h.w; cv.height = h.h;
        img = cx.createImageData(h.w, h.h);
        if (!h.anew) send(HV.ANEW);
      }
      h = HV.unpack(m, img.data, h.w);
      if (h && h.tiles) cx.putImageData(img, 0, 0, h.x0, h.y0, h.x1 - h.x0, h.y1 - h.y0);
      frames++; bytes += m.length;
      send(HV.TAKEN);
    };
    ws.onclose = function () { st.textContent = 'disconnected'; document.getElementById('again').hidden = false; };
    ws.onopen = function () { st.textContent = 'connected'; document.getElementById('again').hidden = true; };
  }
  open();
  document.getElementById('again').onclick = function () { open(); };
  setInterval(function () {
    var now = Date.now();
    if (ws && ws.readyState === 1) st.textContent = frames + ' frames/s, ' + (bytes / 1024).toFixed(1) + ' KB/s' + (img ? ', ' + img.width + 'x' + img.height : '');
    frames = 0; bytes = 0; shown = now;
  }, 1000);

  function mods(e) { return (e.shiftKey ? 1 : 0) | (e.ctrlKey ? 2 : 0) | (e.altKey ? 4 : 0); }
  function chOf(e) { return e.key.length === 1 ? e.key.codePointAt(0) : e.key === 'Enter' ? 13 : e.key === 'Backspace' ? 8 : e.key === 'Tab' ? 9 : e.key === 'Escape' ? 27 : 0; }
  cv.addEventListener('keydown', function (e) { e.preventDefault(); send(HV.key(1, e.keyCode, mods(e), chOf(e))); });
  cv.addEventListener('keyup', function (e) { e.preventDefault(); send(HV.key(0, e.keyCode, mods(e), chOf(e))); });
  cv.addEventListener('focus', function () { send(HV.focus(1)); });
  cv.addEventListener('blur', function () { send(HV.focus(0)); });
  function at(e) {
    var r = cv.getBoundingClientRect();
    return [Math.max(0, Math.min(cv.width - 1, Math.floor((e.clientX - r.left) * cv.width / r.width))),
            Math.max(0, Math.min(cv.height - 1, Math.floor((e.clientY - r.top) * cv.height / r.height)))];
  }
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
  document.getElementById('full').onclick = function () {
    cv.requestFullscreen().then(function () { if (navigator.keyboard && navigator.keyboard.lock) navigator.keyboard.lock().catch(function () {}); }).catch(function () {});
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
    if (document.activeElement !== cv) return;
    e.preventDefault();
    var t = (e.clipboardData || window.clipboardData).getData('text').slice(0, 4096);
    for (var i = 0; i < t.length; i++) {
      var c = t[i], code = HV.codeOf(c), ch = c === '\n' ? 13 : c.codePointAt(0), sh = c !== c.toLowerCase() || '~!@#$%^&*()_+{}|:"<>?'.indexOf(c) >= 0;
      send(HV.key(1, code, sh ? 1 : 0, ch)); send(HV.key(0, code, sh ? 1 : 0, ch));
    }
  });
  cv.focus();
})();
