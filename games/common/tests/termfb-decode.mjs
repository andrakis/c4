// termfb-decode.mjs STREAM GRID COLS ROWS [cp437] -- termfb's bytes (games/common/termfb.c), played
// back as a terminal plays them, against the cells each frame meant (GRID: COLS x
// (ROWS - 1) cells of two bytes, top and bottom colour, a frame after another).
//
// A small terminal: ESC [ ... H, C, m (0, 38;5;N, 48;5;N; or TF_16's 30-37, 90-97 and
// 40-47, the colours 0-15, and 22 before them, never both in one stream), 2J, ? 2026 h/l and ? 25 h/l;
// U+2580, U+2584, U+2588 (with "cp437", CP437's 0xDF, 0xDC and 0xDB instead) and the
// space as cells, and printable ASCII on the HUD row
// (the last; termfb_hud) only; anything else is an error, as is
// a cell drawn with a colour never set or past the last column. Each ESC [ ? 2026 l
// ends a frame, and the screen must then hold that frame's grid exactly.
import { readFileSync } from 'node:fs';

const [stream, gridFile, colsArg, rowsArg, glyphs] = process.argv.slice(2);
const cp437 = glyphs === 'cp437';
let mode = '';                          // '256' or '16', from the first colour set
const cols = +colsArg, grows = +rowsArg - 1;
const s = readFileSync(stream), g = readFileSync(gridFile);
const fsize = cols * grows * 2;
const screen = new Uint8Array(fsize);
let fg = -1, bg = -1, r = 0, c = 0, frame = 0, i = 0, cells = 0, sgrs = 0, moves = 0, hud = 0;
let hudText = '';

function fail(msg) {
  console.log(`termfb-decode: FAIL: ${msg} (frame ${frame}, byte ${i}, row ${r}, col ${c})`);
  process.exit(1);
}
function put(t, b) {
  if (r < 0 || r >= grows || c < 0 || c >= cols) fail('a cell outside the grid');
  if (t < 0 || b < 0) fail('a cell drawn with a colour never set');
  screen[2 * (r * cols + c)] = t; screen[2 * (r * cols + c) + 1] = b;
  ++c; ++cells;
}
function endFrame() {
  if ((frame + 1) * fsize > g.length) fail('more frames than the grid file has');
  const want = g.subarray(frame * fsize, (frame + 1) * fsize);
  for (let k = 0; k < fsize; k++) {
    if (screen[k] !== want[k]) {
      const cell = k >> 1;
      fail(`cell ${Math.floor(cell / cols)},${cell % cols} ${k & 1 ? 'bottom' : 'top'} is ${screen[k]}, meant ${want[k]}`);
    }
  }
  ++frame;
}

while (i < s.length) {
  const b = s[i];
  if (b === 27) {
    if (s[i + 1] !== 0x5b) fail('ESC not followed by [');
    let j = i + 2, priv = false;
    if (s[j] === 0x3f) { priv = true; ++j; }
    let p = '';
    while (j < s.length && ((s[j] >= 0x30 && s[j] <= 0x39) || s[j] === 0x3b)) p += String.fromCharCode(s[j++]);
    const f = String.fromCharCode(s[j]);
    const a = p === '' ? [] : p.split(';').map(Number);
    i = j + 1;
    if (priv) {
      if (p === '2026' && f === 'l') endFrame();
      else if (!((p === '2026' && f === 'h') || (p === '25' && (f === 'l' || f === 'h')))) fail(`ESC [ ? ${p} ${f}`);
    } else if (f === 'H') { r = (a[0] || 1) - 1; c = (a[1] || 1) - 1; ++moves; }
    else if (f === 'C') { c += a.length ? a[0] : 1; ++moves; }
    else if (f === 'J' && a[0] === 2) screen.fill(0);
    else if (f === 'm') {
      ++sgrs;
      for (let k = 0; k < (a.length ? a.length : 1); k++) {
        const v = a.length ? a[k] : 0;
        const kind = (m) => { if (mode && mode !== m) fail(`SGR ${v}: ${m} colours in a ${mode}-colour stream`); mode = m; };
        if (v === 0) { fg = -1; bg = -1; }
        else if ((v === 38 || v === 48) && a[k + 1] === 5) {
          const n = a[k + 2];
          if (!(n >= 16 && n <= 255)) fail(`colour ${n} outside 16-255`);
          kind('256');
          if (v === 38) fg = n; else bg = n;
          k += 2;
        } else if (v === 22) kind('16');        // normal intensity, before a dark colour (a VGA's one bit)
        else if (v >= 30 && v <= 37) { kind('16'); fg = v - 30; }
        else if (v >= 90 && v <= 97) { kind('16'); fg = v - 90 + 8; }
        else if (v >= 40 && v <= 47) { kind('16'); bg = v - 40; }
        else fail(`SGR ${v}`);
      }
    } else fail(`ESC [ ${p} ${f}`);
  } else if (r === grows && b >= 0x20 && b < 0x7f) {
    if (c < 0 || c >= cols - 1) fail('HUD text past its last column');
    hudText = hudText.slice(0, c) + String.fromCharCode(b) + hudText.slice(c + 1);
    ++c; ++i; ++hud;
  } else if (b === 0x20) { put(bg, bg); ++i; }
  else if (cp437 && (b === 0xdf || b === 0xdc || b === 0xdb)) {
    if (b === 0xdf) put(fg, bg); else if (b === 0xdc) put(bg, fg); else put(fg, fg);
    ++i;
  } else if (!cp437 && b === 0xe2 && s[i + 1] === 0x96) {
    const k = s[i + 2];
    if (k === 0x80) put(fg, bg);
    else if (k === 0x84) put(bg, fg);
    else if (k === 0x88) put(fg, fg);
    else fail(`U+25${(k - 0x80 + 0x80).toString(16)}`);
    i += 3;
  } else fail(`byte ${b}`);
}
if (frame * fsize !== g.length) fail(`${frame} frames decoded, the grid file has ${g.length / fsize}`);
console.log(`termfb-decode: ok: ${frame} frames, ${s.length} bytes, ${cells} cells drawn, ${sgrs} SGRs, ${moves} moves, ${hud} HUD characters, ${cols}x${grows + 1}, ${mode || 'no'} colours${cp437 ? ', CP437' : ''}`);
if (process.env.TERMFB_HUD) console.log(`termfb-decode: the HUD at the end: "${hudText.trimEnd()}"`);
