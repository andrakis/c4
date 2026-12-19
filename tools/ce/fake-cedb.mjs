// fake-cedb.mjs - a stand-in for cedb on this host, for c4sp's tests
// (test-ce-lisp, test-ce-db): CE1 on a port of the system's choosing,
// printed as "fake-cedb: PORT" once it listens.
//
//   node tools/ce/fake-cedb.mjs [--echo | --db DB] [PORT]
//
// By default PING answers as cedb does for a store whose newest build is 1,
// and anything else is cedb's 400 for a request it has not (the probe's).
// --echo: every request 200 {"got": "THE REQUEST"}, except
//   that a request holding id=404 gets 404, and one holding q=bye is
//   answered and its connection then ended (ceapi's routes, test-ce-lisp).
// --db DB: every request answered from the store DB by ce-oracle.mjs, as
//   cedb would (working on ceapi without a machine).
//
// start(mode, db, port) does the same from another program: a promise of
// { port, close }.

import net from 'node:net';

export async function start(mode = 'ping', db = null, port = 0) {
  let oracle = null;
  if (mode === 'db') { const { Oracle } = await import('./ce-oracle.mjs'); oracle = new Oracle(db); }
  const answer = line => {
    const verb = line.split(' ')[0];
    if (line === 'PING' && mode === 'ping') return [200, JSON.stringify({ cedb: 1, backend: 'ces1', build: 1 })];
    if (mode === 'db') { const { status, body } = oracle.answer(line); return [status, JSON.stringify(body)]; }
    if (mode === 'echo') {
      if (/ id=404( |$)/.test(line)) return [404, JSON.stringify({ error: 'no such function' })];
      return [200, JSON.stringify({ got: line })];
    }
    return [400, JSON.stringify({ error: `no such request: ${verb}` })];
  };
  const srv = net.createServer(sock => {
    let buf = Buffer.alloc(0);
    sock.on('data', d => {
      buf = Buffer.concat([buf, d]);
      let nl;
      while ((nl = buf.indexOf(10)) >= 0) {
        const line = buf.toString('latin1', 0, nl).replace(/\r$/, '');
        buf = buf.subarray(nl + 1);
        const [st, body] = answer(line);
        sock.write(`${st} ${Buffer.byteLength(body, 'latin1')}\n${body}`, 'latin1');
        if (mode === 'echo' && / q=bye( |$)/.test(line)) { sock.end(); buf = Buffer.alloc(0); return; }
      }
    });
    sock.on('error', () => {});
  });
  await new Promise(res => srv.listen(port, '127.0.0.1', res));
  return { port: srv.address().port, close: () => srv.close() };
}

if (process.argv[1] && process.argv[1].endsWith('fake-cedb.mjs')) {
  const a = process.argv.slice(2);
  let mode = 'ping', db = null, port = 0;
  for (let i = 0; i < a.length; i++) {
    if (a[i] === '--echo') mode = 'echo';
    else if (a[i] === '--db') { mode = 'db'; db = a[++i]; }
    else port = +a[i];
  }
  const s = await start(mode, db, port);
  console.log(`fake-cedb: ${s.port}`);
}
