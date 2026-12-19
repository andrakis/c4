// fake-cedb.mjs - a stand-in for cedb on this host, for c4sp's tests
// (test-ce-lisp): CE1 on a port of the system's choosing, printed as
// "fake-cedb: PORT" once it listens. PING answers as cedb does for a store
// whose newest build is 1; anything else is cedb's 400 for a request it
// has not. (M1.4 has it answer from a snapshot, with ce-oracle.mjs.)
//
//   node tools/ce/fake-cedb.mjs [PORT]

import net from 'node:net';

const answer = line => {
  const verb = line.split(' ')[0];
  if (line === 'PING') return [200, JSON.stringify({ cedb: 1, backend: 'ces1', build: 1 })];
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
    }
  });
  sock.on('error', () => {});
});
srv.listen(+(process.argv[2] || 0), '127.0.0.1', () => console.log(`fake-cedb: ${srv.address().port}`));
