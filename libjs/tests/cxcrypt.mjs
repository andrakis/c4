// cxtest.mjs -- the page's CX_* crypto operations (src/c4ix/accel.mjs)
// against node's crypto (SHA-2, ChaCha20, AES, GCM, X25519, Ed25519, RSA,
// ECDSA) and a
// BigInt Poly1305 written here (a test only: BigInt never touches the
// page's secrets), on a machine of plain memory as libjs's kit reads it.
//   node cxtest.mjs ACCEL.MJS KIT.JS [N]
import crypto from 'node:crypto';
import { pathToFileURL } from 'node:url';
const [modPath, kitPath, N0] = process.argv.slice(2);
const N = +(N0 || 50);
const { kit } = await import(pathToFileURL(kitPath));
const ops = (await import(pathToFileURL(modPath))).default(kit);
const [, , SHA256, SHA512, CHACHA, POLY, AES, X25519, EDBASE, EDCHECK, AESCTR, GHASH, RSAPUB, ECDSA] = ops;
const MEM = 1 << 20;
const buf = new ArrayBuffer(MEM), u8 = new Uint8Array(buf), i32 = new Int32Array(buf);
const m = {
  u8, i32, vm: null, uwin: false, sp: 0, guardLo: () => MEM,
  ld8: x => u8[x], st8: (x, b) => { u8[x] = b; }, ld32: x => i32[x >> 2], st32: (x, v) => { i32[x >> 2] = v; },
};
let top = 0x2000;
const alloc = n => { const a = top; top = (top + n + 15) & ~15; return a; };
const put = (a, b) => u8.set(b, a);
const get = (a, n) => Buffer.from(u8.slice(a, a + n));
const call = (op, ...a) => {        // args as the program pushes them: the first deepest
  const sp = 0x1000; m.sp = sp;
  for (let i = 0; i < a.length; i++) m.st32(sp + 4 * (a.length - i), a[i]);
  return op(m) | 0;
};
let fails = 0, runs = 0;
const check = (name, ok, extra = '') => { runs++; if (!ok) { fails++; console.log('FAIL', name, extra); } };
const rnd = n => crypto.randomBytes(n);

// SHA-256 and SHA-512: the whole digest through the compression, padded here
function shaVia(op, bits, msg) {
  const bs = bits === 256 ? 64 : 128, lenb = bits === 256 ? 8 : 16;
  const pad = Buffer.alloc((Math.ceil((msg.length + 1 + lenb) / bs)) * bs);
  msg.copy(pad); pad[msg.length] = 0x80;
  pad.writeBigUInt64BE(BigInt(msg.length * 8), pad.length - 8);
  const st = alloc(64), b = alloc(pad.length);
  const iv = crypto.createHash(bits === 256 ? 'sha256' : 'sha512');   // the IV: node has no raw state, so the FIPS values
  const IV256 = [0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19];
  const IV512 = ['6a09e667f3bcc908', 'bb67ae8584caa73b', '3c6ef372fe94f82b', 'a54ff53a5f1d36f1', '510e527fade682d1', '9b05688c2b3e6c1f', '1f83d9abfb41bd6b', '5be0cd19137e2179'];
  if (bits === 256) IV256.forEach((v, k) => m.st32(st + 4 * k, v | 0));
  else IV512.forEach((v, k) => { const x = BigInt('0x' + v); m.st32(st + 8 * k, Number(x & 0xffffffffn) | 0); m.st32(st + 8 * k + 4, Number(x >> 32n) | 0); });
  put(b, pad);
  // in two calls, to check the state carries over
  const nb = pad.length / bs, h = nb >> 1;
  call(op, st, b, h); call(op, st, b + h * bs, nb - h);
  const out = Buffer.alloc(bits / 8);
  if (bits === 256) for (let k = 0; k < 8; k++) out.writeInt32BE(i32[(st >> 2) + k], 4 * k);
  else for (let k = 0; k < 8; k++) { out.writeInt32BE(i32[(st + 8 * k + 4) >> 2], 8 * k); out.writeInt32BE(i32[(st + 8 * k) >> 2], 8 * k + 4); }
  void iv;
  return out;
}
for (let i = 0; i < N; i++) {
  const msg = rnd(i * 37 % 700);
  check(`sha256 ${msg.length}`, shaVia(SHA256, 256, msg).equals(crypto.createHash('sha256').update(msg).digest()));
  check(`sha512 ${msg.length}`, shaVia(SHA512, 512, msg).equals(crypto.createHash('sha512').update(msg).digest()));
}

// ChaCha20: node's 'chacha20' takes a 16-byte IV, the counter (32 bits,
// little-endian) then the 12-byte nonce: RFC 8439's state words 12-15
for (let i = 0; i < N; i++) {
  const key = rnd(32), nonce = rnd(12), ctr = i === 0 ? 0xfffffffd : crypto.randomInt(0, 1000);
  const msg = rnd(64 * (1 + i % 9));
  const st = alloc(64), a = alloc(msg.length), o = alloc(msg.length);
  const words = [0x61707865, 0x3320646e, 0x79622d32, 0x6b206574];
  for (let k = 0; k < 8; k++) words.push(key.readInt32LE(4 * k));
  words.push(ctr | 0);
  for (let k = 0; k < 3; k++) words.push(nonce.readInt32LE(4 * k));
  words.forEach((v, k) => m.st32(st + 4 * k, v | 0));
  put(a, msg);
  const done = call(CHACHA, st, a, o, msg.length, 0);
  const iv = Buffer.alloc(16); iv.writeUInt32LE(ctr >>> 0, 0); nonce.copy(iv, 4);
  const want = crypto.createCipheriv('chacha20', key, iv).update(msg);
  const nb = msg.length / 64, expect = i === 0 ? Math.min(nb, 2) : nb;   // 0xfffffffd, 0xfffffffe; not 0xffffffff
  check(`chacha20 ${msg.length} blocks`, done === expect, `${done} != ${expect}`);
  check(`chacha20 ${msg.length}`, get(o, 64 * done).equals(want.subarray(0, 64 * done)));
  check(`chacha20 ${msg.length} counter`, (i32[(st >> 2) + 12] >>> 0) === ((ctr + done) >>> 0));
  // in place
  put(a, msg); words.forEach((v, k) => m.st32(st + 4 * k, v | 0));
  call(CHACHA, st, a, a, msg.length, 0);
  check(`chacha20 ${msg.length} in place`, get(a, 64 * done).equals(want.subarray(0, 64 * done)));
}

// ChaCha20's 64-bit counter (ctr64) across 2^32: each block against node's
// with that block's counter as words 12 and 13 of its IV
for (let i = 0; i < Math.max(3, N / 10); i++) {
  const key = rnd(32), nonce = rnd(8), lo = 0xffffffff - (i % 3);
  const nb = 4 + (i % 3), msg = rnd(64 * nb);
  const st = alloc(64), a = alloc(msg.length), o = alloc(msg.length);
  const words = [0x61707865, 0x3320646e, 0x79622d32, 0x6b206574];
  for (let k = 0; k < 8; k++) words.push(key.readInt32LE(4 * k));
  words.push(lo | 0, 7, nonce.readInt32LE(0), nonce.readInt32LE(4));
  words.forEach((v, k) => m.st32(st + 4 * k, v | 0));
  put(a, msg);
  const done = call(CHACHA, st, a, o, msg.length, 1);
  let want = Buffer.alloc(0), c = BigInt(lo) + (7n << 32n);
  for (let b = 0; b < nb; b++, c++) {
    const iv = Buffer.alloc(16);
    iv.writeUInt32LE(Number(c & 0xffffffffn), 0); iv.writeUInt32LE(Number(c >> 32n), 4); nonce.copy(iv, 8);
    want = Buffer.concat([want, crypto.createCipheriv('chacha20', key, iv).update(msg.subarray(64 * b, 64 * b + 64))]);
  }
  check(`chacha20 64-bit counter across 2^32, ${nb} blocks`, done === nb && get(o, msg.length).equals(want));
  check(`chacha20 64-bit counter carried`, (i32[(st >> 2) + 12] >>> 0) === Number(c & 0xffffffffn) && i32[(st >> 2) + 13] === Number(c >> 32n));
}

// Poly1305, as libtomcrypt keeps it: r and h five 26-bit limbs; poly1305_done
// done here in BigInt
const P1305 = (1n << 130n) - 5n;
function polyRef(key, msg) {
  let r = 0n, s = 0n;
  for (let i = 15; i >= 0; i--) { r = (r << 8n) | BigInt(key[i]); s = (s << 8n) | BigInt(key[16 + i]); }
  r &= 0x0ffffffc0ffffffc0ffffffc0fffffffn;
  let h = 0n;
  for (let i = 0; i < msg.length; i += 16) {
    const blk = msg.subarray(i, i + 16);
    let n = 0n;
    for (let j = blk.length - 1; j >= 0; j--) n = (n << 8n) | BigInt(blk[j]);
    n += 1n << BigInt(8 * blk.length);
    h = ((h + n) * r) % P1305;
  }
  h = (h + s) & ((1n << 128n) - 1n);
  const out = Buffer.alloc(16);
  for (let i = 0; i < 16; i++) { out[i] = Number(h & 255n); h >>= 8n; }
  return out;
}
function polyVia(key, msg) {
  // libtomcrypt's poly1305_init: r's limbs, clamped
  const L = o => key.readUInt32LE(o);
  const rl = [L(0) & 0x3ffffff, (L(3) >>> 2) & 0x3ffff03, (L(6) >>> 4) & 0x3ffc0ff, (L(9) >>> 6) & 0x3f03fff, (L(12) >>> 8) & 0x00fffff];
  const hp = alloc(20), rp = alloc(20);
  rl.forEach((v, k) => m.st32(rp + 4 * k, v)); for (let k = 0; k < 5; k++) m.st32(hp + 4 * k, 0);
  const full = msg.length & ~15, a = alloc(msg.length + 16);
  put(a, msg);
  if (full) {     // in two calls
    const h1 = (full >> 5) << 4;
    call(POLY, hp, rp, a, h1, 0); call(POLY, hp, rp, a + h1, full - h1, 0);
  }
  if (msg.length > full) {
    const last = Buffer.alloc(16); msg.copy(last, 0, full); last[msg.length - full] = 1;
    put(a + full, last);
    call(POLY, hp, rp, a + full, 16, 1);
  }
  // poly1305_done in BigInt from the limbs
  let h = 0n;
  for (let k = 4; k >= 0; k--) h = (h << 26n) + BigInt(i32[(hp >> 2) + k] >>> 0);
  h %= P1305;
  let s = 0n; for (let i = 15; i >= 0; i--) s = (s << 8n) | BigInt(key[16 + i]);
  h = (h + s) & ((1n << 128n) - 1n);
  const out = Buffer.alloc(16);
  for (let i = 0; i < 16; i++) { out[i] = Number(h & 255n); h >>= 8n; }
  return out;
}
{
  // RFC 8439 2.5.2
  const key = Buffer.from('85d6be7857556d337f4452fe42d506a80103808afb0db2fd4abff6af4149f51b', 'hex');
  const msg = Buffer.from('Cryptographic Forum Research Group');
  check('poly1305 8439 2.5.2', polyVia(key, msg).toString('hex') === 'a8061dc1305136c6c22b8baf0c0127a9');
  check('poly1305 reference 2.5.2', polyRef(key, msg).toString('hex') === 'a8061dc1305136c6c22b8baf0c0127a9');
}
for (let i = 0; i < N; i++) {
  const key = i === 1 ? Buffer.alloc(32, 0xff) : rnd(32), msg = i === 2 ? Buffer.alloc(1000, 0xff) : rnd(i * 29 % 600);
  check(`poly1305 ${msg.length}`, polyVia(key, msg).equals(polyRef(key, msg)));
}

// AES: libtomcrypt's eK is FIPS-197's w[], each a big-endian number; made here
function expand(key) {
  const nk = key.length / 4, nr = nk + 6, w = [];
  const sbox = x => { const c = crypto.createCipheriv('aes-128-ecb', Buffer.alloc(16), null); void c; return 0; };
  void sbox;
  // the S-box from node: SubBytes of a block of x through a zero key's first round is not direct; build it by inversion
  const S = [];
  const mul = (a, b) => { let r = 0; for (let i = 0; i < 8; i++) { if (b & 1) r ^= a; const h = a & 0x80; a = (a << 1) & 255; if (h) a ^= 0x1b; b >>= 1; } return r; };
  for (let x = 0; x < 256; x++) {
    let inv = 0; for (let y = 1; y < 256; y++) if (mul(x, y) === 1) inv = y;
    let b = inv, s = inv; for (let k = 0; k < 4; k++) { b = ((b << 1) | (b >> 7)) & 255; s ^= b; }
    S[x] = s ^ 0x63;
  }
  for (let i = 0; i < nk; i++) w.push(key.readUInt32BE(4 * i));
  let rcon = 1;
  for (let i = nk; i < 4 * (nr + 1); i++) {
    let t = w[i - 1];
    if (i % nk === 0) {
      t = ((t << 8) | (t >>> 24)) >>> 0;
      t = ((S[t >>> 24] << 24) | (S[(t >>> 16) & 255] << 16) | (S[(t >>> 8) & 255] << 8) | S[t & 255]) >>> 0;
      t = (t ^ (rcon << 24)) >>> 0; rcon = mul(rcon, 2);
    } else if (nk > 6 && i % nk === 4) {
      t = ((S[t >>> 24] << 24) | (S[(t >>> 16) & 255] << 16) | (S[(t >>> 8) & 255] << 8) | S[t & 255]) >>> 0;
    }
    w.push((w[i - nk] ^ t) >>> 0);
  }
  return { w, nr };
}
for (const kl of [16, 24, 32]) {
  const key = rnd(kl), { w, nr } = expand(key);
  const rk = alloc(4 * w.length); w.forEach((v, k) => m.st32(rk + 4 * k, v | 0));
  for (let i = 0; i < Math.max(3, N / 10); i++) {
    const msg = rnd(16 * (1 + i % 5)), a = alloc(msg.length), o = alloc(msg.length);
    put(a, msg);
    check(`aes-${kl * 8} ${msg.length}`, call(AES, rk, nr, a, o, msg.length / 16) === 0);
    const want = crypto.createCipheriv(`aes-${kl * 8}-ecb`, key, null).setAutoPadding(false).update(msg);
    check(`aes-${kl * 8} ${msg.length} bytes`, get(o, msg.length).equals(want));
  }
}
// AES-CTR: node's aes-N-ctr increments its 128-bit big-endian counter after
// each block; pre increments first, so node's IV is the counter plus one
const inc = b => { const c = Buffer.from(b); for (let i = 15; i >= 0; i--) { c[i] = (c[i] + 1) & 255; if (c[i]) break; } return c; };
for (const kl of [16, 24, 32]) {
  const key = rnd(kl), { w, nr } = expand(key);
  const rk = alloc(4 * w.length); w.forEach((v, k) => m.st32(rk + 4 * k, v | 0));
  for (let i = 0; i < Math.max(4, N / 10); i++) {
    const nb = 1 + i % 6, msg = rnd(16 * nb), a = alloc(msg.length), o = alloc(msg.length), cp = alloc(16);
    const iv = rnd(16); if (i % 2) iv.fill(0xff, 10);    // the counter carries, and wraps
    for (const pre of [0, 1]) {
      put(a, msg); put(cp, iv);
      check(`aes-${kl * 8}-ctr pre ${pre}`, call(AESCTR, rk, nr, cp, a, o, nb, pre) === 0);
      const want = crypto.createCipheriv(`aes-${kl * 8}-ctr`, key, pre ? inc(iv) : iv).update(msg);
      check(`aes-${kl * 8}-ctr pre ${pre}, ${nb} blocks`, get(o, msg.length).equals(want));
      let c = Buffer.from(iv); for (let b = 0; b < nb; b++) c = inc(c);
      check(`aes-${kl * 8}-ctr pre ${pre} counter`, get(cp, 16).equals(c));
      put(cp, iv); call(AESCTR, rk, nr, cp, a, a, nb, pre);
      check(`aes-${kl * 8}-ctr pre ${pre} in place`, get(a, msg.length).equals(want));
    }
  }
}
// FIPS-197 C.3
{
  const key = Buffer.from('000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f', 'hex'), { w, nr } = expand(key);
  const rk = alloc(240), a = alloc(16);
  w.forEach((v, k) => m.st32(rk + 4 * k, v | 0));
  put(a, Buffer.from('00112233445566778899aabbccddeeff', 'hex'));
  call(AES, rk, nr, a, a, 1);
  check('aes-256 FIPS-197 C.3', get(a, 16).toString('hex') === '8ea2b7ca516745bfeafc49904b496089');
}

// X25519: RFC 7748 5.2 and against node
const xkey = (priv) => crypto.createPrivateKey({ key: Buffer.concat([Buffer.from('302e020100300506032b656e04220420', 'hex'), priv]), format: 'der', type: 'pkcs8' });
const xpub = (pub) => crypto.createPublicKey({ key: Buffer.concat([Buffer.from('302a300506032b656e032100', 'hex'), pub]), format: 'der', type: 'spki' });
const xvia = (s, p) => { const o = alloc(32), a = alloc(32), b = alloc(32); put(a, s); put(b, p); call(X25519, o, a, b); return get(o, 32); };
check('x25519 7748 5.2 #1', xvia(Buffer.from('a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4', 'hex'),
  Buffer.from('e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c', 'hex')).toString('hex') === 'c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552');
check('x25519 7748 5.2 #2', xvia(Buffer.from('4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d', 'hex'),
  Buffer.from('e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493', 'hex')).toString('hex') === '95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957');
{
  let k = Buffer.alloc(32); k[0] = 9; let u = Buffer.from(k);
  for (let i = 0; i < 1000; i++) { const r = xvia(k, u); u = k; k = r; }
  check('x25519 7748 5.2 after 1,000', k.toString('hex') === '684cf59ba83309552800ef566f2f4d3c1c3887c49360e3875f2eb94d99532c51');
}
for (let i = 0; i < N; i++) {
  const a = rnd(32), b = rnd(32);
  const B = crypto.createPublicKey(xkey(b)).export({ format: 'der', type: 'spki' }).subarray(12);
  const want = crypto.diffieHellman({ privateKey: xkey(a), publicKey: xpub(B) });
  check(`x25519 random ${i}`, xvia(a, B).equals(want));
  check(`x25519 public ${i}`, xvia(b, Buffer.from([9, ...new Array(31).fill(0)])).equals(B));
}

// Ed25519: the public key and R through CX_ED25519_BASE, the signature's
// check through CX_ED25519_CHECK, against node's sign and verify
const L = (1n << 252n) + 27742317777372353535851937790883648493n;
const le = b => { let x = 0n; for (let i = b.length - 1; i >= 0; i--) x = (x << 8n) | BigInt(b[i]); return x; };
const tole = x => { const o = Buffer.alloc(32); for (let i = 0; i < 32; i++) { o[i] = Number(x & 255n); x >>= 8n; } return o; };
const sha512 = (...b) => crypto.createHash('sha512').update(Buffer.concat(b)).digest();
for (let i = 0; i < Math.max(5, N / 5); i++) {
  const seed = rnd(32), msg = rnd(i * 13 % 200);
  const key = crypto.createPrivateKey({ key: Buffer.concat([Buffer.from('302e020100300506032b657004220420', 'hex'), seed]), format: 'der', type: 'pkcs8' });
  const pub = crypto.createPublicKey(key).export({ format: 'der', type: 'spki' }).subarray(12);
  const d = sha512(seed); d[0] &= 248; d[31] &= 127; d[31] |= 64;
  const o = alloc(32), a = alloc(32), hb = alloc(32), pb = alloc(32);
  put(a, d.subarray(0, 32)); call(EDBASE, o, a);
  check(`ed25519 public key ${i}`, get(o, 32).equals(pub));
  const sig = crypto.sign(null, msg, key);
  const r = le(sha512(d.subarray(32), msg)) % L;
  put(a, tole(r)); call(EDBASE, o, a);
  check(`ed25519 R ${i}`, get(o, 32).equals(sig.subarray(0, 32)));
  const h = le(sha512(sig.subarray(0, 32), pub, msg)) % L;
  put(a, sig.subarray(32)); put(hb, tole(h)); put(pb, pub);
  check(`ed25519 check ${i}`, call(EDCHECK, o, a, hb, pb) === 0 && get(o, 32).equals(sig.subarray(0, 32)));
  // a changed message: another point
  put(hb, tole((h + 1n) % L));
  check(`ed25519 check refuses ${i}`, call(EDCHECK, o, a, hb, pb) === 0 && !get(o, 32).equals(sig.subarray(0, 32)));
}
{
  // a y >= p: none
  const o = alloc(32), a = alloc(32), hb = alloc(32), pb = alloc(32);
  put(pb, Buffer.from('edffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f', 'hex'));
  check('ed25519 y = p refused', call(EDCHECK, o, a, hb, pb) === -1);
}
// GHASH through node's GCM: with the tag's mask, E(K, J0), taken off, a GCM
// tag is GHASH over the padded AAD, the padded ciphertext and their lengths
for (let i = 0; i < N; i++) {
  const key = rnd([16, 32][i & 1]), iv = rnd(12), aad = rnd(i * 7 % 50), msg = rnd(i * 31 % 300);
  const alg = `aes-${key.length * 8}`, g = crypto.createCipheriv(`${alg}-gcm`, key, iv);
  g.setAAD(aad); const ct = Buffer.concat([g.update(msg), g.final()]), tag = g.getAuthTag();
  const ecb = b => crypto.createCipheriv(`${alg}-ecb`, key, null).setAutoPadding(false).update(b);
  const mask = ecb(Buffer.concat([iv, Buffer.from([0, 0, 0, 1])]));
  const y = alloc(16), h = alloc(16), a = alloc(aad.length + 1), c = alloc(ct.length + 1), l = alloc(16);
  put(y, Buffer.alloc(16)); put(h, ecb(Buffer.alloc(16))); put(a, aad); put(c, ct);
  const lens = Buffer.alloc(16); lens.writeUInt32BE(aad.length * 8, 4); lens.writeUInt32BE(ct.length * 8, 12); put(l, lens);
  call(GHASH, y, h, a, aad.length); call(GHASH, y, h, c, ct.length); call(GHASH, y, h, l, 16);
  check(`ghash ${aad.length} ${ct.length}`, get(y, 16).equals(Buffer.from(tag.map((v, k) => v ^ mask[k]))));
}

// The signature checks, against node's keys and signatures, and what must
// be refused (tlsvec.mjs makes them, for tlskat too)
const { rsaCases, ecdsaCases } = await import(new URL('./tlsvec.mjs', import.meta.url));
for (const c of rsaCases(N)) {
  const x = alloc(c.x.length + 1), n = alloc(c.n.length), e = alloc(c.e.length);
  put(x, c.x); put(n, c.n); put(e, c.e);
  const r = call(RSAPUB, x, c.x.length, n, c.n.length, e, c.e.length);
  check(`rsa ${c.what}`, r === (c.y ? 1 : 0), `${r}`);
  check(`rsa ${c.what} x`, get(x, c.x.length).equals(c.y || c.x));
}
for (const c of ecdsaCases(N)) {
  const h = alloc(c.hash.length), q = alloc(c.q.length), s = alloc(c.sig.length);
  put(h, c.hash); put(q, c.q); put(s, c.sig);
  const r = call(ECDSA, c.curve, h, c.hash.length, q, s, c.sig.length);
  check(`ecdsa ${c.what}`, r === c.want, `${r}`);
}
check('ecdsa P-521: not done here', call(ECDSA, 25, 0x2000, 32, 0x2000, 0x2000, 64) === -1);

console.log(`cxtest: ${fails} of ${runs} failed`);
process.exit(fails ? 1 : 0);
