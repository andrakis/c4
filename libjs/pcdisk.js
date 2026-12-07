// pcdisk.js - the hypervisor's PC disk (docs/c4pc-hypervisor.md, "In the
// browser"): VM 0's hd0, where /vm lives in ext2 as on an installed C4PC
// disc, and every guest's disk and swap images, read and written where
// they lie in it (hv.c's xmap: C_DISK, C_SWAP, C_BOOTMAP).
//
// THE STORE is sparse: the disk (2 GB by default) in chunks of 64 KB, a
// chunk kept only once something not all zeros is written to it, so mkfs
// and vm mkdisk's zeros cost the browser nothing and its storage holds
// what the machines wrote. Two files: MAP, a word a chunk (its slot in
// DAT + 1, 0 none), and DAT, the chunks. A chunk written all zeros again
// gives its slot back (vm delete zeroes an image before it goes, so the
// space comes back); at open, chunks at the end of DAT move into the
// holes and DAT is cut short. A file is { read(u8, at), write(u8, at),
// size(), truncate(n), flush() }: an OPFS FileSystemSyncAccessHandle
// (the page) or a node file (cli.js --hv-disk).
//
// THE SERVER is the one thread that has the files (OPFS lets one handle a
// file): diskworker.js on the page, a worker_thread under node. Each
// machine reaches it through a channel in one SharedArrayBuffer: a
// request (read, write, flush) and up to 256 sectors, then Atomics.wait
// for the answer -- synchronous, as blk.js's commands are.
//
// A CLIENT is a disk as blk.js wants one ({ sectors, flags, read(lba, n),
// write(lba, bytes), flush() }): the whole PC disk (VM 0's hd0), or an
// image's extents in it (XmapDisk: [first sector in the image, disk, first
// sector on the disk, how many], vm.c's extents()).

export const SECTOR = 512, CHUNK = 65536, SPC = CHUNK / SECTOR;
export const DISK_MB = 2048, CAP_MB = 512;
const MAXRUN = 256;

// ---- the store ----
export class ChunkStore {
  constructor(map, dat, sectors) {
    this.map = map; this.dat = dat;
    this.sectors = sectors;
    this.nchunks = Math.ceil(sectors / SPC);
    this.slot = new Int32Array(this.nchunks);
    const mb = this.map.size();
    if (mb) {
      const b = new Uint8Array(Math.min(mb, this.nchunks * 4));
      this.map.read(b, 0);
      this.slot.set(new Int32Array(b.buffer, 0, b.length >> 2));
    }
    this.compact();
    this.zero = new Uint8Array(CHUNK);
    this.rd = 0; this.wr = 0;              // bytes read and written, all told (HOST's io)
  }
  // DAT's slots in use, the holes between them, and the end
  compact() {
    const used = new Map();
    let top = 0;
    for (let c = 0; c < this.nchunks; c++) if (this.slot[c]) { used.set(this.slot[c] - 1, c); top = Math.max(top, this.slot[c]); }
    // the chunks at the end into the holes
    const holes = [];
    for (let s = 0; s < top; s++) if (!used.has(s)) holes.push(s);
    let end = top;
    const buf = new Uint8Array(CHUNK);
    while (holes.length && end > 0) {
      const last = end - 1;
      if (!used.has(last)) { end--; if (holes[holes.length - 1] === last) holes.pop(); continue; }
      const h = holes.shift();
      if (h >= last) break;
      const c = used.get(last);
      this.dat.read(buf, last * CHUNK);
      this.dat.write(buf, h * CHUNK);
      this.slot[c] = h + 1; this.putMap(c);
      used.delete(last); used.set(h, c);
      end--;
    }
    if (this.dat.size() > end * CHUNK) this.dat.truncate(end * CHUNK);
    this.top = end;
    this.free = [];
    for (let s = 0; s < end; s++) if (!used.has(s)) this.free.push(s);
  }
  putMap(c) { this.map.write(new Uint8Array(new Int32Array([this.slot[c]]).buffer), c * 4); }
  // bytes kept in the browser, and chunks
  usage() { return { bytes: (this.top - this.free.length) * CHUNK, chunks: this.top - this.free.length }; }

  read(lba, n, out) {
    for (let k = 0; k < n;) {
      const s = lba + k, c = Math.floor(s / SPC), off = (s % SPC) * SECTOR;
      const run = Math.min(n - k, SPC - (s % SPC)), len = run * SECTOR;
      const dst = out.subarray(k * SECTOR, k * SECTOR + len);
      if (c >= this.nchunks || !this.slot[c]) dst.fill(0);
      else this.dat.read(dst, (this.slot[c] - 1) * CHUNK + off);
      k += run;
    }
    this.rd += n * SECTOR;
  }
  // false: the browser's storage refused it (its quota)
  write(lba, n, src) {
    for (let k = 0; k < n;) {
      const s = lba + k, c = Math.floor(s / SPC), off = (s % SPC) * SECTOR;
      const run = Math.min(n - k, SPC - (s % SPC)), len = run * SECTOR;
      const b = src.subarray(k * SECTOR, k * SECTOR + len);
      if (c < this.nchunks) {
        const zero = allZero(b);
        if (!this.slot[c]) {
          if (!zero) {
            const sl = this.free.length ? this.free.shift() : this.top++;
            const whole = new Uint8Array(CHUNK);
            whole.set(b, off);
            try { this.dat.write(whole, sl * CHUNK); }
            catch { if (sl === this.top - 1) this.top--; else this.free.unshift(sl); return false; }
            this.slot[c] = sl + 1; this.putMap(c);
          }
        } else {
          const at = (this.slot[c] - 1) * CHUNK;
          try { this.dat.write(b, at + off); } catch { return false; }
          // the whole chunk zeros now: its slot given back
          if (zero && (len === CHUNK || this.chunkZero(at))) {
            this.free.push(this.slot[c] - 1);
            this.slot[c] = 0; this.putMap(c);
          }
        }
      }
      k += run;
    }
    this.wr += n * SECTOR;
    return true;
  }
  chunkZero(at) {
    const b = new Uint8Array(CHUNK);
    this.dat.read(b, at);
    return allZero(b);
  }
  flush() { this.map.flush(); this.dat.flush(); }
}
function allZero(b) {
  const w = b.byteOffset % 4 === 0 && b.length % 4 === 0 ? new Int32Array(b.buffer, b.byteOffset, b.length >> 2) : b;
  for (let i = 0; i < w.length; i++) if (w[i]) return false;
  return true;
}

// ---- the channels ----
// header: DOOR (bumped with every request), then CHANS channels, each
// STATE (0 idle, 1 asked, 2 done), OP (1 read, 2 write, 3 flush, 4 usage),
// LBA, N, RESULT, then MAXRUN sectors of data
export const CHANS = 16;
const H = 16, CW = 8, OP = { READ: 1, WRITE: 2, FLUSH: 3, USAGE: 4 };
const chanBase = k => H * 4 + k * (CW * 4 + MAXRUN * SECTOR);
export const DISK_SAB_BYTES = chanBase(CHANS);
export const makeDiskSab = () => new SharedArrayBuffer(DISK_SAB_BYTES);

function chanViews(sab, k) {
  const at = chanBase(k);
  return { w: new Int32Array(sab, at, CW), data: new Uint8Array(sab, at + CW * 4, MAXRUN * SECTOR) };
}

// the server's loop: forever, on its own thread (diskworker.js, or
// cli.js's worker_thread); answers each channel's request. FULL(usage):
// told when the storage refuses a write (the browser's quota)
export function serve(sab, store, full = null) {
  let toldFull = 0;
  const door = new Int32Array(sab, 0, H);
  const chans = [];
  for (let k = 0; k < CHANS; k++) chans.push(chanViews(sab, k));
  for (;;) {
    const seen = Atomics.load(door, 0);
    let any = false;
    for (const c of chans) {
      if (Atomics.load(c.w, 0) !== 1) continue;
      any = true;
      const op = c.w[1], lba = c.w[2] >>> 0, n = c.w[3];
      let r = -1;
      try {
        if (op === OP.READ && n > 0 && n <= MAXRUN && lba + n <= store.sectors) { store.read(lba, n, c.data); r = 0; }
        else if (op === OP.WRITE && n > 0 && n <= MAXRUN && lba + n <= store.sectors) r = store.write(lba, n, c.data.subarray(0, n * SECTOR)) ? 0 : -2;
        else if (op === OP.FLUSH) { store.flush(); r = 0; }
        else if (op === OP.USAGE) {
          const u = store.usage();
          new Float64Array(c.data.buffer, c.data.byteOffset, 4).set([u.bytes, store.rd, store.wr, store.sectors]);
          r = 0;
        }
      } catch { r = -1; }
      if (r === -2 && full && Date.now() - toldFull > 10000) { toldFull = Date.now(); full(store.usage()); }
      c.w[4] = r;
      Atomics.store(c.w, 0, 2);
      Atomics.notify(c.w, 0);
    }
    if (!any) Atomics.wait(door, 0, seen, 1000);
  }
}

// a machine's end of channel K: the whole disk, SECTORS of it
export class DiskClient {
  constructor(sab, k, sectors) {
    this.sab = sab; this.k = k | 0;
    this.door = new Int32Array(sab, 0, H);
    const c = chanViews(sab, this.k);
    this.w = c.w; this.data = c.data;
    this.sectors = sectors; this.flags = 0;
    this.rdSectors = 0; this.wrSectors = 0;
    this.failed = 0;                    // writes the browser's storage refused
  }
  ask(op, lba, n) {
    const w = this.w;
    w[1] = op; w[2] = lba | 0; w[3] = n;
    Atomics.store(w, 0, 1);
    Atomics.add(this.door, 0, 1);
    Atomics.notify(this.door, 0);
    while (Atomics.wait(w, 0, 1, 5000) === 'timed-out') { /* the server is busy with another's */ }
    const r = w[4];
    Atomics.store(w, 0, 0);
    return r;
  }
  read(lba, n) {
    const out = new Uint8Array(n * SECTOR);
    for (let k = 0; k < n; k += MAXRUN) {
      const m = Math.min(MAXRUN, n - k);
      if (this.ask(OP.READ, lba + k, m) < 0) throw new Error('pcdisk: read failed');
      out.set(this.data.subarray(0, m * SECTOR), k * SECTOR);
    }
    this.rdSectors += n;
    return out;
  }
  write(lba, bytes) {
    const n = bytes.length / SECTOR;
    for (let k = 0; k < n; k += MAXRUN) {
      const m = Math.min(MAXRUN, n - k);
      this.data.set(bytes.subarray(k * SECTOR, (k + m) * SECTOR));
      const r = this.ask(OP.WRITE, lba + k, m);
      if (r < 0) { this.failed++; throw new Error(r === -2 ? 'pcdisk: the browser\'s storage is full' : 'pcdisk: write failed'); }
    }
    this.wrSectors += n;
  }
  flush() { this.ask(OP.FLUSH, 0, 0); }
  // { bytes kept, bytes read and written, sectors }
  usage() {
    if (this.ask(OP.USAGE, 0, 0) < 0) return null;
    const f = new Float64Array(this.data.buffer, this.data.byteOffset, 4);
    return { bytes: f[0], rd: f[1], wr: f[2], sectors: f[3] };
  }
}

// an image's extents in the PC disk, as a disk of its own (hv.c xmap):
// TABLE an Int32Array of [image sector, disk, disk sector, count] fours
export class XmapDisk {
  constructor(client, table, sectors) {
    this.c = client;
    this.e = [];
    for (let i = 0; i + 3 < table.length; i += 4) this.e.push([table[i] >>> 0, table[i + 2] >>> 0, table[i + 3] >>> 0]);
    this.e.sort((a, b) => a[0] - b[0]);
    this.sectors = sectors; this.flags = 0;
    this.rdSectors = 0; this.wrSectors = 0;
  }
  // [disk sector, run] for image sector S, or null where no extent has it
  find(s) {
    let lo = 0, hi = this.e.length - 1;
    while (lo <= hi) {
      const m = (lo + hi) >> 1, x = this.e[m];
      if (s < x[0]) hi = m - 1;
      else if (s >= x[0] + x[2]) lo = m + 1;
      else return [x[1] + (s - x[0]), x[0] + x[2] - s];
    }
    return null;
  }
  read(lba, n) {
    const out = new Uint8Array(n * SECTOR);
    for (let k = 0; k < n;) {
      const f = this.find(lba + k);
      if (!f) { k++; continue; }                       // a hole: zeros
      const run = Math.min(f[1], n - k);
      out.set(this.c.read(f[0], run), k * SECTOR);
      k += run;
    }
    this.rdSectors += n;
    return out;
  }
  write(lba, bytes) {
    const n = bytes.length / SECTOR;
    for (let k = 0; k < n;) {
      const f = this.find(lba + k);
      if (!f) throw new Error('pcdisk: a write past the image\'s blocks');
      const run = Math.min(f[1], n - k);
      this.c.write(f[0], bytes.subarray(k * SECTOR, (k + run) * SECTOR));
      k += run;
    }
    this.wrSectors += n;
  }
  flush() { this.c.flush(); }
}
// all of an image's extents, read (C_BOOTMAP): LEN bytes
export function readExtents(client, table, len) {
  const sectors = Math.ceil(len / SECTOR);
  const x = new XmapDisk(client, table, sectors);
  const out = new Uint8Array(sectors * SECTOR);
  for (let s = 0; s < sectors; s += MAXRUN) out.set(x.read(s, Math.min(MAXRUN, sectors - s)), s * SECTOR);
  return out.subarray(0, len);
}

// ---- the store's files ----
// OPFS: a directory of the origin's private file system, its two files'
// sync handles (a worker's alone)
export async function opfsStore(dir = 'c4pc-hv', mb = DISK_MB) {
  const root = await navigator.storage.getDirectory();
  const d = await root.getDirectoryHandle(dir, { create: true });
  // the page before this one (a reload) may hold the handles a moment
  // longer, as its worker goes: asked again for 10 s
  const handle = async fh => {
    for (let t = 0; ; t += 250) {
      try { return await fh.createSyncAccessHandle(); }
      catch (e) { if (t >= 10000) throw e; await new Promise(r => setTimeout(r, 250)); }
    }
  };
  const open = async name => {
    const h = await handle(await d.getFileHandle(name, { create: true }));
    return {
      read: (u8, at) => h.read(u8, { at }), write: (u8, at) => { const n = h.write(u8, { at }); if (n !== u8.length) throw new Error('short write'); },
      size: () => h.getSize(), truncate: n => h.truncate(n), flush: () => h.flush(), close: () => h.close(),
    };
  };
  return new ChunkStore(await open('map'), await open('dat'), mb * 2048);
}
// node: a directory with the two files
export async function nodeStore(dir, mb = DISK_MB) {
  const fs = await import('node:fs');
  fs.mkdirSync(dir, { recursive: true });
  const open = name => {
    const p = `${dir}/${name}`;
    if (!fs.existsSync(p)) fs.writeFileSync(p, '');
    const fd = fs.openSync(p, 'r+');
    return {
      read: (u8, at) => { let got = 0; while (got < u8.length) { const n = fs.readSync(fd, u8, got, u8.length - got, at + got); if (!n) { u8.fill(0, got); break; } got += n; } },
      write: (u8, at) => { fs.writeSync(fd, u8, 0, u8.length, at); },
      size: () => fs.fstatSync(fd).size, truncate: n => fs.ftruncateSync(fd, n), flush: () => fs.fsyncSync(fd), close: () => fs.closeSync(fd),
    };
  };
  return new ChunkStore(open('map'), open('dat'), mb * 2048);
}
