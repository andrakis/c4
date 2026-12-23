// dbg-share.js - the debugger's words that every CPU's thread sees, on
// the parallel engine (par.js, ap.js; plan-debugger.md 3.4).
//
// On threads each CPU past 0 runs in a worker of its own, with a Debug
// of its own (dbg.js), which cannot see CPU 0's. They share one small
// SharedArrayBuffer, made with the control block and handed to each
// worker as it starts (a worker running flat out reads no messages):
//
//   - the header: the stop word (a CPU stopped, or the debugger asked:
//     every CPU parks at its next slice), an epoch the debugger bumps to
//     let them go, the first CPU that stopped, where the running task's id
//     is (qC4.TaskAt), a generation for the breakpoints, the catches and
//     the ring's switch, and the tracepoints' log's two counts;
//   - a block per CPU: parked or not, a command from the debugger (step,
//     set a register) and its result, the registers as the CPU last left
//     them, and why it stopped (a breakpoint, a watchpoint's access, a
//     catch);
//   - the breakpoints and watchpoints, as CPU 0's Debug has them. Each
//     worker rebuilds its own from these when the generation moves
//     (Debug.sync), between slices. A hit and an ignore count are the
//     shared words themselves, so every CPU counts the same breakpoint;
//   - each CPU's branch ring (plan D5): the last 64 control transfers
//     its debug loop saw, which CPU 0's debugger reads as it reads the
//     CPU's registers;
//   - the log: a ring of 64 tracepoint hits that the workers add to and
//     CPU 0's Debug takes out between its slices (Debug.drain).
//
// The generation is odd while CPU 0 writes the table: a worker that reads
// it then, or sees it move while it reads, tries again at its next slice.

export const MAXCPU = 32;
export const MAXBP = 256;
export const DH = { GEN: 0, STOP: 1, EPOCH: 2, FIRST: 3, TCUR: 4, TOFF: 5, HAST: 6, NBP: 7, CATCH: 8, RING: 9, LOGW: 10, LOGR: 11, LOST: 12 };
const HDR = 16;
// a CPU's words. STATE: its par.js S (OFF, RUN, WAIT, HALT) as it parked.
// The S* words are the stop's: SKIND 0 a breakpoint, 1 a watchpoint, 2 a
// catch; for a watchpoint the address, its length, the access (1 write, 2
// read), the old and new values' first 8 bytes, the writer's pc, what
// wrote (dbg.js HOW) and its argument; for a catch which (CATCHES) and its
// address
export const DC = {
  PARK: 0, CMD: 1, ARG0: 2, ARG1: 3, RES: 4,
  PC: 5, SP: 6, BP: 7, A: 8, MODE: 9, CYLO: 10, CYHI: 11, TRAPH: 12, INTERVAL: 13, PTBR: 14, UDIR: 15, TASK: 16,
  WHY: 17, BPID: 18, SPC: 19, SCYLO: 20, SCYHI: 21, SSP: 22, SBP: 23, SA: 24, SMODE: 25,
  SKIND: 26, SADDR: 27, SLEN: 28, SACC: 29, SOLD0: 30, SOLD1: 31, SNEW0: 32, SNEW1: 33, SWPC: 34, SHOW: 35, SHOWARG: 36,
  SCATCH: 37, STASK: 38,
};
const CSTRIDE = 40;
// a breakpoint's or watchpoint's words. A watchpoint (F.WATCH) keeps its
// length in BPMIN and its access (1 write, 2 read, 3 either) in MODE.
export const DE = { ID: 0, ADDR: 1, FLAGS: 2, CPU: 3, MODE: 4, BPMIN: 5, TASK: 6, IGNORE: 7, HITS: 8 };
const ESTRIDE = 9;
export const F = { USER: 1, CPU: 2, MODE: 4, BPMIN: 8, TASK: 16, TEMP: 32, WATCH: 64, LOG: 128 };
export const CMD = { NONE: 0, STEP: 1, SET: 2 };
// the registers a SET may change, in dbg-server.js's order
export const SETTABLE = ['pc', 'sp', 'bp', 'a', 'mode'];
// the catches, a bit each in DH.CATCH
export const CATCHES = ['wild', 'guard', 'tlev', 'rom', 'dbg'];
// the ring: 64 pairs (from, to), then the next pair's word, how many are
// filled, and the last instruction's pc (where a loop left off)
export const RING = 131;
// a log entry's words
export const DL = { ID: 0, CPU: 1, TASK: 2, CYLO: 3, CYHI: 4, PC: 5, WPC: 6, ADDR: 7, OLD0: 8, OLD1: 9, NEW0: 10, NEW1: 11,
                    HOW: 12, HOWARG: 13, ACC: 14, LEN: 15, BT: 16, READY: 20 };
export const NBT = 4, NLOG = 64;
const LSTRIDE = 21;

export const cpuWord = (k, f) => HDR + k * CSTRIDE + f;
export const bpWord = (i, f) => HDR + MAXCPU * CSTRIDE + i * ESTRIDE + f;
const RINGS = HDR + MAXCPU * CSTRIDE + MAXBP * ESTRIDE;
const LOGS = RINGS + MAXCPU * RING;
export const logWord = (i, f) => LOGS + (i % NLOG) * LSTRIDE + f;

export function newShared() {
  const sh = new Int32Array(new SharedArrayBuffer((LOGS + NLOG * LSTRIDE) * 4));
  sh[DH.FIRST] = -1;
  return sh;
}
// CPU k's ring, a view of the shared words
export const ringOf = (sh, k) => new Int32Array(sh.buffer, (RINGS + k * RING) * 4, RING);

// CPU k's registers, as m has them, for CPU 0's debugger to read
export function putRegs(sh, k, m, task) {
  const c = cpuWord(k, 0), cy = m.cycle;
  sh[c + DC.PC] = m.pc; sh[c + DC.SP] = m.sp; sh[c + DC.BP] = m.bp; sh[c + DC.A] = m.a;
  sh[c + DC.MODE] = m.mode | 0;
  sh[c + DC.CYLO] = cy % 4294967296 | 0; sh[c + DC.CYHI] = Math.floor(cy / 4294967296) | 0;
  sh[c + DC.TRAPH] = m.trapHandler | 0; sh[c + DC.INTERVAL] = m.cycleInterval | 0;
  sh[c + DC.PTBR] = m.mmu !== null && m.mmu.on ? m.mmu.ptbr | 0 : 0;
  sh[c + DC.UDIR] = m.udir | 0;
  sh[c + DC.TASK] = task | 0;
}
export function getRegs(sh, k) {
  const c = cpuWord(k, 0);
  return {
    pc: sh[c + DC.PC], sp: sh[c + DC.SP], bp: sh[c + DC.BP], a: sh[c + DC.A], mode: sh[c + DC.MODE],
    cycle: (sh[c + DC.CYLO] >>> 0) + sh[c + DC.CYHI] * 4294967296, cpu: k,
    trapHandler: sh[c + DC.TRAPH], cycleInterval: sh[c + DC.INTERVAL], ptbr: sh[c + DC.PTBR], udir: sh[c + DC.UDIR],
    task: sh[c + DC.TASK],
  };
}

// up to 8 bytes as two words, low first, and back
export const lo32 = b => (b[0] | b[1] << 8 | b[2] << 16 | b[3] << 24) | 0;
export const hi32 = b => b.length > 4 ? (b[4] | (b[5] | 0) << 8 | (b[6] | 0) << 16 | (b[7] | 0) << 24) | 0 : 0;
export function bytesOf(w0, w1, n) {
  const out = new Uint8Array(n);
  for (let i = 0; i < n; i++) out[i] = ((i < 4 ? w0 : w1) >>> (8 * (i & 3))) & 255;
  return out;
}

// A stop, put where CPU 0 reads it (ap.js) and read back (dbg.js allStop)
export function putStop(sh, k, s) {
  const c = cpuWord(k, 0), cy = s.cycle;
  sh[c + DC.SPC] = s.pc; sh[c + DC.SSP] = s.sp; sh[c + DC.SBP] = s.bp; sh[c + DC.SA] = s.a; sh[c + DC.SMODE] = s.mode | 0;
  sh[c + DC.SCYLO] = cy % 4294967296 | 0; sh[c + DC.SCYHI] = Math.floor(cy / 4294967296) | 0;
  sh[c + DC.BPID] = s.id | 0;
  sh[c + DC.SKIND] = s.reason === 'watch' ? 1 : s.reason === 'catch' ? 2 : 0;
  sh[c + DC.STASK] = s.task === undefined ? -1 : s.task | 0;
  if (s.reason === 'watch') {
    sh[c + DC.SADDR] = s.addr; sh[c + DC.SLEN] = s.len; sh[c + DC.SACC] = s.acc;
    sh[c + DC.SOLD0] = lo32(s.old); sh[c + DC.SOLD1] = hi32(s.old); sh[c + DC.SNEW0] = lo32(s.now); sh[c + DC.SNEW1] = hi32(s.now);
    sh[c + DC.SWPC] = s.wpc; sh[c + DC.SHOW] = s.how | 0; sh[c + DC.SHOWARG] = s.howArg | 0;
  } else if (s.reason === 'catch') {
    sh[c + DC.SCATCH] = CATCHES.indexOf(s.catch); sh[c + DC.SADDR] = s.addr | 0; sh[c + DC.SWPC] = s.wpc | 0;
  }
}
export function getStop(sh, k) {
  const c = f => sh[cpuWord(k, f)];
  const kind = c(DC.SKIND);
  const s = { reason: kind === 1 ? 'watch' : kind === 2 ? 'catch' : 'bp', cpu: k, pc: c(DC.SPC), sp: c(DC.SSP), bp: c(DC.SBP), a: c(DC.SA),
              mode: c(DC.SMODE), cycle: (c(DC.SCYLO) >>> 0) + c(DC.SCYHI) * 4294967296, id: c(DC.BPID), task: c(DC.STASK) };
  if (kind === 1) {
    const n = Math.min(8, c(DC.SLEN));
    Object.assign(s, { addr: c(DC.SADDR), len: c(DC.SLEN), acc: c(DC.SACC), old: bytesOf(c(DC.SOLD0), c(DC.SOLD1), n),
                       now: bytesOf(c(DC.SNEW0), c(DC.SNEW1), n), wpc: c(DC.SWPC), how: c(DC.SHOW), howArg: c(DC.SHOWARG) });
  } else if (kind === 2) Object.assign(s, { catch: CATCHES[c(DC.SCATCH)] || '?', addr: c(DC.SADDR), wpc: c(DC.SWPC) });
  return s;
}
