// pgwire-test.mjs - test-pgwire's checks (plan-cepg P1): each driver binary
// given (tools/ce/pgw-test.c, built from src/c4ix/ce/pgwire.c at a word size)
// talks to tools/ce/fake-pg.mjs, and every line it prints is checked against
// what the fake server sent or what node works out (MD5, sums).
//
//   node tools/ce/pgwire-test.mjs LABEL=BINARY ...

import { spawn } from 'node:child_process';
import { createHash } from 'node:crypto';
import { start, ROWS, MANY, BIG } from './fake-pg.mjs';

const md5 = b => createHash('md5').update(b).digest('hex');
const hex = s => (s === null ? 'N' : Buffer.from(s, 'latin1').toString('hex'));
const pat = n => Buffer.from(Array.from({ length: n }, (_, i) => 97 + (i % 26)));
function sum(bufs) {
  let s = 0n, len = 0;
  for (const b of bufs) { if (b) { for (const x of b) s = (s * 31n + BigInt(x)) % 1000000007n; len += b.length; } }
  return `${s}\t${len}`;
}
const manyVals = [];
for (let i = 0; i < MANY; i++) manyVals.push(Buffer.from(String(i)), i % 97 ? Buffer.from('r' + i) : null);
const big70 = Buffer.concat([pat(69999), Buffer.from('\n')]);
const copied = Buffer.concat([Buffer.from('1\tone\n'), Buffer.from("2\ttwo's \\N\n"), big70]);
const rowVals = ROWS.flatMap((r, i) => r.map((v, f) => `val\t${i}\t${f}\t${hex(v)}\t${v === null ? 0 : Buffer.from(v, 'latin1').length}`));

// each step: [what, rc, nf, nr, tag, err (a RegExp or ''), connected] and the lines that follow it
const S = (what, rc, nf, nr, tag, err, conn, ...after) => ({ what, want: [rc, nf, nr, tag, err, conn], after });
const steps = [
  S('open', 0, 0, 0, '', '', 1),
  S('one', 0, 1, 1, 'SELECT 1', '', 1, 'val\t0\t0\t31\t1', 'name\t?column?'),
  S('rows', 0, 3, 5, 'SELECT 5', '', 1, ...rowVals, 'name\tname\tblob'),
  S('bad', -1, 0, 0, '', /^ERROR 42601: syntax error at or near "BAD"$/, 1),
  S('again', 0, 1, 1, 'SELECT 1', '', 1, 'val\t0\t0\t31\t1'),
  S('empty', 0, 0, 0, '', '', 1),
  S('two', 0, 1, 1, 'SELECT 1', '', 1, 'val\t0\t0\t31\t1'),
  S('notice', 0, 1, 1, 'SELECT 1', '', 1, 'val\t0\t0\t6e\t1'),
  S('many', 0, 2, MANY, `SELECT ${MANY}`, '', 1, `sum\tmany\t${sum(manyVals)}`),
  S('big', 0, 1, 1, 'SELECT 1', '', 1, `sum\tbig\t${sum([pat(BIG)])}`),
  S('copyin', 0, 0, 0, '', '', 1), S('copydata1', 0, 0, 0, '', '', 1), S('copydata2', 0, 0, 0, '', '', 1), S('copydata3', 0, 0, 0, '', '', 1),
  S('copyend', 0, 0, 0, 'COPY 3', '', 1),
  S('copied', 0, 1, 1, 'SELECT 1', '', 1, `sum\tcopied\t${sum([copied])}`),
  S('copyin2', 0, 0, 0, '', '', 1), S('copydata4', 0, 0, 0, '', '', 1),
  S('copyfail', -1, 0, 0, '', /^ERROR 57014: COPY from stdin failed: image 3 cannot be read$/, 1),
  S('afterfail', 0, 1, 1, 'SELECT 1', '', 1, 'val\t0\t0\t31\t1'),
  S('notcopy', -1, 1, 1, 'SELECT 1', /^not a COPY \.\.\. FROM STDIN$/, 1),
  S('unasked', -1, 0, 0, '', /^ERROR 57014: COPY from stdin failed: pgw_query does not copy: pgw_copyin$/, 1),
  S('after', 0, 1, 1, 'SELECT 1', '', 1, 'val\t0\t0\t31\t1',
    "quote\tE'a''b\\\\c d'", 'quote-small\t-1', 'unhex\t3\t00ff41', 'unhex-bad\t-1\t-1',
    `md5\t\t${md5('')}`, `md5\tabc\t${md5('abc')}`, `md5\tmessage digest\t${md5('message digest')}`,
    `md5\tbig1000\t${md5(pat(1000))}`, `md5\tbig56\t${md5(pat(56))}`, `md5\tbig64\t${md5(pat(64))}`),
  S('badrow', -1, 1, 0, '', /^a DataRow not well made$/, 0),
  S('reopen1', 0, 0, 0, '', '', 1),
  S('baddesc', -1, 0, 0, '', /^a RowDescription not well made$/, 0),
  S('reopen2', 0, 0, 0, '', '', 1),
  S('drop', -1, 0, 0, '', /^the connection ended$/, 0),
  S('dropped', -1, 0, 0, '', /^not connected$/, 0),
  S('chunky', 0, 0, 0, '', '', 1),
  S('chunkrows', 0, 3, 5, 'SELECT 5', '', 1, ...rowVals),
  S('chunkmany', 0, 2, MANY, `SELECT ${MANY}`, '', 1, `sum\tchunkmany\t${sum(manyVals)}`),
  S('md5ok', 0, 0, 0, '', '', 1),
  S('md5q', 0, 1, 1, 'SELECT 1', '', 1),
  S('md5bad', -1, 0, 0, '', /^FATAL 28P01: password authentication failed for user "md5u"$/, 0),
  S('clear', 0, 0, 0, '', '', 1),
  S('scram', -1, 0, 0, '', /SCRAM-SHA-256, which pgwire does not speak/, 0),
  S('refused', -1, 0, 0, '', /^cannot connect to 127\.0\.0\.1$/, 0),
  S('nohost', -1, 0, 0, '', /^no such host: no\.such\.host$/, 0),
  S('localhost', 0, 0, 0, '', '', 1),
  S('freed', 0, 0, 0, '', '', 0),
];

const srv = await start();
let fail = 0;
for (const arg of process.argv.slice(2)) {
  const [label, bin] = arg.split('=');
  // asked while this process serves fake-pg, so not spawnSync (it would stop the server answering)
  const r = await new Promise(res => {
    const p = spawn(bin, [String(srv.port)]), out = [], err = [];
    const t = setTimeout(() => p.kill('SIGTERM'), 60000);
    p.stdout.on('data', d => out.push(d)); p.stderr.on('data', d => err.push(d));
    p.on('close', (status, signal) => { clearTimeout(t); res({ status, signal, stdout: Buffer.concat(out).toString('latin1'), stderr: Buffer.concat(err).toString('latin1') }); });
  });
  const lines = (r.stdout || '').split('\n').filter(l => l !== '');
  let i = 0, bad = 0;
  const no = m => { if (bad++ < 8) console.log(`  FAIL  ${label}: ${m}`); };
  for (const st of steps) {
    const l = lines[i++];
    if (l === undefined) { no(`${st.what}: no line (exit ${r.status}${r.signal ? ', ' + r.signal : ''}; stderr ${String(r.stderr).slice(0, 200)})`); break; }
    const f = l.split('\t');
    const [rc, nf, nr, tag, err, conn] = st.want;
    // nf, nr and tag are the last result's, so only checked where a step makes one
    const ok = f[0] === st.what && +f[1] === rc && +f[2] === nf && +f[3] === nr && f[4] === tag && +f[6] === conn &&
      (err === '' ? f[5] === '' : err.test(f[5]));
    if (!ok) no(`${st.what}: got ${JSON.stringify(f)}, wanted ${JSON.stringify([st.what, ...st.want.map(String)])}`);
    for (const a of st.after) { const g = lines[i++]; if (g !== a) no(`after ${st.what}: got ${JSON.stringify(g)}, wanted ${JSON.stringify(a)}`); }
  }
  if (i < lines.length) no(`${lines.length - i} lines more than wanted: ${JSON.stringify(lines[i])}`);
  if (bad) { fail = 1; console.log(`  FAIL  ${label}: ${bad} wrong`); }
  else console.log(`  ok    ${label}: ${steps.length} steps against fake-pg, every line as wanted (trust, MD5, cleartext, SCRAM refused, rows, NULLs, bytea, ${MANY} rows, a ${BIG}-byte value, COPY, a COPY given up, errors, a dropped connection, answers a few bytes at a time)`);
}
srv.close();
process.exit(fail);
