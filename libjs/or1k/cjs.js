// cjs.js - jor1k's CommonJS modules (libjs/or1k/jor1k, as upstream has
// them: `require` and `module.exports`) loaded as they are, with no
// bundler and no build step: every module the entry needs, and the ones
// they need, is fetched first, then they run in the order they require
// one another, as node would run them.
//
//   const exports = await loadCjs(new URL('./jor1k/js/worker/worker.js', import.meta.url).href);
//
// require('./x') is ./x.js, else ./x/index.js, as in node. A require() in
// a comment is fetched too and, if the server has no such file,
// forgotten -- an error only if it is really required.

const REQUIRE = /require\(\s*['"]([^'"]+)['"]\s*\)/g;

const base = (from, spec) => new URL(spec, from).href;
const candidates = u => u.endsWith('.js') ? [u] : [u + '.js', u + '/index.js'];

export async function loadCjs(entry) {
  const src = new Map();        // a module's URL -> its text
  const alias = new Map();      // a required name, resolved -> the module's URL
  const fetchOne = async url => {
    const r = await fetch(url);
    return r.ok ? r.text() : null;
  };
  const fetchAll = async u => {
    if (alias.has(u)) return;
    alias.set(u, null);
    for (const url of candidates(u)) {
      if (src.has(url)) { alias.set(u, url); return; }
      const text = await fetchOne(url);
      if (text == null) continue;
      alias.set(u, url);
      src.set(url, text);
      await Promise.all([...text.matchAll(REQUIRE)].map(m => fetchAll(base(url, m[1]))));
      return;
    }
  };
  await fetchAll(entry);
  const cache = new Map();
  const load = u => {
    const url = alias.get(u);
    if (!url) throw new Error(`cjs: ${u}: not found`);
    const done = cache.get(url);
    if (done) return done.exports;
    const module = { exports: {} };
    cache.set(url, module);
    // eslint-disable-next-line no-new-func
    const fn = new Function('require', 'module', 'exports', `${src.get(url)}\n//# sourceURL=${url}`);
    fn(spec => load(base(url, spec)), module, module.exports);
    return module.exports;
  };
  return load(entry);
}
