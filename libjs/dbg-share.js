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
//     is (qC4.TaskAt), and a generation for the breakpoints;
//   - a block per CPU: parked or not, a command from the debugger (step,
//     set a register) and its result, the registers as the CPU last left
//     them, and why it stopped;
//   - the breakpoints, as CPU 0's Debug has them. Each worker rebuilds its
//     own from these when the generation moves (Debug.sync), between
//     slices. A hit and an ignore count are the shared words themselves,
//     so every CPU counts the same breakpoint.
//
// The generation is odd while CPU 0 writes the table: a worker that reads
// it then, or sees it move while it reads, tries again at its next slice.

export const MAXCPU = 32;
export const MAXBP = 256;
export const DH = { GEN: 0, STOP: 1, EPOCH: 2, FIRST: 3, TCUR: 4, TOFF: 5, HAST: 6, NBP: 7 };
const HDR = 8;
// a CPU's words. STATE: its par.js S (OFF, RUN, WAIT, HALT) as it parked
export const DC = {
  PARK: 0, CMD: 1, ARG0: 2, ARG1: 3, RES: 4,
  PC: 5, SP: 6, BP: 7, A: 8, MODE: 9, CYLO: 10, CYHI: 11, TRAPH: 12, INTERVAL: 13, PTBR: 14, UDIR: 15, TASK: 16,
  WHY: 17, BPID: 18, SPC: 19, SCYLO: 20, SCYHI: 21, SSP: 22, SBP: 23, SA: 24, SMODE: 25,
};
const CSTRIDE = 26;
// a breakpoint's words
export const DE = { ID: 0, ADDR: 1, FLAGS: 2, CPU: 3, MODE: 4, BPMIN: 5, TASK: 6, IGNORE: 7, HITS: 8 };
const ESTRIDE = 9;
export const F = { USER: 1, CPU: 2, MODE: 4, BPMIN: 8, TASK: 16, TEMP: 32 };
export const CMD = { NONE: 0, STEP: 1, SET: 2 };
// the registers a SET may change, in dbg-server.js's order
export const SETTABLE = ['pc', 'sp', 'bp', 'a', 'mode'];

export const cpuWord = (k, f) => HDR + k * CSTRIDE + f;
export const bpWord = (i, f) => HDR + MAXCPU * CSTRIDE + i * ESTRIDE + f;

export function newShared() {
  const sh = new Int32Array(new SharedArrayBuffer((HDR + MAXCPU * CSTRIDE + MAXBP * ESTRIDE) * 4));
  sh[DH.FIRST] = -1;
  return sh;
}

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
