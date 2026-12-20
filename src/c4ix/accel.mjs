// accel.mjs -- C4IX's accelerators for c4's libjs (libjs/accel.js,
// docs/accel.md 7): libarc's CRC-32 and its inflater's literal/match loop,
// which were 85% of the instructions a boot runs, unpacking the root archive;
// and the crypto primitives SSH and TLS share (docs/c4ix-ssh.md, S5):
// SHA-256 and SHA-512 compression, ChaCha20, Poly1305, AES, GHASH, X25519
// and Ed25519's point work, constant time, in int32 arithmetic only; and for
// TLS's certificates (docs/c4ix-tls.md, H2), on public values alone, RSA's
// public operation and ECDSA's check, in BigInt.
// listed as "os/c4ix", so the machine's switch for an operating system's
// accelerators decides whether a program is given them (ACC_FIND).
// src/c4ix/include/c4ix_accel.h is the C side, with the operations' numbers
// (CX_*); src/c4ix/lib/archive.c calls them and keeps its own C for every
// other machine. Each does what that C does: the same bytes, the same state
// left behind; where its C would meet an edge (the window to flush, the input
// to read on, a bad code) it stops before that turn and the C takes it.
export default function c4ix({ reader, writer, reader32, writer32, probe, args }) {
  // CX_CRC32 (crc, buf, len): arc_crc32, the table's CRC-32, gives the CRC.
  // Reads only, so a fault part way through runs it again from the start.
  const T = new Int32Array(256);
  for (let n = 0; n < 256; n++) {
    let c = n;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1;
    T[n] = c;
  }
  function crc32(m) {
    let [crc, buf, len] = args(m, 3);
    if (len <= 0) return crc;
    probe(m, buf, len, false);
    const rd = reader(m);
    crc = ~crc;
    for (let i = 0; i < len; i++) crc = T[(crc ^ rd((buf + i) | 0)) & 255] ^ (crc >>> 8);
    return ~crc;
  }

  // RFC 1951's lengths and distances, archive.c's lbase, lext, dbase, dext
  const LBASE = [3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258];
  const LEXT = [0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0];
  const DBASE = [1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
    257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577];
  const DEXT = [0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13];
  const MAXBITS = 15, FASTMASK = 511, FASTBITS = 9, WINDOW = 32768;
  const MATCHMAX = 258, INMARGIN = 16, CHUNK = 65536;

  // CX_INFLATE (st): codes(), from the state in st -- bitbuf, bitcnt,
  // in_pos, in_len, out_pos, out_cap, in_buf, out_buf, the literal/length and
  // distance codes' fast tables, then their count and symbol arrays -- turn
  // after turn while a whole turn can neither reach out_cap nor read past
  // in_len, at most CHUNK of each a call, and writes back the state after the
  // last whole turn. 1 at the end of the block (the state past its code), 0
  // where the C is to take the next turn. Everything it may touch is probed
  // first, so nothing faults part way and a run again from the start is the
  // same run.
  function inflate(m) {
    const [st] = args(m, 1);
    const r32 = reader32(m);
    let bb = r32(st), bc = r32(st + 4), ip = r32(st + 8);
    const il = r32(st + 12);
    let op = r32(st + 16);
    const oc = r32(st + 20), ib = r32(st + 24), ob = r32(st + 28);
    const lfast = r32(st + 32), dfast = r32(st + 36);
    const lcount = r32(st + 40), lsym = r32(st + 44), dcount = r32(st + 48), dsym = r32(st + 52);
    if (op + MATCHMAX > oc || il - ip < INMARGIN) return 0;
    // at most CHUNK of output and of input a time: what it probes stays
    // small (an arc_gunzip's window is the whole file), and the C asks again
    const oend = Math.min(oc, op + CHUNK), iend = Math.min(il, ip + CHUNK);
    probe(m, st, 56, true);
    probe(m, ib + ip, iend - ip, false);
    probe(m, ob + Math.max(0, op - WINDOW), oend - Math.max(0, op - WINDOW), true);
    probe(m, lfast, 4 * (FASTMASK + 1), false); probe(m, dfast, 4 * (FASTMASK + 1), false);
    probe(m, lcount, 4 * (MAXBITS + 1), false); probe(m, dcount, 4 * (MAXBITS + 1), false);
    probe(m, lsym, 4 * 288, false); probe(m, dsym, 4 * 30, false);
    const rin = reader(m), rout = reader(m), wout = writer(m);
    const tab = reader32(m), syms = reader32(m);
    const inb = i => rin((ib + i) | 0);
    let ok = true;      // a turn met an edge: stop before it

    // decode(): the slow path, a long code a bit at a time, through bits(1)
    function bits(need) {
      while (bc < need) {
        if (ip >= il) { ok = false; return 0; }
        bb |= inb(ip++) << bc;
        bc += 8;
      }
      const v = bb & ((1 << need) - 1);
      bb >>= need; bc -= need;
      return v;
    }
    function decode(fast, count, sym) {
      while (bc < FASTBITS && ip < il) { bb |= inb(ip++) << bc; bc += 8; }
      const e = tab(fast + 4 * (bb & FASTMASK));
      if (e && (e & 15) <= bc) { const l = e & 15; bb >>= l; bc -= l; return e >> 4; }
      let code = 0, first = 0, index = 0;
      for (let l = 1; l <= MAXBITS; l++) {
        code |= bits(1);
        if (!ok) return -1;
        const n = tab(count + 4 * l);
        if (code - n < first) return syms(sym + 4 * (index + (code - first)));
        index += n; first += n; first <<= 1; code <<= 1;
      }
      return -10;
    }

    let res = 0;
    for (;;) {
      if (op + MATCHMAX > oend || iend - ip < INMARGIN) break;
      const sbb = bb, sbc = bc, sip = ip;      // the turn's start, to stop at
      // a literal/length symbol
      if (bc < 16 && ip + 2 <= il) { bb = bb | (inb(ip) << bc) | (inb(ip + 1) << (bc + 8)); ip += 2; bc += 16; }
      let e = tab(lfast + 4 * (bb & FASTMASK)), sym, l;
      if (e && (l = e & 15) <= bc) { bb >>= l; bc -= l; sym = e >> 4; }
      else sym = decode(lfast, lcount, lsym);
      if (!ok || sym < 0) { bb = sbb; bc = sbc; ip = sip; break; }
      if (sym < 256) { wout(ob + op, sym); op++; continue; }
      if (sym === 256) { res = 1; break; }
      sym -= 257;
      if (sym >= 29) { bb = sbb; bc = sbc; ip = sip; break; }
      let len = LBASE[sym];
      if ((l = LEXT[sym])) len += bits(l);
      // its distance
      if (bc < 16 && ip + 2 <= il) { bb = bb | (inb(ip) << bc) | (inb(ip + 1) << (bc + 8)); ip += 2; bc += 16; }
      e = tab(dfast + 4 * (bb & FASTMASK));
      if (e && (l = e & 15) <= bc) { bb >>= l; bc -= l; sym = e >> 4; }
      else sym = decode(dfast, dcount, dsym);
      if (!ok || sym < 0 || sym >= 30) { bb = sbb; bc = sbc; ip = sip; break; }
      let dist = DBASE[sym];
      if ((l = DEXT[sym])) dist += bits(l);
      if (!ok || dist > op) { bb = sbb; bc = sbc; ip = sip; break; }
      // a copy that does not overlap is memcpy's; one that does, byte by
      // byte forward: the same bytes either way
      let from = ob + op - dist, to = ob + op;
      op += len;
      for (; len > 0; len--) wout(to++, rout(from++));
    }
    const w32 = writer32(m);
    w32(st, bb); w32(st + 4, bc); w32(st + 8, ip); w32(st + 16, op);
    return res;
  }

  // ---- the crypto primitives, CX_SHA256 to CX_AES_CTR (2-10) ----
  // c4ix_accel.h has their arguments, src/c4pc/cxcrypt.c the same in C.
  // Each probes all it reads and writes before it writes. Constant time:
  // only int32 arithmetic (every sum truncated with | 0 or kept small, Math.imul,
  // no >>> 0 and no BigInt, whose speed follows the value), loops of fixed
  // length, swaps by mask; nothing branches on a secret or indexes a table
  // with one. Values of 32 bits are the program's words (4 bytes here).
  const rdBytes = (rd, a, d, n) => { for (let i = 0; i < n; i++) d[i] = rd((a + i) | 0); };
  const wrBytes = (wr, a, s, n) => { for (let i = 0; i < n; i++) wr((a + i) | 0, s[i]); };
  const nblocks = (n, size) => (n <= 0 ? 0 : Math.min(n, Math.floor(0x7fffffff / size)));

  // CX_SHA256 (state, buf, n): n 64-byte blocks into state (8 words)
  const K256 = new Int32Array([
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2]);
  const W = new Int32Array(64), H = new Int32Array(16), BLK = new Uint8Array(128);
  const ror = (x, n) => (x >>> n) | (x << (32 - n));
  function sha256Block(p) {
    for (let i = 0; i < 16; i++) W[i] = (p[4 * i] << 24) | (p[4 * i + 1] << 16) | (p[4 * i + 2] << 8) | p[4 * i + 3];
    for (let i = 16; i < 64; i++) {
      const x = W[i - 15], y = W[i - 2];
      const s0 = ror(x, 7) ^ ror(x, 18) ^ (x >>> 3), s1 = ror(y, 17) ^ ror(y, 19) ^ (y >>> 10);
      W[i] = (((W[i - 16] + s0) | 0) + ((W[i - 7] + s1) | 0)) | 0;
    }
    let a = H[0], b = H[1], c = H[2], d = H[3], e = H[4], f = H[5], g = H[6], h = H[7];
    for (let i = 0; i < 64; i++) {
      const t1 = (((h + (ror(e, 6) ^ ror(e, 11) ^ ror(e, 25))) | 0) + (((g ^ (e & (f ^ g))) + ((K256[i] + W[i]) | 0)) | 0)) | 0;
      const t2 = ((ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)) + ((a & b) | (c & (a | b)))) | 0;
      h = g; g = f; f = e; e = (d + t1) | 0; d = c; c = b; b = a; a = (t1 + t2) | 0;
    }
    H[0] = (H[0] + a) | 0; H[1] = (H[1] + b) | 0; H[2] = (H[2] + c) | 0; H[3] = (H[3] + d) | 0;
    H[4] = (H[4] + e) | 0; H[5] = (H[5] + f) | 0; H[6] = (H[6] + g) | 0; H[7] = (H[7] + h) | 0;
  }
  function sha256(m) {
    const [st, buf, n0] = args(m, 3), n = nblocks(n0, 64);
    if (n <= 0) return 0;
    probe(m, buf, n * 64, false); probe(m, st, 32, true);
    const rd = reader(m), r32 = reader32(m), w32 = writer32(m);
    for (let k = 0; k < 8; k++) H[k] = r32((st + 4 * k) | 0);
    for (let i = 0; i < n; i++) { rdBytes(rd, (buf + 64 * i) | 0, BLK, 64); sha256Block(BLK); }
    for (let k = 0; k < 8; k++) w32((st + 4 * k) | 0, H[k]);
    H.fill(0); BLK.fill(0); W.fill(0);
    return 0;
  }

  // CX_SHA512 (state, buf, n): n 128-byte blocks into state (8 values of
  // 64 bits, 8 bytes each, low first). A 64-bit value is two int32 halves,
  // hi and lo; sums go 16 bits at a time (as tweetnacl-js does)
  const K512 = new Int32Array([
    0x428a2f98, 0xd728ae22, 0x71374491, 0x23ef65cd, 0xb5c0fbcf, 0xec4d3b2f, 0xe9b5dba5, 0x8189dbbc,
    0x3956c25b, 0xf348b538, 0x59f111f1, 0xb605d019, 0x923f82a4, 0xaf194f9b, 0xab1c5ed5, 0xda6d8118,
    0xd807aa98, 0xa3030242, 0x12835b01, 0x45706fbe, 0x243185be, 0x4ee4b28c, 0x550c7dc3, 0xd5ffb4e2,
    0x72be5d74, 0xf27b896f, 0x80deb1fe, 0x3b1696b1, 0x9bdc06a7, 0x25c71235, 0xc19bf174, 0xcf692694,
    0xe49b69c1, 0x9ef14ad2, 0xefbe4786, 0x384f25e3, 0x0fc19dc6, 0x8b8cd5b5, 0x240ca1cc, 0x77ac9c65,
    0x2de92c6f, 0x592b0275, 0x4a7484aa, 0x6ea6e483, 0x5cb0a9dc, 0xbd41fbd4, 0x76f988da, 0x831153b5,
    0x983e5152, 0xee66dfab, 0xa831c66d, 0x2db43210, 0xb00327c8, 0x98fb213f, 0xbf597fc7, 0xbeef0ee4,
    0xc6e00bf3, 0x3da88fc2, 0xd5a79147, 0x930aa725, 0x06ca6351, 0xe003826f, 0x14292967, 0x0a0e6e70,
    0x27b70a85, 0x46d22ffc, 0x2e1b2138, 0x5c26c926, 0x4d2c6dfc, 0x5ac42aed, 0x53380d13, 0x9d95b3df,
    0x650a7354, 0x8baf63de, 0x766a0abb, 0x3c77b2a8, 0x81c2c92e, 0x47edaee6, 0x92722c85, 0x1482353b,
    0xa2bfe8a1, 0x4cf10364, 0xa81a664b, 0xbc423001, 0xc24b8b70, 0xd0f89791, 0xc76c51a3, 0x0654be30,
    0xd192e819, 0xd6ef5218, 0xd6990624, 0x5565a910, 0xf40e3585, 0x5771202a, 0x106aa070, 0x32bbd1b8,
    0x19a4c116, 0xb8d2d0c8, 0x1e376c08, 0x5141ab53, 0x2748774c, 0xdf8eeb99, 0x34b0bcb5, 0xe19b48a8,
    0x391c0cb3, 0xc5c95a63, 0x4ed8aa4a, 0xe3418acb, 0x5b9cca4f, 0x7763e373, 0x682e6ff3, 0xd6b2b8a3,
    0x748f82ee, 0x5defb2fc, 0x78a5636f, 0x43172f60, 0x84c87814, 0xa1f0ab72, 0x8cc70208, 0x1a6439ec,
    0x90befffa, 0x23631e28, 0xa4506ceb, 0xde82bde9, 0xbef9a3f7, 0xb2c67915, 0xc67178f2, 0xe372532b,
    0xca273ece, 0xea26619c, 0xd186b8c7, 0x21c0c207, 0xeada7dd6, 0xcde0eb1e, 0xf57d4f7f, 0xee6ed178,
    0x06f067aa, 0x72176fba, 0x0a637dc5, 0xa2c898a6, 0x113f9804, 0xbef90dae, 0x1b710b35, 0x131c471b,
    0x28db77f5, 0x23047d84, 0x32caab7b, 0x40c72493, 0x3c9ebe0a, 0x15c9bebc, 0x431d67c4, 0x9c100d4c,
    0x4cc5d4be, 0xcb3e42b6, 0x597f299c, 0xfc657e2a, 0x5fcb6fab, 0x3ad6faec, 0x6c44198c, 0x4a475817]);
  const W5 = new Int32Array(160);     // W[i] hi at 2i, lo at 2i + 1
  // a running 64-bit sum: s0..s3 its 16-bit pieces, low first
  let s0 = 0, s1 = 0, s2 = 0, s3 = 0;
  const sum0 = () => { s0 = s1 = s2 = s3 = 0; };
  const sumAdd = (hi, lo) => { s0 += lo & 0xffff; s1 += lo >>> 16; s2 += hi & 0xffff; s3 += hi >>> 16; };
  let rh = 0, rl = 0;
  const sumEnd = () => {
    s1 += s0 >>> 16; s2 += s1 >>> 16; s3 += s2 >>> 16;
    rl = (s0 & 0xffff) | (s1 << 16); rh = (s2 & 0xffff) | (s3 << 16);
  };
  // the two halves of a 64-bit rotation right by n (n not 0 or 32), and a shift
  const rorH = (h, l, n) => (n < 32 ? (h >>> n) | (l << (32 - n)) : (l >>> (n - 32)) | (h << (64 - n)));
  const rorL = (h, l, n) => (n < 32 ? (l >>> n) | (h << (32 - n)) : (h >>> (n - 32)) | (l << (64 - n)));
  function sha512Block(p) {
    for (let i = 0; i < 16; i++) {
      const o = 8 * i;
      W5[2 * i] = (p[o] << 24) | (p[o + 1] << 16) | (p[o + 2] << 8) | p[o + 3];
      W5[2 * i + 1] = (p[o + 4] << 24) | (p[o + 5] << 16) | (p[o + 6] << 8) | p[o + 7];
    }
    for (let i = 16; i < 80; i++) {
      let h = W5[2 * (i - 15)], l = W5[2 * (i - 15) + 1];
      const a0h = rorH(h, l, 1) ^ rorH(h, l, 8) ^ (h >>> 7), a0l = rorL(h, l, 1) ^ rorL(h, l, 8) ^ ((l >>> 7) | (h << 25));
      h = W5[2 * (i - 2)]; l = W5[2 * (i - 2) + 1];
      const a1h = rorH(h, l, 19) ^ rorH(h, l, 61) ^ (h >>> 6), a1l = rorL(h, l, 19) ^ rorL(h, l, 61) ^ ((l >>> 6) | (h << 26));
      sum0(); sumAdd(W5[2 * (i - 16)], W5[2 * (i - 16) + 1]); sumAdd(a0h, a0l);
      sumAdd(W5[2 * (i - 7)], W5[2 * (i - 7) + 1]); sumAdd(a1h, a1l); sumEnd();
      W5[2 * i] = rh; W5[2 * i + 1] = rl;
    }
    let ah = H[0], al = H[1], bh = H[2], bl = H[3], ch = H[4], cl = H[5], dh = H[6], dl = H[7];
    let eh = H[8], el = H[9], fh = H[10], fl = H[11], gh = H[12], gl = H[13], hh = H[14], hl = H[15];
    for (let i = 0; i < 80; i++) {
      sum0(); sumAdd(hh, hl);
      sumAdd(rorH(eh, el, 14) ^ rorH(eh, el, 18) ^ rorH(eh, el, 41), rorL(eh, el, 14) ^ rorL(eh, el, 18) ^ rorL(eh, el, 41));
      sumAdd(gh ^ (eh & (fh ^ gh)), gl ^ (el & (fl ^ gl)));
      sumAdd(K512[2 * i], K512[2 * i + 1]); sumAdd(W5[2 * i], W5[2 * i + 1]); sumEnd();
      const t1h = rh, t1l = rl;
      sum0(); sumAdd(rorH(ah, al, 28) ^ rorH(ah, al, 34) ^ rorH(ah, al, 39), rorL(ah, al, 28) ^ rorL(ah, al, 34) ^ rorL(ah, al, 39));
      sumAdd((ah & bh) | (ch & (ah | bh)), (al & bl) | (cl & (al | bl))); sumEnd();
      const t2h = rh, t2l = rl;
      hh = gh; hl = gl; gh = fh; gl = fl; fh = eh; fl = el;
      sum0(); sumAdd(dh, dl); sumAdd(t1h, t1l); sumEnd(); eh = rh; el = rl;
      dh = ch; dl = cl; ch = bh; cl = bl; bh = ah; bl = al;
      sum0(); sumAdd(t1h, t1l); sumAdd(t2h, t2l); sumEnd(); ah = rh; al = rl;
    }
    const v = [ah, al, bh, bl, ch, cl, dh, dl, eh, el, fh, fl, gh, gl, hh, hl];
    for (let k = 0; k < 8; k++) { sum0(); sumAdd(H[2 * k], H[2 * k + 1]); sumAdd(v[2 * k], v[2 * k + 1]); sumEnd(); H[2 * k] = rh; H[2 * k + 1] = rl; }
    v.fill(0);
  }
  function sha512(m) {
    const [st, buf, n0] = args(m, 3), n = nblocks(n0, 128);
    if (n <= 0) return 0;
    probe(m, buf, n * 128, false); probe(m, st, 64, true);
    const rd = reader(m), r32 = reader32(m), w32 = writer32(m);
    for (let k = 0; k < 8; k++) { H[2 * k + 1] = r32((st + 8 * k) | 0); H[2 * k] = r32((st + 8 * k + 4) | 0); }
    for (let i = 0; i < n; i++) { rdBytes(rd, (buf + 128 * i) | 0, BLK, 128); sha512Block(BLK); }
    for (let k = 0; k < 8; k++) { w32((st + 8 * k) | 0, H[2 * k + 1]); w32((st + 8 * k + 4) | 0, H[2 * k]); }
    H.fill(0); BLK.fill(0); W5.fill(0);
    return 0;
  }

  // CX_CHACHA20 (state, in, out, len, ctr64): RFC 8439's keystream over the
  // whole blocks of len, xored from in into out; stops before a block whose
  // counter would wrap after it; writes back the counter; gives the blocks
  const CX = new Int32Array(16), CI = new Int32Array(16), KS = new Uint8Array(64);
  const rol = (x, n) => (x << n) | (x >>> (32 - n));
  function qr(x, a, b, c, d) {
    x[a] = (x[a] + x[b]) | 0; x[d] = rol(x[d] ^ x[a], 16);
    x[c] = (x[c] + x[d]) | 0; x[b] = rol(x[b] ^ x[c], 12);
    x[a] = (x[a] + x[b]) | 0; x[d] = rol(x[d] ^ x[a], 8);
    x[c] = (x[c] + x[d]) | 0; x[b] = rol(x[b] ^ x[c], 7);
  }
  function chachaBlock() {
    const x = CX;
    for (let i = 0; i < 16; i++) x[i] = CI[i];
    for (let i = 0; i < 10; i++) {
      qr(x, 0, 4, 8, 12); qr(x, 1, 5, 9, 13); qr(x, 2, 6, 10, 14); qr(x, 3, 7, 11, 15);
      qr(x, 0, 5, 10, 15); qr(x, 1, 6, 11, 12); qr(x, 2, 7, 8, 13); qr(x, 3, 4, 9, 14);
    }
    for (let i = 0; i < 16; i++) {
      const v = (x[i] + CI[i]) | 0;
      KS[4 * i] = v; KS[4 * i + 1] = v >> 8; KS[4 * i + 2] = v >> 16; KS[4 * i + 3] = v >> 24;
    }
  }
  function chacha20(m) {
    const [st, inp, out, len, c64] = args(m, 5), n = nblocks(len > 0 ? len >> 6 : 0, 64);
    if (n <= 0) return 0;
    probe(m, st, 64, true); probe(m, inp, n * 64, false); probe(m, out, n * 64, true);
    const rd = reader(m), wr = writer(m), r32 = reader32(m), w32 = writer32(m);
    for (let k = 0; k < 16; k++) CI[k] = r32((st + 4 * k) | 0);
    let done = 0;
    for (; done < n; done++) {
      if (CI[12] === -1 && (!c64 || CI[13] === -1)) break;
      chachaBlock();
      const at = (64 * done) | 0;
      for (let i = 0; i < 64; i++) BLK[i] = rd((inp + at + i) | 0) ^ KS[i];
      wrBytes(wr, (out + at) | 0, BLK, 64);
      CI[12] = (CI[12] + 1) | 0;
      if (CI[12] === 0 && c64) CI[13] = (CI[13] + 1) | 0;
    }
    w32((st + 48) | 0, CI[12]);
    if (c64) w32((st + 52) | 0, CI[13]);
    CI.fill(0); CX.fill(0); KS.fill(0); BLK.fill(0);
    return done;
  }

  // CX_POLY1305 (h, r, in, len, final): poly1305-donna's 32-bit blocks, the
  // same limbs as its C leaves. Its d = sum of h[i] * r or 5r (up to 2^58) is
  // made in 13-bit digits: each product of 13- and 15-bit halves (under 2^30)
  // goes in two pieces into two digits, so no sum leaves int32. The carry
  // between d's is the C's: the low 32 bits of d >> 26
  const PH = new Int32Array(5), PN = new Int32Array(5), PML = new Int32Array(10), PMH = new Int32Array(10);
  function poly1305(m) {
    const [hp, rp, inp, len, fin] = args(m, 5), n = nblocks(len > 0 ? len >> 4 : 0, 16);
    if (n <= 0) return 0;
    probe(m, rp, 20, false); probe(m, inp, n * 16, false); probe(m, hp, 20, true);
    const rd = reader(m), r32 = reader32(m), w32 = writer32(m);
    // PML/PMH[j]: r[j] for j < 5, 5 r[j - 5] for j >= 5, in 13-bit halves
    for (let j = 0; j < 5; j++) {
      const r = r32((rp + 4 * j) | 0), s = Math.imul(r, 5);
      PML[j] = r & 0x1fff; PMH[j] = r >>> 13; PML[j + 5] = s & 0x1fff; PMH[j + 5] = s >>> 13;
    }
    for (let k = 0; k < 5; k++) PH[k] = r32((hp + 4 * k) | 0);
    const hibit = fin ? 0 : 1 << 24;
    const ld = o => BLK[o] | (BLK[o + 1] << 8) | (BLK[o + 2] << 16) | (BLK[o + 3] << 24);
    for (let b = 0; b < n; b++) {
      rdBytes(rd, (inp + 16 * b) | 0, BLK, 16);
      PH[0] = (PH[0] + (ld(0) & 0x3ffffff)) | 0;
      PH[1] = (PH[1] + ((ld(3) >>> 2) & 0x3ffffff)) | 0;
      PH[2] = (PH[2] + ((ld(6) >>> 4) & 0x3ffffff)) | 0;
      PH[3] = (PH[3] + ((ld(9) >>> 6) & 0x3ffffff)) | 0;
      PH[4] = (PH[4] + ((ld(12) >>> 8) | hibit)) | 0;
      let c = 0;
      for (let k = 0; k < 5; k++) {
        // d_k = sum over i of h[i] * (i <= k ? r[k - i] : 5 r[k - i + 5]), plus c
        let d0 = c & 0x1fff, d1 = (c >>> 13) & 0x1fff, d2 = c >>> 26, d3 = 0;
        for (let i = 0; i < 5; i++) {
          const j = i <= k ? k - i : k - i + 10, hl = PH[i] & 0x1fff, hh = PH[i] >>> 13, ml = PML[j], mh = PMH[j];
          let p = Math.imul(hl, ml); d0 += p & 0x1fff; d1 += p >>> 13;
          p = Math.imul(hl, mh); d1 += p & 0x1fff; d2 += p >>> 13;
          p = Math.imul(hh, ml); d1 += p & 0x1fff; d2 += p >>> 13;
          p = Math.imul(hh, mh); d2 += p & 0x1fff; d3 += p >>> 13;
        }
        d1 += d0 >> 13; d0 &= 0x1fff;
        d2 += d1 >> 13; d1 &= 0x1fff;
        d3 += d2 >> 13; d2 &= 0x1fff;
        const d4 = d3 >> 13; d3 &= 0x1fff;
        PN[k] = d0 | (d1 << 13);
        c = d2 | (d3 << 13) | (d4 << 26);
      }
      let h0 = (PN[0] + Math.imul(c, 5)) | 0;
      c = h0 >>> 26; h0 &= 0x3ffffff;
      PH[0] = h0; PH[1] = (PN[1] + c) | 0; PH[2] = PN[2]; PH[3] = PN[3]; PH[4] = PN[4];
    }
    for (let k = 0; k < 5; k++) w32((hp + 4 * k) | 0, PH[k]);
    PH.fill(0); PN.fill(0); PML.fill(0); PMH.fill(0); BLK.fill(0);
    return 0;
  }

  // CX_AES (rk, rounds, in, out, n): AES encryption of n blocks with
  // FIPS-197's round-key words; SubBytes computed, x^254 then the affine
  // map, four bytes a word, the column's first byte high
  const xt4 = x => ((x & 0x7f7f7f7f) << 1) ^ Math.imul((x >>> 7) & 0x01010101, 0x1b);
  const gmul4 = (a, b) => {
    let r = 0;
    for (let i = 0; i < 8; i++) { r ^= a & Math.imul((b >>> i) & 0x01010101, 0xff); a = xt4(a); }
    return r;
  };
  const rotb = (x, k) => ((x << k) & Math.imul((0xff << k) & 0xff, 0x01010101)) | ((x >>> (8 - k)) & Math.imul(0xff >>> (8 - k), 0x01010101));
  const sub4 = x => {
    const x2 = gmul4(x, x), x3 = gmul4(x2, x), x6 = gmul4(x3, x3), x12 = gmul4(x6, x6);
    const x15 = gmul4(x12, x3), x30 = gmul4(x15, x15), x60 = gmul4(x30, x30), x120 = gmul4(x60, x60);
    const x240 = gmul4(x120, x120), x252 = gmul4(x240, x12), y = gmul4(x252, x2);
    return y ^ rotb(y, 1) ^ rotb(y, 2) ^ rotb(y, 3) ^ rotb(y, 4) ^ 0x63636363;
  };
  const RK = new Int32Array(60), AS = new Int32Array(4), AT = new Int32Array(4);
  function aesBlock(nr, b) {
    for (let c = 0; c < 4; c++) AS[c] = ((b[4 * c] << 24) | (b[4 * c + 1] << 16) | (b[4 * c + 2] << 8) | b[4 * c + 3]) ^ RK[c];
    for (let r = 1; r <= nr; r++) {
      for (let c = 0; c < 4; c++) AS[c] = sub4(AS[c]);
      for (let c = 0; c < 4; c++)
        AT[c] = (AS[c] & 0xff000000) | (AS[(c + 1) & 3] & 0x00ff0000) | (AS[(c + 2) & 3] & 0x0000ff00) | (AS[(c + 3) & 3] & 0x000000ff);
      for (let c = 0; c < 4; c++) {
        let x = AT[c];
        if (r < nr) { const x2 = xt4(x); x = x2 ^ rol(x ^ x2, 8) ^ rol(x, 16) ^ rol(x, 24); }
        AS[c] = x ^ RK[4 * r + c];
      }
    }
    for (let c = 0; c < 4; c++) { const v = AS[c]; b[4 * c] = v >>> 24; b[4 * c + 1] = v >> 16; b[4 * c + 2] = v >> 8; b[4 * c + 3] = v; }
  }
  function aes(m) {
    const [rkp, nr, inp, out, n0] = args(m, 5), n = nblocks(n0, 16);
    if (nr !== 10 && nr !== 12 && nr !== 14) return -1;
    if (n <= 0) return 0;
    probe(m, rkp, 16 * (nr + 1), false); probe(m, inp, n * 16, false); probe(m, out, n * 16, true);
    const rd = reader(m), wr = writer(m), r32 = reader32(m);
    for (let k = 0; k < 4 * (nr + 1); k++) RK[k] = r32((rkp + 4 * k) | 0);
    for (let i = 0; i < n; i++) {
      rdBytes(rd, (inp + 16 * i) | 0, BLK, 16);
      aesBlock(nr, BLK);
      wrBytes(wr, (out + 16 * i) | 0, BLK, 16);
    }
    RK.fill(0); AS.fill(0); AT.fill(0); BLK.fill(0);
    return 0;
  }

  // CX_AES_CTR (rk, rounds, ctr, in, out, n, pre): AES in CTR mode over n
  // whole blocks; the counter 16 bytes, big-endian, wrapping, incremented
  // before each block with pre (libtomcrypt's), else after (NIST's, mbedTLS's)
  const CTR = new Uint8Array(16), KS16 = new Uint8Array(16);
  function inc128() { for (let i = 15; i >= 0; i--) { CTR[i] = (CTR[i] + 1) & 255; if (CTR[i]) break; } }
  function aesCtr(m) {
    const [rkp, nr, cp, inp, out, n0, pre0] = args(m, 7), n = nblocks(n0, 16), pre = pre0 & 1;
    if (nr !== 10 && nr !== 12 && nr !== 14) return -1;
    if (n <= 0) return 0;
    probe(m, rkp, 16 * (nr + 1), false); probe(m, inp, n * 16, false); probe(m, cp, 16, true); probe(m, out, n * 16, true);
    const rd = reader(m), wr = writer(m), r32 = reader32(m);
    for (let k = 0; k < 4 * (nr + 1); k++) RK[k] = r32((rkp + 4 * k) | 0);
    rdBytes(rd, cp, CTR, 16);
    for (let i = 0; i < n; i++) {
      if (pre) inc128();
      KS16.set(CTR); aesBlock(nr, KS16);
      if (!pre) inc128();
      const at = (inp + 16 * i) | 0;
      for (let j = 0; j < 16; j++) BLK[j] = rd((at + j) | 0) ^ KS16[j];
      wrBytes(wr, (out + 16 * i) | 0, BLK, 16);
    }
    wrBytes(wr, cp, CTR, 16);
    RK.fill(0); AS.fill(0); AT.fill(0); BLK.fill(0); KS16.fill(0);
    return 0;
  }

  // ---- the field mod p = 2^255 - 19: 17 limbs of 15 bits in an Int32Array.
  // Every element is kept carried: limbs under 2^15, the first under
  // 2^15 + 19, so a product of two limbs is under 2^32 and goes, as Math.imul
  // gives it, in two pieces (its low 15 bits and the rest) into two columns;
  // 2^255 is 19 (limb 17 folds into limb 0 times 19). Differences add 2p
  // first, so nothing is negative.
  const NL = 17;
  const gf = init => { const o = new Int32Array(NL); if (init) for (let i = 0; i < init.length; i++) o[i] = init[i]; return o; };
  const FT = new Int32Array(2 * NL);
  function carry(o) {
    for (let pass = 0; pass < 2; pass++) {
      for (let i = 0; i < NL - 1; i++) { o[i + 1] += o[i] >> 15; o[i] &= 0x7fff; }
      const c = o[NL - 1] >> 15; o[NL - 1] &= 0x7fff; o[0] += Math.imul(c, 19);
    }
  }
  function fmul(o, a, b) {
    FT.fill(0);
    for (let i = 0; i < NL; i++) {
      const ai = a[i];
      for (let j = 0; j < NL; j++) { const p = Math.imul(ai, b[j]); FT[i + j] += p & 0x7fff; FT[i + j + 1] += p >>> 15; }
    }
    for (let k = 0; k < NL; k++) o[k] = FT[k] + Math.imul(FT[k + NL], 19);
    carry(o);
  }
  const fsq = (o, a) => fmul(o, a, a);
  function fadd(o, a, b) { for (let i = 0; i < NL; i++) o[i] = a[i] + b[i]; carry(o); }
  const P2 = gf([0xffda]); for (let i = 1; i < NL; i++) P2[i] = 0xfffe;
  function fsub(o, a, b) { for (let i = 0; i < NL; i++) o[i] = a[i] - b[i] + P2[i]; carry(o); }
  const fset = (o, a) => { for (let i = 0; i < NL; i++) o[i] = a[i]; };
  // b (0 or 1): swap p and q, by mask
  function fswap(p, q, b) {
    const mask = -b;
    for (let i = 0; i < NL; i++) { const t = mask & (p[i] ^ q[i]); p[i] ^= t; q[i] ^= t; }
  }
  // 32 bytes, little-endian, the top bit ignored
  function funpack(o, s, off = 0) {
    let acc = 0, bits = 0, k = off;
    for (let i = 0; i < NL; i++) {
      while (bits < 15) { acc |= s[k++] << bits; bits += 8; }
      o[i] = acc & 0x7fff; acc >>>= 15; bits -= 15;
    }
  }
  // the canonical 32 bytes: fully carried, then p taken off where it goes
  const PT = gf(), PM = gf(), PP = gf([0x7fed]); for (let i = 1; i < NL; i++) PP[i] = 0x7fff;
  function fpack(out, a, off = 0) {
    fset(PT, a); carry(PT);
    for (let i = 0; i < NL - 1; i++) { PT[i + 1] += PT[i] >> 15; PT[i] &= 0x7fff; }
    { const c = PT[NL - 1] >> 15; PT[NL - 1] &= 0x7fff; PT[0] += Math.imul(c, 19); }
    for (let j = 0; j < 2; j++) {
      let borrow = 0;
      for (let i = 0; i < NL; i++) { const d = PT[i] - PP[i] - borrow; borrow = (d >> 15) & 1; PM[i] = d & 0x7fff; }
      fswap(PT, PM, 1 - borrow);
    }
    let acc = 0, bits = 0, k = off;
    for (let i = 0; i < NL; i++) {
      acc |= PT[i] << bits; bits += 15;
      while (bits >= 8) { out[k++] = acc & 255; acc >>>= 8; bits -= 8; }
    }
    out[k] = acc & 255;
    PT.fill(0); PM.fill(0);
  }
  function finv(o, a, t) {           // a^(p - 2); t scratch
    fset(t, a);
    for (let e = 253; e >= 0; e--) { fsq(t, t); if (e !== 2 && e !== 4) fmul(t, t, a); }
    fset(o, t);
  }
  function fpow2523(o, a, t) {       // a^((p - 5) / 8)
    fset(t, a);
    for (let e = 250; e >= 0; e--) { fsq(t, t); if (e !== 1) fmul(t, t, a); }
    fset(o, t);
  }

  // CX_X25519 (out, scalar, point): RFC 7748's X25519, the scalar clamped,
  // the point's top bit ignored: dropbear_curve25519_scalarmult's ladder
  const XB = new Uint8Array(96), XA = gf(), XB2 = gf(), XC = gf(), XD = gf(), XE = gf(), XF = gf(), XX = gf(), XT = gf();
  const A24 = gf([121665 & 0x7fff, 121665 >> 15]);
  function x25519(m) {
    const [out, sp, pp] = args(m, 3);
    probe(m, sp, 32, false); probe(m, pp, 32, false); probe(m, out, 32, true);
    const rd = reader(m), wr = writer(m);
    for (let i = 0; i < 32; i++) { XB[i] = rd((sp + i) | 0); XB[32 + i] = rd((pp + i) | 0); }
    XB[31] = (XB[31] & 127) | 64; XB[0] &= 248;
    funpack(XX, XB, 32);
    const a = XA, b = XB2, c = XC, d = XD, e = XE, f = XF, x = XX;
    a.fill(0); c.fill(0); d.fill(0); fset(b, x); a[0] = d[0] = 1;
    for (let i = 254; i >= 0; i--) {
      const r = (XB[i >> 3] >> (i & 7)) & 1;
      fswap(a, b, r); fswap(c, d, r);
      fadd(e, a, c); fsub(a, a, c); fadd(c, b, d); fsub(b, b, d); fsq(d, e); fsq(f, a); fmul(a, c, a); fmul(c, b, e);
      fadd(e, a, c); fsub(a, a, c); fsq(b, a); fsub(c, d, f); fmul(a, c, A24); fadd(a, a, d); fmul(c, c, a);
      fmul(a, d, f); fmul(d, b, x); fsq(b, e);
      fswap(a, b, r); fswap(c, d, r);
    }
    finv(c, c, XT); fmul(a, a, c); fpack(XB, a, 64);
    wrBytes(wr, out, XB.subarray(64), 32);
    for (const g of [XB, a, b, c, d, e, f, x, XT]) g.fill(0);
    return 0;
  }

  // Ed25519's points (extended coordinates X, Y, Z, T), as curve25519.c's
  // add, pack, scalarmult and unpackneg; its constants from TweetNaCl's
  // 16-bit limbs
  const from16 = l => { const b = new Uint8Array(32); for (let i = 0; i < 16; i++) { b[2 * i] = l[i] & 255; b[2 * i + 1] = l[i] >> 8; } const o = gf(); funpack(o, b); return o; };
  const ED = from16([0x78a3, 0x1359, 0x4dca, 0x75eb, 0xd8ab, 0x4141, 0x0a4d, 0x0070, 0xe898, 0x7779, 0x4079, 0x8cc7, 0xfe73, 0x2b6f, 0x6cee, 0x5203]);
  const ED2 = from16([0xf159, 0x26b2, 0x9b94, 0xebd6, 0xb156, 0x8283, 0x149a, 0x00e0, 0xd130, 0xeef3, 0x80f2, 0x198e, 0xfce7, 0x56df, 0xd9dc, 0x2406]);
  const EX = from16([0xd51a, 0x8f25, 0x2d60, 0xc956, 0xa7b2, 0x9525, 0xc760, 0x692c, 0xdc5c, 0xfdd6, 0xe231, 0xc0a4, 0x53fe, 0xcd6e, 0x36d3, 0x2169]);
  const EY = from16([0x6658, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666]);
  const EI = from16([0xa0b0, 0x4a0e, 0x1b27, 0xc4ee, 0xe478, 0xad2f, 0x1806, 0x2f43, 0xd7a7, 0x3dfb, 0x0099, 0x2b4d, 0xdf0b, 0x4fc1, 0x2480, 0x2b83]);
  const G0 = gf(), G1 = gf([1]);
  const pt = () => [gf(), gf(), gf(), gf()];
  const EP = pt(), EQ = pt(), EA = gf(), EB = gf(), EC = gf(), EDd = gf(), ET = gf(), EE = gf(), EF = gf(), EG = gf(), EH = gf();
  function padd(p, q) {
    const a = EA, b = EB, c = EC, d = EDd, t = ET, e = EE, f = EF, g = EG, h = EH;
    fsub(a, p[1], p[0]); fsub(t, q[1], q[0]); fmul(a, a, t);
    fadd(b, p[0], p[1]); fadd(t, q[0], q[1]); fmul(b, b, t);
    fmul(c, p[3], q[3]); fmul(c, c, ED2);
    fmul(d, p[2], q[2]); fadd(d, d, d);
    fsub(e, b, a); fsub(f, d, c); fadd(g, d, c); fadd(h, b, a);
    fmul(p[0], e, f); fmul(p[1], h, g); fmul(p[2], g, f); fmul(p[3], e, h);
  }
  const pswap = (p, q, b) => { for (let i = 0; i < 4; i++) fswap(p[i], q[i], b); };
  const PB = new Uint8Array(32), ZI = gf(), TX = gf(), TY = gf();
  function ppack(out, off, p) {
    finv(ZI, p[2], ET); fmul(TX, p[0], ZI); fmul(TY, p[1], ZI);
    fpack(out, TY, off);
    fpack(PB, TX);
    out[off + 31] ^= (PB[0] & 1) << 7;
  }
  // p = [s] q for the 32 bytes of s at off in sb, all 256 bits; q is used up
  function scalarmult(p, q, sb, off) {
    fset(p[0], G0); fset(p[1], G1); fset(p[2], G1); fset(p[3], G0);
    for (let i = 255; i >= 0; i--) {
      const b = (sb[off + (i >> 3)] >> (i & 7)) & 1;
      pswap(p, q, b); padd(q, p); padd(p, p); pswap(p, q, b);
    }
  }
  function scalarbase(p, sb, off) {
    fset(EQ[0], EX); fset(EQ[1], EY); fset(EQ[2], G1); fmul(EQ[3], EX, EY);
    scalarmult(p, EQ, sb, off);
  }
  const EB8 = new Uint8Array(128);
  // CX_ED25519_BASE (out, scalar): the encoding of [scalar]B
  function edBase(m) {
    const [out, sp] = args(m, 2);
    probe(m, sp, 32, false); probe(m, out, 32, true);
    const rd = reader(m), wr = writer(m);
    for (let i = 0; i < 32; i++) EB8[i] = rd((sp + i) | 0);
    scalarbase(EP, EB8, 0);
    ppack(EB8, 32, EP);
    wrBytes(wr, out, EB8.subarray(32), 32);
    EB8.fill(0); for (const g of [...EP, ...EQ, EA, EB, EC, EDd, ET, EE, EF, EG, EH, ZI, TX, TY, PB]) g.fill(0);
    return 0;
  }
  // -A from A's encoding (public): curve25519.c's unpackneg, -1 where none
  const PBYTES = [0xed, ...new Array(30).fill(0xff), 0x7f];
  const UN = gf(), UD = gf(), UC = gf(), U2 = gf(), U4 = gf(), U6 = gf(), UT = gf(), PC = new Uint8Array(32), PD = new Uint8Array(32);
  const neq = (a, b) => { fpack(PC, a); fpack(PD, b); let x = 0; for (let i = 0; i < 32; i++) x |= PC[i] ^ PD[i]; return x !== 0; };
  const par = a => { fpack(PC, a); return PC[0] & 1; };
  function unpackneg(r, s, off) {
    fset(r[2], G1);
    funpack(r[1], s, off);
    let lt = -1;
    for (let i = 31; i >= 0; i--) {
      const y = i === 31 ? s[off + 31] & 0x7f : s[off + i];
      if (y < PBYTES[i]) { lt = 0; break; }
      if (y > PBYTES[i]) break;
    }
    if (lt) return -1;
    const num = UN, den = UD, chk = UC, t = UT;
    fsq(num, r[1]); fmul(den, num, ED); fsub(num, num, r[2]); fadd(den, r[2], den);
    fsq(U2, den); fsq(U4, U2); fmul(U6, U4, U2); fmul(t, U6, num); fmul(t, t, den);
    fpow2523(t, t, ET); fmul(t, t, num); fmul(t, t, den); fmul(t, t, den); fmul(r[0], t, den);
    fsq(chk, r[0]); fmul(chk, chk, den);
    if (neq(chk, num)) fmul(r[0], r[0], EI);
    fsq(chk, r[0]); fmul(chk, chk, den);
    if (neq(chk, num)) return -1;
    if (par(r[0]) === (s[off + 31] >> 7)) fsub(r[0], G0, r[0]);
    fmul(r[3], r[0], r[1]);
    return 0;
  }
  // CX_ED25519_CHECK (out, s, h, A): the encoding of [s]B - [h]A; -1 where A
  // encodes no point (out not written). All public: a verification
  function edCheck(m) {
    const [out, sp, hp, ap] = args(m, 4);
    probe(m, sp, 32, false); probe(m, hp, 32, false); probe(m, ap, 32, false); probe(m, out, 32, true);
    const rd = reader(m), wr = writer(m);
    for (let i = 0; i < 32; i++) { EB8[i] = rd((sp + i) | 0); EB8[32 + i] = rd((hp + i) | 0); EB8[64 + i] = rd((ap + i) | 0); }
    const q2 = pt();
    if (unpackneg(q2, EB8, 64)) return -1;
    scalarmult(EP, q2, EB8, 32);
    scalarbase(q2, EB8, 0);
    padd(EP, q2);
    ppack(EB8, 96, EP);
    wrBytes(wr, out, EB8.subarray(96), 32);
    return 0;
  }

  // CX_GHASH (y, h, data, len): GCM's GHASH (NIST SP 800-38D 6.4) over data,
  // the last block filled out with zeros, into y by h, 16 bytes each. A bit
  // of y at a time, every bit the same work: h is secret
  const GY = new Int32Array(4), GH = new Int32Array(4);
  function ghash(m) {
    const [yp, hp, dp, len] = args(m, 4);
    if (len <= 0) return 0;
    probe(m, hp, 16, false); probe(m, dp, len, false); probe(m, yp, 16, true);
    const rd = reader(m), wr = writer(m);
    GY.fill(0); GH.fill(0);
    for (let i = 0; i < 16; i++) { GY[i >> 2] |= rd((yp + i) | 0) << (24 - 8 * (i & 3)); GH[i >> 2] |= rd((hp + i) | 0) << (24 - 8 * (i & 3)); }
    for (let at = 0; at < len; at += 16) {
      const n = Math.min(16, len - at);
      for (let i = 0; i < n; i++) GY[i >> 2] ^= rd((dp + at + i) | 0) << (24 - 8 * (i & 3));
      let z0 = 0, z1 = 0, z2 = 0, z3 = 0, v0 = GH[0], v1 = GH[1], v2 = GH[2], v3 = GH[3];
      for (let i = 0; i < 4; i++) {
        let y = GY[i];
        for (let j = 0; j < 32; j++) {
          const k = y >> 31, c = -(v3 & 1);
          z0 ^= v0 & k; z1 ^= v1 & k; z2 ^= v2 & k; z3 ^= v3 & k;
          v3 = (v3 >>> 1) | (v2 << 31); v2 = (v2 >>> 1) | (v1 << 31); v1 = (v1 >>> 1) | (v0 << 31);
          v0 = (v0 >>> 1) ^ (c & 0xe1000000);
          y <<= 1;
        }
      }
      GY[0] = z0; GY[1] = z1; GY[2] = z2; GY[3] = z3;
    }
    for (let i = 0; i < 16; i++) wr((yp + i) | 0, (GY[i >> 2] >>> (24 - 8 * (i & 3))) & 255);
    GY.fill(0); GH.fill(0);
    return 0;
  }

  // THE SIGNATURE CHECKS, for public values only: a public key, a signature
  // and a hash. BigInt, so not constant time: nothing secret may be given to
  // these two (src/c4pc/cxpub.c has them natively)
  const rdBig = (rd, at, n) => {
    let s = '0x0';
    for (let i = 0; i < n; i++) s += (256 + rd((at + i) | 0)).toString(16).slice(1);
    return BigInt(s);
  };
  const powMod = (b, e, n) => { let r = 1n % n; for (b %= n; e; e >>= 1n) { if (e & 1n) r = r * b % n; b = b * b % n; } return r; };

  // CX_RSA_PUB (x, xlen, n, nlen, e, elen): x = x^e mod n in place. 1; 0
  // where x or n is no good; -1 for a size this does not do
  function rsaPub(m) {
    let [xp, xl, np, nl, ep, el] = args(m, 6);
    if (xl < 1 || xl > 512 || nl < 1 || nl > 520 || el < 1 || el > 8) return -1;
    probe(m, np, nl, false); probe(m, ep, el, false); probe(m, xp, xl, true);
    const rd = reader(m), wr = writer(m);
    while (nl && !rd(np | 0)) { np++; nl--; }
    if (!nl || nl !== xl) return 0;
    const n = rdBig(rd, np, nl), x = rdBig(rd, xp, xl);
    if (!(n & 1n) || x >= n) return 0;
    const s = powMod(x, rdBig(rd, ep, el), n).toString(16).padStart(2 * xl, '0');
    for (let i = 0; i < xl; i++) wr((xp + i) | 0, parseInt(s.slice(2 * i, 2 * i + 2), 16));
    return 1;
  }

  // CX_ECDSA_VRFY (curve, hash, hlen, q, sig, siglen): is sig, r then s, a
  // signature of hash by the key q, on P-256 (curve 23) or P-384 (24)? 1 or
  // 0; -1 for another curve. FIPS 186-4 D.1.2.3 and D.1.2.4: p, the order,
  // b and the base point
  const CURVES = {
    23: [32, 0xffffffff00000001000000000000000000000000ffffffffffffffffffffffffn,
      0xffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551n,
      0x5ac635d8aa3a93e7b3ebbd55769886bc651d06b0cc53b0f63bce3c3e27d2604bn,
      0x6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296n,
      0x4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5n],
    24: [48, 0xfffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffeffffffff0000000000000000ffffffffn,
      0xffffffffffffffffffffffffffffffffffffffffffffffffc7634d81f4372ddf581a0db248b0a77aecec196accc52973n,
      0xb3312fa7e23ee7e4988e056be3f82d19181d9c6efe8141120314088f5013875ac656398d8a2ed19d2a85c8edd3ec2aefn,
      0xaa87ca22be8b05378eb1c71ef320ad746e1d3b628ba79b9859f741e082542a385502f25dbf55296c3a545e3872760ab7n,
      0x3617de4a96262c6f5d9e98bf9292dc29f8f41dbd289a147ce9da3113b5f0b8c00a60b1ce1d7e819d7a431d7c90ea0e5fn],
  };
  function ecdsaVrfy(m) {
    const [cv, hp, hl, qp, sp, sl] = args(m, 6);
    const c = CURVES[cv];
    if (!c || hl < 1 || hl > 64 || sl < 2 || sl > 256) return -1;
    const [cl, p, n, B, gx, gy] = c;
    probe(m, hp, hl, false); probe(m, qp, 2 * cl + 1, false); probe(m, sp, sl, false);
    const rd = reader(m);
    if (sl & 1) return 0;
    const r = rdBig(rd, sp, sl >> 1), s = rdBig(rd, sp + (sl >> 1), sl >> 1);
    if (!r || !s || r >= n || s >= n || rd(qp | 0) !== 4) return 0;
    const qx = rdBig(rd, qp + 1, cl), qy = rdBig(rd, qp + 1 + cl, cl);
    if (qx >= p || qy >= p || (qy * qy - (qx * qx - 3n) * qx - B) % p) return 0;
    const mod = v => { v %= p; return v < 0n ? v + p : v; };
    // Jacobian points [x, y, z], z 0 at infinity; a is -3
    const dbl = ([x, y, z]) => {
      const d = z * z % p, g = y * y % p, b = 4n * x * g % p, l = 3n * (x - d) * (x + d) % p;
      const X = mod(l * l - 2n * b);
      return [X, mod(l * (b - X) - 8n * g * g), 2n * y * z % p];
    };
    const add = (a, b) => {
      if (!a[2]) return b;
      if (!b[2]) return a;
      const z1 = a[2] * a[2] % p, z2 = b[2] * b[2] % p, u1 = a[0] * z2 % p, s1 = a[1] * z2 * b[2] % p;
      const h = mod(b[0] * z1 - u1), t = mod(b[1] * z1 * a[2] - s1);
      if (!h) return t ? [0n, 0n, 0n] : dbl(a);
      const h2 = h * h % p, h3 = h2 * h % p, v = u1 * h2 % p, X = mod(t * t - h3 - 2n * v);
      return [X, mod(t * (v - X) - s1 * h3), a[2] * b[2] * h % p];
    };
    const G = [gx, gy, 1n], Q = [qx, qy, 1n], T = [null, G, Q, add(G, Q)];
    const w = powMod(s, n - 2n, n), e = rdBig(rd, hp, Math.min(hl, cl)), u1 = e * w % n, u2 = r * w % n;
    let A = [0n, 0n, 0n];
    for (let i = BigInt(8 * cl - 1); i >= 0n; i--) {
      const k = Number(u1 >> i & 1n) | Number(u2 >> i & 1n) << 1;
      A = dbl(A);
      if (k) A = add(A, T[k]);
    }
    if (!A[2]) return 0;
    const z = powMod(A[2], p - 2n, p);
    return A[0] * z % p * z % p % n === r ? 1 : 0;
  }

  // CX_RELOC (blk): C4IX's loader's relocation pass (loader.c reloc_run),
  // patch for patch the C's loop. blk is 14 words: code, codelen (words),
  // data, dlast (the last byte offset a data word may start at), patches
  // (type, place, value: three words each), n, ubase, dbase, dcode, sidx,
  // scap, then two results -- bad (the first patch whose place is out of its
  // segment, which stops the pass with the ones before it done; -1 none) and
  // ns (the symbol patches seen, their indices into sidx while they fit) --
  // and donly (the data's patches only, -3 and -4). A symbol's patch has its
  // place checked as a code word's, a type below -4 as a data word's, and
  // does nothing. The kernel runs untranslated, so nothing faults. Gives 0.
  function reloc(m) {
    const [blk] = args(m, 1);
    const rd = reader32(m), wr = writer32(m);
    const b = [];
    for (let i = 0; i < 14; i++) b.push(rd((blk + 4 * i) | 0));
    const [code, codelen, data, dlast, pp, n, ubase, dbase, dcode, sidx, scap, , , donly] = b;
    let bad = -1, ns = 0;
    for (let k = 0; k < n; k++) {
      const w = (pp + 12 * k) | 0;
      const t = rd(w), at = rd((w + 4) | 0);
      if (donly && t > -3) continue;
      if (at < 0 || at > (t < -2 ? dlast : (codelen - 1) | 0)) { bad = k; break; }
      if (t >= 0) {
        if (ns < scap) wr((sidx + 4 * ns) | 0, k);
        ns++;
        continue;
      }
      if (t < -4) continue;
      const v = rd((w + 8) | 0);
      if (t === -1) wr((code + 4 * at) | 0, (ubase + Math.imul(v, 4)) | 0);
      else if (t === -2) wr((code + 4 * at) | 0, (dcode + v) | 0);
      else if (t === -3) wr((data + at) | 0, (ubase + Math.imul(v, 4)) | 0);
      else wr((data + at) | 0, (dbase + v) | 0);
    }
    wr((blk + 4 * 11) | 0, bad);
    wr((blk + 4 * 12) | 0, ns);
    return 0;
  }

  return [crc32, inflate, sha256, sha512, chacha20, poly1305, aes, x25519, edBase, edCheck, aesCtr,
    ghash, rsaPub, ecdsaVrfy, reloc];
}
