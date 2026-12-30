// hv.js - c4pc's hypervisor (src/c4pc/pc/hv.c, docs/c4pc-hypervisor.md)
// in libjs: the machine manager's window in page 0, HV_BASE 0x560-0x57c,
// the same registers and commands, so C4IX's vm, vmd and Machines run as
// they do on a PC booted from the C4PC disc.
//
//   0x560 ID     r: this machine's id (VM 0, the control, is 0)
//   0x564-0x570  A0..A3, a command's arguments
//   0x574 CMD    w: the command; 0x578 RES r: its answer
//   0x57c COUNT  r: machines at most (HV_MAX)
//
// VM 0 (HvControl) makes, starts, stops and attaches; any machine may ask
// its id and name (MYNAME, 30) and detach (HvGuest, a guest's own window). Each guest is a libjs
// machine of its own on threads of its own -- a Worker running worker.js
// on the page, a worker_thread running hvguest.mjs under cli.js --hv --
// which the HOST makes and ends: VM 0's commands become messages to it,
// host.post({ op, id, ... }) (start, stop, pause, resume, send, attach,
// kill). What VM 0 reads back, at once, as hv.c does -- a guest's state,
// counters, console and screen -- is in one SharedArrayBuffer (the BLOCK,
// below) that every guest writes its own slot of.
//
// What differs from hv.c (docs/c4pc-hypervisor.md, "In the browser"):
// - no processors to place guests on: each guest's CPUs are threads of
//   their own, so PLACE is taken and noted, and INFO's processor is its own;
// - the systems a guest runs (C4IX, C4KE, C4DOS) are the host's own
//   (HOSTSYS, 29: the page's images and disks), fetched by the guest
//   rather than copied out of VM 0's memory; NEW's copy still works;
// - its screen is drawn on the page, which leaves a thumbnail in its slot
//   once a second for THUMB;
// - the PC's disk is the browser's storage (pcdisk.js): VM 0's hd0, /vm on
//   it, guests' images extents of it as hv.c's are, and each CAP_MB at most;
//   a sparse one's pieces made by VM 0 as written (spCall, pcdisk.js SP).
// - the switch and its networks are hvnet.js's (FORWARD, NETMODE, NETDEF,
//   NETDEL, NETINFO): the same networks, with no LAN but the relay.

import { readExtents, DiskClient, XmapDisk, spChannel, spMerge, SP, SPS, SP_PIECE, SP_MAXE, CAP_MB } from './pcdisk.js';

// a guest's disks, from hv.js's start message: its hd0, the extents VM 0
// gave (C_DISK), on its own channel to the PC disk (its id's)
export function guestDisks(m) {
  if (!m || !m.diskSab || !m.disk) return [];
  // its sparse channel (pcdisk.js SP): its writes into holes asked of VM 0
  return [new XmapDisk(new DiskClient(m.diskSab, m.id, m.diskSectors), m.disk.table, m.disk.sectors, m.spSab ? new Int32Array(m.spSab) : null)];
}
// VM 0's: the whole PC disk, channel 0
export function pcDisk(pc) { return pc && pc.sab ? new DiskClient(pc.sab, 0, pc.sectors) : null; }

export const HV_BASE = 0x560, HV_END = 0x580;
export const C4I_HV = 0x400000, C4I_HVG = 0x800000;
export const HV_MAX = 8;
const R_ID = 0x560, R_A0 = 0x564, R_A1 = 0x568, R_A2 = 0x56c, R_A3 = 0x570, R_CMD = 0x574, R_RES = 0x578, R_COUNT = 0x57c;
export const C = {
  NAME: 1, MB: 2, ARGS: 3, NEW: 4, START: 5, STOP: 6, ATTACH: 7, DETACH: 8, STATE: 9, INFO: 10, DELETE: 11,
  DISK: 12, ATTACHED: 13, CDROM: 14, SEND: 15, THUMB: 16, LOG: 17, PAUSE: 18, RESUME: 19, SWAP: 20, HOST: 21,
  PLACE: 22, FORWARD: 23, NETMODE: 24, BOOTMAP: 25, NETDEF: 26, NETDEL: 27, NETINFO: 28, HOSTSYS: 29,
  MYNAME: 30, RENAME: 31, SETHOST: 32, INPUT: 33, VIEW: 34, VIEWREQ: 35, BOOTDEV: 36,
  // sparse images (plan-2gb A5): spCall
  SPARSE: 39, ALLOC_ASK: 40, ALLOC_DONE: 41, SPHELD: 42, SPRESET: 43, SPGEN: 44,
  TASKS: 52,     // a guest's tasks, for VM 0's vmtop (docs/c4pc-vmtop.md)
};
// the guest kernel's own, which may come between a task's command and its
// read of RES: they leave RES as it was (hv.c hv_wr)
const QUIET = c => c === C.MYNAME || c === C.SETHOST;
const GUEST_QUIET = c => QUIET(c) || c === C.TASKS;
export const S = { FREE: 0, MADE: 1, RUN: 2, HALT: 3, PAUSE: 4 };
const STATE_NAME = ['free', 'made', 'running', 'halted', 'paused'];

// ---- the block: a header, then a slot a guest ----
// header (i32): ATTACHED, the machine on the screen (the page and VM 0 both
// write it: Ctrl+Alt+Home on the page, ATTACH and DETACH here)
export const H_ATTACHED = 0;
const HEADER = 4096;
// a slot: words (i32) the guest publishes, counters (f64), its console's
// last 16 KB (a ring), and its screen's thumbnail, 640 x 480 at most, a
// word a pixel (0x00RRGGBB), which the page writes
// (words 16 to 23 are its name.) Machines' view (VIEW), which the page
// writes while VM 0 looks (VIEWING, a tenth of a second): FRAMES its
// screen's frames drawn, GW x GH its size, LOCKED a program has its pointer
export const W = {
  ALIVE: 0, HALTED: 1, STATUS: 2, SCREEN: 3, NCPU: 4, CONHEAD: 5, THSEQ: 6, THW: 7, THH: 8,
  REQW: 9, REQH: 10, NBLK: 11, HASNET: 12, NETIP: 13, RUNID: 14,
  FRAMES: 24, GW: 25, GH: 26, LOCKED: 27, VIEWING: 28,
  BOOTREQ: 29,   // BOOTDEV's ask, the guest's: 1 its disk, 2 its archive (VM 0 takes it: pump);
                 // words 30 to 33 the root device's name, NUL-ended (bootRoot)
  TKSEQ: 34,     // TASKS: its task record's sequence, odd while the guest writes it (tasks)
  TKLEN: 35,     // ... its bytes in the slot's TK area, 0 none
};
// (TKPUT: the record's put, Date.now(), 0 none; TKWANT: VM 0 wants it until)
export const F = { CYC: 0, CYCLES: 8, HEAP: 9, HUSED: 10, SSLOTS: 11, SUSED: 12, BLK: 13, NET: 25, IDLE: 30, UP: 38,
  TKPUT: 40, TKWANT: 41 };
// NAME: the guest's name, NUL-ended, in words 16 to 23 (MYNAME)
const NAME = 64, NAMELEN = 32;
const WORDS = 0, F64 = 256, CON = 1024, CONLEN = 16384, THUMB = CON + CONLEN, THMAX = 640 * 480;
// a guest's last task record (TASKS), after the thumbnail
const TK_AT = THUMB + THMAX * 4, TK_MAX = 24576;
export const SLOT = 1310720;               // TK_AT + TK_MAX, rounded up
export const BLOCK_BYTES = HEADER + HV_MAX * SLOT;
export const SCREEN = { NONE: 0, TEXT: 1, DISPLAY: 2 };
// ARGS as a machine that boots from its disk has them (BOOTDEV, hv.c's
// boot_args): --root ROOT first, any other --root and its word left out,
// every other word as it was
function bootArgs(args, root) {
  const w = args.split(' ').filter(Boolean), out = ['--root', root || 'hd0p1'];
  for (let k = 0; k < w.length; k++) { if (w[k] === '--root') { k++; continue; } out.push(w[k]); }
  return out.join(' ');
}
// BOOTDEV's root device's name, in slot words 30 to 33 (16 bytes)
const ROOT_AT = 120, ROOTLEN = 16;
const rootOk = r => /^[a-z0-9]{1,15}$/.test(r);
function bootRoot(s) { return new Uint8Array(s.w.buffer, s.w.byteOffset + ROOT_AT, ROOTLEN); }
// a guest's name into its slot, NUL-ended
function setName(s, name) {
  const b = new Uint8Array(NAMELEN);
  b.set(new TextEncoder().encode(name).subarray(0, NAMELEN - 1));
  s.name.set(b);
}

export function slotViews(sab, id) {
  const at = HEADER + id * SLOT;
  return {
    w: new Int32Array(sab, at + WORDS, 64),
    name: new Uint8Array(sab, at + WORDS + NAME, NAMELEN),
    f: new Float64Array(sab, at + F64, 96),
    con: new Uint8Array(sab, at + CON, CONLEN),
    thumb: new Int32Array(sab, at + THUMB, THMAX),
    tk: new Uint8Array(sab, at + TK_AT, TK_MAX),
  };
}

// ---- a guest's tasks (TASKS: hv.c's, docs/c4pc-vmtop.md) ----
// Its kernel puts a record of its tasks into its own slot while VM 0 wants
// them; VM 0 reads it behind the hypervisor's own header. Checked and
// cleaned here (as hv.c's tk_clean), so no reader trusts a guest's bytes
const TK = { HDR: 32, MIN: 64, HEAD: 64, ENTRY: 128, MAXT: 128, GAP: 250, EVERY: 1000, WANT: 5000 };
const g16 = (b, k) => b[k] | b[k + 1] << 8, g32 = (b, k) => (g16(b, k) | g16(b, k + 2) << 16) >>> 0;
// a name or command line: printable ASCII to its first NUL (else '?'), NULs after, its last byte 0
function tkText(b, at, n) {
  let k = 0;
  for (; k < n && b[at + k]; k++) if (b[at + k] < 32 || b[at + k] > 126) b[at + k] = 63;
  for (; k < n; k++) b[at + k] = 0;
  b[at + n - 1] = 0;
}
// the record R (a copy) checked and cleaned in place: the bytes to keep, or 0
export function tkClean(r) {
  if (r.length < TK.MIN || r[0] !== 84 || r[1] !== 83 || r[2] !== 75 || r[3] !== 49) return 0;   // TSK1
  const head = g16(r, 4), entry = g16(r, 6), n = g32(r, 8);
  if (head < TK.HEAD || entry < TK.ENTRY || n > TK.MAXT || head + n * entry > r.length) return 0;
  for (let k = 0; k < n; k++) {
    const e = head + k * entry;
    if (!'RSDTZ'.includes(String.fromCharCode(r[e + 12])) || !r[e + 12]) r[e + 12] = 63;
    r[e + 13] = r[e + 14] = r[e + 15] = 0;
    tkText(r, e + 56, 16);
    tkText(r, e + 72, 56);
  }
  return head + n * entry;
}
// 1 VM 0 wants the guest's tasks (and, ASKING, its last put is EVERY old), 0 not
function tkWanted(f, now, asking) {
  if (f[F.TKWANT] <= now) return 0;
  return !asking || !f[F.TKPUT] || now - f[F.TKPUT] >= TK.EVERY ? 1 : 0;
}
export const headerView = sab => new Int32Array(sab, 0, HEADER >> 2);

const enc = new TextEncoder(), dec = new TextDecoder('latin1');

// ---- VM 0's side ----
//
// host: { post(msg) } -- the page's or cli.js's, which makes the guests;
//       { systems: { NAME: ... } } the systems it has (HOSTSYS), and
//       hostInfo(): lines for HOST that the host knows (processors, ...)
// opts: { mhz, mmu, processors, memMb (all machines' arenas at most),
//         vm0Mb, onLog(line) }
export class HvControl {
  constructor(host, opts = {}) {
    this.host = host;
    this.opts = opts;
    this.sab = new SharedArrayBuffer(BLOCK_BYTES);
    this.hdr = headerView(this.sab);
    this.slots = [];
    for (let id = 0; id < HV_MAX; id++) this.slots.push(slotViews(this.sab, id));
    this.vms = [];
    for (let id = 0; id < HV_MAX; id++) this.vms.push({ state: S.FREE });
    this.vms[0] = { state: S.RUN, name: 'control' };
    this.pend = { name: '', args: '', mb: 64, mmu: 0, cpus: 1, ksys: '', bsys: '' };
    this.wins = new Map();                 // a set of arguments for each CPU that asks
    this.log = { pc: [], vm0: [] };        // c4pc's own log, and VM 0's console
    this.logBytes = { pc: 0, vm0: 0 };
    this.conRead = new Array(HV_MAX).fill(0);   // each guest's console, read into the log so far
    this.line = new Array(HV_MAX).fill('');
    this.t0 = Date.now();
    this.machine = null;
    this.infoBits = C4I_HV;
    this.placeAuto = true;
    // the PC disk (pcdisk.js): { sab, sectors, client }, VM 0's hd0 on channel 0
    this.disk = opts.disk || null;
    this.out('c4pc: hv: the hypervisor: this machine is VM 0, the control; `vm` makes others\n');
  }
  // the machine this is VM 0's window on (boot.js createMachine)
  attach(machine) { this.machine = machine; }

  // c4pc's log: a line of its own
  out(s) {
    this.logPut('pc', s);
    if (this.opts.onLog) this.opts.onLog(s);
  }
  logPut(which, s) {
    const b = typeof s === 'string' ? enc.encode(s) : s;
    const r = this.log[which];
    for (const x of b) r.push(x);
    if (r.length > 65536) r.splice(0, r.length - 32768);
    this.logBytes[which] += b.length;
  }
  // VM 0's console, a byte at a time (worker.js, cli.js onByte)
  conByte(b) {
    if (b === 13) return;
    const r = this.log.vm0;
    r.push(b);
    if (r.length > 65536) r.splice(0, r.length - 32768);
  }

  // the guests' consoles into c4pc's log, a line at a time ("vm1 NAME: ..."),
  // and their halts noticed: before every command, and from the host's timer
  pump() {
    for (let id = 1; id < HV_MAX; id++) {
      const v = this.vms[id];
      if (v.state === S.FREE || v.state === S.MADE) continue;
      const s = this.slots[id];
      const head = Atomics.load(s.w, W.CONHEAD) >>> 0;
      let from = this.conRead[id] >>> 0;
      if (head - from > CONLEN) from = head - CONLEN;
      let line = this.line[id];
      for (let k = from; k !== head; k = (k + 1) >>> 0) {
        const c = s.con[k % CONLEN];
        if (c === 10 || line.length >= 200) {
          this.logPut('pc', `vm${id} ${v.name}: ${line}\n`);
          if (this.opts.onGuestLine) this.opts.onGuestLine(id, v.name, line);
          line = c === 10 ? '' : String.fromCharCode(c);
        } else if (c !== 13) line += String.fromCharCode(c);
      }
      this.line[id] = line;
      this.conRead[id] = head;
      const ask = Atomics.load(s.w, W.RUNID) === v.runId ? Atomics.exchange(s.w, W.BOOTREQ, 0) : 0;
      if (ask === 1 || ask === 2) {
        const b = bootRoot(s), end = b.indexOf(0);
        const r = String.fromCharCode(...b.slice(0, end < 0 ? ROOTLEN : end));
        this.bootAsk(id, ask, rootOk(r) ? r : 'hd0p1');
      }
      if ((v.state === S.RUN || v.state === S.PAUSE) && Atomics.load(s.w, W.RUNID) === v.runId && Atomics.load(s.w, W.HALTED)) this.halted(id);
    }
  }
  // guest ID's BOOTDEV (hv.c): from its next start its disk (1) or its
  // archive (2); VM 0 is told (BOOTDEV from it), by the name, for vm.cfg
  bootAsk(id, dev, root) {
    const v = this.vms[id];
    v.bootdisk = dev === 1;
    v.bootroot = root;
    this.bootQ = (this.bootQ || []).filter(q => q.name !== v.name);
    this.bootQ.push({ name: v.name, dev, root });
    this.out(`c4pc: hv: vm${id} ${v.name} boots from its ${dev === 1 ? `disk (${root})` : 'archive'} from its next start\n`);
  }
  // guest ID halted on its thread: status 82 (C4IX's reboot) starts it again
  halted(id) {
    const v = this.vms[id], s = this.slots[id];
    const status = Atomics.load(s.w, W.STATUS);
    v.status = status;
    Atomics.store(s.w, W.TKLEN, 0); s.f[F.TKPUT] = 0; s.f[F.TKWANT] = 0;   // its tasks gone with it
    this.host.post({ op: 'kill', id });
    if (this.net && this.net.down) this.net.down(id);   // its port's MACs forgotten (hvnet.js)
    if (Atomics.load(this.hdr, H_ATTACHED) === id) this.setAttached(0);
    if (status === 82 && !this.stopping) {
      this.out(`c4pc: hv: vm${id} ${v.name} restarts\n`);
      v.state = S.HALT;
      this.start(id);
      return;
    }
    v.state = S.HALT;
    this.out(`c4pc: hv: vm${id} ${v.name} halted, status ${status}\n`);
  }

  setAttached(id) {
    Atomics.store(this.hdr, H_ATTACHED, id);
    this.host.post({ op: 'attach', id });
  }

  // memory given to the machines running (MB), VM 0's included
  memInUse() {
    let mb = this.opts.vm0Mb || 0;
    for (let id = 1; id < HV_MAX; id++) {
      const v = this.vms[id];
      if (v.state === S.RUN || v.state === S.PAUSE) mb += v.mb;
    }
    return mb;
  }

  start(id) {
    const v = this.vms[id];
    if (v.state !== S.MADE && v.state !== S.HALT) return -1;
    const cap = this.opts.memMb || 3072;
    if (this.memInUse() + v.mb > cap) {
      this.out(`c4pc: hv: no room for vm${id}'s memory (${v.mb} MB: the machines have ${this.memInUse()} of the ${cap} MB this page gives them)\n`);
      return -2;
    }
    const s = this.slots[id];
    s.w.fill(0); s.f.fill(0);
    v.runId = (v.runId | 0) + 1;
    Atomics.store(s.w, W.RUNID, v.runId);
    setName(s, v.name);
    this.conRead[id] = 0; this.line[id] = '';
    // its arguments: the image's name, then the words of ARGS (hv.c start)
    const args = v.bootdisk ? bootArgs(v.args, v.bootroot) : v.args;
    if (v.bootdisk) this.out(`c4pc: hv: vm${id} ${v.name} starts from its disk: ${args}\n`);
    const argv = ['c4ix.c4r', ...args.split(' ').filter(Boolean)].slice(0, 23);
    const mmu = v.mmu === 1 || (!v.mmu && this.opts.mmu);
    this.host.post({
      op: 'start', id, runId: v.runId, name: v.name, mb: v.mb, cpus: v.cpus, mmu, argv,
      image: v.img || null, tar: v.bootdisk ? null : v.tar || null, ksys: v.ksys || '', bsys: v.bsys || '',
      disk: v.disk || null, swap: v.swap || null, cd: v.cd || null,
      // its images' channel to the PC disk (pcdisk.js), its id's
      diskSab: this.disk ? this.disk.sab : null, diskSectors: this.disk ? this.disk.sectors : 0,
      spSab: v.disk && v.sp ? v.sp.w.buffer : null,
      // its card: on the machines' switch, or bridged onto the relay (hvnet.js)
      net: this.net ? this.net.cardFor(id, v.name) : null,
      mhz: this.opts.mhz || 200, sab: this.sab,
    });
    v.state = S.RUN;
    v.startedAt = Date.now();
    this.out(`c4pc: hv: vm${id} ${v.name} started, ${v.mb} MB${v.cpus > 1 ? `, ${v.cpus} CPUs on threads of their own` : ''}\n`);
    return 0;
  }

  // a window's arguments and answer, a set for each CPU (hv.c's wins): a
  // command of Machines' on one CPU never mixes with vm's on another
  win() {
    const m = this.machine;
    const k = m && m.bus && m.bus.asker !== undefined ? m.bus.asker | 0 :
      m && m.dev && m.dev.machine ? m.dev.machine.cpuId | 0 : 0;
    let w = this.wins.get(k);
    if (!w) this.wins.set(k, w = new Int32Array(5));
    return w;
  }
  read32(a) {
    const w = this.win();
    switch (a) {
      case R_ID: return 0;
      case R_A0: return w[0]; case R_A1: return w[1]; case R_A2: return w[2]; case R_A3: return w[3];
      case R_RES: return w[4];
      case R_COUNT: return HV_MAX;
    }
    return 0;
  }
  write32(a, val) {
    const w = this.win();
    switch (a) {
      case R_A0: w[0] = val; return; case R_A1: w[1] = val; return;
      case R_A2: w[2] = val; return; case R_A3: w[3] = val; return;
      // CMD given a call record's address (0x80000000 | ADDR >> 2: c4pc's
      // hv.c hv_record, c4ix/include/hvcall.h): six of VM 0's words
      // { command, A0-A3, answer }, the command run with them and its answer
      // put in the record -- one store, so no task's call comes between a
      // task's arguments and its command. The window's own are not touched
      case R_CMD:
        if (val < 0) { this.record(((val & 0x7fffffff) * 4) >>> 0); return; }
        { const r = this.command(val, w); if (!QUIET(val)) w[4] = r; return; }
    }
  }
  record(at) {
    const b = this.rdBytes(at, 24);
    if (!b) return;
    const r = new Int32Array(b.buffer.slice(b.byteOffset, b.byteOffset + 24));
    if (r[0] < 0) return;
    const ans = this.command(r[0], [r[1], r[2], r[3], r[4]]);
    this.wrBytes(at + 20, new Uint8Array(new Int32Array([ans | 0]).buffer));
  }

  // VM 0's memory, as the task that asked sees it (arena.js dma*)
  get arena() { return this.machine.arena; }
  rdStr(addr, max) { return this.arena.dmaCstring(addr >>> 0, max); }
  rdBytes(addr, len) {
    const b = this.arena.dmaRead(addr >>> 0, len);
    return b.length === len ? b : null;
  }
  wrBytes(addr, bytes) { return this.arena.dmaWrite(addr >>> 0, bytes); }
  wrText(addr, s, max) {
    let b = enc.encode(s);
    if (b.length + 1 > max) b = b.subarray(0, Math.max(0, max - 1));
    const z = new Uint8Array(b.length + 1); z.set(b);
    this.wrBytes(addr, z);
    return b.length;
  }

  guestOk(id, ...states) { return id > 0 && id < HV_MAX && states.includes(this.vms[id].state); }

  command(c, w) {
    const a = [w[0], w[1], w[2], w[3]];
    this.pump();
    if (c === C.DETACH) { this.setAttached(0); return 0; }
    if (c === C.ATTACHED) return Atomics.load(this.hdr, H_ATTACHED);
    if (c === C.MYNAME) return a[1] > 7 ? this.wrText(a[0], 'control', a[1]) : -1;
    if (c === C.SETHOST) return 0;              // VM 0's card holds no lease of its own here
    const p = this.pend;
    switch (c) {
      case C.NAME: p.name = this.rdStr(a[0], 31); return 0;
      // vm rename: guest A0 called the string at A1 -- its MYNAME (its
      // slot's), the switch's name for it, its lease's. 0; -1, -2 taken
      case C.RENAME: {
        const id = a[0], name = this.rdStr(a[1], 31);
        if (!(id > 0 && id < HV_MAX) || this.vms[id].state === S.FREE || !name || name === 'control') return -1;
        if (this.vms.some((v, k) => k && k !== id && v.state !== S.FREE && v.name === name)) return -2;
        const v = this.vms[id];
        this.out(`c4pc: hv: vm${id} ${v.name} is now ${name}\n`);
        v.name = name;
        setName(this.slots[id], name);
        if (this.net) this.net.rename(id, name);
        return 0;
      }
      // A0 MB of memory; A1 its MMU: 1 one, 2 none, 0 as the host's; A2 CPUs
      case C.MB:
        p.mb = a[0] < 4 ? 4 : a[0] > 1024 ? 1024 : a[0]; p.mmu = a[1] === 1 || a[1] === 2 ? a[1] : 0;
        p.cpus = a[2] < 1 ? 1 : a[2] > 8 ? 8 : a[2]; return 0;
      case C.ARGS: p.args = this.rdStr(a[0], 255); return 0;
      // the host's systems (the page's images and disks): A0 the kernel's
      // system, A1 the boot archive's (0: none, a machine that boots from
      // its own disk). NEW then needs no kernel of VM 0's
      case C.HOSTSYS: {
        const k = a[0] ? this.rdStr(a[0], 31) : '', b = a[1] ? this.rdStr(a[1], 31) : '';
        const sys = this.host.systems || {};
        if ((!k && !b) || (k && !(sys[k] && sys[k].image)) || (b && !(sys[b] && sys[b].disk))) return -1;
        p.ksys = k; p.bsys = b;
        return 0;
      }
      case C.NEW: {
        let id = 1;
        while (id < HV_MAX && this.vms[id].state !== S.FREE) id++;
        if (id === HV_MAX) return -1;
        let img = null, tar = null;
        if (!p.ksys && !(img = a[1] > 0 ? this.rdBytes(a[0], a[1]) : null)) return -2;
        if (!p.bsys && a[3] && !(tar = this.rdBytes(a[2], a[3]))) return -2;
        const v = this.vms[id] = {
          state: S.MADE, name: p.name || 'guest', args: p.args, mb: p.mb, mmu: p.mmu, cpus: p.cpus,
          img, tar, ksys: p.ksys, bsys: p.bsys, runId: this.vms[id].runId | 0,
        };
        this.pend = { name: '', args: '', mb: 64, mmu: 0, cpus: 1, ksys: '', bsys: '' };
        this.out(`c4pc: hv: vm${id} ${v.name} made${v.ksys ? ` (the host's ${v.ksys}${v.bsys ? `, on ${v.bsys}'s disk` : ''})` : ''}\n`);
        return id;
      }
      case C.START: return a[0] > 0 && a[0] < HV_MAX ? this.start(a[0]) : -1;
      case C.TASKS: return this.tasks(a[0], a[1], a[2]);
      // bytes typed at a running guest's console (vm send)
      case C.SEND: {
        if (!this.guestOk(a[0], S.RUN) || a[2] < 0 || a[2] > 4096) return -1;
        const b = this.rdBytes(a[1], a[2]);
        if (!b) return -1;
        this.host.post({ op: 'send', id: a[0], bytes: b.slice() });
        return a[2];
      }
      case C.STOP: {
        if (!this.guestOk(a[0], S.RUN, S.PAUSE)) return -1;
        if (this.vms[a[0]].state === S.PAUSE) this.resume(a[0]);
        // waiting for a full VM 0 disk: that write refused, so it can stop
        { const sp = this.vms[a[0]].sp;
          if (sp && sp.full) { sp.full = false; sp.asked.clear(); Atomics.store(sp.w, SP.ST, SPS.NO); Atomics.notify(sp.w, SP.ST); } }
        // SIGTERM, as the power button: C4IX shuts down; or at once (A1)
        this.host.post({ op: 'stop', id: a[0], now: !!a[1] });
        return 0;
      }
      case C.ATTACH: {
        const id = a[0];
        if (id && !this.guestOk(id, S.RUN)) return -1;
        this.setAttached(id);
        if (id) this.out(`c4pc: hv: vm${id} ${this.vms[id].name} on the screen (Ctrl+Alt+Home: back to VM 0)\n`);
        return 0;
      }
      // no processors to move a guest between here: each has threads of its own
      case C.PLACE:
        if (a[0] === 0) { this.placeAuto = a[1] !== 0; return 0; }
        return this.guestOk(a[0], S.RUN, S.PAUSE) ? 0 : -1;
      case C.STATE: return a[0] >= 0 && a[0] < HV_MAX ? (a[0] ? this.vms[a[0]].state : S.RUN) : -1;
      case C.INFO: return this.info(a[0], a[1], a[2]);
      case C.THUMB: return this.thumb(a[0], a[1], a[2], a[3]);
      // Machines' view (hv.c's): keys and the mouse to a running guest
      // (the page's hub gives them to its display, or its terminal), its
      // frame count and size, and vm view's ask
      case C.INPUT:
        if (!this.guestOk(a[0], S.RUN)) return -1;
        this.host.post({ op: 'input', id: a[0], kind: a[1], a: a[2], b: a[3] });
        return 0;
      case C.VIEW: return this.view(a[0], a[1]);
      // a guest's BOOTDEV ask, for vm.cfg: "NAME disk|archive" at A0 (A1
      // bytes at most); A2 1 leaves it asked (hv.c)
      case C.BOOTDEV: {
        const q = (this.bootQ || [])[0];
        if (!q) return 0;
        const t = `${q.name} ${q.dev === 1 ? `disk ${q.root}` : 'archive'}`;
        if (a[1] <= t.length) return -1;
        if (!a[2]) this.bootQ.shift();
        return this.wrText(a[0], t, a[1]);
      }
      case C.VIEWREQ: {
        if (a[1]) { this.viewReq = this.rdStr(a[0], 31); return 0; }
        const r = this.viewReq || '';
        if (!r) return 0;
        if (a[2] <= r.length) return -1;
        this.viewReq = '';
        return this.wrText(a[0], r, a[2]);
      }
      // the log: A2 0 c4pc's own, 1 VM 0's console, ID + 1 guest ID's
      case C.LOG: {
        if (a[1] < 2 || a[2] < 0 || a[2] > HV_MAX) return -1;
        const max = Math.min(a[1] - 1, 32768);
        let b;
        if (a[2] <= 1) { const r = this.log[a[2] ? 'vm0' : 'pc']; b = Uint8Array.from(r.slice(Math.max(0, r.length - max))); }
        else b = this.conTail(a[2] - 1, max);
        const z = new Uint8Array(b.length + 1); z.set(b);
        this.wrBytes(a[0], z);
        return b.length;
      }
      case C.PAUSE: {
        if (!this.guestOk(a[0], S.RUN)) return -1;
        const v = this.vms[a[0]];
        v.state = S.PAUSE;
        this.host.post({ op: 'pause', id: a[0] });
        if (Atomics.load(this.hdr, H_ATTACHED) === a[0]) this.setAttached(0);
        this.out(`c4pc: hv: vm${a[0]} ${v.name} paused\n`);
        return 0;
      }
      case C.RESUME: {
        // a guest waiting for a full VM 0 disk (its sparse disk's pieces):
        // asked again (hv.c sp_again)
        const sp = a[0] > 0 && a[0] < HV_MAX ? this.vms[a[0]].sp : null;
        const full = sp && sp.full && this.guestOk(a[0], S.RUN, S.PAUSE);
        if (full) { this.spCall(C.SPRESET, [a[0], 0, 0, 0]); this.out(`c4pc: hv: vm${a[0]} ${this.vms[a[0]].name}: its disk's pieces asked for again\n`); }
        if (!this.guestOk(a[0], S.PAUSE)) return full ? 0 : -1;
        this.resume(a[0]);
        return 0;
      }
      case C.HOST: {
        if (a[1] < 2) return -1;
        return this.wrText(a[0], this.hostText(), Math.min(a[1], 4096));
      }
      case C.DELETE: {
        if (!this.guestOk(a[0], S.MADE, S.HALT)) return -1;
        this.host.post({ op: 'kill', id: a[0] });
        { const s = this.slots[a[0]]; Atomics.store(s.w, W.THSEQ, 0); Atomics.store(s.w, W.THW, 0); }   // its kept screen gone
        this.vms[a[0]] = { state: S.FREE, runId: this.vms[a[0]].runId | 0 };
        if (this.net && this.net.forget) this.net.forget(a[0]);   // a new machine with its id starts on nat
        return 0;
      }
      case C.DISK: case C.CDROM: case C.SWAP: case C.BOOTMAP:
        return this.extents(c, a);
      case C.SPARSE: case C.ALLOC_ASK: case C.ALLOC_DONE: case C.SPHELD: case C.SPRESET: case C.SPGEN:
        return this.spCall(c, a);
      // the switch's (hvnet.js): vm forward, vm net, vm network
      case C.FORWARD: case C.NETMODE: case C.NETDEF: case C.NETDEL: case C.NETINFO:
        return this.net ? this.net.command(c, a, this) : -1;
    }
    return -1;
  }

  // A guest's disk, swap or CD, or its boot archive, as extents of a file
  // of VM 0's on the PC disk (pcdisk.js: VM 0's hd0, disk 0): A0 the
  // machine, A1 the table (4 words an extent: its first sector in the
  // image, the disk, the first sector there, how many), A2 how many, A3
  // the image's sectors (BOOTMAP: its bytes). An image is CAP_MB at most:
  // the browser's storage is the PC's disk here
  extents(c, a) {
    const id = a[0];
    if (!this.guestOk(id, S.MADE, S.HALT)) return -1;
    const v = this.vms[id];
    if (c === C.CDROM) {
      if (!a[2]) return -2;                     // no CD drive of the PC's to share
      v.cd = null;
      this.out(`c4pc: hv: vm${id}: no CD images in the browser yet\n`);
      return -1;
    }
    // a disk may have no extents yet: a sparse image none of whose blocks
    // are made (hv.c xmap_new)
    if (!this.disk || a[2] < 0 || a[2] > (1 << 20) || (a[2] === 0 && (c !== C.DISK || a[3] <= 0))) return -1;
    const t = a[2] ? this.rdBytes(a[1], a[2] * 16) : new Uint8Array(0);
    if (!t) return -1;
    const table = new Int32Array(t.buffer.slice(t.byteOffset, t.byteOffset + t.length));
    for (let i = 0; i < table.length; i += 4) if (table[i + 1] !== 0) return -2;   // on VM 0's hd0, the PC disk, alone
    if (c === C.BOOTMAP) {
      if (v.tar || a[3] <= 0 || a[3] > (256 << 20)) return -2;
      let p;
      try { p = this.readImage(table, a[3]); } catch { return -3; }
      const tar = p.length > 262 && String.fromCharCode(...p.subarray(257, 262)) === 'ustar';
      this.out(`c4pc: hv: vm${id}'s boot archive read from the disk: ${a[3]} bytes in ${table.length / 4} extents${tar ? ', a tar' : ', NOT a tar: refused'}\n`);
      if (!tar) return -4;
      v.tar = p;
      return 0;
    }
    const cap = this.opts.capMb || CAP_MB;
    if (a[3] / 2048 > cap) {
      this.out(`c4pc: hv: vm${id} ${v.name}: its ${c === C.DISK ? 'disk' : 'swap'} is ${Math.round(a[3] / 2048)} MB, over the ${cap} MB a machine's image may be in the browser\n`);
      return -3;
    }
    if (c === C.DISK) {
      v.disk = { table, sectors: a[3] };
      // its sparse channel (pcdisk.js SP), for C_SPARSE: each disk given its
      // own, and a generation another disk's helper is told no by
      this.spGens = (this.spGens | 0) + 1;
      v.sp = { w: spChannel(), gen: this.spGens, asked: new Set(), done: new Map(), full: false, ext: 0 };
    } else v.swap = { table, sectors: a[3] };
    return 0;
  }

  // ---- sparse images' calls (plan-2gb A5; hv.c's sp_call, pcdisk.js SP) ----
  // A0's disk: C_SPARSE its piece's sectors (and its writes into holes
  // asked for from now), C_SPHELD the pieces it waits for, C_SPGEN its
  // generation, C_SPRESET those asked or refused for a full disk wanted
  // again, C_ALLOC_ASK the next piece to make (A1 the helper's generation),
  // C_ALLOC_DONE piece A1 made, its A3 extents at A2 (A3 < 0: not made;
  // -28, VM 0's disk is full: the guest waits until vm resume). -2: no
  // such disk, as hv.c's for VM 0 (whose -2 vm takes for "sparse here");
  // -1 with no PC disk (/vm in VM 0's memory: an image is written whole)
  spCall(c, a) {
    const id = a[0], v = id > 0 && id < HV_MAX ? this.vms[id] : null, sp = v && v.state !== S.FREE ? v.sp : null;
    if (!this.disk) return -1;
    if (!sp) return -2;
    const w = sp.w;
    if (c === C.SPARSE) { Atomics.store(w, SP.EN, 1); return SP_PIECE; }
    if (c === C.SPGEN) return sp.gen;
    const st = Atomics.load(w, SP.ST);
    const held = () => st === SPS.WANT || st === SPS.FULL ? Math.max(0, w[SP.N] - sp.done.size) : 0;
    if (c === C.SPHELD) return held();
    if (c === C.SPRESET) {
      sp.asked.clear();
      if (st === SPS.FULL) { sp.full = false; Atomics.store(w, SP.ST, SPS.WANT); Atomics.notify(w, SP.ST); }
      return held();
    }
    if (c === C.ALLOC_ASK) {
      if (a[1] && a[1] !== sp.gen) return -2;       // another disk's helper: not its image
      if (st !== SPS.WANT) return -1;
      for (let p = w[SP.MB], end = w[SP.MB] + w[SP.N]; p < end; p++)
        if (!sp.asked.has(p) && !sp.done.has(p)) { sp.asked.add(p); return p; }
      return -1;
    }
    if (c !== C.ALLOC_DONE) return -1;
    const mb = a[1], lo = mb * SP_PIECE, hi = Math.min(lo + SP_PIECE, v.disk.sectors);
    if (st !== SPS.WANT || !sp.asked.has(mb)) return -1;
    sp.asked.delete(mb);
    if (a[3] < 0) {
      if (!sp.full) {
        sp.full = true;
        Atomics.store(w, SP.ST, SPS.FULL);
        this.out(a[3] === -28 ? `vm${id} ${v.name}: paused, VM 0's disk is full (28): vm resume ${v.name} once there is room\n` :
          `vm${id} ${v.name}: paused, VM 0 could not make its disk's blocks (error ${-a[3]}): vm resume ${v.name} to try again\n`);
      }
      return 0;
    }
    const t = a[3] > 0 && a[3] <= 64 ? this.rdBytes(a[2], a[3] * 16) : null;
    const x = t ? new Int32Array(t.buffer.slice(t.byteOffset, t.byteOffset + t.length)) : null;
    // the piece whole, in order, on the PC disk
    let bad = !x, at = lo;
    for (let i = 0; x && i < x.length; i += 4) {
      if (x[i] >>> 0 !== at || x[i + 1] !== 0 || x[i + 3] <= 0) { bad = true; break; }
      at += x[i + 3];
    }
    if (bad || at !== hi) {
      this.out(`c4pc: hv: vm${id}: VM 0's blocks for a sparse piece were not the piece's: asked again\n`);
      return -1;
    }
    const add = [];
    for (let i = 0; i < x.length; i += 4) add.push([x[i] >>> 0, 0, x[i + 2] >>> 0, x[i + 3]]);
    sp.done.set(mb, add);
    if (sp.done.size < w[SP.N]) return 0;
    // every piece asked for made: into the disk's table (a start after
    // this one has them) and the guest's answer
    const p0 = w[SP.MB], plo = p0 * SP_PIECE, phi = Math.min((p0 + w[SP.N]) * SP_PIECE, v.disk.sectors);
    const all = [];
    for (let p = p0; p < p0 + w[SP.N]; p++) all.push(...sp.done.get(p));
    const old = [];
    for (let i = 0; i < v.disk.table.length; i += 4) old.push([v.disk.table[i] >>> 0, v.disk.table[i + 1], v.disk.table[i + 2] >>> 0, v.disk.table[i + 3] >>> 0]);
    old.sort((p, q) => p[0] - q[0]);
    const merged = spMerge(old, plo, phi, all);
    v.disk.table = Int32Array.from(merged.flat());
    const ne = Math.min(all.length, SP_MAXE);
    for (let i = 0; i < ne; i++) w.set(all[i], SP.E + 4 * i);
    w[SP.NE] = ne;
    sp.done.clear();
    sp.ext += all.length;
    Atomics.store(w, SP.ST, SPS.DONE);
    Atomics.notify(w, SP.ST);
    return 0;
  }

  readImage(table, len) { return readExtents(this.disk.client, table, len).slice(); }

  resume(id) {
    const v = this.vms[id];
    v.state = S.RUN;
    this.host.post({ op: 'resume', id });
    this.out(`c4pc: hv: vm${id} ${v.name} resumed\n`);
  }

  // TASKS (hv.c's): guest ID's tasks as its kernel last put them, into
  // ADDR of VM 0's memory, LEN bytes there -- the hypervisor's header (HVT1,
  // its state and word, when put, 0 none, and now), then the record, as much
  // as fits. A running guest is wanted for TK.WANT and woken. The bytes; -1
  // no such machine, LEN under the header
  tasks(id, addr, len) {
    if (!(id > 0 && id < HV_MAX) || this.vms[id].state === S.FREE || len < TK.HDR) return -1;
    const v = this.vms[id], s = this.slots[id], now = Date.now();
    if (v.state === S.RUN) {
      const was = s.f[F.TKWANT] > now;
      s.f[F.TKWANT] = now + TK.WANT;
      if (!was) this.host.post({ op: 'wake', id });
    }
    // its record, read whole between two even sequences (the guest's
    // thread may be writing it)
    let rec = new Uint8Array(0), put = 0;
    for (let k = 0; k < 4; k++) {
      const q = Atomics.load(s.w, W.TKSEQ);
      if (q & 1) continue;
      const n = Math.min(Atomics.load(s.w, W.TKLEN) >>> 0, TK_MAX);
      rec = s.tk.slice(0, n); put = n ? s.f[F.TKPUT] : 0;
      if (Atomics.load(s.w, W.TKSEQ) === q) break;
      rec = new Uint8Array(0); put = 0;
    }
    const h = new Uint8Array(TK.HDR), dv = new DataView(h.buffer);
    h.set([72, 86, 84, 49]);   // HVT1
    dv.setUint32(4, TK.HDR, true); dv.setUint32(8, v.state, true); dv.setUint32(12, 32, true);
    dv.setBigUint64(16, BigInt(Math.floor(put)), true); dv.setBigUint64(24, BigInt(now), true);
    const out = new Uint8Array(TK.HDR + rec.length);
    out.set(h); out.set(rec, TK.HDR);
    const n = Math.min(out.length, len);
    return this.wrBytes(addr, out.subarray(0, n)) === n ? n : -1;
  }

  // guest ID's console, its last MAX bytes
  conTail(id, max) {
    const s = this.slots[id];
    const head = Atomics.load(s.w, W.CONHEAD) >>> 0;
    const n = Math.min(head, CONLEN, max);
    const b = new Uint8Array(n);
    for (let k = 0; k < n; k++) b[k] = s.con[(head - n + k) % CONLEN];
    return b;
  }

  // hv.c's info(): "key value" lines, the same keys Machines and vm read
  info(id, addr, len) {
    if (id < 0 || id >= HV_MAX) return -1;
    const v = this.vms[id];
    const L = [];
    const m0 = this.machine;
    L.push(`id ${id}`, `name ${id ? v.name : 'control'}`, `state ${id ? STATE_NAME[v.state] : 'running'}`);
    L.push(`mb ${id ? v.mb : this.opts.vm0Mb || (m0 ? m0.arena.size >> 20 : 0)}`);
    const live = id && (v.state === S.RUN || v.state === S.PAUSE);
    const s = this.slots[id];
    if (id && v.state !== S.FREE && v.state !== S.MADE) L.push(`cycles ${Math.round(s.f[F.CYCLES])}`);
    if (live) {
      // its CPUs are threads of their own: each its own "processor"
      L.push(`processor ${id + 1}`);
      for (let k = 0; k < v.cpus && k < 8; k++) L.push(`cpuproc${k} ${id + 1}`);
    }
    if (id) {
      if (live) { const n = Math.max(1, s.w[W.NCPU]); for (let k = 0; k < n && k < 8; k++) L.push(`cpu${k} ${Math.round(s.f[F.CYC + k])}`); }
    } else if (m0) {
      const smp = m0.smp && m0.smp.cpuCycles ? m0.smp : null;
      if (smp) { this.vm0cyc = this.vm0cyc || []; for (let k = 0; k < smp.n && k < 16; k++) L.push(`cpu${k} ${this.cyc32(k, smp.cpuCycles(k))}`); }
      else L.push(`cpu0 ${m0.cycle - m0.skipped}`);
    }
    if (id && v.state === S.HALT) L.push(`status ${v.status >>> 0}`);
    if (id) L.push(`mmu ${v.mmu === 1 || (!v.mmu && this.opts.mmu) ? 'yes' : 'no'}`, `cpus ${v.cpus > 0 ? v.cpus : 1}`);
    else L.push(`cpus ${m0 && m0.smp ? m0.smp.n : 1}`, 'sliceswaited 0', `placement ${this.placeAuto ? 'auto' : 'off'}`);
    if (id && v.state === S.RUN) L.push(`screen ${s.w[W.SCREEN] === SCREEN.DISPLAY ? 'display' : 'text'}`);
    if (live && s.w[W.HASNET]) {
      L.push(`net ${[0, 1, 2, 3, 4].map(k => Math.round(s.f[F.NET + k])).join(' ')}`);
      const ip = s.w[W.NETIP] >>> 0;
      L.push(`netip ${ip >>> 24}.${ip >>> 16 & 255}.${ip >>> 8 & 255}.${ip & 255}`);
    } else if (!id && m0 && m0.bus && m0.bus.net) {
      const c = m0.bus.net.counts(), ip = m0.bus.net.ip >>> 0;
      L.push(`net ${c.join(' ')}`, `netip ${ip >>> 24}.${ip >>> 16 & 255}.${ip >>> 8 & 255}.${ip & 255}`);
    }
    if (live) {
      L.push(`heap ${Math.round(s.f[F.HEAP])}`, `heapused ${Math.round(s.f[F.HUSED])}`,
        `swapslots ${Math.round(s.f[F.SSLOTS])}`, `swapused ${Math.round(s.f[F.SUSED])}`);
      const nb = s.w[W.NBLK];
      for (let k = 0; k < nb && k < 4; k++)
        L.push(`blk${k} ${Math.round(s.f[F.BLK + 3 * k])} ${Math.round(s.f[F.BLK + 3 * k + 1])} ${Math.round(s.f[F.BLK + 3 * k + 2])} ${k === nb - 1 && v.swap ? 'swap' : `hd${k}`}`);
      const n = Math.max(1, s.w[W.NCPU]);
      for (let k = 0; k < n && k < 8; k++) L.push(`idle${k} ${Math.round(s.f[F.IDLE + k])}`);
    } else if (!id && m0) {
      L.push(`heap ${Math.round((m0.heap.end - m0.heap.base) / 1024)}`, `heapused ${Math.round(m0.heap.used / 1024)}`);
      if (this.vm0Stats) for (const l of this.vm0Stats()) L.push(l);
    }
    if (this.net && this.net.portInfo) { const t = this.net.portInfo(id); if (t) L.push(t); }
    L.push(`attached ${Atomics.load(this.hdr, H_ATTACHED) === id ? 'yes' : 'no'}`);
    let text = L.join('\n') + '\n';
    if (!id && this.net && this.net.routerInfo) text += this.net.routerInfo();
    if (text.length + 1 > len) text = text.slice(0, Math.max(0, len - 1));
    if (len < 1) return -1;
    return this.wrText(addr, text, len);
  }
  // machine ID's card, for NETINFO's port lines (hvnet.js infoAll): up
  // (running), its counts (rx, tx, rx bytes, tx bytes, drops) and address
  portStat(id) {
    if (!id) {
      const n = (this.machine && this.machine.bus && this.machine.bus.net) || this.vm0Card;
      return n ? { up: true, c: n.counts(), ip: n.ip >>> 0 } : { up: true, c: [0, 0, 0, 0, 0], ip: 0 };
    }
    const v = this.vms[id], s = this.slots[id];
    const live = v && (v.state === S.RUN || v.state === S.PAUSE);
    if (!live || !s.w[W.HASNET]) return { up: !!live, c: [0, 0, 0, 0, 0], ip: 0 };
    return { up: true, c: [0, 1, 2, 3, 4].map(k => s.f[F.NET + k]), ip: s.w[W.NETIP] >>> 0 };
  }
  // VM 0's CPU K's count, its low 32 bits (par.js, smp.js), carried on
  cyc32(k, c) {
    const last = this.vm0cyc[k] || { c: 0, t: 0 };
    let d = (c - last.c) | 0;
    if (d < 0) d = c >>> 0;
    this.vm0cyc[k] = { c, t: last.t + d };
    return last.t + d;
  }

  // what the host is: hv.c's HOST lines (pc.c pc_host_info), the host's own
  hostText() {
    const up = Date.now() - this.t0;
    const lines = this.host.hostInfo ? this.host.hostInfo() : [];
    // the PC disk: its size, what the browser keeps of it, and the cap on
    // an image (vm create and Machines ask first)
    const c = this.disk && this.disk.client;
    if (c) {
      const u = c.usage();
      lines.push(`disk ${Math.round(c.sectors / 2048)} MB, the PC disk (this browser's storage)`);
      if (u) lines.push(`pcdisk ${Math.round(u.bytes)} ${c.sectors}`, `io ${Math.round(u.rd)} ${Math.round(u.wr)}`, `diskio0 ${Math.round(u.rd)} ${Math.round(u.wr)}`);
      lines.push(`diskcap ${this.opts.capMb || CAP_MB}`);
    }
    lines.push(`uptime ${up}`, `idle ${Math.round(this.vm0Idle ? this.vm0Idle() : 0)}`);
    return lines.join('\n') + '\n';
  }

  // guest ID's screen as its last thumbnail (the page's, in its slot),
  // scaled to W x H, a word a pixel at ADDR in VM 0's memory
  thumb(id, addr, w, h) {
    if (w <= 0 || h <= 0 || w > 640 || h > 480) return -1;
    // VM 0's own is in slot 0, the page's too; a guest that has halted
    // its last (the page keeps no blank one): RES 1
    const kept = id !== 0 && this.guestOk(id, S.HALT, S.MADE) && this.slots[id].w[W.THSEQ] > 0;
    if (id !== 0 && !this.guestOk(id, S.RUN, S.PAUSE) && !kept) return -1;
    const s = this.slots[id];
    // the size asked for, for the page's next one
    Atomics.store(s.w, W.REQW, w); Atomics.store(s.w, W.REQH, h);
    const tw = s.w[W.THW], th = s.w[W.THH];
    if (!tw || !th) return -1;
    const px = new Int32Array(w * h);
    for (let y = 0; y < h; y++) {
      const row = Math.floor(y * th / h) * tw;
      for (let x = 0; x < w; x++) px[y * w + x] = s.thumb[row + Math.floor(x * tw / w)];
    }
    return this.wrBytes(addr, new Uint8Array(px.buffer)) === w * h * 4 ? (kept ? 1 : 0) : -1;
  }
  // VIEW: guest ID's frame count, or -1 not running; at ADDR (if not 0)
  // its screen's width and height and 1 a text screen, 2 the kept one, 4
  // a program has its pointer, 8 paused (hv.c's). The page's hub writes
  // the counts while it is looked at (VIEWING)
  view(id, addr) {
    if (!(id > 0 && id < HV_MAX)) return -1;
    const s = this.slots[id], live = this.guestOk(id, S.RUN, S.PAUSE);
    Atomics.store(s.w, W.VIEWING, (Date.now() / 100) | 0);
    if (addr) {
      const o = new Int32Array(4);
      if (live) {
        const text = s.w[W.SCREEN] !== SCREEN.DISPLAY;
        o[0] = text ? 640 : s.w[W.GW]; o[1] = text ? 400 : s.w[W.GH];
        o[2] = (text ? 1 : 0) | (!text && s.w[W.LOCKED] ? 4 : 0) | (this.vms[id].state === S.PAUSE ? 8 : 0);
      } else if (s.w[W.THSEQ] > 0 && s.w[W.THW] > 0) { o[0] = s.w[W.THW]; o[1] = s.w[W.THH]; o[2] = 2; }
      this.wrBytes(addr, new Uint8Array(o.buffer));
    }
    return live ? s.w[W.FRAMES] & 0x7fffffff : -1;
  }

  // everything stopped (the page going away): a running guest asked to
  // shut down, as c4pc does when VM 0 ends
  stopAll() {
    this.stopping = true;
    for (let id = 1; id < HV_MAX; id++)
      if (this.vms[id].state === S.RUN || this.vms[id].state === S.PAUSE) this.host.post({ op: 'stop', id, now: false });
  }
}

// ---- a guest's side, on its own thread ----
//
// Its window: its id, DETACH (Ctrl+Alt+Home's, `detach` in C4IX), and the
// machine on the screen. It writes its slot: alive, its counters, its
// console, and halted with its status.
export class HvGuest {
  constructor(sab, id, runId, post) {
    this.sab = sab; this.id = id | 0; this.runId = runId | 0; this.post = post || (() => {});
    this.hdr = headerView(sab);
    this.s = slotViews(sab, this.id);
    this.infoBits = C4I_HVG;
    this.win = new Int32Array(5);
    this.t0 = Date.now();
    this.machine = null;
    this.ipsLast = []; this.ipsTotal = [];
    this.seenName = this.slotName();   // vm rename changes it (publish sees)
    this.host = '';                    // what it calls itself (SETHOST)
    Atomics.store(this.s.w, W.ALIVE, 1);
  }
  attach(machine) { this.machine = machine; }
  mine() { return Atomics.load(this.s.w, W.RUNID) === this.runId; }
  read32(a) {
    switch (a) {
      case R_ID: return this.id;
      case R_A0: return this.win[0]; case R_A1: return this.win[1]; case R_A2: return this.win[2]; case R_A3: return this.win[3];
      case R_RES: return this.win[4];
      case R_COUNT: return HV_MAX;
    }
    return 0;
  }
  write32(a, v) {
    switch (a) {
      case R_A0: this.win[0] = v; return; case R_A1: this.win[1] = v; return;
      case R_A2: this.win[2] = v; return; case R_A3: this.win[3] = v; return;
      // a call record's address (hv.c's hv_record): { command, A0-A3,
      // answer }, a word each -- libjs's machines are 32-bit
      case R_CMD:
        if (v < 0) { this.record(((v & 0x7fffffff) * 4) >>> 0); return; }
        { const r = this.call(v, this.win); if (!GUEST_QUIET(v)) this.win[4] = r; }
        return;
    }
  }
  record(at) {
    const m = this.machine;
    const b = m ? m.arena.dmaRead(at >>> 0, 24) : null;
    if (!b || b.length !== 24) return;
    const r = new Int32Array(b.slice().buffer);
    if (r[0] < 0) return;
    const ans = this.call(r[0], [r[1], r[2], r[3], r[4]]);
    m.arena.dmaWrite((at + 20) >>> 0, new Uint8Array(new Int32Array([ans | 0]).buffer));
  }
  // its command C with arguments A: the answer
  call(c, a) {
    if (c === C.DETACH) {
      if (Atomics.load(this.hdr, H_ATTACHED) === this.id) Atomics.store(this.hdr, H_ATTACHED, 0);
      this.post({ type: 'hv-detach', id: this.id });
      return 0;
    }
    if (c === C.MYNAME) return this.myName(a[0], a[1]);
    if (c === C.SETHOST) return this.setHost(a[0], a[1]);
    if (c === C.TASKS) return this.tasks(a[0], a[1]);
    if (c === C.BOOTDEV) {
      // its own boot device from its next start: VM 0's pump takes it
      // (A1 the root device's name in its memory, A2 its length; 0 none: hd0p1)
      const d = a[0], at = a[1], len = a[2];
      let r = 'hd0p1';
      if (d === 1 && at) {
        const b = len >= 1 && len <= 15 && this.machine ? this.machine.arena.dmaRead(at >>> 0, len) : null;
        r = b && b.length === len ? String.fromCharCode(...b) : '';
      }
      if ((d === 1 || d === 2) && rootOk(r)) {
        const b = bootRoot(this.s);
        b.fill(0); b.set(enc.encode(r));
        Atomics.store(this.s.w, W.BOOTREQ, d);
        return 0;
      }
      return -1;
    }
    return c === C.ATTACHED ? Atomics.load(this.hdr, H_ATTACHED) : -1;
  }
  // TASKS, its own (hv.c's): LEN 0 asks if VM 0 wants its tasks; else LEN
  // bytes of a task record at AT of its memory into its own slot. 1 wanted,
  // 0 not; -1 not a record, a length out of range, a put within TK.GAP
  tasks(at, len) {
    const f = this.s.f, w = this.s.w, now = Date.now();
    if (!this.mine()) return -1;
    if (!len) return tkWanted(f, now, true);
    if (len < TK.MIN || len > TK_MAX || (f[F.TKPUT] && now - f[F.TKPUT] < TK.GAP) || !this.machine) return -1;
    const b = this.machine.arena.dmaRead(at >>> 0, len);
    if (!b || b.length !== len) return -1;
    const r = b.slice(), n = tkClean(r);
    if (!n) return -1;
    Atomics.add(w, W.TKSEQ, 1);          // odd: being written
    this.s.tk.set(r.subarray(0, n));
    Atomics.store(w, W.TKLEN, n);
    f[F.TKPUT] = now;
    Atomics.add(w, W.TKSEQ, 1);
    return tkWanted(f, now, false);
  }
  // its name, as VM 0 left it in its slot
  slotName() {
    const end = this.s.name.indexOf(0);
    // a copy: TextDecoder takes no view of shared memory
    return new TextDecoder().decode(this.s.name.slice(0, end < 0 ? this.s.name.length : end));
  }
  // ... into its own memory (hv.c's MYNAME): the length, or -1
  myName(addr, max) {
    const n = new TextEncoder().encode(this.slotName());
    if (!n.length || max <= n.length || !this.machine) return -1;
    const b = new Uint8Array(n.length + 1);
    b.set(n);
    this.machine.arena.dmaWrite(addr >>> 0, b);
    return n.length;
  }
  card() { return this.machine && this.machine.bus ? this.machine.bus.net : null; }
  // what it calls itself (SETHOST): its lease asks as that
  setHost(addr, len) {
    if (len < 1 || len > 64 || !this.machine) return -1;
    const b = this.machine.arena.dmaRead(addr >>> 0, len);
    if (b.length !== len || b.some(c => c <= 32 || c >= 127)) return -1;
    this.host = String.fromCharCode(...b);
    const card = this.card();
    if (card && card.dhcp) card.dhcp.rename(this.host);
    return 0;
  }
  // vm rename, seen in its slot: its card says something changed, so C4IX
  // asks its name again; a system that never says its own has its lease
  // renamed here
  seeName() {
    const name = this.slotName(), card = this.card();
    if (name === this.seenName) return;
    this.seenName = name;
    if (!card) return;
    card.changed = true;
    if (card.onwake) card.onwake();
    if (card.dhcp && !this.host) card.dhcp.rename(name);
  }
  conByte(b) {
    if (!this.mine()) return;
    const w = this.s.w, h = Atomics.load(w, W.CONHEAD) >>> 0;
    this.s.con[h % CONLEN] = b;
    Atomics.store(w, W.CONHEAD, (h + 1) | 0);
  }
  halted(status) {
    if (!this.mine()) return;
    this.publish();
    Atomics.store(this.s.w, W.STATUS, status | 0);
    Atomics.store(this.s.w, W.HALTED, 1);
  }
  // the counters, about once a second (worker.js, hvguest.mjs); IDLEMS:
  // CPU 0's time not running, as its host counts it
  publish(idleMs = 0) {
    const m = this.machine;
    if (!m || !this.mine()) return;
    this.seeName();
    const w = this.s.w, f = this.s.f;
    const smp = m.smp && m.smp.cpuCycles ? m.smp : null, n = smp ? smp.n : 1;
    w[W.NCPU] = n;
    for (let k = 0; k < n && k < 8; k++) {
      const c = smp ? smp.cpuCycles(k) : (m.cycle - m.skipped) | 0;
      let d = (c - (this.ipsLast[k] | 0)) | 0;
      if (d < 0) d = c >>> 0;
      this.ipsLast[k] = c;
      this.ipsTotal[k] = (this.ipsTotal[k] || 0) + d;
      f[F.CYC + k] = this.ipsTotal[k];
    }
    f[F.CYCLES] = m.cycle;
    if (m.heap) { f[F.HEAP] = (m.heap.end - m.heap.base) / 1024; f[F.HUSED] = m.heap.used / 1024; }
    const dev = m.dev;
    f[F.SSLOTS] = dev.swapSlots | 0;
    f[F.SUSED] = dev.swapPages ? dev.swapPages.size | 0 : 0;
    const blk = m.bus && m.bus.blk;
    const disks = blk ? blk.disks : [];
    w[W.NBLK] = Math.min(4, disks.length);
    for (let k = 0; k < disks.length && k < 4; k++) {
      const d = disks[k];
      f[F.BLK + 3 * k] = (d.rdSectors || 0) * 512; f[F.BLK + 3 * k + 1] = (d.wrSectors || 0) * 512; f[F.BLK + 3 * k + 2] = d.sectors * 512;
    }
    const net = m.bus && m.bus.net;
    w[W.HASNET] = net ? 1 : 0;
    if (net) { const c = net.counts(); for (let k = 0; k < 5; k++) f[F.NET + k] = c[k]; w[W.NETIP] = net.ip | 0; }
    f[F.IDLE] = idleMs;
    f[F.UP] = Date.now() - this.t0;
    const g = m.gui;
    w[W.SCREEN] = g && (g.ringBase || g.flips) ? SCREEN.DISPLAY : SCREEN.TEXT;
  }
}
