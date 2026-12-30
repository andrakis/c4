#!/usr/bin/env node
// tools/suite.mjs -- the full test suite, packed: as many tests at once as
// the machine has memory and processors for, longest first.
//
//   node tools/suite.mjs [options] [test-X ...]     (make suite)
//   node tools/suite.mjs --check quick|full         (make check, check-full)
//
//   --check TIER  the tests tools/check.txt puts in TIER, and what that file
//                 says of them (below): a verdict on the tree
//   --without A,B with --check: what this machine has not, and is not to be
//                 asked for ($CHECK_WITHOUT the same); its tests are left out,
//                 and the verdict says so
//   --keep-going  after a build that failed too: the tests run, over what was
//                 there before. The run fails all the same
//   -o DIR        logs and the result go here (default .suite/)
//   -j N          at most N tests at once (default: processors - 1)
//   --cpus N      processors the tests may use between them (default: processors - 1)
//                 (processors: those this process may run on, if pinned to fewer)
//   --reserve MB  memory left free for everything else (default 300)
//   --mem MB      memory the machine can grow to (default: $SUITE_MEM, else
//                 what it has now). A Hyper-V guest with Dynamic Memory
//                 shows only what it has been given so far; the rest is
//                 counted as available, and the host adds it as it is used.
//   --build-jobs N  make -j for the first phase (default: a job per 1.5 GB
//                 of memory, from 2 up to the processors the tests may use)
//   --no-build    skip the first phase
//   --list-prep   print what the first phase would build, and stop
//
// Two phases. Tests share what they are built from, and two makes building
// one file at once can corrupt it, so the first phase builds, in one make,
// everything the tests depend on: c4bb-images, each test's prerequisites,
// and what their recipes make again ($(MAKE) c4ix.c4r and the like). The
// second runs each test as `make -s TEST`, which then finds all it needs
// up to date and only tests. What the first built that is not a file
// (c4bb-images, phony) the second is told is made (make -o c4bb-images):
// else every test runs build-images.sh again, several at once over the
// same src/c4bb/images, and they trip over each other's files.
//
// A build that fails ends the run there, with the build's last lines: the tests
// would otherwise run on what an older tree had left, and pass.
//
// --check: the tests are tools/check.txt's, where every test-* the Makefile has
// must be named -- one that is not, or one named that is not there, ends the run
// before it starts, so a new test cannot be forgotten. What a test needs of the
// machine (QEMU with KVM, e2fsprogs ...) is looked for first, and a need not met
// ends the run too, unless --without names it. Then a test fails if it says that
// it skipped something, but for the skips check.txt declares, each with its
// reason; the tests are told so (C4_NO_SKIP=1), and those that know how to fail
// instead do. A failure of old is let by only line by line, as check.txt names
// them: one it does not name, beside them, fails the test. "passed" is all of
// the tier, or says what it is not.
//
// What a test needs is learned: each run keeps every test's time, its
// peak memory (all its processes together, sampled every second) and its
// processors (CPU time over wall time) in .suite-stats.json, and the next
// run packs by them. A test is started when, on top of what the
// running ones may still grow to, its peak fits in the memory available
// now (/proc/meminfo, so everything else on the machine counts too) less
// the reserve, and its processors fit; when nothing is running it starts
// whatever it needs. On Linux it reads /proc; on Windows (under MSYS2,
// docs/windows.md) MSYS2's /proc, through an MSYS2 shell. A run under a memory
// cap (a job under Argus, a cgroup's memory.max) counts only what the cap leaves.
//
// Through Argus (--via CMD, or SUITE_VIA: a c4-lock may set it for a job run
// on the host it names in SUITE_VIA_HOST): the build is as above, then each test
// is `CMD make -s TEST`, a job of its own beside the others in this folder
// (C4_LOCK_SHARE_FOLDER=1), and Argus places it on whichever machine has room for
// it, there working on a copy of this tree where the folder is far. Argus lends
// them this job's slot while it waits. At most -j at once (default 16), never two
// of one `with=` at once; what a test needs of memory and where it may go are for
// c4-lock and Argus to say (C4_LOCK_MEM from the test's peak here; needs=here
// stays on this machine). --no-via: every test here, as before.

import { spawn, execFileSync } from 'node:child_process';
import { readFileSync, writeFileSync, mkdirSync, openSync, closeSync, readdirSync, existsSync } from 'node:fs';
import { cpus, freemem, totalmem, hostname } from 'node:os';
import { join } from 'node:path';
import { requireSlot } from '../libjs/hostlock.mjs';

requireSlot('suite');

const argv = process.argv.slice(2);
const opt = { out: '.suite', via: null, jobs: 0, cpus: 0, reserve: 300, mem: +(process.env.SUITE_MEM || 0), buildJobs: 0, build: true, keepGoing: false, check: '',
  without: (process.env.CHECK_WITHOUT || '').split(/[\s,]+/).filter(Boolean) };
const tests = [];
for (let i = 0; i < argv.length; i++) {
  const a = argv[i];
  if (a === '-o') opt.out = argv[++i];
  else if (a === '-j') opt.jobs = +argv[++i];
  else if (a === '--cpus') opt.cpus = +argv[++i];
  else if (a === '--reserve') opt.reserve = +argv[++i];
  else if (a === '--mem') opt.mem = +argv[++i];
  else if (a === '--build-jobs') opt.buildJobs = +argv[++i];
  else if (a === '--no-build') opt.build = false;
  else if (a === '--keep-going') opt.keepGoing = true;
  else if (a === '--check') opt.check = argv[++i];
  else if (a === '--without') opt.without.push(...argv[++i].split(/[\s,]+/).filter(Boolean));
  else if (a === '--list-prep') opt.listPrep = true;
  else if (a === '--via') opt.via = argv[++i];
  else if (a === '--no-via') opt.via = '';
  else if (a.startsWith('-')) { console.error(`suite: unknown option ${a}`); process.exit(2); }
  else tests.push(a);
}
// The processors this process may run on: all of them, unless it was
// pinned to fewer (taskset; Helios's c4-lock pins each job to half the
// machine, so a suite there packs its tests onto those and no more)
function allowedCpus() {
  try {
    const m = /Cpus_allowed_list:\s*(\S+)/.exec(readFileSync('/proc/self/status', 'utf8'));
    let n = 0;
    if (m) for (const r of m[1].split(',')) { const [a, b] = r.split('-').map(Number); n += (b ?? a) - a + 1; }
    if (n > 0) return Math.min(n, cpus().length);
  } catch {}
  return cpus().length;
}
const NCPU = allowedCpus();
if (!opt.cpus) opt.cpus = Math.max(1, NCPU - 1);
// through Argus: as asked, or as the job this runs in offers (on the host it names)
if (opt.via === null) {
  const v = process.env.SUITE_VIA, at = process.env.SUITE_VIA_HOST;
  opt.via = v && (!at || at === hostname()) && existsSync(v) ? v : '';
}
if (!opt.jobs) opt.jobs = opt.via ? 16 : opt.cpus;
const WIN = process.platform === 'win32';
// MSYS2 gives node, a Windows program, PWD in Windows' form (C:/c4w/c4).
// Passed on, it is the PWD of every shell under make, which keeps it as
// it names the right directory: $(pwd) is then C:/..., which POSIX does
// not take for an absolute path (cp -rs refused it). Without it, each
// shell finds its own: /c/c4w/c4.
if (WIN) { delete process.env.PWD; delete process.env.OLDPWD; }
const memTotalMb = () => WIN ? totalmem() / 1048576
  : +/MemTotal:\s+(\d+)/.exec(readFileSync('/proc/meminfo', 'utf8'))[1] / 1024;
if (!opt.buildJobs)
  opt.buildJobs = Math.max(2, Math.min(opt.cpus, Math.floor(Math.max(opt.mem, memTotalMb()) / 1536)));
// ---- tools/check.txt ---------------------------------------------------
// what each need is: a shell's test, with what the tests themselves look in
// (~/opt/pctools/env.sh, where there is one)
const NEEDS = {
  kvm: ['QEMU with KVM', '[ -w /dev/kvm ] && command -v qemu-system-x86_64 && command -v qemu-system-i386'],
  // QEMU for its user network only (-M none: no guest, no KVM), as NAT to a c4pc-host's --net udp:
  qemu: ['QEMU (qemu-system-x86_64), KVM or not', 'command -v qemu-system-x86_64'],
  e2fsprogs: ['e2fsprogs (mke2fs, debugfs, e2fsck)', 'command -v mke2fs && command -v debugfs && command -v e2fsck'],
  iso: ['a maker of ISO images (xorriso, genisoimage or mkisofs)', 'command -v xorrisofs || command -v xorriso || command -v genisoimage || command -v mkisofs'],
  grub: ['GRUB for a BIOS CD, and xorriso', 'command -v xorriso && { command -v grub-mkrescue-pc || [ -d /usr/lib/grub/i386-pc ]; }'],
  openssl: ['openssl', 'command -v openssl'],
  ssh: ["OpenSSH's client", 'command -v ssh && command -v ssh-keygen && command -v sftp'],
  net: ['curl and nc', 'command -v curl && command -v nc'],
  python: ['Python 3', 'command -v python3'],
  m32: ['gcc -m32', 'echo "int main(){return 0;}" | gcc -m32 -x c - -o /dev/null'],
  // the ports that choose gcc (plan-gccpkg): the Makefile's C4_GCC
  c4gcc: ["gcc's C4 target (c4-elf-gcc: ~/opt/c4-gcc, plan-gccpkg)", '[ -x "$HOME/opt/c4-gcc/bin/c4-elf-gcc" ] || command -v c4-elf-gcc'],
  games: ['the games and ports checked out (git submodule update --init)', 'ls games/doom/c4.mk games/quake/c4.mk ports/vim/c4.mk'],
  // (data of this machine's own, outside the tree: through Argus the test runs here
  // and nowhere else; a machine that runs the suite is taken to have it)
  here: ['this machine: data outside the tree, or programs built against its C library', 'true'],
};
const CHECK = 'tools/check.txt';
const plan = new Map();                 // test -> { tier, needs, with, skips, why }
const without = new Set(opt.without);
let left = [];                          // of the tier, not run: their need is one of `without`
function readCheck() {
  const die = m => { console.error(`check: ${m}`); process.exit(2); };
  if (!['quick', 'full'].includes(opt.check)) die(`--check quick or full, not '${opt.check}'`);
  for (const w of without) if (!NEEDS[w]) die(`--without ${w}: not one of ${Object.keys(NEEDS).join(' ')}`);
  readFileSync(CHECK, 'utf8').split('\n').forEach((line, n) => {
    const at = `${CHECK}:${n + 1}`;
    line = line.replace(/^#.*/, '').trimEnd();
    if (!line) return;
    const sk = /^skip\s+(test-\S+)\s+\/(.+)\/\s+(\S.*)$/.exec(line);
    if (sk) {
      if (!plan.has(sk[1])) die(`${at}: a skip of ${sk[1]}, which is not named above it`);
      plan.get(sk[1]).skips.push({ re: new RegExp(sk[2]), why: sk[3] });
      return;
    }
    const kn = /^known\s+(test-\S+)\s+\/(.+)\/\s+(\S.*)$/.exec(line);
    if (kn) {
      if (!plan.has(kn[1])) die(`${at}: a known failure of ${kn[1]}, which is not named above it`);
      plan.get(kn[1]).known.push({ re: new RegExp(kn[2]), why: kn[3] });
      return;
    }
    const m = /^(test(?:-\S+)?)\s+(quick|full|in|hand)((?:\s+[a-z]+=\S+)*)\s*(.*)$/.exec(line);
    if (!m) die(`${at}: not understood: ${line}`);
    if (plan.has(m[1])) die(`${at}: ${m[1]} named twice`);
    const t = { tier: m[2], needs: [], with: [], of: '', skips: [], known: [], why: m[4] };
    for (const kv of m[3].trim().split(/\s+/).filter(Boolean)) {
      const [k, v] = kv.split('=');
      if (k === 'needs') { t.needs = v.split(','); for (const x of t.needs) if (!NEEDS[x]) die(`${at}: needs=${x}: not one of ${Object.keys(NEEDS).join(' ')}`); }
      else if (k === 'with') t.with = v.split(',');
      else if (k === 'of') t.of = v;
      else die(`${at}: ${k}=`);
    }
    if (t.tier === 'in' && !t.of) die(`${at}: in what? (of=TEST)`);
    if (t.tier === 'hand' && !t.why) die(`${at}: by hand, and no reason`);
    plan.set(m[1], t);
  });
  // a test another runs is in that one's tier, and needs to be a test that runs
  for (const [t, p] of plan) if (p.tier === 'in') {
    const q = plan.get(p.of);
    if (!q || !['quick', 'full'].includes(q.tier)) die(`${CHECK}: ${t} is in ${p.of}, which is not run`);
  }
  // every test there is, and none that is not
  let db = '';
  try { db = execFileSync('make', ['-npq', '.DEFAULT'], { encoding: 'utf8', maxBuffer: 1 << 28, stdio: ['ignore', 'pipe', 'ignore'] }); }
  catch (e) { db = e.stdout || ''; }
  const have = new Set([...db.matchAll(/^(test(?:-[\w.-]+)?):(?!=)/gm)].map(m => m[1]));
  if (have.size < 20) die('make did not say what tests there are');
  const unnamed = [...have].filter(t => !plan.has(t));
  if (unnamed.length) die(`not in ${CHECK}: ${unnamed.join(' ')} (each wants a line there: its tier, or why not)`);
  // (a test of a game's or a port's is the Makefile's only where that one is
  // checked out: needs=games)
  const gone = [...plan.keys()].filter(t => !have.has(t) && !plan.get(t).needs.includes('games'));
  if (gone.length) die(`in ${CHECK}, and the Makefile has none: ${gone.join(' ')}`);
  // what the machine has
  const mine = [...plan].filter(([, p]) => p.tier === 'quick' || (opt.check === 'full' && p.tier === 'full'));
  const missing = new Map();
  for (const [t, p] of mine) for (const n of p.needs) if (!without.has(n)) missing.set(n, [...(missing.get(n) || []), t]);
  for (const n of [...missing.keys()]) {
    try { execFileSync('bash', ['-c', `[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh; { ${NEEDS[n][1]}; } > /dev/null 2>&1`]); missing.delete(n); } catch {}
  }
  if (missing.size) {
    for (const [n, ts] of missing) console.error(`check: not here: ${NEEDS[n][0]}, for ${ts.join(' ')}`);
    die(`get them, or leave their tests out: CHECK_WITHOUT="${[...missing.keys()].join(' ')}"`);
  }
  left = mine.filter(([, p]) => p.needs.some(n => without.has(n))).map(([t]) => t);
  tests.push(...mine.map(([t]) => t).filter(t => !left.includes(t)));
  process.env.C4_NO_SKIP = '1';
}
if (opt.check) readCheck();
if (!tests.length) tests.push(...execFileSync('make', ['-s', 'print-suite'], { encoding: 'utf8' }).trim().split(/\s+/));
mkdirSync(opt.out, { recursive: true });

const STATS = '.suite-stats.json';
let stats = {};
try { stats = JSON.parse(readFileSync(STATS, 'utf8')); } catch {}
// unseen: long, so that it starts early, and middling in size -- the
// memory check is made against what is available when it starts, and an
// underestimate costs swap, not a failure
const UNSEEN = { wall: 1800, mem: 600, cpu: 1 };
const est = t => {
  const s = stats[t] || {};
  return {
    wall: s.wall ?? UNSEEN.wall,
    mem: s.mem !== undefined ? s.mem * 1.15 + 50 : UNSEEN.mem,
    cpu: s.cpu !== undefined ? Math.min(opt.cpus, Math.max(1, Math.round(s.cpu))) : UNSEEN.cpu,
  };
};

const t0 = Date.now();
// the host's load (1 minute), at the start and at its most: a test that
// fails on time on a host busier than its processors may be the host's
const loadNow = () => { try { return +readFileSync('/proc/loadavg', 'utf8').split(' ')[0]; } catch { return NaN; } };
const load0 = loadNow();
let peakLoad = load0;
const secs = ms => Math.round(ms / 1000);
const result = join(opt.out, 'result.txt');
writeFileSync(result, '');
const note = line => { writeFileSync(result, line + '\n', { flag: 'a' }); console.log(line); };

// ---- /proc: Linux's, or on Windows MSYS2's ------------------------------
const PAGE = 4096;
// with --mem, what the machine has yet to be given counts as available
function memAvailableMb() {
  if (WIN) return freemem() / 1048576 + Math.max(0, opt.mem - totalmem() / 1048576);
  const info = readFileSync('/proc/meminfo', 'utf8');
  const kb = k => +(new RegExp(`${k}:\\s+(\\d+)`).exec(info) || [0, 0])[1] / 1024;
  return Math.min(kb('MemAvailable') + Math.max(0, opt.mem - kb('MemTotal')), capRoomMb());
}
// What the memory caps this process runs under leave (cgroup v2: memory.max, of
// its own group and those above it, less what each holds but its page cache,
// which the kernel gives back); Infinity with none. A job under Argus has one:
// past it the whole job is stopped, the suite and every test in it.
function capRoomMb() {
  let room = Infinity;
  try {
    const rel = /^0::(.*)$/m.exec(readFileSync('/proc/self/cgroup', 'utf8'))?.[1];
    if (!rel) return room;
    for (let g = rel; ; g = g.slice(0, g.lastIndexOf('/'))) {
      const d = `/sys/fs/cgroup${g}`;
      let max = 'max';
      try { max = readFileSync(`${d}/memory.max`, 'utf8').trim(); } catch {}
      if (max !== 'max') {
        const cur = +readFileSync(`${d}/memory.current`, 'utf8');
        const file = +(/^file (\d+)$/m.exec(readFileSync(`${d}/memory.stat`, 'utf8'))?.[1] || 0);
        room = Math.min(room, (+max - (cur - file)) / 1048576);
      }
      if (!g || g === '/') break;
    }
  } catch {}
  return room;
}
// On Windows (docs/windows.md) node is not an MSYS2 program and cannot
// read MSYS2's /proc, and Windows' own idea of who started whom is no
// use: an MSYS2 exec is a new Windows process whose parent has gone. So
// one MSYS2 shell, kept for the whole run, reads /proc for each request:
// every process's MSYS2 pid, parent, resident pages and Windows pid. The
// tree is MSYS2's, and a test's root is found by the Windows pid node has
// for it. MSYS2's pages are 64K, so it says their size first.
let sh;
function winProcesses() {
  if (!sh) {
    const script = `getconf PAGESIZE
      while read -r _; do
        for d in /proc/[0-9]*; do
          read -r w < $d/winpid && read -r st < $d/stat && read -r _ r _ < $d/statm || continue
          st=\${st##*) }; set -- $st
          echo "\${d#/proc/} $2 $r $w"
        done 2>/dev/null
        echo END
      done`;
    sh = spawn('sh', ['-c', script], { stdio: ['pipe', 'pipe', 'ignore'] });
    sh.buf = ''; sh.waiting = [];
    sh.stdout.setEncoding('utf8');
    sh.stdout.on('data', d => {
      sh.buf += d;
      if (!sh.page) {
        const i = sh.buf.indexOf('\n');
        if (i < 0) return;
        sh.page = +sh.buf.slice(0, i); sh.buf = sh.buf.slice(i + 1);
      }
      let i;
      while ((i = sh.buf.indexOf('END\n')) >= 0) {
        const block = sh.buf.slice(0, i);
        sh.buf = sh.buf.slice(i + 4);
        sh.waiting.shift()?.(block);
      }
    });
  }
  return new Promise(res => { sh.waiting.push(res); sh.stdin.write('\n'); }).then(block => {
    const kids = new Map(), rss = new Map(), root = new Map();
    for (const line of block.split('\n')) {
      const [pid, ppid, pages, winpid] = line.trim().split(' ').map(Number);
      if (!pid) continue;
      rss.set(pid, pages * sh.page / 1048576);
      root.set(winpid, pid);
      if (!kids.has(ppid)) kids.set(ppid, []);
      kids.get(ppid).push(pid);
    }
    return { kids, rss, root };
  });
}
// every process: its parent and resident size, in MB
async function processes() {
  if (WIN) return winProcesses();
  const kids = new Map(), rss = new Map();
  for (const d of readdirSync('/proc')) {
    if (!/^\d+$/.test(d)) continue;
    try {
      const st = readFileSync(`/proc/${d}/stat`, 'utf8');
      const ppid = +st.slice(st.lastIndexOf(')') + 2).split(' ')[1];
      const pages = +readFileSync(`/proc/${d}/statm`, 'utf8').split(' ')[1];
      rss.set(+d, pages * PAGE / 1048576);
      if (!kids.has(ppid)) kids.set(ppid, []);
      kids.get(ppid).push(+d);
    } catch {}                          // gone meanwhile
  }
  return { kids, rss };
}
function treeMb(pid, p) {
  if (p.root) pid = p.root.get(pid) ?? pid;   // Windows: node's pid for it, to MSYS2's
  let mb = 0;
  const stack = [pid], seen = new Set();
  while (stack.length) {
    const q = stack.pop();
    if (seen.has(q)) continue;
    seen.add(q);
    mb += p.rss.get(q) || 0;
    for (const k of p.kids.get(q) || []) stack.push(k);
  }
  return mb;
}

// ---- running one make, timed ----------------------------------------
// the shell's `time` gives the CPU time of everything make waited for (GNU
// time did until 2026-12-18, when a clean machine turned out to have none)
function run(target, log, makeArgs) {
  const timing = log + '.time';
  const fd = openSync(log, 'w');
  if (opt.via) {
    // a job of its own: where it ran, and what Argus said of it, are in its log too
    const child = spawn(opt.via, ['make', ...makeArgs, target], { stdio: ['ignore', fd, fd], env: viaEnv(target) });
    closeSync(fd);
    const job = { target, child, start: Date.now(), peak: 0, now: 0, timing: null };
    job.done = new Promise(res => {
      child.on('error', e => { writeFileSync(log, `suite: could not start ${opt.via}: ${e.message}\n`, { flag: 'a' }); job.code = 127; res(job); });
      child.on('exit', code => { job.code = code ?? 1; res(job); });
    });
    return job;
  }
  // MSYS2's GNU time on Windows, found on the PATH: node is not an MSYS2
  // program, and has no /usr/bin
  const child = WIN
    ? spawn('time', ['-f', '%e %U %S', '-o', timing, 'make', ...makeArgs, target], { stdio: ['ignore', fd, fd] })
    : spawn('bash', ['-c', 'TIMEFORMAT="%R %U %S"; exec 3>&2; { time make "$@" 2>&3; } 2> "$0"', timing, ...makeArgs, target],
      { stdio: ['ignore', fd, fd] });
  closeSync(fd);
  const job = { target, child, start: Date.now(), peak: 0, now: 0, timing };
  job.done = new Promise(res => child.on('exit', code => { job.code = code; res(job); }));
  return job;
}
// what a test run through Argus is started with: c4-lock's choices are its own,
// but for sharing this folder and a cap from its peak here (3 GB at least)
function viaEnv(t) {
  const e = { ...process.env, C4_LOCK_SHARE_FOLDER: '1', SUITE_VIA: '' };
  for (const k of ['C4_LOCK_MEM', 'C4_LOCK_CORES', 'C4_LOCK_HEAVY', 'C4_LOCK_REMOTE', 'C4_LOCK_DIR', 'C4_LOCK_LIMIT', 'C4_LOCK_REPORT']) delete e[k];
  e.C4_LOCK_MEM = `${Math.max(3072, Math.ceil((stats[t]?.mem || 0) * 1.5))}M`;
  // what it reads outside the tree is on this machine alone. (The games' own data is in
  // the tree, ignored files and all: a mirror worker gets it, a far one gets tracked
  // files only, and c4-lock sends no test of the suite's far.)
  if ((plan.get(t)?.needs || []).includes('here')) e.C4_LOCK_REMOTE = '0';
  return e;
}
function cpuOf(job) {
  if (!job.timing) return 1;
  try {
    const [e, u, s] = readFileSync(job.timing, 'utf8').trim().split('\n').pop().split(' ').map(Number);
    return e > 0 ? (u + s) / e : 1;
  } catch { return 1; }
}

// ---- phase one: everything the tests are built from ------------------
// `make -p` prints the rules as make sees them: each test's
// prerequisites, and its recipe, unexpanded, where $(MAKE) X shows what
// it builds again. Asked for .DEFAULT, which has no recipe, it runs
// nothing: asked for the tests, even -n runs every recipe line with
// $(MAKE) in it, and with it some of the tests themselves.
function prerequisites() {
  let db = '';
  try { db = execFileSync('make', ['-npq', '.DEFAULT'], { encoding: 'utf8', maxBuffer: 1 << 28, stdio: ['ignore', 'pipe', 'ignore'] }); }
  catch (e) { db = e.stdout || ''; }
  // every rule: its prerequisites and its recipe
  const rules = new Map();
  const lines = db.split('\n');
  for (let i = 0; i < lines.length; i++) {
    const m = /^([^\s:#=]+):(?!=)\s*(.*)$/.exec(lines[i]);
    if (!m) continue;
    const recipe = [];
    for (let j = i + 1; j < lines.length && /^(\t|#|$)/.test(lines[j]); j++)
      if (lines[j][0] === '\t') recipe.push(lines[j]);
    rules.set(m[1], { prereqs: m[2].split('|')[0].split(/\s+/).filter(Boolean), recipe });
  }
  const phony = new Set((rules.get('.PHONY') || { prereqs: [] }).prereqs);
  // A test that is another's prerequisite (test-libc-bare, of test-doom,
  // test-quake and test-duke3d) runs once, as a job of its own, and the
  // others are told it is made: else each runs it again, at once, in the
  // same scratch directory (.libc_t), and they delete each other's files.
  // A run-* prerequisite is left to its test. Everything else is built
  // here, phony steps too (pre copies the images into the top directory,
  // which tests running at once would do over each other).
  // (and with --check, what a plain `make` builds: some tests read its images,
  // test_basic or c4cc.c4r, without naming them, and passed only in a tree
  // where it had been run -- 2026-12-18, a clean clone)
  const want = new Set(opt.check ? ['all', 'c4bb-images'] : ['c4bb-images']);
  const sub = new Set();
  const add = p => {
    if (/^test-/.test(p)) { sub.add(p); if (!tests.includes(p)) tests.push(p); return; }
    if (tests.includes(p) || want.has(p) || /^run-/.test(p)) return;
    want.add(p);
  };
  for (const t of tests) {
    const r = rules.get(t);
    if (!r) continue;
    r.prereqs.forEach(add);
    for (const line of r.recipe) {
      const m = /\$\(MAKE\)((?:\s+-\S+)*)\s+([^\s;&|)]+)/.exec(line);
      if (m && !m[2].startsWith('$')) add(m[2]);
    }
  }
  // What this phase builds that is no file -- c4bb-images, phony, whose
  // recipe (build-images.sh) every test would otherwise run again, all of
  // them at once over the same src/c4bb/images -- the tests are told is
  // made already (make -o).
  const held = [...want].filter(p => rules.get(p)?.recipe.length && (phony.has(p) || !existsSync(p)));
  return { prep: [...want], held: [...held, ...sub] };
}

const { prep, held } = prerequisites();
let buildFailed = false;
if (opt.listPrep) { console.log(prep.join('\n') + `\n(held: ${held.join(' ')})`); process.exit(0); }
if (opt.build) {
  const log = join(opt.out, 'build.log');
  const fd = openSync(log, 'w');
  const s = Date.now();
  // the images first (build-images.sh), and what a plain make builds: much
  // that the tests name is made by those two alone, and no rule says so
  // (src/c4bb/images/..., the firmware's stages: a clean tree found them)
  const first = prep.filter(p => p === 'all' || p === 'c4bb-images'), rest = prep.filter(p => !first.includes(p));
  // ... and the second told they are made: c4bb-images is phony, and every
  // rule that names it ran build-images.sh again, at once, while c4ix-pkgs
  // read its disk (2026-12-18)
  // A recipe's own $(MAKE) is not told: make passes no -o down. Those that
  // reach c4bb-images do through C4PC_IMAGES_DEP, and a variable on the command
  // line is passed down, so it goes too (c4pc.iso's $(MAKE) c4ix-pkgs, gone
  // now, ran build-images.sh a second time that way)
  const mk = (targets, made = []) => new Promise(res =>
    spawn('make', ['-s', ...(opt.keepGoing ? ['-k'] : []), `-j${opt.buildJobs}`, ...made.flatMap(t => ['-o', t]),
      ...(made.includes('c4bb-images') ? ['C4PC_IMAGES_DEP='] : []), ...targets],
      { stdio: ['ignore', fd, fd] }).on('exit', res));
  let code = first.length ? await mk(first) : 0;
  if (code === 0 || opt.keepGoing) { const c2 = await mk(rest, first.filter(t => t !== 'all')); code = code || c2; }
  closeSync(fd);
  note(`build exit=${code} ${secs(Date.now() - s)}s (${prep.length} targets, -j${opt.buildJobs})`);
  if (code !== 0) {
    buildFailed = true;
    const tail = readFileSync(log, 'utf8').trimEnd().split('\n');
    const errs = tail.filter(l => /\berror\b|\*\*\*|did not compile|aborting|No such file/i.test(l)).slice(-12);
    for (const l of errs.length ? errs : tail.slice(-12)) note(`  ${l.slice(0, 200)}`);
    if (!opt.keepGoing) {
      note(`FAILED: the build (${log}); no test was run`);
      note('DONE');
      process.exit(1);
    }
  }
}

// ---- phase two: the tests, packed -------------------------------------
const queue = tests.slice().sort((a, b) => est(b).wall - est(a).wall);
const running = new Set();
const finished = [];
let peakTotal = 0;

function fits(t) {
  if (!running.size) return true;
  if (running.size >= opt.jobs) return false;
  // two that use one thing (a port, a scratch folder) are not run at once
  const mineWith = plan.get(t)?.with || [];
  for (const j of running) if ((plan.get(j.target)?.with || []).some(x => mineWith.includes(x))) return false;
  if (opt.via) return true;             // room and processors are Argus's to find
  const e = est(t);
  let cpu = e.cpu, grow = 0;
  for (const j of running) {
    const ej = est(j.target);
    cpu += ej.cpu;
    grow += Math.max(0, ej.mem - j.now);
  }
  return cpu <= opt.cpus && memAvailableMb() - grow - e.mem >= opt.reserve;
}

// where Argus ran a test (c4-lock's line "jN slot K on HOST, ..." in its log)
function whereOf(log) {
  try { const m = /^c4-lock: j\d+ slot \d+ on ([\w.-]+)/m.exec(readFileSync(log, 'utf8')); return m ? ` on ${m[1]}` : ''; } catch { return ''; }
}

// what TEST says it skipped, but for what check.txt declares
function skipped(t, log) {
  let s = '';
  try { s = readFileSync(log, 'utf8'); } catch { return []; }
  return s.split('\n').filter(l => /^\s*skip\s|\bSKIP(PED)?\b|: skipped\b|\bskipped, no\b|\): skipped|, skipped$/.test(l))
    .filter(l => !(plan.get(t)?.skips || []).some(k => { if (k.re.test(l)) { k.used = true; return true; } return false; }));
}

// A test that failed, and all it says failed is what check.txt calls known:
// how many lines, and which were expected and not there. Anything else it says
// failed, a program that died, or nothing said at all: null, and it has failed.
function known(t, log) {
  const ks = plan.get(t)?.known || [];
  if (!ks.length) return null;
  let s = '';
  try { s = readFileSync(log, 'utf8'); } catch { return null; }
  // what says it failed, and what a known line names though it does not say
  // FAIL ("rain on C4IX differs from gcc's"): every one of them known, and one at least
  const fails = s.split('\n').filter(l => /\bFAIL(ED|URES?|S)?\b|^Node\.js v\d|Segmentation fault|core dumped/.test(l) || ks.some(k => k.re.test(l)));
  const hit = new Set();
  for (const l of fails) {
    const k = ks.find(k => k.re.test(l));
    if (!k) return null;
    hit.add(k);
  }
  return fails.length ? { n: fails.length, gone: ks.filter(k => !hit.has(k)) } : null;
}

function startFitting() {
  // the longest first; when it does not fit, a shorter one that does
  for (let i = 0; i < queue.length; i++) {
    if (!fits(queue[i])) continue;
    const t = queue.splice(i, 1)[0];
    const job = run(t, join(opt.out, `${t}.log`), ['-s', ...held.filter(h => h !== t).flatMap(h => ['-o', h]),
      ...(held.includes('c4bb-images') ? ['C4PC_IMAGES_DEP='] : [])]);
    running.add(job);
    job.done.then(j => {
      running.delete(j);
      j.wall = (Date.now() - j.start) / 1000;
      j.cpu = cpuOf(j);
      j.skips = skipped(j.target, join(opt.out, `${j.target}.log`));
      if (opt.check && j.skips.length) j.failed = true;
      if (j.code !== 0) {
        j.known = opt.check ? known(j.target, join(opt.out, `${j.target}.log`)) : null;
        if (!j.known) j.failed = true;
      }
      finished.push(j);
      // a failure's numbers are of what it did before failing: not kept; nor those
      // of a test run through Argus, whose time counts its wait and its copy
      if (j.code === 0 && !opt.via) {
        stats[j.target] = { wall: Math.round(j.wall), mem: Math.round(j.peak), cpu: +j.cpu.toFixed(2) };
        writeFileSync(STATS, JSON.stringify(stats, null, 1) + '\n');
      }
      note(`${j.target} exit=${j.code} ${Math.round(j.wall)}s ${opt.via ? `through Argus${whereOf(join(opt.out, `${j.target}.log`))}` : `${Math.round(j.peak)}MB cpu ${j.cpu.toFixed(1)}`}` +
           (j.skips.length ? `, ${j.skips.length} skipped${opt.check ? ', and not declared: a failure' : ''}` : ''));
      if (j.known) note(`  failed as ${CHECK} says it does: ${j.known.n} lines, all known` +
        j.known.gone.map(k => `; not this time: /${k.re.source}/`).join(''));
      for (const l of j.skips.slice(0, 5)) note(`  ${l.trim().slice(0, 180)}`);
    });
    i = -1;                             // what fits has changed
  }
}

const s2 = Date.now();
await new Promise(res => {
  const tick = async () => {
    if (running.size) {
      const p = await processes();
      let total = 0;
      for (const j of running) { if (opt.via) continue; j.now = treeMb(j.child.pid, p); j.peak = Math.max(j.peak, j.now); total += j.now; }
      peakTotal = Math.max(peakTotal, total);
      const l = loadNow();
      if (l > peakLoad) peakLoad = l;
    }
    startFitting();
    if (!running.size && !queue.length) return res();
    setTimeout(tick, 1000);
  };
  tick();
});

const failed = finished.filter(j => j.failed).map(j => j.target);
note(`tests ${secs(Date.now() - s2)}s, ${opt.via ? `through Argus (${opt.via}), ${opt.jobs} at most at once` : `at most ${Math.round(peakTotal)}MB at once`}; total ${secs(Date.now() - t0)}s`);
if (!Number.isNaN(load0)) {
  const all = cpus().length;
  note(`host load ${load0} at the start, at most ${peakLoad}, on ${all} processors` +
       (peakLoad > all ? ' -- OVERLOADED: a failure on time may be the host, not the test' : ''));
}
if (left.length) note(`left out, without ${[...without].join(', ')}: ${left.join(' ')}`);
if (opt.check) {
  const by = [...plan].filter(([, p]) => p.tier === 'hand').map(([t]) => t);
  const said = [...plan].flatMap(([t, p]) => p.skips.filter(k => k.used).map(k => `${t}: ${k.why}`));
  if (said.length) note(`skipped, as declared: ${said.join('; ')}`);
  if (opt.check === 'full') note(`by hand, not run here: ${by.join(' ')} (${CHECK} says why)`);
}
if (buildFailed) failed.unshift('the build');
const old = finished.filter(j => j.known && !j.failed).map(j => j.target);
note(failed.length ? `FAILED: ${failed.join(' ')}`
  : opt.check ? `check ${opt.check}: ${old.length ? `${finished.length - old.length} passed, ${old.length} WITH KNOWN FAILURES (${old.join(' ')})` : `all ${finished.length} passed`}${left.length ? `, ${left.length} LEFT OUT` : ''}` : `all ${finished.length} passed`);
note('DONE');
process.exit(failed.length ? 1 : 0);
