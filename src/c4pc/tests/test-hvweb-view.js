// test-hvweb-view.js OUT -- view.js's unpacker (plan-hvweb W3) under node:
// the frames test-hvweb-view.py saved in OUT (frame-ID-K.bin) unpacked as
// the page unpacks them, and each screen's sum against the python one's
// (OUT/sums.txt: "NAME W H CRC", NAME+N the frames 0..N one after another).
'use strict';
const fs = require('fs'), path = require('path'), zlib = require('zlib');
const HV = require(path.join(__dirname, '../../c4ix/user/hvweb/view.js'));
const out = process.argv[2];
let fail = 0;
const ok = (c, m) => { console.log((c ? '  ok    ' : '  FAIL  ') + m); if (!c) fail = 1; };
const crc = (img) => {
  // the screen as 0x00RRGGBB words, little-endian, as the python side sums it
  const b = Buffer.alloc(img.length);
  for (let k = 0; k < img.length; k += 4) { b[k] = img[k + 2]; b[k + 1] = img[k + 1]; b[k + 2] = img[k]; b[k + 3] = 0; }
  return (zlib.crc32(b) >>> 0).toString(16).padStart(8, '0');
};
// the text form's messages (W8): text-0.bin ... text-(N-1).bin applied in
// order by HV.textApply, the cells' sum against the python one's (text-sums.txt: "N CRC")
const ts = path.join(out, 'text-sums.txt');
if (fs.existsSync(ts)) {
  const [n, want] = fs.readFileSync(ts, 'utf8').trim().split(' ');
  const cells = new Array(2000).fill(0x0720);
  let good = true;
  for (let k = 0; k < +n; k++) {
    const f = path.join(out, `text-${k}.bin`);
    if (fs.existsSync(f) && !HV.textApply(new Uint8Array(fs.readFileSync(f)), cells)) good = false;
  }
  const b = Buffer.alloc(4000);
  cells.forEach((v, i) => b.writeUInt16LE(v & 0xffff, 2 * i));
  const got = (zlib.crc32(b) >>> 0).toString(16).padStart(8, '0');
  ok(good && got === want, `view.js applies the ${n} text messages to the same cells: ${got} (python's ${want})`);
  // HV.TextView as the page has it, in a small DOM of its own (elements with
  // children, a class and text; no browser): the row that says text-row.txt's
  // line reads as that line (what a selection of it copies), one cell is the cursor
  const mk = (tag) => ({
    tag, className: '', children: [], own: '',
    get firstChild() { return this.children[0] || null; },
    appendChild(c) { this.children.push(c); return c; },
    removeChild(c) { this.children.splice(this.children.indexOf(c), 1); return c; },
    get textContent() { return this.children.length ? this.children.map((c) => c.textContent).join('') : this.own; },
    set textContent(t) { this.children = []; this.own = t; },
  });
  global.document = { createElement: mk };
  const el = mk('div'), tv = HV.TextView(el);
  let applied = 0;
  for (let k = 0; k < +n; k++) {
    const f = path.join(out, `text-${k}.bin`);
    if (fs.existsSync(f) && tv.apply(new Uint8Array(fs.readFileSync(f))) === 1) applied++;
  }
  const line = fs.readFileSync(path.join(out, 'text-row.txt'), 'utf8').trim();
  let row = -1;
  for (let r = 0; r < tv.rows; r++) if (tv.text(r).replace(/\s+$/, '') === line) row = r;
  const curs = el.children.reduce((a, d) => a + d.children.filter((s) => / cur$/.test(s.className)).length, 0);
  ok(applied === +n && el.children.length === 25, `HV.TextView took the ${n} messages: ${el.children.length} rows of spans`);
  ok(row >= 0, `... row ${row} reads '${line}' (its text, as a selection of it copies)`);
  ok(curs === 1, `... the cursor marked in ${curs} cell`);
}
const lines = fs.readFileSync(path.join(out, 'sums.txt'), 'utf8').split('\n').filter(Boolean);
if (!lines.length) { console.log('  ok    (no frames to unpack: none came)'); process.exit(0); }
for (const l of lines) {
  const [name, w, h, want] = l.split(' ');
  const m = /^(frame-\d+)-0\.bin(?:\+(\d+))?$/.exec(name);
  const img = new Uint8ClampedArray(w * h * 4);
  let good = true, last = m[2] ? +m[2] : 0;
  for (let k = 0; k <= last; k++) {
    const f = path.join(out, `${m[1]}-${k}.bin`);
    if (!fs.existsSync(f)) continue;
    if (!HV.unpack(new Uint8Array(fs.readFileSync(f)), img, +w)) good = false;
  }
  const got = crc(img);
  ok(good && got === want, `view.js unpacks ${name} (${w}x${h}) to the same screen: ${got} (python's ${want})`);
}
process.exit(fail);
