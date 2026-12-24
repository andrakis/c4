// dbg-c4ix.mjs - the debugger's knowledge of C4IX (~/gate/plans/plan-
// debugger.md section 3): its tasks, which program is at a user address,
// and memory through a task's page table. All of it read from memory with
// the machine stopped, through the kernel's descriptor c4ix_dbg
// (src/c4ix/loader.c), which says where things are; C4 keeps no types.
//
// Kernel mode runs physical addresses; user mode, under the MMU, a
// task's virtual ones, at or above the user window (uoff), each region at
// its own address in every space that maps it. So an address at or above
// uoff is read through a page directory -- the task's own, or the
// kernel's map (udir), which has every user address there is -- and one
// below it is physical.

import { Program } from './dbg-client.mjs';
import { hexBytes } from './dbg-server.js';

const F = ['MAGIC', 'VERSION', 'WORD', 'CPU_SELF', 'CPU_CUR', 'CPU_INTRAP', 'CPU_ID', 'TASK_HEAD', 'T_NEXT', 'T_ID',
  'T_STATE', 'T_NAME', 'T_EXE', 'T_MMDIR', 'T_IMG_CODE', 'T_IMG_LIBS', 'T_IMG_NLIBS', 'T_PARENT', 'SHLIBS', 'SH_PATH',
  'SH_MOD', 'SH_NEXT', 'MOD_CODE', 'MOD_CODELEN', 'UOFF', 'T_VFPARENT', 'LOADED', 'GONE'];
const MAGIC = 0x47424443;
const STATES = ['', 'ready', 'running', 'zombie', 'waiting', 'blocked', 'sleeping', 'vfork'];   // TS_* (c4ix.h)

export class C4ix {
  // target: dbg-client's Target; kernel: the kernel's Program; image(path):
  // a guest path's image bytes on the host and the path they were read
  // from ({ bytes, path }), or null
  constructor(target, kernel, at, image) {
    this.t = target; this.kernel = kernel; this.at = at; this.image = image;
    this.W = target.W;
    this.progs = new Map();          // host path@base -> Program
    this.missing = new Set();        // guest paths with no image on the host (said once)
    this.cache = null;               // per stop: { tasks, shlibs }
  }
  // C4IX, when the kernel has the descriptor (c4ix_dbg), else null. Before
  // the kernel has filled it in (attached before its first instruction)
  // it is not ready: it knows no tasks yet, and looks again at each stop.
  static async detect(target, kernel, image) {
    const at = kernel.global('c4ix_dbg');
    if (at === null) return null;
    const os = new C4ix(target, kernel, at, image);
    await os.refresh();
    if (os.ready && os.d.VERSION !== 1) throw new Error(`c4ix_dbg version ${os.d.VERSION}: this debugger knows 1`);
    return os;
  }
  // after every stop: the descriptor again, where the running task is now
  async refresh() {
    this.cache = null;
    const b = await this.t.read(this.at, F.length * this.W);
    const w = i => this.W === 4 ? (b[4 * i] | b[4 * i + 1] << 8 | b[4 * i + 2] << 16 | b[4 * i + 3] << 24) : 0;
    this.d = Object.fromEntries(F.map((n, i) => [n, w(i)]));
    this.ready = this.d.MAGIC === MAGIC;
    if (!this.ready) { this.uoff = 0; return; }
    this.uoff = (await this.t.word(this.d.UOFF)) >>> 0;
    const self = await this.t.word(this.d.CPU_SELF);
    const cur = self + this.d.CPU_CUR;
    if (cur !== this.taskAt) {
      await this.t.req(`qC4.TaskAt:${(cur >>> 0).toString(16)},${this.d.T_ID.toString(16)}`);
      this.taskAt = cur;
    }
    this.cache = null;
  }

  // memory: kernel addresses physical, user ones through dir
  async word(a, dir) {
    if (!dir || (a >>> 0) < this.uoff || !this.uoff) return this.t.word(a);
    const b = await this.vread(dir, a, this.W);
    return b.includes(null) ? 0 : (b[0] | b[1] << 8 | b[2] << 16 | b[3] << 24);
  }
  async vread(dir, a, n) {
    const h = await this.t.req(`qC4.Vm:${(dir >>> 0).toString(16)},${(a >>> 0).toString(16)},${n.toString(16)}`);
    const out = [];
    for (let i = 0; i < h.length; i += 2) out.push(h.substr(i, 2) === '--' ? null : parseInt(h.substr(i, 2), 16));
    return out;
  }
  async read(a, n, dir) {
    if (dir && this.uoff && (a >>> 0) >= this.uoff) return Uint8Array.from((await this.vread(dir, a, n)).map(x => x ?? 0));
    return this.t.read(a, n);
  }
  async cstr(a, max = 128) {
    if (!a) return '';
    const b = await this.t.read(a, max);
    const e = b.indexOf(0);
    return new TextDecoder('latin1').decode(b.subarray(0, e < 0 ? max : e));
  }
  // where va is in memory, in the space at dir: -1 if nowhere
  async phys(dir, va) {
    if (!dir) return va;
    const pde = await this.t.word(dir + (va >>> 22) * 4);
    if (!(pde & 1)) return -1;
    const pte = await this.t.word((pde & -4096) + ((va >>> 12) & 1023) * 4);
    return pte & 1 ? (pte & -4096) + (va & 4095) : -1;
  }

  // ---- tasks ---------------------------------------------------------
  async task(t) {
    const d = this.d, rd = off => this.t.word(t + off);
    const nlibs = await rd(d.T_IMG_NLIBS), libsAt = await rd(d.T_IMG_LIBS);
    const libs = [];
    for (let k = 0; k < Math.min(nlibs, 16) && libsAt; k++) libs.push(await this.t.word(libsAt + 3 * k * this.W));
    return { addr: t, id: await rd(d.T_ID), state: await rd(d.T_STATE), name: await this.cstr(t + d.T_NAME, 32),
             exe: await this.cstr(await rd(d.T_EXE)), mmdir: await rd(d.T_MMDIR), code: await rd(d.T_IMG_CODE),
             parent: await rd(d.T_PARENT), vfparent: await rd(d.T_VFPARENT), libs };
  }
  async tasks() {
    if (!this.ready) return [];
    if (this.cache && this.cache.tasks) return this.cache.tasks;
    const out = [];
    for (let t = await this.t.word(this.d.TASK_HEAD), n = 0; t && n < 4096; t = await this.t.word(t + this.d.T_NEXT), n++)
      out.push(await this.task(t));
    (this.cache = this.cache || {}).tasks = out;
    return out;
  }
  async taskById(id) { return (await this.tasks()).find(x => x.id === id) || null; }
  stateName(s) { return STATES[s] || `state ${s}`; }
  async shlibs() {
    if (!this.ready) return [];
    if (this.cache && this.cache.shlibs) return this.cache.shlibs;
    const d = this.d, out = [];
    for (let s = await this.t.word(d.SHLIBS), n = 0; s && n < 64; s = await this.t.word(s + d.SH_NEXT), n++) {
      const mod = await this.t.word(s + d.SH_MOD);
      out.push({ path: await this.cstr(s + d.SH_PATH, 96), code: await this.t.word(mod + d.MOD_CODE),
                 words: await this.t.word(mod + d.MOD_CODELEN) });
    }
    (this.cache = this.cache || {}).shlibs = out;
    return out;
  }

  // ---- programs --------------------------------------------------------
  // Before a program is looked up by its guest path: a host whose images
  // come slowly makes sure it has it (prefetch, which may be async: the
  // page fetches them, web/debug.js). The CLI's are on disk, and it sets none.
  async need(guestPath) { if (this.prefetch && guestPath) await this.prefetch(guestPath); }
  program(guestPath, base) {
    const im = this.image(guestPath);
    if (!im) { this.missing.add(guestPath); return null; }
    const key = `${im.path}@${base}`;
    if (!this.progs.has(key)) {
      const p = new Program(im.bytes, base, 0, im.path);
      p.guest = guestPath;
      this.progs.set(key, p);
    }
    return this.progs.get(key);
  }
  // the program at user address pc of task id (its own image, or one of
  // its shared libraries), or null
  async programAt(pc, taskId, dir) {
    const t = await this.taskById(taskId);
    if (t && t.exe && t.code) {
      await this.need(t.exe);
      const p = this.program(t.exe, t.code);
      if (p && p.contains(pc)) return p;
    }
    // a shared library: one copy, mapped at one user address in every
    // space; the physical code tells which, and where it starts
    const pa = await this.phys(dir, pc >>> 0);
    if (pa < 0) return null;
    for (const s of await this.shlibs()) {
      if (pa >= s.code && pa < s.code + s.words * this.W) {
        await this.need(s.path);
        const p = this.program(s.path, (pc - (pa - s.code)) | 0);
        if (p) return p;
      }
    }
    return null;
  }
  // every program a task has now, with its base, its shared libraries
  // too: for break FUNC or FILE:LINE. A library's user address is where a
  // task that has it maps it (its img_libs), which is the same in all
  async programs() {
    const out = [];
    const seen = new Set();
    const add = (p, t) => { if (p && !seen.has(p)) { seen.add(p); out.push({ prog: p, task: t }); } };
    const libs = await this.shlibs();
    for (const t of await this.tasks()) {
      if (!t.exe || !t.code) continue;
      await this.need(t.exe);
      add(this.program(t.exe, t.code), t);
      const dir = t.vfparent ? 0 : t.mmdir;
      for (const uva of t.libs) {
        if (!uva || !dir) continue;
        const pa = await this.phys(dir, uva >>> 0);
        const s = libs.find(x => x.code === pa);
        if (s) { await this.need(s.path); add(this.program(s.path, uva), t); }
      }
    }
    return out;
  }
}

// The host's copy of a guest path's image: under sysroot as it is, or by
// C4IX's disk manifest (c4ix-NAME.c4r is /bin/NAME, c4ix-NAME.c4s
// /lib/NAME.c4s), or by its name alone
export function sysrootImages(sysroot, { existsSync, readFileSync, join, basename }) {
  return guest => {
    const name = basename(guest);
    for (const p of [join(sysroot, guest), join(sysroot, `c4ix-${name}.c4r`), join(sysroot, `c4ix-${name}`), join(sysroot, name), join(sysroot, `${name}.c4r`)]) {
      try { if (existsSync(p)) return { bytes: new Uint8Array(readFileSync(p)), path: p }; } catch { /* next */ }
    }
    return null;
  };
}
