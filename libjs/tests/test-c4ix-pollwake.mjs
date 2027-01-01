// test-c4ix-pollwake.mjs -- a task asleep in poll() is woken by a writer on another CPU at once.
//
// A task asleep in SYS_POLL was looked at only by the scheduler's look each
// ms (sched_tick), and the CPU that was to run it told only after that look:
// each message across CPUs waited for the next ms. PostgreSQL's backend and
// its client, each in poll between messages, took twice as long at 2 CPUs as
// at 1 (plan-pgaccel, db32). Now a pipe's write or read (sched_pipewake) and
// a socket's change (sched_netgen) wake the pollers they made ready, and tell
// an idle CPU that may run them (sched_pollwake). So here, over a pipe and
// over a TCP connection on 127.0.0.1, with both ends in poll (upoll):
//   - a stream of a few MB, the writer polling for room, the reader for data;
//   - round trips of one byte;
// each with both ends on CPU 0, then the writer on CPU 0 and the reader on
// CPU 1. Every byte must arrive as it was sent and no poll may run out its
// 5 s. A round trip must take under 1.5 ms on average, on one CPU or across
// two: each end's poll waited for the next ms's look before, 2 ms a round trip
// even on one CPU (1,013 to 1,149 ms for 500), against 61 to 374 now. A stream
// is kept going by a full pipe, not by the wake, and is only checked for its
// bytes. rqlost stays 0. PARALLEL=0: on simulated CPUs.
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { Worker } from 'node:worker_threads';
import { createMachine, boot } from '../boot.js';
import { typeBytes } from '../keys.js';
import { STOP } from '../c4m.js';
import { fileURLToPath } from 'node:url';

const ROOT = fileURLToPath(new URL('../../src/c4bb/images/', import.meta.url));
const index = JSON.parse(readFileSync(join(ROOT, 'disk/index.json'), 'utf8'));
class LazyDisk extends Map {
  constructor(idx) { super(); this.sizes = new Map(idx); }
  has(n) { return super.has(n) || this.sizes.has(n); }
  get(n) { if (super.has(n)) return super.get(n); if (!this.sizes.has(n)) return undefined;
    const b = new Uint8Array(readFileSync(join(ROOT, 'disk', n))); super.set(n, b); return b; }
}
const files = new LazyDisk(index);
files.set('pl.c', new TextEncoder().encode(`#include "c4ix_user.h"
#include "c4ix_net.h"
// pl s|q p|t WMASK RMASK N: a stream of N blocks of 4 KB (s), or N round trips of a byte
// (q), over pipes (p) or a TCP connection on 127.0.0.1 (t); the writer on the
// CPUs in WMASK, the reader on those in RMASK; both ends wait in upoll
int polls, timeouts;

int num(char *s) {
    int v;
    v = 0;
    while (*s >= '0' && *s <= '9') { v = v * 10 + *s - '0'; ++s; }
    return v;
}

// poll FD for EV, 5 s at most
void waitfor(int fd, int ev) {
    long p[3];
    p[0] = fd; p[1] = ev; p[2] = 0;
    ++polls;
    if (upoll(p, 1, 5000) == 0) ++timeouts;
}

int main(int argc, char **argv) {
    long a[2], b[2], st[2];
    int rd, wr, prd, pwr, l, c, n, i, k, got, bad, kb, pid, port;
    char buf[4096], one[4];
    if (argc < 6) return 2;
    n = num(argv[5]);
    if (argv[2][0] == 'p') {
        if (upipe(a) < 0 || upipe(b) < 0) { uprintf("pl: pipe failed\\n"); return 1; }
        // the writer writes a[1], reads b[0]; the reader reads a[0], writes b[1]
        wr = a[1]; prd = b[0]; rd = a[0]; pwr = b[1];
    } else {
        l = usocket(SOCK_TCP);
        if (l < 0 || (port = ubind(l, 0)) <= 0 || ulisten(l, 1) < 0) { uprintf("pl: listen failed\\n"); return 1; }
        c = usocket(SOCK_TCP);
        if (c < 0 || uconnect(c, 2130706433, port) < 0) { uprintf("pl: connect failed\\n"); return 1; }
        if ((k = uaccept(l, 0, 0)) < 0) { uprintf("pl: accept failed\\n"); return 1; }
        uclose(l);
        wr = c; prd = c; rd = k; pwr = k;
    }
    pid = ufork();
    if (pid < 0) { uprintf("pl: fork failed\\n"); return 1; }
    if (pid == 0) {
        // the writer
        uaffinity(0, num(argv[3]));
        // (a socket's fd is left open on both sides: the writer's shutdown ends the stream)
        if (argv[2][0] == 'p') { uclose(rd); uclose(pwr); }
        if (argv[1][0] == 's') {
            kb = 0;
            while (kb < n) {
                i = 0;
                while (i < 4096) { buf[i] = (kb * 4096 + i) * 7; ++i; }
                i = 0;
                while (i < 4096) {
                    waitfor(wr, POLL_OUT);
                    if ((k = write(wr, buf + i, 4096 - i)) <= 0) uexit(3);
                    i = i + k;
                }
                ++kb;
            }
        } else {
            i = 0;
            while (i < n) {
                one[0] = i;
                if (write(wr, one, 1) != 1) uexit(3);
                waitfor(prd, POLL_IN);
                if (uread(prd, one, 1) != 1 || (one[0] & 255) != ((i + 1) & 255)) uexit(4);
                ++i;
            }
        }
        if (argv[2][0] == 't') ushutdown(wr);
        uclose(wr);
        if (timeouts) uexit(5);
        uexit(0);
    }
    // the reader
    uaffinity(0, num(argv[4]));
    // the writer's ends closed here, so that its close is the end of the stream
    if (argv[2][0] == 'p') { uclose(wr); uclose(prd); }
    got = 0; bad = 0;
    if (argv[1][0] == 's') {
        while (1) {
            waitfor(rd, POLL_IN);
            if ((k = uread(rd, buf, 4096)) <= 0) break;
            i = 0;
            while (i < k) { if ((buf[i] & 255) != (((got + i) * 7) & 255)) ++bad; ++i; }
            got = got + k;
        }
    } else {
        while (got < n) {
            waitfor(rd, POLL_IN);
            if (uread(rd, one, 1) != 1) break;
            if ((one[0] & 255) != (got & 255)) ++bad;
            one[0] = got + 1;
            if (write(pwr, one, 1) != 1) break;
            ++got;
        }
    }
    st[0] = 99; st[1] = 0;
    uwaitpid(pid, st, 0);
    uprintf("pl %s %s: %d %s, %d bad, %d polls, %d timed out, writer %d\\n", argv[1], argv[2], got,
            argv[1][0] == 's' ? "bytes" : "rounds", bad, polls, timeouts, (int)st[0]);
    return 0;
}
`));
const out = [];
const vm = createMachine({ arenaMb: 48, mhz: 400, mmu: true, cpus: 2, parallel: process.env.PARALLEL !== '0',
  spawn: url => new Worker(url),
  drives: [{ files, writable: false, sink: null },
           { files: new Map(), writable: true, sink: () => {}, remove: () => {} }], onByte: b => out.push(b) });
boot(vm, new Uint8Array(readFileSync(process.env.C4IX_IMAGE || join(ROOT, 'c4ix32.c4r'))), ['c4ix32.c4r']);
const text = (from = 0) => Buffer.from(out.slice(from)).toString('latin1');
const par = vm.smp && vm.smp.parallel ? vm.smp : null;
const until = (cond, budget) => {
  for (let i = 0; i < budget && !cond() && !vm.dev.halted; i++) {
    const r = vm.run(2e6);
    if (!par || vm.dev.halted) continue;
    par.service();
    // CPU 0 naps while the other works as cli.js has it (test-c4ix-pipewake)
    if (r === STOP.SLEEP && (par.othersRunning() || par.ipiFor0())) {
      const nap = vm.dev.napMs;
      let slept = 0;
      while (slept < nap && !par.ipiFor0() && !vm.dev.halted) slept += par.sleepSync(nap - slept);
      if (slept < nap) vm.dev.sleepMs -= nap - slept;
    } else if (r === STOP.PARK || r === STOP.CPUHALT || vm.cpuState !== 'run') par.parkSync(10);
  }
  return cond();
};
let fail = 0;
const check = (ok, what, detail) => {
  console.log(`test-c4ix-pollwake: ${what} ${ok ? 'OK' : 'FAILED'}`);
  if (!ok) { fail = 1; if (detail) console.log(detail.slice(-1500)); }
};
const type = s => typeBytes(vm, new TextEncoder().encode(s + '\n'));
const runFor = (c, re, budget, ms = 600000) => { const n0 = out.length, t0 = Date.now(); type(c); until(() => re.test(text(n0)) || Date.now() - t0 > ms, budget); return text(n0); };

until(() => /c4ix@[a-z0-9-]+:\/\$/.test(text()), 30000);
const unpack = (/unpacking c4ix-root\.tgz in the background as task (\d+)/.exec(text()) || [])[1] || 7;
runFor(`wait ${unpack}`, new RegExp(`\\[${unpack}\\] done`), 5000000);
let t = runFor('cc -l c4ix -o /tmp/pl.c4r pl.c', /c4rlink: wrote|error|did not compile/, 5000000);
check(/c4rlink: wrote/.test(t) && !/error|did not compile/i.test(t), 'pl.c compiles inside C4IX', t);
if (fail) { console.log('test-c4ix-pollwake: FAILED'); process.exit(1); }

const KB = +(process.env.POLLWAKE_KB || 2048), ROUNDS = +(process.env.POLLWAKE_ROUNDS || 500);
const run = (what, over, w, r, n) => {
  const tag = `@@${what}${over}${w}${r}@@`;
  const m0 = vm.dev.simMs();
  const s = runFor(`/tmp/pl.c4r ${what} ${over} ${w} ${r} ${n}\necho ${tag}`, new RegExp(`^${tag}\\n`, 'm'), 5000000);
  const ms = Math.round(vm.dev.simMs() - m0);
  const m = /pl [sq] [pt]: (\d+) (?:bytes|rounds), (\d+) bad, (\d+) polls, (\d+) timed out, writer (\d+)/.exec(s);
  return { s, ms, m };
};
for (const [over, name] of [['p', 'a pipe'], ['t', 'TCP on 127.0.0.1']]) {
  for (const [what, n, unit, want] of [['s', KB >> 2, `${KB} KB streamed`, (KB >> 2) * 4096], ['q', ROUNDS, `${ROUNDS} round trips`, ROUNDS]]) {
    for (const [w, r, where] of [[1, 1, 'on CPU 0'], [1, 2, 'from CPU 0 to CPU 1']]) {
      const x = run(what, over, w, r, n);
      console.log(`test-c4ix-pollwake: ${name}, ${unit} ${where}: ${x.m ? x.m[0] : 'no report'}, ${x.ms} machine ms`);
      check(x.m && +x.m[1] === want && x.m[2] === '0' && x.m[5] === '0', `${name}: every ${what === 's' ? 'byte' : 'round trip'} arrives as sent, ${where}`, x.s);
      check(x.m && x.m[4] === '0', `${name}: no poll runs out its time, ${where}`, x.s);
      if (what === 'q') check(x.ms < 1.5 * n, `${name}: a round trip takes under 1.5 ms, ${where} (${(x.ms / n).toFixed(2)} ms)`);
    }
  }
}
const f = runFor('cat /proc/meminfo\necho @@mem@@', /^@@mem@@\n/m, 200000);
check(/^rqlost 0$/m.test(f), 'no task was found off its queue or asleep with its pipe ready', f);
console.log(fail ? 'test-c4ix-pollwake: FAILED' : 'test-c4ix-pollwake: OK');
process.exit(fail);
