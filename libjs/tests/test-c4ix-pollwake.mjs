// test-c4ix-pollwake.mjs -- a task asleep in poll() is woken by a writer on another CPU at once.
//
// A task asleep in SYS_POLL was looked at only by the scheduler's look each
// ms (sched_tick), and the CPU that was to run it told only after that look:
// each message across CPUs waited for the next ms. PostgreSQL's backend and
// its client, each in poll between messages, took twice as long at 2 CPUs as
// at 1 (plan-pgaccel, db32). Now a pipe's write or read (sched_pipewake) and
// a socket's change (sched_netgen) wake the pollers they made ready, and tell
// an idle CPU that may run them (sched_pollwake). So here, over a pipe and
// over a TCP connection on 127.0.0.1, with both ends in poll():
//   - a stream of a few MB, the writer polling for room, the reader for data;
//   - round trips of one byte;
// each with both ends on CPU 0, then the writer on CPU 0 and the reader on
// CPU 1. Every byte must arrive as it was sent, no poll may run out its 5 s,
// and across CPUs may take at most about twice the time on one (it was 5 to
// 10 times). rqlost stays 0. PARALLEL=0: on simulated CPUs.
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
files.set('pl.c', new TextEncoder().encode(`#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <poll.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/wait.h>
// pl s|q p|t WMASK RMASK N: a stream of N KB (s), or N round trips of a byte
// (q), over pipes (p) or a TCP connection on 127.0.0.1 (t); the writer on the
// CPUs in WMASK, the reader on those in RMASK; both ends wait in poll
int uaffinity(int id, int mask);
int polls, timeouts;

// poll FD for EV, 5 s at most
void waitfor(int fd, int ev) {
    struct pollfd p;
    int r;
    p.fd = fd; p.events = ev; p.revents = 0;
    ++polls;
    r = poll(&p, 1, 5000);
    if (r == 0) ++timeouts;
}

int main(int argc, char **argv) {
    int a[2], b[2], rd, wr, prd, pwr, l, c, n, i, k, got, bad, kb, pid, st;
    char buf[4096], one;
    struct sockaddr_in sa;
    socklen_t sl;
    if (argc < 6) return 2;
    n = atoi(argv[5]);
    if (argv[2][0] == 'p') {
        if (pipe(a) < 0 || pipe(b) < 0) { printf("pl: pipe failed\\n"); return 1; }
        // the writer writes a[1], reads b[0]; the reader reads a[0], writes b[1]
        wr = a[1]; prd = b[0]; rd = a[0]; pwr = b[1];
    } else {
        l = socket(AF_INET, SOCK_STREAM, 0);
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_addr.s_addr = htonl(0x7f000001);
        sa.sin_port = 0;
        if (l < 0 || bind(l, (struct sockaddr *)&sa, sizeof(sa)) < 0 || listen(l, 1) < 0) { printf("pl: listen failed\\n"); return 1; }
        sl = sizeof(sa);
        getsockname(l, (struct sockaddr *)&sa, &sl);
        c = socket(AF_INET, SOCK_STREAM, 0);
        if (c < 0 || connect(c, (struct sockaddr *)&sa, sizeof(sa)) < 0) { printf("pl: connect failed\\n"); return 1; }
        sl = sizeof(sa);
        if ((k = accept(l, (struct sockaddr *)&sa, &sl)) < 0) { printf("pl: accept failed\\n"); return 1; }
        close(l);
        wr = c; prd = c; rd = k; pwr = k;
    }
    pid = fork();
    if (pid < 0) { printf("pl: fork failed\\n"); return 1; }
    if (pid == 0) {
        // the writer
        uaffinity(0, atoi(argv[3]));
        if (argv[1][0] == 's') {
            kb = 0;
            while (kb < n) {
                i = 0;
                while (i < 4096) { buf[i] = (char)((kb * 4096 + i) * 7); ++i; }
                i = 0;
                while (i < 4096) {
                    waitfor(wr, POLLOUT);
                    if ((k = write(wr, buf + i, 4096 - i)) <= 0) _exit(3);
                    i = i + k;
                }
                ++kb;
            }
        } else {
            i = 0;
            while (i < n) {
                one = (char)i;
                if (write(wr, &one, 1) != 1) _exit(3);
                waitfor(prd, POLLIN);
                if (read(prd, &one, 1) != 1 || one != (char)(i + 1)) _exit(4);
                ++i;
            }
        }
        close(wr);
        if (timeouts) _exit(5);
        _exit(0);
    }
    // the reader
    uaffinity(0, atoi(argv[4]));
    // the writer's ends closed here, so that its close is the end of the stream
    close(wr);
    if (argv[2][0] == 'p') close(prd);
    got = 0; bad = 0;
    if (argv[1][0] == 's') {
        while (1) {
            waitfor(rd, POLLIN);
            if ((k = read(rd, buf, 4096)) <= 0) break;
            i = 0;
            while (i < k) { if (buf[i] != (char)((got + i) * 7)) ++bad; ++i; }
            got = got + k;
        }
    } else {
        while (got < n) {
            waitfor(rd, POLLIN);
            if (read(rd, &one, 1) != 1) break;
            if (one != (char)got) ++bad;
            one = (char)(got + 1);
            if (write(pwr, &one, 1) != 1) break;
            ++got;
        }
    }
    waitpid(pid, &st, 0);
    printf("pl %s %s: %d %s, %d bad, %d polls, %d timed out, writer %d\\n", argv[1], argv[2], got,
           argv[1][0] == 's' ? "bytes" : "rounds", bad, polls, timeouts, WIFEXITED(st) ? WEXITSTATUS(st) : 99);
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
let t = runFor('cc -o /tmp/pl.c4r pl.c', /c4rlink: wrote|error|did not compile/, 5000000);
check(/c4rlink: wrote/.test(t) && !/error|did not compile/i.test(t), 'pl.c compiles inside C4IX', t);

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
  for (const [what, n, unit, want] of [['s', KB, 'KB streamed', KB * 1024], ['q', ROUNDS, 'round trips', ROUNDS]]) {
    const one = run(what, over, 1, 1, n), two = run(what, over, 1, 2, n);
    for (const [x, where] of [[one, 'on CPU 0'], [two, 'from CPU 0 to CPU 1']]) {
      console.log(`test-c4ix-pollwake: ${name}, ${n} ${unit} ${where}: ${x.m ? x.m[0] : 'no report'}, ${x.ms} machine ms`);
      check(x.m && +x.m[1] === want && x.m[2] === '0' && x.m[5] === '0', `${name}: every ${what === 's' ? 'byte' : 'round trip'} arrives as sent, ${where}`, x.s);
      check(x.m && x.m[4] === '0', `${name}: no poll runs out its time, ${where}`, x.s);
    }
    check(two.ms <= 2 * one.ms + 100, `${name}: ${unit} across CPUs take at most twice the time on one (${two.ms} ms against ${one.ms})`);
  }
}
const f = runFor('cat /proc/meminfo\necho @@mem@@', /^@@mem@@\n/m, 200000);
check(/^rqlost 0$/m.test(f), 'no task was found off its queue or asleep with its pipe ready', f);
console.log(fail ? 'test-c4ix-pollwake: FAILED' : 'test-c4ix-pollwake: OK');
process.exit(fail);
