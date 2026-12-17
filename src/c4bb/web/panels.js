// panels.js - side panels: registers, microcode listing, terminal.

import { R, REG_NAMES } from '../sim/machine.js';
import { OPNAMES } from '../sim/devices.js';

const hex = v => '0x' + (v >>> 0).toString(16).toUpperCase().padStart(8, '0');
// Named for every entry the ROM holds (89 since the fused opcodes, 79-88),
// not a hard-coded 66: the fused ones showed as ?79..?88.
const opname = i => {
  const n = (i >= 0 && i * 5 + 4 <= OPNAMES.length) ? OPNAMES.slice(i * 5, i * 5 + 4).trim() : '';
  return n || '?' + i;
};

export class RegsPanel {
  constructor(table) {
    this.table = table;
    this.rows = new Map();
    this.prev = new Map();
    const names = [...REG_NAMES, 'cycle', 'µpc', 'mode'];
    for (const n of names) {
      const tr = document.createElement('tr');
      const td1 = document.createElement('td'); td1.className = 'name'; td1.textContent = n;
      const td2 = document.createElement('td'); td2.className = 'val';
      tr.append(td1, td2);
      table.appendChild(tr);
      this.rows.set(n, tr);
    }
  }
  set(name, val) {
    const tr = this.rows.get(name);
    tr.classList.toggle('changed', this.prev.get(name) !== undefined && this.prev.get(name) !== val);
    tr.lastChild.textContent = val;
    this.prev.set(name, val);
  }
  update(m) {
    for (let i = 0; i < REG_NAMES.length; i++) {
      const n = REG_NAMES[i];
      this.set(n, n === 'IR' ? `${opname(m.regs[R.IR])} (${m.regs[R.IR]})` : hex(m.regs[i]));
    }
    this.set('cycle', String(m.cycle));
    this.set('µpc', m.upc < 0 ? 'fetch' : String(m.upc));
    this.set('mode', (m.mode ? 'protected' : 'unprotected') + (m.trapHandler ? ', ITH set' : ''));
  }
}

export class UcodePanel {
  constructor(pre, title, ucode) {
    this.pre = pre;
    this.title = title;
    this.ucode = ucode;
    // scope -> ordered step indices
    this.byScope = new Map();
    ucode.steps.forEach((s, i) => {
      if (!this.byScope.has(s.scope)) this.byScope.set(s.scope, []);
      this.byScope.get(s.scope).push(i);
    });
    this.curScope = null;
  }
  update(m, lastEvent) {
    const upc = m.upc;
    const step = upc >= 0 ? this.ucode.steps[upc] : null;
    const scope = step ? step.scope : 'fetch';
    this.title.textContent = `microcode - ${scope}`;
    const idxs = this.byScope.get(scope) || [];
    let html = '';
    for (const i of idxs) {
      const line = this.ucode.steps[i].line || '(operand fetch)';
      html += (i === upc)
        ? `<span class="cur">&raquo; ${escapeHtml(line)}</span>\n`
        : `  ${escapeHtml(line)}\n`;
    }
    this.pre.innerHTML = html;
  }
}

// A terminal with a SCREEN, not just a scrollback.
//
// It began as a pure teletype: bytes appended to one string, the whole
// string re-rendered, and every CSI sequence that was not a colour
// dropped on the floor. That is right for a shell and wrong for
// anything that repaints -- src/tests/raycast.c draws a full frame
// many times a second, and without cursor addressing each frame has to
// scroll the previous one off, which reads as a picture that will not
// hold still.
//
// So: cells, a cursor, and the sequences the c4ix terminfo entry names
// (docs/c4ix-terminal.md) -- cursor moves, erases, colours, a scroll
// region, lines and characters put in and taken out, the cursor saved,
// the alternate screen, cursor keys as ESC O A (appCursor, which the key
// handler reads), DEC's line drawing, autowrap, and the cursor's place
// reported (onReply). Scrollback is preserved -- lines simply
// accumulate, and "the screen" is the last `rows` of them, which is what
// ESC[H homes to. A program that never positions the cursor behaves
// exactly as it did before. One that sets a scroll region, or takes the
// alternate screen, gets a screen of exactly `rows` lines first (fill),
// and what scrolls inside the region does not reach the scrollback.
//
// The cursor is drawn where it is, as an underline that blinks while
// the terminal has the focus (a DOS or Linux console's), and steady
// when it has not. A program that hides it (ESC[?25l, a full-screen
// one) hides it here too, until ESC[?25h.

// DEC's line drawing (ESC ( 0), ` to ~, as Unicode
const ACS = '◆▒␉␌␍␊°±░☼┘┐┌└┼' +
            '⎺⎻─⎼⎽├┤┴┬│≤≥π≠£·';
const BLANK = Object.freeze({ ch: ' ', style: '' });

export class Terminal {
  constructor(el, rows = 25, cols = 80) {
    this.el = el;
    this.rows = rows;
    this.cols = cols;
    this.maxLines = 1000;
    this.onReply = null;        // what the terminal says back (ESC[6n), as typed keys
    if (el) { el.classList.add('c4-term'); cursorStyle(); }
    this.clear();
  }

  clear() {
    this.lines = [[]];          // each row: array of { ch, style }
    this.cy = 0;
    this.cx = 0;
    this.state = { fg: null, bg: null, bold: false, underline: false, reverse: false };
    this.pending = '';
    this.carry = '';            // an escape sequence split across writes
    this.u8 = [];               // a UTF-8 character's bytes so far ...
    this.u8n = 0;               // ... of how many (0: between characters)
    this.u8cp = 0;
    this.cursorHidden = false;
    this.wrap = false;           // deferred-wrap armed at the last column
    this.noWrap = false;         // ESC[?7l: the last column is written over
    this.appCursor = false;      // ESC[?1h: the cursor keys send ESC O A
    this.g0 = false;             // ESC ( 0: line drawing
    this.top = 0;                // the scroll region, screen rows top to bot
    this.bot = this.rows - 1;
    this.saved = [null, null];   // ESC 7: the main screen's, and the alternate one's
    this.main = null;            // on the alternate screen: the main one's lines and cursor
    this.flushTimer = null;
    if (this.el) this.el.innerHTML = '';
  }

  write(byte) {
    this.pending += String.fromCharCode(byte);
    if (!this.flushTimer) this.flushTimer = setTimeout(() => this.flush(), 16);
  }
  writeString(s) { for (const c of s) this.write(c.charCodeAt(0)); }

  backspace() {
    this.flush();
    if (this.cx > 0) {
      this.cx--;
      const row = this.lines[this.cy];
      if (row && this.cx < row.length) row[this.cx] = { ch: ' ', style: '' };
      this.render();
    }
  }

  flush() {
    this.flushTimer = null;
    if (!this.pending) return;
    const s = this.pending;
    this.pending = '';
    this.feed(s);
    this.render();
  }

  // ---- the byte stream ----

  feed(s) {
    s = this.carry + s;
    this.carry = '';
    let i = 0;
    while (i < s.length) {
      if (s[i] === '\x1b') {
        if (this.u8n) this.u8flush();   // a character cut short: its bytes as Latin-1
        const rest = s.slice(i);
        let m = /^\x1b\[([<=>?]?)([0-9;]*)([ -/]*)([@-~])/.exec(rest);
        if (m) { this.csi(m[1], m[2], m[3], m[4]); i += m[0].length; continue; }
        if ((m = /^\x1b[()*+#%](.)/s.exec(rest))) { if (rest[1] === '(') this.g0 = m[1] === '0'; i += 2 + 1; continue; }
        if ((m = /^\x1b[\]_P^][^\x07\x1b]*(\x07|\x1b\\)/.exec(rest))) { i += m[0].length; continue; }   // OSC and its kin: dropped
        if ((m = /^\x1b([^[\]()*+#%_P^])/.exec(rest))) { this.esc(m[1]); i += 2; continue; }
        // Nothing matched yet. A sequence can be split across writes --
        // bytes arrive one at a time -- so hold a short tail back and
        // retry when more arrives; anything longer than a plausible
        // sequence is malformed and gets skipped.
        if (s.length - i < (/^\x1b[\]_P^]/.test(rest) ? 512 : 16)) { this.carry = rest; return; }
        i++;
        continue;
      }
      this.putc(s[i]);
      i++;
    }
  }

  ensure() {
    while (this.lines.length <= this.cy) this.lines.push([]);
    if (this.lines.length > this.maxLines) {
      const drop = this.lines.length - this.maxLines;
      this.lines.splice(0, drop);
      this.cy -= drop;
      if (this.cy < 0) this.cy = 0;
    }
  }

  // The screen is the last `rows` lines; everything above is scrollback.
  // ESC[H homes to the top of that window, so a program drawing exactly
  // `rows` lines per frame lands on the same rows every time.
  home() { return Math.max(0, this.lines.length - this.rows); }
  row() { return this.cy - this.home(); }                  // the cursor's screen row
  setRow(r) { this.cy = this.home() + Math.max(0, Math.min(this.rows - 1, r)); this.ensure(); }
  // a whole screen of lines, for what moves rows about on it
  fill() {
    const r = this.row();
    while (this.lines.length < this.rows) this.lines.push([]);
    this.cy = this.home() + r;
  }
  whole() { return this.top === 0 && this.bot === this.rows - 1 && !this.main; }

  // screen rows a to b (inclusive) up by n, blanks in at b; down, blanks in at a
  scrollUp(a, b, n) {
    this.fill();
    n = Math.min(n, b - a + 1);
    if (n <= 0) return;
    const h = this.home();
    this.lines.splice(h + a, n);
    this.lines.splice(h + b - n + 1, 0, ...Array.from({ length: n }, () => []));
  }
  scrollDown(a, b, n) {
    this.fill();
    n = Math.min(n, b - a + 1);
    if (n <= 0) return;
    const h = this.home();
    this.lines.splice(h + b - n + 1, n);
    this.lines.splice(h + a, 0, ...Array.from({ length: n }, () => []));
  }

  // LF and ESC D: down a line. With the whole screen the region (and not
  // the alternate one), the screen moves down the lines, the scrollback
  // growing; otherwise the region scrolls at its foot.
  index() {
    this.wrap = false;
    if (this.whole()) { this.cy++; this.ensure(); return; }
    this.fill();
    const r = this.row();
    if (r === this.bot) this.scrollUp(this.top, this.bot, 1);
    else if (r < this.rows - 1) this.cy++;
  }
  // ESC M: up a line, the region scrolling at its head
  rindex() {
    this.wrap = false;
    this.fill();
    const r = this.row();
    if (r === this.top) this.scrollDown(this.top, this.bot, 1);
    else if (r > 0) this.cy--;
  }

  // Output is UTF-8 (B6 of plan-btop.md): each character in a cell, a
  // wide one (wcwidth's East Asian ranges) in two, the second empty; one
  // with no width dropped. Bytes that are not UTF-8 are Latin-1, as all
  // bytes were before.
  putc(c) {
    const code = c.charCodeAt(0);
    if (this.u8n) {
      if (code >= 0x80 && code < 0xc0) {
        this.u8cp = this.u8cp * 64 + (code & 63);
        this.u8.push(code);
        if (this.u8.length === this.u8n) {
          const u = this.u8cp, b0 = this.u8[0];
          this.u8n = 0; this.u8 = [];
          // too long a form, or past Unicode: "?"
          this.putu(u > 0x10ffff || (b0 === 0xe0 && u < 0x800) || (b0 === 0xf0 && u < 0x10000) ? 0x3f : u);
        }
        return;
      }
      this.u8flush();
    }
    if (code >= 0xc2 && code <= 0xf4) {
      this.u8n = code < 0xe0 ? 2 : code < 0xf0 ? 3 : 4;
      this.u8 = [code];
      this.u8cp = code & (code < 0xe0 ? 31 : code < 0xf0 ? 15 : 7);
      return;
    }
    this.put1(c);
  }
  u8flush() {
    const b = this.u8;
    this.u8n = 0; this.u8 = [];
    for (const x of b) this.put1(String.fromCharCode(x));
  }
  putu(u) {
    if ((u >= 0x300 && u <= 0x36f) || (u >= 0x200b && u <= 0x200f) || (u >= 0xfe00 && u <= 0xfe0f)) return;
    this.put1(String.fromCodePoint(u));
    if ((u >= 0x1100 && u <= 0x115f) || (u >= 0x2e80 && u <= 0xa4cf && u !== 0x303f) ||
        (u >= 0xac00 && u <= 0xd7a3) || (u >= 0xf900 && u <= 0xfaff) || (u >= 0xfe30 && u <= 0xfe4f) ||
        (u >= 0xff00 && u <= 0xff60) || (u >= 0xffe0 && u <= 0xffe6) || (u >= 0x1f300 && u <= 0x1f64f) ||
        (u >= 0x1f900 && u <= 0x1f9ff) || (u >= 0x20000 && u <= 0x3fffd)) this.put1('');
  }

  // one character, a byte's or a decoded one ('': a wide one's second cell)
  put1(c) {
    const code = c.charCodeAt(0);
    if (c === '\n' || code === 11 || code === 12) { this.cx = 0; this.index(); return; }   // a tty turns \n into \r\n
    if (c === '\r') { this.wrap = false; this.cx = 0; return; }
    if (code === 8) { this.wrap = false; if (this.cx > 0) this.cx--; return; }
    if (code === 9) { this.wrap = false; this.cx = Math.min(this.cols - 1, (this.cx + 8) & ~7); return; }
    if (code < 32) return;
    if (this.g0 && code >= 0x60 && code <= 0x7e) c = ACS[code - 0x60];
    // Deferred wrap, as a real terminal does it: filling the last
    // column does NOT move the cursor, it arms a pending wrap that the
    // NEXT printable character takes. Wrapping eagerly costs a line
    // every time a program writes a full-width row -- which a
    // full-screen program does on every row of every frame.
    if (this.wrap) { this.cx = 0; this.index(); }
    this.ensure();
    const row = this.lines[this.cy];
    while (row.length < this.cx) row.push({ ch: ' ', style: '' });
    row[this.cx] = { ch: c, style: sgrStyle(this.state) };
    this.cx++;
    if (this.cx >= this.cols) { this.cx = this.cols - 1; this.wrap = !this.noWrap; }
  }

  blank(row, from, to) {
    const r = this.lines[row];
    if (!r) return;
    for (let i = from; i < to && i < r.length; i++) r[i] = { ch: ' ', style: '' };
    if (to >= r.length) r.length = Math.min(r.length, from);
  }

  // ESC 7 / ESC 8 (and CSI s / u): the cursor, its attributes, its character
  // set; each screen's own, as xterm has them (ncurses saves one on the
  // alternate screen, and ?1049l brings back the main one's)
  save() { this.saved[this.main ? 1 : 0] = { r: this.row(), cx: this.cx, state: { ...this.state }, g0: this.g0 }; }
  restore() {
    const s = this.saved[this.main ? 1 : 0] || { r: 0, cx: 0, state: { fg: null, bg: null, bold: false, underline: false, reverse: false }, g0: false };
    this.setRow(s.r);
    this.cx = Math.min(s.cx, this.cols - 1);
    this.state = { ...s.state };
    this.g0 = s.g0;
    this.wrap = false;
  }
  // to the alternate screen, blank (on), or back to the main one
  screen(on) {
    if (!on === !this.main) return;
    const r = this.row();
    if (on) {
      this.main = { lines: this.lines };
      this.lines = Array.from({ length: this.rows }, () => []);
    } else {
      this.lines = this.main.lines;
      this.main = null;
    }
    this.cy = this.home() + Math.min(r, this.rows - 1);
    this.ensure();
    this.wrap = false;
  }

  mode(n, on) {
    if (n === 1) this.appCursor = on;
    else if (n === 7) { this.noWrap = !on; this.wrap = false; }
    else if (n === 25) this.cursorHidden = !on;
    else if (n === 47 || n === 1047) this.screen(on);
    else if (n === 1049) { if (on) { this.save(); this.screen(true); } else { this.screen(false); this.restore(); } }
  }

  esc(c) {
    if (c === '7') this.save();
    else if (c === '8') this.restore();
    else if (c === 'D') this.index();
    else if (c === 'E') { this.cx = 0; this.index(); }
    else if (c === 'M') this.rindex();
    else if (c === 'c') this.clear();          // the screen, modes and scrollback as new
    // ESC = and ESC > (the keypad's modes) and the rest: nothing here
  }

  csi(prefix, param, inter, final) {
    if (inter || (prefix && prefix !== '?')) return;   // ESC[>c and the like: not ours
    const a = param.split(';').map(n => n === '' ? 0 : +n);
    if (final === 'h' || final === 'l') {
      if (prefix === '?') for (const n of a) this.mode(n, final === 'h');
      return;                                   // ANSI's modes: ignored
    }
    if (prefix) return;
    if (final === 'm') {
      applySgr(this.state, param.length ? a : [0]);
      return;
    }
    const n = a[0] || 1;
    this.wrap = false;                          // any movement cancels a pending wrap
    const r = this.row();
    if (final === 'H' || final === 'f') {
      this.setRow(Math.max(1, a[0] || 1) - 1);
      this.cx = Math.min(this.cols - 1, Math.max(1, a[1] || 1) - 1);
    }
    // up and down stop at the scroll region's edge, from inside it
    else if (final === 'A') this.setRow(Math.max(r >= this.top ? this.top : 0, r - n));
    else if (final === 'B') this.setRow(Math.min(r <= this.bot ? this.bot : this.rows - 1, r + n));
    else if (final === 'C') { this.cx = Math.min(this.cols - 1, this.cx + n); }
    else if (final === 'D') { this.cx = Math.max(0, this.cx - n); }
    else if (final === 'E') { this.cx = 0; this.setRow(r + n); }
    else if (final === 'F') { this.cx = 0; this.setRow(r - n); }
    else if (final === 'G' || final === '`') { this.cx = Math.min(this.cols - 1, Math.max(0, (a[0] || 1) - 1)); }
    else if (final === 'd') this.setRow(n - 1);
    else if (final === 'J') {
      const mode = a[0] || 0;
      const top = this.home();
      if (mode === 2 || mode === 3) {
        while (this.lines.length < this.rows) this.lines.push([]);
        const t = this.lines.length - this.rows;
        for (let r = t; r < this.lines.length; r++) this.lines[r] = [];
        this.cy = t; this.cx = 0;
      } else if (mode === 0) {
        this.blank(this.cy, this.cx, this.cols);
        for (let r = this.cy + 1; r < this.lines.length; r++) this.lines[r] = [];
      } else {
        for (let r = top; r < this.cy; r++) this.lines[r] = [];
        this.blank(this.cy, 0, this.cx + 1);
      }
    }
    else if (final === 'K') {
      const mode = a[0] || 0;
      if (mode === 0) this.blank(this.cy, this.cx, this.cols);
      else if (mode === 1) this.blank(this.cy, 0, this.cx + 1);
      else this.blank(this.cy, 0, this.cols);
    }
    // lines in and out, inside the scroll region; the cursor to the row's start
    else if (final === 'L') { if (r >= this.top && r <= this.bot) { this.scrollDown(r, this.bot, n); this.cx = 0; } }
    else if (final === 'M') { if (r >= this.top && r <= this.bot) { this.scrollUp(r, this.bot, n); this.cx = 0; } }
    else if (final === 'S') this.scrollUp(this.top, this.bot, n);
    else if (final === 'T') this.scrollDown(this.top, this.bot, n);
    // characters in, out and blanked at the cursor
    else if (final === '@' || final === 'P' || final === 'X') {
      this.ensure();
      const row = this.lines[this.cy];
      const k = Math.min(n, this.cols - this.cx);
      while (row.length < this.cx) row.push(BLANK);
      if (final === '@') { row.splice(this.cx, 0, ...Array.from({ length: k }, () => ({ ...BLANK }))); row.length = Math.min(row.length, this.cols); }
      else if (final === 'P') row.splice(this.cx, k);
      else this.blank(this.cy, this.cx, this.cx + k < row.length ? this.cx + k : this.cols);
    }
    else if (final === 'r') {
      const t = (a[0] || 1) - 1, b = Math.min(this.rows, a[1] || this.rows) - 1;
      if (t < b) { this.fill(); this.top = t; this.bot = b; this.setRow(0); this.cx = 0; }
    }
    else if (final === 's') this.save();
    else if (final === 'u') this.restore();
    else if (final === 'n') {
      if (a[0] === 6 && this.onReply) this.onReply(`\x1b[${r + 1};${this.cx + 1}R`);
      else if (a[0] === 5 && this.onReply) this.onReply('\x1b[0n');
    }
    // anything else: recognised and dropped, as before
  }

  // The screen as test-vt reads it (src/tests/vt/README.md): its rows,
  // the cursor, the modes. What it said back is the caller's to add.
  screenText() {
    while (this.lines.length < this.rows) this.lines.push([]);
    const h = this.home(), out = [];
    for (let r = h; r < h + this.rows; r++) out.push(this.lines[r].map(c => c.ch).join('').replace(/ +$/, ''));
    out.push(`-- cursor ${this.row() + 1},${this.cx + 1}`);
    out.push(`-- modes appcur=${+this.appCursor} hidden=${+this.cursorHidden} alt=${+!!this.main} autowrap=${+!this.noWrap}`);
    return out.join('\n');
  }

  // ---- rendering ----

  toHtml() {
    let html = '';
    const cur = this.cursorHidden ? -1 : this.cy;
    for (let r = 0; r < this.lines.length; r++) {
      const row = this.lines[r];
      let end = row.length;
      while (end > 0 && row[end - 1].ch === ' ' && !row[end - 1].style) end--;
      // the cursor's cell: one of the row's, or past its end (the
      // prompt's, usually), where it is an empty cell of its own
      const cx = r === cur ? this.cx : -1;
      let i = 0;
      while (i < end) {
        if (i === cx) {
          const c = row[i];
          html += `<span class="c4-term-cursor"${c.style ? ` style="${c.style}"` : ''}>${escapeHtml(c.ch)}</span>`;
          i++;
          continue;
        }
        const style = row[i].style;
        let j = i;
        let chunk = '';
        while (j < end && j !== cx && row[j].style === style) { chunk += row[j].ch; j++; }
        html += style ? `<span style="${style}">${escapeHtml(chunk)}</span>` : escapeHtml(chunk);
        i = j;
      }
      if (cx >= end) {
        // blanks up to it, so it stands where the next character goes
        html += ' '.repeat(cx - end) + `<span class="c4-term-cursor c4-term-cursor-pad"></span>`;
      }
      if (r < this.lines.length - 1) html += '\n';
    }
    return html;
  }

  render() {
    if (!this.el) return;
    this.el.innerHTML = this.toHtml();
    this.el.scrollTop = this.el.scrollHeight;
  }
}

// The cursor's look, once per document, first in <head> so a page's own
// stylesheet can restyle it: an underline in the text's colour, blinking
// while the terminal is focused. Past the end of a row it is a cell of
// its own, a character wide, with nothing in it to copy.
let cursorStyled = false;
function cursorStyle() {
  if (cursorStyled || typeof document === 'undefined') return;
  cursorStyled = true;
  const s = document.createElement('style');
  s.textContent =
    '.c4-term-cursor { box-shadow: inset 0 -0.2em 0 currentColor; }\n' +
    '.c4-term-cursor-pad { display: inline-block; width: 1ch; height: 1em; vertical-align: text-bottom; }\n' +
    '.c4-term:focus .c4-term-cursor { animation: c4-term-blink 1.06s step-end infinite; }\n' +
    '@keyframes c4-term-blink { 50% { box-shadow: none; } }\n';
  document.head.prepend(s);
}

function escapeHtml(s) {
  return s.replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;');
}

// ---- ANSI SGR -> inline-styled HTML ----
//
// mandel.c (the only image that colors its output) emits exactly
// ESC[48;05;Nm (256-color background) and ESC[0m (reset) - see
// src/tests/mandel.c:106. Handled generally (fg/bg, 16 + 256-color,
// bold, underline, reverse) so any future colored program works too.
// Cursor movement, erase and mode sequences are handled by Terminal
// above, against its cell grid; anything still unrecognised is
// consumed rather than rendered as literal bytes.

const XTERM256 = (() => {
  const base = ['#000000', '#cd0000', '#00cd00', '#cdcd00', '#0000ee', '#cd00cd', '#00cdcd', '#e5e5e5',
                '#7f7f7f', '#ff0000', '#00ff00', '#ffff00', '#5c5cff', '#ff00ff', '#00ffff', '#ffffff'];
  const steps = [0, 95, 135, 175, 215, 255];
  const table = base.slice();
  for (let r = 0; r < 6; r++) for (let g = 0; g < 6; g++) for (let b = 0; b < 6; b++)
    table.push(`rgb(${steps[r]},${steps[g]},${steps[b]})`);
  for (let i = 0; i < 24; i++) { const v = 8 + i * 10; table.push(`rgb(${v},${v},${v})`); }
  return table;
})();

function applySgr(state, params) {
  for (let i = 0; i < params.length; i++) {
    const p = params[i];
    if (p === 0) { state.fg = state.bg = null; state.bold = state.underline = state.reverse = false; }
    else if (p === 1) state.bold = true;
    else if (p === 4) state.underline = true;
    else if (p === 7) state.reverse = true;
    else if (p === 22) state.bold = false;
    else if (p === 24) state.underline = false;
    else if (p === 27) state.reverse = false;
    else if (p >= 30 && p <= 37) state.fg = XTERM256[p - 30];
    else if (p === 38 && params[i + 1] === 5) { state.fg = XTERM256[params[i + 2]]; i += 2; }
    else if (p === 38 && params[i + 1] === 2) { state.fg = `rgb(${params[i + 2]},${params[i + 3]},${params[i + 4]})`; i += 4; }
    else if (p === 39) state.fg = null;
    else if (p >= 40 && p <= 47) state.bg = XTERM256[p - 40];
    else if (p === 48 && params[i + 1] === 5) { state.bg = XTERM256[params[i + 2]]; i += 2; }
    else if (p === 48 && params[i + 1] === 2) { state.bg = `rgb(${params[i + 2]},${params[i + 3]},${params[i + 4]})`; i += 4; }
    else if (p === 49) state.bg = null;
    else if (p >= 90 && p <= 97) state.fg = XTERM256[8 + p - 90];
    else if (p >= 100 && p <= 107) state.bg = XTERM256[8 + p - 100];
  }
}

function sgrStyle(state) {
  let fg = state.fg, bg = state.bg;
  if (state.reverse) { const t = fg; fg = bg || '#0d0b1e'; bg = t || '#c8c2e8'; }
  const parts = [];
  if (fg) parts.push(`color:${fg}`);
  if (bg) parts.push(`background:${bg}`);
  if (state.bold) parts.push('font-weight:bold');
  if (state.underline) parts.push('text-decoration:underline');
  return parts.join(';');
}


