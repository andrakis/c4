// csrc.js - C source as HTML: keywords, strings, comments and the
// preprocessor's lines marked, each other name a link (class "id") a page
// may give a meaning to. The Code Explorer's (explore.js) and the
// debugger's panel's (debug.js).

export const esc = s => String(s).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' })[c]);
const KW = new Set(('auto break case char const continue default do double else enum extern float for goto if inline int long ' +
  'register restrict return short signed sizeof static struct switch typedef union unsigned void volatile while').split(' '));
export function highlight(t) {
  let o = '', i = 0, bol = true;
  while (i < t.length) {
    const ch = t[i];
    if (ch === '\n') { o += '\n'; i++; bol = true; continue; }
    if (bol && ch === '#') { let j = t.indexOf('\n', i); if (j < 0) j = t.length; o += `<span class="pp">${esc(t.slice(i, j))}</span>`; i = j; continue; }
    if (ch !== ' ' && ch !== '\t') bol = false;
    if (ch === '/' && t[i + 1] === '*') {
      let j = t.indexOf('*/', i + 2); j = j < 0 ? t.length : j + 2;
      o += t.slice(i, j).split('\n').map(x => `<span class="cm">${esc(x)}</span>`).join('\n'); i = j; continue;
    }
    if (ch === '/' && t[i + 1] === '/') { let j = t.indexOf('\n', i); if (j < 0) j = t.length; o += `<span class="cm">${esc(t.slice(i, j))}</span>`; i = j; continue; }
    if (ch === '"' || ch === "'") {
      let j = i + 1;
      while (j < t.length && t[j] !== ch && t[j] !== '\n') j += t[j] === '\\' ? 2 : 1;
      j = Math.min(j + 1, t.length);
      o += `<span class="st">${esc(t.slice(i, j))}</span>`; i = j; continue;
    }
    if (/[A-Za-z_]/.test(ch)) {
      let j = i + 1; while (j < t.length && /\w/.test(t[j])) j++;
      const w = t.slice(i, j);
      o += KW.has(w) ? `<span class="kw">${w}</span>` : `<a class="id">${w}</a>`;
      i = j; continue;
    }
    o += esc(ch); i++;
  }
  return o;
}
