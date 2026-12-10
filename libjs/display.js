// display.js - the machine's display, on the page.
//
// The Worker ships batches of command frames ([len, type, ...payload],
// gui-device.js); this replays them onto an offscreen canvas and copies
// it to the visible one on PRESENT, so a half-drawn frame is never seen.
// A guest that never sends PRESENT is drawing in immediate mode, and
// every batch is shown as it arrives.
//
// The other direction: pointer, wheel and key events on the canvas
// become event frames for the guest. Mouse moves are coalesced to one
// per animation frame.
//
// Colours are 0x00RRGGBB. In an image (IMGDEF) the top byte is
// transparency: 0 is opaque, 255 is fully transparent.

import { CMD, RGB_ABGR } from './gui-device.js';
// GUI_PTR_* (libjs/guest/gui.h) as CSS cursors
const POINTERS = ['default', 'text', 'nwse-resize', 'pointer', 'move', 'wait', 'crosshair', 'none', 'none', 'col-resize'];
const PTR_LOCK = 8;
import { RingReader, FbConsumer } from './shared.js';

// TEXT2's fonts (GUI_* in libjs/guest/gui.h): a weight and a family, each
// family a chain that ends somewhere distinct on Windows and on Linux. A
// scale brings a wide face down to about the first sans face's width, as
// the window kit guesses a string's width without measuring it.
const MONO = 'ui-monospace, Consolas, "DejaVu Sans Mono", monospace';
const SANS = 'Tahoma, "Segoe UI", Verdana, sans-serif';
const COURIER = '"Courier New", Courier, "Nimbus Mono PS", monospace';
const LUCIDA = '"Lucida Console", "Lucida Sans Typewriter", Monaco, "Noto Sans Mono", "DejaVu Sans Mono", monospace';
const VERDANA = 'Verdana, "DejaVu Sans", "Bitstream Vera Sans", sans-serif';
const SERIF = 'Georgia, "Times New Roman", "DejaVu Serif", serif';
const FONTS = [
  ['', MONO, 1], ['', SANS, 1], ['bold ', SANS, 1],           // 0 mono, 1 sans, 2 sans bold
  ['', COURIER, 1], ['', LUCIDA, 1],                           // 3, 4: two more monospaced
  ['', VERDANA, 0.95], ['bold ', VERDANA, 0.95],               // 5, 6: a wider sans, and bold
  ['', SERIF, 1], ['bold ', SERIF, 1],                         // 7, 8: a serif, and bold
];
const fontCss = (font, size) => {
  const [weight, family, k] = FONTS[font] || FONTS[font ? 1 : 0];
  return `${weight}${Math.max(4, size) * k}px ${family}`;
};

const css = rgb => '#' + ((rgb >>> 0) & 0xffffff).toString(16).padStart(6, '0');
const inRect = (r, x, y) => x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
const cutRect = (a, b) => {
  const x = Math.max(a.x, b.x), y = Math.max(a.y, b.y);
  return { x, y, w: Math.min(a.x + a.w, b.x + b.w) - x, h: Math.min(a.y + a.h, b.y + b.h) - y };
};

export class Display {
  constructor(canvas, send) {
    this.canvas = canvas;
    this.send = send;
    this.width = canvas.width;
    this.height = canvas.height;
    this.back = document.createElement('canvas');
    this.back.width = this.width;
    this.back.height = this.height;
    this.ctx = this.back.getContext('2d');
    this.front = canvas.getContext('2d');
    this.images = new Map();
    this.clipped = false;
    this.presentMode = false;            // true once the guest has sent a PRESENT
    this.framesDrawn = 0;
    this.commandsDrawn = 0;
    this.recordText = false; this.texts = []; this.shownText = [];
    this.clear();
    this.listen();
  }

  clear() {
    this.ctx.fillStyle = '#000';
    this.ctx.fillRect(0, 0, this.width, this.height);
    this.front.fillStyle = '#000';
    this.front.fillRect(0, 0, this.width, this.height);
    this.presentMode = false;
  }

  // What the worker put in the shared ring and has not been drawn yet,
  // drawn now (attachShared; nothing on the message path, whose frames
  // arrive in order with everything else)
  drainRing() {}

  resize(w, h) {
    if (w === this.width && h === this.height) return;
    this.width = this.canvas.width = this.back.width = w;
    this.height = this.canvas.height = this.back.height = h;
    this.clipped = false;
    this.clear();
    // The size arrives by message, the frames through the ring, so a
    // first frame can come before this and be cleared by it: the guest is
    // told (a resize event, if it asked for them) and draws again.
    if (this.send) this.send({ kind: 'resize', w, h });
  }

  // The shared path (shared.js): commands come out of a ring in shared
  // memory, read once per animation frame, and framebuffer frames out of
  // a triple buffer. Nothing is posted; the page draws at display rate.
  attachShared({ ring, fb }) {
    this.ring = new RingReader(ring);
    this.fb = new FbConsumer(fb);
    this.fbGen = -1;
    this.shared = true;
    const pump = () => {
      const words = this.ring.read();
      if (words) this.drawCoalesced(words);
    };
    this.drainRing = pump;
    const loop = () => { pump(); requestAnimationFrame(loop); };
    requestAnimationFrame(loop);
    // A hidden page gets no animation frames. Keep emptying the ring
    // anyway, more slowly, so the Worker never has to hold commands back
    // (or, eventually, drop them) because nobody is looking; the message
    // path draws in a hidden tab too.
    setInterval(() => { if (document.hidden) pump(); }, 200);
  }

  // One screen refresh's worth of commands, drawn once.
  //
  // The screen changes only where the guest said so -- at a PRESENT, or a
  // framebuffer frame -- never at the end of a batch: a batch can end in
  // the middle of a frame the guest is still drawing, and showing that is
  // flicker. So the batch is cut after its last present point: everything
  // up to there is drawn, from the last full-screen command before it
  // (CLEAR, FB, FBREF: what came earlier is covered, so only the state
  // commands among it are replayed), and shown once; what follows is the
  // start of the next frame, drawn off screen and shown when its own
  // present arrives. A guest that never presents is drawing in immediate
  // mode, and each batch is shown as it comes.
  drawCoalesced(words) {
    let lastPresent = -1, end = 0;
    for (let i = 0; i < words.length && words[i] >= 2; i += words[i]) {
      const t = words[i + 1];
      if (t === CMD.PRESENT || t === CMD.FB || t === CMD.FBREF) { lastPresent = i; end = i + words[i]; }
    }
    this.coalescing = true;
    if (lastPresent < 0) {
      this.draw(words);
      this.coalescing = false;
      if (!this.presentMode) this.present();
      return;
    }
    // ... and BLIT8's frame (RGB) over the whole display, with no clip
    // narrower than it in force
    let full = -1, clipped = !!this.clipRect && !this.covers(this.clipRect.x, this.clipRect.y, this.clipRect.w, this.clipRect.h);
    for (let i = 0; i < end; i += words[i]) {
      const t = words[i + 1];
      if (t === CMD.CLEAR || t === CMD.FB || t === CMD.FBREF) full = i;
      else if (t === CMD.CLIP) clipped = !this.covers(words[i + 2], words[i + 3], words[i + 4], words[i + 5]);
      else if (t === CMD.NOCLIP) clipped = false;
      else if (t === CMD.RGB && !clipped) {
        const w = words[i + 4], h = words[i + 5], dw = words[i + 6];
        let dh = words[i + 7];
        if ((dh & ~0xffff) === RGB_ABGR) dh &= 0xffff;
        if (this.covers(words[i + 2], words[i + 3], dw > 0 ? dw : w, dh > 0 ? dh : h)) full = i;
      }
    }
    if (full > 0) {
      const keep = [];
      for (let i = 0; i < full; i += words[i]) {
        const t = words[i + 1];
        if (t === CMD.SIZE || t === CMD.IMGDEF || t === CMD.CLIP || t === CMD.NOCLIP || t === CMD.CURSOR)
          for (let k = 0; k < words[i]; k++) keep.push(words[i + k]);
      }
      if (keep.length) this.draw(Int32Array.from(keep));
      this.draw(words.subarray(full, end));
    } else this.draw(words.subarray(0, end));
    this.presentMode = true;
    this.coalescing = false;
    this.present();
    if (end < words.length) {
      this.coalescing = true;
      this.draw(words.subarray(end));
      this.coalescing = false;
    }
  }

  // A rectangle over the whole display
  covers(x, y, w, h) { return x <= 0 && y <= 0 && x + w >= this.width && y + h >= this.height; }

  // Throw away whatever is waiting in the ring (a reset).
  discard() { if (this.ring) this.ring.read(); }

  // Draw w x h pixels of 0x00RRGGBB, scaled to the display. Converted to
  // RGBA only when they are new (gen), so a frame drawn twice costs one
  // drawImage the second time.
  // hm is the height word from the device: h | (mode << 16). In
  // column-major mode (1) the pixels are w columns of h, which is an image
  // h wide and w tall; a transform that swaps the axes draws it upright.
  blitPixels(pixels, w, hm, gen) {
    const mode = hm >>> 16, h = hm & 0xffff;
    const iw = mode ? h : w, ih = mode ? w : h;
    if (!this.fbCanvas || this.fbCanvas.width !== iw || this.fbCanvas.height !== ih) {
      this.fbCanvas = document.createElement('canvas');
      this.fbCanvas.width = iw; this.fbCanvas.height = ih;
      this.fbImage = new ImageData(iw, ih);
      this.fbGen = -1;
    }
    if (gen === undefined || gen !== this.fbGen) {
      const px = new Uint32Array(this.fbImage.data.buffer);
      for (let k = 0; k < w * h; k++) {
        const v = pixels[k];
        // 0x00RRGGBB in, RGBA bytes out (little-endian: ABGR in a word)
        px[k] = 0xff000000 | ((v & 0xff) << 16) | (v & 0xff00) | ((v >> 16) & 0xff);
      }
      this.fbCanvas.getContext('2d').putImageData(this.fbImage, 0, 0);
      if (gen !== undefined) this.fbGen = gen;
    }
    this.ctx.imageSmoothingEnabled = false;
    if (mode) {
      // source (u across, v down) -> display (x = v, y = u), scaled
      this.ctx.setTransform(0, this.height / h, this.width / w, 0, 0, 0);
      this.ctx.drawImage(this.fbCanvas, 0, 0);
      this.ctx.setTransform(1, 0, 0, 1, 0, 0);
    } else this.ctx.drawImage(this.fbCanvas, 0, 0, this.width, this.height);
    this.framesBlitted = (this.framesBlitted | 0) + 1;
    this.presentMode = true;
    this.present();
  }

  present() {
    if (this.coalescing) return;          // drawCoalesced presents once at the end
    this.front.drawImage(this.back, 0, 0);
    this.framesDrawn++;
    if (this.recordText) this.shownText = this.texts.slice();
  }

  // For tests: with recordText on, shownText is every string the last
  // presented frame drew, as { x, y, s }. A canvas cannot be read back as
  // text, and this is the next best thing to reading the screen.
  //
  // A frame with no CLEAR (the C4IX desktop's damage redraw) paints over
  // part of the one before, so the record does too: a rectangle it fills
  // inside its clip covers earlier frames' strings there, and a string it
  // draws outside its clip is not shown. Within a frame nothing covers
  // anything, as before.
  noteText(x, y, s) {
    if (!this.recordText) return;
    if (this.partial && this.clipRect && !inRect(this.clipRect, x, y)) return;
    this.texts.push({ x, y, s, gen: this.textGen | 0 });
  }
  noteRect(x, y, w, h) {
    if (!this.recordText || !this.partial) return;
    let r = { x, y, w, h };
    if (this.clipRect) r = cutRect(r, this.clipRect);
    if (r.w <= 0 || r.h <= 0) return;
    const g = this.textGen | 0;
    this.texts = this.texts.filter(t => t.gen === g || !inRect(r, t.x, t.y));
  }

  draw(words) {
    const c = this.ctx;
    let i = 0;
    while (i < words.length) {
      const len = words[i], type = words[i + 1], p = i + 2;
      if (len < 2 || i + len > words.length) break;
      this.commandsDrawn++;
      switch (type) {
        case CMD.CLEAR:
          c.fillStyle = css(words[p]); c.fillRect(0, 0, this.width, this.height);
          this.texts = [];
          this.partial = false;
          break;
        case CMD.RECT:
          c.fillStyle = css(words[p + 4]); c.fillRect(words[p], words[p + 1], words[p + 2], words[p + 3]);
          this.noteRect(words[p], words[p + 1], words[p + 2], words[p + 3]);
          break;
        case CMD.RECTO:
          c.strokeStyle = css(words[p + 4]); c.lineWidth = 1;
          c.strokeRect(words[p] + 0.5, words[p + 1] + 0.5, words[p + 2] - 1, words[p + 3] - 1); break;
        case CMD.LINE:
          c.strokeStyle = css(words[p + 4]); c.lineWidth = 1;
          c.beginPath(); c.moveTo(words[p] + 0.5, words[p + 1] + 0.5);
          c.lineTo(words[p + 2] + 0.5, words[p + 3] + 0.5); c.stroke(); break;
        case CMD.CIRCLE:
          c.beginPath(); c.arc(words[p], words[p + 1], Math.max(0, words[p + 2]), 0, Math.PI * 2);
          if (words[p + 4]) { c.fillStyle = css(words[p + 3]); c.fill(); }
          else { c.strokeStyle = css(words[p + 3]); c.lineWidth = 1; c.stroke(); }
          break;
        case CMD.TEXT: {
          const n = Math.max(0, Math.min(words[p + 4], (len - 7) * 4));
          let s = '';
          for (let k = 0; k < n; k++) s += String.fromCharCode((words[p + 5 + (k >> 2)] >>> ((k & 3) * 8)) & 0xff);
          c.fillStyle = css(words[p + 2]);
          c.font = `${Math.max(4, words[p + 3])}px ui-monospace, "JetBrains Mono", monospace`;
          c.textBaseline = 'top';
          c.fillText(s, words[p], words[p + 1]);
          this.noteText(words[p], words[p + 1], s);
          break;
        }
        case CMD.TEXT2: {
          // Text with a face and, for a character grid, a fixed advance:
          // each character exactly `advance` pixels after the last.
          const n = Math.max(0, Math.min(words[p + 6], (len - 9) * 4));
          const font = words[p + 4], adv = words[p + 5];
          c.fillStyle = css(words[p + 2]);
          c.font = fontCss(font, words[p + 3]);
          c.textBaseline = 'top';
          let s = '';
          for (let k = 0; k < n; k++) s += String.fromCharCode((words[p + 7 + (k >> 2)] >>> ((k & 3) * 8)) & 0xff);
          this.noteText(words[p], words[p + 1], s);
          if (!adv) c.fillText(s, words[p], words[p + 1]);
          else for (let k = 0; k < n; k++) if (s[k] !== ' ') c.fillText(s[k], words[p] + k * adv, words[p + 1]);
          break;
        }
        case CMD.PIXEL:
          c.fillStyle = css(words[p + 2]); c.fillRect(words[p], words[p + 1], 1, 1); break;
        case CMD.PRESENT:
          this.presentMode = true;
          this.present();
          this.textGen = (this.textGen | 0) + 1;
          this.partial = true;
          break;
        case CMD.SIZE:
          this.resize(Math.max(1, words[p]), Math.max(1, words[p + 1])); break;
        case CMD.CURSOR:
          // the pointer the guest wants here; it takes effect at once.
          // GUI_PTR_LOCK: the mouse locked to the display from the next
          // click on it (browsers lock it only for one), until Esc
          this.canvas.style.cursor = POINTERS[words[p]] || 'default';
          this.lockWanted = words[p] === PTR_LOCK;
          this.canvas.title = this.lockWanted ? 'Click to capture the mouse; Esc releases it' : '';
          if (!this.lockWanted && document.pointerLockElement === this.canvas) document.exitPointerLock();
          break;
        case CMD.IMGDEF: {
          const id = words[p], w = words[p + 1], h = words[p + 2];
          if (w <= 0 || h <= 0 || w * h > len - 5) break;
          const img = new ImageData(w, h);
          for (let k = 0; k < w * h; k++) {
            const v = words[p + 3 + k];
            img.data[k * 4] = (v >> 16) & 0xff;
            img.data[k * 4 + 1] = (v >> 8) & 0xff;
            img.data[k * 4 + 2] = v & 0xff;
            img.data[k * 4 + 3] = 255 - ((v >>> 24) & 0xff);
          }
          const cv = document.createElement('canvas');
          cv.width = w; cv.height = h;
          cv.getContext('2d').putImageData(img, 0, 0);
          this.images.set(id, cv);
          break;
        }
        case CMD.GUEST: {
          // a hypervisor machine's screen (hvhub.js viewSource: its canvas),
          // scaled into x, y, w x h inside the clip: Machines' view of it
          const src = this.guestSource ? this.guestSource(words[p]) : null;
          if (src && src.width && src.height && words[p + 3] > 0 && words[p + 4] > 0)
            c.drawImage(src, words[p + 1], words[p + 2], words[p + 3], words[p + 4]);
          break;
        }
        case CMD.IMG: {
          const cv = this.images.get(words[p]);
          if (cv) c.drawImage(cv, words[p + 1], words[p + 2]);
          break;
        }
        case CMD.CLIP:
          if (this.clipped) c.restore();
          c.save(); c.beginPath(); c.rect(words[p], words[p + 1], words[p + 2], words[p + 3]); c.clip();
          this.clipped = true;
          this.clipRect = { x: words[p], y: words[p + 1], w: words[p + 2], h: words[p + 3] };
          break;
        case CMD.FB: {
          // A whole framebuffer, carried in the stream (the message path).
          const w = words[p], hm = words[p + 1], h = hm & 0xffff;
          if (w <= 0 || h <= 0 || w * h > len - 4) break;
          this.blitPixels(words.subarray(p + 2, p + 2 + w * h), w, hm);
          break;
        }
        case CMD.FBREF: {
          // The shared path: the newest frame in the triple buffer. An
          // older marker in the same batch draws the same (newest) frame,
          // which is why pixels are only converted when they change.
          if (!this.fb) break;
          const f = this.fb.acquire();
          if (f.w > 0 && (f.h & 0xffff) > 0) this.blitPixels(f.pixels, f.w, f.h, f.gen);
          break;
        }
        case CMD.RGB: {
          // BLIT8's pixels, made 32-bit by the device: drawn at (x, y),
          // scaled to dw x dh without smoothing, inside any clip. The
          // worker's device makes them in ImageData's order already
          // (RGB_ABGR in dh), and they are copied as they are.
          const x = words[p], y = words[p + 1], w = words[p + 2], h = words[p + 3];
          const dw = words[p + 4];
          let dh = words[p + 5];
          const abgr = (dh & ~0xffff) === RGB_ABGR;
          if (abgr) dh &= 0xffff;
          if (w <= 0 || h <= 0 || w * h > len - 8) break;
          if (!this.rgbCanvas || this.rgbCanvas.width !== w || this.rgbCanvas.height !== h) {
            this.rgbCanvas = document.createElement('canvas');
            this.rgbCanvas.width = w; this.rgbCanvas.height = h;
            this.rgbImage = new ImageData(w, h);
          }
          const d = new Uint32Array(this.rgbImage.data.buffer);
          if (abgr) d.set(new Uint32Array(words.buffer, words.byteOffset + (p + 6) * 4, w * h));
          else for (let k = 0; k < w * h; k++) {
            const v = words[p + 6 + k];
            d[k] = 0xff000000 | ((v & 0xff) << 16) | (v & 0xff00) | ((v >> 16) & 0xff);
          }
          this.rgbCanvas.getContext('2d').putImageData(this.rgbImage, 0, 0);
          const smooth = c.imageSmoothingEnabled;
          c.imageSmoothingEnabled = false;
          c.drawImage(this.rgbCanvas, x, y, dw > 0 ? dw : w, dh > 0 ? dh : h);
          c.imageSmoothingEnabled = smooth;
          break;
        }
        case CMD.NOCLIP:
          if (this.clipped) { c.restore(); this.clipped = false; }
          this.clipRect = null;
          break;
      }
      i += len;
    }
    if (!this.presentMode) this.present();
  }

  // ---- events --------------------------------------------------------
  listen() {
    const cv = this.canvas;
    if (!cv.hasAttribute('tabindex')) cv.tabIndex = 0;
    const at = e => {
      const r = cv.getBoundingClientRect();
      return {
        x: Math.floor((e.clientX - r.left) * this.width / Math.max(1, r.width)),
        y: Math.floor((e.clientY - r.top) * this.height / Math.max(1, r.height)),
      };
    };
    let move = null;
    const flushMove = () => { if (move) { this.send(move); move = null; } };
    // Locked (GUI_PTR_LOCK), the pointer is the display's own: it moves by
    // the mouse's motion, scaled as the canvas is, and stays inside; each
    // move carries the motion too (dx, dy), coalesced like the moves
    this.locked = false;
    let lx = 0, ly = 0, fx = 0, fy = 0;
    document.addEventListener('pointerlockchange', () => {
      const was = this.locked;
      this.locked = document.pointerLockElement === cv;
      if (this.locked && !was) { lx = this.lastX | 0; ly = this.lastY | 0; fx = fy = 0; }
    });
    const lockedAt = e => {
      const r = cv.getBoundingClientRect();
      fx += e.movementX * this.width / Math.max(1, r.width);
      fy += e.movementY * this.height / Math.max(1, r.height);
      const dx = Math.trunc(fx), dy = Math.trunc(fy);
      fx -= dx; fy -= dy;
      lx = Math.min(this.width - 1, Math.max(0, lx + dx));
      ly = Math.min(this.height - 1, Math.max(0, ly + dy));
      return { x: lx, y: ly, dx, dy };
    };
    cv.addEventListener('pointermove', e => {
      const first = !move;
      if (this.locked) {
        const p = lockedAt(e);
        const sx = move && move.locked ? move.dx : 0, sy = move && move.locked ? move.dy : 0;
        move = { kind: 'move', x: p.x, y: p.y, dx: sx + p.dx, dy: sy + p.dy, locked: 1, buttons: e.buttons | 0 };
      } else {
        const p = at(e);
        this.lastX = p.x; this.lastY = p.y;
        move = { kind: 'move', ...p, buttons: e.buttons | 0 };
      }
      if (first) requestAnimationFrame(flushMove);
    });
    const where = e => this.locked ? { x: lx, y: ly } : at(e);
    cv.addEventListener('pointerdown', e => {
      cv.focus();
      if (this.lockWanted && !this.locked && cv.requestPointerLock) {
        const r = cv.requestPointerLock();
        if (r && r.catch) r.catch(() => {});
      }
      flushMove();
      this.send({ kind: 'down', ...where(e), button: e.button | 0 });
    });
    cv.addEventListener('pointerup', e => { flushMove(); this.send({ kind: 'up', ...where(e), button: e.button | 0 }); });
    cv.addEventListener('wheel', e => {
      this.send({ kind: 'wheel', ...at(e), dy: Math.sign(e.deltaY) | 0 });
      e.preventDefault();
    }, { passive: false });
    cv.addEventListener('contextmenu', e => e.preventDefault());
    const mods = e => (e.shiftKey ? 1 : 0) | (e.ctrlKey ? 2 : 0) | (e.altKey ? 4 : 0) | (e.metaKey ? 8 : 0);
    const key = kind => e => {
      if (e.metaKey) return;
      const ch = e.key.length === 1 ? e.key.charCodeAt(0) : (e.key === 'Enter' ? 10 : e.key === 'Backspace' ? 8 : e.key === 'Tab' ? 9 : e.key === 'Escape' ? 27 : 0);
      this.send({ kind, code: e.keyCode | 0, char: ch > 255 ? 0 : ch, mods: mods(e) });
      e.preventDefault();
    };
    cv.addEventListener('keydown', key('keydown'));
    cv.addEventListener('keyup', key('keyup'));
    cv.addEventListener('focus', () => this.send({ kind: 'focus', focus: 1 }));
    cv.addEventListener('blur', () => this.send({ kind: 'focus', focus: 0 }));
  }
}
