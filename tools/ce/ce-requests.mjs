// ce-requests.mjs - the CE1 requests the code engine's tests ask of a store
// (docs/codeengine.md): test-ce-db's of cedb (ce-dbtest.mjs) and of ceapi
// (ce-apitest.mjs), each worked out from the store by ce-oracle.mjs.
//
//   requests(oracle, { quick, all })   the request lines, in order
//
// What is asked: every image's files and functions in every order, a
// sample of functions decoded (and the largest), source pages, lines to
// code, offsets to functions and rows, references both ways, names,
// instruction counts, and requests that must fail. quick asks fewer of
// each; all decodes every function. build: that build's, each request
// given build=N (but PING, BUILDS and those that name a build); by default
// the newest's, which a request without build= asks of.

export function requests(o, { quick = false, all = false, build = null } = {}) {
  const b = build === null ? o.live.at(-1) : o.live.find(x => x.id === build);
  if (!b) throw new Error(`no build ${build}`);
  const s = o.snap(b.id), T = s.tables;
  const stride = (n, k) => Math.max(1, Math.floor(n / k));
  const sample = (n, k) => { const out = []; for (let i = 0; i < n; i += stride(n, k)) out.push(i); return out; };

  const R = [];
  R.push('PING', 'BUILDS', 'IMAGES', 'IMAGES count=500', 'IMAGES q=c4ix-s', 'IMAGES q=^c4ix-b start=1 count=2', `IMAGES build=${b.id} q=%5Ec4ix-h`);
  const imgs = quick ? sample(T.images.length, 8) : T.images.map((_, i) => i);
  for (const i of imgs) {
    R.push(`FILES image=${i}`, `FUNCS image=${i} count=500`, `FUNCS image=${i} sort=name count=40`, `FUNCS image=${i} sort=size count=20 start=3`);
    if (!quick) R.push(`FUNCS image=${i} q=main`, `FUNCS image=${i} q=^u sort=name`);
  }
  const nf = T.funcs.length;
  const fids = all ? T.funcs.map((_, i) => i) : sample(nf, quick ? 200 : 2000);
  const biggest = T.funcs.reduce((m, f) => (f.words > T.funcs[m].words ? f.id : m), 0);
  if (!quick) fids.push(biggest);
  for (const id of fids) R.push(`FUNC id=${id}`);
  // pages of a listing: the first, one inside, one past the end, the largest's
  const mid = fids[Math.floor(fids.length / 2)];
  R.push(`FUNC id=${mid} count=5`, `FUNC id=${mid} start=3 count=4`, `FUNC id=${mid} start=999999`, `FUNC id=${mid} start=0`,
         `FUNC id=${biggest} start=500 count=500`, `FUNC id=${biggest} count=501`);
  const texts = T.files.filter(f => f.flags & 1);
  for (const f of texts.filter((_, k) => k % stride(texts.length, quick ? 10 : 60) === 0)) {
    R.push(`SOURCE file=${f.id}`);
    if (f.nlines > 600) R.push(`SOURCE file=${f.id} start=${f.nlines - 10} count=20`);
  }
  for (const k of sample(T.rows.length, quick ? 30 : 200)) {
    const r = T.rows[k];
    R.push(`LINE file=${r.file === 0xffffffff ? 0 : r.file} line=${r.line}`);
    R.push(`AT image=${r.image} off=${r.off + 1}`);
  }
  R.push(`LINE file=${T.rows[0].file} line=${T.rows[0].line} image=${T.rows[0].image}`, 'AT image=0 off=0', 'AT image=0 off=999999999');
  const callers = new Map();
  for (const r of T.refs) if (r.kind === 1) callers.set(r.target, (callers.get(r.target) || 0) + 1);
  const mostCalled = [...callers].reduce((m, x) => (x[1] > m[1] ? x : m), [0, 0])[0];
  for (const id of [...sample(nf, quick ? 30 : 200), mostCalled]) R.push(`REFS func=${id}`);
  for (const k of sample(T.refs.length, quick ? 20 : 100)) {
    const r = T.refs[k];
    if (r.target !== 0xffffffff) R.push(`XREF kind=${r.kind} target=${r.target}`, `XREF kind=${r.kind} target=${r.target} start=1 count=3`);
  }
  R.push('SEARCH q=^main', 'SEARCH q=main kind=func count=500', 'SEARCH q=^c4ix kind=image', 'SEARCH q=printf', 'SEARCH q=%5Eu start=5 count=10',
         'SEARCH kind=global q=^e', 'SEARCH start=10000 count=500', 'SEARCH q=^', 'SEARCH q=^zzzzzz', 'SEARCH kind=file q=.h');
  for (const id of sample(nf, quick ? 20 : 100)) R.push(`STATS func=${id}`);
  const small = T.images.map((im, i) => [i, im.code]).sort((x, y) => x[1] - y[1]).slice(0, quick ? 1 : 3);
  for (const [i] of small) R.push(`STATS image=${i}`);
  const pseudo = T.files.find(f => !(f.flags & 1));
  R.push('FOO', 'FUNC', `FUNC id=${nf}`, 'FUNC id=abc', 'FUNC id=1 id=2', 'IMAGES count=501', 'IMAGES bogus=1', 'FUNCS image=0 sort=xyz',
         `FUNCS image=${T.images.length}`, 'build=1', 'FUNC id=1 build=99', 'STATS', 'STATS func=1 image=1', 'SEARCH kind=thing', 'PING x=1',
         'FUNC id=99999999999', 'FUNC id=-1', 'SOURCE file=0 count=501', 'XREF kind=1', 'IMAGES q', '');
  if (pseudo) R.push(`SOURCE file=${pseudo.id}`);
  if (build === null) return R;
  return R.map(l => (!/^[A-Z]+( |$)/.test(l) || /^(PING|BUILDS)\b/.test(l) || /(^| )build=/.test(l) ? l : `${l} build=${build}`));
}

// plan-cegcc C2: two builds compared -- MATCH, CMP and OPS -- for each pair
// of builds in one set (build.txt's set) both ways, and one build against
// another of no set, whose images match none: the requests, in order
export function cmpRequests(o, { quick = false } = {}) {
  const sets = new Map();
  for (const b of o.live) { const set = o.snap(b.id).build.set; if (set) sets.set(set, [...(sets.get(set) || []), b.id]); }
  const R = [];
  if (!sets.size) return R;            // a store with no set (as every store before plan-cegcc): none
  const stride = (n, k) => Math.max(1, Math.floor(n / k));
  for (const ids of sets.values()) {
    for (const x of ids) for (const y of ids) {
      if (x === y && ids.length > 1) continue;
      const T = o.snap(x).tables;
      for (let i = 0; i < T.images.length; i += stride(T.images.length, quick ? 4 : 1000)) {
        R.push(`CMP image=${i} other=${y} build=${x} count=500`, `CMP image=${i} other=${y} build=${x} start=3 count=4`, `MATCH image=${i} other=${y} build=${x}`);
      }
      for (let f = 0; f < T.funcs.length; f += stride(T.funcs.length, quick ? 20 : 200)) R.push(`MATCH func=${f} other=${y} build=${x}`, `OPS func=${f} build=${x}`);
    }
  }
  const all = o.live.map(b => b.id), lone = all.find(id => !o.snap(id).build.set), inset = all.find(id => o.snap(id).build.set);
  if (lone !== undefined && inset !== undefined) R.push(`MATCH image=0 other=${inset} build=${lone}`, `MATCH func=0 other=${inset} build=${lone}`, `CMP image=0 other=${inset} build=${lone}`);
  // the image of most functions against itself, in its pages (its cost, and many keys of several functions)
  if (lone !== undefined) {
    const T = o.snap(lone).tables, big = T.images.reduce((m, im, i) => (im.nfunc > T.images[m].nfunc ? i : m), 0);
    for (let start = 0; start < T.images[big].nfunc; start += 500) R.push(`CMP image=${big} other=${lone} build=${lone} start=${start} count=500`);
  }
  R.push('CMP image=0', 'CMP image=0 other=99', 'CMP other=1', 'CMP image=0 other=1 count=501', 'MATCH other=1', 'MATCH func=0 image=0 other=1',
         'MATCH image=0', 'MATCH func=99999999 other=1', 'OPS', 'OPS func=99999999', 'OPS func=0 other=1');
  return R;
}

// the largest function, and the image with the most functions (for timing)
export function biggest(o) {
  const T = o.snap(o.live.at(-1).id).tables;
  const func = T.funcs.reduce((m, f) => (f.words > T.funcs[m].words ? f.id : m), 0);
  const image = T.images.reduce((m, im, i) => (im.nfunc > T.images[m].nfunc ? i : m), 0);
  return { func, image };
}
